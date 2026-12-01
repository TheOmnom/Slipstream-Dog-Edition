// #703 The new interface's conversations window: nearby chat and the IM sessions as tabs, on the
// window framework (llnewuiwindow.h). Bound to the viewer's chat models directly:
//  - nearby chat: LLNearbyChatLog (fed where nearby chat arrives), sent through
//    LLFloaterIMNearbyChat::sendChatText (the chat bar's own path: channels, gestures, triggers,
//    OOC, chat commands, auto split; shout / whisper / OOC on their Enter keys);
//  - IM sessions: LLIMModel (messages, unread counts, the on-disk history tail), sent through
//    LLFloaterIMSession::composeIM / filterSendIM (the classic conversation's path: RLV, OOC,
//    poses, "/N" channels, auto split), queued until the session is initialised;
//  - torn off: a conversation in its own window (several at once), out of the main window's tabs.
// The parity list: doc/newui-windows.md.
// #703 Boards 7a-7c (decision 6; the rules in llnewuichatpanel.h): the column of pictures (collapsed by
// default, its handle expanding it to names, a tooltip per row), Contacts in the panel (replacing the
// "New conversation" picker), the panel header's where-it-lives menu holding the conversation's actions
// and the view choices (whereRows), "Message nearby" / "Message <name>", the log's lines selected by
// dragging and copied (Ctrl+C, the right-click menu), and the emoji picker on the field.
#include "llviewerprecompiledheaders.h"

#include "llnewuiwindow.h"
#include "llnewui.h"
#include "llnewuikitstyle.h"
#include "llnewuichatmarkup.h"
#include "llnewuiavatar.h"
#include "llnewuiavatarnames.h"
#include "llcommandindex.h"
#include "llnewuichatcards.h"
#include "llrmluiatlas.h"
#include "llnewuihistoryscroll.h"
#include "llgesturemgr.h"
#include "llmultigesture.h"
#include "llnewuichatpanel.h"
#include "llnewuichatfind.h"
#include "llnewuifieldfocus.h"
#include "llnewuitextselect.h"
#include "llviewerwindow.h" // (decision 21: no card while a button is held)
#include "llnewuicontactmarks.h" // #703 decision 21: what a friend lets you do, the card on a rest
#include "llnewuiperson.h"
#include "llnewuichatpopup.h"
#include "llnewuichatrequests.h"
#include "llnewuinoticequeue.h"
#include "llnewuinotices.h"
#include "llnewuistream.h"
#include "llnotifications.h"
#include "llnotificationsutil.h"
#include "lltoastgroupnotifypanel.h"
#include "lltrans.h"
#include "llclipboard.h"
#include "llspellcheck.h"
#include "llautoreplace.h"
#include "llemojidictionary.h"
#include "llfloateremojipicker.h"
#include "llnewuiwindowdocs.h"
#include "llnewuiwindowkinds.h"

#include "llagent.h"
#include "llurlregistry.h"
#include "llurlaction.h"
#include "llcallingcard.h"
#include "llrecentpeople.h"
#include "llfloateravatarpicker.h"
#include "llavataractions.h"
#include "llavatarnamecache.h"
#include "llfloaterimnearbychat.h"
#include "llfloaterimsession.h"
#include "llfloaterreg.h"
#include "llgroupactions.h"
#include "llgrouplist.h"
#include "llviewertexturelist.h"
#include "lltoggleablemenu.h"
#include "llimview.h"
#include "lllogchat.h"
#include "llnearbychatlog.h"
#include "llviewercontrol.h"
#include "llrmluihost.h" // slRmlUiMode (the session's interface, at login)
#include "llviewerchat.h"
#include "llworld.h"
#include "lltooldraganddrop.h"
#include "llnewuimenus.h"
#include "llpanelpeoplemenus.h"
#include "llmenugl.h"
#include "lluictrlfactory.h"
#include "lluri.h"
#include "llweb.h"
#include "slkeycommands.h"
#include "slavataractions.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ScrollTypes.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/StringUtilities.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <algorithm>
#include <cctype>
#include <optional>
#include <map>
#include <deque>
#include <boost/signals2/connection.hpp>

namespace
{
constexpr size_t kShown       = 80;  // messages materialised at once (the rest scroll in)
constexpr size_t kMaxTabs     = 64;
constexpr size_t kLineHistory = 32;  // sent lines Up / Down bring back
constexpr F64    kRefresh     = 0.25;

struct Tab
{
    std::string name;
    int         unread   = 0;
    bool        closable = false;
    std::string avatar = "none", pictureSource;
    bool pictureReady = false, online = false, offline = false, friendFlag = false;
    bool nearby = false, group = false, typing = false;
    std::string initials, initial, disc = "none", count, tip; // boards 7a / 7b: the stand-in, the mark, the tooltip's caption
    std::string person; // a friend's conversation: whose card a rest on the row opens (decision 21; "" none)
    bool operator==(const Tab&) const = default;
};
// A row of Contacts (board 7c): a section header, a friend, a group, "Show N more", "Search all residents…"
// (kind: slchat::RowKind).
struct KRow
{
    int kind = 0;
    std::string label, count, initial, disc = "none", avatar = "none";
    bool open = true, pictureReady = false, offline = false, groups = false, sel = false;
    // decision 21 (board 21): a friend's id (whose card a rest or a click opens) and what they let you do,
    // in words ("" where they do not): the pin, the pencil
    std::string person, mapTip, editTip;
    bool operator==(const KRow&) const = default;
};
// A completion row (the field's list): an emoji's glyph, drawn in the emoji font, then its ":code:";
// a name has no glyph.
struct SuggestRow
{
    std::string glyph, text;
};

// The chat line's text again, word by word, under the field (transparent): a misspelled word is
// underlined (the classic line editor's spell check).
struct SpellSeg
{
    std::string text;
    bool        bad = false;
    bool operator==(const SpellSeg&) const = default;
};

struct EmojiCell
{
    std::string glyph, name;
    bool operator==(const EmojiCell&) const = default;
};

// The kit's emote green ($chatEmote, llnewuikitstyle.cpp) for a theme, looked up once.
const std::string& emoteColor(bool light)
{
    static std::string colors[2];
    std::string& c = colors[light ? 1 : 0];
    if (c.empty())
        for (const auto& [name, value] : LLNewUIKit::tokens(light ? LLNewUIKit::Theme::Light : LLNewUIKit::Theme::Dark, false))
            if (name == "chatEmote") c = value;
    return c;
}

std::string groupPicture(const LLUUID& groupID, F32 area)
{
    // Joined-group insignia is already in the agent group list; no new query.
    for (const auto& group : gAgent.mGroups)
        if (group.mID == groupID && group.mInsigniaID.notNull())
            return LLRmlUiAtlas::instance().viewerImageSource(
                LLViewerTextureManager::getFetchedTexture(group.mInsigniaID, FTT_DEFAULT, true, LLGLTexture::BOOST_ICON), area);
    return {};
}
// #1704 A box of the log's selection behind a line's characters (dp from the line's top left).
struct SelBox
{
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    bool  operator==(const SelBox& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};
// A match of the find bar behind a line's characters (dp from the line's top left); `cur` the current one.
struct FindBox
{
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    bool  cur = false;
    bool  operator==(const FindBox& o) const { return x == o.x && y == o.y && w == o.w && h == o.h && cur == o.cur; }
};
struct Line
{
    std::string from, text, time, rich, sender, displaySender;
    std::string color = "#ffffffff";
    std::string avatar = "none", pictureSource;
    bool pictureReady = false, avatarUser = false, object = false;
    slnewui::ChatCardRef cardRef;
    std::string cardTitle, cardText, cardImage = "none", cardSource, cardAvatarUrl;
    bool cardPresent = false, cardPicture = false, cardIsImage = false, cardWasShown = false;
    std::string senderUrl;
    bool namesFiltered = false;
    LLVector3 position;
    LLUUID ownerID, notificationID;
    LLNotificationPtr request;
    uint64_t historyIndex = 0;
    std::shared_ptr<const LLToastGroupNotifyPanel::InlineState> groupRequest;
    std::string requestId, requestStatus;
    bool requestPresent = false;
    std::vector<slnewui::ChatRequestButton> requestButtons;
    bool locationsFiltered = false;
    LLUUID senderID;
    int source = CHAT_SOURCE_AGENT, chatType = CHAT_TYPE_NORMAL;
    bool friendFlag = false, offline = false;
    bool groupHead = true;
    bool        sys = false, hist = false, emote = false, self = false;
    bool        sel = false; // in the log's selection (dragged over)
    std::vector<SelBox> selr; // what of it is selected (#1704)
    std::vector<FindBox> findr; // the find bar's matches in it
    bool sameMessage(const Line& other) const
    {
        return notificationID==other.notificationID && from==other.from && text==other.text && time==other.time && senderID==other.senderID
            && sys==other.sys && hist==other.hist && emote==other.emote && self==other.self;
    }
};
struct ConversationRequest
{
    LLNotificationPtr notification;
    LLUUID conversation;
    uint64_t anchor = 0; // model row count on arrival, not a per-frame history scan
    std::string time;    // its arrival, as the log shows it (not the refresh's "now")
};

struct Action
{
    std::string label, id;
    bool operator==(const Action&) const = default;
};

// What a conversation is: nearby chat (null session) or an IM session.
struct Conv
{
    LLUUID      session; // null: nearby
    std::string name;
};

class ChatWindow;
std::vector<ChatWindow*> gChats; // every open conversations window (torn-off ones included)

bool isTornOff(const LLUUID& session, const ChatWindow* except);

class ChatWindow final : public LLNewUIWindow, public LLIMSessionObserver
{
public:
    explicit ChatWindow(const std::string& a)
    {
        mSingle = !a.empty() && a != "main";
        if (mSingle)
        {
            Conv c;
            if (a != "nearby")
                c.session.set(a, false);
            mConvs.push_back(c);
        }
        mNearbyChanged=LLNearbyChatLog::instance().addChangedCallback([this]
            { if (current().isNull()) mMessagesPending=true; });
        mIMChanged=LLIMModel::instance().addNewMsgCallback([this](const LLSD& event)
            { if (event["session_id"].asUUID()==current()) mMessagesPending=true; });
        observeSessions();
        LLAvatarTracker::instance().addObserver(&mFriends); // decision 21: a friend's rights change, the marks follow
        gChats.push_back(this);
    }

    // A friend added, removed, gone on or offline, or their rights changed: Contacts asked again next frame.
    struct FriendsChanged : public LLFriendObserver
    {
        explicit FriendsChanged(ChatWindow* w) : window(w) {}
        ChatWindow* window = nullptr;
        void changed(U32 mask) override
        {
            if (window && (mask & (LLFriendObserver::ADD | LLFriendObserver::REMOVE | LLFriendObserver::ONLINE | LLFriendObserver::POWERS)))
                window->mContactsNext = 0;
        }
    };
    ~ChatWindow() override
    {
        if (mObserving && LLIMMgr::instanceExists()) LLIMMgr::getInstance()->removeSessionObserver(this);
        LLAvatarTracker::instance().removeObserver(&mFriends);
        if (Rml::Element* rested = mRestAnchor.get(); rested && LLNewUIPerson::instance().cardFrom(rested))
            LLNewUIPerson::instance().close(); // (its row goes with the window)
        mNearbyChanged.disconnect(); mIMChanged.disconnect(); mRequestEvents.disconnect(); mLifetime.reset();
        LLNewUIMenus::instance().closeIfMenu(mShownMenu.get());
        if (auto* menu = mObjectMenu.get()) menu->die();
        if (auto* menu = mGroupMenu.get()) menu->die();
        gChats.erase(std::remove(gChats.begin(), gChats.end(), this), gChats.end());
    }

    void observeSessions()
    {
        if (!mObserving && LLIMMgr::instanceExists())
        {
            LLIMMgr::getInstance()->addSessionObserver(this);
            mObserving=true;
        }
    }
    void sessionAdded(const LLUUID&, const std::string&, const LLUUID&, bool) override { mForce=true; }
    void sessionActivated(const LLUUID&, const std::string&, const LLUUID&) override {}
    void sessionVoiceOrIMStarted(const LLUUID&) override { mForce=true; }
    void sessionRemoved(const LLUUID&) override { mForce=true; }
    void sessionIDUpdated(const LLUUID& old_session_id, const LLUUID& new_session_id) override
    {
        bool rebound=false;
        for (auto& conversation:mConvs)
            if (conversation.session==old_session_id) { conversation.session=new_session_id; rebound=true; }
        for (auto& queued:mQueued)
            if (queued.first==old_session_id) { queued.first=new_session_id; rebound=true; }
        if (rebound) { mRevision=~uint64_t(0); mForce=true; mMessagesPending=true; }
    }

    const char* rml() const override { return LLNewUIWindowDocs::kChatRml; }
    const char* model() const override { return "chat"; }
    // the line typed into; with Contacts showing, their filter (the line is not there then)
    const char* openField() const override { return mContactsOn ? "contactFilter" : "chatLine"; }
    bool        single() const { return mSingle; }
    // #703 Stream: it shows Nearby chat now (open, not minimised, not on Contacts).
    bool        showsNow(const LLUUID& session) const { return doc && doc->IsVisible() && !mMinimised && !mContactsOn && current() == session; }
    bool        showsNearbyNow() const { return doc && doc->IsVisible() && !mMinimised && !mContactsOn && current().isNull(); }
    // Open and not minimised (Enter: its line); on Contacts, its line is not there.
    bool        showing() const { return doc && doc->IsVisible() && !mMinimised; }
    // Nearby chat is on screen here (open on it, not on Contacts, folded or behind a tab): what it says is read.
    bool        seesNearby() const
    {
        LLNewUIWindows& windows = LLNewUIWindows::instance();
        return showsNearbyNow() && !windows.collapsed(this) && !windows.hiddenTab(this);
    }
    // A letter typed in the world (LetterKeysFocusChatBar): the line takes the keyboard now, laid out first if
    // it just opened, so the letter that follows lands in it.
    void        takeLineNow()
    {
        if (!doc || !doc->GetContext()) return;
        doc->GetContext()->Update(); // (a window just opened: its line laid out)
        if (Rml::Element* field = doc->GetElementById("chatLine"); field && field->IsVisible(true))
            LLNewUI::instance().takeKeyboard(field);
    }
    bool        contactsShown() const { return mContactsOn; }
    LLUUID      current() const { return mCurrent < mConvs.size() ? mConvs[mCurrent].session : LLUUID::null; }
    bool        shows(const LLUUID& s) const
    {
        return std::any_of(mConvs.begin(), mConvs.end(), [&](const Conv& c) { return c.session == s; });
    }

    void inventoryDrop(bool drop, EDragAndDropType type, void* cargo, EAcceptance* accept) override
    {
        *accept = ACCEPT_NO;
        // A rail bubble may name a different recipient from the active pane.
        // Never give an item to the active IM when dropped on another bubble
        // or on contact/permission controls.
        if (doc && doc->GetContext())
            for (auto* element=doc->GetContext()->GetHoverElement(); element; element=element->GetParentNode())
                if (element->GetId()=="col" || element->GetId()=="contactsView") return; // the column, Contacts (boards 7a-7c)
        const LLUUID sessionID = current();
        auto* session = sessionID.notNull() ? LLIMModel::instance().findIMSession(sessionID) : nullptr;
        // Match the classic one-to-one IM give branch. A person drag is an
        // invitation, not inventory, and group/nearby drops must not give items.
        if (!cargo || type == DAD_PERSON || !session || session->mType != IM_NOTHING_SPECIAL)
            return;
        LLToolDragAndDrop::handleGiveDragAndDrop(session->mOtherParticipantID, sessionID,
                                                drop, type, cargo, accept);
    }

    bool bind(Rml::DataModelConstructor& m) override
    {
        if (auto t = m.RegisterStruct<Tab>())
        {
            t.RegisterMember("name", &Tab::name);
            t.RegisterMember("person", &Tab::person);
            t.RegisterMember("unread", &Tab::unread);
            t.RegisterMember("closable", &Tab::closable);
            t.RegisterMember("avatar", &Tab::avatar);
            t.RegisterMember("pictureReady", &Tab::pictureReady);
            t.RegisterMember("online", &Tab::online);
            t.RegisterMember("offline", &Tab::offline);
            t.RegisterMember("friendFlag", &Tab::friendFlag);
            t.RegisterMember("nearby", &Tab::nearby);
            t.RegisterMember("group", &Tab::group);
            t.RegisterMember("typing", &Tab::typing);
            t.RegisterMember("initials", &Tab::initials);
            t.RegisterMember("initial", &Tab::initial);
            t.RegisterMember("disc", &Tab::disc);
            t.RegisterMember("count", &Tab::count);
        }
        m.RegisterArray<std::vector<Tab>>();
        if (auto k = m.RegisterStruct<KRow>())
        {
            k.RegisterMember("kind", &KRow::kind);
            k.RegisterMember("label", &KRow::label);
            k.RegisterMember("count", &KRow::count);
            k.RegisterMember("initial", &KRow::initial);
            k.RegisterMember("disc", &KRow::disc);
            k.RegisterMember("avatar", &KRow::avatar);
            k.RegisterMember("open", &KRow::open);
            k.RegisterMember("pictureReady", &KRow::pictureReady);
            k.RegisterMember("offline", &KRow::offline);
            k.RegisterMember("groups", &KRow::groups);
            k.RegisterMember("sel", &KRow::sel);
            k.RegisterMember("person", &KRow::person);
            k.RegisterMember("mapTip", &KRow::mapTip);
            k.RegisterMember("editTip", &KRow::editTip);
        }
        m.RegisterArray<std::vector<KRow>>();
        m.Bind("krows", &mKRows);
        if (auto r = m.RegisterStruct<SuggestRow>())
        {
            r.RegisterMember("glyph", &SuggestRow::glyph);
            r.RegisterMember("text", &SuggestRow::text);
        }
        m.RegisterArray<std::vector<SuggestRow>>();
        if (auto r = m.RegisterStruct<SpellSeg>())
        {
            r.RegisterMember("text", &SpellSeg::text);
            r.RegisterMember("bad", &SpellSeg::bad);
        }
        m.RegisterArray<std::vector<SpellSeg>>();
        m.Bind("spell", &mSpell);
        m.BindEventCallback("lineMenu", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
        {
            if (buttonOf(event) != 1) return;
            lineMenu(event);
            event.StopPropagation();
        });
        if (auto e = m.RegisterStruct<EmojiCell>())
        {
            e.RegisterMember("glyph", &EmojiCell::glyph);
            e.RegisterMember("name", &EmojiCell::name);
        }
        m.RegisterArray<std::vector<EmojiCell>>();
        m.Bind("emojis", &mEmojis);
        if (auto button = m.RegisterStruct<slnewui::ChatRequestButton>())
        {
            button.RegisterMember("name", &slnewui::ChatRequestButton::name);
            button.RegisterMember("label", &slnewui::ChatRequestButton::label);
            button.RegisterMember("disabled", &slnewui::ChatRequestButton::disabled);
        }
        m.RegisterArray<std::vector<slnewui::ChatRequestButton>>();
        if (auto b = m.RegisterStruct<SelBox>())
        {
            b.RegisterMember("x", &SelBox::x);
            b.RegisterMember("y", &SelBox::y);
            b.RegisterMember("w", &SelBox::w);
            b.RegisterMember("h", &SelBox::h);
        }
        m.RegisterArray<std::vector<SelBox>>();
        if (auto b = m.RegisterStruct<FindBox>())
        {
            b.RegisterMember("x", &FindBox::x);
            b.RegisterMember("y", &FindBox::y);
            b.RegisterMember("w", &FindBox::w);
            b.RegisterMember("h", &FindBox::h);
            b.RegisterMember("cur", &FindBox::cur);
        }
        m.RegisterArray<std::vector<FindBox>>();
        if (auto l = m.RegisterStruct<Line>())
        {
            l.RegisterMember("senderUrl", &Line::senderUrl);
            l.RegisterMember("requestId", &Line::requestId);
            l.RegisterMember("requestPresent", &Line::requestPresent);
            l.RegisterMember("requestStatus", &Line::requestStatus);
            l.RegisterMember("requestButtons", &Line::requestButtons);
            l.RegisterMember("cardTitle", &Line::cardTitle);
            l.RegisterMember("cardAvatarUrl", &Line::cardAvatarUrl);
            l.RegisterMember("cardText", &Line::cardText);
            l.RegisterMember("cardImage", &Line::cardImage);
            l.RegisterMember("cardPresent", &Line::cardPresent);
            l.RegisterMember("cardPicture", &Line::cardPicture);
            l.RegisterMember("cardIsImage", &Line::cardIsImage);
            l.RegisterMember("from", &Line::from);
            l.RegisterMember("text", &Line::text);
            l.RegisterMember("rich", &Line::rich);
            l.RegisterMember("sender", &Line::displaySender);
            l.RegisterMember("color", &Line::color);
            l.RegisterMember("friendFlag", &Line::friendFlag);
            l.RegisterMember("offline", &Line::offline);
            l.RegisterMember("avatar", &Line::avatar);
            l.RegisterMember("pictureReady", &Line::pictureReady);
            l.RegisterMember("avatarUser", &Line::avatarUser);
            l.RegisterMember("object", &Line::object);
            l.RegisterMember("groupHead", &Line::groupHead);
            l.RegisterMember("time", &Line::time);
            l.RegisterMember("sys", &Line::sys);
            l.RegisterMember("hist", &Line::hist);
            l.RegisterMember("emote", &Line::emote);
            l.RegisterMember("self", &Line::self);
            l.RegisterMember("sel", &Line::sel);
            l.RegisterMember("selr", &Line::selr);
            l.RegisterMember("findr", &Line::findr);
        }
        m.RegisterArray<std::vector<Line>>();
        if (auto a = m.RegisterStruct<Action>())
            a.RegisterMember("label", &Action::label);
        m.RegisterArray<std::vector<Action>>();
        m.RegisterArray<std::vector<std::string>>();
        m.Bind("grouped", &mGrouped);
        m.Bind("colWide", &mColWide);
        m.Bind("colW", &mColW);
        m.Bind("contactsOn", &mContactsOn);
        m.Bind("contactQuery", &mContactQuery);
        m.Bind("tipOn", &mTipOn);
        m.Bind("tipX", &mTipX);
        m.Bind("tipY", &mTipY);
        m.Bind("tipName", &mTipName);
        m.Bind("tipCap", &mTipCap);
        m.Bind("tipFriend", &mTipFriend);
        m.Bind("emojiOpen", &mEmojiOpen);
        m.Bind("emojiQuery", &mEmojiQuery);
        // the find bar (Ctrl+F): its query, "n of N", and "Search older messages" while the disk has more
        m.Bind("findOn", &mFindOn);
        m.Bind("findQuery", &mFindQuery);
        m.Bind("findLabel", &mFindLabel);
        m.Bind("findOlderOn", &mFindOlderOn);
        m.Bind("findLoading", &mFindLoading);
        m.Bind("findOlderText", &mFindOlderText);
        m.BindEventCallback("findStep", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            { if (!a.empty()) findStep(a[0].Get<int>() != 0); });
        m.BindEventCallback("closeFind", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { closeFind(); });
        m.BindEventCallback("findOlder", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { loadOlder(); });
        m.BindEventCallback("pickerWheel", [](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
            { event.StopPropagation(); }); // the picker's own scrolling, not the history's
        // A press anywhere in the panel: the emoji picker closes unless it is on the picker or its button.
        m.BindEventCallback("outside", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
        {
            if (mTipOn) { mTipOn = false; dirty("tipOn"); }
            if (!mEmojiOpen) return;
            for (auto* element = event.GetTargetElement(); element; element = element->GetParentNode())
                if (element->GetId() == "emojiPicker" || element->GetId() == "emojiBtn") return;
            mEmojiOpen = false; dirty("emojiOpen");
        });
        m.BindEventCallback("openContacts", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { showContacts(true); });
        m.BindEventCallback("contactSection", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& a)
        {
            event.StopPropagation();
            if (a.empty()) return;
            const int row = a[0].Get<int>();
            if (row < 0 || size_t(row) >= mKSections.size()) return;
            switch (mKSections[size_t(row)])
            {
            case slchat::Section::Online: mKView.onlineOpen = !mKView.onlineOpen; break;
            case slchat::Section::Groups: mKView.groupsOpen = !mKView.groupsOpen; break;
            case slchat::Section::Offline: mKView.offlineOpen = !mKView.offlineOpen; break;
            default: return;
            }
            mContactsNext = 0;
        });
        m.BindEventCallback("contactMore", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
            { mKView.allGroups = true; mContactsNext = 0; });
        m.BindEventCallback("contactOpen", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
            { if (!a.empty()) openContact(a[0].Get<int>()); });
        // a row's Message button: its conversation (as a click on the row: Contacts' first action)
        m.BindEventCallback("contactMessage", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& a)
            { event.StopPropagation(); if (!a.empty()) openContact(a[0].Get<int>()); });
        m.BindEventCallback("contactMenu", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& a)
        {
            // the row's right press, or its more button (a click on it is not the row's)
            const bool more = event.GetType() == "click";
            if (a.empty() || (!more && buttonOf(event) != 1)) return;
            event.StopPropagation();
            contactMenu(a[0].Get<int>(), event);
        });
        m.BindEventCallback("groupsMenu", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
        {
            event.StopPropagation(); // not a fold of the section
            std::vector<LLNewUIMenus::Action> rows(3);
            rows[0].label = "Join a group..."; rows[0].run = [] { LLGroupActions::search(); };
            rows[1].label = "Create a group..."; rows[1].run = [] { LLGroupActions::createGroup(); };
            rows[2].label = "Group titles"; rows[2].run = [] { LLFloaterReg::showInstance("fs_group_titles"); };
            showMenuAt(std::move(rows), event);
        });
        m.BindEventCallback("emojiToggle", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
        {
            mEmojiOpen = !mEmojiOpen;
            if (mEmojiOpen) { mEmojiPrev = "\x01"; refreshEmoji(); }
            dirty("emojiOpen");
        });
        m.BindEventCallback("emojiPick", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
            { if (!a.empty()) pickEmoji(a[0].Get<int>()); });
        m.BindEventCallback("railMenu", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& args)
        {
            if (buttonOf(event) != 1 || args.empty()) return;
            const int index = args[0].Get<int>();
            if (index < 0 || size_t(index) >= mConvs.size() || !doc) return;
            const LLUUID sessionID = mConvs[size_t(index)].session;
            auto* session = LLIMModel::instance().findIMSession(sessionID);
            if (!session) return; // Nearby is not a leaveable IM.
            LLMenuGL* menu = nullptr;
            if (session->isP2PSessionType() && slnewui::avatarPresentationAllowed(session->mOtherParticipantID))
            {
                menu = avatarMenuFor(session->mOtherParticipantID);
            }
            else if (session->isGroupSessionType())
            {
                if (auto* old = mGroupMenu.get()) old->die();
                mGroupMenu.markDead();
                menu = llCreateGroupContextMenu(sessionID);
                if (menu) mGroupMenu = menu->getHandle();
            }
            if (!menu)
            {
                if (auto* old = mGroupMenu.get()) old->die();
                mGroupMenu.markDead();
                LLMenuGL::Params params;
                menu = LLUICtrlFactory::create<LLMenuGL>(params);
                if (!menu) return;
                mGroupMenu = menu->getHandle();
            }
            mShownMenu = menu->getHandle();
            auto* context = doc->GetContext();
            const float density = context->GetDensityIndependentPixelRatio();
            const int right = std::max(8, int((context->GetDimensions().x-event.GetParameter<int>("mouse_x",0))/density));
            const int top = std::max(0,int(event.GetParameter<int>("mouse_y",0)/density));
            const std::weak_ptr<char> life=mLifetime;
            LLNewUIMenus::instance().showClassicPopup(menu,right,top,"Close conversation",[this,life,sessionID]
            {
                if (life.expired()) return;
                for (size_t i=0;i<mConvs.size();++i)
                    if (mConvs[i].session==sessionID) { closeConversation(i); break; }
            });
            event.StopPropagation();
        });
        m.BindEventCallback("searchResident", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { findResident(); });
        m.BindEventCallback("requestReply", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& args)
        {
            event.StopPropagation();
            if (args.size()!=2) return;
            const std::string id=args[0].Get<Rml::String>(), name=args[1].Get<Rml::String>();
            for (auto& line:mLines)
                if (line.requestId==id && line.request && line.request->isActive())
                {
                    for (const auto& button:line.requestButtons)
                        if (button.name==name)
                        {
                            if (button.disabled) return;
                            break;
                        }
                    // A responder can close UI or remove the model row. Keep the
                    // notification alive through dispatch and recheck our lifetime.
                    const auto request=line.request;
                    const std::weak_ptr<char> life=mLifetime;
                    const LLUUID notificationID=line.notificationID;
                    if (request->getName()=="GroupNotice")
                    {
                        if(name=="__group_show" || name=="__group_ok")
                            LLToastGroupNotifyPanel::respondInline(notificationID,name=="__group_show");
                    }
                    else slnewui::respondChatRequest(*request,name);
                    if(life.expired()) return;
                    mNext=0; mForce=true;
                    refreshRequests(); // immediately reflect response/repost before a second click
                    break;
                }
        });
        m.BindEventCallback("cardOpen", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& args)
        {
            if (!args.empty())
            {
                const int index = args[0].Get<int>();
                if (index >= 0 && size_t(index) < mLines.size())
                {
                    auto& line = mLines[size_t(index)];
                    slnewui::openChatCard(line.cardRef, presentationChat(line));
                    mNext = 0;
                }
            }
            event.StopPropagation();
        });
        m.BindEventCallback("messageMenu", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& args)
        {
            if (buttonOf(event) == 0) // where a selection drag starts (its scrolling past the log's edges)
            {
                const float x = event.GetParameter<float>("mouse_x", 0.f), y = event.GetParameter<float>("mouse_y", 0.f);
                // a second and third press in place: a double click takes a word, a triple the line (#1704)
                const F64   now  = LLTimer::getTotalSeconds();
                const float near4 = 4.f * (doc && doc->GetContext() ? doc->GetContext()->GetDensityIndependentPixelRatio() : 1.f);
                mClicks = now - mClickAt < 0.45 && std::fabs(x - mSelPressX) <= near4 && std::fabs(y - mSelPressY) <= near4 ? mClicks + 1 : 1;
                mClickAt = now;
                mSelPressX = x;
                mSelPressY = y;
                mSelPressKnown = true;
                return;
            }
            if (buttonOf(event) != 1 || args.empty()) return;
            const int index = args[0].Get<int>();
            if (index < 0 || size_t(index) >= mLines.size() || !doc || !doc->GetContext()) return;
            const Line& line = mLines[size_t(index)];
            if (line.sel)
            {
                // a right press on the selection: Copy (as Ctrl+C)
                std::vector<LLNewUIMenus::Action> rows(1);
                rows[0].label = "Copy";
                const std::weak_ptr<char> life = mLifetime;
                rows[0].run = [this, life] { if (!life.expired()) copySelection(); };
                showMenuAt(std::move(rows), event);
                event.StopPropagation();
                return;
            }
            if (line.namesFiltered) return;
            const auto link = slnewui::chatCardRef(slnewui::chatLinkAt(event.GetTargetElement(), event.GetCurrentElement()));
            LLUUID replyID;
            LLMenuGL* menu = nullptr;
            if (link.kind == slnewui::ChatCardKind::Avatar)
            {
                menu = avatarMenuFor(link.id);
                replyID = link.id;
            }
            else if (line.senderID.isNull())
            {
                // a friend's online / offline line (a system line, no sender): that friend's menu (IM,
                // Profile, ...), as on their name; nothing for any other system line or a hidden name
                const LLUUID friendID = slNewUIStreamPresencePerson(line.text);
                if (friendID.isNull() || friendID == gAgentID || !slnewui::avatarPresentationAllowed(friendID)) return;
                menu    = avatarMenuFor(friendID);
                replyID = friendID;
            }
            else if (line.object)
            {
                if (auto* previous = mObjectMenu.get()) previous->die();
                mObjectMenu.markDead();
                const auto query = LLURI(line.senderUrl).queryMap();
                LLSD data; data["object_id"] = line.senderID; data["name"] = line.sender;
                data["owner_id"] = query["owner"].asUUID();
                data["slurl"] = LLWeb::escapeURL(query["slurl"].asString());
                menu = LLViewerChat::createObjectContextMenu(data, line.senderID, line.sender);
                if (menu) mObjectMenu = menu->getHandle();
            }
            else if (line.avatarUser && slnewui::avatarPresentationAllowed(line.senderID))
            {
                menu = avatarMenuFor(line.senderID);
                replyID = line.senderID;
            }
            if (!menu) return;
            mShownMenu = menu->getHandle();
            auto* context = doc->GetContext();
            const float density = context->GetDensityIndependentPixelRatio();
            const int right = std::max(8, int((context->GetDimensions().x - event.GetParameter<int>("mouse_x", 0)) / density));
            const int top = std::max(0, int(event.GetParameter<int>("mouse_y", 0) / density));
            const std::weak_ptr<char> life = mLifetime;
            LLNewUIMenus::instance().showClassicPopup(menu, right, top, replyID.notNull() ? "Reply to" : "", replyID.notNull() ? std::function<void()>([this, life, replyID, replySession = current()]
            {
                if (life.expired() || !slnewui::avatarPresentationAllowed(replyID)) return;
                LLAvatarNameCache::get(replyID, [this, life, replySession](const LLUUID& id, const LLAvatarName&)
                {
                    if (life.expired() || current() != replySession || !slnewui::avatarPresentationAllowed(id)) return;
                    const auto displayName = slnewui::newuiAvatarSortName(id);
                    if (displayName.empty()) return;
                    const std::string mention = "@" + displayName + " ";
                    if (mention.size() + mLine.size() > 1022) return;
                    mLine += mention; dirty("line"); focusCompose(true);
                });
            }) : std::function<void()>{});
            event.StopPropagation();
        });
        m.BindEventCallback("chatLink", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&)
            {
                if (mSelDragged) return; // the end of a selection drag, not a click on a link
                for (auto* t = e.GetTargetElement(); t; t = t->GetParentNode())
                { const auto url = t->GetAttribute<Rml::String>("chat-url", "");
                  if (url.empty()) continue;
                  // a sender's name: the person card under it (task 20, rule 7.9); else the classic link action
                  const auto ref = slnewui::chatCardRef(url);
                  if (!(t->IsClassSet("from") && ref.kind == slnewui::ChatCardKind::Avatar &&
                        LLNewUIPerson::instance().openCard(ref.id, t, false, 0.f, slperson::List::Chat)))
                      LLUrlAction::clickAction(url, false);
                  e.StopPropagation(); break; } });
        m.BindEventCallback("cardPointer", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
        {
            mCardPointerX = event.GetParameter<float>("mouse_x", 0);
            mCardPointerY = event.GetParameter<float>("mouse_y", 0);
            mHoverCardPositionFrames = 2;
        });
        m.Bind("tabs", &mTabs);
        m.Bind("current", &mCurrentInt);
        m.Bind("single", &mSingle);
        m.Bind("peer", &mPeer);
        m.Bind("msgs", &mLines);
        m.Bind("thumbTop", &mHistoryThumb.top);
        m.Bind("thumbH", &mHistoryThumb.height);
        m.Bind("older", &mOlder);
        m.Bind("olderText", &mOlderText);
        m.Bind("chatFont", &mChatFont);
        m.Bind("newerText", &mNewerText);
        m.BindEventCallback("toNewest", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&)
        {
            e.StopPropagation();
            scrollBy(-int(mBack)); // the newest lines, the view following them again
        });
        m.Bind("emptyText", &mEmptyText);
        m.Bind("stamps", &mStamps);
        m.Bind("typing", &mTyping);
        m.Bind("line", &mLine);
        m.Bind("hint", &mHint);
        m.Bind("suggestRows", &mSuggestRows);
        m.Bind("suggestAt", &mSuggestAt);
        m.BindEventCallback("pick", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            { if (!a.empty()) { showContacts(false); select(size_t(a[0].Get<int>())); focusCompose(true); } });
        m.BindEventCallback("closeTab", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                e.StopPropagation(); // not a pick of the tab under it
                                if (!a.empty()) closeConversation(size_t(a[0].Get<int>()));
                            });
        m.BindEventCallback("scroll", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                if (a.empty()) return;
                                scrollDp(slchat::wheelDp(a[0].Get<float>()));
                            });
        m.BindEventCallback("historyPage", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&)
                            {
                                if (buttonOf(e) != 0 || e.GetTargetElement()->GetId() == "historyThumb") return;
                                float x, y, width, height;
                                if (pointerIn(e, "historyBar", x, y, width, height))
                                    scrollBy(y < height * mHistoryThumb.top / 100.f ? 10 : -10);
                            });
        m.BindEventCallback("complete", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            { if (!a.empty()) complete(size_t(a[0].Get<int>())); });
        return true;
    }

    bool showing(const std::string& a) const override { return a == "contacts" && mContactsOn; }

    void reveal(const std::string& a) override
    {
        if (a.empty() || a == "main")
            return;
        if (a == "contacts")
        {
            showContacts(true);
            return;
        }
        LLUUID s;
        if (a != "nearby")
            s.set(a, false);
        rebuildTabs();
        for (size_t i = 0; i < mConvs.size(); ++i)
            if (mConvs[i].session == s)
            {
                showContacts(false);
                select(i);
            }
    }

    void mediaChanged() override { mNext = 0; }

    bool sync(F64 now) override
    {
        updateColumn();
        updateTip(now);
        updateRest(now);
        updateHoverCard(now);
        if(doc && mRequestLayoutFrames>0)
        {
            --mRequestLayoutFrames;
            if(slnewui::sizeConversationRequestButtons(doc)) changed=true;
        }
        // Framework deactivation covers clicks in other native/classic windows or the world.
        if (mEmojiOpen && !active) { mEmojiOpen = false; dirty("emojiOpen"); }
        if (mEmojiOpen && mEmojiQuery != mEmojiPrev) refreshEmoji();
        observeSessions();
        observeRequests();
        // Initialization can finish without a new-message event. This queue is capped
        // at 32 and empty normally; release it at the next capture, not the poll.
        if (!mQueued.empty()) flushQueued();
        // Same model events as classic chat. Consume before the slower metadata poll,
        // so own echo and incoming lines reach the next UI capture without a timer.
        if (mMessagesPending)
        {
            mMessagesPending=false;
            refreshMessages(false);
        }
        updateHistoryThumb(); // layout/resize may change the visible message estimate
        settleScroll();
        if (mSelOn || std::any_of(mLines.begin(), mLines.end(), [](const Line& l) { return !l.selr.empty(); }))
            selectionBoxes(); // #1704 (from the last layout)
        if (mLine != mTypedSeen) // (every frame: a space typed fast is not missed)
        {
            autoReplace(mTypedSeen);
            spellCheck();
            mTypedSeen = mLine;
        }
        followFieldScroll();
        if (mFindOn) syncFind(now);

        if (mFieldNeedsFocus && doc)
            if (auto* field = doc->GetElementById("chatLine"))
            { if (field->IsVisible(true) && field->Focus()) mFieldNeedsFocus = false; }
        if (mContactsOn && (mContactQuery != mContactPrev || now >= mContactsNext))
        { refreshContacts(); mContactsNext = now + 1.0; }
        if (now < mNext && !mForce)
            return false;
        mNext  = now + kRefresh;
        const auto linkValue = LLUIColorTable::instance().getColor("HTMLLinkColor").get();
        static LLCachedControl<U32> linkTheme(gSavedSettings, "UIKitTheme", 0u);
        const auto linkColor = LLNewUIKit::chatColor({linkValue.mV[0], linkValue.mV[1], linkValue.mV[2], linkValue.mV[3]},
            U32(linkTheme) == 1 ? LLNewUIKit::Theme::Light : LLNewUIKit::Theme::Dark);
        if (mLinkColor != linkColor) { mLinkColor = linkColor; mRevision = ~uint64_t(0); }
        mForce = false;
        static LLCachedControl<U32> layout(gSavedSettings, "UINewChatLayout", 0u);
        if (mGrouped != (U32(layout) != 0u))
        {
            mGrouped = U32(layout) != 0u;
            dirty("grouped");
            mRevision = ~uint64_t(0);
        }
        static LLCachedControl<S32> chat_font(gSavedSettings, "ChatFontSize", 1);
        if (const int font = std::clamp(int(chat_font), 0, 2); font != mChatFont)
        {
            mChatFont = font; // the classic log's chat font size: small, medium, big
            dirty("chatFont");
        }
        static LLCachedControl<bool> show_time(gSavedSettings, "IMShowTime", true);
        if (mStamps != bool(show_time))
        {
            mStamps = show_time;
            dirty("stamps");
        }
        if (!rebuildTabs() && mSingle && mConvs.empty())
        {
            LLNewUIWindows::instance().close(this); // its conversation ended
            return true;
        }
        updateHeader(); // connected-region Zoom availability can change without new messages
        refreshMessages(false);
        refreshPresentation();
        typingState(now);
        // The other side typing, under a one-to-one IM (the classic IM window's "[NAME] is typing...").
        std::string typing;
        if (LLIMModel::LLIMSession* session = current().notNull() ? LLIMModel::instance().findIMSession(current()) : nullptr;
            session && session->isP2PSessionType() && session->mRemoteTyping.active(LLTimer::getTotalSeconds()) && slnewui::avatarPresentationAllowed(session->mOtherParticipantID))
        {
            LLStringUtil::format_map_t args;
            args["[NAME]"] = slnewui::newuiAvatarName(session->mOtherParticipantID);
            typing = LLTrans::getString("IM_typing_start_string", args);
        }
        if (typing != mTyping)
        {
            mTyping = typing;
            dirty("typing");
        }
        // ...and in the header after the conversation's name (not while Contacts names the panel)
        setHeadStatus(!typing.empty() && !mContactsOn ? std::string("typing\xE2\x80\xA6") : std::string());
        if (mLine != mShortcodeSeen)
        {
            mShortcodeSeen = mLine;
            shortcodes();
        }
        if (mLine != mGestureSeen)
        {
            mGestureSeen = mLine;
            gestureTriggers();
        }
        if (mSuggestStale && mSuggestInsert.empty() && !mSuggestGesture)
            suggestNames(false);
        return false; // dirty() marks changes
    }

    bool wantsDrag(Rml::Element* hover) override
    {
        mDrag = DragKind::None;
        for (Rml::Element* e = hover; e && e != doc; e = e->GetParentNode())
        {
            // the column's handle (7a, 7b): a click toggles, a drag sets the width (dragEnd)
            if (e->GetId() == "colHandle")
            {
                mDrag = DragKind::Handle;
                mHandleColumn = column();
                mHandleDx = 0.f;
                mHandleDragged = false;
                return true;
            }
            // a line of the log: the selection starts there once the pointer moves past 3 dp (a click stays a
            // click: a link, a name, a card)
            if (e->IsClassSet("msg"))
            {
                const int index = e->GetAttribute<int>("line-index", -1);
                if (index < 0 || size_t(index) >= mLines.size()) return false;
                mDrag = DragKind::Select;
                mSelPress = mLines[size_t(index)].historyIndex;
                mSelDragged = false;
                return true;
            }
            if (e->GetId() == "historyThumb")
            {
                mDrag = DragKind::Thumb;
                mHistoryDragBack = mBack;
                mHistoryDragThumb = mHistoryThumb;
                Rml::Element* bar = doc->GetElementById("historyBar");
                mHistoryDragHeight = bar ? bar->GetClientHeight() / doc->GetContext()->GetDensityIndependentPixelRatio() : 0.f;
                return mHistoryDragHeight > 0.f;
            }
        }
        return false;
    }

    void dragMove(S32 dx, S32 dy) override
    {
        if (mDrag == DragKind::Handle)
        {
            mHandleDx = float(dx);
            mHandleDragged |= slchat::pastDrag(float(dx), float(dy));
            if (mHandleDragged)
            {
                // follows the pointer while dragged (the width is stored when it is let go)
                const float w = std::clamp(slchat::columnWidth(mHandleColumn) + mHandleDx, slchat::kColumnCollapsedDp, slchat::kColumnMaxDp);
                if (w != mColW) { mColW = w; mColWide = w >= slchat::kExpandAtDp; dirty("colW"); dirty("colWide"); }
            }
            return;
        }
        if (mDrag == DragKind::Select)
        {
            if (!mSelDragged && !slchat::pastDrag(float(dx), float(dy))) return;
            if (!mSelDragged)
            {
                // from the character pressed (#1704)
                mSelDragged = true; mSelAnchor = mSelPress; mSelAnchorAt = 0; mSelAnchorBody.clear(); mSelOn = true;
                if (mSelPressKnown) textPointAt(mSelPressX, mSelPressY, mSelAnchor, mSelAnchorAt, mSelAnchorBody);
                mSelFocus = mSelAnchor; mSelFocusAt = mSelAnchorAt; mSelFocusBody = mSelAnchorBody;
            }
            // to the character under the pointer (above or below the log: autoScrollSelection)
            if (mSelPressKnown)
            {
                const float density = LLNewUIWindows::instance().density();
                textPointAt(mSelPressX + float(dx) * density, mSelPressY - float(dy) * density, mSelFocus, mSelFocusAt, mSelFocusBody);
            }
            markSelection();
            autoScrollSelection(dy); // (called each frame while held, the pointer resting or not)
            return;
        }
        if (mDrag != DragKind::Thumb) return;
        const size_t back = slwin::historyDragBack(mHistoryDragBack, dy, mHistoryDragHeight, mHistoryDragThumb, mHistoryTotal);
        if (back != mBack)
        {
            mBack = back;
            refreshMessages(false);
        }
    }

    void dragEnd() override
    {
        const DragKind drag = mDrag;
        mDrag = DragKind::None;
        mAutoScroll = {};
        mSelPressKnownAtEnd = mSelPressKnown;
        mSelPressKnown = false;
        if (drag == DragKind::Handle)
        {
            const slchat::Column c = slchat::afterHandle(mHandleColumn, mHandleDx, mHandleDragged, panelWidth());
            gSavedPerAccountSettings.setBOOL("UINewConversationRailExpanded", c.expanded);
            gSavedPerAccountSettings.setF32("UINewChatColumnWidth", c.width);
            updateColumn();
            return;
        }
        if (drag == DragKind::Select && !mSelDragged && mClicks >= 2 && mSelPressKnownAtEnd)
        {
            // a double click takes the word there, a triple the whole line with its time and name (#1704)
            uint64_t line = mSelPress; int at = 0; LLWString body;
            if (textPointAt(mSelPressX, mSelPressY, line, at, body))
            {
                size_t from = 0, to = body.size();
                if (mClicks == 2)
                    slchat::wordAround(std::u32string(body.begin(), body.end()), size_t(std::max(at, 0)), from, to);
                mSelAnchor = mSelFocus = line;
                mSelAnchorAt = mClicks == 2 ? int(from) : slchat::kHead;
                mSelFocusAt  = int(to);
                mSelAnchorBody = mSelFocusBody = body;
                mSelOn = mClicks == 2 ? from < to : true;
                markSelection();
            }
        }
        else if (drag == DragKind::Select && !mSelDragged && mSelOn)
        {
            // a click in the log ends a selection
            mSelOn = false;
            markSelection();
        }
    }

    bool onReturn(Rml::Element* field, MASK mask) override
    {
        if (field && field->GetId() == "contactFilter")
        {
            if (mask == MASK_SHIFT && contactCardKey()) return true; // decision 21: the chosen friend's card
            // the row chosen with Up / Down, else the first friend or group
            int row = mKSelected;
            for (size_t i = 0; row < 0 && i < mKRows.size(); ++i)
                if (mKRows[i].kind == int(slchat::RowKind::Friend) || mKRows[i].kind == int(slchat::RowKind::Group)) row = int(i);
            openContact(row);
            return true;
        }
        if (field && field->GetId() == "emojiSearch")
        {
            if (!mEmojis.empty()) pickEmoji(0);
            return true;
        }
        if (field && field->GetId() != "chatLine") return false;
        if (!mSuggestInsert.empty() && !mSuggest.empty() && mask == MASK_NONE) { complete(size_t(mSuggestAt)); return true; } // an emoji suggestion: Enter takes the chosen one
        if (mSuggestGesture && size_t(mSuggestAt) < mSuggest.size() && mask == MASK_NONE)
        {
            // a gesture's trigger: Enter sends the chosen one, so it plays at once (the classic field's completion)
            setLine(mSuggest[size_t(mSuggestAt)]);
            mSuggestGesture = false;
            setSuggest({});
        }
        sendLine(mask);
        return true;
    }

    bool onFieldKey(Rml::Element* field, KEY key, MASK mask) override
    {
        // Ctrl+F in any of the panel's fields: the find bar (its field, the query selected)
        if (SLKeyCommands::instance().matches("chat_search", key, mask))
        {
            openFind();
            return true;
        }
        if (field && field->GetId() == "chatFind")
        {
            // Enter the next older match, Shift+Enter the next newer, Esc closes the bar; the rest are the field's
            const bool newer = (mask & MASK_SHIFT) != 0;
            if (key == KEY_RETURN && !(mask & (MASK_CONTROL | MASK_ALT))) { findStep(!newer); return true; }
            if (key == KEY_ESCAPE && mask == MASK_NONE) { closeFind(); return true; }
            return false;
        }
        if (field && field->GetId() == "contactFilter")
        {
            if (key == KEY_ESCAPE && mask == MASK_NONE) { showContacts(false); return true; }
            if ((key == KEY_UP || key == KEY_DOWN) && mask == MASK_NONE)
            {
                // the friend and group rows, in order; the chosen one revealed in the list, not the history
                std::vector<int> rows;
                for (size_t i = 0; i < mKRows.size(); ++i)
                    if (mKRows[i].kind == int(slchat::RowKind::Friend) || mKRows[i].kind == int(slchat::RowKind::Group)) rows.push_back(int(i));
                if (rows.empty()) return true;
                auto at = std::find(rows.begin(), rows.end(), mKSelected);
                const size_t n = rows.size();
                const size_t next = at == rows.end() ? (key == KEY_DOWN ? 0 : n - 1) : (size_t(at - rows.begin()) + (key == KEY_DOWN ? 1 : n - 1)) % n;
                selectContact(rows[next]);
                try
                {
                    if (doc)
                        if (auto* row = doc->GetElementById("contactOption-" + std::to_string(mKSelected)))
                            row->ScrollIntoView({ Rml::ScrollAlignment::Nearest, Rml::ScrollAlignment::Nearest,
                                                  Rml::ScrollBehavior::Instant, Rml::ScrollParentage::Closest });
                }
                catch (const std::bad_alloc&) { /* Enter still opens the chosen row */ }
                return true;
            }
            return false;
        }
        if (field && field->GetId() == "emojiSearch")
        {
            if (key == KEY_ESCAPE && mask == MASK_NONE) { mEmojiOpen = false; dirty("emojiOpen"); focusCompose(); return true; }
            return false;
        }
        if (key == KEY_ESCAPE && mask == MASK_NONE && mEmojiOpen) { mEmojiOpen = false; dirty("emojiOpen"); return true; }
        // Ctrl+C with nothing selected in the field: the log's selected lines (classic chat copies its history's selection)
        if (key == 'C' && mask == MASK_CONTROL && mSelOn)
        {
            int from = 0, to = 0;
            if (auto* input = dynamic_cast<Rml::ElementFormControlInput*>(field)) input->GetSelection(&from, &to, nullptr);
            if (from == to) { copySelection(); return true; }
        }
        if (key == KEY_TAB && mask == MASK_NONE)
        {
            if (!mSuggest.empty())
            {
                complete(size_t(mSuggestAt));
                return true;
            }
            const std::string before = mLine;
            suggestNames(true);
            // Nothing to complete: Tab moves the focus on, as in any field.
            return mLine != before || !mSuggest.empty();
        }
        if (key == KEY_ESCAPE && !mSuggest.empty())
        {
            mSuggestGesture = false;
            mSuggestInsert.clear();
            setSuggest({});
            return true;
        }
        if ((key == KEY_UP || key == KEY_DOWN) && mask == MASK_NONE && !mSuggest.empty())
        {
            // the suggestions open (":hea", a name): Up / Down choose among them; Enter or Tab takes it
            const int n = int(mSuggest.size());
            mSuggestAt  = (mSuggestAt + (key == KEY_DOWN ? 1 : n - 1)) % n;
            dirty("suggestAt");
            return true;
        }
        if ((key == KEY_UP || key == KEY_DOWN) && mask == MASK_NONE && !mSent.empty())
        {
            // The lines sent before (as the chat bar's history). What was being typed is kept: Down past
            // the newest line brings it back, and Down with no history step taken changes nothing.
            if (key == KEY_DOWN && mSentAt < 0)
                return true;
            if (key == KEY_UP && mSentAt < 0)
                mDraft = mLine;
            if (key == KEY_UP)
                mSentAt = mSentAt <= 0 ? int(mSent.size()) - 1 : mSentAt - 1;
            else
                mSentAt = mSentAt >= int(mSent.size()) - 1 ? -1 : mSentAt + 1;
            setLine(mSentAt < 0 ? mDraft : mSent[size_t(mSentAt)]);
            if (mSentAt < 0)
                mDraft.clear();
            caretToEnd();
            return true;
        }
        if ((key == KEY_PAGE_UP || key == KEY_PAGE_DOWN) && mask == MASK_NONE)
        {
            scrollBy(key == KEY_PAGE_UP ? 10 : -10);
            return true;
        }
        if (mask == MASK_ALT && (key == KEY_LEFT || key == KEY_RIGHT) && !mConvs.empty())
        {
            // Alt+Left / Right: the previous / next conversation (the classic container's keys).
            const size_t n = mConvs.size();
            select(key == KEY_LEFT ? (mCurrent + n - 1) % n : (mCurrent + 1) % n); focusCompose(true);
            return true;
        }
        if (!mSuggest.empty())
            mSuggestStale = true; // typing on: the candidates follow (next refresh)
        return false;
    }

    bool onKey(KEY key, MASK mask) override
    {
        if (SLKeyCommands::instance().matches("chat_search", key, mask))
        {
            openFind();
            return true;
        }
        if (key == KEY_ESCAPE && mask == MASK_NONE && mFindOn) // (the bar first, as a popover: rule 2.7)
        {
            closeFind();
            return true;
        }
        if (key == 'C' && mask == MASK_CONTROL && mSelOn)
        {
            copySelection();
            return true;
        }
        if ((key == KEY_PAGE_UP || key == KEY_PAGE_DOWN) && mask == MASK_NONE)
        {
            scrollBy(key == KEY_PAGE_UP ? 10 : -10);
            return true;
        }
        return false;
    }

    bool onTest(const LLSD& args) override
    {
        rebuildTabs();
        if (args.has("tab"))
            select(size_t(std::max(0, args["tab"].asInteger())));
        if (args.has("line"))
        {
            setLine(args["line"].asString());
            suggestNames(false);
        }
        if (args["send"].asBoolean())
            sendLine(MASK_NONE);
        mForce = true;
        return true;
    }

    // The panel's ⋯ (decision 6, boards 7a-7c show only ⋯ and ✕): the conversation's actions (what the
    // header's buttons were: Zoom in, Profile, Offer teleport, Pay / Group info), Pop out / Dock, and the
    // log's layout, above the framework's where-it-lives rows.
    std::vector<WhereRow> whereRows() override
    {
        std::vector<WhereRow> rows;
        const std::weak_ptr<char> life = mLifetime;
        if (!mContactsOn)
            for (const Action& a : mActs)
            {
                WhereRow r;
                r.label = a.label == "Pop out" ? "Pop out this conversation" : a.label;
                r.run   = [this, life, id = a.id] { if (!life.expired()) runAction(id); };
                rows.push_back(std::move(r));
            }
        WhereRow grouped;
        grouped.label = "Group lines by sender";
        grouped.check = true;
        grouped.on    = mGrouped;
        grouped.run   = [] { gSavedSettings.setU32("UINewChatLayout", gSavedSettings.getU32("UINewChatLayout") == 0u ? 1u : 0u); };
        rows.push_back(std::move(grouped));
        return rows;
    }

    void onClosed() override
    {
        LLNewUIMenus::instance().closeIfMenu(mShownMenu.get());
        if (mTypingSent)
            setTyping(false);
    }

private:
    // ---- conversations ----
    // The tabs from the models: nearby first, then the IM sessions (in the model's order); torn-off
    // ones live in their own windows. False when this (torn-off) window's conversation is gone.
    // The classic Sort by (ConversationSortOrder, ConversationsNearbyChatAtTop): each conversation's last
    // activity and the order it was opened in, kept here as the classic conversation items keep them.
    void sortConversations(std::vector<Conv>& convs)
    {
        const F64 now = LLTimer::getTotalSeconds();
        std::vector<std::pair<slchat::Session, Conv>> keyed;
        keyed.reserve(convs.size());
        for (const auto& c : convs)
        {
            Activity& act = mActivity[c.session];
            if (!act.opened) act.opened = ++mOpenedCount;
            slchat::Session k;
            k.name = c.name;
            k.opened = act.opened;
            if (c.session.isNull())
            {
                k.type = 2;
                const uint64_t rev = LLNearbyChatLog::instance().revision();
                if (act.seen && rev != act.count) act.time = now;
                act.count = rev; act.seen = true;
            }
            else if (auto* session = LLIMModel::instance().findIMSession(c.session))
            {
                k.type = session->isP2PSessionType() ? 3 : session->isGroupSessionType() ? 5 : 4;
                const uint64_t count = session->mMsgs.size();
                if (act.seen && count != act.count) act.time = now;
                else if (!act.seen && !session->mMsgs.empty() && session->mMsgs.back().mTimestamp)
                    act.time = F64(session->mMsgs.back().mTimestamp); // its newest line's time, as the classic item
                act.count = count; act.seen = true;
            }
            k.time = act.time;
            k.hasTime = act.time > 0.1;
            keyed.emplace_back(std::move(k), c);
        }
        static LLCachedControl<U32> order(gSavedSettings, "ConversationSortOrder", 131073);
        static LLCachedControl<bool> nearbyTop(gSavedSettings, "ConversationsNearbyChatAtTop", false);
        const unsigned by = slchat::sessionOrderOf(order);
        std::stable_sort(keyed.begin(), keyed.end(), [&](const auto& x, const auto& y) { return slchat::sessionBefore(x.first, y.first, by, nearbyTop); });
        for (size_t i = 0; i < convs.size(); ++i) convs[i] = std::move(keyed[i].second);
    }

    bool rebuildTabs()
    {
        std::vector<Conv> convs;
        if (mSingle)
        {
            if (mConvs.empty())
                return false;
            Conv c = mConvs[0];
            if (c.session.notNull())
            {
                LLIMModel::LLIMSession* s = LLIMModel::instance().findIMSession(c.session);
                if (!s)
                {
                    mConvs.clear();
                    return false;
                }
                c.name = s->isP2PSessionType() ? slnewui::newuiAvatarName(s->mOtherParticipantID) : s->mName;
            }
            else
                c.name = "Nearby chat";
            convs.push_back(c);
        }
        else
        {
            if (!isTornOff(LLUUID::null, this))
                convs.push_back({ LLUUID::null, "Nearby chat" });
            for (const auto& [id, session] : LLIMModel::instance().mId2SessionMap)
                if (session && convs.size() < kMaxTabs && !isTornOff(id, this))
                    convs.push_back({ id, session->isP2PSessionType() ? slnewui::newuiAvatarName(session->mOtherParticipantID) : session->mName });
            sortConversations(convs);
        }
        // Keep the current conversation selected across changes.
        const LLUUID cur   = current();
        const bool   had   = !mConvs.empty();
        bool         same  = convs.size() == mConvs.size();
        for (size_t i = 0; same && i < convs.size(); ++i)
            same = convs[i].session == mConvs[i].session && convs[i].name == mConvs[i].name;
        if (!same)
        {
            mConvs.swap(convs);
            size_t pick = 0;
            for (size_t i = 0; i < mConvs.size(); ++i)
                if (mConvs[i].session == cur)
                    pick = i;
            if (mCurrent != pick || !had)
            {
                mCurrent  = pick;
                mRevision = ~0ull;
                mBack     = 0;
                mBackPx = 0.f; mBackDeficit = 0.f;
            }
            mCurrentInt = int(mCurrent);
            dirty("current");
            updateHeader();
        }
        // Tabs and their unread counts (the current one is read while shown).
        std::vector<Tab> tabs;
        for (size_t i = 0; i < mConvs.size(); ++i)
        {
            Tab t;
            t.name     = mConvs[i].name;
            t.closable = mConvs[i].session.notNull();
            t.nearby = !t.closable;
            t.initials = slchat::initials(t.name, 2);
            t.initial  = slchat::initials(t.name, 1);
            if (auto* session = LLIMModel::instance().findIMSession(mConvs[i].session))
            {
                t.group = !session->isP2PSessionType();
                if (session->isP2PSessionType())
                {
                    const auto state = slnewui::avatarNameState(session->mOtherParticipantID);
                    t.friendFlag=state.friendFlag; t.offline=state.offline;
                    if (LLAvatarActions::isFriend(session->mOtherParticipantID) && slnewui::avatarPresentationAllowed(session->mOtherParticipantID))
                        t.person = session->mOtherParticipantID.asString(); // (decision 21: its card on a rest, not the tooltip)
                    const auto* relationship=LLAvatarTracker::instance().getBuddyInfo(session->mOtherParticipantID);
                    t.online=relationship && relationship->isOnline();
                    t.pictureSource=slnewui::avatarPictureSource(session->mOtherParticipantID,36.f*36.f);
                    t.typing=session->mRemoteTyping.active(LLTimer::getTotalSeconds());
                }
                else if (session->isGroupSessionType()) t.pictureSource=groupPicture(mConvs[i].session,36.f*36.f);
                t.pictureReady=!t.pictureSource.empty();
                if (t.pictureReady) t.avatar="llavatar('"+t.pictureSource+"')";
                // a person's disc while their picture loads (board 7a); a group sits on the chip with its icon
                if (!t.group && !t.pictureReady) t.disc = slchat::discDecorator(slchat::seedOf(session->mOtherParticipantID.asString()));
            }
            if (i != mCurrent)
            {
                if (mConvs[i].session.isNull())
                    t.unread = nearbyUnread();
                else if (LLIMModel::LLIMSession* s = LLIMModel::instance().findIMSession(mConvs[i].session))
                    t.unread = std::min(99, s->mNumUnread);
            }
            t.count = slchat::countLabel(t.unread);
            t.tip   = slchat::unreadCaption(t.unread);
            tabs.push_back(t);
        }
        if (seesNearby()) // (read only where it shows: not from Contacts, folded or behind a tab)
            mNearbySeen = LLNearbyChatLog::instance().revision();
        bool tabsSame = tabs.size() == mTabs.size();
        for (size_t i = 0; tabsSame && i < tabs.size(); ++i)
            tabsSame = tabs[i] == mTabs[i];
        if (!tabsSame)
        {
            mTabs.swap(tabs);
            dirty("tabs");
        }
        return true;
    }

    void select(size_t i)
    {
        if (i >= mConvs.size())
            return;
        if (i != mCurrent)
        {
            mCurrent    = i;
            mCurrentInt = int(i);
            mRevision   = ~0ull;
            mBack       = 0;
            mBackPx = 0.f; mBackDeficit = 0.f;
            mSelOn      = false; // a selection is of one conversation's lines
            dirty("current");
            setSuggest({});
            setLine(std::string());
        }
        updateHeader();
        mForce = true;
        // the field takes the keyboard when it is clicked; a conversation picked while typing keeps it there
        if (doc && doc->GetContext())
            if (Rml::Element* line = doc->GetElementById("chatLine"))
                if (doc->GetContext()->GetFocusElement() == line) line->Focus();
    }

    LLMenuGL* avatarMenuFor(const LLUUID& id)
    {
        if (!slnewui::avatarPresentationAllowed(id)) return nullptr;
        if (!mAvatarMenu) mAvatarMenu = std::make_unique<LLPanelPeopleMenus::NearbyPeopleContextMenu>();
        return mAvatarMenu->prepareMenu(uuid_vec_t{id});
    }

    void updateHeader()
    {
        const LLUUID s = current();
        std::vector<Action> acts;
        std::string         peer, hint;
        if (s.isNull())
        {
            peer = "Nearby chat";
            hint = "Message nearby"; // decision 6.8: the placeholder names the field
        }
        else if (LLIMModel::LLIMSession* session = LLIMModel::instance().findIMSession(s))
        {
            peer = session->isP2PSessionType() ? slnewui::newuiAvatarName(session->mOtherParticipantID) : session->mName;
            hint = "Message " + peer;
            if (session->isP2PSessionType())
            {
                if (slnewui::avatarPresentationAllowed(session->mOtherParticipantID) && SLAvatarActions::canZoomIn(session->mOtherParticipantID))
                    acts.push_back({ "Zoom in", "zoom" });
                acts.push_back({ "Profile", "profile" });
                acts.push_back({ "Offer teleport", "teleport" });
                acts.push_back({ "Pay", "pay" });
            }
            else if (session->isGroupSessionType())
                acts.push_back({ "Group info", "group" });
        }
        if (!mSingle)
            acts.push_back({ "Pop out", "popout" });
        else if (!s.isNull() || !isTornOff(LLUUID::null, this))
            acts.push_back({ "Dock", "dock" });
        if (mContactsOn && !mSingle)
            peer = "Contacts"; // board 7c: the header names what the panel shows
        if (peer != mPeer)
        {
            mPeer = peer;
            dirty("peer");
        }
        if (hint != mHint)
        {
            mHint = hint;
            dirty("hint");
        }
        if (mActs != acts)
            mActs.swap(acts);
        setTitle(peer); // boards 7a-7c: the header is the conversation's name
    }

    void runAction(const std::string& id)
    {
        const LLUUID s = current();
        LLIMModel::LLIMSession* session = s.notNull() ? LLIMModel::instance().findIMSession(s) : nullptr;
        if (id == "profile" && session)
            LLAvatarActions::showProfile(session->mOtherParticipantID);
        else if (id == "zoom" && session && session->isP2PSessionType() &&
                 slnewui::avatarPresentationAllowed(session->mOtherParticipantID) && SLAvatarActions::canZoomIn(session->mOtherParticipantID))
            SLAvatarActions::zoomIn(session->mOtherParticipantID);
        else if (id == "teleport" && session)
            LLAvatarActions::offerTeleport(session->mOtherParticipantID);
        else if (id == "pay" && session)
            LLAvatarActions::pay(session->mOtherParticipantID);
        else if (id == "group" && session)
            LLGroupActions::show(session->mOtherParticipantID);
        else if (id == "popout")
            LLNewUIWindows::instance().open("chat", s.isNull() ? std::string("nearby") : s.asString(), true);
        else if (id == "dock")
        {
            // Back into the main window's tabs.
            const std::string a = s.isNull() ? std::string("nearby") : s.asString();
            mConvs.clear(); // no longer torn off: the main window takes it at its next refresh
            LLNewUIWindows::instance().close(this);
            LLNewUIWindows::instance().open("chat", a);
        }
    }

    void closeConversation(size_t i)
    {
        if (i >= mConvs.size() || mConvs[i].session.isNull())
            return;
        // Ends the session as closing its classic tab does (group snooze and all).
        if (gIMMgr)
            gIMMgr->leaveSession(mConvs[i].session);
        mForce = true;
    }

    bool isConversationRequest(const LLNotificationPtr& notification) const
    {
        if (!notification) return false;
        const auto& name=notification->getName();
        const bool classic=(notification->canLogToIM() && notification->hasFormElements()) ||
            notification->getType()=="offer" || name=="GroupNotice" || name=="PayConfirmation" ||
            name=="DebitPermissionDetails" || name=="ScriptQuestion" || name=="ScriptQuestionCaution" ||
            name=="ScriptQuestionExperience" || name=="JoinGroupCanAfford" || name=="JoinGroupNoCost" || name=="JoinGroupCannotAfford";
        // While the new interface's cards run, a request from an object or a script (a permission question,
        // its inventory offer, a page it would open) and a group notice are cards top right (decision 4,
        // rule 8.6: one place; the owner's ruling: an object's request is no line in the chat); a person's
        // stay here. Without the cards, as classic.
        const bool cards=LLNewUINotices::instance().active();
        return slchat::requestInChat(classic,cards,cards && LLNewUINotices::instance().takesRequest(notification),name);
    }

    void observeRequests()
    {
        if (mRequestEvents.connected() || !LLNotifications::instanceExists()) return;
        const auto channel=LLNotifications::instance().getChannel("Visible");
        if (!channel) return;
        mRequestEvents=channel->connectChanged([this](const LLSD& event)
        {
            const auto notification=LLNotificationsUtil::find(event["id"].asUUID());
            if (!isConversationRequest(notification)) return false;
            try
            {
                const auto found=std::find_if(mRequests.begin(),mRequests.end(),[&](const auto& item){return item.notification->getID()==notification->getID();});
                if (found==mRequests.end() && notification->isActive())
                {
                    if(mRequests.size()>=128)
                    {
                        const auto settled=std::find_if(mRequests.begin(),mRequests.end(),[](const auto& item){return !item.notification->isActive();});
                        if(settled==mRequests.end()) return false; // existing toast remains the overflow path
                        mRequests.erase(settled);
                    }
                    const auto conversation=requestConversation(notification);
                    const auto* session=LLIMModel::instance().findIMSession(conversation);
                    const uint64_t anchor=conversation.isNull() ? LLNearbyChatLog::instance().revision() : session ? session->mMsgs.size() : 0;
                    mRequests.push_back({notification,conversation,anchor,LLLogChat::timestamp2LogString(0,false)});
                    mRevision=~uint64_t(0); mMessagesPending=true;
                }
                mNext=0; mForce=true;
            }
            catch(const std::bad_alloc&) {} // leave the existing notification/toast untouched
            return false; // observe only, never consume the notification channel
        });
    }

    LLUUID requestConversation(const LLNotificationPtr& notification) const
    {
        const auto& payload=notification->getPayload();
        const LLUUID group=payload["group_id"].asUUID();
        if(group.notNull() && LLIMModel::instance().findIMSession(group)) return group;
        for(const char* field:{"from_id","target_id","avatar_id","agent_id"})
        {
            const LLUUID person=payload[field].asUUID();
            if(person.isNull()) continue;
            const LLUUID session=LLIMMgr::computeSessionID(IM_NOTHING_SPECIAL,person);
            if(LLIMModel::instance().findIMSession(session)) return session;
        }
        return LLUUID::null; // visible request without an IM belongs in Nearby; no new session/network request
    }

    void refreshRequests()
    {
        bool anyChanged=false;
        try
        {
            for(auto& line:mLines)
            {
                if(line.notificationID.isNull()) continue;
                if(auto live=LLNotificationsUtil::find(line.notificationID)) line.request=live;
                if(!line.request)
                {
                    if(!line.requestPresent)
                    {
                        line.requestPresent=true; line.requestId=line.notificationID.asString();
                        line.requestStatus="No longer available"; anyChanged=true;
                        if(line.text.empty()) { line.text="Request no longer available"; line.rich=richText(line.text); }
                    }
                    continue;
                }
                if(line.request->getName()=="GroupNotice" && LLNewUINotices::instance().active())
                {
                    // the notice's card answers it (decision 4): the logged line stays text, no OK row here
                    if(line.requestPresent) { line.requestPresent=false; line.requestButtons.clear(); line.requestStatus.clear(); anyChanged=true; }
                    continue;
                }
                auto view=slnewui::chatRequestView(*line.request,LLTrans::getString("ok"));
                if(line.request->getName()=="GroupNotice")
                {
                    auto liveState=LLToastGroupNotifyPanel::inlineState(line.notificationID);
                    const bool panelAvailable=bool(liveState);
                    if(liveState) line.groupRequest=std::move(liveState);
                    const bool active=line.request->isActive() && panelAvailable && line.groupRequest && !line.groupRequest->closed;
                    view.buttons.clear();
                    if(line.request->getPayload()["inventory_offer"].isDefined())
                        view.buttons.push_back({"__group_show","Show " + line.request->getPayload()["inventory_name"].asString(),
                            !active || !line.groupRequest || line.groupRequest->received});
                    view.buttons.push_back({"__group_ok",LLTrans::getString("ok"),!active});
                    if(line.groupRequest && line.groupRequest->received)
                        view.status="Attachment received" + (active ? std::string() : "; answered");
                    else if(line.groupRequest && line.groupRequest->closed && !line.request->isRespondedTo()) view.status="Dismissed";
                    else if(line.request->isRespondedTo()) view.status="Answered: " + LLTrans::getString("ok");
                }
                const std::string id=line.notificationID.asString();
                anyChanged |= !line.requestPresent || line.requestId!=id || line.text!=view.message ||
                    line.requestStatus!=view.status || line.requestButtons!=view.buttons;
                line.requestPresent=true; line.requestId=id;
                if(line.text!=view.message) { line.text=view.message; line.rich=richText(line.text); }
                line.requestStatus=std::move(view.status); line.requestButtons=std::move(view.buttons);
            }
        }
        catch(const std::bad_alloc&) {} // Keep the last presentation; core toast and responder remain authoritative.
        if(anyChanged) { dirty("msgs"); mRequestLayoutFrames=2; }
    }

    // ---- messages ----
    static void nearbyLine(const LLNearbyChatLog::Line& l, Line& m)
    {
        m.time = l.time;
        m.sys  = l.source == CHAT_SOURCE_SYSTEM;
        m.self = l.fromID == gAgentID;
        m.senderID = l.fromID;
        m.source = l.source; m.chatType = l.type; m.senderUrl = l.presentation.senderUrl; m.namesFiltered = l.presentation.namesFiltered;
        m.position.set(l.presentation.position.data()); m.ownerID = l.presentation.ownerID;
        m.locationsFiltered = l.presentation.locationsFiltered;
        setText(m, l.from, l.text);
    }
    static void tailLine(const LLChatLogEntry& e, Line& m)
    {
        m.time = e.mTime;
        m.hist = true;
        m.sys  = !e.mHasFromID && e.mFrom.empty();
        m.self = e.mFromID == gAgentID;
        m.senderID = e.mFromID;
        m.source = m.sys ? CHAT_SOURCE_SYSTEM : CHAT_SOURCE_AGENT;
        setText(m, e.mFrom, e.mText);
    }
    static void imLine(const LLIMModel::LLIMMessage& e, Line& m)
    {
        m.time = e.mTime;
        m.hist = e.mIsHistory;
        m.sys  = e.mFromID.isNull() || e.mIsRegionMsg;
        m.self = e.mFromID == gAgentID;
        m.senderID = e.mFromID; m.notificationID = e.mNotificationID.notNull() ? e.mNotificationID : e.mNotificationLogID;
        m.source = e.mIsRegionMsg ? CHAT_SOURCE_REGION : m.sys ? CHAT_SOURCE_SYSTEM : CHAT_SOURCE_AGENT;
        setText(m, e.mFrom, e.mText);
    }

    // ---- the history the panel holds: older messages read in for a find ("Search older messages"), then for
    // a conversation the previous sessions' log tail and this session's messages, for nearby chat this
    // session's lines. A message's history index stays while it is held: the log's own from kIndexBase up,
    // older pages below the ones before them, so a selection or a match stays on its message.
    static constexpr uint64_t kIndexBase = uint64_t(1) << 40;
    struct Older
    {
        std::vector<LLChatLogEntry> entries; // oldest first
        uint64_t firstIndex = kIndexBase;    // the history index of entries[0]
        bool atStart = false, loading = false;
        U32 request = 0, pages = 0;
        LLChatLogSource::ptr_t source;       // the log the pages came from (a new one starts over)
    };
    struct Shape
    {
        size_t olderN = 0, tailN = 0, total = 0;
        uint64_t olderFirst = kIndexBase, baseFirst = kIndexBase; // the indices of the older pages' first and the log's first
        uint64_t revision = 0;                                    // changes as the history does (not with the view)
    };
    // The conversation's log on disk (where older messages come from): null when logs are not shown.
    LLChatLogSource::ptr_t logSourceOf(const LLUUID& s) const
    {
        if (s.isNull())
        {
            auto* nearby = LLFloaterReg::findTypedInstance<LLFloaterIMNearbyChat>("nearby_chat");
            return nearby ? nearby->getHistoryLog() : nullptr;
        }
        LLIMModel::LLIMSession* session = LLIMModel::instance().findIMSession(s);
        return session && gSavedPerAccountSettings.getBOOL("LogShowHistory") ? session->getLogSource() : nullptr;
    }
    // The older pages still good for `s` (a log reset, or a session whose tail is read again, drops them).
    Older* olderOf(const LLUUID& s)
    {
        auto it = mOlderPages.find(s);
        if (it == mOlderPages.end()) return nullptr;
        LLIMModel::LLIMSession* session = s.notNull() ? LLIMModel::instance().findIMSession(s) : nullptr;
        if (it->second.source != logSourceOf(s) || (s.notNull() && (!session || !session->isLogTailLoaded())))
        {
            mOlderPages.erase(it);
            return nullptr;
        }
        return &it->second;
    }
    Shape shapeOf(const LLUUID& s)
    {
        Shape h;
        const Older* o = olderOf(s);
        h.olderN = o ? o->entries.size() : 0;
        h.olderFirst = o ? o->firstIndex : kIndexBase;
        if (s.isNull())
        {
            const LLNearbyChatLog& log = LLNearbyChatLog::instance();
            h.total     = h.olderN + log.size();
            h.baseFirst = kIndexBase + slnewui::nearbyRequestIndex(log.revision(), log.size(), 0);
            h.revision  = log.revision();
        }
        else if (LLIMModel::LLIMSession* session = LLIMModel::instance().findIMSession(s))
        {
            h.tailN    = session->isLogTailLoaded() ? session->getLogTail().mMessages.size() : 0;
            h.total    = h.olderN + h.tailN + session->mMsgs.size();
            h.revision = uint64_t(session->mMsgs.size()) * 2 + (session->isLogTailLoaded() ? 1 : 0);
        }
        h.revision = h.revision * 8192 + h.olderN; // (older pages in: the history changed)
        return h;
    }
    static uint64_t indexAt(const Shape& h, size_t pos)
    {
        return pos < h.olderN ? h.olderFirst + pos : h.baseFirst + (pos - h.olderN);
    }
    // The message at `pos` of `s`'s history (0 the oldest held), with its history index.
    bool historyAt(const LLUUID& s, const Shape& h, size_t pos, Line& m)
    {
        if (pos >= h.total) return false;
        m.historyIndex = indexAt(h, pos);
        if (pos < h.olderN)
        {
            const Older* o = olderOf(s);
            if (!o || pos >= o->entries.size()) return false;
            tailLine(o->entries[pos], m);
            return true;
        }
        const size_t k = pos - h.olderN;
        if (s.isNull())
        {
            const LLNearbyChatLog& log = LLNearbyChatLog::instance();
            if (k >= log.size()) return false;
            nearbyLine(log.at(k), m);
            return true;
        }
        LLIMModel::LLIMSession* session = LLIMModel::instance().findIMSession(s);
        if (!session) return false;
        if (k < h.tailN) { tailLine(session->getLogTail().mMessages[k], m); return true; }
        if (k - h.tailN >= session->mMsgs.size()) return false;
        imLine(session->mMsgs[k - h.tailN], m);
        return true;
    }

    void refreshMessages(bool force)
    {
        const LLUUID s = current();
        std::vector<Line> out;
        uint64_t          revision = 0;
        size_t            total    = 0;
        uint64_t          historyOffset = 0;
        uint64_t          viewFrom = 0, viewEnd = 0;
        LLIMModel::LLIMSession* session = s.notNull() ? LLIMModel::instance().findIMSession(s) : nullptr;
        if (s.notNull() && !session)
            return;
        if (session)
            session->requestLogTail(); // the previous sessions' last messages (read off the main thread)
        // (the log tail comes in above, and older pages too: the view, counted from the end, stays)
        keepView(s, s.isNull() ? LLNearbyChatLog::instance().revision() : session->mMsgs.size());
        const Shape h = shapeOf(s);
        revision = h.revision * 1000 + mBack;
        if (!force && revision == mRevision)
        {
            if (session) markRead(session);
            return;
        }
        total             = h.total;
        const size_t end  = total - std::min(mBack, total);
        const size_t from = end > kShown ? end - kShown : 0;
        viewFrom = indexAt(h, from); viewEnd = indexAt(h, end);
        // a request's anchor: nearby the log's revision then (its index), a conversation its message count
        historyOffset = s.isNull() ? kIndexBase : kIndexBase + h.tailN;
        for (size_t i = from; i < end; ++i)
        {
            Line m;
            if (!historyAt(s, h, i, m)) continue;
            if(m.notificationID.isNull() || std::none_of(out.begin(),out.end(),[&](const auto& row){return row.notificationID==m.notificationID;}))
                out.push_back(std::move(m));
        }
        if (s.isNull())
        {
            if (seesNearby())
                mNearbySeen = LLNearbyChatLog::instance().revision();
        }
        else
            markRead(session);
        for(const auto& tracked:mRequests)
        {
            const auto& request=tracked.notification;
            if(tracked.conversation!=s || std::any_of(out.begin(),out.end(),[&](const auto& row){return row.notificationID==request->getID();})) continue;
            // These offers already have their own model row (possibly outside
            // this 80-row tail). Do not duplicate it or scan the entire history.
            if(request->getType()=="offer" && request->canLogToIM() && request->hasFormElements()) continue;
            const uint64_t anchor=tracked.anchor+historyOffset;
            if(anchor<viewFrom || anchor>viewEnd) continue;
            Line line; line.historyIndex=anchor; line.notificationID=request->getID(); line.request=request;
            line.sys=true; line.source=CHAT_SOURCE_SYSTEM;
            line.time=tracked.time;
            const auto position=std::find_if(out.begin(),out.end(),[&](const auto& row)
                {return row.historyIndex>anchor || (row.historyIndex==anchor && row.notificationID.isNull());});
            out.insert(position,std::move(line));
            if(out.size()>kShown) out.erase(out.begin());
        }
        const bool rebuildRich=force || mRevision==~uint64_t(0);
        mHistoryTotal = total;
        mRevision = revision;
        mBack     = std::min(mBack, total ? total - 1 : 0);
        size_t reuse=0;
        for (size_t i = 0; i < out.size(); ++i)
        {
            Line& line = out[i];
            if(line.notificationID.notNull())
            {
                if(auto live=LLNotificationsUtil::find(line.notificationID)) line.request=live;
                for(const auto& previous:mLines)
                    if(previous.notificationID==line.notificationID)
                    {
                        if(!line.request) line.request=previous.request;
                        line.groupRequest=previous.groupRequest;
                        break;
                    }
            }
            if (line.senderID.notNull())
                for (const auto& previous : mLines)
                    if (previous.senderID == line.senderID && !previous.pictureSource.empty())
                    { line.pictureSource = previous.pictureSource; break; }
            // Appending and a rolling bounded tail preserve existing rich strings.
            // RmlUi's data-for retains row elements; unchanged data-rml retains its
            // children. Only new/changed lines need parsing or DOM replacement.
            size_t found = reuse; // (a line new at the top, scrolled back, does not lose the rest's place)
            while (!rebuildRich && found<mLines.size() && !line.sameMessage(mLines[found])) ++found;
            if (!rebuildRich && found<mLines.size())
            {
                reuse = found + 1;
                const auto& previous = mLines[found];
                line.rich = previous.rich; line.cardRef = previous.cardRef;
                line.cardTitle = previous.cardTitle; line.cardText = previous.cardText;
                line.cardSource = previous.cardSource; line.cardImage = previous.cardImage;
                line.cardPresent = previous.cardPresent; line.cardPicture = previous.cardPicture;
                line.cardIsImage = previous.cardIsImage; line.cardWasShown = previous.cardWasShown;
            }
            else
            {
                line.rich = richText(line.text);
                line.cardRef = slnewui::chatCardRef(line.text);
            }
            line.cardAvatarUrl = line.cardRef.kind == slnewui::ChatCardKind::Avatar ? line.cardRef.url : "";
            line.groupHead = i == 0 || (line.senderID.notNull() && out[i-1].senderID.notNull()
                             ? line.senderID != out[i-1].senderID : line.sender != out[i-1].sender) || line.sys || line.emote
                             || out[i-1].sys || out[i-1].emote || line.hist != out[i-1].hist;
        }
        mLines.swap(out);
        if (mFindOn) // the find's boxes stay on their lines until the next layout measures them again
            for (auto& line : mLines)
                for (const auto& was : out)
                    if (was.historyIndex == line.historyIndex) { line.findr = was.findr; break; }
        if (mSelOn) // the selection is by history index: it stays on its lines as the log moves
        {
            const slchat::Range r = slchat::range(size_t(mSelAnchor), size_t(mSelFocus));
            for (auto& line : mLines)
            {
                line.sel = r.contains(size_t(line.historyIndex));
                if (line.sel)
                    for (const auto& was : out)
                        if (was.historyIndex == line.historyIndex) { line.selr = was.selr; break; }
            }
        }
        refreshPresentation();
        dirty("msgs");
        updateHistoryThumb();
        const bool older = total > mLines.size() + mBack;
        const std::string olderText = llformat("%u earlier - scroll up", unsigned(total - mLines.size() - std::min(total - mLines.size(), mBack)));
        // the note at the foot while scrolled back: what came in meanwhile and from whom, else that newer lines wait
        std::string newer;
        if (mNewCount)
        {
            std::string who = mNewFrom.empty() ? std::string() : mNewFrom[0];
            if (mNewFrom.size() == 2) who += " and " + mNewFrom[1];
            else if (mNewFrom.size() > 2) who += llformat(", %s and %u more", mNewFrom[1].c_str(), unsigned(mNewFrom.size() - 2));
            newer = llformat("%u new %s from %s  \xE2\x86\x93", unsigned(mNewCount), mNewCount == 1 ? "message" : "messages", who.c_str());
        }
        else if (mBack)
            newer = "Newer messages below  \xE2\x86\x93";
        if (newer != mNewerText)
        {
            mNewerText = newer;
            dirty("newerText");
        }
        if (older != mOlder || olderText != mOlderText)
        {
            mOlder     = older;
            mOlderText = olderText;
            dirty("older");
            dirty("olderText");
        }
        const std::string empty = s.isNull() ? "Nobody has said anything nearby yet." : "No messages yet.";
        if (empty != mEmptyText)
        {
            mEmptyText = empty;
            dirty("emptyText");
        }
    }

    LLChat presentationChat(const Line& line) const
    {
        LLChat chat;
        chat.mFromID = line.senderID; chat.mFromName = line.sender;
        chat.mOwnerID = line.ownerID; chat.mNotifId = line.notificationID;
        chat.mRlvNamesFiltered = line.namesFiltered; chat.mRlvLocFiltered = line.locationsFiltered;
        chat.mText = line.text; chat.mSessionID = current(); chat.mPosAgent = line.position;
        chat.mSourceType = EChatSourceType(line.source); chat.mChatType = EChatType(line.chatType);
        return chat;
    }

    void updatePresentation(Line& line, bool requestPicture) const
    {
        LLChat chat = presentationChat(line);
        const bool hideName = LLViewerChat::hideSenderName(EChatSourceType(line.source), line.sender);
        line.displaySender = hideName ? std::string() :
            (line.source == CHAT_SOURCE_AGENT && !line.namesFiltered && line.senderID.notNull()
                ? slnewui::newuiAvatarName(line.senderID) : line.sender);
        line.from = line.displaySender.empty() ? std::string() : line.displaySender + (line.emote ? "" : ": ");
        LLUIColor color; F32 alpha = 1.f;
        LLViewerChat::getChatColor(chat, color, alpha);
        LLColor4 value = color.get(); value.mV[3] *= alpha;
        static LLCachedControl<U32> theme(gSavedSettings, "UIKitTheme", 0u);
        line.color = LLNewUIKit::chatColor({value.mV[0], value.mV[1], value.mV[2], value.mV[3]},
            U32(theme) == 1 ? LLNewUIKit::Theme::Light : LLNewUIKit::Theme::Dark);
        // decision 6.7: an emote has no classic colour setting: the kit's green (a person's emote; an object's keeps its colour)
        if (line.emote && line.source == CHAT_SOURCE_AGENT)
            line.color = emoteColor(U32(theme) == 1);
        const auto state = slnewui::avatarNameState(line.senderID);
        line.friendFlag = line.source == CHAT_SOURCE_AGENT && state.friendFlag;
        line.offline = line.source == CHAT_SOURCE_AGENT && state.offline;
        line.avatarUser = line.source == CHAT_SOURCE_AGENT && line.senderID.notNull() && !line.namesFiltered;
        if (line.avatarUser && slnewui::avatarPresentationAllowed(line.senderID))
            line.senderUrl = "secondlife:///app/agent/" + line.senderID.asString() + "/about";
        else if (line.source != CHAT_SOURCE_OBJECT || line.namesFiltered) line.senderUrl.clear();
        line.object = line.source == CHAT_SOURCE_OBJECT && line.senderID.notNull();
        line.pictureReady = false; line.avatar = "none";
        if (mGrouped && line.groupHead && line.avatarUser && slnewui::avatarPresentationAllowed(line.senderID))
        {
            auto source = slnewui::avatarPictureSource(line.senderID, 32.f * 32.f, requestPicture);
            if (source.empty() && LLRmlUiAtlas::instance().touchViewerImageSource(line.pictureSource, 32.f * 32.f))
                source = line.pictureSource;
            if (!source.empty())
            { line.pictureSource = std::move(source); line.avatar = "llavatar('" + line.pictureSource + "')"; line.pictureReady = true; }
        }
    }

    void updateHoverCard(F64 now)
    {
        if (!doc || !doc->GetContext()) return;
        const std::string url = slnewui::avatarHoverLink(doc);
        const auto ref = slnewui::chatCardRef(url);
        auto* popup = doc->GetElementById("avatarHoverCard");
        if (ref.kind != slnewui::ChatCardKind::Avatar)
        {
            if (popup && popup->IsVisible()) { popup->SetProperty("display", "none"); changed = true; }
            mHoverCardUrl.clear();
            return;
        }
        if (url != mHoverCardUrl || now >= mHoverCardNext)
        {
            mHoverCardNext = now + kRefresh;
            mHoverCardUrl = url;
            LLChat chat;
            const auto view = slnewui::chatCardView(ref, chat, false);
            popup = slnewui::avatarHoverCard(doc, view.title, view.text, view.pictureSource, view.imageAspect);
            mHoverCardPositionFrames = 2;
            changed = true;
        }
        if (popup && popup->IsVisible() && mHoverCardPositionFrames > 0)
        {
            --mHoverCardPositionFrames;
            slnewui::positionAvatarHoverCard(doc, popup, mCardPointerX, mCardPointerY);
            changed = true;
        }
    }

    void refreshPresentation()
    {
        refreshRequests();
        const auto nameRevision=slnewui::newuiAvatarNameRevision();
        const bool namesChanged=nameRevision!=mNameRevision;
        mNameRevision=nameRevision;
        if (namesChanged)
            for (auto& line:mLines) line.rich=richText(line.text);
        // Bounded visible tail only. Classic colors and buddy state can change
        // without a new chat message; do not rebuild URL markup or history.
        bool changed = namesChanged;
        size_t pictureRequests = 0, cardRequests = 0;
        // Most recent, visible headers win the bounded metadata request budget.
        for (auto it = mLines.rbegin(); it != mLines.rend(); ++it)
        {
            auto& line = *it;
            const auto color = line.color;
            const auto displaySender = line.displaySender;
            const auto avatar = line.avatar;
            const bool friendFlag = line.friendFlag, offline = line.offline;
            const bool request = mGrouped && line.groupHead && line.source == CHAT_SOURCE_AGENT &&
                line.senderID.notNull() && pictureRequests++ < 16;
            updatePresentation(line, request);
            changed |= color != line.color || displaySender != line.displaySender || avatar != line.avatar || friendFlag != line.friendFlag || offline != line.offline;
            // System/object avatar links are hover-only: do not spend the
            // visible inline-preview request budget or prefetch their pictures.
            const bool inlineAllowed = line.cardRef.kind != slnewui::ChatCardKind::Avatar ||
                slnewui::inlineAvatarCardAllowed(line.source == CHAT_SOURCE_AGENT && !line.sys && line.senderID.notNull());
            if (!inlineAllowed)
            {
                changed |= line.cardPresent;
                line.cardPresent = false;
                continue;
            }
            // Bound previews to the newest twelve visible links, independent of
            // history length. Metadata and images are shared across windows.
            if (line.cardRef.kind != slnewui::ChatCardKind::None && cardRequests++ < 12)
            {
                const bool hidden = (line.namesFiltered && line.cardRef.kind == slnewui::ChatCardKind::Avatar) ||
                                    (line.locationsFiltered && line.cardRef.kind == slnewui::ChatCardKind::Place);
                auto view = hidden ? slnewui::ChatCardView{} : slnewui::chatCardView(line.cardRef, presentationChat(line), line.cardWasShown);
                if (view.title.empty() || !view.keepPrevious)
                {
                    LLRmlUiAtlas::instance().forgetViewerImageSource(line.cardSource);
                    line.cardSource.clear();
                }
                else if (view.pictureSource.empty() && LLRmlUiAtlas::instance().touchViewerImageSource(line.cardSource, 256.f*144.f))
                    view.pictureSource = line.cardSource;
                const bool present = !view.title.empty();
                const bool picture = !view.pictureSource.empty();
                const std::string image = picture ? "llphoto('" + view.pictureSource + "' " + std::to_string(view.imageAspect) + ")" : "none";
                changed |= line.cardTitle != view.title || line.cardText != view.text || line.cardImage != image || line.cardPresent != present;
                line.cardTitle = std::move(view.title); line.cardText = std::move(view.text);
                line.cardSource = std::move(view.pictureSource); line.cardImage = image;
                line.cardPresent = present; line.cardPicture = picture;
                line.cardWasShown |= picture;
                line.cardIsImage = line.cardRef.kind == slnewui::ChatCardKind::Image || line.cardRef.kind == slnewui::ChatCardKind::InventoryImage;
            }

        }
        if (changed) dirty("msgs");
    }

    std::string richText(const std::string& text)
    {
        const std::weak_ptr<char> life = mLifetime;
        return slnewui::chatMarkup(text, [this, life](const std::string&, const std::string&, const std::string&)
            { if (life.lock()) { mRevision = ~uint64_t(0); mForce = true; } }, mLinkColor, [](const LLUUID& id) { return slnewui::newuiAvatarName(id); });
    }

    void focusCompose(bool activate = false)
    {
        if (!doc)
            return;
        if (auto* field = doc->GetElementById("chatLine"); field && field->IsVisible(true))
        {
            if (activate) LLNewUIWindows::instance().focus(field);
            if (active) field->Focus();
        }
        else if (activate) // (picked from Contacts: the line shows with the next layout, then takes the caret)
        {
            LLNewUIWindows::instance().focus(doc);
            mFieldNeedsFocus = true;
        }
    }

    // ---- Contacts (board 7c, decision 6.3): friends online, groups, friends offline (folded), each by name ----
    void showContacts(bool on)
    {
        if (mSingle) on = false;
        if (on == mContactsOn) return;
        mContactsOn = on;
        dirty("contactsOn");
        if (on) { mContactsNext = 0; mEmojiOpen = false; dirty("emojiOpen"); }
        updateHeader();
        mForce = true;
    }

    void refreshContacts()
    {
        try
        {
            std::vector<slchat::Person> friends;
            std::vector<slchat::Group> groups;
            std::vector<LLUUID> friendIds, groupIds;
            std::vector<slcontact::Grants> grants; // what each friend lets you do (decision 21)
            LLAvatarTracker::buddy_map_t buddies;
            LLAvatarTracker::instance().copyBuddyList(buddies);
            for (const auto& [id, relation] : buddies)
            {
                if (!slnewui::avatarPresentationAllowed(id)) continue; // RLVa @shownames: as the classic contacts list
                slchat::Person p;
                p.name   = slnewui::newuiAvatarName(id);
                // the classic contacts list's order: by display name or by user name (FSFriendListSortOrder)
                static LLCachedControl<S32> byDisplay(gSavedSettings, "FSFriendListSortOrder", 0);
                if (LLAvatarName av; LLAvatarNameCache::get(id, &av))
                    p.sortKey = byDisplay ? slnewui::newuiAvatarSortName(id) : slnewui::newuiAvatarUserName(av);
                p.key    = utf8str_tolower(slnewui::newuiAvatarSearch(id));
                p.online = relation && relation->isOnline();
                friends.push_back(std::move(p));
                friendIds.push_back(id);
                slcontact::Grants g;
                if (relation)
                {
                    g.map  = relation->isRightGrantedFrom(LLRelationship::GRANT_MAP_LOCATION);
                    g.edit = relation->isRightGrantedFrom(LLRelationship::GRANT_MODIFY_OBJECTS);
                }
                grants.push_back(g);
            }
            for (const auto& group : gAgent.mGroups)
            {
                groups.push_back({ group.mID.asString(), group.mName, std::string(), 0 });
                groupIds.push_back(group.mID);
            }
            const std::string query = utf8str_tolower(mContactQuery);
            const auto rows = slchat::contactRows(friends, groups, query, mKView);
            const auto unread = [](const LLUUID& session)
            {
                const auto* im = LLIMModel::instance().findIMSession(session);
                return im ? im->mNumUnread : 0;
            };
            std::vector<KRow> out;
            std::vector<LLUUID> ids;
            std::vector<slchat::Section> sections;
            size_t pictures = 0; // bounded picture requests per refresh: the first rows (the rest keep their initials)
            out.reserve(rows.size()); ids.reserve(rows.size()); sections.reserve(rows.size());
            for (const auto& row : rows)
            {
                KRow k;
                k.kind  = int(row.kind);
                k.label = row.label;
                k.count = row.count;
                k.open  = row.open;
                k.groups = row.kind == slchat::RowKind::Header && row.section == slchat::Section::Groups;
                LLUUID id;
                if (row.kind == slchat::RowKind::Friend)
                {
                    id        = friendIds[row.index];
                    k.offline = !friends[row.index].online;
                    k.initial = slchat::initials(row.label, 1);
                    const auto picture = pictures++ < 48 ? slnewui::avatarPictureSource(id, 20.f * 20.f) : std::string();
                    k.pictureReady = !picture.empty();
                    if (k.pictureReady) k.avatar = "llavatar('" + picture + "')";
                    else k.disc = slchat::discDecorator(slchat::seedOf(id.asString()));
                    k.count = slchat::countLabel(unread(LLIMMgr::computeSessionID(IM_NOTHING_SPECIAL, id)));
                    // (a hidden name never reaches the list: avatarPresentationAllowed above)
                    const slcontact::MarkTips tips = slcontact::markTips(slcontact::marks(true, true, grants[row.index]));
                    k.person  = id.asString();
                    k.mapTip  = tips.map;
                    k.editTip = tips.edit;
                }
                else if (row.kind == slchat::RowKind::Group)
                {
                    id = groupIds[row.index];
                    const auto picture = groupPicture(id, 20.f * 20.f);
                    k.pictureReady = !picture.empty();
                    if (k.pictureReady) k.avatar = "llavatar('" + picture + "')";
                    k.count = slchat::countLabel(unread(id));
                }
                out.push_back(std::move(k));
                ids.push_back(id);
                sections.push_back(row.section);
            }
            const bool queryChanged = mContactPrev != mContactQuery;
            mContactPrev = mContactQuery;
            if (queryChanged) mKSelected = -1;
            for (size_t i = 0; i < out.size(); ++i) out[i].sel = int(i) == mKSelected;
            mKIds.swap(ids);
            mKSections.swap(sections);
            if (out != mKRows) { mKRows.swap(out); dirty("krows"); }
            if (queryChanged && doc)
                if (auto* list = doc->GetElementById("contactList")) list->SetScrollTop(0);
        }
        catch (const std::bad_alloc&) { /* Retain the last complete list; retry next refresh. */ }
    }

    void selectContact(int row)
    {
        mKSelected = row;
        bool any = false;
        for (size_t i = 0; i < mKRows.size(); ++i)
        {
            const bool sel = int(i) == row;
            any |= mKRows[i].sel != sel;
            mKRows[i].sel = sel;
        }
        if (any) dirty("krows");
    }

    void openContact(int row)
    {
        if (row < 0 || size_t(row) >= mKRows.size() || size_t(row) >= mKIds.size() || mKIds[size_t(row)].isNull()) return;
        // the classic ways in (RLVa's @startim and the session's own checks stay theirs); the new session
        // comes back through slNewUIShowConversation (reveal), which leaves Contacts for it
        if (mKRows[size_t(row)].kind == int(slchat::RowKind::Group)) LLGroupActions::startIM(mKIds[size_t(row)]);
        else LLAvatarActions::startIM(mKIds[size_t(row)]);
        mNext = 0;
    }

    void contactMenu(int row, Rml::Event& event)
    {
        if (row < 0 || size_t(row) >= mKRows.size() || size_t(row) >= mKIds.size() || mKIds[size_t(row)].isNull()) return;
        const LLUUID id = mKIds[size_t(row)];
        if (mKRows[size_t(row)].kind == int(slchat::RowKind::Friend))
        {
            // the person menu (task 20, board 7c's inset): Message, Profile, Offer teleport ..., Block, Report
            LLNewUIPerson::instance().openMenu(id, event, slperson::List::Contacts);
            return;
        }
        if (auto* old = mGroupMenu.get()) old->die();
        mGroupMenu.markDead();
        LLMenuGL* menu = llCreateGroupContextMenu(id);
        if (!menu || !doc || !doc->GetContext()) return;
        mGroupMenu = menu->getHandle();
        mShownMenu = menu->getHandle();
        auto* context = doc->GetContext();
        const float density = context->GetDensityIndependentPixelRatio();
        const int right = std::max(8, int((context->GetDimensions().x - event.GetParameter<int>("mouse_x", 0)) / density));
        const int top = std::max(0, int(event.GetParameter<int>("mouse_y", 0) / density));
        LLNewUIMenus::instance().showClassicPopup(menu, right, top, "", {});
    }

    // ---- decision 21: the person card from a friend's row (a click keeps it; a rest opens it) ----
    // Their card beside the panel, level with `row` (a Contacts row: beside the window; a column row: beside
    // the column). It follows that anchor and closes with it.
    bool openCardBeside(const LLUUID& id, Rml::Element* row)
    {
        if (!row || !doc) return false;
        const bool contact = row->IsClassSet("krow");
        Rml::Element* anchor = contact ? static_cast<Rml::Element*>(doc) : row;
        const float density = doc->GetContext() ? doc->GetContext()->GetDensityIndependentPixelRatio() : 1.f;
        const float top = contact && density > 0.f ? (row->GetAbsoluteTop() - doc->GetAbsoluteTop()) / density : 0.f;
        if (!LLNewUIPerson::instance().openCard(id, anchor, true, top, slperson::List::Contacts)) return false;
        mRestAnchor = anchor->GetObserverPtr();
        return true;
    }
    bool restCardShown() const
    {
        Rml::Element* rested = mRestAnchor.get();
        return rested && LLNewUIPerson::instance().cardFrom(rested);
    }

    // Shift+Enter in the filter: the chosen friend's card, kept (the keyboard's way to it, rule 2.2; Enter opens
    // the conversation).
    bool contactCardKey()
    {
        if (!doc || mKSelected < 0 || size_t(mKSelected) >= mKRows.size() || size_t(mKSelected) >= mKIds.size()) return false;
        Rml::Element* at = doc->GetElementById("contactOption-" + std::to_string(mKSelected));
        if (!at || mKRows[size_t(mKSelected)].kind != int(slchat::RowKind::Friend)) return false;
        const LLUUID id = mKIds[size_t(mKSelected)];
        if (!(restCardShown() && mRest.shown == id.asString()) && !openCardBeside(id, at)) return false;
        mRest.pin(id.asString());
        return true;
    }
    // A rest of the pointer on a friend's row (Contacts, a friend's conversation in the column): their card
    // beside it after half a second, closed off the row and the card after a grace (slcontact::Rest).
    void updateRest(F64 now)
    {
        Rml::Context* context = doc ? doc->GetContext() : nullptr;
        if (!context) return;
        Rml::Element* hover = context->GetHoverElement();
        Rml::Element* anchor = nullptr;
        std::string who;
        if (hover && hover->GetOwnerDocument() == doc && !mSingle)
            for (Rml::Element* e = hover; e && e != doc; e = e->GetParentNode())
                if (e->HasAttribute("rest-person"))
                {
                    who = e->GetAttribute<Rml::String>("rest-person", "");
                    anchor = who.empty() ? nullptr : e;
                    break;
                }
        const bool overCard  = hover && LLNewUIPerson::instance().ownsDocument(hover->GetOwnerDocument());
        const bool held      = (gViewerWindow && (gViewerWindow->getLeftMouseDown() || gViewerWindow->getRightMouseDown())) ||
                               mDrag != DragKind::None;
        const bool shown     = restCardShown();
        // a press inside the card keeps it (pinned: a click elsewhere or Esc closes it, the card's own rules)
        if (shown && overCard && !mRest.pinned && gViewerWindow && gViewerWindow->getLeftMouseDown())
            mRest.pin(mRest.shown);
        switch (mRest.update(who, overCard, held, shown, now))
        {
            case slcontact::Rest::Do::Open:
            {
                LLUUID id;
                if (!anchor || !id.set(who, false) || !openCardBeside(id, anchor))
                    mRest.shown.clear();
                break;
            }
            case slcontact::Rest::Do::Close:
                if (shown) LLNewUIPerson::instance().close();
                mRestAnchor.reset();
                break;
            case slcontact::Rest::Do::None: break;
        }
    }

    void findResident()
    {
        if (auto* picker = LLFloaterAvatarPicker::show([](const uuid_vec_t& ids, const std::vector<LLAvatarName>&)
                { if (!ids.empty()) LLAvatarActions::startIM(ids.front()); }, false, true))
            picker->searchFor(mContactQuery);
    }

    // A small menu of the panel's own at the pointer of `event`.
    void showMenuAt(std::vector<LLNewUIMenus::Action> rows, const Rml::Event& event)
    {
        if (!doc || !doc->GetContext() || rows.empty()) return;
        const float density = doc->GetContext()->GetDensityIndependentPixelRatio();
        if (density <= 0.f) return;
        LLNewUIMenus::instance().showActions(std::move(rows), int(event.GetParameter<float>("mouse_x", 0) / density),
                                             int(event.GetParameter<float>("mouse_y", 0) / density), false);
    }

    // ---- the column (decision 6.2): collapsed to pictures or expanded to names, the width remembered ----
    slchat::Column column() const
    {
        static LLCachedControl<bool> expanded(gSavedPerAccountSettings, "UINewConversationRailExpanded", false);
        static LLCachedControl<F32> width(gSavedPerAccountSettings, "UINewChatColumnWidth", slchat::kColumnExpandedDp);
        return { bool(expanded), slchat::savedWidth(width) };
    }
    float panelWidth() const
    {
        return doc && doc->GetContext() && doc->GetContext()->GetDensityIndependentPixelRatio() > 0.f
            ? doc->GetOffsetWidth() / doc->GetContext()->GetDensityIndependentPixelRatio() : 0.f;
    }
    void updateColumn()
    {
        if (mDrag == DragKind::Handle && mHandleDragged) return; // the drag sets it meanwhile
        const slchat::Column c = column();
        const float w = slchat::columnWidth(c);
        if (c.expanded != mColWide) { mColWide = c.expanded; dirty("colWide"); }
        if (w != mColW) { mColW = w; dirty("colW"); }
    }

    // ---- a column row's tooltip (board 7a): its name (a friend's in the friend colour, the friend icon) and its mark ----
    // What row `row`'s tooltip says now (from the tabs, so an unread count read away is gone); false when the
    // row has none (expanded, a row shows its name: only a name cut short, or a count, has a tooltip).
    bool tipNow(int row, Rml::Element* at, std::string& name, std::string& cap, bool& friendFlag) const
    {
        if (row == -1) { name = "Contacts"; cap = "Find a friend or group to talk to"; friendFlag = false; }
        else if (row >= 0 && size_t(row) < mTabs.size()) { name = mTabs[size_t(row)].name; cap = mTabs[size_t(row)].tip; friendFlag = mTabs[size_t(row)].friendFlag; }
        else return false;
        if (mColWide && row == -1) return false;
        if (mColWide && row >= 0)
            if (Rml::Element* t = at->QuerySelector(".nm .t"); t && t->GetScrollWidth() <= t->GetClientWidth() + 1.f && cap.empty()) return false;
        return true;
    }
    void updateTip(F64 now)
    {
        int row = -2; // none
        Rml::Element* at = nullptr;
        if (doc && doc->GetContext() && !mSingle && mDrag == DragKind::None)
            for (Rml::Element* e = doc->GetContext()->GetHoverElement(); e && e != doc; e = e->GetParentNode())
                if (e->HasAttribute("tip-row"))
                {
                    // a friend's conversation: their card on a rest instead (decision 21), not the tooltip
                    if (e->GetAttribute<Rml::String>("rest-person", "").empty()) { row = e->GetAttribute<int>("tip-row", -2); at = e; }
                    break;
                }
        // expanded, a row shows its name: only a name cut short has a tooltip (the conversation rows)
        if (row != mTipRow) { mTipRow = row; mTipSince = now; if (mTipOn) { mTipOn = false; dirty("tipOn"); } }
        if (!mTipOn && (row == -2 || now - mTipSince < 0.4)) return;
        std::string name, cap;
        bool friendFlag = false;
        const bool shows = row != -2 && at && tipNow(row, at, name, cap, friendFlag);
        // Open, it says the row as it is now (a conversation read meanwhile has no "new messages" line), and it
        // goes once the row would not have one.
        if (mTipOn)
        {
            if (!shows) { mTipOn = false; dirty("tipOn"); return; }
            if (name != mTipName) { mTipName = name; dirty("tipName"); }
            if (cap != mTipCap) { mTipCap = cap; dirty("tipCap"); }
            if (friendFlag != mTipFriend) { mTipFriend = friendFlag; dirty("tipFriend"); }
            return;
        }
        if (!shows) return;
        const float density = doc->GetContext()->GetDensityIndependentPixelRatio();
        Rml::Element* col = doc->GetElementById("col");
        if (density <= 0.f || !col) return;
        // beside the column, level with the row (7a: 11 dp right of the column's edge, 7 dp under the row's top)
        mTipX = (col->GetAbsoluteLeft() + col->GetOffsetWidth() - doc->GetAbsoluteLeft()) / density + 11.f;
        mTipY = (at->GetAbsoluteTop() - doc->GetAbsoluteTop()) / density + 7.f;
        mTipName = name; mTipCap = cap; mTipFriend = friendFlag; mTipOn = true;
        for (const char* v : { "tipX", "tipY", "tipName", "tipCap", "tipFriend", "tipOn" }) dirty(v);
    }

    // ---- the log's selection: lines dragged over, copied as classic copies them ----
    void markSelection()
    {
        const slchat::Range r = slchat::range(size_t(mSelAnchor), size_t(mSelFocus));
        bool any = false;
        for (auto& line : mLines)
        {
            const bool sel = mSelOn && r.contains(size_t(line.historyIndex));
            any |= sel != line.sel;
            line.sel = sel;
        }
        if (any) dirty("msgs");
        selectionBoxes();
    }

    // #1704 The log's selection by character: a point is a line (its history index) and a character of its
    // message (slchat::kHead before its time and name), measured from the laid-out text (llnewuitextselect.h).
    Rml::Element* messageAt(float x, float y) const
    {
        Rml::Context* c = doc ? doc->GetContext() : nullptr;
        for (Rml::Element* e = c ? c->GetElementAtPoint({ x, y }) : nullptr; e && e != doc; e = e->GetParentNode())
            if (e->IsClassSet("msg"))
            {
                const int index = e->GetAttribute<int>("line-index", -1);
                return index >= 0 && size_t(index) < mLines.size() ? e : nullptr;
            }
        return nullptr;
    }
    static Rml::Element* bodyOf(Rml::Element* msg)
    {
        for (int i = 0; msg && i < msg->GetNumChildren(); ++i)
            if (Rml::Element* child = msg->GetChild(i); child->IsClassSet("text"))
                return child;
        return nullptr;
    }
    static LLWString bodyText(Rml::Element* msg)
    {
        Rml::Element* body = bodyOf(msg);
        return body ? slnewui::selectableText(body) : LLWString();
    }
    // The point at (`x`, `y`, RmlUi px): false (nothing changed) off the log's lines.
    bool textPointAt(float x, float y, uint64_t& line, int& at, LLWString& body) const
    {
        Rml::Element* msg = messageAt(x, y);
        if (!msg)
            return false;
        line = mLines[size_t(msg->GetAttribute<int>("line-index", -1))].historyIndex;
        Rml::Element* text = bodyOf(msg);
        body = text ? slnewui::selectableText(text) : LLWString();
        at   = text ? slnewui::textOffsetAt(text, x, y) : int(body.size());
        return true;
    }
    // What a shown line holds of the selection, as boxes behind its characters (each frame while there is
    // one: the layout may have moved since; the boxes are the line's own, so scrolling moves them with it).
    void selectionBoxes()
    {
        Rml::Element* msgs = doc ? doc->GetElementById("msgs") : nullptr;
        Rml::Context* c    = doc ? doc->GetContext() : nullptr;
        if (!msgs || !c)
            return;
        const float dp = c->GetDensityIndependentPixelRatio();
        const slchat::TextPoint a{ mSelAnchor, mSelAnchorAt }, b{ mSelFocus, mSelFocusAt };
        bool changed = false;
        for (int i = 0; i < msgs->GetNumChildren(); ++i)
        {
            Rml::Element* msg = msgs->GetChild(i);
            if (!msg->IsClassSet("msg"))
                continue;
            const int index = msg->GetAttribute<int>("line-index", -1);
            if (index < 0 || size_t(index) >= mLines.size())
                continue;
            Line& line = mLines[size_t(index)];
            std::vector<SelBox> boxes;
            int from = 0, to = 0;
            Rml::Element* body = bodyOf(msg);
            const int length = body ? int(slnewui::selectableText(body).size()) : 0;
            if (mSelOn && slchat::covers(a, b, line.historyIndex, length, from, to))
            {
                std::vector<slnewui::TextBox> parts;
                if (from == slchat::kHead) // its time and name too
                    for (const char* part : { "time", "from" })
                    {
                        Rml::ElementList found;
                        msg->GetElementsByClassName(found, part);
                        for (Rml::Element* e : found)
                            if (slnewui::TextBox box; slnewui::textBounds(e, box)) parts.push_back(box);
                    }
                if (body)
                    slnewui::textBoxes(body, std::max(from, 0), to, parts);
                const float left = msg->GetAbsoluteLeft(), top = msg->GetAbsoluteTop();
                for (const auto& p : parts)
                    boxes.push_back({ std::round((p.left - left) / dp * 2.f) / 2.f, std::round((p.top - top) / dp * 2.f) / 2.f,
                                      std::round(p.width / dp * 2.f) / 2.f, std::round(p.height / dp * 2.f) / 2.f });
            }
            if (boxes != line.selr)
            {
                line.selr = std::move(boxes);
                changed   = true;
            }
        }
        if (changed) dirty("msgs");
    }
    void copySelection()
    {
        // #1709: the whole range, also the lines scrolled out of the shown ones (from the history itself)
        std::vector<slchat::CopyLine> lines;
        const slchat::Range r = slchat::range(size_t(mSelAnchor), size_t(mSelFocus));
        const auto whole = [&](const Line& line)
        { lines.push_back({ line.time, line.from, slchat::plainText(line.rich.empty() ? line.text : line.rich) }); };
        // #1704 the lines between its ends whole; its first and last line from and to its characters (a line's
        // time and name with it where the selection takes them)
        const slchat::TextPoint a{ mSelAnchor, mSelAnchorAt }, b{ mSelFocus, mSelFocusAt };
        const auto copy = [&](const Line& line, uint64_t index)
        {
            if (index != mSelAnchor && index != mSelFocus) { whole(line); return; }
            const LLWString& body = index == mSelAnchor ? mSelAnchorBody : mSelFocusBody;
            int from = 0, to = 0;
            if (!slchat::covers(a, b, index, int(body.size()), from, to)) return;
            if (from == slchat::kHead && to == int(body.size())) { whole(line); return; }
            const int start = std::max(from, 0);
            const std::string part = wstring_to_utf8str(body.substr(size_t(start), size_t(to - start)));
            if (from == slchat::kHead) lines.push_back({ line.time, line.from, part });
            else lines.push_back({ "", "", part });
        };
        const LLUUID cur = current();
        const Shape  shape = shapeOf(cur);
        const auto fromHistory = [&](uint64_t from, uint64_t to) // the held messages with indices in [from, to)
        {
            for (size_t pos = 0; pos < shape.total; ++pos)
            {
                const uint64_t i = indexAt(shape, pos);
                if (i < from) continue;
                if (i >= to) return;
                Line m;
                if (!historyAt(cur, shape, pos, m)) continue;
                m.rich = richText(m.text);
                copy(m, i);
            }
        };
        if (mLines.empty()) return;
        fromHistory(r.from, std::min(uint64_t(r.to) + 1, mLines.front().historyIndex));
        for (const auto& line : mLines)
            if (r.contains(size_t(line.historyIndex))) copy(line, line.historyIndex);
        fromHistory(std::max(uint64_t(r.from), mLines.back().historyIndex + 1), uint64_t(r.to) + 1);
        if (lines.empty()) return;
        const LLWString text = utf8str_to_wstring(slchat::copyText(lines, mStamps));
        LLClipboard::instance().copyToClipboard(text, 0, S32(text.size()));
    }

    // ---- the emoji picker (the classic dictionary and its recently used) ----
    void loadEmoji()
    {
        try
        {
            if (mEmojiAll.empty() && LLEmojiDictionary::instanceExists())
            {
                // in the classic picker's order: its groups, their categories
                const auto& dictionary = LLEmojiDictionary::instance();
                for (const auto& group : dictionary.getGroups())
                    for (const auto& category : group.Categories)
                        if (auto found = dictionary.getCategory2Descrs().find(category); found != dictionary.getCategory2Descrs().end())
                            for (const LLEmojiDescriptor* d : found->second)
                            {
                                slchat::Emoji e;
                                e.glyph = wstring_to_utf8str(LLWString(1, d->Character));
                                for (const auto& code : d->ShortCodes) e.codes.push_back(utf8str_tolower(code.size() > 2 && code.front() == ':' && code.back() == ':' ? code.substr(1, code.size() - 2) : code));
                                e.category = category;
                                mEmojiAll.push_back(std::move(e));
                                mEmojiChars.push_back(d->Character);
                            }
            }
        }
        catch (const std::bad_alloc&) { mEmojiAll.clear(); mEmojiChars.clear(); }
    }

    void refreshEmoji()
    {
        try
        {
            loadEmoji();
            std::vector<EmojiCell> cells;
            std::vector<llwchar> chars;
            const auto add = [&](size_t i)
            {
                if (std::find(chars.begin(), chars.end(), mEmojiChars[i]) != chars.end()) return;
                cells.push_back({ mEmojiAll[i].glyph, mEmojiAll[i].codes.empty() ? std::string() : ":" + mEmojiAll[i].codes.front() + ":" });
                chars.push_back(mEmojiChars[i]);
            };
            if (mEmojiQuery.empty())
                for (llwchar recent : LLFloaterEmojiPicker::getRecentlyUsed()) // (read once from its file, as classic does)
                    if (auto at = std::find(mEmojiChars.begin(), mEmojiChars.end(), recent); at != mEmojiChars.end() && cells.size() < 16)
                        add(size_t(at - mEmojiChars.begin()));
            for (size_t i : slchat::emojiSearch(mEmojiAll, mEmojiQuery, 240))
                if (cells.size() < 240) add(i);
            mEmojiPrev = mEmojiQuery;
            mEmojiPicked.swap(chars);
            if (cells != mEmojis) { mEmojis.swap(cells); dirty("emojis"); }
        }
        catch (const std::bad_alloc&) {}
    }
    void pickEmoji(int index)
    {
        if (index < 0 || size_t(index) >= mEmojiPicked.size() || !doc) return;
        const llwchar ch = mEmojiPicked[size_t(index)];
        LLWString line = utf8str_to_wstring(mLine);
        size_t at = line.size();
        auto* input = dynamic_cast<Rml::ElementFormControlInput*>(doc->GetElementById("chatLine"));
        if (input)
        {
            int from = 0, to = 0;
            input->GetSelection(&from, &to, nullptr);
            if (from >= 0 && to >= from && size_t(to) <= line.size()) { line.erase(size_t(from), size_t(to - from)); at = size_t(from); }
        }
        if (line.size() >= 1022) return;
        line.insert(at, 1, ch);
        setLine(wstring_to_utf8str(line));
        LLFloaterEmojiPicker::onEmojiUsed(ch);
        mEmojiOpen = false; dirty("emojiOpen");
        if (input)
        {
            input->SetValue(mLine);
            input->SetSelectionRange(int(at + 1), int(at + 1));
        }
        mFieldNeedsFocus = true; // the field again, the caret after the emoji
    }

    // "/me waves" as an emote: the name, then the rest (as the classic history shows it).
    static void setText(Line& m, const std::string& from, const std::string& text)
    {
        m.sender = from;
        if (text.rfind("/me ", 0) == 0 || text.rfind("/me'", 0) == 0)
        {
            m.emote = true;
            m.from  = from;
            m.text  = text.substr(3);
        }
        else
        {
            m.from = from.empty() ? std::string() : from + ": ";
            m.text = text;
        }
    }

    void markRead(LLIMModel::LLIMSession* session)
    {
        // Read while it is the shown tab of a window that is not minimised (the classic rule).
        if (session && (session->mNumUnread || session->mParticipantUnreadMessageCount) && doc && doc->IsVisible() &&
            !doc->IsClassSet("min"))
            LLIMModel::instance().sendNoUnreadMessages(session->mSessionID);
    }

    void updateHistoryThumb()
    {
        // Estimate visible messages from this bounded batch's actual wrapped height.
        // Scrolling itself is in whole messages; no unbounded history DOM is built.
        float visible = float(visibleRows("history", 20.f, int(kShown)));
        Rml::Element* history = doc ? doc->GetElementById("history") : nullptr;
        Rml::Element* messages = doc ? doc->GetElementById("msgs") : nullptr;
        if (history && messages && !mLines.empty() && messages->GetClientHeight() > 0.f)
            visible = std::clamp(history->GetClientHeight() * float(mLines.size()) / messages->GetClientHeight(), 1.f, float(kShown));
        const auto thumb = slwin::historyThumb(mHistoryTotal, mBack, visible);
        if (thumb.top != mHistoryThumb.top || thumb.height != mHistoryThumb.height)
        {
            mHistoryThumb = thumb;
            dirty("thumbTop");
            dirty("thumbH");
        }
    }

    // Nearby's unread: the lines since it was last shown that someone said (a person or an object), not the
    // system's (a friend online or offline, region notices) and not our own (said from the bar).
    int nearbyUnread() const
    {
        const LLNearbyChatLog& log = LLNearbyChatLog::instance();
        const uint64_t fresh = log.revision() > mNearbySeen ? log.revision() - mNearbySeen : 0;
        int n = 0;
        for (size_t i = 0; i < std::min<uint64_t>(fresh, log.size()) && n < 99; ++i)
        {
            const LLNearbyChatLog::Line& l = log.at(log.size() - 1 - i);
            if (l.source != CHAT_SOURCE_SYSTEM && l.fromID != gAgent.getID())
                ++n;
        }
        return n;
    }

    void scrollBy(int lines)
    {
        const double limit = mHistoryTotal ? double(mHistoryTotal - 1) : 0.0;
        const size_t back = size_t(std::clamp(double(mBack) + lines, 0.0, limit));
        mBackPx = 0.f; // whole messages (Page Up/Down, the bar, a held selection)
        mBackDeficit = 0.f;
        if (back != mBack)
        {
            mBack = back;
            refreshMessages(false); // (the revision has the place: the lines still shown keep their rich text)
        }
    }

    // The shown messages' heights in dp, the newest first; a request's row goes with the message above it
    // (requests are not counted in mBack).
    std::vector<float> shownHeights() const
    {
        std::vector<float> out;
        Rml::Element* msgs = doc ? doc->GetElementById("msgs") : nullptr;
        if (!msgs || !doc->GetContext()) return out;
        const float density = doc->GetContext()->GetDensityIndependentPixelRatio();
        float carry = 0.f;
        for (int i = msgs->GetNumChildren() - 1; i >= 0; --i)
        {
            Rml::Element* row = msgs->GetChild(i);
            if (!row || !row->IsClassSet("msg")) continue;
            const float h = row->GetBox().GetSize(Rml::BoxArea::Margin).y / density;
            const int idx = row->GetAttribute<int>("line-index", -1);
            if (idx >= 0 && size_t(idx) < mLines.size() && mLines[size_t(idx)].request) { carry += h; continue; }
            out.push_back(h + carry);
            carry = 0.f;
        }
        return out;
    }

    // The wheel: a distance, into the newest shown message before past it (slchat::movePlace).
    void scrollDp(float dp)
    {
        if (dp == 0.f || mBackDeficit < 0.f) return; // (a move newer still settling: the next notch waits a frame)
        const size_t limit = mHistoryTotal ? mHistoryTotal - 1 : 0;
        const slchat::LogPlace p = slchat::movePlace({ mBack, mBackPx, 0.f }, dp, shownHeights(), limit);
        mBackPx = p.px;
        mBackDeficit = p.deficit;
        mDeficitFrame = LLFrameTimer::getFrameCount();
        if (p.back != mBack)
        {
            mBack = p.back;
            refreshMessages(false);
        }
        applyBackPx();
    }

    // (every frame) A move newer past the newest shown message goes on once the next one is laid out.
    void settleScroll()
    {
        if (mBackDeficit < 0.f && LLFrameTimer::getFrameCount() > mDeficitFrame + 1)
        {
            const std::vector<float> heights = shownHeights();
            const size_t limit = mHistoryTotal ? mHistoryTotal - 1 : 0;
            const slchat::LogPlace p = slchat::settlePlace({ mBack, 0.f, mBackDeficit }, heights.empty() ? 0.f : heights[0], limit);
            mBackPx = p.px;
            mBackDeficit = p.deficit;
            mDeficitFrame = LLFrameTimer::getFrameCount();
            if (p.back != mBack)
            {
                mBack = p.back;
                refreshMessages(false);
            }
        }
        applyBackPx();
    }

    // The log's bottom edge `mBackPx` dp into the newest shown message.
    void applyBackPx()
    {
        if (mBackPx == mAppliedPx) return;
        if (Rml::Element* msgs = doc ? doc->GetElementById("msgs") : nullptr)
        {
            msgs->SetProperty("bottom", llformat("%.1fdp", -mBackPx));
            mAppliedPx = mBackPx;
        }
    }

    // #1709: scrolled back, new lines leave the view where it is (at the bottom it follows them).
    // `count` only grows with new lines: nearby, the log's revision; a conversation, its messages.
    void keepView(const LLUUID& s, uint64_t count)
    {
        if (s != mSeenSession || (!mBack && mBackPx <= 0.f))
        {
            mNewCount = 0; // at the newest (or another conversation): nothing waits below
            mNewFrom.clear();
        }
        if (s == mSeenSession && count > mSeenCount)
        {
            const bool back = mBack || mBackPx > 0.f;
            // a little way up the newest message is scrolled back too: the new lines leave it where it is
            mBack = !mBack && mBackPx > 0.f ? size_t(count - mSeenCount) : slchat::backAfterNew(mBack, count - mSeenCount);
            if (back)
                noteNew(s, size_t(count - mSeenCount));
        }
        mSeenSession = s;
        mSeenCount   = count;
    }

    // The newest `added` lines came in while the view was back: who said them (people and objects, not
    // the system nor us), counted for the note at the log's foot.
    void noteNew(const LLUUID& s, size_t added)
    {
        auto note = [this](const std::string& from)
        {
            if (from.empty()) return;
            ++mNewCount;
            if (std::find(mNewFrom.begin(), mNewFrom.end(), from) == mNewFrom.end()) mNewFrom.push_back(from);
        };
        if (s.isNull())
        {
            const LLNearbyChatLog& log = LLNearbyChatLog::instance();
            for (size_t i = log.size() - std::min(added, log.size()); i < log.size(); ++i)
                if (const auto& l = log.at(i); l.source != CHAT_SOURCE_SYSTEM && l.fromID != gAgentID)
                    note(l.from);
        }
        else if (LLIMModel::LLIMSession* session = LLIMModel::instance().findIMSession(s))
        {
            const auto& msgs = session->mMsgs; // (oldest first)
            for (size_t i = msgs.size() - std::min(added, msgs.size()); i < msgs.size(); ++i)
                if (msgs[i].mFromID.notNull() && msgs[i].mFromID != gAgentID && !msgs[i].mIsRegionMsg)
                    note(msgs[i].mFrom);
        }
    }

    // #1709: a selection held above or below the log scrolls it (as the classic log), each frame
    // while the button is held, and reaches the line at the edge it scrolls past.
    void autoScrollSelection(S32 dy)
    {
        Rml::Element* history = doc ? doc->GetElementById("history") : nullptr;
        Rml::Context* c       = doc ? doc->GetContext() : nullptr;
        if (!history || !c || !mSelPressKnown)
            return;
        const float dp      = c->GetDensityIndependentPixelRatio();
        const float pointer = mSelPressY - float(dy) * LLNewUIWindows::instance().density(); // RmlUi px (dy: UI units, up)
        const float top = history->GetAbsoluteTop(), height = history->GetClientHeight();
        if (pointer >= top && pointer <= top + height)
        {
            mAutoScroll = {};
            return;
        }
        float lineDp = 20.f; // the shown messages' mean height
        if (Rml::Element* msgs = doc->GetElementById("msgs"); msgs && !mLines.empty() && msgs->GetClientHeight() > 0.f)
            lineDp = std::max(msgs->GetClientHeight() / dp / float(mLines.size()), 1.f);
        if (const int lines = slchat::autoScrollLines(mAutoScroll, (pointer - top) / dp, height / dp, LLFrameTimer::getFrameDeltaTimeF32(), lineDp))
            scrollBy(lines);
        // the line at the edge (from the last layout; the next frame has the scrolled one)
        const Rml::Vector2f at(history->GetAbsoluteLeft() + 12.f * dp, pointer < top ? top + 1.f : top + height - 1.f);
        if (Rml::Element* msg = messageAt(at.x, at.y))
        {
            const int index = msg->GetAttribute<int>("line-index", -1);
            mSelFocus     = mLines[size_t(index)].historyIndex;
            mSelFocusBody = bodyText(msg);
            mSelFocusAt   = pointer < top ? slchat::kHead : int(mSelFocusBody.size());
        }
        markSelection();
    }

    // ---- find in the conversation (Ctrl+F, llnewuichatfind.h): every message the panel holds, the sender's
    // name and the text, case-insensitively; matches are boxes behind the characters (findBoxes), the log's
    // text untouched. "Search older messages" reads the conversation's transcript a page at a time. ----
public:
    // Ctrl+F: the bar opens (or its field comes back), the query selected to type over.
    void openFind()
    {
        if (mContactsOn) showContacts(false);
        if (!mFindOn)
        {
            mFindOn = true;
            dirty("findOn");
            mFindSeenConv.reset(); // (found anew in this conversation)
        }
        if (doc) LLNewUIWindows::instance().focus(doc); // the panel is the active one: its field gets the keyboard
        mFindNeedsFocus = true;
        mForce = true;
    }
    // Esc or the bar's x: the bar and its marks go, the chat line has the caret again (the query stays for the
    // next Ctrl+F).
    void closeFind()
    {
        if (!mFindOn) return;
        if (Rml::Element* field = doc ? doc->GetElementById("chatFind") : nullptr)
            slnewui::leaveField(field);
        mFindOn = false;
        mFindNeedsFocus = false;
        dirty("findOn");
        mHits.clear();
        mHitCur = -1;
        mNeedle.clear();
        mFindSeenConv.reset();
        updateFindLabel();
        bool any = false;
        for (auto& line : mLines)
            if (!line.findr.empty()) { line.findr.clear(); any = true; }
        if (any) dirty("msgs");
        focusCompose(true);
    }
private:
    // The name a line shows (as updatePresentation), for the find.
    static std::string shownName(const Line& m)
    {
        if (LLViewerChat::hideSenderName(EChatSourceType(m.source), m.sender)) return std::string();
        return m.source == CHAT_SOURCE_AGENT && !m.namesFiltered && m.senderID.notNull() ? slnewui::newuiAvatarName(m.senderID) : m.sender;
    }
    static std::u32string folded(const LLWString& w)
    {
        std::u32string out;
        out.reserve(w.size());
        for (llwchar c : w) out.push_back(slfind::foldChar(char32_t(c)));
        return out;
    }
    // The disk has messages older than the ones held (the transcript beyond the log tail, or for nearby chat
    // the sessions before this one).
    bool diskHasMore(const LLUUID& s)
    {
        if (!logSourceOf(s)) return false;
        if (const Older* o = olderOf(s); o && o->pages) return !o->atStart;
        if (s.isNull()) return true;
        LLIMModel::LLIMSession* session = LLIMModel::instance().findIMSession(s);
        return session && session->isLogTailLoaded() && !session->getLogTail().mAtStart;
    }
    void updateFindLabel()
    {
        const LLUUID s = current();
        const Older* o = mFindOn ? olderOf(s) : nullptr;
        const bool loading = o && o->loading;
        const std::string label = mFindOn ? slfind::label(mHitCur, mHits.size(), !mNeedle.empty()) : std::string();
        const bool offer = mFindOn && slfind::offerOlder(diskHasMore(s), loading, mNeedle.empty(), o ? o->entries.size() : 0);
        const std::string olderText = loading ? std::string("Reading older messages\xE2\x80\xA6") : std::string("Search older messages");
        if (label != mFindLabel) { mFindLabel = label; dirty("findLabel"); }
        if (offer != mFindOlderOn) { mFindOlderOn = offer; dirty("findOlderOn"); }
        if (loading != mFindLoading) { mFindLoading = loading; dirty("findLoading"); }
        if (olderText != mFindOlderText) { mFindOlderText = olderText; dirty("findOlderText"); }
    }
    // The matches anew (the query, the conversation or its history changed). A new query starts at the
    // newest match and shows it; otherwise the current one stays where it still is.
    void runFind(bool newQuery)
    {
        const LLUUID s = current();
        const Shape  h = shapeOf(s);
        std::vector<slfind::Hit> hits;
        mNeedle = slfind::query(slfind::fromUtf8(mFindQuery));
        if (!mNeedle.empty())
            for (size_t pos = 0; pos < h.total; ++pos)
            {
                Line m;
                if (!historyAt(s, h, pos, m)) continue;
                const int n = slfind::lineHits(slfind::fold(slfind::fromUtf8(shownName(m))), slfind::fold(slfind::fromUtf8(m.text)), mNeedle);
                for (int k = 0; k < n; ++k) hits.push_back({ m.historyIndex, pos, k });
            }
        const int cur = newQuery ? slfind::newest(hits) : slfind::keep(mHits, mHitCur, hits);
        mHits.swap(hits);
        mHitCur = cur;
        mFindSeen = mFindQuery;
        mFindSeenRev = h.revision;
        mFindSeenConv = s;
        updateFindLabel();
        if (newQuery) goToHit();
    }
    // Enter (`older`) / Shift+Enter, the bar's arrows: the next match, shown; the field keeps the keyboard.
    void findStep(bool older)
    {
        if (!mFindOn) return;
        if (mFindQuery != mFindSeen) runFind(true);
        mHitCur = slfind::step(mHitCur, mHits.size(), older);
        updateFindLabel();
        goToHit();
        mFindNeedsFocus = true;
    }
    // The current match's message in view: left where it is if it shows, else scrolled to with a few newer
    // messages under it.
    void goToHit()
    {
        if (mHitCur < 0 || size_t(mHitCur) >= mHits.size()) return;
        const slfind::Hit hit = mHits[size_t(mHitCur)];
        Rml::Element* history = doc ? doc->GetElementById("history") : nullptr;
        Rml::Element* msgs = doc ? doc->GetElementById("msgs") : nullptr;
        if (history && msgs)
            for (int i = 0; i < msgs->GetNumChildren(); ++i)
            {
                Rml::Element* msg = msgs->GetChild(i);
                const int index = msg->IsClassSet("msg") ? msg->GetAttribute<int>("line-index", -1) : -1;
                if (index < 0 || size_t(index) >= mLines.size() || mLines[size_t(index)].historyIndex != hit.line) continue;
                const float top = history->GetAbsoluteTop(), bottom = top + history->GetClientHeight();
                const float at = msg->GetAbsoluteTop(), h = msg->GetOffsetHeight();
                if (h > 0.f && at >= top && at + h <= bottom) return; // (shows: nothing moves)
                break;
            }
        const size_t back = slfind::backFor(hit.pos, shapeOf(current()).total, 3);
        mBackPx = 0.f;
        mBackDeficit = 0.f;
        if (back != mBack)
        {
            mBack = back;
            refreshMessages(false);
        }
    }
    // "Search older messages": the page before the oldest held, read on the chat log thread; it comes in above
    // and the find runs again over it, showing the newest match among the older messages.
    void loadOlder()
    {
        const LLUUID s = current();
        LLChatLogSource::ptr_t src = logSourceOf(s);
        if (!mFindOn || !src || mNeedle.empty()) return;
        Older* o = olderOf(s);
        if (!o)
        {
            Older fresh;
            fresh.source = src;
            o = &(mOlderPages[s] = std::move(fresh));
        }
        if (o->loading || (o->pages && o->atStart)) return;
        const size_t n = slfind::olderPage(o->entries.size());
        if (!n) return;
        LLChatLogCursor before = LLChatLogCursor::end();
        if (!o->entries.empty())
            before = o->entries.front().mBegin;
        else if (LLIMModel::LLIMSession* session = s.notNull() ? LLIMModel::instance().findIMSession(s) : nullptr)
        {
            const auto& tail = session->getLogTail().mMessages;
            if (!tail.empty()) before = tail.front().mBegin;
        }
        o->loading = true;
        const U32 request = ++o->request;
        const std::weak_ptr<char> life = mLifetime;
        src->loadPage(before, S32(n), [this, life, s, request, src](const LLChatLogPage& page)
            {
                if (life.expired()) return;
                auto it = mOlderPages.find(s);
                if (it == mOlderPages.end() || it->second.request != request || it->second.source != src) return;
                olderIn(s, page);
            });
        updateFindLabel();
    }
    void olderIn(const LLUUID& s, const LLChatLogPage& page)
    {
        Older& o = mOlderPages[s];
        const uint64_t below = o.firstIndex; // older than everything held before
        o.loading = false;
        ++o.pages;
        o.entries.insert(o.entries.begin(), page.mMessages.begin(), page.mMessages.end());
        o.firstIndex -= page.mMessages.size();
        o.atStart = page.mAtStart || page.mMessages.empty() || slfind::olderPage(o.entries.size()) == 0;
        if (s != current() || !mFindOn)
        {
            updateFindLabel();
            return;
        }
        refreshMessages(true); // (the older pages above: the view, counted from the newest, stays)
        runFind(false);
        if (const int older = slfind::newestBelow(mHits, below); older >= 0)
        {
            mHitCur = older;
            updateFindLabel();
            goToHit();
        }
    }
    // Each frame while the bar is open: its field's caret, the matches as the query or the history change, and
    // their boxes from the last layout (as the selection's).
    void syncFind(F64 now)
    {
        if (mFindNeedsFocus && doc)
            if (auto* field = dynamic_cast<Rml::ElementFormControlInput*>(doc->GetElementById("chatFind"));
                field && field->IsVisible(true) && field->Focus())
            {
                field->SetSelectionRange(0, int(field->GetValue().size()));
                mFindNeedsFocus = false;
            }
        const LLUUID s = current();
        if (mFindQuery != mFindSeen || !mFindSeenConv || *mFindSeenConv != s)
            runFind(true);
        else if (now >= mFindNext && shapeOf(s).revision != mFindSeenRev)
        {
            mFindNext = now + kRefresh; // (a busy nearby chat: at most four times a second)
            runFind(false);
        }
        findBoxes();
    }
    void findBoxes()
    {
        Rml::Element* msgs = doc ? doc->GetElementById("msgs") : nullptr;
        Rml::Context* c    = doc ? doc->GetContext() : nullptr;
        if (!msgs || !c) return;
        const float dp = c->GetDensityIndependentPixelRatio();
        const slfind::Hit* cur = mHitCur >= 0 && size_t(mHitCur) < mHits.size() ? &mHits[size_t(mHitCur)] : nullptr;
        const int len = int(mNeedle.size());
        bool changed = false;
        std::vector<int> at;
        for (int i = 0; i < msgs->GetNumChildren(); ++i)
        {
            Rml::Element* msg = msgs->GetChild(i);
            const int index = msg->IsClassSet("msg") ? msg->GetAttribute<int>("line-index", -1) : -1;
            if (index < 0 || size_t(index) >= mLines.size()) continue;
            Line& line = mLines[size_t(index)];
            std::vector<FindBox> boxes;
            const auto first = std::lower_bound(mHits.begin(), mHits.end(), line.historyIndex,
                                                [](const slfind::Hit& h, uint64_t v) { return h.line < v; });
            if (len && first != mHits.end() && first->line == line.historyIndex)
            {
                std::vector<slnewui::TextBox> parts;
                const float left = msg->GetAbsoluteLeft(), top = msg->GetAbsoluteTop();
                const auto add = [&](Rml::Element* e, std::u32string hay, int nth)
                {
                    slfind::occurrences(hay, mNeedle, at);
                    for (int start : at)
                    {
                        parts.clear();
                        slnewui::textBoxes(e, start, start + len, parts);
                        const bool isCur = cur && cur->line == line.historyIndex && cur->nth == nth;
                        for (const auto& p : parts)
                            boxes.push_back({ std::round((p.left - left) / dp * 2.f) / 2.f, std::round((p.top - top) / dp * 2.f) / 2.f,
                                              std::round(p.width / dp * 2.f) / 2.f, std::round(p.height / dp * 2.f) / 2.f, isCur });
                        ++nth;
                    }
                    return nth;
                };
                // the name first (only its own letters: not the ": " after it), then the text
                const std::u32string name = slfind::fold(slfind::fromUtf8(line.displaySender));
                Rml::ElementList names;
                msg->GetElementsByClassName(names, "from");
                for (Rml::Element* e : names)
                    if (e->IsVisible(true))
                    {
                        std::u32string shown = folded(slnewui::selectableText(e));
                        add(e, shown.substr(0, std::min(shown.size(), name.size())), 0);
                        break;
                    }
                slfind::occurrences(name, mNeedle, at);
                const int nameHits = int(at.size()); // (a name not shown, grouped under the one above, still counts)
                if (Rml::Element* body = bodyOf(msg))
                    add(body, folded(slnewui::selectableText(body)), nameHits);
            }
            if (boxes != line.findr)
            {
                line.findr = std::move(boxes);
                changed = true;
            }
        }
        if (changed) dirty("msgs");
    }
private:
    // ---- the line ----
    void setLine(const std::string& text)
    {
        mLine = text;
        dirty("line");
    }

    void sendLine(MASK mask)
    {
        if (mLine.empty())
            return;
        const std::string text = mLine;
        const LLUUID      s    = current();
        if (s.isNull())
        {
            // The chat bar's Enter keys: shout, whisper, out of character (each optional).
            static LLCachedControl<bool> use_ctrl_shout(gSavedSettings, "FSUseCtrlShout", true);
            static LLCachedControl<bool> use_shift_whisper(gSavedSettings, "FSUseShiftWhisper", true);
            static LLCachedControl<bool> use_alt_ooc(gSavedSettings, "FSUseAltOOC", false);
            SLKeyCommands& keys = SLKeyCommands::instance();
            EChatType      type = CHAT_TYPE_NORMAL;
            bool           ooc  = false;
            if (mask != MASK_NONE && keys.matches("chat_shout", KEY_RETURN, mask))
                type = use_ctrl_shout ? CHAT_TYPE_SHOUT : CHAT_TYPE_NORMAL;
            else if (mask != MASK_NONE && keys.matches("chat_whisper", KEY_RETURN, mask))
                type = use_shift_whisper ? CHAT_TYPE_WHISPER : CHAT_TYPE_NORMAL;
            else if (mask != MASK_NONE && use_alt_ooc && keys.matches("chat_ooc", KEY_RETURN, mask))
                ooc = true;
            LLFloaterIMNearbyChat::sendChatText(utf8str_to_wstring(text), type, ooc);
            gAgent.stopTyping();
        }
        else
        {
            static LLCachedControl<bool> use_alt_ooc(gSavedSettings, "FSUseAltOOC", false);
            const bool ooc = mask != MASK_NONE && use_alt_ooc && SLKeyCommands::instance().matches("chat_ooc", KEY_RETURN, mask);
            if (LLIMModel::LLIMSession* session = LLIMModel::instance().findIMSession(s))
                for (const std::string& piece : LLFloaterIMSession::composeIM(utf8str_to_wstring(text), ooc, nullptr))
                {
                    const std::string filtered = LLFloaterIMSession::filterSendIM(s, session->mOtherParticipantID, piece);
                    if (session->canSendText())   // #1675
                        LLIMModel::sendMessage(filtered, s, session->mOtherParticipantID, session->mType);
                    else if (mQueued.size() < 32)
                        mQueued.push_back({ s, filtered }); // sent once the session is up
                }
            setTyping(false);
        }
        mSent.push_back(text);
        if (mSent.size() > kLineHistory)
            mSent.pop_front();
        mSentAt = -1;
        mBack   = 0;
        mBackPx = 0.f; mBackDeficit = 0.f;
        setLine(std::string());
        setSuggest({});
        mForce = true;
    }

    void flushQueued()
    {
        for (auto it = mQueued.begin(); it != mQueued.end();)
        {
            LLIMModel::LLIMSession* session = LLIMModel::instance().findIMSession(it->first);
            if (!session)
                it = mQueued.erase(it);
            else if (session->canSendText())
            {
                LLIMModel::sendMessage(it->second, it->first, session->mOtherParticipantID, session->mType);
                it = mQueued.erase(it);
            }
            else
                ++it;
        }
    }

    // Typing: the typing animation nearby (as the chat bar), the typing notice in a one-to-one IM.
    // (every refresh) The typing state follows the field as classic's does on every keystroke: nearby,
    // each change restarts the animation (LLAgent stops it 5 s after the last start); in a one-to-one IM,
    // the start goes again every 4 s while keys come and stops 5 s after the last (slchat::imTyping).
    void typingState(F64 now)
    {
        const bool typing = !mLine.empty() && mLine[0] != '/';
        if (mLine != mTypingLine)
        {
            mTypingLine = mLine;
            mTypingKeyAt = now;
        }
        const LLUUID s = current();
        if (s.isNull())
        {
            static LLCachedControl<bool> anim(gSavedSettings, "PlayTypingAnim", true);
            if (slchat::typingRestart(mLine, mTypingStarted))
            {
                if (anim)
                    gAgent.startTyping();
                mTypingStarted = mLine;
                mTypingSent    = true;
            }
            else if (!typing && mTypingSent)
            {
                gAgent.stopTyping();
                mTypingStarted.clear();
                mTypingSent = false;
            }
            return;
        }
        const slchat::TypingSend send = slchat::imTyping(typing, mTypingSent, now, mTypingSentAt, mTypingKeyAt);
        if (send == slchat::TypingSend::Start)
            mTypingSentAt = now;
        if (send != slchat::TypingSend::None)
            setTyping(send == slchat::TypingSend::Start);
    }
    void setTyping(bool typing)
    {
        mTypingSent = typing;
        mTypingStarted.clear();
        const LLUUID s = current();
        LLIMModel::LLIMSession* session = s.notNull() ? LLIMModel::instance().findIMSession(s) : nullptr;
        if (session && session->isP2PSessionType())
            LLIMModel::sendTypingState(s, session->mOtherParticipantID, typing);
    }

    // ---- name completion (Tab): avatars nearby, and the people in this conversation ----
    void setSuggest(const std::vector<std::string>& s)
    {
        if (s == mSuggest)
            return;
        mSuggest      = s;
        mSuggestStale = false;
        // the rows shown: an emoji's glyph apart (its own font), then its ":code:"; a name alone
        mSuggestRows.clear();
        for (size_t i = 0; i < s.size(); ++i)
            mSuggestRows.push_back({ i < mSuggestInsert.size() ? mSuggestInsert[i] : std::string(), s[i] });
        dirty("suggestRows");
        if (mSuggestAt != 0)
        {
            mSuggestAt = 0; // a new list: its first row chosen
            dirty("suggestAt");
        }
    }

    static std::string fold(std::string s)
    {
        return utf8str_tolower(s);
    }

    std::string lastWord() const
    {
        const size_t at = mLine.find_last_of(' ');
        return at == std::string::npos ? mLine : mLine.substr(at + 1);
    }

    // ---- emoji shortcodes in the field (the classic field's): ":hea" suggests, ":heart:" becomes the glyph ----
    void shortcodes()
    {
        const bool maybe = mLine.find(':') != std::string::npos;
        if (!maybe && mSuggestInsert.empty())
            return;
        loadEmoji();
        const std::string replaced = slchat::replaceShortcode(mLine, mEmojiAll);
        if (replaced != mLine)
        {
            emojiUsed(replaced.substr(mLine.find_last_of(':', mLine.size() - 2)));
            setLine(replaced);
            mShortcodeSeen = mLine;
            caretToEnd();
        }
        const std::string token = slchat::emojiToken(mLine);
        std::vector<std::string> labels, inserts;
        if (!token.empty())
            for (size_t i : slchat::emojiSearch(mEmojiAll, token, 6))
            {
                labels.push_back(":" + (mEmojiAll[i].codes.empty() ? token : mEmojiAll[i].codes.front()) + ":");
                inserts.push_back(mEmojiAll[i].glyph);
            }
        if (!inserts.empty() || !mSuggestInsert.empty())
        {
            mSuggestInsert.swap(inserts);
            setSuggest(labels);
        }
    }
    void emojiUsed(const std::string& glyph)
    {
        const LLWString w = utf8str_to_wstring(glyph);
        if (!w.empty()) LLFloaterEmojiPicker::onEmojiUsed(w.front());
    }
    void caretToEnd()
    {
        if (doc)
            if (auto* input = dynamic_cast<Rml::ElementFormControlInput*>(doc->GetElementById("chatLine")))
            {
                input->SetValue(mLine);
                const int end = int(utf8str_to_wstring(mLine).size()); // (characters, not bytes)
                input->SetSelectionRange(end, end);
            }
    }

    Rml::ElementFormControlInput* lineField() const
    {
        return doc ? dynamic_cast<Rml::ElementFormControlInput*>(doc->GetElementById("chatLine")) : nullptr;
    }

    // ---- auto-replace (the classic line's: Preferences > Chat > Auto-replace, AutoReplace) ----
    // Each word that a space typed since `before` ends, while the caret is at the end, as the classic
    // line replaces it when that space is typed.
    void autoReplace(const std::string& before)
    {
        static LLCachedControl<bool> on(gSavedSettings, "AutoReplace", false);
        if (!on || mLine.size() <= before.size() || mLine.compare(0, before.size(), before) != 0)
            return;
        Rml::ElementFormControlInput* input = lineField();
        LLWString w = utf8str_to_wstring(mLine);
        int from = 0, to = 0;
        if (!input) return;
        input->GetSelection(&from, &to, nullptr);
        if (from != to || size_t(to) != w.size())
            return; // (typing in the middle: left alone)
        bool changed = false;
        for (size_t p = utf8str_to_wstring(before).size(); p < w.size(); ++p)
        {
            if (w[p] != ' ')
                continue;
            S32 start = 0, length = 0, cursor = S32(p + 1);
            LLWString replacement;
            LLAutoReplace::instance().autoreplaceCallback(start, length, replacement, cursor, w.substr(0, p + 1));
            if (length <= 0)
                continue;
            w.replace(size_t(start), size_t(length), replacement);
            p = size_t(S32(p) + S32(replacement.size()) - length);
            changed = true;
        }
        if (changed)
        {
            setLine(wstring_to_utf8str(w));
            caretToEnd();
        }
    }

    // ---- spell check (the classic line editor's): words of three letters or more the checker does not
    // know are underlined; not the word still being typed at the end, a /command's or a :code's word ----
    void spellCheck()
    {
        std::vector<SpellSeg> segs;
        const LLWString w = utf8str_to_wstring(mLine);
        const bool on = LLSpellChecker::getUseSpellCheck() && !mLine.empty();
        size_t i = 0, plain = 0;
        auto flush = [&](size_t upto)
        {
            if (upto > plain) segs.push_back({ wstring_to_utf8str(w.substr(plain, upto - plain)), false });
            plain = upto;
        };
        while (on && i < w.size())
        {
            if (!LLStringOps::isAlpha(w[i])) { ++i; continue; }
            size_t end = i + 1;
            while (end < w.size() && (LLWStringUtil::isPartOfWord(w[end]) ||
                   (w[end] == L'\'' && end + 1 < w.size() && LLStringOps::isAlnum(w[end - 1]) && LLStringOps::isAlnum(w[end + 1]))))
                ++end;
            const bool typing   = end == w.size();                              // the word at the end, unfinished
            const bool command  = i > 0 && (w[i - 1] == '/' || w[i - 1] == ':'); // a /command, a :code
            const std::string word = wstring_to_utf8str(w.substr(i, end - i));
            if (!typing && !command && end - i >= 3 && !LLSpellChecker::instance().checkSpelling(word))
            {
                flush(i);
                segs.push_back({ word, true });
                plain = end;
            }
            i = end;
        }
        flush(w.size());
        if (!on) segs.clear();
        if (segs != mSpell)
        {
            mSpell.swap(segs);
            dirty("spell");
        }
    }

    // The underlined copy follows the field's own horizontal scroll.
    void followFieldScroll()
    {
        Rml::ElementFormControlInput* input = lineField();
        Rml::Element* text = doc ? doc->GetElementById("spellText") : nullptr;
        if (!input || !text || !doc->GetContext())
            return;
        const float density = doc->GetContext()->GetDensityIndependentPixelRatio();
        const float left = density > 0.f ? -input->GetScrollLeft() / density : 0.f;
        if (left != mSpellLeft)
        {
            text->SetProperty("left", llformat("%.2fdp", left));
            mSpellLeft = left;
        }
    }

    // The line's right-click menu: a misspelled word's suggestions, Add to dictionary and Ignore (the classic
    // line editor's), then Cut, Copy, Paste and Select all.
    void lineMenu(const Rml::Event& event)
    {
        Rml::ElementFormControlInput* input = lineField();
        if (!input || !doc || !doc->GetContext()) return;
        std::vector<LLNewUIMenus::Action> rows;
        const std::weak_ptr<char> life = mLifetime;
        // the misspelled word under the pointer (its underlined copy's span)
        const float x = event.GetParameter<float>("mouse_x", 0.f);
        int seg = -1;
        if (Rml::Element* text = doc->GetElementById("spellText"))
            for (int c = 0, k = 0; c < text->GetNumChildren(); ++c)
            {
                Rml::Element* span = text->GetChild(c);
                if (!span || span->GetTagName() != "span") continue;
                const float l = span->GetAbsoluteLeft(), r = l + span->GetBox().GetSize(Rml::BoxArea::Border).x;
                if (x >= l && x < r && size_t(k) < mSpell.size() && mSpell[size_t(k)].bad) { seg = k; break; }
                ++k;
            }
        if (seg >= 0)
        {
            const std::string word = mSpell[size_t(seg)].text;
            std::vector<std::string> suggestions;
            LLSpellChecker::instance().getSuggestions(word, suggestions);
            if (suggestions.size() > 5) suggestions.resize(5);
            for (const std::string& s : suggestions)
            {
                LLNewUIMenus::Action a;
                a.label = s;
                a.run   = [this, life, seg, word, s]
                {
                    if (life.expired() || size_t(seg) >= mSpell.size() || mSpell[size_t(seg)].text != word) return;
                    std::string line;
                    for (size_t j = 0; j < mSpell.size(); ++j) line += j == size_t(seg) ? s : mSpell[j].text;
                    setLine(line);
                    focusLineEnd();
                };
                rows.push_back(std::move(a));
            }
            if (suggestions.empty())
            {
                LLNewUIMenus::Action none;
                none.label = "No suggestions";
                none.off   = true;
                rows.push_back(std::move(none));
            }
            LLNewUIMenus::Action add;
            add.label     = "Add to dictionary";
            add.lineAbove = true;
            add.run = [this, life, word] { if (life.expired()) return; LLSpellChecker::instance().addToCustomDictionary(word); spellCheck(); };
            rows.push_back(std::move(add));
            LLNewUIMenus::Action ignore;
            ignore.label = "Ignore";
            ignore.run = [this, life, word] { if (life.expired()) return; LLSpellChecker::instance().addToIgnoreList(word); spellCheck(); };
            rows.push_back(std::move(ignore));
        }
        int from = 0, to = 0;
        Rml::String selected;
        input->GetSelection(&from, &to, &selected);
        const bool any = from != to;
        auto edit = [&](const char* label, bool enabled, std::function<void()> run)
        {
            LLNewUIMenus::Action a;
            a.label     = label;
            a.off       = !enabled;
            a.lineAbove = rows.size() && std::string(label) == "Cut";
            a.run       = std::move(run);
            rows.push_back(std::move(a));
        };
        edit("Cut", any, [this, life, from, to, selected]
        {
            if (life.expired()) return;
            const LLWString text = utf8str_to_wstring(selected);
            LLClipboard::instance().copyToClipboard(text, 0, S32(text.size()));
            replaceRange(from, to, LLWString());
        });
        edit("Copy", any, [life, selected]
        {
            if (life.expired()) return;
            const LLWString text = utf8str_to_wstring(selected);
            LLClipboard::instance().copyToClipboard(text, 0, S32(text.size()));
        });
        edit("Paste", LLClipboard::instance().isTextAvailable(), [this, life, from, to]
        {
            if (life.expired()) return;
            LLWString text;
            LLClipboard::instance().pasteFromClipboard(text);
            LLWStringUtil::replaceChar(text, '\n', ' '); // (one line: a pasted line break is a space)
            LLWStringUtil::replaceChar(text, '\r', ' ');
            replaceRange(from, to, text);
        });
        edit("Select all", !mLine.empty(), [this, life]
        {
            if (life.expired()) return;
            if (Rml::ElementFormControlInput* field = lineField()) { field->Focus(); field->Select(); }
        });
        showMenuAt(std::move(rows), event);
    }

    // The line with characters [from, to) replaced by `text`, the caret after it.
    void replaceRange(int from, int to, const LLWString& text)
    {
        LLWString w = utf8str_to_wstring(mLine);
        from = std::clamp(from, 0, int(w.size()));
        to   = std::clamp(to, from, int(w.size()));
        w.replace(size_t(from), size_t(to - from), text);
        setLine(wstring_to_utf8str(w));
        if (Rml::ElementFormControlInput* field = lineField())
        {
            field->Focus();
            field->SetValue(mLine);
            const int caret = from + int(text.size());
            field->SetSelectionRange(caret, caret);
        }
    }

    void focusLineEnd()
    {
        if (Rml::ElementFormControlInput* field = lineField()) field->Focus();
        caretToEnd();
    }

    // ---- gesture triggers: "/tr" offers "/troo" (the classic field completes it), in Nearby chat only ----
    void gestureTriggers()
    {
        static LLCachedControl<bool> on(gSavedSettings, "ChatAutocompleteGestures", true);
        std::vector<std::string> out;
        if (on && !mContactsOn && current().isNull() && !mLine.empty() && mLine[0] == '/')
        {
            std::vector<std::string> triggers;
            for (const auto& active : LLGestureMgr::instance().getActiveGestures())
                if (active.second && !active.second->getTrigger().empty())
                    triggers.push_back(active.second->getTrigger());
            out = slchat::gestureMatches(mLine, triggers, 6);
        }
        if (out.empty() && !mSuggestGesture)
            return; // (another list may be showing: an emoji's, names')
        mSuggestGesture = !out.empty();
        if (mSuggestGesture) mSuggestInsert.clear();
        setSuggest(out);
    }

    void suggestNames(bool completeSingle)
    {
        const std::string word = fold(lastWord());
        if (word.size() < 2)
        {
            setSuggest({});
            return;
        }
        uuid_vec_t ids;
        LLWorld::getInstance()->getAvatars(&ids, nullptr, gAgent.getPositionGlobal(), 96.f);
        if (LLIMModel::LLIMSession* session = LLIMModel::instance().findIMSession(current()))
            ids.push_back(session->mOtherParticipantID);
        std::vector<std::string> out;
        for (const LLUUID& id : ids)
        {
            if (id == gAgentID || !slnewui::avatarPresentationAllowed(id)) continue;
            const auto label=slnewui::newuiAvatarSortName(id);
            if (fold(slnewui::newuiAvatarSearch(id)).find(word)!=std::string::npos &&
                std::find(out.begin(),out.end(),label)==out.end() && out.size()<6) out.push_back(label);
        }
        if (completeSingle && out.size() == 1)
        {
            mSuggest = out;
            complete(0);
            return;
        }
        setSuggest(out);
    }

    void complete(size_t i)
    {
        if (i >= mSuggest.size())
            return;
        if (mSuggestGesture)
        {
            // a gesture's trigger: the line becomes it (Enter then plays it)
            setLine(mSuggest[i]);
            mGestureSeen = mLine; // (whole now: nothing more to offer)
            mSuggestGesture = false;
            setSuggest({});
            caretToEnd();
            return;
        }
        if (i < mSuggestInsert.size())
        {
            // an emoji: its glyph in place of the ":code" being typed (the classic field's)
            const size_t colon = mLine.find_last_of(':');
            const std::string glyph = mSuggestInsert[i];
            setLine((colon == std::string::npos ? mLine : mLine.substr(0, colon)) + glyph);
            emojiUsed(glyph);
            mSuggestInsert.clear();
            setSuggest({});
            caretToEnd();
            return;
        }
        const size_t at = mLine.find_last_of(' ');
        setLine((at == std::string::npos ? std::string() : mLine.substr(0, at + 1)) + mSuggest[i] + " ");
        setSuggest({});
        if (doc)
            if (Rml::Element* line = doc->GetElementById("chatLine"))
                line->Focus();
    }

    bool                     mSingle = false;
    std::vector<Conv>        mConvs;
    size_t                   mCurrent = 0;
    int                      mCurrentInt = 0;
    std::vector<Tab>         mTabs;
    LLHandle<LLView> mObjectMenu, mShownMenu, mGroupMenu;
    slcontact::Rest mRest;                       // decision 21: the card on a rest of the pointer
    FriendsChanged  mFriends{ this };        // (added in the constructor, removed in the destructor)
    Rml::ObserverPtr<Rml::Element> mRestAnchor;  // the row the card opened beside
    uint64_t mNameRevision=~uint64_t(0);
    std::string mHoverCardUrl;
    F64 mHoverCardNext = 0;
    float mCardPointerX = 0, mCardPointerY = 0;
    unsigned mHoverCardPositionFrames = 0;
    // boards 7a-7c (llnewuichatpanel.h)
    enum class DragKind { None, Thumb, Handle, Select };
    DragKind mDrag = DragKind::None;
    bool mColWide = false;
    float mColW = slchat::kColumnCollapsedDp;
    slchat::Column mHandleColumn;
    float mHandleDx = 0.f;
    bool mHandleDragged = false;
    bool mContactsOn = false;
    struct Activity { F64 time = 0.0; uint64_t count = 0; uint64_t opened = 0; bool seen = false; };
    std::map<LLUUID, Activity> mActivity; // sortConversations: last activity and opening order per conversation
    uint64_t mOpenedCount = 0;
    std::string mContactQuery, mContactPrev;
    std::vector<KRow> mKRows;
    std::vector<LLUUID> mKIds;
    std::vector<slchat::Section> mKSections;
    slchat::ContactsView mKView;
    int mKSelected = -1; // the filter's Up / Down choice
    F64 mContactsNext = 0;
    bool mTipOn = false, mTipFriend = false;
    float mTipX = 0.f, mTipY = 0.f;
    std::string mTipName, mTipCap;
    int mTipRow = -2;
    F64 mTipSince = 0;
    bool mSelOn = false, mSelDragged = false, mSelPressKnown = false, mSelPressKnownAtEnd = false;
    uint64_t mSelAnchor = 0, mSelFocus = 0, mSelPress = 0;
    int mSelAnchorAt = 0, mSelFocusAt = 0;       // #1704 the characters at its ends (slchat::kHead: before the time)
    LLWString mSelAnchorBody, mSelFocusBody;     // those lines' text as laid out when pointed at (copied from)
    float mSelPressX = 0.f;
    F64 mClickAt = 0.0;
    int mClicks = 0;
    float mSelPressY = 0.f; // RmlUi px
    slchat::AutoScroll mAutoScroll;
    LLUUID mSeenSession; uint64_t mSeenCount = 0; // keepView
    bool mEmojiOpen = false, mFieldNeedsFocus = false;
    std::string mEmojiQuery, mEmojiPrev;
    std::vector<EmojiCell> mEmojis;
    std::vector<slchat::Emoji> mEmojiAll;
    std::vector<llwchar> mEmojiChars, mEmojiPicked;
    std::string mLinkColor;
    std::unique_ptr<LLPanelPeopleMenus::NearbyPeopleContextMenu> mAvatarMenu;
    std::shared_ptr<char> mLifetime = std::make_shared<char>();
    boost::signals2::scoped_connection mNearbyChanged, mIMChanged;
    bool mMessagesPending=false, mObserving=false;
    bool mGrouped = false;
    std::vector<Line>        mLines;
    std::vector<Action>      mActs;
    boost::signals2::scoped_connection mRequestEvents;
    unsigned mRequestLayoutFrames=0;
    std::vector<ConversationRequest> mRequests; // 128, including settled outcomes; existing toasts handle overflow
    std::vector<std::string> mSuggest;
    std::vector<SuggestRow>  mSuggestRows; // what the list shows (setSuggest)
    std::vector<std::string> mSuggestInsert; // emoji suggestions: the glyph each row inserts (empty: names)
    int                      mSuggestAt = 0; // the suggestion Up / Down chose (Enter, Tab take it)
    std::string              mShortcodeSeen; // the line shortcodes last looked at
    bool                     mSuggestStale = false;
    bool                     mSuggestGesture = false; // the list shows gesture triggers (gestureTriggers)
    std::vector<SpellSeg>    mSpell;                  // the line word by word, misspelled ones marked (spellCheck)
    std::string              mTypedSeen;              // the line auto-replace and spell check last saw
    float                    mSpellLeft = 0.f;        // the underlined copy's offset (followFieldScroll)
    int                      mChatFont = 1;           // ChatFontSize: 0 small, 1 medium, 2 big
    size_t                   mNewCount = 0;           // lines in from others while scrolled back (noteNew)
    std::vector<std::string> mNewFrom;                // who said them, in order
    std::string              mNewerText;              // the note at the log's foot
    std::string              mGestureSeen;            // the line gestureTriggers last saw
    std::string              mPeer, mOlderText, mEmptyText, mTyping, mLine, mHint;
    std::map<LLUUID, Older>  mOlderPages; // per conversation (null: nearby), read in by a find (loadOlder)
    // the find bar (Ctrl+F)
    bool                     mFindOn = false, mFindOlderOn = false, mFindLoading = false, mFindNeedsFocus = false;
    std::string              mFindQuery, mFindLabel, mFindOlderText, mFindSeen; // (seen: the query the matches are of)
    uint64_t                 mFindSeenRev = 0;
    std::optional<LLUUID>    mFindSeenConv;
    std::vector<slfind::Hit> mHits;       // oldest first
    int                      mHitCur = -1;
    std::u32string           mNeedle;     // the query folded
    F64                      mFindNext = 0.0;
    bool                     mOlder = false, mStamps = true, mForce = true, mTypingSent = false;
    std::string              mTypingLine, mTypingStarted; // the field at the last refresh / at the last nearby start
    F64                      mTypingKeyAt = 0.0, mTypingSentAt = 0.0; // the last change of the field / the last IM start
    slwin::HistoryThumb      mHistoryThumb, mHistoryDragThumb;
    size_t                   mHistoryTotal = 0, mHistoryDragBack = 0;
    float                    mHistoryDragHeight = 0.f;
    size_t                   mBack     = 0; // messages hidden below (scrolled up by this many)
    float                    mBackPx = 0.f, mBackDeficit = 0.f, mAppliedPx = 0.f; // dp into the newest shown; a move newer settling
    U32                      mDeficitFrame = 0;
    uint64_t                 mRevision = ~0ull, mNearbySeen = 0;
    F64                      mNext     = 0;
    std::deque<std::string>  mSent;
    int                      mSentAt = -1;
    std::string              mDraft; // the line being typed when Up first went into the history
    std::vector<std::pair<LLUUID, std::string>> mQueued;
};

bool isTornOff(const LLUUID& session, const ChatWindow* except)
{
    return std::any_of(gChats.begin(), gChats.end(), [&](const ChatWindow* c) { return c != except && c->single() && c->shows(session); });
}

// Conversations started anywhere (People's IM, a profile's IM button, ...) show here while the
// native windows are on (llimview.h).
} // namespace

bool slNewUIShowConversation(const LLUUID& session)
{
    if (!LLNewUIWindows::instance().nativeOn("chat")) // (task 18: the windows run; chat on its flag)
        return false;
    for (ChatWindow* c : gChats)
        if (c->single() && c->shows(session))
        {
            LLNewUIWindows::instance().open("chat", session.asString());
            return true;
        }
    if (auto* window = LLNewUIWindows::instance().open("chat"))
    {
        window->reveal(session.isNull() ? std::string("nearby") : session.asString());
        return true;
    }
    return false;
}

bool slNewUIStartChat(bool typing)
{
    LLNewUIWindows& windows = LLNewUIWindows::instance();
    if (!windows.nativeOn("chat"))
        return false;
    // The Chat panel showing (the active one first): its line, in the conversation it shows; the line's
    // placeholder ("Message nearby", "Message <name>") and the column's ring say where it goes.
    ChatWindow* shown = nullptr;
    for (ChatWindow* c : gChats)
        if (c->showing() && !windows.collapsed(c) && !windows.hiddenTab(c) && (!shown || c == windows.activeWindow()))
            shown = c;
    if (shown)
    {
        if (shown->contactsShown()) // (Contacts has no line: back to the conversation it was on)
            shown->reveal(shown->current().isNull() ? std::string("nearby") : shown->current().asString());
        windows.open("chat", shown->arg); // in front, its line focused (LLNewUIWindow::openField)
        if (typing) shown->takeLineNow();
        return true;
    }
    // Closed (or folded away): it opens on Nearby chat (decision 6.8), the line focused.
    if (!slNewUIShowConversation(LLUUID::null))
        return false;
    if (typing)
        for (ChatWindow* c : gChats)
            if (!c->single() && c->showing()) { c->takeLineNow(); break; }
    return true;
}

// #703 Login: the conversation the Chat panel opens on once its windows start (the newest asked meanwhile).
static std::optional<LLUUID> gOpenAtStart;

bool slNewUIChatComing()
{
    return slroute::coming("chat", LLNewUIWindows::instance().routeState(), slRmlUiMode() == 2);
}

void slNewUIChatStarted()
{
    if (!gOpenAtStart)
        return;
    const LLUUID session = *gOpenAtStart;
    gOpenAtStart.reset();
    if (session.isNull() || (gIMMgr && gIMMgr->hasSession(session))) // (not one that ended meanwhile)
        slNewUIOpenForMessage(session);
}

bool slNewUIOpenForMessage(const LLUUID& session)
{
    LLNewUIWindows& windows = LLNewUIWindows::instance();
    if (!windows.nativeOn("chat"))
    {
        if (!slNewUIChatComing())
            return false;
        gOpenAtStart = session; // (it opens once the windows run: slNewUIChatStarted)
        return true;
    }
    for (ChatWindow* c : gChats)
        if (c->showing() && !windows.collapsed(c) && !windows.hiddenTab(c))
            return true;
    LLNewUIWindow* was = windows.activeWindow();
    const bool     ok  = slNewUIShowConversation(session);
    windows.activate(was); // (its line is not focused: the opened panel is not the active one)
    return ok;
}

bool slNewUIChatFindUnderPointer()
{
    for (ChatWindow* c : gChats)
    {
        Rml::Context* context = c->doc ? c->doc->GetContext() : nullptr;
        Rml::Element* hover   = context ? context->GetHoverElement() : nullptr;
        if (hover && hover->GetOwnerDocument() == c->doc && c->doc->IsVisible() && !c->contactsShown())
        {
            c->openFind();
            return true;
        }
    }
    return false;
}

bool slNewUIChatShowsNearby()
{
    LLNewUIWindows& windows = LLNewUIWindows::instance();
    return std::any_of(gChats.begin(), gChats.end(), [&](const ChatWindow* c)
                       { return c->showsNearbyNow() && !windows.collapsed(c) && !windows.hiddenTab(c); });
}

bool slNewUIChatShows(const LLUUID& session)
{
    LLNewUIWindows& windows = LLNewUIWindows::instance();
    return session.notNull() && std::any_of(gChats.begin(), gChats.end(), [&](const ChatWindow* c)
                                            { return c->showsNow(session) && !windows.collapsed(c) && !windows.hiddenTab(c); });
}

// What waits for the status area's chat chip (read only): the IM conversations with unread lines, and the
// requests (notifications the cards leave to the Conversations) still asking. `newest` is the unread
// conversation whose last line is the newest (null: none). Requests count only while these windows,
// their home, are on.
void slNewUIChatWaiting(int& conversations, int& requests, LLUUID& newest)
{
    conversations = requests = 0;
    newest.setNull();
    U32 newestAt = 0;
    for (const auto& [id, session] : LLIMModel::instance().mId2SessionMap)
    {
        if (!session || session->mNumUnread <= 0)
            continue;
        const U32 at = session->mMsgs.empty() ? 0 : session->mMsgs.back().mTimestamp;
        if (++conversations == 1 || at > newestAt)
        {
            newest   = id;
            newestAt = at;
        }
    }
    if (!LLNewUIWindows::instance().nativeOn("chat") || !LLNotifications::instanceExists())
        return;
    if (const auto channel = LLNotifications::instance().getChannel("Visible"))
        channel->forEachNotification(
            [&requests](LLNotificationPtr n)
            {
                if (n && n->isActive() && !n->isRespondedTo() &&
                    slnote::routeOf(n->getType(), n->getName(), false) == slnote::Route::Request)
                    ++requests;
            });
}

void slNewUIRegisterChat(LLNewUIWindows& windows)
{
    LLCommandIndex::Entry names;
    names.id="newui:display-names";
    names.label="Append (username) to display names";
    names.path="New interface / Names";
    names.action=[]() { gSavedSettings.setBOOL("UINewShowUsernames",!gSavedSettings.getBOOL("UINewShowUsernames")); };
    names.isChecked=[]() { return gSavedSettings.getBOOL("UINewShowUsernames"); };
    LLCommandIndex::addCommand(std::move(names));
    LLNewUIWindows::Kind k;
    k.kind    = "chat";
    k.title   = "Conversations";
    k.place   = { 24.f, -48.f, 428.f, 288.f }; // bottom left, 48 dp above the edge (decision 6.1, board 7a)
    k.minW    = 300.f;
    k.minH    = 220.f;
    k.multi   = true; // torn-off conversations
    k.restore = true;
    k.make    = [](const std::string& arg) -> std::unique_ptr<LLNewUIWindow> { return std::make_unique<ChatWindow>(arg); };
    windows.registerKind(k);
    gSLShowConversationHook = [](const LLUUID& session)
        { return LLFloaterReg::dispatchOpenRequest("im_container", LLSD(session)); };
}
