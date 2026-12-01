// #703 The new interface's stream: nearby chat over the world (see llnewuistream.h).
#include "llviewerprecompiledheaders.h"
#include "llnewuistream.h"

#include "llagent.h"
#include "llchat.h"
#include "llfloaterimcontainer.h"
#include "llfloaterimnearbychat.h"
#include "llfloaterreg.h"
#include "llfocusmgr.h"
#include "llinstantmessage.h"
#include "llmenugl.h"
#include "llnearbychatlog.h"
#include "llnewui.h"
#include "llnewuiavatar.h"
#include "llnewuichatmarkup.h"
#include "llnewuikitstyle.h"
#include "llnewuimenus.h"
#include "llnewuiperson.h"
#include "llnewuistreamdocs.h"
#include "llnewuiwindow.h"
#include "llnewuiwindowkinds.h"
#include "llnotifications.h"
#include "llscreenchannel.h"
#include "llstartup.h"
#include "lltrans.h"
#include "llui.h"
#include "lluri.h"
#include "llviewerchat.h"
#include "llviewercontrol.h"
#include "llviewerwindow.h"
#include "llweb.h"
#include "lggcontactsets.h"
#include "rlvactions.h"
#include "slchatstream.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>
#include <algorithm>
#include <map>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace
{
// A line as the document shows it.
struct SLine
{
    std::string who, sep, text, fold;
    std::string color = "#ffffffff", alpha = "1"; // (styles: never empty; a line is presented before it shows)
    bool        obj = false, tinted = false, fading = false, first = false, last = false, im = false;
    bool operator==(const SLine& o) const
    {
        return who == o.who && sep == o.sep && text == o.text && color == o.color && alpha == o.alpha && fold == o.fold && obj == o.obj &&
               tinted == o.tinted && fading == o.fading && first == o.first && last == o.last && im == o.im;
    }
};

// A line of nearby chat the stream keeps (by the id it has in the stream): the log's line, what it
// shows, whose name is a handle, its text for Copy this line.
struct Entry
{
    std::uint64_t          id = 0;
    LLNearbyChatLog::Line  line;
    SLine                  row;
    LLUUID                 person; // a resident whose name opens their card (null: no handle)
    bool                   object = false;
    std::string            copy;
    LLUUID                 session; // a message to you: its conversation (null: a nearby line)
};

// A message to you has an id of its own, apart from the log's revisions.
constexpr std::uint64_t kImIds = std::uint64_t(1) << 62;
bool isIM(std::uint64_t id) { return (id & kImIds) != 0; }

struct State
{
    Rml::Context*         context = nullptr;
    Rml::ElementDocument* doc     = nullptr;
    Rml::DataModelHandle  model;
    slstream::Stream      stream;
    slstream::Pointing    pointing;
    std::vector<Entry>    entries;
    std::uint64_t         seen = 0;
    bool                  seenSet = false;
    double                tickAt = -1.0;
    // the model
    std::vector<SLine> lines;
    bool               grip = false;
    std::string        pill, gripTip;
    // what the shown lines are (their index in `lines` -> the entry)
    std::vector<std::uint64_t> shownIds;
    // the grip's drag
    slstream::Drag drag;
    bool           pressed = false;
    // its place
    slstream::Spot spot;
    float          shownW = 0.f, shownH = 0.f;
    std::string    placed;
    // a card or menu opened from it holds it (nothing leaves under what was opened from it)
    bool        personOpen = false, classicMenu = false;
    unsigned    gripMenu   = 0;
    LLHandle<LLView> objectMenu;
    std::string placeSetting; // UINewStreamPlace as last read (4 Hz; at once when the stream writes it)
    double      nextRead = 0.0, nextPresent = 0.0;
    bool        away = false; // play went away since the last sync (camera mode, Video Studio): what was said meanwhile stays out
    // the Chat panel's saved rect while it is closed (read with the place setting, 4 Hz)
    slstream::Box savedChat;
    bool          savedChatKnown = false;
    bool        changed = true;
    // "Silicon Skies is online" lines this stream wrote, by their text: the friend they name (a system
    // line carries no sender), so a right click there gives that person's menu (here and in the Chat
    // panel's Nearby log). Kept small.
    std::map<std::string, LLUUID> presence;
    std::uint64_t                 nextIM = 0; // the messages to you this stream showed
};
State* gState = nullptr;

bool inWorld() { return LLStartUp::getStartupState() >= STATE_STARTED; }

// #1711 A nearby line shows here only where its kind's new message action (Preferences > Chat > Alerts) is
// the overlay, as classic's overlay: objects' lines by "Object messages", the rest by "Nearby chat". Open
// Conversations opens the Chat panel on Nearby chat instead (notify_of_message) and Nothing shows nothing.
// A friend's online / offline line is the classic toast's place (takePresence), so it always shows.
bool overlayKind(const LLNearbyChatLog::Line& l)
{
    static LLCachedControl<std::string> nearbyAction(gSavedSettings, "NotificationNearbyChatOptions", "toast");
    static LLCachedControl<std::string> objectAction(gSavedSettings, "NotificationObjectIMOptions", "toast");
    if (l.source == CHAT_SOURCE_SYSTEM && slNewUIStreamPresencePerson(l.text).notNull())
        return true;
    return (l.source == CHAT_SOURCE_OBJECT ? objectAction() : nearbyAction()) == "toast";
}

float dpRatio(const State* s)
{
    const float r = s && s->context ? s->context->GetDensityIndependentPixelRatio() : 0.f;
    return r > 0.f ? r : 1.f;
}

slstream::Area areaOf(const State* s)
{
    const float r = dpRatio(s);
    slstream::Area a;
    a.w   = float(s->context->GetDimensions().x) / r;
    a.h   = float(s->context->GetDimensions().y) / r;
    a.top = LLNewUIWindows::instance().active() ? LLNewUIWindows::instance().screen().top : 0.f;
    return a;
}

void dirty(State* s, const char* variable)
{
    if (s->model)
        s->model.DirtyVariable(variable);
    s->changed = true;
}

bool lightTheme()
{
    static LLCachedControl<U32> theme(gSavedSettings, "UIKitTheme", 0u);
    return U32(theme) == 1;
}

const std::string& kitToken(bool light, const char* token)
{
    static std::map<std::string, std::string> cache[2];
    std::string& c = cache[light ? 1 : 0][token];
    if (c.empty())
        for (const auto& [name, value] : LLNewUIKit::tokens(light ? LLNewUIKit::Theme::Light : LLNewUIKit::Theme::Dark, false))
            if (name == token)
                c = value;
    return c;
}

const std::string& emoteColor(bool light)
{
    static std::string colors[2];
    std::string&       c = colors[light ? 1 : 0];
    if (c.empty())
        for (const auto& [name, value] : LLNewUIKit::tokens(light ? LLNewUIKit::Theme::Light : LLNewUIKit::Theme::Dark, false))
            if (name == "chatEmote")
                c = value;
    return c;
}

// One log line as the stream shows it (as the Chat panel's nearby log does): a hidden name stays hidden,
// a filtered or @shownames name is the anonym and no handle, the agent's own line is "You", nobody is
// marked a friend; the chat colour settings' colour (an emote the kit's green); the object icon.
void presentIM(Entry& e)
{
    // A message to you: the name (the anonym under RLVa's @shownames, no handle), its words in the text
    // colour, the line in the IM's tint; an emote's words follow the name.
    const LLNearbyChatLog::Line& l = e.line;
    const bool emote = l.text.rfind("/me ", 0) == 0 || l.text.rfind("/me'", 0) == 0;
    SLine&     r     = e.row;
    const bool shown = slnewui::avatarPresentationAllowed(l.fromID);
    std::string who  = shown ? slnewui::newuiAvatarName(l.fromID) : LLNewUIPerson::anonym(l.fromID);
    if (who.empty() || who == "Loading...")
        who = l.from;
    e.person = shown ? l.fromID : LLUUID::null;
    e.object = false;
    r.obj    = false;
    r.im     = true;
    r.tinted = false;
    r.text   = slnewui::chatPlainText(emote ? l.text.substr(3) : l.text, &LLUrlRegistryNullCallback,
                                      [](const LLUUID& id) { return slnewui::avatarPresentationAllowed(id) ? slnewui::newuiAvatarName(id)
                                                                                                         : LLNewUIPerson::anonym(id); });
    r.sep    = emote && !r.text.empty() && r.text[0] == '\'' ? std::string() : std::string(" ");
    r.who    = emote ? who : who + ":";
    r.color  = kitToken(lightTheme(), "text");
    e.copy   = r.who + r.sep + r.text;
}

void present(Entry& e)
{
    if (e.session.notNull())
        return presentIM(e);
    const LLNearbyChatLog::Line& l = e.line;
    const EChatSourceType src   = EChatSourceType(l.source);
    const bool            emote = l.text.rfind("/me ", 0) == 0 || l.text.rfind("/me'", 0) == 0;
    SLine&                r     = e.row;
    std::string           who   = l.from;
    e.person.setNull();
    e.object = src == CHAT_SOURCE_OBJECT;
    if (LLViewerChat::hideSenderName(src, l.from))
        who.clear();
    else if (src == CHAT_SOURCE_AGENT && l.fromID == gAgentID && !emote)
        who = LLTrans::getString("NewUIStreamYou");
    else if (src == CHAT_SOURCE_AGENT && l.fromID.notNull())
    {
        // RLVa (as the chat's own paths): filtered when it arrived, or @shownames now: the anonym, no handle
        if (l.presentation.namesFiltered || !slnewui::avatarPresentationAllowed(l.fromID))
            who = LLNewUIPerson::anonym(l.fromID);
        else
        {
            const std::string n = slnewui::newuiAvatarName(l.fromID);
            if (n != "Loading..." && !n.empty())
                who = n;
            if (l.fromID != gAgentID)
                e.person = l.fromID;
        }
    }
    const bool sys = src == CHAT_SOURCE_SYSTEM;
    r.obj    = e.object;
    // a SLURL as the Chat panel labels it (a chat relay's "secondlife:///app/agent/<id>/inspect: hi" is the
    // speaker's name), as text: the stream's lines are not links (a click opens the Chat panel)
    r.text   = slnewui::chatPlainText(emote ? l.text.substr(3) : l.text, &LLUrlRegistryNullCallback,
                                      [](const LLUUID& id) { return slnewui::avatarPresentationAllowed(id) ? slnewui::newuiAvatarName(id)
                                                                                                         : LLNewUIPerson::anonym(id); });
    r.tinted = emote || e.object;
    if (sys)
    {
        // "Second Life: Juniper Vale is online": the whole line in the system colour, no handle
        r.text = who.empty() ? r.text : who + ": " + r.text;
        who.clear();
        e.person.setNull();
        // a friend's online / offline line: their menu on a right click (the name was shown when it came)
        if (gState)
            if (const auto it = gState->presence.find(l.text); it != gState->presence.end() && it->second != gAgentID &&
                slnewui::avatarPresentationAllowed(it->second))
                e.person = it->second;
    }
    if (emote && !r.text.empty() && r.text[0] == '\'')
        r.sep.clear(); // "/me's house": the 's sticks to the name
    else
        r.sep = who.empty() ? std::string() : std::string(" ");
    r.who = who.empty() || emote ? who : who + ":";
    LLChat chat;
    chat.mFromID           = l.fromID;
    chat.mFromName         = l.from;
    chat.mOwnerID          = l.presentation.ownerID;
    chat.mRlvNamesFiltered = l.presentation.namesFiltered;
    chat.mRlvLocFiltered   = l.presentation.locationsFiltered;
    chat.mText             = l.text;
    chat.mSourceType       = src;
    chat.mChatType         = EChatType(l.type);
    LLUIColor color;
    F32       alpha = 1.f;
    LLViewerChat::getChatColor(chat, color, alpha);
    LLColor4 value = color.get();
    value.mV[3] *= alpha;
    const bool light = lightTheme();
    r.color = LLNewUIKit::chatColor({ value.mV[0], value.mV[1], value.mV[2], value.mV[3] },
                                    light ? LLNewUIKit::Theme::Light : LLNewUIKit::Theme::Dark);
    if (emote && src == CHAT_SOURCE_AGENT)
        r.color = emoteColor(light); // decision 6.7: an emote has no classic colour setting
    e.copy = (r.who.empty() ? std::string() : r.who + r.sep) + r.text;
}

// The folding key: the same sender saying the same words (rule 9.6: rapid repeats fold).
std::string foldKey(const LLNearbyChatLog::Line& l)
{
    return (l.fromID.notNull() ? l.fromID.asString() : l.from) + "\n" + std::to_string(l.source) + "\n" + l.text;
}

Entry* entryOf(State* s, std::uint64_t id)
{
    for (Entry& e : s->entries)
        if (e.id == id)
            return &e;
    return nullptr;
}
const Entry* shownEntry(State* s, int i)
{
    return i >= 0 && size_t(i) < s->shownIds.size() ? entryOf(s, s->shownIds[size_t(i)]) : nullptr;
}

// The document from the stream: its lines (oldest first), their opacity and count, the grip and the pill.
void publish(State* s, bool refresh)
{
    std::vector<SLine>          rows;
    std::vector<std::uint64_t>  ids;
    std::vector<Entry>          keep;
    const auto                  shown = s->stream.shown();
    for (const slstream::Stream::Shown& sh : shown)
        if (Entry* e = entryOf(s, sh.id))
        {
            if (refresh)
                present(*e); // (names that came in since, a theme switch: 4 Hz)
            SLine r  = e->row;
            r.alpha  = slstream::alphaText(sh.alpha);
            r.fading = r.alpha != "1";
            r.fold   = slstream::foldLabel(sh.count);
            rows.push_back(r);
            ids.push_back(sh.id);
        }
    if (s->stream.held())
        keep.swap(s->entries); // the shown and the waiting, as they are
    else
        for (Entry& e : s->entries) // the shown only (moved, not copied)
            if (std::find(ids.begin(), ids.end(), e.id) != ids.end())
                keep.push_back(std::move(e));
    if (!rows.empty())
    {
        rows.front().first = true;
        rows.back().last   = true;
    }
    s->entries.swap(keep);
    s->shownIds.swap(ids);
    if (rows != s->lines)
    {
        s->lines.swap(rows);
        dirty(s, "lines");
    }
    std::string pill;
    if (const int n = s->stream.waiting(); n > 0)
    {
        LLStringUtil::format_map_t args;
        args["[COUNT]"] = std::to_string(n);
        pill            = n == 1 ? LLTrans::getString("NewUIStreamNewOne") : LLTrans::getString("NewUIStreamNew", args);
    }
    if (pill != s->pill)
    {
        s->pill = pill;
        dirty(s, "pill");
    }
}

// The panel shows Nearby chat (rule 8.6): the native Chat panel, or the classic conversations window
// while the native one is off.
bool panelShowsNearby()
{
    if (slNewUIChatShowsNearby())
        return true;
    if (LLNewUIWindows::instance().nativeOn("chat"))
        return false;
    auto* container = LLFloaterReg::findTypedInstance<LLFloaterIMContainer>("im_container");
    return container && container->isConversationVisible(LLUUID::null);
}

// The Chat panel as the stream follows it: showing (where it is docked or floats), or closed (its place:
// where it showed last, else its first place).
slstream::Spot followSpot(State* s, const slstream::Area& a)
{
    LLNewUIWindows& windows = LLNewUIWindows::instance();
    if (!windows.active() || !windows.nativeOn("chat"))
        return slstream::follow(a, slstream::Dock::Closed, {}, false, s->shownH);
    slstream::Box  box;
    slstream::Dock dock  = slstream::Dock::Closed;
    bool           known = false;
    if (LLNewUIWindow* w = windows.find("chat"))
    {
        slwin::Rect r = windows.rectOf(w);
        const bool  showing = w->doc && w->doc->IsVisible() && !windows.collapsed(w) && !windows.hiddenTab(w);
        if (windows.collapsed(w))
            r = w->mOpenRect; // folded to its edge tab: its place is where it shows open
        else if (windows.hiddenTab(w))
            r = w->mDockRect;
        box   = { r.x, r.y, r.w, r.h };
        known = true;
        if (showing)
            switch (w->mSpot)
            {
                case slwin::Spot::None: dock = slstream::Dock::Floating; break;
                case slwin::Spot::Left:
                case slwin::Spot::TopLeft:
                case slwin::Spot::BottomLeft: dock = slstream::Dock::Left; break;
                case slwin::Spot::Right:
                case slwin::Spot::TopRight:
                case slwin::Spot::BottomRight: dock = slstream::Dock::Right; break;
                case slwin::Spot::Bottom: dock = slstream::Dock::Bottom; break;
            }
    }
    else
    {
        box   = s->savedChat;
        known = s->savedChatKnown;
        if (!known)
        {
            // its first place (llnewuichat.cpp's kind: 24 dp in, 48 dp above the bottom edge, 428 x 288)
            const slwin::Screen sc = windows.screen();
            box   = { sc.left + 24.f, sc.bottom - 48.f - 288.f, 428.f, 288.f };
            known = true;
        }
    }
    return slstream::follow(a, dock, box, known, s->shownH);
}

// UINewStreamPlace (per account): where the grip put it ("left bottom"), or empty while it follows the
// panel. Garbage reads as following and is left as it is.
void readPlace(State* s, double now)
{
    if (now < s->nextRead || !inWorld() || !gSavedPerAccountSettings.controlExists("UINewStreamPlace"))
        return;
    s->nextRead = now + 0.25; // (Reset the layout writes it)
    // the Chat panel's saved place, for while it is closed (read here at 4 Hz, not copied each frame)
    bool          known = false;
    slstream::Box box;
    if (LLNewUIWindows::instance().active())
        for (const slwin::Saved& saved : LLNewUIWindows::instance().savedSnapshot())
            if (saved.key == "chat")
            {
                box   = { saved.rect.x, saved.rect.y, saved.rect.w, saved.rect.h };
                known = true;
            }
    s->savedChat      = box;
    s->savedChatKnown = known;
    const std::string v = gSavedPerAccountSettings.getString("UINewStreamPlace");
    if (v != s->placeSetting)
    {
        s->placeSetting = v;
        s->placed.clear();
    }
}
void writePlace(State* s, const std::string& v)
{
    if (gSavedPerAccountSettings.controlExists("UINewStreamPlace"))
        gSavedPerAccountSettings.setString("UINewStreamPlace", v);
    s->placeSetting = v;
    s->placed.clear();
    s->changed = true;
}

// Where the stream sits now: where the grip put it (or puts it, dragging), else beside the panel.
void place(State* s)
{
    const slstream::Area a = areaOf(s);
    slstream::Moved m;
    // its height as laid out last frame: the whole stream stays on the window
    if (Rml::Element* wrap = s->doc->GetElementById("stream"))
        s->shownH = wrap->GetOffsetHeight() / dpRatio(s);
    if (s->pressed && s->drag.dragging)
        s->spot = slstream::at(a, s->drag.at(a, s->shownH), s->shownH);
    else if (slstream::parseMoved(s->placeSetting, m))
        s->spot = slstream::at(a, m, s->shownH);
    else
        s->spot = followSpot(s, a);
    const slstream::Spot& p = s->spot;
    const std::string key = llformat("%d %d %d %d", int(std::lround(p.x)), int(std::lround(p.y)), p.right ? 1 : 0, p.top ? 1 : 0);
    if (key == s->placed)
        return;
    s->placed = key;
    if (Rml::Element* wrap = s->doc->GetElementById("stream"))
    {
        const std::string x = llformat("%ddp", int(std::lround(p.x))), y = llformat("%ddp", int(std::lround(p.y)));
        wrap->SetProperty(p.right ? "right" : "left", x);
        wrap->SetProperty(p.right ? "left" : "right", "auto");
        wrap->SetProperty(p.top ? "top" : "bottom", y);
        wrap->SetProperty(p.top ? "bottom" : "top", "auto");
        wrap->SetClass("r", p.right);
    }
    s->changed = true;
}

bool pointerDp(State* s, float& x, float& y)
{
    if (!s->context)
        return false;
    S32 px = 0, py = 0; // (UI units, y up: the windows' dp, as the notices' grip reads it)
    LLUI::getInstance()->getMousePositionScreen(&px, &py);
    x = float(px);
    y = float(s->context->GetDimensions().y) / dpRatio(s) - float(py);
    return true;
}

// The grip's drag, each frame while it is held: past 3 dp the stream follows the pointer; let go, it
// stays there (saved per account) and no longer follows the panel.
void followDrag(State* s)
{
    if (!s->pressed)
        return;
    const bool down = gViewerWindow && gViewerWindow->getLeftMouseDown();
    float      x = 0.f, y = 0.f;
    if (down && gFocusMgr.getAppHasFocus() && pointerDp(s, x, y))
    {
        if (s->drag.move(x, y) || s->drag.dragging)
            s->changed = true;
        return;
    }
    // let go (or the viewer lost the focus: alt-tab never leaves it stuck to the pointer)
    if (s->drag.dragging)
        writePlace(s, slstream::formatMoved(s->drag.at(areaOf(s), s->shownH)));
    s->pressed = false;
    s->placed.clear();
    s->changed = true;
}

void openNearby()
{
    // Nearby chat in the Chat panel (the native one, or the classic window while it is off): the stream
    // empties (rule 8.6).
    LLFloaterIMContainer::getInstance()->showConversation(LLUUID::null);
}

// The grip's right-click menu: Follow the Chat panel (ticked while it follows).
void gripMenu(State* s, float xDp, float yDp)
{
    slstream::Moved m;
    const bool following = !slstream::parseMoved(s->placeSetting, m);
    std::vector<LLNewUIMenus::Action> rows(1);
    rows[0].label = LLTrans::getString("NewUIStreamFollow");
    rows[0].check = true;
    rows[0].on    = following;
    rows[0].run   = []
    {
        if (gState)
            writePlace(gState, std::string());
    };
    s->gripMenu = LLNewUIMenus::instance().showActions(std::move(rows), int(xDp), int(yDp), false);
}

// An object's line: its menu, as the Chat panel's (Mute this object first among its rows, rule 9.6).
bool objectMenu(State* s, const Entry& e, float xDp, float yDp)
{
    const LLNearbyChatLog::Line& l = e.line;
    if (l.fromID.isNull() || l.presentation.namesFiltered)
        return false;
    if (LLView* old = s->objectMenu.get())
        old->die();
    s->objectMenu.markDead();
    const auto query = LLURI(l.presentation.senderUrl).queryMap();
    LLSD       data;
    data["object_id"] = l.fromID;
    data["name"]      = l.from;
    data["owner_id"]  = query["owner"].asUUID();
    data["slurl"]     = LLWeb::escapeURL(query["slurl"].asString());
    LLMenuGL* menu    = LLViewerChat::createObjectContextMenu(data, l.fromID, l.from);
    if (!menu)
        return false;
    s->objectMenu = menu->getHandle();
    const slstream::Area a = areaOf(s);
    LLNewUIMenus::instance().showClassicPopup(menu, std::max(8, int(a.w - xDp)), std::max(0, int(yDp)), "", {});
    s->classicMenu = true;
    return true;
}

int lineUnder(Rml::Element* hover)
{
    for (Rml::Element* e = hover; e && e != e->GetOwnerDocument(); e = e->GetParentNode())
        if (const Rml::Variant* v = e->GetAttribute("line"))
            return v->Get<int>();
    return -1;
}
} // namespace

bool slNewUIStreamRuns() { return LLNewUIStream::instance().active(); }

LLUUID slNewUIStreamPresencePerson(const std::string& text)
{
    if (!gState)
        return LLUUID::null;
    const auto it = gState->presence.find(text);
    return it == gState->presence.end() ? LLUUID::null : it->second;
}

LLNewUIStream& LLNewUIStream::instance()
{
    static LLNewUIStream stream;
    return stream;
}

bool LLNewUIStream::start(Rml::Context* context, const DocumentLoader& load)
{
    if (gState || !context)
        return gState != nullptr;
    State* s = new (std::nothrow) State();
    if (!s)
        return false;
    try
    {
        s->context = context;
        s->gripTip = LLTrans::getString("NewUIStreamGripTip");
        Rml::DataModelConstructor m = context->CreateDataModel("stream");
        if (!m)
            throw std::bad_alloc();
        if (auto r = m.RegisterStruct<SLine>())
        {
            r.RegisterMember("who", &SLine::who);
            r.RegisterMember("sep", &SLine::sep);
            r.RegisterMember("text", &SLine::text);
            r.RegisterMember("color", &SLine::color);
            r.RegisterMember("alpha", &SLine::alpha);
            r.RegisterMember("fold", &SLine::fold);
            r.RegisterMember("obj", &SLine::obj);
            r.RegisterMember("tinted", &SLine::tinted);
            r.RegisterMember("fading", &SLine::fading);
            r.RegisterMember("first", &SLine::first);
            r.RegisterMember("last", &SLine::last);
            r.RegisterMember("im", &SLine::im);
        }
        m.RegisterArray<std::vector<SLine>>();
        m.Bind("lines", &s->lines);
        m.Bind("grip", &s->grip);
        m.Bind("pill", &s->pill);
        m.Bind("gripTip", &s->gripTip);
        // A click on a line (or its pill): Nearby chat in the panel.
        // A message to you: its conversation.
        m.BindEventCallback("open", [](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                const Entry* e = gState && !a.empty() ? shownEntry(gState, a[0].Get<int>()) : nullptr;
                                if (e && e->session.notNull() && slNewUIShowConversation(e->session))
                                    return;
                                openNearby();
                            });
        // The pill counting new lines: Nearby chat, whatever its line is.
        m.BindEventCallback("openPill", [](Rml::DataModelHandle, Rml::Event& ev, const Rml::VariantList&)
                            {
                                ev.StopPropagation();
                                openNearby();
                            });
        // A click on a name: the person's card (the click is the name's, not the line's, rule 7.9). Not a
        // handle ("You", an anonym, an object): the line's.
        m.BindEventCallback("who", [](Rml::DataModelHandle, Rml::Event& ev, const Rml::VariantList& a)
                            {
                                State* st = gState;
                                const Entry* e = st && !a.empty() ? shownEntry(st, a[0].Get<int>()) : nullptr;
                                if (!e || e->person.isNull())
                                    return;
                                ev.StopPropagation();
                                if (LLNewUIPerson::instance().openCard(e->person, ev.GetCurrentElement(), false, 0.f, slperson::List::Chat))
                                    st->personOpen = true;
                            });
        // The grip: a press may start a drag; its click is not the line's.
        m.BindEventCallback("grip", [](Rml::DataModelHandle, Rml::Event& ev, const Rml::VariantList&)
                            {
                                State* st = gState;
                                float  x = 0.f, y = 0.f;
                                if (!st || ev.GetParameter<int>("button", 0) != 0 || !pointerDp(st, x, y))
                                    return;
                                ev.StopPropagation();
                                float w = 0.f, h = 0.f;
                                if (Rml::Element* wrap = st->doc ? st->doc->GetElementById("stream") : nullptr)
                                {
                                    // (its width: the widest line; its height: the lines')
                                    for (int i = 0, n = wrap->GetNumChildren(); i < n; ++i)
                                        if (Rml::Element* c = wrap->GetChild(i); c && c->IsVisible())
                                        {
                                            w = std::max(w, c->GetOffsetWidth() / dpRatio(st));
                                            h += c->GetOffsetHeight() / dpRatio(st) + 2.f;
                                        }
                                }
                                st->drag.press(x, y, st->spot, areaOf(st), w, h);
                                st->pressed = true;
                                st->changed = true;
                            });
        m.BindEventCallback("gripClick", [](Rml::DataModelHandle, Rml::Event& ev, const Rml::VariantList&) { ev.StopPropagation(); });
        s->model = m.GetModelHandle();
    }
    catch (const std::bad_alloc&)
    {
        if (s->model)
            context->RemoveDataModel("stream");
        delete s;
        return false;
    }
    gState = s;
    s->doc = load(LLNewUIStreamDocs::kStreamRml, "newui-stream.rml");
    if (!s->doc)
    {
        stop();
        return false;
    }
    s->doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None); // never focused (rule 9.1)
    s->doc->PushToBack(); // under the windows and every other surface
    return true;
}

bool LLNewUIStream::reload(const DocumentLoader& load)
{
    State* s = gState;
    if (!s)
        return false;
    Rml::ElementDocument* fresh = load(LLNewUIStreamDocs::kStreamRml, "newui-stream.rml");
    if (!fresh)
        return false; // keep the old look rather than lose the stream
    const bool shown = s->doc && s->doc->IsVisible();
    if (s->doc)
        s->doc->Close();
    s->doc = fresh;
    if (shown)
        s->doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
    s->doc->PushToBack(); // (a fresh document loads in front: under the windows again)
    s->pressed = false;
    s->placed.clear();
    s->model.DirtyAllVariables();
    s->changed = true;
    return true;
}

void LLNewUIStream::stop()
{
    State* s = gState;
    if (!s)
        return;
    if (LLView* menu = s->objectMenu.get())
        menu->die();
    if (s->doc)
        s->doc->Close();
    if (s->context)
        s->context->RemoveDataModel("stream");
    delete s;
    gState = nullptr; // the classic nearby overlay shows again
}

bool LLNewUIStream::active() const { return gState != nullptr && gState->doc && !LLNewUI::abandoned(); }

bool LLNewUIStream::ownsDocument(const Rml::ElementDocument* doc) const { return gState && doc && doc == gState->doc; }

void LLNewUIStream::away()
{
    if (gState)
        gState->away = true;
}

bool LLNewUIStream::gripHeld() const { return gState && gState->pressed; }

void LLNewUIStream::endDrag()
{
    State* s = gState;
    if (!s || !s->pressed)
        return;
    s->pressed = false; // where it got to is not kept: it shows where it was
    s->placed.clear();
    s->changed = true;
}

bool LLNewUIStream::sync()
{
    State* s = gState;
    if (!s || !s->doc || LLNewUI::abandoned())
        return false;
    const double now = LLTimer::getTotalSeconds();
    const double dt  = s->tickAt < 0.0 ? 0.0 : now - s->tickAt;
    s->tickAt        = now;
    LLNearbyChatLog&    log = LLNearbyChatLog::instance();
    const std::uint64_t rev = log.revision();
    // What was said before it started, before login, while a panel showed Nearby chat (rule 8.6) or
    // while play was away (camera mode, Video Studio: their own stream showed it) stays in the panel.
    const bool nearby = panelShowsNearby();
    const bool away   = std::exchange(s->away, false) || !s->doc->IsVisible();
    if (slstream::skipBacklog(s->seenSet, inWorld(), nearby, away))
    {
        s->seenSet = true;
        s->seen    = rev;
    }
    // (a message to you stays while the panel shows Nearby chat, and goes once its conversation shows)
    if (!s->stream.empty())
        s->stream.erase([&](std::uint64_t id)
                        {
                            if (!isIM(id))
                                return nearby;
                            const Entry* e = entryOf(s, id);
                            return !e || slNewUIChatShows(e->session);
                        });
    const std::size_t fresh = slstream::newCount(s->seen, rev, log.size(), 64);
    for (std::size_t k = 0; k < fresh; ++k)
    {
        const LLNearbyChatLog::Line& l = log.at(log.size() - fresh + k);
        if (l.text.empty() || !overlayKind(l))
            continue;
        Entry e;
        e.id   = rev - fresh + k + 1;
        e.line = l;
        present(e);
        s->stream.add(e.id, foldKey(l));
        s->entries.push_back(std::move(e));
    }
    // (kept: the lines on show and, while held, what waits; the oldest of the rest go)
    while (s->entries.size() > 2 * slstream::kMaxLines + 64)
    {
        auto it = std::find_if(s->entries.begin(), s->entries.end(), [&](const Entry& x)
                               { return std::find(s->shownIds.begin(), s->shownIds.end(), x.id) == s->shownIds.end(); });
        if (it == s->entries.end())
            break;
        s->entries.erase(it);
    }
    s->seen = rev;
    // Held in place while pointed at (a short grace over the gaps), dragged, or while a card or menu it
    // opened is open (nothing leaves under what was opened from it).
    readPlace(s, now);
    followDrag(s);
    if (s->personOpen && !LLNewUIPerson::instance().isOpen())
        s->personOpen = false;
    if (s->classicMenu && LLNewUIMenus::instance().openPage() == LLNewUIMenus::Page::None)
        s->classicMenu = false;
    if (s->gripMenu && !LLNewUIMenus::instance().actionsOpen(s->gripMenu))
        s->gripMenu = 0;
    Rml::Element* hover = s->context->GetHoverElement();
    const bool    over  = hover && hover != s->doc && hover->GetOwnerDocument() == s->doc && !s->lines.empty();
    const bool    held  = s->pointing.update(over, now) || s->pressed || s->personOpen || s->classicMenu || s->gripMenu != 0;
    const bool    wasHeld = s->stream.held();
    s->stream.hold(held);
    s->stream.tick(dt, held);
    const bool refresh = now >= s->nextPresent;
    if (refresh)
        s->nextPresent = now + 0.25;
    publish(s, refresh);
    const bool grip = (s->pointing.held() && !s->lines.empty()) || s->pressed;
    if (grip != s->grip)
    {
        s->grip = grip;
        dirty(s, "grip");
    }
    if (wasHeld != held)
        s->changed = true;
    place(s);
    const bool changed = s->changed;
    s->changed         = false;
    return changed;
}

bool LLNewUIStream::rightPress(Rml::Element* hover, float xDp, float yDp)
{
    State* s = gState;
    if (!s || !s->doc || !hover || hover == s->doc || hover->GetOwnerDocument() != s->doc)
        return false;
    for (Rml::Element* e = hover; e && e != s->doc; e = e->GetParentNode())
        if (e->GetId() == "sgrip")
        {
            gripMenu(s, xDp, yDp);
            return true;
        }
    const Entry* e = shownEntry(s, lineUnder(hover));
    if (!e)
        return true; // (nothing to offer there: the press stays on the stream)
    if (e->person.notNull())
    {
        if (LLNewUIPerson::instance().openMenu(e->person, xDp, yDp, slperson::List::Chat, e->copy))
            s->personOpen = true;
    }
    else if (e->object)
        objectMenu(s, *e, xDp, yDp);
    return true;
}

bool LLNewUIStream::takeIM(const LLUUID& session, const LLUUID& from, const std::string& name, const std::string& text)
{
    State* s = gState;
    if (!s || !s->doc || LLNewUI::abandoned() || session.isNull() || from.isNull() || text.empty())
        return false;
    if (!s->doc->IsVisible() || slNewUIChatShows(session))
        return true; // (play is away, or it shows where you are reading: the counts and the sound say it)
    Entry e;
    e.id               = kImIds | ++s->nextIM;
    e.session          = session;
    e.line.from        = name;
    e.line.fromID      = from;
    e.line.text        = text;
    e.line.source      = CHAT_SOURCE_AGENT;
    present(e);
    s->stream.add(e.id, session.asString() + "\n" + text); // (a repeat folds, as a nearby one does)
    s->entries.push_back(std::move(e));
    s->changed = true;
    return true;
}

bool LLNewUIStream::takePresence(const LLNotificationPtr& n)
{
    if (!n || n->getName() != "FriendOnlineOffline" || !slNewUIStreamRuns())
        return false;
    // Where the classic interface shows it (its toast, or its line in nearby chat), the stream does.
    const LLUUID who   = n->getPayload()["FROM_ID"].asUUID();
    const bool   toast = gSavedSettings.getBOOL("ChatOnlineNotification") ||
                       (gSavedSettings.getBOOL("FSContactSetsNotificationToast") && LGGContactSets::getInstance()->notifyForFriend(who));
    // (a toast is held back before the startup toast and in Do Not Disturb: then no line, as no toast)
    if (!slstream::presenceShown(toast, n->canLogToChat() || n->isSendToChatForced(),
                                 LLNotificationsUI::LLScreenChannel::getStartUpToastShown(), gAgent.isDoNotDisturb()))
        return true;
    // The name by id, as every surface shows it: RLVa's @shownames gives the anonym (never the name the
    // notification carries), else the shared display-name policy.
    const LLSD        subs   = n->getSubstitutions();
    const bool        online = subs["STATUS"].asString() == LLTrans::getString("OnlineStatus");
    const bool        shown  = who.notNull() && RlvActions::canShowName(RlvActions::SNC_DEFAULT, who);
    std::string       name   = who.isNull() ? std::string() : shown ? slnewui::newuiAvatarName(who) : LLNewUIPerson::anonym(who);
    if (shown && (name.empty() || name == "Loading..."))
        name = subs["NAME"].asString(); // (the name cache answered for the notice: its display name)
    const std::string text = slstream::presenceText(name, online);
    if (text.empty())
        return true;
    if (LLFloaterIMNearbyChat* nearby = LLFloaterReg::getTypedInstance<LLFloaterIMNearbyChat>("nearby_chat"))
    {
        LLChat chat(text);
        chat.mSourceType       = CHAT_SOURCE_SYSTEM;
        chat.mFromName         = SYSTEM_FROM;
        chat.mFromID           = LLUUID::null;
        chat.mRlvNamesFiltered = !shown;
        if (State* s = gState; s && shown)
        {
            if (s->presence.size() >= 256)
                s->presence.clear();
            s->presence[text] = who;
        }
        nearby->addMessage(chat);
    }
    return true;
}
