#include "llnewuichatrequestmodel.h"
#include "llnewuiavatarnames.h"
#include "llnewuimenucatalog.h"
#include "llnewuimenunav.h"
#include "llnewuiicons.h"
// #703 slrmluilab --newui (see rmluilab_newui.h): the new interface's documents over sample data.
#include "rmluilab_newui.h"

#include "llcommandsurface.h"
#include "llnewuidocs.h"
#include "llnewuikitstyle.h"
#include "llnewuiinventoryview.h"
#include "llnewuiwindowdocs.h"
#include "llnewuiwindowdock.h"
#include "llnewuistatusdocs.h"
#include "llnewuiimagegeometry.h"
#include "llnewuipinbar.h"
#include "llnewuipindrag.h"
#include <RmlUi/Core/ElementUtilities.h>
#include "llnewuistand.h"
#include "llnewuibarlayout.h"
#include "llnewuiplacelist.h" // task 22: the place field's rows
#include "llnewuichatrail.h"
#include "llnewuichatpopup.h"
#include "llnewuichatpanel.h" // boards 7a-7c
#include "llnewuipersondocs.h" // #703 task 20
#include "llnewuicontactmarks.h" // #703 decision 21
#include "llnewuipeoplelist.h" // #703 decision 19: Nearby's place groups and marks
#include "llnewuiprofiledocs.h" // #703 Profile (board 9b)
#include "llnewuiprofilepage.h"
#include "llnewuiprofileview.h"
#include "llnewuistreamdocs.h" // #703 the stream (decision 6.6)
#include "llnewuiworldmenudocs.h" // #703 the world menu (decision 14)
#include "llnewuiworldrows.h"
#include "slchatstream.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementUtilities.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/StringUtilities.h>
#include <RmlUi/Core/DecorationTypes.h>
#include <RmlUi/Core/Decorator.h>
#include <RmlUi/Core/Geometry.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/RenderManager.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <stdexcept>
#include <vector>

namespace
{
std::string gIcons;

// llimage(<name> [solid]): one stretched quad of the image's PNG, coloured by image-color.
class LabImageDecorator final : public Rml::Decorator
{
public:
    bool init(Rml::Texture texture) { return AddTexture(texture) >= 0; }
    Rml::DecoratorDataHandle GenerateElementData(Rml::Element* element, Rml::BoxArea paint_area) const override
    {
        const Rml::ComputedValues& computed = element->GetComputedValues();
        const Rml::RenderBox       box      = element->GetRenderBox(paint_area);
        Rml::Mesh                  mesh;
        Rml::MeshUtilities::GenerateQuad(mesh, box.GetFillOffset(), box.GetFillSize(), computed.image_color().ToPremultiplied(computed.opacity()),
                                         { 0.f, 0.f }, { 1.f, 1.f });
        auto* geometry = new Rml::Geometry(element->GetRenderManager()->MakeGeometry(std::move(mesh)));
        return reinterpret_cast<Rml::DecoratorDataHandle>(geometry);
    }
    void ReleaseElementData(Rml::DecoratorDataHandle data) const override { delete reinterpret_cast<Rml::Geometry*>(data); }
    void RenderElement(Rml::Element* element, Rml::DecoratorDataHandle data) const override
    {
        reinterpret_cast<Rml::Geometry*>(data)->Render(element->GetAbsoluteOffset(Rml::BoxArea::Border), GetTexture());
    }
};

class LabImageInstancer final : public Rml::DecoratorInstancer
{
    Rml::PropertyId mImage, mMode;

public:
    LabImageInstancer()
    {
        mImage = RegisterProperty("image", "").AddParser("string").GetId();
        mMode  = RegisterProperty("mode", "scale").AddParser("keyword", "scale, solid").GetId();
        RegisterShorthand("decorator", "image, mode", Rml::ShorthandType::FallThrough);
    }
    Rml::SharedPtr<Rml::Decorator> InstanceDecorator(const Rml::String&, const Rml::PropertyDictionary& properties,
                                                     const Rml::DecoratorInstancerInterface& itf) override
    {
        const Rml::Property* image = properties.GetProperty(mImage);
        const Rml::Property* mode  = properties.GetProperty(mMode);
        // As the viewer's instancer: an empty or unknown name is refused (RmlUi warns, --strict
        // fails), so the lab catches what the viewer would log.
        if (!image || image->Get<Rml::String>().empty())
            return nullptr;
        const bool  solid = mode && mode->Get<int>() == 1;
        std::string path  = gIcons + "/" + image->Get<Rml::String>() + (solid ? ".png" : ".color.png");
        std::error_code ec;
        if (!std::filesystem::exists(path, ec))
            return nullptr;
        auto d = Rml::MakeShared<LabImageDecorator>();
        if (!d->init(itf.GetTexture(path)))
            return nullptr;
        return d;
    }
};

// ---- sample models, bound once; scenes change their values ----
struct Row
{
    std::string kind, label, path, shortcut;
    bool        check = false, on = false, off = false;
    std::string              pin;
    std::vector<slcmd::Part> parts;
    bool                     toggle = false, canPin = false;
};
struct ToolCell
{
    std::string id, icon, name;
    bool        on = false, off = false, lifted = false, gap = false; // task 11: dragged pin's slot, the landing gap
};
struct Item // actions, menu rows
{
    std::string label;
    bool        on = true;
};
struct Tab
{
    std::string name;
    int         unread   = 0;
    bool        closable = false;
    std::string avatar = "none", pictureSource;
    bool pictureReady = false, online = false, offline = false, friendFlag = false;
    bool nearby = false, group = false, typing = false;
    std::string initials, initial, disc = "none", count, tip; // boards 7a / 7b (llnewuichat.cpp)
    std::string person; // decision 21: a friend's conversation (the card on a rest)
    bool operator==(const Tab&) const = default;
};
struct KRow // board 7c's Contacts rows (llnewuichat.cpp)
{
    int kind = 0;
    std::string label, count, initial, disc = "none", avatar = "none";
    bool open = true, pictureReady = false, offline = false, groups = false, sel = false;
    std::string person, mapTip, editTip; // decision 21 (board 21): a friend's id and what they let you do
};
struct EmojiCell
{
    std::string glyph, name;
};
struct Contact
{
    std::string name, avatar = "none";
    bool group = false, online = false, offline = false, pictureReady = false;
    bool toOnline = false, toMap = false, toModify = false;
    bool fromOnline = false, fromMap = false, fromModify = false;
    bool operator==(const Contact&) const = default;
};

struct LabSuggest
{
    std::string glyph, text;
};
struct LabSpell
{
    std::string text;
    bool        bad = false;
};

struct SelBox
{
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
};
struct FindBox
{
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    bool  cur = false;
};
struct Line
{
    std::string from, text, time;
    bool        sys = false, hist = false, emote = false, self = false;
    std::string rich, sender, senderUrl; bool groupHead = true;
    std::string cardTitle, cardText, cardImage = "none", cardAvatarUrl;
    std::string requestId, requestStatus;
    bool requestPresent=false;
    std::vector<slnewui::ChatRequestButton> requestButtons;
    bool cardPresent = false, cardPicture = false, cardIsImage = false;
    std::string color = "#dce1e8ff"; bool friendFlag = false, offline = false;
    std::string avatar = "none"; bool pictureReady = false, avatarUser = true, object = false;
    bool sel = false;
    std::vector<SelBox> selr; // #1704 the selection behind its characters (none in the lab)
    std::vector<FindBox> findr; // the find bar's matches behind its characters
};
struct PRow
{
    std::string name, sub;
    bool        online = false, used = false, selected = false, group = false, offline = false;
    std::string status, statusTip, id;
    std::string avatar = "none"; bool pictureReady = false, person = true;
    bool toOnline = false, toMap = false, toModify = false;
    bool fromOnline = false, fromMap = false, fromModify = false;
    bool typing = false, speaking = false, voice = false, friendFlag = false, muted = false, chatRange = false, regionFlag = false, parcelFlag = false, sitting = false, payment = false, notes = false;
    bool nameHidden = false; // #703 task 20 (llnewuipeople.cpp)
    std::string initial;     // #703 task 21 (board 9): the picture's stand-in
    bool header = false, showDot = false, more = false;
    float top = 0.f;
    std::string nameTip, ageChip; // #703 decision 19 (llnewuipeople.cpp)
    bool speakMark = false, typeMark = false, noteMark = false, marks = false;
};
struct IRow
{
    std::string label, deco, twist;
    int         indent = 0;
    bool        used = false, selected = false, worn = false;
    std::string link, wornWord, wornTip;
    bool        noCopy = false, noModify = false, noTransfer = false;
    bool        editing = false; // round 3: its name is the inline rename field's
};

struct ChatModel
{
    std::string              wstatus, title = "Conversations", peer = "Nearby chat", olderText = "12 earlier - scroll up", emptyText, typing, line,
                             hint = "Say something nearby";
    bool                     active = true, single = false, older = true, stamps = true;
    bool grouped=false, pickerOpen=false;
    float thumbTop=0,thumbH=0;
    std::string pickerQuery;
    std::vector<std::string> pickerLabels, pickerStatuses;
    int pickerFriendCount = 0, pickerSelected = 0;
    int                      current = 0;
    std::vector<Tab>         tabs;
    std::vector<Contact> contacts;
    std::vector<Line>        msgs;
    std::vector<Item>        acts;
    std::vector<LabSuggest>  suggest;
    std::vector<LabSpell>    spell; // the line word by word, a misspelled one underlined
    int                      chatFont = 1;
    std::string              newerText;
    int                      suggestAt = 0;
    // boards 7a-7c
    bool colWide = false, contactsOn = false, tipOn = false, tipFriend = false, emojiOpen = false;
    float colW = 47.f, tipX = 0.f, tipY = 0.f;
    std::string contactQuery, tipName, tipCap, emojiQuery;
    bool findOn = false, findOlderOn = false, findLoading = false;
    std::string findQuery, findLabel, findOlderText = "Search older messages";
    std::vector<KRow> krows;
    std::vector<EmojiCell> emojis;
};
struct PeopleModel
{
    std::string              wstatus, title = "People", filter, filterHint = "Filter friends", countText = "7 friends, 4 online", emptyText;
    bool                     active = false, menuOpen = false;
    bool nearby=false, rangeLimited=false;
    float range=162.f;
    int                      view = 0, count = 7;
    float                    thumbTop = 0, thumbH = 0, menuX = 0, menuY = 0;
    std::vector<std::string> views = { "Nearby", "Friends", "Groups", "Recent", "Blocked" };
    std::vector<PRow>        rows;
    std::vector<Item>        acts, menu;
};
struct InvModel
{
    std::string              wstatus, title = "Inventory", filter, status = "11 rows", emptyText;
    bool                     active = false, menuOpen = false;
    int                      view = 0, count = 11;
    float                    thumbTop = 0, thumbH = 0, menuX = 0, menuY = 0;
    std::vector<std::string> views = { "All", "Recent", "Worn" };
    std::vector<IRow>        rows;
    std::vector<Item>        acts, menu;
    bool                     renaming = false; // round 3: the inline rename field
    int                      renameTop = 0, renameIndent = 0;
};

struct MenuItemSample
{
    std::string label{}, hint{};
    bool check = false, on = false, off = false, branch = false, sep = false, tick = false;
    bool bad = false; // an action that destroys (rule 6.5)
};
// A pin bar as LLNewUITools shows it (llnewuitools.cpp BarView).
struct LabBar
{
    std::vector<ToolCell> pins;
    bool bar = false, tab = false, grip = false, peek = false, names = false, more = false, add = false, lifted = false;
    int  style = 0, lit = 0, ghost = 0; // task 11: lit while a drag can land on it, an empty edge's outline
};
// A row of the Menu (llnewuimenus.cpp MainRow) and an item column.
struct LabMainRow
{
    std::string label, hint, id, tip;
    int         at = -1;
    bool        sep = false, grow = false, open = false, sel = false, check = false, on = false, off = false, branch = false,
         pin = false, pinned = false, gear = false, toggle = false, bad = false;
};
struct LabMainCol
{
    std::vector<LabMainRow> rows;
};
// A pin on the top bar (llnewui.cpp BarPin).
struct LabPin
{
    std::string id, label, icon;
    bool        upload = false;
    std::string dom;                    // its element id (dirtyAll: "pin-<n>", "pingap")
    bool        lifted = false, gap = false; // task 11
};
// The top bar's default pins (decision 1): Map and Upload, icon and name.
const std::vector<LabPin> kDefaultPins = { { "newui:map", "Map", "llimage(NewUI_Map_Icon solid)", false },
                                           { "newui:upload", "Upload", "llimage(NewUI_Upload_Icon solid)", true } };
struct Model
{
    std::string           location = "Starfall Isle \xc2\xb7 Tower Loft", hint = "Search or run a command", key = "Ctrl K",
                          menuTip = "Menu (F10)";
    bool navOpen=false;
    int navMode=3, navSelected=-1; // (the upload list: the place's address is the place field's, task 22)
    std::vector<std::string> navLabels;
    std::vector<int> navEnabled, navLine;
    std::string           query = "snap";
    std::string           prompt = slcmd::addPrompt(0), enterWord = "open"; // in-game round 2: + Add's pin mode
    int                   selected = 0;
    std::vector<Row>      rows;
    std::vector<ToolCell> tools;
    // the bottom pin bar (decision 2): `open` the bar out, `tab` its edge tab (tabAuto: the tab while
    // the bar is folded), `grip` on the kept-open bar, `peek` out on pointing beside its tab; its style,
    // "more" and the Add slot; the side bars (lb, rb) as the scenes set them
    bool                  open = true, tab = false, tabAuto = true, grip = false, peek = false, names = true, pinHint = false;
    bool                  bottomMore = false, bottomAdd = false;
    int                   bottomStyle = 0;
    LabBar                lb, bb, rb;
    // task 11: a drag (the chip, the merge hint, the top bar's pill lit)
    bool                  drag = false;
    std::string           dragIcon = "none", dragName, dropHint;
    int                   dropLit = 0;
    // a pin's right-click menu's submenu (board 1b)
    std::vector<MenuItemSample> fly;
    int                   flyOf = -1, flySel = -1;
    std::string           hintText = slpin::kHintText;
    std::string           tip, tipWhat, tipKey, tipClick;
    std::string           standText, standTip; // the Stand up / Stop flying pill ("" hidden)
    bool                  standOff = false;
    std::vector<MenuItemSample> menuRows = {{"Reply to"}, {"View profile"}, {"Send instant message"},
        {"Call", "", false, false, true}, {"Offer teleport"}, {"Share"}, {"Pay"}, {"Add friend"},
        {"Block"}, {"More actions", "", false, false, false, true}};
    std::vector<LabPin> pins = kDefaultPins;
    bool browsing=false, menuMarks=false;
    std::vector<LabMainRow> menuLeft;
    std::vector<LabMainCol> menuCols;
    std::string menuNote;
    std::string menuTitle = "Example Friend", menuMore;
    bool menuBack = false;
    int menuSelected = 0;
    ChatModel             chat;
    PeopleModel           people;
    InvModel              inv;
    Rml::DataModelHandle  bar, palette, toolsModel, chatModel, peopleModel, invModel, menuModel;
};
Model gModel;
const auto gDefaultMenuRows = gModel.menuRows;
std::vector<ToolCell> gDefaultTools; // the bottom bar's four, as first built
std::vector<Tab> gSampleTabs;
std::vector<Line> gSampleMessages;
std::vector<PRow> gSamplePeople;


void noop(Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {}

// The docking overlay's model (llnewuiwindow.cpp's DockView, task 17a).
struct LabDock
{
    bool snap = false, fl = false, fr = false, fb = false, ghost = false, hint = false, noRoom = false;
    int  sx = 0, sy = 0, sw = 0, sh = 0, gx = 0, gy = 0, gw = 0, gh = 0, hx = 0, hy = 0;
    std::string text;
    Rml::DataModelHandle handle;
};
LabDock gDock;

void registerItems(Rml::DataModelConstructor& m)
{
    if (auto s = m.RegisterStruct<Item>())
    {
        s.RegisterMember("label", &Item::label);
        s.RegisterMember("on", &Item::on);
    }
    m.RegisterArray<std::vector<Item>>();
    m.RegisterArray<std::vector<std::string>>();
}

void bindLabPlace(Rml::DataModelConstructor& b); // task 22 (below)

void bindModels(Rml::Context* context)
{
    Model& m = gModel;
    if (auto b = context->CreateDataModel("bar"))
    {
        b.RegisterArray<std::vector<std::string>>(); b.RegisterArray<std::vector<int>>();
        b.Bind("navOpen", &m.navOpen); b.Bind("navMode", &m.navMode); b.Bind("navSelected", &m.navSelected);
        b.Bind("navLabels", &m.navLabels); b.Bind("navEnabled", &m.navEnabled); b.Bind("navLine", &m.navLine);
        for (const char* e : { "quickAction", "home", "navigation", "navClose", "navPick" }) b.BindEventCallback(e,noop);
        if (auto p = b.RegisterStruct<LabPin>())
        {
            p.RegisterMember("id", &LabPin::id);
            p.RegisterMember("label", &LabPin::label);
            p.RegisterMember("icon", &LabPin::icon);
            p.RegisterMember("upload", &LabPin::upload);
            p.RegisterMember("dom", &LabPin::dom);
            p.RegisterMember("lifted", &LabPin::lifted);
            p.RegisterMember("gap", &LabPin::gap);
        }
        b.RegisterArray<std::vector<LabPin>>();
        b.Bind("pins", &m.pins);
        b.Bind("dropLit", &m.dropLit);
        b.Bind("menuTip", &m.menuTip);
        b.Bind("menuOpen", &m.browsing); // the Menu shows: its button is on
        b.BindEventCallback("menu",noop);b.BindEventCallback("pinRun",noop);b.BindEventCallback("pinPress",noop);
        b.Bind("location", &m.location);
        b.Bind("hint", &m.hint);
        b.Bind("key", &m.key);
        b.BindEventCallback("open", noop);
        bindLabPlace(b); // task 22
        m.bar = b.GetModelHandle();
    }
    if (auto k = context->CreateDataModel("dock"))
    {
        LabDock& v = gDock;
        k.Bind("snapOn", &v.snap); k.Bind("snapFl", &v.fl); k.Bind("snapFr", &v.fr); k.Bind("snapFb", &v.fb);
        k.Bind("snapX", &v.sx); k.Bind("snapY", &v.sy); k.Bind("snapW", &v.sw); k.Bind("snapH", &v.sh);
        k.Bind("ghostOn", &v.ghost); k.Bind("ghostX", &v.gx); k.Bind("ghostY", &v.gy); k.Bind("ghostW", &v.gw); k.Bind("ghostH", &v.gh);
        k.Bind("hintOn", &v.hint); k.Bind("hintNo", &v.noRoom); k.Bind("hintX", &v.hx); k.Bind("hintY", &v.hy); k.Bind("hintText", &v.text);
        v.handle = k.GetModelHandle();
    }
    if (auto menu = context->CreateDataModel("smenu"))
    {
        if (auto row = menu.RegisterStruct<MenuItemSample>())
        {
            row.RegisterMember("label", &MenuItemSample::label); row.RegisterMember("hint", &MenuItemSample::hint);
            row.RegisterMember("check", &MenuItemSample::check); row.RegisterMember("on", &MenuItemSample::on);
            row.RegisterMember("off", &MenuItemSample::off); row.RegisterMember("branch", &MenuItemSample::branch);
            row.RegisterMember("sep", &MenuItemSample::sep);
            row.RegisterMember("tick", &MenuItemSample::tick);
            row.RegisterMember("bad", &MenuItemSample::bad);
        }
        menu.RegisterArray<std::vector<MenuItemSample>>();
        menu.Bind("fly", &m.fly);
        menu.Bind("flyOf", &m.flyOf);
        menu.Bind("flySel", &m.flySel);
        for (const char* action : { "flyPick", "flyHover" })
            menu.BindEventCallback(action, noop);
        if (auto row = menu.RegisterStruct<LabMainRow>())
        {
            row.RegisterMember("label", &LabMainRow::label); row.RegisterMember("hint", &LabMainRow::hint);
            row.RegisterMember("id", &LabMainRow::id); row.RegisterMember("tip", &LabMainRow::tip); row.RegisterMember("at", &LabMainRow::at);
            row.RegisterMember("sep", &LabMainRow::sep); row.RegisterMember("grow", &LabMainRow::grow); row.RegisterMember("open", &LabMainRow::open);
            row.RegisterMember("sel", &LabMainRow::sel); row.RegisterMember("check", &LabMainRow::check); row.RegisterMember("on", &LabMainRow::on);
            row.RegisterMember("off", &LabMainRow::off); row.RegisterMember("branch", &LabMainRow::branch); row.RegisterMember("pin", &LabMainRow::pin);
            row.RegisterMember("pinned", &LabMainRow::pinned); row.RegisterMember("gear", &LabMainRow::gear);
            row.RegisterMember("toggle", &LabMainRow::toggle); row.RegisterMember("bad", &LabMainRow::bad);
        }
        menu.RegisterArray<std::vector<LabMainRow>>();
        if (auto col = menu.RegisterStruct<LabMainCol>())
            col.RegisterMember("rows", &LabMainCol::rows);
        menu.RegisterArray<std::vector<LabMainCol>>();
        menu.Bind("browsing",&m.browsing);menu.Bind("left",&m.menuLeft);menu.Bind("cols",&m.menuCols);
        menu.Bind("marks",&m.menuMarks);menu.Bind("note",&m.menuNote);
        for(const char* action:{"pickLeft","pickItem","pin"})menu.BindEventCallback(action,noop);
        menu.Bind("rows", &m.menuRows); menu.Bind("title", &m.menuTitle); menu.Bind("more", &m.menuMore);
        menu.Bind("canBack", &m.menuBack); menu.Bind("selected", &m.menuSelected);
        for (const char* action : {"pick", "hover", "close", "back", "scroll"}) menu.BindEventCallback(action, noop);
        m.menuModel = menu.GetModelHandle();
    }
    if (auto p = context->CreateDataModel("palette"))
    {
        p.Bind("query", &m.query);
        p.Bind("prompt", &m.prompt);
        p.Bind("enterWord", &m.enterWord);
        p.Bind("selected", &m.selected);
        if (auto part = p.RegisterStruct<slcmd::Part>())
        {
            part.RegisterMember("text", &slcmd::Part::text);
            part.RegisterMember("hit", &slcmd::Part::hit);
        }
        p.RegisterArray<std::vector<slcmd::Part>>();
        if (auto r = p.RegisterStruct<Row>())
        {
            r.RegisterMember("kind", &Row::kind);
            r.RegisterMember("label", &Row::label);
            r.RegisterMember("path", &Row::path);
            r.RegisterMember("shortcut", &Row::shortcut);
            r.RegisterMember("check", &Row::check);
            r.RegisterMember("on", &Row::on);
            r.RegisterMember("off", &Row::off);
            r.RegisterMember("parts", &Row::parts);
            r.RegisterMember("pin", &Row::pin);
            r.RegisterMember("toggle", &Row::toggle);
            r.RegisterMember("canPin", &Row::canPin);
        }
        p.RegisterArray<std::vector<Row>>();
        p.Bind("rows", &m.rows);
        p.BindEventCallback("run", noop);
        p.BindEventCallback("close", noop);
        m.palette = p.GetModelHandle();
    }
    if (auto t = context->CreateDataModel("tools"))
    {
        if (auto c = t.RegisterStruct<ToolCell>())
        {
            c.RegisterMember("id", &ToolCell::id);
            c.RegisterMember("icon", &ToolCell::icon);
            c.RegisterMember("name", &ToolCell::name);
            c.RegisterMember("on", &ToolCell::on);
            c.RegisterMember("off", &ToolCell::off);
            c.RegisterMember("lifted", &ToolCell::lifted);
            c.RegisterMember("gap", &ToolCell::gap);
        }
        t.RegisterArray<std::vector<ToolCell>>();
        if (auto v = t.RegisterStruct<LabBar>())
        {
            v.RegisterMember("pins", &LabBar::pins);
            v.RegisterMember("bar", &LabBar::bar);
            v.RegisterMember("tab", &LabBar::tab);
            v.RegisterMember("grip", &LabBar::grip);
            v.RegisterMember("peek", &LabBar::peek);
            v.RegisterMember("names", &LabBar::names);
            v.RegisterMember("more", &LabBar::more);
            v.RegisterMember("add", &LabBar::add);
            // the Add slot's place, kept while the bar is out (slpin::addKept); SL_LAB_ADD_GROWS=1: as before, only while shown
            v.RegisterMember("kept", std::getenv("SL_LAB_ADD_GROWS") ? &LabBar::add : &LabBar::bar);
            v.RegisterMember("style", &LabBar::style);
            v.RegisterMember("lifted", &LabBar::lifted);
            v.RegisterMember("lit", &LabBar::lit);
            v.RegisterMember("ghost", &LabBar::ghost);
        }
        t.Bind("lb", &m.lb);
        t.Bind("bb", &m.bb);
        t.Bind("rb", &m.rb);
        t.Bind("hint", &m.pinHint);
        t.Bind("hintText", &m.hintText);
        t.Bind("tip", &m.tip);
        t.Bind("tipWhat", &m.tipWhat);
        t.Bind("tipKey", &m.tipKey);
        t.Bind("tipClick", &m.tipClick);
        t.Bind("standText", &m.standText);
        t.Bind("standOff", &m.standOff);
        t.Bind("standTip", &m.standTip);
        t.Bind("drag", &m.drag);
        t.Bind("dragIcon", &m.dragIcon);
        t.Bind("dragName", &m.dragName);
        t.Bind("dropHint", &m.dropHint);
        for (const char* e : { "run", "press", "keep", "fold", "hideHint", "stand", "more", "add" })
            t.BindEventCallback(e, noop);
        m.toolsModel = t.GetModelHandle();
    }
    if (auto c = context->CreateDataModel("chat"))
    {
        ChatModel& x = m.chat;
        if (auto t = c.RegisterStruct<Tab>())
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
        c.RegisterArray<std::vector<Tab>>();
        if (auto k = c.RegisterStruct<KRow>())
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
        c.RegisterArray<std::vector<KRow>>();
        if (auto e = c.RegisterStruct<EmojiCell>())
        {
            e.RegisterMember("glyph", &EmojiCell::glyph);
            e.RegisterMember("name", &EmojiCell::name);
        }
        c.RegisterArray<std::vector<EmojiCell>>();
        c.Bind("krows", &x.krows); c.Bind("emojis", &x.emojis);
        c.Bind("colWide", &x.colWide); c.Bind("colW", &x.colW); c.Bind("contactsOn", &x.contactsOn); c.Bind("contactQuery", &x.contactQuery);
        c.Bind("tipOn", &x.tipOn); c.Bind("tipX", &x.tipX); c.Bind("tipY", &x.tipY); c.Bind("tipName", &x.tipName); c.Bind("tipCap", &x.tipCap);
        c.Bind("tipFriend", &x.tipFriend); c.Bind("emojiOpen", &x.emojiOpen); c.Bind("emojiQuery", &x.emojiQuery);
        for (const char* e : { "outside", "openContacts", "contactSection", "contactMore", "contactOpen", "contactMenu", "groupsMenu", "emojiToggle", "emojiPick" })
            c.BindEventCallback(e, noop);
        if (auto row = c.RegisterStruct<Contact>())
        {
            row.RegisterMember("name", &Contact::name);
            row.RegisterMember("avatar", &Contact::avatar);
            row.RegisterMember("pictureReady", &Contact::pictureReady);
            row.RegisterMember("group", &Contact::group);
            row.RegisterMember("online", &Contact::online);
            row.RegisterMember("offline", &Contact::offline);
            row.RegisterMember("toOnline", &Contact::toOnline);
            row.RegisterMember("toMap", &Contact::toMap);
            row.RegisterMember("toModify", &Contact::toModify);
            row.RegisterMember("fromOnline", &Contact::fromOnline);
            row.RegisterMember("fromMap", &Contact::fromMap);
            row.RegisterMember("fromModify", &Contact::fromModify);
        }
        c.RegisterArray<std::vector<Contact>>(); c.Bind("contacts", &x.contacts);
        c.BindEventCallback("contactRights", [](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { event.StopPropagation(); });
        c.BindEventCallback("contactPermission", [](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { event.StopPropagation(); });
        c.BindEventCallback("railMenu", noop);
        if (auto b = c.RegisterStruct<slnewui::ChatRequestButton>())
        {
            b.RegisterMember("name", &slnewui::ChatRequestButton::name);
            b.RegisterMember("label", &slnewui::ChatRequestButton::label);
            b.RegisterMember("disabled", &slnewui::ChatRequestButton::disabled);
        }
        c.RegisterArray<std::vector<slnewui::ChatRequestButton>>();
        if (auto b = c.RegisterStruct<SelBox>())
        {
            b.RegisterMember("x", &SelBox::x);
            b.RegisterMember("y", &SelBox::y);
            b.RegisterMember("w", &SelBox::w);
            b.RegisterMember("h", &SelBox::h);
        }
        c.RegisterArray<std::vector<SelBox>>();
        if (auto b = c.RegisterStruct<FindBox>())
        {
            b.RegisterMember("x", &FindBox::x);
            b.RegisterMember("y", &FindBox::y);
            b.RegisterMember("w", &FindBox::w);
            b.RegisterMember("h", &FindBox::h);
            b.RegisterMember("cur", &FindBox::cur);
        }
        c.RegisterArray<std::vector<FindBox>>();
        c.Bind("findOn", &x.findOn); c.Bind("findQuery", &x.findQuery); c.Bind("findLabel", &x.findLabel);
        c.Bind("findOlderOn", &x.findOlderOn); c.Bind("findLoading", &x.findLoading); c.Bind("findOlderText", &x.findOlderText);
        for (const char* e : { "findStep", "closeFind", "findOlder" })
            c.BindEventCallback(e, noop);
        if (auto l = c.RegisterStruct<Line>())
        {
            l.RegisterMember("senderUrl", &Line::senderUrl);
            l.RegisterMember("requestId", &Line::requestId);
            l.RegisterMember("requestStatus", &Line::requestStatus);
            l.RegisterMember("requestPresent", &Line::requestPresent);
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
            l.RegisterMember("rich", &Line::rich); l.RegisterMember("sender", &Line::sender);
            l.RegisterMember("groupHead", &Line::groupHead);
            l.RegisterMember("color", &Line::color);
            l.RegisterMember("friendFlag", &Line::friendFlag);
            l.RegisterMember("offline", &Line::offline);
            l.RegisterMember("avatar", &Line::avatar);
            l.RegisterMember("pictureReady", &Line::pictureReady);
            l.RegisterMember("avatarUser", &Line::avatarUser);
            l.RegisterMember("object", &Line::object);
            l.RegisterMember("time", &Line::time);
            l.RegisterMember("sys", &Line::sys);
            l.RegisterMember("hist", &Line::hist);
            l.RegisterMember("emote", &Line::emote);
            l.RegisterMember("self", &Line::self);
            l.RegisterMember("sel", &Line::sel);
            l.RegisterMember("selr", &Line::selr);
            l.RegisterMember("findr", &Line::findr);
        }
        c.RegisterArray<std::vector<Line>>();
        if (auto r = c.RegisterStruct<LabSuggest>())
        {
            r.RegisterMember("glyph", &LabSuggest::glyph);
            r.RegisterMember("text", &LabSuggest::text);
        }
        c.RegisterArray<std::vector<LabSuggest>>();
        registerItems(c);
        c.BindEventCallback("pickerWheel", [](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&) { event.StopPropagation(); });
        c.Bind("grouped", &x.grouped); c.Bind("pickerOpen", &x.pickerOpen);
        c.Bind("pickerStatuses", &x.pickerStatuses); c.Bind("pickerFriendCount", &x.pickerFriendCount); c.Bind("pickerSelected", &x.pickerSelected);
        c.Bind("pickerQuery", &x.pickerQuery); c.Bind("pickerLabels", &x.pickerLabels);
        c.Bind("thumbTop", &x.thumbTop); c.Bind("thumbH", &x.thumbH);
        c.Bind("title", &x.title); c.Bind("wstatus", &x.wstatus);
        c.Bind("active", &x.active);
        c.Bind("tabs", &x.tabs);
        c.Bind("current", &x.current);
        c.Bind("single", &x.single);
        c.Bind("peer", &x.peer);
        c.Bind("acts", &x.acts);
        c.Bind("msgs", &x.msgs);
        c.Bind("older", &x.older);
        c.Bind("olderText", &x.olderText);
        c.Bind("emptyText", &x.emptyText);
        c.Bind("stamps", &x.stamps);
        c.Bind("typing", &x.typing);
        c.Bind("line", &x.line);
        c.Bind("hint", &x.hint);
        c.Bind("suggestRows", &x.suggest);
        if (auto sp = c.RegisterStruct<LabSpell>())
        {
            sp.RegisterMember("text", &LabSpell::text);
            sp.RegisterMember("bad", &LabSpell::bad);
        }
        c.RegisterArray<std::vector<LabSpell>>();
        c.Bind("spell", &x.spell);
        c.Bind("chatFont", &x.chatFont);
        c.Bind("newerText", &x.newerText);
        c.Bind("suggestAt", &x.suggestAt);
        for (const char* e : { "pick", "closeTab", "act", "scroll", "send", "complete", "historyPage", "toggleRail", "layout", "pickerOutside", "newConversation", "chooseConversation", "searchResident", "chatLink", "messageMenu", "cardOpen", "cardPointer", "requestReply", "lineMenu", "toNewest" })
            c.BindEventCallback(e, noop);
        m.chatModel = c.GetModelHandle();
    }
    if (auto p = context->CreateDataModel("people"))
    {
        PeopleModel& x = m.people;
        if (auto r = p.RegisterStruct<PRow>())
        {
            r.RegisterMember("name", &PRow::name);
            r.RegisterMember("id", &PRow::id);
            r.RegisterMember("toOnline", &PRow::toOnline);
            r.RegisterMember("toMap", &PRow::toMap);
            r.RegisterMember("toModify", &PRow::toModify);
            r.RegisterMember("fromOnline", &PRow::fromOnline);
            r.RegisterMember("fromMap", &PRow::fromMap);
            r.RegisterMember("fromModify", &PRow::fromModify);
            r.RegisterMember("sub", &PRow::sub);
            r.RegisterMember("typing", &PRow::typing);
            r.RegisterMember("speaking", &PRow::speaking);
            r.RegisterMember("voice", &PRow::voice);
            r.RegisterMember("friendFlag", &PRow::friendFlag);
            r.RegisterMember("muted", &PRow::muted);
            r.RegisterMember("chatRange", &PRow::chatRange);
            r.RegisterMember("regionFlag", &PRow::regionFlag);
            r.RegisterMember("parcelFlag", &PRow::parcelFlag);
            r.RegisterMember("sitting", &PRow::sitting);
            r.RegisterMember("payment", &PRow::payment);
            r.RegisterMember("notes", &PRow::notes);
            r.RegisterMember("status", &PRow::status); r.RegisterMember("statusTip", &PRow::statusTip);
            r.RegisterMember("online", &PRow::online);
            r.RegisterMember("offline", &PRow::offline);
            r.RegisterMember("avatar", &PRow::avatar);
            r.RegisterMember("pictureReady", &PRow::pictureReady);
            r.RegisterMember("person", &PRow::person);
            r.RegisterMember("used", &PRow::used);
            r.RegisterMember("selected", &PRow::selected);
            r.RegisterMember("group", &PRow::group);
            r.RegisterMember("nameHidden", &PRow::nameHidden); // (task 20)
            r.RegisterMember("initial", &PRow::initial); r.RegisterMember("header", &PRow::header); // (task 21)
            r.RegisterMember("showDot", &PRow::showDot); r.RegisterMember("more", &PRow::more); r.RegisterMember("top", &PRow::top);
            r.RegisterMember("nameTip", &PRow::nameTip); r.RegisterMember("ageChip", &PRow::ageChip); // (decision 19)
            r.RegisterMember("speakMark", &PRow::speakMark); r.RegisterMember("typeMark", &PRow::typeMark);
            r.RegisterMember("noteMark", &PRow::noteMark); r.RegisterMember("marks", &PRow::marks);
        }
        p.RegisterArray<std::vector<PRow>>();
        registerItems(p);
        p.BindEventCallback("permission", [](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {});
        p.Bind("nearby", &x.nearby); p.Bind("rangeLimited", &x.rangeLimited); p.Bind("range", &x.range);
        p.Bind("title", &x.title); p.Bind("wstatus", &x.wstatus);
        p.Bind("active", &x.active);
        p.Bind("views", &x.views);
        p.Bind("view", &x.view);
        p.Bind("filter", &x.filter);
        p.Bind("filterHint", &x.filterHint);
        p.Bind("rows", &x.rows);
        p.Bind("count", &x.count);
        p.Bind("countText", &x.countText);
        p.Bind("emptyText", &x.emptyText);
        p.Bind("thumbTop", &x.thumbTop);
        p.Bind("thumbH", &x.thumbH);
        p.Bind("acts", &x.acts);
        p.Bind("menu", &x.menu);
        p.Bind("menuOpen", &x.menuOpen);
        p.Bind("menuX", &x.menuX);
        p.Bind("menuY", &x.menuY);
        for (const char* e : { "groupAct", "listDown", "rowMore", "setView", "scroll", "press", "activate", "rowIM", "act", "more", "menuRun", "bodyDown", "rangeChanged", "rangeLimit", "mapPress", "mapHover", "mapDouble", "mapScroll" })
            p.BindEventCallback(e, noop);
        m.peopleModel = p.GetModelHandle();
    }
    if (auto i = context->CreateDataModel("inv"))
    {
        InvModel& x = m.inv;
        if (auto r = i.RegisterStruct<IRow>())
        {
            r.RegisterMember("label", &IRow::label);
            r.RegisterMember("deco", &IRow::deco);
            r.RegisterMember("twist", &IRow::twist);
            r.RegisterMember("indent", &IRow::indent);
            r.RegisterMember("used", &IRow::used);
            r.RegisterMember("selected", &IRow::selected);
            r.RegisterMember("worn", &IRow::worn);
            r.RegisterMember("link", &IRow::link);
            r.RegisterMember("wornWord", &IRow::wornWord);
            r.RegisterMember("wornTip", &IRow::wornTip);
            r.RegisterMember("noCopy", &IRow::noCopy);
            r.RegisterMember("noModify", &IRow::noModify);
            r.RegisterMember("noTransfer", &IRow::noTransfer);
            r.RegisterMember("editing", &IRow::editing);
        }
        i.RegisterArray<std::vector<IRow>>();
        i.Bind("renaming", &x.renaming);
        i.Bind("renameTop", &x.renameTop);
        i.Bind("renameIndent", &x.renameIndent);
        registerItems(i);
        i.Bind("title", &x.title); i.Bind("wstatus", &x.wstatus);
        i.Bind("active", &x.active);
        i.Bind("views", &x.views);
        i.Bind("view", &x.view);
        i.Bind("filter", &x.filter);
        i.Bind("rows", &x.rows);
        i.Bind("count", &x.count);
        i.Bind("status", &x.status);
        i.Bind("emptyText", &x.emptyText);
        i.Bind("thumbTop", &x.thumbTop);
        i.Bind("thumbH", &x.thumbH);
        i.Bind("acts", &x.acts);
        i.Bind("menu", &x.menu);
        i.Bind("menuOpen", &x.menuOpen);
        i.Bind("menuX", &x.menuX);
        i.Bind("menuY", &x.menuY);
        for (const char* e : { "setView", "scroll", "press", "twist", "activate", "act", "more", "menuRun", "bodyDown", "newWindow", "renameBlur" })
            i.BindEventCallback(e, noop);
        m.invModel = i.GetModelHandle();
    }

    m.rows = { { "Window", "Snapshot", "Window", "Ctrl+Shift+S" },
               { "Menu", "Snapshot to disk", "World > Photo & Video", "Ctrl+`" },
               { "Setting", "Snapshot quality", "Preferences > Graphics", "" },
               { "Panel", "Snapshot", "Preferences > Privacy", "" },
               { "Window", "360 Snapshot", "Window", "" },
               { "Menu", "Show snapshot frame", "World > Photo & Video", "", true, true, false },
               { "Develop", "Snapshot render test", "Develop > Render Tests", "", false, false, true },
               { "Search", "Search settings for \"snap\"", "Preferences", "" } };
    m.tools.clear(); // One model per render context; density variants must not append duplicates.
    // The bottom pin bar's four defaults (decision 2, board 1b), named as the bar names them.
    const char* const pinNames[] = { "Speak", "Inventory", "Appearance", "Snapshot" };
    const slpin::Pins defaults   = slpin::defaults();
    for (size_t i = 0; i < defaults.at(slpin::Edge::Bottom).ids.size(); ++i)
    {
        const std::string command = slpin::commandName(defaults.at(slpin::Edge::Bottom).ids[i]);
        m.tools.push_back({ "tool-1-" + std::to_string(i), std::string("llimage(") + slicons::forCommand(command.c_str()) + " solid)",
                            pinNames[i], false, false });
    }
    gDefaultTools = m.tools;

    // Sample people and lines (invented names; never real sessions).
    ChatModel& c = m.chat;
    c.tabs = { { "Nearby chat", 0, false }, { "Ada Lovelace", 2, true }, { "Builders' Guild", 14, true } };
    gSampleTabs = c.tabs;
    c.acts = { { "Pop out", true } };
    c.msgs = { { "Glyph test: ", "ᴀʟᴛ ꜱᴏᴜɴᴅ · Ā Ɔ ǅ Ȣ Ⱡ ⱥ Ḁ Ꞩ · Ελληνικά · Кириллица · 日本語 中文 한국어 · العربية עברית · ┌─┐ ∑ √ ∞ ≠ · 👩🏽‍💻 👨‍👩‍👧‍👦", "13:57", false, false, false, false }, { "", "You are now in Sunshine Bay.", "13:58", true, false, false, false },
               { "Ada Lovelace: ", "Is anyone coming to the build meeting?", "14:02", false, false, false, false },
               { "Brook Hollow: ", "On my way, two minutes.", "14:03", false, false, false, false },
               { "Cedar Winslow", " waves at everyone", "14:04", false, false, true, false },
               { "Cedar Winslow: ", "The sandbox resets at 15:00, so save your work before then. Anything left out gets returned.", "14:05",
                 false, false, false, false },
               { "Test Resident: ", "Thanks for the reminder!", "14:06", false, false, false, true } };
    for (auto& line : c.msgs) { line.rich=LLNewUIKit::escapeText(line.text); line.sender=line.from; }
    gSampleMessages = c.msgs;
    PeopleModel& p = m.people;
    const char* names[] = { "Ada Lovelace", "Brook Hollow", "Cedar Winslow", "Dakota Reed", "Ember Night", "Fern Gully", "Gale Storm" };
    p.rows.resize(48);
    for (int i = 0; i < 7; ++i)
    {
        PRow& r  = p.rows[size_t(i)];
        r.used   = true;
        r.name   = names[i];
        r.online = i < 4;
        r.sub    = r.online ? "online" : "";
        r.selected = i == 1;
        r.friendFlag = true; r.offline = !r.online;
        r.toOnline = true; r.toMap = i % 2 == 0; r.toModify = i == 1;
        r.fromOnline = i % 3 != 0; r.fromMap = i == 2; r.fromModify = i == 3;
    }
    gSamplePeople = p.rows;
    p.acts = { { "IM", true }, { "Profile", true }, { "Teleport", true }, { "Pay", true } };
    p.menu = { { "IM", true },  { "Profile", true }, { "Offer teleport", true }, { "Request teleport", true }, { "Call", false },
               { "Pay", true }, { "Show on map", true }, { "Share", true }, { "Invite to group", true }, { "Remove friend", true },
               { "Block", true } };
    InvModel& v = m.inv;
    const struct
    {
        const char *label, *icon, *twist;
        int         indent;
        bool        selected, worn;
    } inv[] = { { "Animations", "Inv_FolderClosed", "closed", 0, false, false },
                { "Clothing", "Inv_FolderOpen", "open", 0, false, false },
                { "Summer dress", "Inv_Clothing", "", 14, true, true },
                { "Rain coat", "Inv_Clothing", "", 14, false, false },
                { "Landmarks", "Inv_FolderClosed", "closed", 0, false, false },
                { "Notecards", "Inv_FolderClosed", "closed", 0, false, false },
                { "Objects", "Inv_FolderOpen", "open", 0, false, false },
                { "Garden bench", "Inv_Object", "", 14, false, false },
                { "Welcome notecard", "Inv_Notecard", "", 14, false, false },
                { "Sunset texture", "Inv_Texture", "", 14, false, false },
                { "Library", "Inv_FolderClosed", "closed", 0, false, false } };
    v.rows.resize(60);
    for (size_t i = 0; i < v.rows.size(); ++i)
    {
        IRow& r = v.rows[i];
        r.deco  = "none";
        if (i < sizeof(inv) / sizeof(inv[0]))
        {
            r = { inv[i].label, std::string("llimage(") + inv[i].icon + ")", inv[i].twist, inv[i].indent, true, inv[i].selected, inv[i].worn };
            r.wornWord = inv[i].worn ? "worn" : "";
            r.wornTip  = inv[i].worn ? "Worn as Shirt" : "";
            if (i == 7) r.noCopy = r.noTransfer = true;
        }
    }
    v.acts = { { "Take off", true }, { "Delete", true } };
    v.menu = { { "Open", true }, { "Wear", false }, { "Add", false }, { "Take off / Detach", true }, { "Properties", true },
               { "New window", true }, { "Delete", true } };
}

void dirtyAll()
{
    if (gModel.tabAuto)
        gModel.tab = !gModel.open;
    // the bottom bar from the scenes' flags (LLNewUITools publishes it)
    LabBar& b = gModel.bb;
    b.pins    = gModel.tools;
    b.bar     = gModel.open;
    b.tab     = gModel.tab;
    b.grip    = gModel.grip;
    b.peek    = gModel.peek;
    b.names   = gModel.names;
    b.more    = gModel.bottomMore;
    b.add     = gModel.bottomAdd;
    b.style   = gModel.bottomStyle;
    int n = 0; // the top bar's pins' element ids (llnewui.cpp refreshPinsView)
    for (LabPin& p : gModel.pins)
        p.dom = p.gap ? std::string("pingap") : "pin-" + std::to_string(n++);
    for (Rml::DataModelHandle* h : { &gModel.bar, &gModel.palette, &gModel.toolsModel, &gModel.chatModel, &gModel.peopleModel, &gModel.invModel, &gModel.menuModel })
        if (*h)
            h->DirtyAllVariables();
}

// ---- task 22: the place field (board 1c) as llnewuiplace.cpp binds it into the bar's model ----------
struct LabPlacePart
{
    std::string text;
    bool        hit = false;
};
struct LabPlaceRow
{
    int                       kind = 0;
    std::string               label, icon, path;
    std::vector<LabPlacePart> parts;
};
struct LabPlace
{
    bool                     open = false, menuOpen = false;
    std::string              text, starTip = "Add this place to your favourites";
    std::vector<LabPlaceRow> rows;
    std::vector<std::string> menuRows;
    int                      sel = -1, star = 1;
    std::string              placeFieldL = "0dp", placeFieldT = "0dp", placeFieldW = "0dp", placePopL = "0dp", placePopW = "0dp",
                             placePopT = "0dp", placePopB = "auto", placeMenuL = "0dp", placeMenuT = "0dp";
};
LabPlace gPlaceLab;
void bindLabPlace(Rml::DataModelConstructor& b)
{
    if (auto p = b.RegisterStruct<LabPlacePart>())
    {
        p.RegisterMember("text", &LabPlacePart::text);
        p.RegisterMember("hit", &LabPlacePart::hit);
    }
    b.RegisterArray<std::vector<LabPlacePart>>();
    if (auto r = b.RegisterStruct<LabPlaceRow>())
    {
        r.RegisterMember("kind", &LabPlaceRow::kind);
        r.RegisterMember("label", &LabPlaceRow::label);
        r.RegisterMember("icon", &LabPlaceRow::icon);
        r.RegisterMember("path", &LabPlaceRow::path);
        r.RegisterMember("parts", &LabPlaceRow::parts);
    }
    b.RegisterArray<std::vector<LabPlaceRow>>();
    LabPlace& v = gPlaceLab;
    b.Bind("placeOpen", &v.open); b.Bind("placeText", &v.text); b.Bind("placeRows", &v.rows); b.Bind("placeSel", &v.sel);
    b.Bind("placeStar", &v.star); b.Bind("placeStarTip", &v.starTip); b.Bind("placeMenuOpen", &v.menuOpen); b.Bind("placeMenuRows", &v.menuRows);
    b.Bind("placeFieldL", &v.placeFieldL); b.Bind("placeFieldT", &v.placeFieldT); b.Bind("placeFieldW", &v.placeFieldW);
    b.Bind("placePopL", &v.placePopL); b.Bind("placePopW", &v.placePopW); b.Bind("placePopT", &v.placePopT); b.Bind("placePopB", &v.placePopB);
    b.Bind("placeMenuL", &v.placeMenuL); b.Bind("placeMenuT", &v.placeMenuT);
    for (const char* e : { "placeChip", "placePick", "placeClose", "placeStarClick", "placeMenuPick", "placeMenuClose" })
        b.BindEventCallback(e, noop);
}
// ---- end task 22 ------------------------------------------------------------------------------------

std::string themedDoc(const char* rml, bool light)
{
    return LLNewUIKit::themed(rml, LLNewUIKit::tokens(light ? LLNewUIKit::Theme::Light : LLNewUIKit::Theme::Dark, true));
}

} // namespace

// The top bar placed as LLNewUI places it (llnewui.cpp fitBar, LLNewUIStatus::sync): its pills at
// `topDp`, measured as wide as each part would be with nothing given way, through slbar::fit, and the
// fit applied (the field, the place name, the pins' names; the status area on the line or under it).
// A few passes: each measures the last one's layout, as the viewer's frames do.
slbar::Fit labPlaceTopBar(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, float topDp)
{
    Rml::Element *wrap = nullptr, *left = nullptr, *name = nullptr, *field = nullptr, *stats = nullptr, *statwrap = nullptr;
    for (Rml::ElementDocument* d : docs)
    {
        wrap     = wrap ? wrap : d->GetElementById("barwrap");
        left     = left ? left : d->GetElementById("left");
        name     = name ? name : d->GetElementById("placeName");
        field    = field ? field : d->GetElementById("command");
        stats    = stats ? stats : d->GetElementById("stats");
        statwrap = statwrap ? statwrap : d->GetElementById("statwrap");
    }
    slbar::Fit  f;
    const float density = context->GetDensityIndependentPixelRatio();
    if (wrap)
        wrap->SetProperty(Rml::PropertyId::Top, Rml::Property(topDp, Rml::Unit::DP));
    if (!left || !name || !field || density <= 0.f)
        return f;
    bool names = true;
    // the status parts that fold, in the viewer's order (llnewuistatus.cpp kFolds), as last laid out
    static const char* const kFoldIds[slbar::kParts] = { "st-bw", "st-net", "st-parcel", "st-gestures", "st-camera",
                                                         "st-presets", "st-media", "st-volume", "st-fps" };
    float foldW[slbar::kParts] = {};
    int   hidden = 0;
    if (stats)
        labStatusFold(-1);
    for (int pass = 0; pass < 6; ++pass)
    {
        context->Update();
        slbar::Bar b;
        b.windowW        = float(context->GetDimensions().x) / density;
        const auto textW = [name, density](const std::string& t) { return float(Rml::ElementUtilities::GetStringWidth(name, t)) / density; };
        b.placeText      = textW(gModel.location);
        for (const LabPin& p : gModel.pins)
            if (!p.icon.empty())
                b.leftSaved += textW(p.label) + 6.f;
        b.left  = (left->GetOffsetWidth() - name->GetOffsetWidth()) / density + b.placeText + (names ? 0.f : b.leftSaved);
        b.right = stats ? stats->GetOffsetWidth() / density : 0.f;
        for (int i = 0; i < slbar::kParts && stats; ++i)
        {
            Rml::Element* part = nullptr;
            for (Rml::ElementDocument* d : docs)
                part = part ? part : d->GetElementById(kFoldIds[i]);
            if (part && part->IsVisible() && part->GetOffsetWidth() > 0.f)
                foldW[i] = part->GetOffsetWidth() / density;
            else if (i < hidden) // folded: display: none by its data-if
                b.right += foldW[i];
            b.parts[i] = foldW[i];
        }
        f       = slbar::fit(b);
        names   = f.pinNames;
        if (std::getenv("SL_LAB_TOPBAR_TRACE"))
            std::printf("topbar pass %d: W %.1f left %.1f right %.1f parts %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f -> hidden %d below %d icon %d names %d\n",
                        pass, b.windowW, b.left, b.right, b.parts[0], b.parts[1], b.parts[2], b.parts[3], b.parts[4], b.parts[5], b.parts[6],
                        b.parts[7], b.parts[8], f.partsHidden, f.statusBelow, f.fieldIcon, f.pinNames);
        if (stats && f.partsHidden != hidden)
        {
            hidden = f.partsHidden;
            labStatusFold(hidden);
        }
        field->SetProperty(Rml::PropertyId::Left, Rml::Property(f.fieldX, Rml::Unit::DP));
        field->SetProperty(Rml::PropertyId::Width, Rml::Property(f.fieldW, Rml::Unit::DP));
        field->SetClass("iconic", f.fieldIcon);
        left->SetClass("nonames", !f.pinNames);
        if (f.placeW < b.placeText - 0.5f)
            name->SetProperty(Rml::PropertyId::MaxWidth, Rml::Property(f.placeW, Rml::Unit::DP));
        else
            name->RemoveProperty(Rml::PropertyId::MaxWidth);
        if (statwrap)
            statwrap->SetProperty(Rml::PropertyId::Top, Rml::Property(f.statusBelow ? topDp + slbar::kBarH + 4.f : topDp, Rml::Unit::DP));
    }
    context->Update();
    return f;
}

// ---- task 22: board 1c's three steps, the rows from slplace with the board's places, placed as
// llnewuiplace.cpp place() does (the field from the chip to the left pill's end, the list under the pill)
void labPlaceField(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, int step)
{
    using slplace::Place;
    const std::string sep = " \xe2\x80\xba ";
    const std::vector<Place> favs = { { "Mossgate Market", "Favourites", "f1" }, { "Harbour Lights Club", "Favourites", "f2" },
                                      { "Owlmere Library", "Favourites", "f3" }, { "Lanternfall Quay", "Favourites", "f4" } };
    const std::vector<Place> lms = { { "Mossgate Ferry", "Landmarks" + sep + "Travel", "l1" },
                                     { "Mosswood Chapel", "Landmarks" + sep + "2019" + sep + "Weddings", "l2" } };
    const std::vector<Place> visited = { { gModel.location, "Teleport history", "0", true }, { "Saltmeadow Stables", "Teleport history", "1" },
                                         { "Mossgate Ferry", "Teleport history", "2" }, { "Quillhaven Gallery", "Teleport history", "3" },
                                         { "Mossbank Commons", "Teleport history", "4" } };
    const std::vector<Place> regions = { { "Mossbank", "Region", "Mossbank" } };
    std::vector<slplace::Row> rows;
    LabPlace& v = gPlaceLab;
    v.open = true;
    if (step == 0)
    {
        v.text = gModel.location;
        rows   = slplace::emptyList(favs, visited, false);
        v.sel  = -1;
    }
    else if (step == 1)
    {
        v.text = "moss";
        rows   = slplace::typedList(v.text, favs, lms, visited, regions);
        v.sel  = slplace::initialHighlight(rows, true);
    }
    else
    {
        v.text = "secondlife://Mossbank/128/96/24";
        slplace::Slurl at;
        slplace::parseSlurl(v.text, at);
        rows  = slplace::slurlList(at, "Starfall Isle");
        v.sel = 0;
    }
    static const char* const kIcons[] = { "none", "llimage(NewUI_StarFilled_Icon solid)", "llimage(NewUI_Place_Icon solid)",
                                          "llimage(NewUI_Recent_Icon solid)", "llimage(NewUI_Region_Icon solid)",
                                          "llimage(NewUI_Search_Icon solid)", "llimage(NewUI_ArrowRight_Icon solid)",
                                          "llimage(NewUI_ChevronDown_Icon solid)" };
    v.rows.clear();
    for (const slplace::Row& r : rows)
    {
        LabPlaceRow lr;
        lr.kind  = int(r.kind);
        lr.label = r.label;
        lr.icon  = kIcons[lr.kind];
        lr.path  = r.path;
        for (const slcmd::Part& p : r.parts)
            lr.parts.push_back({ p.text, p.hit });
        v.rows.push_back(std::move(lr));
    }
    const float dp = context->GetDensityIndependentPixelRatio();
    for (int pass = 0; pass < 2; ++pass)
    {
        gModel.bar.DirtyAllVariables();
        context->Update();
        Rml::Element *chip = nullptr, *pill = nullptr;
        for (Rml::ElementDocument* d : docs)
        {
            chip = chip ? chip : d->GetElementById("place");
            pill = pill ? pill : d->GetElementById("left");
        }
        if (!chip || !pill || dp <= 0.f)
            return;
        const float pillL = pill->GetAbsoluteLeft() / dp, pillT = pill->GetAbsoluteTop() / dp;
        const float pillW = pill->GetOffsetWidth() / dp, pillH = pill->GetOffsetHeight() / dp;
        const float rootW = float(context->GetDimensions().x) / dp;
        const int   fl    = int(chip->GetAbsoluteLeft() / dp + 0.5f);
        const int   ft    = int(pillT + (pillH - 22.f) * 0.5f + 0.5f);
        const int   fw    = std::max(60, int(pillL + pillW - 3.f - float(fl) + 0.5f));
        const int   pw    = int(std::min(std::max(pillW, 320.f), std::max(200.f, rootW - 8.f)) + 0.5f);
        const int   pl    = int(std::clamp(pillL, 4.f, std::max(4.f, rootW - float(pw) - 4.f)) + 0.5f);
        const int   pt    = int(pillT + pillH + 4.f + 0.5f);
        v.placeFieldL = std::to_string(fl) + "dp";
        v.placeFieldT = std::to_string(ft) + "dp";
        v.placeFieldW = std::to_string(fw) + "dp";
        v.placePopL   = std::to_string(pl) + "dp";
        v.placePopW   = std::to_string(pw) + "dp";
        v.placePopT   = std::to_string(pt) + "dp";
        v.placePopB   = "auto";
    }
    gModel.bar.DirtyAllVariables();
    context->Update();
    for (Rml::ElementDocument* d : docs)
        if (auto* input = dynamic_cast<Rml::ElementFormControlInput*>(d->GetElementById("address")))
        {
            input->SetValue(v.text);
            input->Focus();
            const int length = int(Rml::StringUtilities::LengthUTF8(v.text));
            input->SetSelectionRange(step == 0 ? 0 : length, length); // the name selected on open; the caret after typing
        }
    context->Update();
}
// ---- end task 22 ------------------------------------------------------------------------------------

// The classic Upload menu (menu_viewer.xml's <menu name="Upload">, read from this source tree) as
// slmenu items, as llnewui.cpp refreshNavigation reads them from the live menu: every item and
// separator in its order, its label with the fee its Upload.CalculateCosts callback fills in (L$10
// here), all shown and enabled. `separatorAfter` >= 0 adds a separator after that item (the line's
// render; the classic menu has none today).
std::vector<slmenu::TreeItem> labClassicUploadMenu(int separatorAfter)
{
    const std::filesystem::path file = std::filesystem::path(__FILE__).parent_path() / "../newview/skins/default/xui/en/menu_viewer.xml";
    std::ifstream               in(file);
    const std::string           xml((std::istreambuf_iterator<char>(in)), {});
    if (xml.empty())
        throw std::runtime_error("the upload list: cannot read " + file.string());
    const auto attr = [](const std::string& tag, const char* key)
    {
        const std::string k = std::string(" ") + key + "=\"";
        size_t            at = tag.find(k); // (`tag` with its newlines made spaces)
        if (at == std::string::npos)
            return std::string();
        at += k.size();
        std::string v = tag.substr(at, tag.find('"', at) - at);
        for (const auto& [from, to] : { std::pair<const char*, const char*>{ "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" } })
            for (size_t f; (f = v.find(from)) != std::string::npos;)
                v.replace(f, std::strlen(from), to);
        return v;
    };
    std::vector<slmenu::TreeItem> items;
    int                           depth = -1; // inside the Upload menu: its nesting depth
    for (size_t at = xml.find('<'); at != std::string::npos; at = xml.find('<', at + 1))
    {
        if (xml.compare(at, 4, "<!--") == 0)
        {
            at = xml.find("-->", at);
            if (at == std::string::npos)
                break;
            continue;
        }
        const size_t      end = xml.find('>', at);
        const std::string tag = xml.substr(at, end - at + 1);
        // the tag's word, with any whitespace (a newline in the file) normalised to one space
        std::string word;
        for (size_t i = 1; i < tag.size() && !std::isspace(static_cast<unsigned char>(tag[i])) && tag[i] != '>' && tag[i] != '/'; ++i)
            word += tag[i];
        std::string flat = tag;
        for (char& ch : flat)
            if (std::isspace(static_cast<unsigned char>(ch)))
                ch = ' ';
        if (depth < 0)
        {
            if (word == "menu" && attr(flat, "name") == "Upload")
                depth = 0;
            continue;
        }
        if (tag.compare(0, 7, "</menu>") == 0)
        {
            if (depth-- == 0)
                break;
            continue;
        }
        if (word == "menu")
        {
            ++depth;
            continue;
        }
        if (depth != 0)
            continue;
        slmenu::TreeItem t;
        if (word == "menu_item_separator")
            t.type = slmenu::TreeItem::Type::Separator;
        else if (word == "menu_item_call" || word == "menu_item_check")
            t.type = word == "menu_item_call" ? slmenu::TreeItem::Type::Call : slmenu::TreeItem::Type::Check;
        else
            continue;
        t.name  = attr(flat, "name");
        t.label = attr(flat, "label");
        for (size_t f; (f = t.label.find("[COST]")) != std::string::npos;)
            t.label.replace(f, 6, "10");
        items.push_back(std::move(t));
        if (separatorAfter >= 0 && items.size() == size_t(separatorAfter) + 1)
        {
            slmenu::TreeItem line;
            line.type = slmenu::TreeItem::Type::Separator;
            items.push_back(std::move(line));
        }
    }
    if (items.empty())
        throw std::runtime_error("the upload list: no <menu name=\"Upload\"> items in " + file.string());
    return items;
}

// Board 13: the upload list under the Upload pin, its rows the viewer's (slbar::uploadRows over the
// classic Upload menu, labClassicUploadMenu), as llnewui.cpp openNavigation places it.
void labTopBarUploadList(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, bool open, int separatorAfter)
{
    gModel.navOpen     = open;
    gModel.navMode     = 3;
    gModel.navSelected = -1;
    gModel.navLabels.clear();
    gModel.navEnabled.clear();
    gModel.navLine.clear();
    for (const slbar::UploadRow& row : slbar::uploadRows(labClassicUploadMenu(separatorAfter)))
    {
        gModel.navLabels.push_back(row.label);
        gModel.navEnabled.push_back(row.enabled ? 1 : 0);
        gModel.navLine.push_back(row.line ? 1 : 0);
    }
    gModel.bar.DirtyAllVariables();
    context->Update();
    const float density = context->GetDensityIndependentPixelRatio();
    for (Rml::ElementDocument* d : docs)
    {
        Rml::Element* pop = d->GetElementById("navpop");
        Rml::Element* pin = nullptr;
        for (size_t i = 0; i < gModel.pins.size(); ++i)
            if (gModel.pins[i].upload)
                pin = d->GetElementById("pin-" + std::to_string(i));
        if (!pop || !pin || density <= 0.f)
            continue;
        pop->SetProperty(Rml::PropertyId::Left, Rml::Property(int(pin->GetAbsoluteLeft() / density - 15.f), Rml::Unit::DP));
        pop->SetProperty(Rml::PropertyId::Top, Rml::Property(4.f + slbar::kBarH + 4.f, Rml::Unit::DP));
    }
    context->Update();
}

// The Menu (board 3) as llnewuimenus.cpp publishes it: the left column from a menu bar (the classic
// menu_viewer.xml's top-level menus; RLVa, Advanced, Develop shown or not), the open menu's items
// from its tree (menu_viewer.xml's World, Me), laid out through slmenu, placed under the top bar's
// left pill as LLNewUI::toggleMenu places it. `variant`: 0 board 3 (World open, Mini-map pointed
// at), 1 Status bar open, 2 the keyboard in Me's second column with Advanced and Develop shown.
void labMenuBoard3(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, int variant)
{
    using T = slmenu::TreeItem::Type;
    struct Top
    {
        const char* name;
        bool        shown;
    };
    const Top bar[] = { { "Me", true }, { "Avatar", true }, { "Communicate", true }, { "World", true }, { "Combat", true }, { "Build", true },
                        { "Help", true }, { "RLVa", false }, { "Advanced", variant == 2 }, { "Develop", variant == 2 }, { "Admin", false } };
    std::vector<bool> shown;
    for (const Top& t : bar)
        shown.push_back(t.shown);
    const int open = variant == 1 ? -2 : variant == 2 ? 0 : 3; // -2: Status bar (variant 3: World, a submenu page)
    gModel.menuLeft.clear();
    const auto left = slmenu::leftColumn(shown, true);
    for (size_t i = 0; i < left.size(); ++i)
    {
        const slmenu::Left k = left[i].kind;
        LabMainRow r;
        r.at     = int(i);
        r.sep    = k == slmenu::Left::Line;
        r.grow   = k == slmenu::Left::Space;
        r.gear   = k == slmenu::Left::Settings;
        r.branch = slmenu::opens(k);
        r.toggle = k == slmenu::Left::AutoHide;
        r.on     = r.toggle;
        r.bad    = k == slmenu::Left::Reset;
        r.label  = k == slmenu::Left::Menu ? bar[left[i].menu].name : k == slmenu::Left::Settings ? "Settings" : k == slmenu::Left::Windows ? "Windows"
                 : k == slmenu::Left::StatusBar ? "Status bar" : k == slmenu::Left::AutoHide ? "Auto-hide bars" : k == slmenu::Left::Reset ? "Reset the layout"
                 : k == slmenu::Left::Classic ? "Use the classic interface" : "";
        r.hint   = r.gear ? slbar::keycap("Ctrl+P") : std::string();
        r.open   = (k == slmenu::Left::Menu && left[i].menu == open) || (open == -2 && k == slmenu::Left::StatusBar);
        gModel.menuLeft.push_back(std::move(r));
    }
    // The open pane's items.
    std::vector<slmenu::ItemRow> items;
    if (variant == 3)
    {
        // in-game round 1: a submenu page (World > Performance Tools), its title row with the way back
        const std::vector<slmenu::TreeItem> perf = {
            { T::Check, "Performance", "Improve Graphics Speed...", "" }, { T::Call, "Lag Meter", "Lag Meter...", "" },
            { T::Check, "Statistics Bar", "Statistics Bar", "Ctrl+Shift+1" }, { T::Call, "Scene Load Statistics", "Scene Load Statistics...", "" },
            { T::Check, "Show avatar complexity", "Show avatar complexity information", "" } };
        items = slmenu::itemRows(perf, "/World/Performance Tools");
    }
    else if (open == 3)
    {
        const std::vector<slmenu::TreeItem> world = {
            { T::Call, "Resync Animations", "Resync Animations", "Ctrl+S" }, { T::Separator, "", "", "" },
            { T::Call, "Create Landmark Here", "Landmark This Place", "" }, { T::Call, "Destinations", "Destinations...", "" },
            { T::Check, "World Map", "World map", "Ctrl+M" }, { T::Check, "Mini-Map", "Mini-map", "Ctrl+Shift+M" },
            { T::Call, "sound_explorer_menu_item", "Sound Explorer", "" }, { T::Call, "sound_emitter_blacklist", "Sound Emitter Blacklist", "" },
            { T::Call, "animation_explorer_menu_item", "Animation Explorer", "" }, { T::Call, "Events", "Events", "Ctrl+E" },
            { T::Check, "Region Tracker", "Region Tracker...", "" }, { T::Check, "Search", "Search...", "Ctrl+F" }, { T::Separator, "", "", "" },
            { T::Call, "Teleport Home", "Teleport home", "Ctrl+Shift+H" }, { T::Call, "Set Home to Here", "Set home to here", "" },
            { T::Separator, "", "", "" }, { T::Call, "Take Snapshot", "Snapshot", "Ctrl+Shift+S" },
            { T::Call, "Capture 360", "360 snapshot", "Ctrl+Alt+Shift+S" }, { T::Check, "Video Studio", "Video Studio", "Ctrl+Shift+V" },
            { T::Check, "Instant Replay", "Instant Replay...", "" }, { T::Call, "Save Replay", "Save Replay", "Alt+F10" },
            { T::Check, "Freeze World", "Freeze World", "Ctrl+Shift+F" }, { T::Branch, "Zoom menu", "Zoom level", "" }, { T::Separator, "", "", "" },
            { T::Call, "Place Profile", "Place profile", "" }, { T::Call, "About Land", "About land", "" },
            { T::Call, "RegionEstate", "Region / Estate", "Alt+R" }, { T::Call, "Linden Home", "My Linden Home...", "", false },
            { T::Call, "My Land", "My land holdings...", "" }, { T::Call, "Buy Land", "Buy this land", "" }, { T::Separator, "", "", "" },
            { T::Branch, "LandShow", "Show", "" }, { T::Check, "Performance", "Improve graphics speed...", "" },
            { T::Check, "Fullscreen", "Fullscreen", "F11" }, { T::Separator, "", "", "" }, { T::Branch, "Environment", "Environment", "" },
            { T::Call, "weather_menu_item", "Weather...", "" } };
        items = slmenu::itemRows(world, "/World");
    }
    else if (open == 0)
    {
        const std::vector<slmenu::TreeItem> me = {
            { T::Call, "Profile", "Profile...", "" }, { T::Check, "Inventory", "Inventory...", "Ctrl+I" },
            { T::Call, "NewInventoryWindow", "New Inventory Window", "Ctrl+Shift+I", false }, { T::Check, "Places", "Places...", "Alt+L" },
            { T::Check, "Teleport History", "Teleport History...", "Alt+H" }, { T::Call, "Picks", "Picks...", "" },
            { T::Call, "Experiences", "Experiences...", "" }, { T::Separator, "", "", "" }, { T::Check, "music_ticker_check", "Music Ticker...", "" },
            { T::Separator, "", "", "" }, { T::Call, "Camera Controls", "Camera Controls...", "Ctrl+K" },
            { T::Call, "Camera Recorder", "Camera Recorder...", "" }, { T::Check, "Orthographic View", "Orthographic View", "" },
            { T::Call, "VR Recenter", "Recenter VR View", "Alt+Shift+V" }, { T::Check, "VR UI Wall", "Show UI Wall in VR", "" },
            { T::Call, "Import from Another Viewer", "Import from Another Viewer...", "" },
            { T::Call, "Set Up Like Old Viewer", "Set up Slipstream like my old viewer...", "" },
            { T::Call, "Quick Preferences", "Quick Preferences...", "" }, { T::Call, "Photo Studio", "Photo Studio...", "F1" },
            { T::Check, "Effects Enabled", "Effects (ReShade FX)", "" }, { T::Branch, "Depth of Field", "Depth of Field", "" },
            { T::Call, "Notifications", "Notifications...", "Alt+Shift+N" }, { T::Separator, "", "", "" }, { T::Check, "Away", "Away", "" },
            { T::Check, "Do Not Disturb", "Do Not Disturb", "" }, { T::Separator, "", "", "" }, { T::Call, "Buy and Sell L$", "Buy L$...", "" },
            { T::Call, "Marketplace", "Marketplace...", "" }, { T::Check, "transaction_log", "Transaction Log...", "" },
            { T::Call, "MarketplaceListings", "Marketplace listings...", "" }, { T::Call, "Manage My Account", "Account dashboard...", "" },
            { T::Check, "Poser", "Pose Studio", "" }, { T::Check, "Classic Poser", "Classic Poser", "" },
            { T::Check, "Pose Creator", "Pose Creator (animations)", "" }, { T::Separator, "", "", "" },
            { T::Call, "Preferences", "Preferences...", "Ctrl+P" }, { T::Call, "Toolbars", "Toolbar buttons...", "" },
            { T::Call, "Hide UI", "Hide all controls", "Ctrl+Shift+U" }, { T::Check, "Show HUD Attachments", "Show HUD Attachments", "Alt+Shift+H", true, true, true },
            { T::Check, "Show Hover Text", "Show Hover Text", "", true, true, true }, { T::Separator, "", "", "" },
            { T::Call, "Quit", "Exit Slipstream", "Ctrl+Q" } };
        items = slmenu::itemRows(me, "/Me");
        items[4].off = true; // a greyed row (Picks while offline, say)
    }
    else
    {
        const char* parts[][2] = { { "UINewStatusBar", "Show the status bar" }, { "UINewStatusParcel", "Parcel (rating, restrictions)" },
                                   { "UINewStatusNet", "Ping and packet loss" }, { "ShowNetStats", "Bandwidth" }, { "UINewStatusBalance", "L$ balance" },
                                   { "UINewStatusPresets", "Graphics and camera presets" }, { "GestureSetsShowStatusBarIcon", "Gesture sets" },
                                   { "UINewStatusMedia", "Media" }, { "UINewStatusVolume", "Volume" }, { "ShowStatusBarFPS", "Frame rate" },
                                   { "UINewStatusTime", "Time" }, { "UINewShowUsernames", "Append (username) to display names" } };
        for (const auto& p : parts)
        {
            slmenu::ItemRow r;
            r.label = p[1];
            r.id    = std::string("newui:status:") + p[0];
            r.check = true;
            r.on    = std::string(p[0]) != "UINewStatusParcel" && std::string(p[0]) != "UINewStatusNet" && std::string(p[0]) != "ShowNetStats" &&
                   std::string(p[0]) != "UINewShowUsernames";
            items.push_back(std::move(r));
        }
    }
    // Columns as publishMain lays them out.
    const float density = context->GetDensityIndependentPixelRatio();
    const float rootW = float(context->GetDimensions().x) / density, rootH = float(context->GetDimensions().y) / density;
    Rml::Element* pill = docs[0]->GetElementById("left");
    const int atLeft = pill ? std::max(4, int(pill->GetAbsoluteLeft() / density) + 4) : 8;
    const int atEdge = pill ? int((pill->GetAbsoluteTop() + pill->GetOffsetHeight()) / density) + 3 : 34;
    const int rows   = slmenu::columnRows(int(items.size()), slmenu::leftHeightDp(left), int(rootH) - atEdge - 4 - 14);
    const auto lay   = slmenu::layout(std::vector<bool>(items.size(), false), rows);
    const int shownC = slmenu::shownColumns(int(rootW));
    const int sel    = variant == 2 ? 20 : -1; // the keyboard on a row of the second column
    const int firstCol = slmenu::firstColumn(sel >= 0 ? lay.col[size_t(sel)] : -1, 0, shownC, lay.cols);
    gModel.menuCols.assign(size_t(std::max(0, std::min(shownC, lay.cols))), LabMainCol());
    gModel.menuMarks = false;
    for (size_t i = 0; i < items.size(); ++i)
    {
        const int c = lay.col[i] - firstCol;
        if (c < 0 || c >= int(gModel.menuCols.size()))
            continue;
        LabMainRow r;
        r.at     = int(i);
        r.label  = items[i].label;
        r.hint   = slbar::keycap(items[i].keys);
        r.id     = items[i].id;
        r.check  = items[i].check;
        r.on     = items[i].on;
        r.off    = items[i].off;
        r.branch = items[i].branch;
        r.pin    = !r.branch;
        r.pinned = r.id == "menu:/Me/Preferences";
        r.tip    = r.pinned ? "Unpin from the top bar" : "Pin to the top bar";
        r.sel    = int(i) == sel;
        gModel.menuMarks |= r.on;
        gModel.menuCols[size_t(c)].rows.push_back(std::move(r));
    }
    gModel.menuNote = lay.cols > shownC ? "More to the right: scroll" : "";
    gModel.browsing = true;
    gModel.menuBack = variant == 3;
    gModel.menuTitle = variant == 3 ? "Performance Tools" : "";
    gModel.menuModel.DirtyAllVariables();
    gModel.bar.DirtyVariable("menuOpen");
    Rml::ElementDocument* doc = docs.back(); // the Menu's, drawn last (over the bar and the status area)
    Rml::Element* menu = doc->GetElementById("menu");
    menu->SetClass("browsing", true);
    for (const char* p : { "width", "height", "right", "bottom" })
        menu->SetProperty(p, "auto");
    menu->SetProperty("max-height", "none");
    menu->SetProperty("left", std::to_string(atLeft) + "dp");
    menu->SetProperty("top", std::to_string(atEdge) + "dp");
    context->Update();
    if (variant == 0)
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].label == "Mini-map")
                if (Rml::Element* row = doc->GetElementById("mi-" + std::to_string(i)))
                {
                    // The pointer on its pin button (board 3).
                    context->ProcessMouseMove(int(row->GetAbsoluteLeft() + row->GetOffsetWidth() * 0.5f), int(row->GetAbsoluteTop() + 4), 0);
                    context->Update();
                    Rml::ElementList pins;
                    row->GetElementsByClassName(pins, "pinb");
                    if (!pins.empty())
                        context->ProcessMouseMove(int(pins[0]->GetAbsoluteLeft() + 6), int(pins[0]->GetAbsoluteTop() + 6), 0);
                }
    context->Update();
}

namespace
{
// The viewer's placement (llnewui.cpp sync): the top bar at the window's top edge (the classic row
// hidden), the grid near the bottom, the tab on the bottom edge.
void place(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs)
{
    labPlaceTopBar(context, docs, 4.f);
    for (Rml::ElementDocument* d : docs)
    {
        if (Rml::Element* e = d->GetElementById("toolwrap"))
            e->SetProperty("bottom", "12dp");
        if (Rml::Element* e = d->GetElementById("tabwrap"))
            e->SetProperty("bottom", "0dp");
    }
    (void)context;
}


// Drag and drop (task 11) as LLNewUITools places it (placeDrag): the chip with the pointer on its
// icon's right at its middle, an empty edge's outline (slpin::ghostRect), the merge hint beside a bar.
void labPlaceDrag(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, float xDp, float yDp)
{
    context->Update();
    const float density = context->GetDensityIndependentPixelRatio();
    const float w       = float(context->GetDimensions().x) / density;
    for (Rml::ElementDocument* d : docs)
        if (Rml::Element* stats = d->GetElementById("stats"))
        {
            // the status pill lit with the rest of the top bar (LLNewUIStatus::Placement::dropLit)
            stats->SetClass("droplit", gModel.dropLit == 1);
            stats->SetClass("dropon", gModel.dropLit == 2);
        }
    for (Rml::ElementDocument* d : docs)
        if (Rml::Element* chip = d->GetElementById("dragchip"))
        {
            const float cw = chip->GetOffsetWidth() / density;
            chip->SetProperty("left", std::to_string(int(std::lround(std::clamp(xDp - 30.f, 0.f, std::max(0.f, w - cw))))) + "dp");
            chip->SetProperty("top", std::to_string(int(std::lround(yDp - 14.f))) + "dp");
        }
}
void labGhost(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, slpin::Edge e, slpin::Style style, float lengthDp, float topDp)
{
    const float density = context->GetDensityIndependentPixelRatio();
    const float w = float(context->GetDimensions().x) / density, h = float(context->GetDimensions().y) / density;
    const slwin::Rect g = slpin::ghostRect(e, style, lengthDp, w, h, topDp, 0.f);
    const char* key = e == slpin::Edge::Left ? "l" : e == slpin::Edge::Right ? "r" : "b";
    for (Rml::ElementDocument* d : docs)
        if (Rml::Element* ghost = d->GetElementById(std::string("ghost-") + key))
        {
            ghost->SetProperty("left", std::to_string(int(std::lround(g.x))) + "dp");
            ghost->SetProperty("top", std::to_string(int(std::lround(g.y))) + "dp");
            ghost->SetProperty("width", std::to_string(int(std::lround(g.w))) + "dp");
            ghost->SetProperty("height", std::to_string(int(std::lround(g.h))) + "dp");
            ghost->SetClass("full", style == slpin::Style::Full);
        }
}
// The hint beside the left bar, level with its centre (placeDrag's side case).
void labDropHint(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, const char* barId)
{
    context->Update();
    const float density = context->GetDensityIndependentPixelRatio();
    for (Rml::ElementDocument* d : docs)
        if (Rml::Element* bar = d->GetElementById(barId))
            if (Rml::Element* wrap = d->GetElementById("dropwrap"))
            {
                const float x = (bar->GetAbsoluteLeft() + bar->GetOffsetWidth()) / density + 8.f;
                const float y = (bar->GetAbsoluteTop() + bar->GetOffsetHeight() * 0.5f) / density - slpin::kBarDp * 0.5f;
                wrap->SetProperty("left", std::to_string(int(std::lround(x))) + "dp");
                wrap->SetProperty("top", std::to_string(int(std::lround(y))) + "dp");
            }
}

// A side bar's pins (bar 0 left, 2 right) from the set's icons and their names.
std::vector<ToolCell> labSidePins(int bar, const std::vector<std::pair<const char*, const char*>>& pins)
{
    std::vector<ToolCell> out;
    for (size_t i = 0; i < pins.size(); ++i)
        out.push_back({ "tool-" + std::to_string(bar) + "-" + std::to_string(i), std::string("llimage(") + pins[i].first + " solid)",
                        pins[i].second, false, false });
    return out;
}

float gBottomRowsDp = slpin::kBarDp; // the bottom bar's height as labBottomRows sized it (decision 17)

// A side bar's places a column as LLNewUITools fits them (decision 17, slpin::sideRows): half the
// window's height, no more than the room between the top bar (`topDp`) and the bottom bar.
int labSideRows(Rml::Context* context, float topDp, bool names)
{
    const float rootH = float(context->GetDimensions().y) / context->GetDensityIndependentPixelRatio();
    return slpin::sideRows(rootH, rootH - topDp - slpin::kBarDp - 16.f - 2.f * slpin::kSidePadDp, names);
}

// The side bars and their tabs placed as LLNewUITools places them (slpin::sidePlace): centred along
// the edge under the top bar (`topDp` what it takes), Full width from it to the bottom; past one column
// a grid (decision 17: slpin::sideBox / sideShape, as placeSide sets them).
void placeSides(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, float topDp)
{
    context->Update();
    const float density = context->GetDensityIndependentPixelRatio();
    const float rootH   = float(context->GetDimensions().y) / density;
    const bool  bottomFull = gModel.bottomStyle == 1 && gModel.open;
    int         joinDp[2]  = { 0, 0 };
    for (int b : { 0, 2 })
    {
        const LabBar&     bar = b == 0 ? gModel.lb : gModel.rb;
        const char*       k   = b == 0 ? "l" : "r";
        slwin::PullUpView v;
        v.bar  = bar.bar;
        v.tab  = bar.tab;
        v.peek = bar.peek;
        v.grip = bar.grip;
        const slpin::SideBox box = slpin::sideBox(int(bar.pins.size()) + (bar.more ? 1 : 0) + ((std::getenv("SL_LAB_ADD_GROWS") ? bar.add : bar.bar) ? 1 : 0),
                                                  labSideRows(context, topDp, bar.names), bar.names, slpin::Style(bar.style));
        const float len    = box.lengthDp;
        const bool  joined = bottomFull && bar.style == 1;
        if (joined && bar.bar)
            joinDp[b == 0 ? 0 : 1] = box.cols * int(slpin::kSideDp);
        const float under  = bottomFull && !joined ? gBottomRowsDp : joined ? 0.f : slpin::kTabDeepDp;
        const slpin::SidePlace at = slpin::sidePlace(v, slpin::Style(bar.style), rootH, topDp, under, len);
        const slpin::SideShape sh = slpin::sideShape(box, slpin::Style(bar.style), at.barLenDp);
        for (Rml::ElementDocument* d : docs)
        {
            if (Rml::Element* wrap = d->GetElementById(std::string("wrap-") + k))
            {
                wrap->SetProperty(b == 0 ? "left" : "right", std::to_string(int(at.barInsetDp)) + "dp");
                wrap->SetProperty("top", std::to_string(int(at.barTopDp)) + "dp");
            }
            if (Rml::Element* e = d->GetElementById(std::string("bar-") + k))
            {
                if (sh.heightDp > 0.f)
                    e->SetProperty("height", std::to_string(int(std::lround(sh.heightDp))) + "dp");
                else
                    e->RemoveProperty("height");
                e->SetClass("grid", sh.grid);
                if (sh.grid)
                {
                    e->SetProperty("width", std::to_string(int(std::lround(sh.widthDp))) + "dp");
                    e->SetProperty("padding-top", std::to_string(int(std::lround(sh.padDp))) + "dp");
                    e->SetProperty("padding-bottom", std::to_string(int(std::lround(sh.padDp))) + "dp");
                }
                else
                {
                    e->RemoveProperty("width");
                    e->RemoveProperty("padding-top");
                    e->RemoveProperty("padding-bottom");
                }
            }
            if (Rml::Element* tab = d->GetElementById(std::string("tabwrap-") + k))
                tab->SetProperty("top", std::to_string(int(at.tabTopDp)) + "dp");
        }
    }
    for (Rml::ElementDocument* d : docs)
        if (Rml::Element* wrap = d->GetElementById("barwrap"); wrap && d->GetElementById("standwrap"))
        {
            // the bottom bar in Full width beside a Full width side bar: one L (beside its columns)
            wrap->SetProperty("left", std::to_string(joinDp[0]) + "dp");
            wrap->SetProperty("right", std::to_string(joinDp[1]) + "dp");
        }
    context->Update();
}

// The top bar in a style (slpin::Style: 0 Fit, 1 Full width, 2 No background), placed (4 dp from the
// edge, Full width flush with it) and fitted as LLNewUI does.
void labTopStyle(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, int style)
{
    for (Rml::ElementDocument* d : docs)
    {
        if (Rml::Element* wrap = d->GetElementById("barwrap"); wrap && d->GetElementById("left"))
        {
            wrap->SetClass("full", style == 1);
            wrap->SetClass("nobg", style == 2);
        }
        if (Rml::Element* stats = d->GetElementById("stats"))
            stats->SetClass("flat", style == 1);
    }
    labPlaceTopBar(context, docs, style == 1 ? 0.f : 4.f);
}

// A pin's right-click menu (board 1b) at `leftDp` / `topDp`, its rows ticked as LLNewUIMenus shows
// showActions' rows, and the submenu of row `flyRow` beside it.
void labPinMenu(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, int leftDp, int topDp,
                const std::vector<MenuItemSample>& rows, int flyRow, const std::vector<MenuItemSample>& fly)
{
    gModel.menuRows   = rows;
    gModel.menuTitle  = "";
    gModel.menuSelected = flyRow;
    gModel.fly        = fly;
    gModel.flyOf      = flyRow >= 0 ? 0 : -1;
    gModel.flySel     = -1;
    dirtyAll();
    context->Update();
    for (Rml::ElementDocument* d : docs)
        if (Rml::Element* menu = d->GetElementById("menu"); menu && d->GetElementById("fly"))
        {
            d->Show();
            menu->SetProperty("left", std::to_string(leftDp) + "dp");
            menu->SetProperty("right", "auto");
            menu->SetProperty("top", std::to_string(topDp) + "dp");
            menu->SetProperty("width", "232dp");
            context->Update();
            const float density = context->GetDensityIndependentPixelRatio();
            // the fly row's place among the rows (lines are not rows)
            int index = -1;
            for (int i = 0, k = 0; i < int(rows.size()); ++i)
                if (!rows[size_t(i)].sep)
                {
                    if (i == flyRow)
                        index = i;
                    ++k;
                }
            Rml::Element* row = index >= 0 ? d->GetElementById("mrow-" + std::to_string(index)) : nullptr;
            if (Rml::Element* f = d->GetElementById("fly"); f && row)
            {
                f->SetProperty("left", std::to_string(int((menu->GetAbsoluteLeft() + menu->GetOffsetWidth()) / density + 2.f)) + "dp");
                f->SetProperty("top", std::to_string(int(row->GetAbsoluteTop() / density - 7.f)) + "dp");
                f->SetProperty("width", "200dp");
            }
        }
    context->Update();
}

// A window placed as the framework places it (llnewuiwindow.cpp apply): the body is the window.
void placeWindow(Rml::ElementDocument* d, int x, int y, int w, int h, bool active)
{
    d->SetClass("window", true);
    d->SetClass("active", active);
    d->SetProperty("left", std::to_string(x) + "dp");
    d->SetProperty("top", std::to_string(y) + "dp");
    d->SetProperty("width", std::to_string(w) + "dp");
    d->SetProperty("height", std::to_string(h) + "dp");
}

// The tip over tool `cell`, placed as LLNewUITools places it.
void placeTip(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs, int cell)
{
    context->Update();
    for (Rml::ElementDocument* d : docs)
    {
        Rml::Element* el   = d->GetElementById("tool-1-" + std::to_string(cell));
        Rml::Element* wrap = d->GetElementById("tipwrap");
        if (!el || !wrap)
            continue;
        const float density = context->GetDensityIndependentPixelRatio();
        const float rootW = float(context->GetDimensions().x) / density, rootH = float(context->GetDimensions().y) / density;
        const float cx   = (el->GetAbsoluteLeft() + el->GetOffsetWidth() * 0.5f) / density;
        // above the bar's edge, not over its other pins
        Rml::Element* grid = d->GetElementById("bar");
        const float top  = (grid ? grid->GetAbsoluteTop() : el->GetAbsoluteTop()) / density;
        const float left = std::clamp(cx - 150.f, 8.f, std::max(8.f, rootW - 308.f));
        wrap->SetProperty("left", std::to_string(int(left)) + "dp");
        wrap->SetProperty("bottom", std::to_string(int(rootH - top + 8.f)) + "dp");
    }
}

// The bar, its tab, the hint and the Stand up / Stop flying pill placed as LLNewUITools places them
// (slpin::place / standBelow / hintBottomDp): the bar 4 dp above the edge (16 while peeking), the tab
// flush with it, the pill and the hint 8 dp above what is below them.
// The bottom bar as LLNewUITools fits and sizes it (decision 17, the design owner 2026-11-29;
// slpin::bottomFit / bottomBox, publish and sizeBottomRows): `pins` (icon, name), names while the named
// row fits in half the window's width (each name's width as the bar's font sets it), then icons in rows;
// "more" past three rows. `stripDp` the Full width strip (the window less the side bars it meets).
void labBottomRows(Rml::Context* c, const std::vector<Rml::ElementDocument*>& docs, const std::vector<std::pair<const char*, const char*>>& pins,
                   bool add, float stripDp = -1.f)
{
    const float density = c->GetDensityIndependentPixelRatio();
    const float rootW   = float(c->GetDimensions().x) / density;
    const slpin::Style style = slpin::Style(gModel.bottomStyle);
    Rml::Element* bar = nullptr;
    for (Rml::ElementDocument* d : docs)
        if (Rml::Element* e = d->GetElementById("bar"); e && d->GetElementById("bar-l"))
            bar = e;
    std::vector<float> named;
    for (const auto& pin : pins)
        named.push_back(bar ? 43.f + float(Rml::ElementUtilities::GetStringWidth(bar, Rml::String(pin.second))) / density : 0.f);
    const slpin::BottomFit f = slpin::bottomFit(int(pins.size()), named, 64.f, rootW, true, style);
    gModel.tools.clear();
    for (int i = 0; i < f.shown; ++i)
        gModel.tools.push_back({ "tool-1-" + std::to_string(i), std::string("llimage(") + pins[size_t(i)].first + " solid)", pins[size_t(i)].second,
                                 false, false });
    gModel.names      = f.names;
    gModel.bottomMore = f.more;
    gModel.bottomAdd  = add;
    const slpin::BottomBox b = slpin::bottomBox(f.shown + (f.more ? 1 : 0) + ((std::getenv("SL_LAB_ADD_GROWS") ? add : true) ? 1 : 0) /* the Add slot's place, kept (slpin::addKept) */, f.perRow, f.names, style, stripDp < 0.f ? rootW : stripDp);
    gBottomRowsDp = b.heightDp;
    if (bar)
    {
        bar->SetClass("rows", b.icons);
        const int w = b.widthDp > 0.f ? int(std::lround(b.widthDp + slpin::kGridSlackDp)) : 0;
        if (b.icons && w > 0)
            bar->SetProperty("width", std::to_string(w) + "dp");
        else
            bar->RemoveProperty("width");
        if (b.icons)
            bar->SetProperty("height", std::to_string(int(std::lround(b.heightDp))) + "dp");
        else
            bar->RemoveProperty("height");
        if (b.icons && style == slpin::Style::Full)
        {
            bar->SetProperty("padding-left", std::to_string(int(b.padLeftDp)) + "dp");
            bar->SetProperty("padding-right", std::to_string(std::max(0, int(b.padLeftDp) - int(slpin::kGridSlackDp))) + "dp");
        }
        else
        {
            bar->RemoveProperty("padding-left");
            bar->RemoveProperty("padding-right");
        }
    }
}
void placeStand(Rml::Context* context, const std::vector<Rml::ElementDocument*>& docs)
{
    slwin::PullUpView v;
    v.bar  = gModel.open;
    v.tab  = gModel.tab;
    v.grip = gModel.grip;
    v.peek = gModel.peek;
    const slpin::Place    at    = slpin::place(v, 0.f, slpin::Style(gModel.bottomStyle), gBottomRowsDp);
    const slstand::Below  below = slpin::standBelow(v, true, 0.f, gBottomRowsDp);
    for (Rml::ElementDocument* d : docs)
    {
        auto put = [d](const char* id, float bottom)
        {
            if (Rml::Element* wrap = d->GetElementById(id))
                wrap->SetProperty(Rml::PropertyId::Bottom, Rml::Property(bottom, Rml::Unit::DP));
        };
        if (!d->GetElementById("standwrap"))
            continue;
        put("barwrap", at.barBottomDp);
        put("tabwrap", at.tabBottomDp);
        put("standwrap", slstand::pillBottomDp(slstand::edgeDp(below)));
        put("hintwrap", slpin::hintBottomDp(below, !gModel.standText.empty()));
    }
    context->Update();
}

void resetState()
{
    gBottomRowsDp = slpin::kBarDp;
    Model& m = gModel;
    // Every scene/theme/density starts from the same sample. Card and Nearby
    // fixtures must not leak into later light-theme chat/People renders.
    gPlaceLab = LabPlace(); // task 22: the place field closed
    m.prompt=slcmd::addPrompt(0);m.enterWord="open"; // (in-game round 2)
    m.browsing=false;m.pins=kDefaultPins;m.location="Starfall Isle \xc2\xb7 Tower Loft";m.menuLeft.clear();m.menuCols.clear();m.menuMarks=false;m.menuNote.clear();
    m.chat.tabs = gSampleTabs;
    m.chat.msgs = gSampleMessages;
    m.chat.older = true;
    m.chat.peer="Nearby chat"; m.chat.hint="Say something nearby";
    m.chat.acts={{"Pop out",true}};
    m.menuRows=gDefaultMenuRows; m.menuTitle="Example Friend";
    m.people.rows = gSamplePeople;
    m.people.filter.clear();
    m.people.filterHint = "Filter friends";
    m.people.countText = "7 friends, 4 online";
    m.open    = true;
    m.tabAuto = true;
    m.tab = m.grip = m.peek = m.pinHint = false;
    m.names   = true;
    m.bottomMore = m.bottomAdd = false;
    m.bottomStyle = 0;
    m.lb = m.rb = LabBar();
    m.bb.lit = m.bb.ghost = 0;
    m.bb.lifted = false;
    m.drag = false;
    m.dragIcon = "none";
    m.dragName.clear();
    m.dropHint.clear();
    m.dropLit = 0;
    m.fly.clear();
    m.flyOf = m.flySel = -1;
    m.tip = m.tipWhat = m.tipKey = m.tipClick = "";
    m.standText.clear();
    m.standTip.clear();
    m.standOff = false;
    if (!gDefaultTools.empty())
        m.tools = gDefaultTools; // a scene may have moved one
    for (ToolCell& t : m.tools)
        t.on = t.off = false;
    m.tools[1].on = true; // Inventory open
    m.selected     = 0;
    m.chat.active = true;
    m.chat.current = 0;
    m.chat.suggest.clear();
    m.chat.line.clear();
    m.people.active = m.inv.active = false;
    m.people.menuOpen = m.inv.menuOpen = false;
    m.people.menu = { { "IM", true }, { "Profile", true }, { "Offer teleport", true }, { "Request teleport", true }, { "Call", false },
                      { "Pay", true }, { "Show on map", true }, { "Share", true }, { "Invite to group", true }, { "Remove friend", true }, { "Block", true } };

    m.people.nearby=false; m.people.view=0; m.chat.grouped=false; m.chat.pickerOpen=false; m.navOpen=false;
    m.chat.colWide = false; m.chat.colW = 47.f; m.chat.contactsOn = m.chat.tipOn = m.chat.tipFriend = m.chat.emojiOpen = false;
    m.chat.findOn = m.chat.findOlderOn = m.chat.findLoading = false; m.chat.findQuery.clear(); m.chat.findLabel.clear();
    m.chat.krows.clear(); m.chat.emojis.clear(); m.chat.hint = "Message nearby"; m.chat.stamps = true; m.chat.title = "Conversations";
}

// Window scene geometry in dp for a window `W` x `H` dp: chat bottom left, people top left,
// inventory top right (the framework's defaults).
struct Places
{
    int w, h;
};
Places screenDp(Rml::Context* c)
{
    const float d = c->GetDensityIndependentPixelRatio();
    return { int(float(c->GetDimensions().x) / d), int(float(c->GetDimensions().y) / d) };
}

// A docked panel's state classes and its edge tab, as llnewuiwindow.cpp's loadDocument() / apply() set
// them (tasks 17a, 17b), placed at `r` (collapsed: its edge tab's pointer area).
void labDockState(Rml::ElementDocument* doc, const slwin::Screen& area, slwin::Spot spot, const slwin::Rect& r, bool stretched, bool collapsed,
                  bool active)
{
    placeWindow(doc, int(r.x), int(r.y), int(r.w), int(r.h), active);
    const slwin::Flush f = slwin::flush(area, r);
    doc->SetClass("docked", true);
    doc->SetClass("edge-l", f.left);
    doc->SetClass("edge-r", f.right);
    doc->SetClass("edge-b", f.bottom);
    const unsigned free = collapsed ? 0u : slwin::freeEdges(spot), corner = collapsed ? 0u : slwin::gripCorner(spot, stretched),
                   inner = collapsed ? 0u : slwin::innerEdge(spot);
    doc->SetClass("wf-l", (free & slwin::kEdgeLeft) != 0);
    doc->SetClass("wf-r", (free & slwin::kEdgeRight) != 0);
    doc->SetClass("wf-t", (free & slwin::kEdgeTop) != 0);
    doc->SetClass("wf-b", (free & slwin::kEdgeBottom) != 0);
    doc->SetClass("wc-br", corner == (slwin::kEdgeRight | slwin::kEdgeBottom));
    doc->SetClass("wc-bl", corner == (slwin::kEdgeLeft | slwin::kEdgeBottom));
    doc->SetClass("wfold-l", inner == slwin::kEdgeLeft);
    doc->SetClass("wfold-r", inner == slwin::kEdgeRight);
    doc->SetClass("wcollapsed", collapsed);
    Rml::Element* t = doc->GetElementById("wtab");
    if (!t)
        if ((t = doc->AppendChild(doc->CreateElement("div"))))
        {
            t->SetId("wtab");
            t->SetClassNames("wtab edgetab side");
            t->SetInnerRML("<div class=\"etface\"><div class=\"etgrip\"></div></div>");
        }
    if (t)
    {
        t->SetClass("left", collapsed && slwin::leftSide(spot));
        t->SetClass("right", collapsed && !slwin::leftSide(spot));
    }
}
} // namespace

void labRegisterImageDecorator(const std::string& icons)
{
    slnewui::registerNativeImageDecorators();
    // Relative to the working directory: RmlUi resolves a decorator's image against the document
    // and drops a leading '/'.
    std::error_code ec;
    const std::filesystem::path rel = std::filesystem::relative(icons, std::filesystem::current_path(ec), ec);
    gIcons = ec || rel.empty() ? icons : rel.string();
    slrmlui::registerSessionDecorator<LabImageInstancer>("llimage"); // per RmlUi session (llrmluisession.h)
}

// ---- #703 task 20: the person card and menu (llnewuipersondocs.h; the model llnewuiperson.cpp binds) ----
namespace
{
struct PActRow
{
    std::string label;
    bool        on = true, accent = false;
};
struct PMenuRow
{
    std::string label;
    bool        on = true, sep = false, sub = false, bad = false;
    bool        check = false, checked = false, note = false, open = false;
};
struct PPermRow
{
    std::string label;
    bool        on = false;
};
struct LabPerson
{
    bool        cardOn = false, menuOn = false, subOn = false, hidden = false, hasMore = true, picOn = false, friendMark = false, perms = false,
                wideOn = true;
    int         dot = 0;
    std::string name, cap, initials, pic = "none", wide, moreTip = "More", friendTip = "Friend", friendship = "Friendship", allow;
    std::vector<PActRow>  face;
    std::vector<PMenuRow> items, subItems;
    std::vector<PPermRow> permRows;
    Rml::DataModelHandle  handle;
};
LabPerson gPerson;

// #703 The stream (decision 6.6): the model llnewuistream.cpp binds, over the boards' lines.
struct LabStreamLine
{
    std::string who, sep, text, color = "#ffffffff", alpha = "1", fold;
    bool        obj = false, tinted = false, fading = false, first = false, last = false, im = false;
};
struct LabStream
{
    std::vector<LabStreamLine> lines;
    bool                       grip = false;
    std::string                pill, gripTip = "Drag to move";
    Rml::DataModelHandle       handle;
};
LabStream gStream;

void bindStreamModel(Rml::Context* context)
{
    auto m = context->CreateDataModel("stream");
    if (!m)
        return;
    if (auto r = m.RegisterStruct<LabStreamLine>())
    {
        r.RegisterMember("who", &LabStreamLine::who);
        r.RegisterMember("sep", &LabStreamLine::sep);
        r.RegisterMember("text", &LabStreamLine::text);
        r.RegisterMember("color", &LabStreamLine::color);
        r.RegisterMember("alpha", &LabStreamLine::alpha);
        r.RegisterMember("fold", &LabStreamLine::fold);
        r.RegisterMember("obj", &LabStreamLine::obj);
        r.RegisterMember("tinted", &LabStreamLine::tinted);
        r.RegisterMember("fading", &LabStreamLine::fading);
        r.RegisterMember("first", &LabStreamLine::first);
        r.RegisterMember("last", &LabStreamLine::last);
        r.RegisterMember("im", &LabStreamLine::im);
    }
    m.RegisterArray<std::vector<LabStreamLine>>();
    LabStream& x = gStream;
    m.Bind("lines", &x.lines);
    m.Bind("grip", &x.grip);
    m.Bind("pill", &x.pill);
    m.Bind("gripTip", &x.gripTip);
    for (const char* e : { "open", "openPill", "who", "grip", "gripClick" })
        m.BindEventCallback(e, [](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {});
    x.handle = m.GetModelHandle();
}

// The stream's place as llnewuistream.cpp sets it (slstream::Spot on #stream).
void placeStream(Rml::ElementDocument* d, const slstream::Spot& p)
{
    if (Rml::Element* wrap = d->GetElementById("stream"))
    {
        wrap->SetProperty(p.right ? "right" : "left", std::to_string(int(std::lround(p.x))) + "dp");
        wrap->SetProperty(p.right ? "left" : "right", "auto");
        wrap->SetProperty(p.top ? "top" : "bottom", std::to_string(int(std::lround(p.y))) + "dp");
        wrap->SetProperty(p.top ? "bottom" : "top", "auto");
        wrap->SetClass("r", p.right);
    }
}

void bindPersonModel(Rml::Context* context)
{
    auto m = context->CreateDataModel("person");
    if (!m)
        return;
    if (auto a = m.RegisterStruct<PActRow>())
    {
        a.RegisterMember("label", &PActRow::label);
        a.RegisterMember("on", &PActRow::on);
        a.RegisterMember("accent", &PActRow::accent);
    }
    m.RegisterArray<std::vector<PActRow>>();
    if (auto r = m.RegisterStruct<PMenuRow>())
    {
        r.RegisterMember("label", &PMenuRow::label);
        r.RegisterMember("on", &PMenuRow::on);
        r.RegisterMember("sep", &PMenuRow::sep);
        r.RegisterMember("sub", &PMenuRow::sub);
        r.RegisterMember("bad", &PMenuRow::bad);
        r.RegisterMember("check", &PMenuRow::check);
        r.RegisterMember("checked", &PMenuRow::checked);
        r.RegisterMember("note", &PMenuRow::note);
        r.RegisterMember("open", &PMenuRow::open);
    }
    m.RegisterArray<std::vector<PMenuRow>>();
    if (auto p = m.RegisterStruct<PPermRow>())
    {
        p.RegisterMember("label", &PPermRow::label);
        p.RegisterMember("on", &PPermRow::on);
    }
    m.RegisterArray<std::vector<PPermRow>>();
    LabPerson& x = gPerson;
    m.Bind("cardOn", &x.cardOn); m.Bind("menuOn", &x.menuOn); m.Bind("subOn", &x.subOn); m.Bind("hidden", &x.hidden);
    m.Bind("hasMore", &x.hasMore); m.Bind("picOn", &x.picOn); m.Bind("friendMark", &x.friendMark); m.Bind("perms", &x.perms);
    m.Bind("dot", &x.dot); m.Bind("name", &x.name); m.Bind("cap", &x.cap); m.Bind("initials", &x.initials); m.Bind("pic", &x.pic);
    m.Bind("wide", &x.wide); m.Bind("wideOn", &x.wideOn); m.Bind("moreTip", &x.moreTip); m.Bind("friendTip", &x.friendTip); m.Bind("friendship", &x.friendship);
    m.Bind("allow", &x.allow); m.Bind("face", &x.face); m.Bind("items", &x.items); m.Bind("subItems", &x.subItems);
    m.Bind("permRows", &x.permRows);
    for (const char* e : { "act", "widen", "nameClick", "perm", "permDouble", "more", "pick", "point", "subPick" })
        m.BindEventCallback(e, [](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {});
    x.handle = m.GetModelHandle();
}

// Board 8's Pip Larkspur (not a friend) and board 9's Wren Halloway (a friend, online): the rows as
// slperson gives them (llnewuipersoncard.h), the labels as strings.xml has them.
void labPersonSample(bool friendOf)
{
    LabPerson& x = gPerson;
    const Rml::DataModelHandle handle = x.handle;
    x                                 = LabPerson();
    x.handle                          = handle;
    x.name       = friendOf ? "Wren Halloway" : "Pip Larkspur";
    x.initials   = friendOf ? "WH" : "PL";
    x.cap        = friendOf ? "wren.halloway \xc2\xb7 3 m away" : "pip.larkspur \xc2\xb7 8 m away";
    x.friendMark = friendOf;
    x.dot        = friendOf ? 1 : 0;
    x.cardOn     = true;
    x.face       = { { "Message", true, true }, { "Profile" }, { "Offer teleport" }, { "Pay" } };
    x.wide       = friendOf ? "" : "Add friend";
    x.perms      = friendOf;
    x.permRows   = { { "Can see when I'm online", true }, { "Can find me on the map", true }, { "Can edit my objects", false } };
    x.allow      = "They let you see them online and on the map";
}

// #703 Profile (board 9b): the controller's own model (llnewuiprofileview.h), filled from a sample through
// the page's rules (llnewuiprofilepage.h), as llnewuiprofile.cpp fills it.
struct LabProfile
{
    slprofile::View      v;
    std::string          title = "Profile", wstatus;
    bool                 active = true;
    Rml::DataModelHandle handle;
};
LabProfile gProfile;

void bindProfileModel(Rml::Context* context)
{
    auto m = context->CreateDataModel("profile");
    if (!m)
        return;
    m.Bind("title", &gProfile.title); m.Bind("wstatus", &gProfile.wstatus);
    m.Bind("active", &gProfile.active);
    slprofile::bind(m, gProfile.v, [](const std::string&, int, Rml::Event&) {});
    gProfile.handle = m.GetModelHandle();
}

// Wren Halloway's page (theirs: a friend who lets you find them) or Moss Tinker's (yours).
void labProfileSample(bool own, bool preview)
{
    slprofile::View& v = gProfile.v;
    v = slprofile::View();
    for (slprofile::Tab t : slprofile::tabs(own))
        v.tabs.push_back(slprofile::tabLabel(t));
    for (const char* w : slprofile::kWantLabels)
        v.wantChips.push_back({ w, false });
    for (const char* w : slprofile::kSkillLabels)
        v.skillChips.push_back({ w, false });
    v.loading = false;
    v.page    = int(slprofile::page(own, preview));
    slprofile::Facts f;
    f.self = own; f.preview = preview; f.friendOf = !own; f.findsThem = true;
    f.canMessage = f.canOfferTeleport = f.canPay = f.canMap = f.canBlock = f.canFriend = true;
    for (const slprofile::Item& i : slprofile::face(f))
        v.face.push_back({ slprofile::actLabel(i.act), i.on, i.accent });
    v.hasMore = !slprofile::more(f).empty();
    v.perms   = slprofile::friendship(f); // a friend's Friendship switches (Wren lets you see her online and find her)
    if (v.perms)
    {
        v.permRows = { { "Can see when I'm online", true }, { "Can find me on the map", true }, { "Can edit my objects", false } };
        v.allow    = "They let you see them online and on the map";
    }
    const slprofile::Date now{ 2026, 11, 24 };
    if (!own)
    {
        v.name = "Wren Halloway"; v.user = "wren.halloway"; v.initials = "WH"; v.friendMark = true; v.dot = 1;
        v.born = slprofile::bornLine({ 2009, 3, 14 }, now, false);
        v.partner = "Juniper Vale"; v.partnerFriend = true; v.partnerId = "1";
        v.bio = "Builder of small lofts and lantern paths. Usually around Starfall Isle in the evenings, so say hi if you see me.\n"
                "I take commissions for cosy interiors. Message me rather than sending a notecard; notecards get lost.";
        for (const std::string& c : slprofile::interestChips(0x3, "Photography", 0x8, ""))
            v.chips.push_back({ c, false });
        v.languages = "English, Dutch";
        v.groups = { { "Starfall Isle Residents", "1", "SI" }, { "Lantern Walkers", "2", "LW" }, { "Moss Guild", "3", "MG" }, { "Builders' Bench", "4", "BB" } };
        v.aboutGroups.assign(v.groups.begin(), v.groups.begin() + slprofile::kAboutGroups);
        v.showAll = slprofile::showAllGroups(v.groups.size());
        for (const slprofile::CopyRow& r : slprofile::copyRows("8b2e41aa-1234-4c5d-9e0f-00000000d317", "wren.halloway", "Wren Halloway",
                                                               "https://my.secondlife.com/wren.halloway"))
            v.popRows.push_back({ r.label, r.shows, r.on, false, false });
        v.popOn = true; v.popKind = 1;
    }
    else
    {
        v.name = "Moss Tinker"; v.user = "moss.tinker"; v.initials = "MT";
        v.born = slprofile::bornLine({ 2012, 6, 2 }, now, false);
        slprofile::Values saved;
        saved.about = "Sculptor of small things.";
        saved.showInSearch = true; saved.wantMask = 0x1; saved.languages = "English";
        slprofile::Values edited = saved;
        edited.about = "Sculptor of small things. Ask me about the garden";
        v.eAbout = edited.about; v.eLanguages = edited.languages; v.showInSearch = edited.showInSearch; v.interestsOn = true;
        v.wantChips[0].on = true;
        const std::vector<slprofile::Field> c = slprofile::changed(saved, edited);
        v.footOn = slprofile::footerShown(c, slprofile::page(true, preview)); v.footText = slprofile::footerText(c);
        v.bio = edited.about;
        v.chips = { { "Build", false } };
        v.languages = edited.languages;
        v.bioEmpty = "You have not written about yourself.";
    }
    if (gProfile.handle)
        gProfile.handle.DirtyAllVariables();
}

// The popover under the element `id` (as llnewuiprofile.cpp's openPop places it).
void labProfilePop(Rml::Context* c, Rml::ElementDocument* d, const char* id, float width)
{
    c->Update();
    Rml::Element* body = d->GetElementById("prbody");
    Rml::Element* at   = d->GetElementById(id);
    if (!body || !at)
        return;
    const float r = c->GetDensityIndependentPixelRatio();
    float x = (at->GetAbsoluteLeft() - body->GetAbsoluteLeft()) / r;
    x = std::max(4.f, std::min(x, body->GetClientWidth() / r - width - 4.f));
    gProfile.v.popX = x;
    gProfile.v.popY = (at->GetAbsoluteTop() - body->GetAbsoluteTop() + at->GetOffsetHeight()) / r + 4.f;
    gProfile.handle.DirtyAllVariables();
}

// #703 The world menu (decision 14, board 14): the model llnewuiworldmenu.cpp binds; its levels built by
// slworld (llnewuiworldrows.h) from sample classic entries, the person rows in strings.xml's words.
struct LabWRow
{
    std::string label, tip;
    int         li = 0, ri = 0;
    bool        note = false;
    bool        on = true, sep = false, sub = false, bad = false, checked = false, open = false;
};
struct LabWLevel
{
    std::vector<LabWRow> rows;
    std::string          left = "0dp", top = "0dp", z = "1", title, caption;
    bool                 cap = false, marks = false;
};
struct LabWorld
{
    std::vector<LabWLevel> levels;
    Rml::DataModelHandle   handle;
};
LabWorld gWorld;

void bindWorldModel(Rml::Context* context)
{
    auto m = context->CreateDataModel("worldmenu");
    if (!m)
        return;
    if (auto r = m.RegisterStruct<LabWRow>())
    {
        r.RegisterMember("label", &LabWRow::label);
        r.RegisterMember("tip", &LabWRow::tip);
        r.RegisterMember("li", &LabWRow::li);
        r.RegisterMember("ri", &LabWRow::ri);
        r.RegisterMember("note", &LabWRow::note);
        r.RegisterMember("on", &LabWRow::on);
        r.RegisterMember("sep", &LabWRow::sep);
        r.RegisterMember("sub", &LabWRow::sub);
        r.RegisterMember("bad", &LabWRow::bad);
        r.RegisterMember("checked", &LabWRow::checked);
        r.RegisterMember("open", &LabWRow::open);
    }
    m.RegisterArray<std::vector<LabWRow>>();
    if (auto l = m.RegisterStruct<LabWLevel>())
    {
        l.RegisterMember("rows", &LabWLevel::rows);
        l.RegisterMember("left", &LabWLevel::left);
        l.RegisterMember("top", &LabWLevel::top);
        l.RegisterMember("z", &LabWLevel::z);
        l.RegisterMember("title", &LabWLevel::title);
        l.RegisterMember("caption", &LabWLevel::caption);
        l.RegisterMember("cap", &LabWLevel::cap);
        l.RegisterMember("marks", &LabWLevel::marks);
    }
    m.RegisterArray<std::vector<LabWLevel>>();
    m.Bind("levels", &gWorld.levels);
    for (const char* e : { "pick", "point" })
        m.BindEventCallback(e, [](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {});
    gWorld.handle = m.GetModelHandle();
}

std::string labPersonWord(slperson::Act a)
{
    switch (a)
    {
        case slperson::Act::Message: return "Message";
        case slperson::Act::Profile: return "Profile";
        case slperson::Act::AddFriend: return "Add friend";
        case slperson::Act::OfferTeleport: return "Offer teleport";
        case slperson::Act::Pay: return "Pay";
        case slperson::Act::RequestTeleport: return "Request teleport";
        case slperson::Act::FindOnMap: return "Find on the map";
        case slperson::Act::Call: return "Call";
        case slperson::Act::Share: return "Share an item";
        case slperson::Act::InviteToGroup: return "Invite to a group";
        case slperson::Act::ZoomIn: return "Look at";
        case slperson::Act::ChatHistory: return "Chat history";
        case slperson::Act::RemoveFriend: return "Remove friend";
        case slperson::Act::Block: return "Block";
        case slperson::Act::Unblock: return "Unblock";
        case slperson::Act::Report: return "Report";
        case slperson::Act::Permissions: return "Permissions";
        case slperson::Act::PermOnline: return "Can see when I'm online";
        case slperson::Act::PermMap: return "Can find me on the map";
        case slperson::Act::PermEdit: return "Can edit my objects";
        case slperson::Act::PermNote: return "They let you see them online and on the map";
        default: return "?";
    }
}

slworld::Entry labEntry(const std::string& path, bool enabled = true, bool visible = true)
{
    slworld::Entry e;
    e.path    = path;
    e.label   = slworld::detail::leaf(path);
    e.enabled = enabled;
    e.visible = visible;
    return e;
}

// One level at (left, top) dp: `rows`, the first line `title` · `caption` when `title` is set.
void labWorldLevel(const std::vector<slworld::Row>& rows, int left, int top, const std::string& title, const std::string& caption,
                   int openRow = -1)
{
    LabWLevel lv;
    lv.left    = std::to_string(left) + "dp";
    lv.top     = std::to_string(top) + "dp";
    lv.cap     = !title.empty();
    lv.title   = title;
    lv.caption = caption;
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const slworld::Row& r = rows[i];
        LabWRow             w;
        w.label   = r.type == slworld::RowType::Person ? labPersonWord(r.act) : r.label;
        w.tip     = r.on ? std::string() : r.reason;
        w.on      = r.on;
        w.sep     = r.lineAbove;
        w.sub     = r.type == slworld::RowType::Sub;
        w.bad     = r.bad;
        w.checked = r.check && r.checked;
        w.note    = r.note;
        w.open    = int(i) == openRow;
        lv.marks  = lv.marks || r.check;
        lv.rows.push_back(w);
    }
    gWorld.levels.push_back(lv);
}

const slworld::Row* labSub(const std::vector<slworld::Row>& rows, const std::string& label, int* at = nullptr)
{
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].type == slworld::RowType::Sub && rows[i].label == label)
        {
            if (at)
                *at = int(i);
            return &rows[i];
        }
    return nullptr;
}

// Board 14's eight menus at the board's places (dp in 1280 x 720), built by slworld from the classic entries.
void labWorldMenus()
{
    gWorld.levels.clear();
    using E = slworld::Entry;
    // 1 another person (you manage the parcel: Freeze, Eject); voice off: Call greyed
    std::vector<E> av = { labEntry("Profile..."), labEntry("Add Friend"), labEntry("Send IM..."), labEntry("Call"), labEntry("Invite..."),
                          labEntry("add_to_contact_set", true, false), labEntry("Appearance/RenderNormally"), labEntry("Appearance/Refresh Textures"),
                          labEntry("Utilities/copy_full_name"), labEntry("Utilities/Copy ID"), labEntry("Avatar Manage/Avatar Mute"),
                          labEntry("Avatar Manage/abuse"), labEntry("Avatar Manage/Freeze..."), labEntry("Avatar Manage/Eject..."),
                          labEntry("Avatar Manage/Mute Particle", false, false), labEntry("Zoom In"), labEntry("Teleport To"), labEntry("Pay...") };
    slperson::Facts f;
    f.canMessage = f.canOfferTeleport = f.canPay = f.canMap = f.canShare = f.canBlock = f.canZoom = true;
    const std::vector<slworld::Row> person = slworld::menu(slworld::Kind::Person, av, &f);
    int moreAt = -1;
    labWorldLevel(person, 20, 62, "Pip Larkspur", "", -1);
    if (const slworld::Row* more = labSub(person, "More", &moreAt))
    {
        std::vector<slworld::Row> rows = more->sub;
        for (slworld::Row& r : rows)
            if (r.type == slworld::RowType::Person && r.act == slperson::Act::Call)
                r.reason = "Voice chat is off in Settings";
        labWorldLevel(rows, 20, 356, "", "");
    }
    // 2 someone's object (you manage the parcel: Return)
    std::vector<E> ob = { labEntry("Object Touch"), labEntry("Edit...", false), labEntry("Build", false), labEntry("Tools/RefreshTextures"),
                          labEntry("Tools/Mono", false), labEntry("Open", false), labEntry("Object Sit"), labEntry("Object Stand Up", true, false),
                          labEntry("Object Profile"), labEntry("Object Inspect"), labEntry("Zoom In"), labEntry("Put On/Wear", false),
                          labEntry("Remove/Report Abuse..."), labEntry("Remove/Object Mute"), labEntry("Remove/Object Unmute", true, false),
                          labEntry("Remove/Object Session Derender"), labEntry("Remove/Object Permanent Derender"),
                          labEntry("Remove/Object Sound Explorer"), labEntry("Remove/Return..."), labEntry("Pie Object Take", false),
                          labEntry("Take Copy", false), labEntry("Pay..."), labEntry("Buy...", false), labEntry("Delete", false), labEntry("Copy ID") };
    for (const char* branch : { "Tools", "Put On", "Remove" })
    {
        E b      = labEntry(branch);
        b.branch = true;
        ob.insert(ob.begin(), b); // (where in the list a submenu's own entry stands does not change its rows)
    }
    const std::vector<slworld::Row> object = slworld::menu(slworld::Kind::Object, ob);
    labWorldLevel(object, 335, 62, "Lantern Vendor", slworld::possessive("Hollis Marsh"));
    if (const slworld::Row* more = labSub(object, "More"))
        labWorldLevel(more->sub, 335, 356, "", "");
    // 3 yourself (sitting; the parcel forbids flying: Fly greyed)
    std::vector<E> self = { labEntry("Profile..."), labEntry("Friends..."), labEntry("Groups..."), labEntry("NowWearing"), labEntry("Chenge Outfit"),
                            labEntry("Hover Height"), labEntry("Edit Shape"), labEntry("Edit Outfit"), labEntry("Take Off >/Detach All"),
                            labEntry("Sit stand"), labEntry("Fly land", false), labEntry("Stop Animating My Avatar"),
                            labEntry("Refresh Textures") };
    self[9].labelNow  = "Stand up";
    self[10].reason   = "Tower Loft does not allow flying";
    E takeOff         = labEntry("Take Off >");
    takeOff.branch    = true;
    takeOff.label     = "Take off";
    self.insert(self.begin() + 8, takeOff);
    labWorldLevel(slworld::menu(slworld::Kind::Self, self), 650, 62, "You", "");
    // something you wear: its rows, then You ›
    std::vector<E> worn = { labEntry("Edit..."), labEntry("Detach"), labEntry("Attachment Object Touch", false), labEntry("Show original"),
                            labEntry("Object Profile"), labEntry("Object Inspect"), labEntry("Copy Object ID") };
    for (const E& e : self)
        worn.push_back(e);
    worn.push_back(labEntry("Drop"));
    labWorldLevel(slworld::menu(slworld::Kind::OwnAttachment, worn), 650, 356, "Lantern Hat", "head");
    // 4 land: Tower Loft (only the owner's group builds); Mossbank Meadow (for sale, you may build)
    std::vector<E> land = { labEntry("Place Information..."), labEntry("Sit Here"), labEntry("Land Buy", false), labEntry("Land Buy Pass", false),
                            labEntry("Create", false), labEntry("Edit Terrain", false), labEntry("Mute Particle", false), labEntry("@Go Here") };
    land[4].reason = "Only the owner\xE2\x80\x99s group may build here";
    labWorldLevel(slworld::menu(slworld::Kind::Land, land), 965, 62, "Tower Loft", "");
    land[2].enabled  = true;
    land[2].labelNow = "Buy this land (L$4,500)...";
    land[4].enabled = land[5].enabled = true;
    labWorldLevel(slworld::menu(slworld::Kind::Land, land), 965, 356, "Mossbank Meadow", "");
    gWorld.handle.DirtyAllVariables();
}

// A friend's Permissions › (owner, 2026-11-29): the person menu with it open (slperson), and the world menu's.
std::vector<PMenuRow> labPersonRows(const std::vector<slperson::Item>& items, slperson::Act open)
{
    std::vector<PMenuRow> out;
    for (const slperson::Item& i : items)
    {
        PMenuRow r{ labPersonWord(i.act), i.on, i.groupStart, i.act == slperson::Act::More || i.act == slperson::Act::Permissions, i.bad };
        if (i.act == slperson::Act::More)
            r.label = "More";
        if (i.act == slperson::Act::CopyLine)
            r.label = "Copy this line";
        r.check   = i.check;
        r.checked = i.checked;
        r.note    = i.note;
        r.open    = r.sub && i.act == open;
        out.push_back(r);
    }
    return out;
}

slperson::Facts labFriendFacts()
{
    slperson::Facts f;
    f.friendOf   = true;
    f.canMessage = f.canOfferTeleport = f.canPay = f.canMap = f.canShare = f.canBlock = f.canZoom = f.canCall = true;
    f.grantOnline = f.grantMap = true; // (Wren may see you online and find you; not edit your objects)
    return f;
}

void labWorldPerms()
{
    gWorld.levels.clear();
    std::vector<slworld::Entry> av = { labEntry("Profile..."), labEntry("Add Friend", false, false), labEntry("Send IM..."), labEntry("Call"),
                                       labEntry("Invite..."), labEntry("Appearance/RenderNormally"), labEntry("Utilities/Copy ID"),
                                       labEntry("Avatar Manage/Avatar Mute"), labEntry("Avatar Manage/abuse"), labEntry("Zoom In"),
                                       labEntry("Teleport To"), labEntry("Pay...") };
    const slperson::Facts           f    = labFriendFacts();
    const std::vector<slworld::Row> rows = slworld::menu(slworld::Kind::Person, av, &f);
    int                             at   = -1;
    const slworld::Row*             perm = labSub(rows, "Permissions", &at);
    labWorldLevel(rows, 20, 62, "Wren Halloway", "", at);
    if (perm)
        labWorldLevel(perm->sub, 20 + int(slworld::kMenuW) + 2, 62 + int(slworld::rowTop(rows, size_t(at), true) - slperson::kMenuPadDp), "", "");
    gWorld.handle.DirtyAllVariables();
}

void placeIn(Rml::ElementDocument* d, const char* id, int left, int top)
{
    if (Rml::Element* e = d->GetElementById(id))
    {
        e->SetProperty("left", std::to_string(left) + "dp");
        e->SetProperty("top", std::to_string(top) + "dp");
    }
}
} // namespace

std::vector<LabScene> labNewUIScenes(Rml::Context* context)
{
    bindModels(context);
    bindPersonModel(context); // #703 task 20
    bindProfileModel(context); // #703 Profile (board 9b)
    bindStreamModel(context); // #703 the stream
    bindWorldModel(context); // #703 the world menu (decision 14)
    std::vector<LabScene> scenes;
    for (const bool light : { false, true })
    {
        const size_t firstScene = scenes.size();
        const std::string theme = light ? "light" : "dark";
        const std::string world = light ? "light" : "dark";
        // Actual kit primitives, not substitute font glyphs in an external mockup.
        // Together with newui_icon_sheet.py this covers both procedural and skin icons.
        std::string iconDocument = R"(<rml><head><style>
body { background-color: $solid; padding: 24dp; }
#iconSamples { display: flex; flex-direction: row; flex-wrap: wrap; gap: 12dp; }
.iconSample { width: 180dp; height: 76dp; padding: 12dp; border: 1dp $border; }
.iconSample .caption { margin-top: 20dp; }
.iconSample .ic { transform: scale(2); transform-origin: 0 0; }
.mouseSamples { display: flex; flex-direction: row; height: 17dp; }
.mouseSamples .ic { margin-right: 18dp; }
.symbolSamples { display: flex; flex-direction: row; height: 16dp; }
.symbolSlot { width: 48dp; height: 16dp; }
.symbolGlyph { transform: scale(2); transform-origin: 0 0; }
</style></head><body><div class="title">Native UI kit icons</div><div id="iconSamples">)";
        for (const auto& [name, label] : {
            std::pair{"x", "Close"}, {"dl", "Download"}, {"box", "Inventory item"},
            {"person", "Person"}, {"mail", "Message"}, {"win", "Window"},
            {"dock", "Dock window"}, {"mouse", "Mouse help"}, {"shut", "Shutter"},
            {"sl", "Adjustment sliders"}, {"more", "More actions"}, {"find", "Search"},
            {"min", "Minimise"}})
        {
            if (std::string(name) == "mouse")
                iconDocument += R"(<div class="iconSample"><div class="mouseSamples"><ic name="mouse" class="left"/><ic name="mouse" class="right"/><ic name="mouse" class="wheel"/><ic name="mouse" class="middle"/></div><div class="caption">Mouse: left / right / wheel / middle</div></div>)";
            else iconDocument += std::string("<div class=\"iconSample\"><ic name=\"") + name +
                "\"/><div class=\"caption\">" + label + "</div></div>";
        }
        iconDocument += R"(<div class="iconSample"><div class="symbolSamples"><div class="symbolSlot"><div class="symbolGlyph"><div class="ckb"><div class="t"></div></div></div></div><div class="symbolSlot"><div class="symbolGlyph"><div class="ckb on"><div class="t"></div></div></div></div></div><div class="caption">Menu toggle off / on</div></div>
<div class="iconSample"><div class="symbolSamples"><div class="symbolSlot"><div class="symbolGlyph"><span class="chev right"></span></div></div><div class="symbolSlot"><div class="symbolGlyph"><span class="chev left"></span></div></div></div><div class="caption">Submenu / back</div></div>
<div class="iconSample"><div class="symbolSamples"><div class="symbolSlot"><div class="symbolGlyph"><span class="chev down"></span></div></div><div class="symbolSlot"><div class="symbolGlyph"><span class="chev"></span></div></div></div><div class="caption">Expand / collapse</div></div>)";
        iconDocument += R"(<div class="iconSample"><div class="symbolSamples"><div class="symbolSlot"><div class="symbolGlyph"><div class="rreset shown"><div class="ring"></div><div class="tip"></div></div></div></div></div><div class="caption">Reset to default</div></div>)";
        iconDocument += "</div></body></rml>";
        scenes.push_back({"newui-icon-kit-" + theme, world, {themedDoc(iconDocument.c_str(), light)},
                          [](Rml::Context*, const std::vector<Rml::ElementDocument*>&) { resetState(); }});
        // The top bar as boards 1 and 13 draw it: three pills in Fit to content (the left pill, the
        // command field on the centre line, the status area), and with the upload list open.
        for (const bool upload : { false, true })
            scenes.push_back({ std::string(upload ? "newui-topbar-upload-" : "newui-topbar-") + theme, world,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIStatusDocs::kStatusRml, light) },
                               [upload](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   labStatusBoard1();
                                   dirtyAll();
                                   labPlaceTopBar(c, d, 4.f);
                                   labTopBarUploadList(c, d, upload);
                               } });
        // The upload list with a classic separator (a line after Animation: the classic menu has none
        // today; the line's look when one is added).
        scenes.push_back({ std::string("newui-topbar-uploadline-") + theme, world,
                           { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIStatusDocs::kStatusRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               labStatusBoard1();
                               dirtyAll();
                               labPlaceTopBar(c, d, 4.f);
                               labTopBarUploadList(c, d, true, 2);
                           } });
        // task 22: the place field (board 1c): clicked (the name selected, favourites and three recent),
        // typed "moss" (one ranked list), a SLURL pasted (one row)
        for (const int step : { 0, 1, 2 })
            scenes.push_back({ std::string("newui-place-") + (step == 0 ? "clicked-" : step == 1 ? "typed-" : "slurl-") + theme, world,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIStatusDocs::kStatusRml, light) },
                               [step](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   labStatusBoard1();
                                   dirtyAll();
                                   labPlaceTopBar(c, d, 4.f);
                                   labPlaceField(c, d, step);
                               } });
        for (const char* w : { "dark", "light" })
        {
            const std::string ww = w;
            scenes.push_back({ "newui-main-" + theme + "-on-" + ww, ww,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                               [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   dirtyAll();
                                   place(c, d);
                                   // Regression: the open upload list (an overflowing one: 32 rows)
                                   // must not move the top bar's left pill (final A-M1: its lit Upload pin
                                   // keeps its weight, so the pill keeps its width too).
                                   for (int pass = 0; pass < 3; ++pass) c->Update();
                                   auto* bar = d.front()->GetElementById("left");
                                   const auto offset = bar->GetAbsoluteOffset(Rml::BoxArea::Border);
                                   gModel.navOpen = true; gModel.navMode = 3;
                                   gModel.navLabels.assign(32, "Synthetic upload row");
                                   gModel.navEnabled.assign(32, 1);
                                   gModel.navLine.assign(32, 0);
                                   dirtyAll();
                                   for (int pass = 0; pass < 3; ++pass) c->Update();
                                   const auto opened = bar->GetAbsoluteOffset(Rml::BoxArea::Border);
                                   if (std::abs(opened.x-offset.x) > .5f || std::abs(opened.y-offset.y) > .5f)
                                       throw std::runtime_error("the open upload list moved the top bar");
                                   gModel.navOpen = false; dirtyAll();
                               } });
            scenes.push_back({ "newui-palette-" + theme + "-on-" + ww, ww,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light),
                                 themedDoc(LLNewUIDocs::kPaletteRml, light) },
                               [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   gModel.open     = false;
                                   // Board 4: "build" (the same rows, the surface's own rules for the paths and the letters).
                                   const std::string sep = slcmd::kSep;
                                   gModel.query    = "build";
                                   auto row = [&](const char* kind, const char* label, const std::string& path, const char* key, bool canPin, bool toggle, bool on)
                                   {
                                       Row r;
                                       r.kind = kind; r.label = label; r.path = path; r.shortcut = key; r.canPin = canPin; r.toggle = toggle; r.on = on;
                                       r.pin = canPin ? "Pin" : ""; r.parts = slcmd::highlight(label, gModel.query);
                                       return r;
                                   };
                                   gModel.rows = { row("Window", "Build", "Menu" + sep + "Build" + sep + "Build", "Ctrl B", true, false, false),
                                                   row("Menu", "Edit Linked Parts", "Menu" + sep + "Build", "Ctrl Shift E", true, false, false),
                                                   row("Menu", "Local Assets...", "Menu" + sep + "Build", "", true, false, false),
                                                   row("Menu", "Area Search", "Menu" + sep + "Build", "", true, false, false),
                                                   row("Setting", "Show the build grid", "Menu" + sep + "Settings" + sep + "Building and uploads", "", false, true, true),
                                                   row("Setting", "Select only my objects", "Menu" + sep + "Settings" + sep + "Building and uploads", "", false, true, false),
                                                   row("Landmark", "Mossgate Build Club", "Landmarks" + sep + "Travel", "", false, false, false),
                                                   row("Search", "Search Second Life for \xe2\x80\x9c" "build\xe2\x80\x9d", "", "", false, false, false),
                                                   row("Search", "Search my inventory for \xe2\x80\x9c" "build\xe2\x80\x9d", "", "", false, false, false) };
                                   gModel.rows[6].parts = slcmd::highlight(gModel.rows[6].label, gModel.query);
                                   gModel.rows[7].parts = { { gModel.rows[7].label, false } };
                                   gModel.rows[8].parts = { { gModel.rows[8].label, false } };
                                   gModel.selected = 0;
                                   dirtyAll();
                                   place(c, d);
                               } });
        }
        // In-game round 2: the bottom bar's "+ Add" opens the surface in its pin mode: the field says
        // which bar, Enter adds, what is pinned already reads "Pinned" and greyed.
        scenes.push_back({ "newui-palette-addmode-dark", "dark",
                           { themedDoc(LLNewUIDocs::kBarRml, false), themedDoc(LLNewUIDocs::kToolsRml, false),
                             themedDoc(LLNewUIDocs::kPaletteRml, false) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open      = false;
                               gModel.query     = "";
                               gModel.prompt    = slcmd::addPrompt(2);
                               gModel.enterWord = "add";
                               const std::string sep = slcmd::kSep;
                               auto row = [&](const char* kind, const char* label, const std::string& path, bool pinned)
                               {
                                   Row r;
                                   r.kind = kind; r.label = label; r.path = path; r.canPin = true;
                                   r.pin = pinned ? "Pinned" : "Pin"; r.off = slcmd::choose(true, true, pinned) == slcmd::Choose::Nothing;
                                   r.parts = { { label, false } };
                                   return r;
                               };
                               gModel.rows = { row("Window", "Inventory", "Menu" + sep + "Me" + sep + "Inventory", true),
                                               row("Window", "Map", "Menu" + sep + "World" + sep + "World Map", false),
                                               row("Window", "Build", "Menu" + sep + "Build" + sep + "Build", false),
                                               row("Window", "Snapshot", "Menu" + sep + "World" + sep + "Snapshot", true) };
                               gModel.selected = 1;
                               dirtyAll();
                               place(c, d);
                           } });
        // Stand up / Stop flying (decision 5, board 1): sitting, above the folded tab; flying, riding
        // on the open grid; sitting under RLVa's refusal, greyed.
        for (const char* w : { "dark", "light" })
        {
            const std::string ww = w;
            scenes.push_back({ "newui-stand-" + theme + "-folded-on-" + ww, ww,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                               [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   gModel.open      = false;
                                   gModel.standText = "Stand up";
                                   dirtyAll();
                                   place(c, d);
                                   placeStand(c, d);
                               } });
        }
        scenes.push_back({ "newui-stand-" + theme + "-out", world,
                           { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.standText = "Stop flying";
                               dirtyAll();
                               place(c, d);
                               placeStand(c, d);
                           } });
        scenes.push_back({ "newui-stand-" + theme + "-refused", world,
                           { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open      = false;
                               gModel.standText = "Stand up";
                               gModel.standOff  = true;
                               gModel.standTip  = "An object you are wearing does not let you stand up (RLVa)";
                               dirtyAll();
                               place(c, d);
                               placeStand(c, d);
                           } });
        // The bottom pin bar (decision 2; boards 1, 1b, 5b): folded to its tab, peeking beside it, kept
        // open with the grip under the pointer, the first-login hint, Auto-hide bars off.
        scenes.push_back({ "newui-pinbar-folded-" + theme, world, { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open = false;
                               dirtyAll();
                               place(c, d);
                               placeStand(c, d);
                           } });
        scenes.push_back({ "newui-pinbar-peek-" + theme, world, { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.tabAuto = false;
                               gModel.tab = gModel.peek = true;
                               dirtyAll();
                               place(c, d);
                               placeStand(c, d);
                           } });
        scenes.push_back({ "newui-pinbar-kept-" + theme, world, { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.grip = true;
                               gModel.tools[3].on = false;
                               dirtyAll();
                               place(c, d);
                               placeStand(c, d);
                           } });
        scenes.push_back({ "newui-pinbar-hint-" + theme, world, { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open = false;
                               gModel.pinHint = true;
                               dirtyAll();
                               place(c, d);
                               placeStand(c, d);
                           } });
        scenes.push_back({ "newui-pinbar-autohide-off-" + theme, world, { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.tabAuto = false; // no tab, no grip: the bar always out
                               dirtyAll();
                               place(c, d);
                               placeStand(c, d);
                           } });
        // Auto-hide off, the pointer on the bars: the Add slots drawn in their kept places (nothing moves).
        scenes.push_back({ "newui-pinbar-autohide-off-pointed-" + theme, world, { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.tabAuto = false;
                               gModel.bottomAdd = true;
                               dirtyAll();
                               place(c, d);
                               placeStand(c, d);
                           } });
        // The tip, the held (running) and the greyed states.
        // The pin model on every edge (task 10; decision 2, boards 1b and 5): board 1b (the top bar Full
        // width, the left bar Fit to content with a pin's menu and its Bar style submenu, the bottom bar
        // No background), board 5's side bar with its Add slot and a folded right bar, the three styles
        // on every bar, and a side bar's "more".
        const auto docs4 = [light](bool menu = false)
        {
            std::vector<std::string> docs = { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIStatusDocs::kStatusRml, light),
                                              themedDoc(LLNewUIDocs::kToolsRml, light) };
            if (menu)
                docs.push_back(themedDoc(LLNewUIStatusDocs::kStatusMenuRml, light));
            return docs;
        };
        scenes.push_back({ "newui-pins-1b-" + theme, world, docs4(true),
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               labStatusBoard1();
                               gModel.tools[1].on = false;
                               gModel.bottomStyle = 2;
                               gModel.standText   = "Stand up";
                               gModel.lb.pins  = labSidePins(0, { { "NewUI_Outfits_Icon", "Outfits" }, { "NewUI_Gestures_Icon", "Gestures" },
                                                                  { "NewUI_Landmarks_Icon", "Landmarks" } });
                               gModel.lb.pins[1].on = true;
                               gModel.lb.bar = true;
                               auto tick = [](const char* label, bool on = false, bool branch = false)
                               {
                                   MenuItemSample r{ label };
                                   r.tick = true;
                                   r.on = on;
                                   r.branch = branch;
                                   return r;
                               };
                               MenuItemSample line;
                               line.sep = true;
                               const std::vector<MenuItemSample> rows = { tick("Move this pin to", false, true), tick("Open panel on pointing"),
                                                                          tick("Move this bar to", false, true), tick("Show names on this bar"),
                                                                          tick("Bar style", false, true), tick("Keep this bar open", true), line,
                                                                          tick("Unpin") };
                               MenuItemSample fl[] = { tick("Full width"), tick("Fit to content", true), tick("No background"), line,
                                                       tick("Apply to all bars") };
                               dirtyAll();
                               labTopStyle(c, d, 1);
                               placeStand(c, d);
                               placeSides(c, d, 28.f);
                               labPinMenu(c, d, 56, 310, rows, 4, std::vector<MenuItemSample>(std::begin(fl), std::end(fl)));
                           } });
        scenes.push_back({ "newui-pins-5-" + theme, world, docs4(),
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               labStatusBoard1();
                               gModel.tools[1].on = false;
                               gModel.tools.pop_back(); // Snapshot moved to the left bar
                               gModel.lb.pins = labSidePins(0, { { "NewUI_Outfits_Icon", "Outfits" }, { "NewUI_Gestures_Icon", "Gestures" },
                                                                 { "NewUI_Landmarks_Icon", "Landmarks" }, { "NewUI_AreaSearch_Icon", "Area search" },
                                                                 { "NewUI_MiniMap_Icon", "Mini-map" }, { "NewUI_Camera_Icon", "Snapshot" },
                                                                 { "NewUI_Object_Icon", "Build" } });
                               gModel.lb.bar = gModel.lb.add = true; // the pointer on it: the Add slot
                               gModel.rb.pins = labSidePins(2, { { "NewUI_Map_Icon", "Map" } });
                               gModel.rb.tab  = true; // folded
                               dirtyAll();
                               labTopStyle(c, d, 0);
                               placeStand(c, d);
                               placeSides(c, d, 32.f);
                           } });
        for (int style : { 0, 1, 2 })
            scenes.push_back({ std::string("newui-pins-style-") + (style == 0 ? "fit-" : style == 1 ? "full-" : "none-") + theme, world, docs4(),
                               [style](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   labStatusBoard1();
                                   gModel.tools[1].on = false;
                                   gModel.bottomStyle = style;
                                   gModel.bottomAdd   = style == 0; // the pointer on the bottom bar
                                   gModel.lb.pins = labSidePins(0, { { "NewUI_Outfits_Icon", "Outfits" }, { "NewUI_Gestures_Icon", "Gestures" },
                                                                     { "NewUI_Landmarks_Icon", "Landmarks" } });
                                   gModel.lb.bar   = true;
                                   gModel.lb.style = style;
                                   gModel.rb.pins  = labSidePins(2, { { "NewUI_Map_Icon", "Map" }, { "NewUI_MiniMap_Icon", "Mini-map" } });
                                   gModel.rb.bar   = true;
                                   gModel.rb.style = style;
                                   gModel.rb.names = style == 2; // a side bar with its names switch on
                                   gModel.rb.grip  = style == 0;
                                   dirtyAll();
                                   labTopStyle(c, d, style);
                                   placeStand(c, d);
                                   placeSides(c, d, style == 1 ? 28.f : 32.f);
                               } });
        // Open panel on pointing (decision 2): Inventory pinned on the left bar, out beside its pin at
        // its own size (slpin::besidePin), centred on the pin, against the bar's edge.
        for (const float slide : { 0.5f, 1.f })
        scenes.push_back({ std::string(slide < 1.f ? "newui-pins-pointing-slide-" : "newui-pins-pointing-") + theme, world,
                           { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIStatusDocs::kStatusRml, light),
                             themedDoc(LLNewUIDocs::kToolsRml, light), themedDoc(LLNewUIWindowDocs::kInventoryRml, light) },
                           [slide](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               labStatusBoard1();
                               gModel.tools[1].on = false;
                               gModel.lb.pins = labSidePins(0, { { "NewUI_Outfits_Icon", "Outfits" }, { "NewUI_Inventory_Icon", "Inventory" },
                                                                 { "NewUI_Landmarks_Icon", "Landmarks" } });
                               gModel.lb.pins[1].on = true; // the pointer on it, its panel out
                               gModel.lb.bar = true;
                               gModel.inv.active = true;
                               dirtyAll();
                               labTopStyle(c, d, 0);
                               placeStand(c, d);
                               placeSides(c, d, 32.f);
                               const float density = c->GetDensityIndependentPixelRatio();
                               Rml::Element* pin = d[2]->GetElementById("tool-0-1");
                               Rml::Element* bar = d[2]->GetElementById("bar-l");
                               if (pin && bar && density > 0.f)
                               {
                                   const slwin::Rect p{ pin->GetAbsoluteLeft() / density, pin->GetAbsoluteTop() / density,
                                                        pin->GetOffsetWidth() / density, pin->GetOffsetHeight() / density };
                                   const slwin::Screen screen{ 0.f, 36.f, float(c->GetDimensions().x) / density, float(c->GetDimensions().y) / density };
                                   const slwin::Rect at = slpin::besidePin(slpin::Edge::Left, p, (bar->GetAbsoluteLeft() + bar->GetOffsetWidth()) / density,
                                                                           380.f, 520.f, screen);
                                   // halfway through its slide out from the bar (slpin::slideAt), or in place
                                   const slwin::Rect now = slpin::slideAt(slpin::slideStart(slpin::Edge::Left, at), at, slide);
                                   placeWindow(d[3], int(now.x), int(now.y), int(now.w), int(now.h), false);
                                   d[3]->SetProperty("opacity", std::to_string(slide));
                               }
                           } });
        scenes.push_back({ "newui-pins-more-" + theme, world, docs4(),
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               labStatusBoard1();
                               gModel.names      = false; // the bottom bar's names switch off: icons, names on pointing
                               gModel.bottomMore = true;
                               std::vector<std::pair<const char*, const char*>> many;
                               const char* icons[] = { "NewUI_Outfits_Icon", "NewUI_Gestures_Icon", "NewUI_Landmarks_Icon", "NewUI_AreaSearch_Icon",
                                                       "NewUI_MiniMap_Icon", "NewUI_Camera_Icon", "NewUI_Object_Icon", "NewUI_Map_Icon",
                                                       "NewUI_Person_Icon", "NewUI_Search_Icon", "NewUI_Settings_Icon", "NewUI_Statistics_Icon",
                                                       "NewUI_Radar_Icon", "NewUI_Region_Icon", "NewUI_Scripts_Icon", "NewUI_Weather_Icon",
                                                       "NewUI_Pose_Icon", "NewUI_Friend_Icon" };
                               for (int round = 0; round < 2; ++round) // past three full columns (decision 17)
                                   for (const char* icon : icons)
                                       many.push_back({ icon, "Pin" });
                               // as LLNewUITools fits them (slpin::sideFit): a grid of half the edge's places a column
                               const slpin::Overflow o = slpin::sideFit(int(many.size()), labSideRows(c, 32.f, false), false);
                               many.resize(size_t(o.shown));
                               gModel.lb.pins = labSidePins(0, many);
                               gModel.lb.bar  = true;
                               gModel.lb.more = o.more;
                               dirtyAll();
                               labTopStyle(c, d, 0);
                               placeStand(c, d);
                               placeSides(c, d, 32.f);
                           } });
        // Decision 17 (board 17): a side bar grows into a grid past half the edge. Five pins: one column;
        // eleven: a second column (the pointer on it: the Add slot in the next free place, the grip);
        // twenty-three: three columns, the Add slot the 24th place. Then the right bar's grid in Full
        // width (its first column at the edge) and a bar with its names on (one column, "more").
        {
            static const std::vector<std::pair<const char*, const char*>> kGridPins = {
                { "NewUI_Outfits_Icon", "Outfits" },       { "NewUI_Landmarks_Icon", "Landmarks" },     { "NewUI_Gestures_Icon", "Gestures" },
                { "NewUI_AreaSearch_Icon", "Area search" }, { "NewUI_MiniMap_Icon", "Mini-map" },        { "NewUI_Destinations_Icon", "Destinations" },
                { "NewUI_Animation_Icon", "Animation" },   { "NewUI_Radar_Icon", "Radar" },             { "NewUI_Pose_Icon", "Pose" },
                { "NewUI_PhotoStudio_Icon", "Photo studio" }, { "NewUI_Lighting_Icon", "Lighting" },    { "NewUI_Environments_Icon", "Environments" },
                { "NewUI_Scripts_Icon", "Scripts" },       { "NewUI_Statistics_Icon", "Statistics" },   { "NewUI_Marketplace_Icon", "Marketplace" },
                { "NewUI_Picks_Icon", "Picks" },           { "NewUI_Guidebook_Icon", "Guidebook" },     { "NewUI_Weather_Icon", "Weather" },
                { "NewUI_Compass_Icon", "Compass" },       { "NewUI_Tag_Icon", "Tag" },                 { "NewUI_Browser_Icon", "Browser" },
                { "NewUI_Performance_Icon", "Performance" }, { "NewUI_Report_Icon", "Report" } };
            for (const int count : { 5, 11, 23 })
                scenes.push_back({ "newui-pins-grid-" + std::to_string(count) + "-" + theme, world, docs4(),
                                   [count](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                                   {
                                       resetState();
                                       labStatusBoard1();
                                       gModel.tools[1].on = false;
                                       std::vector<std::pair<const char*, const char*>> pins(kGridPins.begin(), kGridPins.begin() + count);
                                       const slpin::Overflow o = slpin::sideFit(count, labSideRows(c, 32.f, false), false);
                                       pins.resize(size_t(o.shown));
                                       gModel.lb.pins = labSidePins(0, pins);
                                       gModel.lb.more = o.more;
                                       gModel.lb.bar  = true;
                                       gModel.lb.add = gModel.lb.grip = count > 5; // board 17, 2 and 3: the pointer on it
                                       dirtyAll();
                                       labTopStyle(c, d, 0);
                                       placeStand(c, d);
                                       placeSides(c, d, 32.f);
                                   } });
            scenes.push_back({ "newui-pins-grid-right-full-" + theme, world, docs4(),
                               [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   labStatusBoard1();
                                   gModel.tools[1].on = false;
                                   gModel.bottomStyle = 1;
                                   std::vector<std::pair<const char*, const char*>> pins(kGridPins.begin(), kGridPins.begin() + 14);
                                   gModel.rb.pins  = labSidePins(2, pins);
                                   gModel.rb.bar   = true;
                                   gModel.rb.style = 1;
                                   gModel.lb.pins  = labSidePins(0, std::vector<std::pair<const char*, const char*>>(kGridPins.begin(), kGridPins.begin() + 10));
                                   gModel.lb.bar   = true;
                                   gModel.lb.style = 2;
                                   dirtyAll();
                                   labTopStyle(c, d, 1);
                                   placeStand(c, d);
                                   placeSides(c, d, 28.f);
                               } });
            scenes.push_back({ "newui-pins-grid-names-" + theme, world, docs4(),
                               [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   labStatusBoard1();
                                   gModel.tools[1].on = false;
                                   std::vector<std::pair<const char*, const char*>> pins(kGridPins.begin(), kGridPins.end());
                                   const slpin::Overflow o = slpin::sideFit(int(pins.size()), labSideRows(c, 32.f, true), true);
                                   pins.resize(size_t(o.shown));
                                   gModel.lb.pins  = labSidePins(0, pins);
                                   gModel.lb.more  = o.more;
                                   gModel.lb.bar   = true;
                                   gModel.lb.names = true;
                                   dirtyAll();
                                   labTopStyle(c, d, 0);
                                   placeStand(c, d);
                                   placeSides(c, d, 32.f);
                               } });
        }
        // Decision 17, the design owner 2026-11-29 (board 17, crops 4 to 6): the bottom bar keeps its names
        // while they fit in half the window's width, then shows icons, then grows rows upward. The starter
        // set with names; twelve pins, icons; thirty pins in two rows (the pointer on it: Add, the grip);
        // the rows in Full width meeting Full width side bars; No background's pills.
        {
            static const std::vector<std::pair<const char*, const char*>> kRowPins = {
                { "NewUI_Speak_Icon", "Speak" },           { "NewUI_Inventory_Icon", "Inventory" },     { "NewUI_Appearance_Icon", "Appearance" },
                { "NewUI_Camera_Icon", "Snapshot" },       { "NewUI_Outfits_Icon", "Outfits" },         { "NewUI_Landmarks_Icon", "Landmarks" },
                { "NewUI_Gestures_Icon", "Gestures" },     { "NewUI_AreaSearch_Icon", "Area search" },  { "NewUI_MiniMap_Icon", "Mini-map" },
                { "NewUI_Destinations_Icon", "Destinations" }, { "NewUI_Animation_Icon", "Animation" }, { "NewUI_Radar_Icon", "Radar" },
                { "NewUI_Pose_Icon", "Pose" },             { "NewUI_PhotoStudio_Icon", "Photo studio" }, { "NewUI_Lighting_Icon", "Lighting" },
                { "NewUI_Environments_Icon", "Environments" }, { "NewUI_Scripts_Icon", "Scripts" },     { "NewUI_Statistics_Icon", "Statistics" },
                { "NewUI_Marketplace_Icon", "Marketplace" }, { "NewUI_Picks_Icon", "Picks" },           { "NewUI_Guidebook_Icon", "Guidebook" },
                { "NewUI_Weather_Icon", "Weather" },       { "NewUI_Compass_Icon", "Compass" },         { "NewUI_Tag_Icon", "Tag" },
                { "NewUI_Browser_Icon", "Browser" },       { "NewUI_Performance_Icon", "Performance" }, { "NewUI_Report_Icon", "Report" },
                { "NewUI_Object_Icon", "Build" },          { "NewUI_Play_Icon", "Play" },               { "NewUI_StandUp_Icon", "Stand up" } };
            for (const int count : { 4, 12, 30 })
                scenes.push_back({ "newui-pins-rows-" + std::to_string(count) + "-" + theme, world, docs4(),
                                   [count](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                                   {
                                       resetState();
                                       labStatusBoard1();
                                       gModel.grip = count == 30; // board 17, crop 6: the pointer on it
                                       labBottomRows(c, d, std::vector<std::pair<const char*, const char*>>(kRowPins.begin(), kRowPins.begin() + count),
                                                     count == 30);
                                       dirtyAll();
                                       labTopStyle(c, d, 0);
                                       placeStand(c, d);
                                       placeSides(c, d, 32.f);
                                   } });
            scenes.push_back({ "newui-pins-rows-full-" + theme, world, docs4(),
                               [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   labStatusBoard1();
                                   gModel.bottomStyle = 1;
                                   gModel.lb.pins  = labSidePins(0, std::vector<std::pair<const char*, const char*>>(kRowPins.begin() + 4, kRowPins.begin() + 7));
                                   gModel.lb.bar   = true;
                                   gModel.lb.style = 1;
                                   const float w = float(c->GetDimensions().x) / c->GetDensityIndependentPixelRatio();
                                   labBottomRows(c, d, std::vector<std::pair<const char*, const char*>>(kRowPins.begin(), kRowPins.end()), false,
                                                 w - slpin::kSideDp);
                                   dirtyAll();
                                   labTopStyle(c, d, 1);
                                   placeStand(c, d);
                                   placeSides(c, d, 28.f);
                               } });
            scenes.push_back({ "newui-pins-rows-none-" + theme, world, docs4(),
                               [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   labStatusBoard1();
                                   gModel.bottomStyle = 2;
                                   labBottomRows(c, d, std::vector<std::pair<const char*, const char*>>(kRowPins.begin(), kRowPins.begin() + 20), false);
                                   dirtyAll();
                                   labTopStyle(c, d, 2);
                                   placeStand(c, d);
                                   placeSides(c, d, 32.f);
                               } });
        }
        // Drag and drop (task 11; decision 2, board 5). Board 5: Snapshot dragged from the bottom bar to
        // the left edge: the left bar under the pointer lit most with the gap where it will land, the
        // bottom bar (a reorder), the top bar and the folded right bar's tab lit, its slot lifted; the
        // chip at the pointer.
        static const ToolCell kSnapGap = { "gap-l", "llimage(NewUI_Camera_Icon solid)", "Snapshot", false, false, false, true };
        scenes.push_back({ "newui-pins-drag-" + theme, world, docs4(),
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               labStatusBoard1();
                               gModel.tools[1].on     = false;
                               gModel.tools[3].lifted = true; // Snapshot, lifted from its slot
                               gModel.bb.lit          = 1;
                               gModel.lb.pins = labSidePins(0, { { "NewUI_Outfits_Icon", "Outfits" }, { "NewUI_Gestures_Icon", "Gestures" },
                                                                 { "NewUI_Landmarks_Icon", "Landmarks" }, { "NewUI_AreaSearch_Icon", "Area search" },
                                                                 { "NewUI_MiniMap_Icon", "Mini-map" }, { "NewUI_Object_Icon", "Build" } });
                               gModel.lb.pins.insert(gModel.lb.pins.begin() + 5, kSnapGap);
                               gModel.lb.bar  = true;
                               gModel.lb.lit  = 2;
                               gModel.rb.pins = labSidePins(2, { { "NewUI_Map_Icon", "Map" } });
                               gModel.rb.tab  = true; // folded: its tab lit (nothing opens while the button is held)
                               gModel.rb.lit  = 1;
                               gModel.dropLit = 1;
                               gModel.drag     = true;
                               gModel.dragIcon = "llimage(NewUI_Camera_Icon solid)";
                               gModel.dragName = "Snapshot";
                               dirtyAll();
                               labTopStyle(c, d, 0);
                               placeStand(c, d);
                               placeSides(c, d, 32.f);
                               labPlaceDrag(c, d, 88.f, 442.f);
                           } });
        // An empty edge (the right) shows the outline of the bar it would get, under the pointer.
        scenes.push_back({ "newui-pins-drag-ghost-" + theme, world, docs4(),
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               labStatusBoard1();
                               gModel.tools[1].on     = false;
                               gModel.tools[3].lifted = true;
                               gModel.bb.lit          = 1;
                               gModel.lb.pins = labSidePins(0, { { "NewUI_Outfits_Icon", "Outfits" }, { "NewUI_Gestures_Icon", "Gestures" },
                                                                 { "NewUI_Landmarks_Icon", "Landmarks" } });
                               gModel.lb.bar   = true;
                               gModel.lb.lit   = 1;
                               gModel.rb.ghost = 2;
                               gModel.dropLit  = 1;
                               gModel.drag     = true;
                               gModel.dragIcon = "llimage(NewUI_Camera_Icon solid)";
                               gModel.dragName = "Snapshot";
                               dirtyAll();
                               labTopStyle(c, d, 0);
                               placeStand(c, d);
                               placeSides(c, d, 32.f);
                               labGhost(c, d, slpin::Edge::Right, slpin::Style::Fit, slpin::sideLength(1, false), 32.f);
                               labPlaceDrag(c, d, 1252.f, 404.f); // the chip kept inside the window (placeDrag clamps it)
                           } });
        // A whole bar dragged by its grip onto the left bar: its pins will be added there (the hint); the
        // empty right edge shows the outline of the bar with its four pins; the bar itself lifted.
        scenes.push_back({ "newui-pins-drag-bar-" + theme, world, docs4(),
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               labStatusBoard1();
                               gModel.tools[1].on = false;
                               gModel.bb.lifted   = true;
                               gModel.lb.pins = labSidePins(0, { { "NewUI_Outfits_Icon", "Outfits" }, { "NewUI_Gestures_Icon", "Gestures" },
                                                                 { "NewUI_Landmarks_Icon", "Landmarks" } });
                               gModel.lb.bar   = true;
                               gModel.lb.lit   = 2;
                               gModel.rb.ghost = 1;
                               gModel.drag     = true;
                               gModel.dragIcon = "llimage(NewUI_Speak_Icon solid)";
                               gModel.dragName = "4 pins";
                               gModel.dropHint = "Let go to add these pins to this bar";
                               dirtyAll();
                               labTopStyle(c, d, 0);
                               placeStand(c, d);
                               placeSides(c, d, 32.f);
                               labGhost(c, d, slpin::Edge::Right, slpin::Style::Fit, slpin::sideLength(4, false), 32.f);
                               labDropHint(c, d, "bar-l");
                               labPlaceDrag(c, d, 30.f, 330.f);
                           } });
        // Snapshot dragged onto the top bar, between Map and Upload: the top bar takes pins one at a time.
        scenes.push_back({ "newui-pins-drag-top-" + theme, world, docs4(),
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               labStatusBoard1();
                               gModel.tools[1].on     = false;
                               gModel.tools[3].lifted = true;
                               gModel.bb.lit          = 1;
                               LabPin gap;
                               gap.label = "Snapshot";
                               gap.icon  = "llimage(NewUI_Camera_Icon solid)";
                               gap.gap   = true;
                               gModel.pins.insert(gModel.pins.begin() + 1, gap);
                               gModel.dropLit  = 2;
                               gModel.lb.pins  = labSidePins(0, { { "NewUI_Outfits_Icon", "Outfits" }, { "NewUI_Gestures_Icon", "Gestures" } });
                               gModel.lb.bar   = true;
                               gModel.lb.lit   = 1;
                               gModel.drag     = true;
                               gModel.dragIcon = "llimage(NewUI_Camera_Icon solid)";
                               gModel.dragName = "Snapshot";
                               dirtyAll();
                               labTopStyle(c, d, 0);
                               placeStand(c, d);
                               placeSides(c, d, 32.f);
                               labPlaceDrag(c, d, 470.f, 30.f);
                           } });
        scenes.push_back({ "newui-pinbar-tip-" + theme, world, { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light) },
                           [light](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.tools[0].off = !light; // Speak: greyed (no voice) in the dark render
                               gModel.tools[3].on  = true;   // Snapshot / camera mode open
                               gModel.tip          = "Speak";
                               gModel.tipWhat      = "Turn your microphone on and off";
                               gModel.tipKey       = light ? "Hold" : "";
                               gModel.tipClick     = light ? "to keep it on, let go to stop" : "Not available now";
                               dirtyAll();
                               place(c, d);
                               placeStand(c, d);
                               placeTip(c, d, 0);
                           } });
        // The three windows together, over both worlds (text contrast on light and dark scenes).
        for (const char* w : { "dark", "light" })
        {
            const std::string ww = w;
            scenes.push_back({ "newui-windows-" + theme + "-on-" + ww, ww,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light),
                                 themedDoc(LLNewUIWindowDocs::kChatRml, light), themedDoc(LLNewUIWindowDocs::kPeopleRml, light),
                                 themedDoc(LLNewUIWindowDocs::kInventoryRml, light) },
                               [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   gModel.open = false;
                                   dirtyAll();
                                   place(c, d);
                                   const Places s = screenDp(c);
                                   placeWindow(d[2], 12, s.h - 12 - 420, 460, 420, true);
                                   placeWindow(d[3], 12, 56, 340, 420, false);
                                   placeWindow(d[4], s.w - 12 - 360, 56, 360, 560, false);
                               } });
        }
        // The panel frame (task 16; decision 3, board 6): People, Chat and Inventory with the header's
        // more button and close; Inventory's "where it lives" menu open under its more button, classic last.
        scenes.push_back({ "newui-frame-" + theme, world,
                           { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light),
                             themedDoc(LLNewUIWindowDocs::kChatRml, light), themedDoc(LLNewUIWindowDocs::kPeopleRml, light),
                             themedDoc(LLNewUIWindowDocs::kInventoryRml, light), themedDoc(LLNewUIStatusDocs::kStatusMenuRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open = false;
                               dirtyAll();
                               place(c, d);
                               const Places s = screenDp(c);
                               placeWindow(d[2], 16, s.h - 48 - 44, 400, 44, false);
                               d[2]->SetClass("min", true); // folded: the header alone
                               placeWindow(d[3], 16, 52, 320, 376, true);
                               placeWindow(d[4], s.w - 16 - 330, 130, 330, 360, false);
                               c->Update();
                               MenuItemSample line;
                               line.sep = true;
                               auto row = [](const char* label, bool tick, bool on)
                               {
                                   MenuItemSample r{ label };
                                   r.tick = tick;
                                   r.on   = on;
                                   return r;
                               };
                               const std::vector<MenuItemSample> rows = { row("Float", true, true), row("Back to its first place", false, false), line,
                                                                          row("Open classic Inventory", false, false) };
                               const float density = c->GetDensityIndependentPixelRatio();
                               Rml::Element* more  = d[4]->GetElementById("wwhere");
                               const int left = more ? int((more->GetAbsoluteLeft() + more->GetOffsetWidth()) / density) - 232 : 0;
                               const int top  = more ? int((more->GetAbsoluteTop() + more->GetOffsetHeight()) / density) + 4 : 0;
                               labPinMenu(c, d, left, top, rows, -1, {});
                           } });
        // Docking (task 17a; decision 3, board 6): People docked in the top-left corner, Chat floating at
        // the bottom left, Inventory dragged by its header toward the bottom-right corner: the corner lit
        // at its own size (the snap preview), the hint above it, the dashed outline where it floated.
        // Then the same layout once let go: Inventory docked in the bottom-right corner.
        for (int docked = 0; docked < 2; ++docked)
            scenes.push_back({ std::string(docked ? "newui-dock-docked-" : "newui-dock-drag-") + theme, world,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light),
                                 themedDoc(LLNewUIWindowDocs::kChatRml, light), themedDoc(LLNewUIWindowDocs::kPeopleRml, light),
                                 themedDoc(LLNewUIWindowDocs::kInventoryRml, light), themedDoc(LLNewUIWindowDocs::kDockRml, light) },
                               [docked](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   gModel.open = false;
                                   dirtyAll();
                                   place(c, d);
                                   const Places      s    = screenDp(c);
                                   const slwin::Screen area{ 0.f, 36.f, float(s.w), float(s.h) };
                                   // the bottom pin bar folded: its tab at the bottom centre (88 x 12, 4 dp of grace)
                                   const std::vector<slwin::Clear> clear = { { { float(s.w) / 2.f - 48.f, float(s.h) - 16.f, 96.f, 20.f },
                                                                               slwin::Side::Bottom } };
                                   auto dockClasses = [&](Rml::ElementDocument* doc, const slwin::Rect& r)
                                   {
                                       const slwin::Flush f = slwin::flush(area, r);
                                       doc->SetClass("docked", true);
                                       doc->SetClass("edge-l", f.left);
                                       doc->SetClass("edge-r", f.right);
                                       doc->SetClass("edge-b", f.bottom);
                                   };
                                   const slwin::Rect people = slwin::dockedRect(area, slwin::Spot::TopLeft, 320.f, 376.f, clear);
                                   placeWindow(d[3], int(people.x), int(people.y), int(people.w), int(people.h), false);
                                   dockClasses(d[3], people);
                                   placeWindow(d[2], 16, s.h - 48 - 250, 400, 250, false);
                                   const slwin::Rect corner = slwin::dockedRect(area, slwin::Spot::BottomRight, 320.f, 330.f, clear);
                                   LabDock& v = gDock;
                                   v = LabDock{ false, false, false, false, false, false, false, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "", v.handle };
                                   if (docked)
                                   {
                                       placeWindow(d[4], int(corner.x), int(corner.y), int(corner.w), int(corner.h), true);
                                       dockClasses(d[4], corner);
                                   }
                                   else
                                   {
                                       const slwin::Rect panel{ 850.f, 364.f, 320.f, 330.f };
                                       placeWindow(d[4], int(panel.x), int(panel.y), int(panel.w), int(panel.h), true);
                                       d[4]->SetClass("dragging", true);
                                       const slwin::Flush f = slwin::flush(area, corner);
                                       v.snap = true; v.fl = f.left; v.fr = f.right; v.fb = f.bottom;
                                       v.sx = int(corner.x); v.sy = int(corner.y); v.sw = int(corner.w); v.sh = int(corner.h);
                                       v.ghost = true; v.gx = 520; v.gy = 70; v.gw = 320; v.gh = 330;
                                       v.hint = true; v.text = slwin::hintText(slwin::Spot::BottomRight, true);
                                       v.handle.DirtyAllVariables();
                                       d[5]->Show();
                                       c->Update();
                                       const float  dpr = c->GetDensityIndependentPixelRatio();
                                       Rml::Element* h  = d[5]->GetElementById("dhint");
                                       const slwin::Rect at = slwin::hintRect(area, panel, h ? h->GetOffsetWidth() / dpr : 230.f,
                                                                              h ? h->GetOffsetHeight() / dpr : 24.f);
                                       v.hx = int(at.x); v.hy = int(at.y);
                                       v.handle.DirtyAllVariables();
                                       d[5]->PullToFront();
                                       d[4]->PullToFront();
                                   }
                                   if (docked)
                                       v.handle.DirtyAllVariables();
                               } });
        // Task 17b (decision 3, boards 6 and 10): resize from the free edges, stretch, collapse.
        //  - resize: People docked top-left, made wider and taller from its free corner (its grip there), the
        //    pointer on it (the collapse grip shows on its inner edge); Inventory docked bottom-right.
        //  - stretch: Inventory stretched on the right, 392 dp, from under the top bar to the bottom
        //    (board 10's Settings), the pointer on it: the collapse grip at the middle of its inner edge.
        //  - collapsed: People folded to its edge tab on the left edge, centred where it was; Inventory
        //    docked bottom-right; the bottom pin bar's tab, the same shape.
        for (int step = 0; step < 3; ++step)
            scenes.push_back({ std::string(step == 0 ? "newui-dock-resize-" : step == 1 ? "newui-dock-stretch-" : "newui-dock-collapsed-") + theme,
                               world,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light),
                                 themedDoc(LLNewUIWindowDocs::kPeopleRml, light), themedDoc(LLNewUIWindowDocs::kInventoryRml, light) },
                               [step](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   gModel.open = false;
                                   dirtyAll();
                                   place(c, d);
                                   const Places        s = screenDp(c);
                                   const slwin::Screen area{ 0.f, 36.f, float(s.w), float(s.h) };
                                   const std::vector<slwin::Clear> clear = { { { float(s.w) / 2.f - 48.f, float(s.h) - 16.f, 96.f, 20.f },
                                                                               slwin::Side::Bottom } };
                                   const float dpr = c->GetDensityIndependentPixelRatio();
                                   if (step == 1)
                                   {
                                       d[2]->Hide();
                                       const slwin::Rect inv = slwin::dockedRect(area, slwin::Spot::Right, 392.f, 400.f, clear, true);
                                       labDockState(d[3], area, slwin::Spot::Right, inv, true, false, true);
                                       c->Update();
                                       c->ProcessMouseMove(int((inv.x + 160.f) * dpr), int((inv.y + 100.f) * dpr), 0);
                                       return;
                                   }
                                   const slwin::Rect inv = slwin::dockedRect(area, slwin::Spot::BottomRight, 320.f, 330.f, clear);
                                   labDockState(d[3], area, slwin::Spot::BottomRight, inv, false, false, false);
                                   if (step == 0)
                                   {
                                       // People 320 x 376 dragged out by its free corner 40 x 30 dp
                                       const slwin::Rect shown = slwin::dockedRect(area, slwin::Spot::TopLeft, 320.f, 376.f, clear);
                                       const slwin::DockSize sz = slwin::dockResize(area, slwin::Spot::TopLeft, shown, { 320.f, 376.f, false },
                                                                                    slwin::kEdgeRight | slwin::kEdgeBottom, 40.f, 30.f, 240.f, 160.f, 0.f);
                                       const slwin::Rect people = slwin::dockedRect(area, slwin::Spot::TopLeft, sz.w, sz.h, clear);
                                       labDockState(d[2], area, slwin::Spot::TopLeft, people, false, false, true);
                                       d[2]->PullToFront();
                                       c->Update();
                                       c->ProcessMouseMove(int((people.right() - 8.f) * dpr), int((people.bottom() - 8.f) * dpr), 0);
                                       return;
                                   }
                                   const slwin::Rect was = slwin::dockedRect(area, slwin::Spot::TopLeft, 320.f, 376.f, clear);
                                   const slwin::Rect tab = slwin::edgeTabHit(slwin::edgeTab(area, slwin::Spot::TopLeft, was, clear), slwin::Spot::TopLeft);
                                   labDockState(d[2], area, slwin::Spot::TopLeft, tab, false, true, false);
                                   c->Update();
                                   c->ProcessMouseMove(int(float(s.w) / 2.f * dpr), int(float(s.h) / 2.f * dpr), 0);
                               } });
        // Task 17c (decision 3, rule 8.7, board 6): two panels at one spot as tabs.
        //  - tabs: People and Inventory docked in the top-left corner, People showing, its header holding both
        //    tabs (as llnewuiwindow.cpp's refreshTabs writes them), Inventory behind it (wtabhid); Chat floats.
        //  - addtab: People docked top-left alone, Inventory dragged by its header to that corner: People's
        //    rect lit as the preview, the hint naming the tab case, the outline where Inventory floated.
        for (int step = 0; step < 2; ++step)
            scenes.push_back({ std::string(step == 0 ? "newui-dock-tabs-" : "newui-dock-addtab-") + theme, world,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light),
                                 themedDoc(LLNewUIWindowDocs::kChatRml, light), themedDoc(LLNewUIWindowDocs::kPeopleRml, light),
                                 themedDoc(LLNewUIWindowDocs::kInventoryRml, light), themedDoc(LLNewUIWindowDocs::kDockRml, light) },
                               [step](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   gModel.open = false;
                                   dirtyAll();
                                   place(c, d);
                                   const Places        s = screenDp(c);
                                   const slwin::Screen area{ 0.f, 36.f, float(s.w), float(s.h) };
                                   const std::vector<slwin::Clear> clear = { { { float(s.w) / 2.f - 48.f, float(s.h) - 16.f, 96.f, 20.f },
                                                                               slwin::Side::Bottom } };
                                   const slwin::Rect people = slwin::dockedRect(area, slwin::Spot::TopLeft, 320.f, 376.f, clear);
                                   labDockState(d[3], area, slwin::Spot::TopLeft, people, false, false, true);
                                   placeWindow(d[2], 16, s.h - 48 - 250, 400, 250, false);
                                   LabDock& v = gDock;
                                   v = LabDock{ false, false, false, false, false, false, false, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "", v.handle };
                                   if (step == 0)
                                   {
                                       labDockState(d[4], area, slwin::Spot::TopLeft, people, false, false, false);
                                       d[4]->SetClass("wtabhid", true);
                                       d[3]->SetClass("wtabbed", true);
                                       if (Rml::Element* t = d[3]->GetElementById("wdtabs"))
                                           t->SetInnerRML("<div class=\"wdtab on\" wkey=\"people\">People</div>"
                                                          "<div class=\"wdtab\" wkey=\"inventory\">Inventory</div>");
                                       v.handle.DirtyAllVariables();
                                       d[3]->PullToFront();
                                       return;
                                   }
                                   const slwin::Rect panel{ 300.f, 300.f, 320.f, 330.f };
                                   placeWindow(d[4], int(panel.x), int(panel.y), int(panel.w), int(panel.h), true);
                                   d[4]->SetClass("dragging", true);
                                   const slwin::Flush f = slwin::flush(area, people);
                                   v.snap = true; v.fl = f.left; v.fr = f.right; v.fb = f.bottom;
                                   v.sx = int(people.x); v.sy = int(people.y); v.sw = int(people.w); v.sh = int(people.h);
                                   v.ghost = true; v.gx = 560; v.gy = 200; v.gw = 320; v.gh = 330;
                                   v.hint = true; v.text = slwin::tabHintText(true, { "People" });
                                   v.handle.DirtyAllVariables();
                                   d[5]->Show();
                                   c->Update();
                                   const float   dpr = c->GetDensityIndependentPixelRatio();
                                   Rml::Element* h   = d[5]->GetElementById("dhint");
                                   const slwin::Rect at = slwin::hintRect(area, panel, h ? h->GetOffsetWidth() / dpr : 230.f,
                                                                          h ? h->GetOffsetHeight() / dpr : 24.f);
                                   v.hx = int(at.x); v.hy = int(at.y);
                                   v.handle.DirtyAllVariables();
                                   d[5]->PullToFront();
                                   d[4]->PullToFront();
                               } });
        // Round 5 (the maintainer's review of the windows): one panel style docked or floating, and windows
        // pushed mostly off the screen by their grab strip (slwin::clampGrab).
        //  - headers: People and Inventory docked in the top-left corner as tabs (People showing), Inventory
        //    docked alone on the right, Chat floating (active), People floating (inactive): the same surface,
        //    the same header row (more and close 10 dp down), only the docked edges square.
        //  - offscreen: Chat tossed off the left (its buttons and 48 dp of header left), People off the right
        //    (48 dp of its title left), Inventory off the bottom (its header left), all by clampGrab.
        for (int step = 0; step < 2; ++step)
            scenes.push_back({ std::string(step == 0 ? "newui-r5-headers-" : "newui-r5-offscreen-") + theme, world,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIDocs::kToolsRml, light),
                                 themedDoc(LLNewUIWindowDocs::kChatRml, light), themedDoc(LLNewUIWindowDocs::kPeopleRml, light),
                                 themedDoc(LLNewUIWindowDocs::kInventoryRml, light), themedDoc(LLNewUIWindowDocs::kInventoryRml, light),
                                 themedDoc(LLNewUIWindowDocs::kPeopleRml, light) },
                               [step](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   gModel.open = false;
                                   dirtyAll();
                                   place(c, d);
                                   const Places        s = screenDp(c);
                                   const slwin::Screen area{ 0.f, 36.f, float(s.w), float(s.h) };
                                   const std::vector<slwin::Clear> clear = { { { float(s.w) / 2.f - 48.f, float(s.h) - 16.f, 96.f, 20.f },
                                                                               slwin::Side::Bottom } };
                                   if (step == 0)
                                   {
                                       const slwin::Rect tl = slwin::dockedRect(area, slwin::Spot::TopLeft, 320.f, 300.f, clear);
                                       labDockState(d[3], area, slwin::Spot::TopLeft, tl, false, false, false);
                                       labDockState(d[4], area, slwin::Spot::TopLeft, tl, false, false, false);
                                       d[4]->SetClass("wtabhid", true);
                                       d[3]->SetClass("wtabbed", true);
                                       if (Rml::Element* t = d[3]->GetElementById("wdtabs"))
                                           t->SetInnerRML("<div class=\"wdtab on\" wkey=\"people\">People</div>"
                                                          "<div class=\"wdtab\" wkey=\"inventory\">Inventory</div>");
                                       const slwin::Rect rt = slwin::dockedRect(area, slwin::Spot::Right, 330.f, 420.f, clear);
                                       labDockState(d[5], area, slwin::Spot::Right, rt, false, false, false);
                                       placeWindow(d[2], 380, 70, 420, 300, true);
                                       placeWindow(d[6], 380, 400, 340, 260, false);
                                       d[2]->PullToFront();
                                       return;
                                   }
                                   d[4]->Hide();
                                   d[6]->Hide();
                                   auto put = [&](Rml::ElementDocument* doc, slwin::Rect r, bool active)
                                   {
                                       r = slwin::clampGrab(r, 200.f, 120.f, 33.f, area);
                                       placeWindow(doc, int(r.x), int(r.y), int(r.w), int(r.h), active);
                                   };
                                   put(d[2], { -2000.f, 200.f, 420.f, 300.f }, true);
                                   put(d[3], { float(s.w) + 500.f, 120.f, 340.f, 420.f }, false);
                                   put(d[5], { 520.f, float(s.h) + 500.f, 360.f, 500.f }, false);
                               } });
        // Each window alone with its menus / completion open (the parity review).
        scenes.push_back({ "newui-navigation-" + theme,world,{themedDoc(LLNewUIDocs::kBarRml,light)},
                           [](Rml::Context* c,const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState(); gModel.open=false; gModel.navOpen=true; gModel.navMode=3;
                               gModel.navSelected=0; gModel.navLabels={"Synthetic destination","Synthetic history"};
                               gModel.navEnabled={1,1}; gModel.navLine={0,0}; dirtyAll(); place(c,d);
                           } });
        for (int state = 0; state < 5; ++state)
            scenes.push_back({ "newui-chat-rail-" + std::to_string(state) + "-" + theme, world,
                {themedDoc(LLNewUIWindowDocs::kChatRml, light)},
                [state](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                {
                    resetState(); gModel.open=false;
                    if (state == 2)
                        for (unsigned i=0;i<18;++i) gModel.chat.tabs.push_back({"Synthetic contact "+std::to_string(i),int(i%4),true});
                    dirtyAll(); place(c,d); placeWindow(d[0],40,60,680,620,true);
                    d[0]->SetAttribute("rail-test-state",state);
                }});
        for (int popup=0;popup<2;++popup)
            scenes.push_back({ "newui-chat-card-policy-" + std::to_string(popup) + "-" + theme,world,
                {themedDoc(LLNewUIWindowDocs::kChatRml,light)},
                [popup](Rml::Context* c,const std::vector<Rml::ElementDocument*>& d)
                {
                    resetState(); gModel.open=false; gModel.chat.grouped=true; gModel.chat.msgs.clear();
                    for (int i=0;i<4;++i)
                    {
                        Line line; line.sender=i==0?"Synthetic system":i==1?"Synthetic object":"Example Friend";
                        line.time="14:0"+std::to_string(i); line.groupHead=i!=3; line.sys=i==0; line.object=i==1;
                        line.rich="A name link: <span class=\"chatlink\" chat-url=\"secondlife:///app/agent/00000000-0000-0000-0000-000000000001/about\">Example Person</span>";
                        line.cardPresent=i==2 && slnewui::inlineAvatarCardAllowed(!line.sys && !line.object);
                        line.cardAvatarUrl="secondlife:///app/agent/00000000-0000-0000-0000-000000000001/about";
                        line.cardTitle="Example Person"; line.cardText="Synthetic profile, shown only for a person posting a name.";
                        gModel.chat.msgs.push_back(std::move(line));
                    }
                    dirtyAll(); place(c,d); placeWindow(d[0],40,60,680,620,true);
                    d[0]->SetAttribute("timestamp-test",popup ? 3 : 0);
                    if(popup) d[0]->SetAttribute("hover-card-test",1);
                }});
        // Boards 7a-7c: the Chat panel collapsed (Contacts pointed at, its tooltip), expanded on a conversation,
        // and Contacts docked in the top-left corner with a row pointed at. The board's names and lines.
        // Board 21 (decision 21 A; board == 3): Contacts with what each friend lets you do at the row's right, and
        // Wren's card open beside her row (a rest on it).
        for (int board = 0; board < 4; ++board)
            scenes.push_back({ board == 3 ? std::string("newui-contactperms-") + theme : std::string("newui-chat7") + char('a' + board) + "-" + theme, world,
                               board == 3 ? std::vector<std::string>{ themedDoc(LLNewUIWindowDocs::kChatRml, light), themedDoc(LLNewUIPersonDocs::kPersonRml, light) }
                                          : std::vector<std::string>{ themedDoc(LLNewUIWindowDocs::kChatRml, light) },
                [board, light](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                {
                    resetState(); gModel.open = false;
                    ChatModel& x = gModel.chat;
                    x.stamps = false; x.older = false;
                    const auto person = [](const char* name, float hue, int unread, bool fr, bool on, bool off)
                    {
                        Tab t; t.name = name; t.unread = unread; t.closable = true; t.friendFlag = fr; t.online = on; t.offline = off;
                        t.initials = slchat::initials(name, 2); t.initial = slchat::initials(name, 1);
                        t.disc = slchat::discDecorator(uint32_t(hue)); t.count = slchat::countLabel(unread);
                        return t;
                    };
                    Tab nearby; nearby.name = "Nearby chat"; nearby.nearby = true;
                    Tab lantern; lantern.name = "Lantern Walk Volunteers"; lantern.closable = true; lantern.group = true; lantern.unread = 1; lantern.count = "@1";
                    x.tabs = { nearby, lantern, person("Wren Halloway", 200, board == 1 ? 0 : 2, true, true, false),
                               person("Pip Larkspur", 28, 0, false, false, false), person("Clover Dunmore", 50, 0, true, false, true) };
                    const std::string text = light ? "#1b1d22ff" : "#e8eaedff", sys = light ? "#5c636dff" : "#9aa1aaff",
                                      obj = light ? "#9a5a00ff" : "#f2b25cff", emote = light ? "#1e7a36ff" : "#7dd98fff";
                    const auto line = [&](const char* from, const char* what, const std::string& color, bool em = false, bool object = false)
                    {
                        Line l; l.from = from; l.sender = from; l.text = what; l.rich = LLNewUIKit::escapeText(what); l.color = color;
                        l.emote = em; l.object = object; l.sys = color == sys;
                        return l;
                    };
                    if (board == 1)
                    {
                        x.current = 2; x.colWide = true; x.colW = 170.f; x.peer = "Wren Halloway"; x.hint = "Message Wren Halloway";
                        x.msgs = { line("Wren Halloway: ", "coming to the lantern walk?", text), line("You: ", "wouldn't miss it", text),
                                   line("Wren Halloway: ", "lovely. meet at the tower at 9?", text), line("You: ", "see you there", text) };
                    }
                    else
                    {
                        x.msgs = { line("Tamsin Reed: ", "who brought the bunting?", text), line("Otto Brindle", " hangs a lantern on the bridge railing", emote, true),
                                   line("Lantern Vendor: ", "your Paper Lantern is ready", obj, false, true), line("", "Second Life: Juniper Vale is online", sys),
                                   line("Fern Ashcombe: ", "the walk starts at the tower, right?", text), line("You: ", "yes, I'll bring two", text) };
                    }
                    if (board == 0)
                    {
                        x.tipOn = true; x.tipName = "Contacts"; x.tipCap = "Find a friend or group to talk to"; x.tipX = 68.f; x.tipY = 47.f;
                    }
                    if (board >= 2)
                    {
                        x.contactsOn = true; x.peer = "Contacts";
                        std::vector<slchat::Person> friends = { { "w", "Wren Halloway", "", true, 2 }, { "j", "Juniper Vale", "", true, 0 },
                            { "a", "Aria Moonbeam", "", true, 0 }, { "r", "Rowan Ellery", "", true, 0 }, { "m", "Marigold Finch", "", true, 0 },
                            { "f", "Fern Ashcombe", "", true, 0 } };
                        for (int i = 0; i < 31; ++i) friends.push_back({ "o" + std::to_string(i), "Offline " + std::to_string(i), "", false, 0 });
                        std::vector<slchat::Group> groups = { { "1", "Lantern Walk Volunteers", "", 1 }, { "2", "Moonlit Markets", "", 0 },
                            { "3", "Starfall Residents", "", 0 }, { "4", "Tea Garden Society", "", 0 }, { "5", "Night Owls Photo Club", "", 0 },
                            { "6", "Harbour Builders", "", 0 } };
                        for (int i = 0; i < 35; ++i) groups.push_back({ "x" + std::to_string(i), "Zz group " + std::to_string(i), "", 0 });
                        const float hues[] = { 200, 150, 265, 0, 40, 120 };
                        for (const auto& row : slchat::contactRows(friends, groups, "", slchat::ContactsView{}))
                        {
                            KRow k; k.kind = int(row.kind); k.label = row.label; k.count = row.count; k.open = row.open;
                            k.groups = row.kind == slchat::RowKind::Header && row.section == slchat::Section::Groups;
                            if (row.kind == slchat::RowKind::Friend)
                            {
                                const std::string& id = friends[row.index].id;
                                const size_t order = std::string("wjarmf").find(id[0]);
                                k.initial = slchat::initials(row.label, 1);
                                k.disc = slchat::discDecorator(uint32_t(order < 6 ? hues[order] : 90.f));
                                k.offline = !friends[row.index].online;
                                k.count = slchat::countLabel(friends[row.index].unread);
                            }
                            if (row.kind == slchat::RowKind::Group) k.count = groups[row.index].unread ? "@1" : "";
                            if (board == 3 && row.kind == slchat::RowKind::Friend)
                            {
                                // board 21's friends: what each lets you do (pin: find them on the map; pencil: edit their objects)
                                const std::string& id = friends[row.index].id;
                                const slcontact::Grants g{ id == "w" || id == "a" || id == "r" || id == "f" || id[0] == 'o',
                                                           id == "a" || id == "m" || id == "f" || id == "o1" };
                                const slcontact::MarkTips tips = slcontact::markTips(slcontact::marks(true, true, g));
                                k.person = id; k.mapTip = tips.map; k.editTip = tips.edit;
                            }
                            x.krows.push_back(std::move(k));
                        }
                        // the board's order (alphabetical in the build: the rows here keep the board's sample)
                    }
                    x.title = x.peer;
                    dirtyAll(); place(c, d);
                    const Places s = screenDp(c);
                    const float dpr = c->GetDensityIndependentPixelRatio();
                    if (board >= 2)
                    {
                        const slwin::Screen area{ 0.f, 36.f, float(s.w), float(s.h) };
                        labDockState(d[0], area, slwin::Spot::TopLeft, { 0.f, 36.f, 428.f, 480.f }, false, false, true);
                        c->Update();
                        if (board == 3)
                        {
                            // Wren's card beside her row, level with it (slperson::placeBeside, top offset 0)
                            int wren = 1;
                            for (size_t i = 0; i < x.krows.size(); ++i)
                                if (x.krows[i].label == "Wren Halloway") wren = int(i);
                            Rml::Element* row = d[0]->GetElementById("contactOption-" + std::to_string(wren));
                            labPersonSample(true);
                            gPerson.handle.DirtyAllVariables();
                            if (row)
                            {
                                // beside the panel, level with the row (llnewuichat.cpp openCardBeside: the window, the row's offset)
                                const slperson::Rect r{ d[0]->GetAbsoluteLeft() / dpr, d[0]->GetAbsoluteTop() / dpr, d[0]->GetOffsetWidth() / dpr,
                                                        d[0]->GetOffsetHeight() / dpr };
                                const slperson::Pos p = slperson::placeBeside(r, slperson::kCardW, 260.f, { 0.f, 36.f, float(s.w), float(s.h) },
                                                                              (row->GetAbsoluteTop() - d[0]->GetAbsoluteTop()) / dpr);
                                placeIn(d[1], "pcard", int(std::lround(p.x)), int(std::lround(p.y)));
                                c->ProcessMouseMove(int((row->GetAbsoluteLeft() + 60.f * dpr)), int(row->GetAbsoluteTop() + 8.f * dpr), 0);
                            }
                            return;
                        }
                        if (Rml::Element* row = d[0]->GetElementById("contactOption-3"))
                            c->ProcessMouseMove(int((row->GetAbsoluteLeft() + 60.f * dpr)), int(row->GetAbsoluteTop() + 8.f * dpr), 0);
                        return;
                    }
                    placeWindow(d[0], 24, s.h - 48 - 288, 428, 288, true);
                    c->Update();
                    c->ProcessMouseMove(int(float(s.w) * dpr) - 2, 2, 0); // nothing pointed at (a scene before may have)
                    if (board == 0)
                        if (Rml::Element* row = d[0]->GetElementById("colContacts"))
                            c->ProcessMouseMove(int(row->GetAbsoluteLeft() + 20.f * dpr), int(row->GetAbsoluteTop() + 20.f * dpr), 0);
                } });
        // The stream (decision 6.6): at rest with the Chat panel closed (in its place, 24 dp in and 48 dp up,
        // board 2's lines), beside the open panel (board 7a: to its right, level with its bottom), and pointed
        // at (board 8's lines: held in place, the grip on the top line, the pill counting two new lines).
        for (int step = 0; step < 3; ++step)
            scenes.push_back({ std::string(step == 0 ? "newui-stream-closed-" : step == 1 ? "newui-stream-beside-" : "newui-stream-paused-") + theme,
                               world, { themedDoc(LLNewUIWindowDocs::kChatRml, light), themedDoc(LLNewUIStreamDocs::kStreamRml, light) },
                [step, light](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                {
                    resetState(); gModel.open = false;
                    const std::string text = light ? "#1b1d22ff" : "#e8eaedff", sys = light ? "#5c636dff" : "#9aa1aaff",
                                      obj = light ? "#9a5a00ff" : "#f2b25cff", emote = light ? "#1e7a36ff" : "#7dd98fff";
                    const auto line = [](const char* who, const char* what, const std::string& color, bool o = false, bool em = false, int count = 1)
                    {
                        LabStreamLine l; l.who = who; l.sep = who[0] && !(em && what[0] == '\'') ? " " : ""; l.text = what; l.color = color;
                        l.obj = o; l.tinted = o || em; l.fold = slstream::foldLabel(count);
                        return l;
                    };
                    LabStream& x = gStream;
                    if (step == 0)
                        x.lines = { line("Fern Ashcombe:", "the walk starts at the tower, right?", text), line("Otto Brindle:", "yes, at 9, bring a lantern", text),
                                    line("Lantern Vendor:", "your Paper Lantern is ready", obj, true), line("", "Second Life: Aria Moonbeam is online", sys) };
                    else if (step == 1)
                        x.lines = { line("Otto Brindle", "hangs a lantern on the bridge railing", emote, false, true), // (the newest five: board 7a draws six)
                                    line("Lantern Vendor:", "your Paper Lantern is ready", obj, true), line("", "Second Life: Juniper Vale is online", sys),
                                    line("Fern Ashcombe:", "the walk starts at the tower, right?", text), line("You:", "yes, I'll bring two", text) };
                    else
                        x.lines = { line("Pip Larkspur:", "WOOOO", text, false, false, 6), line("Loft Greeter:", "welcome to the loft. Tonight: the lantern walk at 9", obj, true),
                                    line("Juniper Vale:", "your loft looks lovely", text), line("Pip Larkspur:", "is the music starting soon?", text) };
                    x.lines.front().first = true;
                    x.lines.back().last   = true;
                    x.grip = step == 2;
                    x.pill = step == 2 ? "2 new lines" : "";
                    x.handle.DirtyAllVariables();
                    dirtyAll(); place(c, d);
                    const Places          s = screenDp(c);
                    const slstream::Area  a{ float(s.w), float(s.h), 44.f };
                    const slstream::Box   panel{ 24.f, float(s.h) - 48.f - 288.f, 428.f, 288.f }; // the Chat panel's first place
                    if (step == 1)
                    {
                        gModel.chat.stamps = false;
                        placeWindow(d[0], 24, s.h - 48 - 288, 428, 288, false);
                    }
                    else
                        d[0]->Hide();
                    placeStream(d[1], slstream::follow(a, step == 1 ? slstream::Dock::Floating : slstream::Dock::Closed, panel, true));
                    c->Update();
                    const float dpr = c->GetDensityIndependentPixelRatio();
                    c->ProcessMouseMove(int(float(s.w) * dpr) - 2, 2, 0);
                    if (step == 2)
                        if (Rml::Element* wrap = d[1]->GetElementById("stream"); wrap && wrap->GetNumChildren() > 3)
                            if (Rml::Element* ln = wrap->GetChild(3))
                                c->ProcessMouseMove(int(ln->GetAbsoluteLeft() + 120.f * dpr), int(ln->GetAbsoluteTop() + 10.f * dpr), 0);
                } });
        scenes.push_back({ "newui-chat-grouped-" + theme,world,{themedDoc(LLNewUIWindowDocs::kChatRml,light)},
                           [](Rml::Context* c,const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState(); gModel.open=false; gModel.chat.grouped=true;
                               dirtyAll(); place(c,d); placeWindow(d[0],40,60,520,440,true);
                           } });
        scenes.push_back({ "newui-chat-" + theme, world, { themedDoc(LLNewUIDocs::kToolsRml, light), themedDoc(LLNewUIWindowDocs::kChatRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open = false;
                               gModel.chat.line    = "see you at the meeting, Ad";
                               gModel.chat.suggest = { { std::string(), "Ada Lovelace" } };
                               dirtyAll();
                               place(c, d);
                               placeWindow(d[1], 40, 60, 520, 440, true);
                           } });
        // A long line scrolled in its field with a misspelled word scrolled off its left (in-game: its underline
        // and the word were drawn beside the field): nothing of the spell copy shows outside the field.
        scenes.push_back({ "newui-chat-spell-scrolled-" + theme, world, { themedDoc(LLNewUIWindowDocs::kChatRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open = false;
                               gModel.chat.line  = "the avsitter one, it's public and used by a lot of furniture. I have a slightly modified version because I needed them for special neeeds";
                               gModel.chat.spell = { { "the ", false }, { "avsitter", true },
                                                     { " one, it's public and used by a lot of furniture. I have a slightly modified version because I needed them for special ", false },
                                                     { "neeeds", true } };
                               dirtyAll();
                               place(c, d);
                               placeWindow(d[0], 40, 60, 520, 440, true);
                               // the caret at the end scrolls the field; the copy follows as followFieldScroll does
                               auto* input = rmlui_dynamic_cast<Rml::ElementFormControlInput*>(d[0]->GetElementById("chatLine"));
                               c->Update();
                               if (input) { input->Focus(); input->SetSelectionRange(100000, 100000); }
                               c->Update(); c->Render(); c->Update();
                               if (Rml::Element* text = d[0]->GetElementById("spellText"); text && input)
                                   text->SetProperty("left", std::to_string(-input->GetScrollLeft() / c->GetDensityIndependentPixelRatio()) + "dp");
                           } });
        // Find in the conversation (Ctrl+F): the bar above the log, "1 of 3", every match a soft accent box behind its
        // letters, the current (newest) one stronger, "Search older messages" under the bar. The viewer measures the
        // laid-out letters (llnewuitextselect); the lab marks the matched words with a span and measures that.
        scenes.push_back({ "newui-chat-find-" + theme, world, { themedDoc(LLNewUIWindowDocs::kChatRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open = false;
                               ChatModel& ch = gModel.chat;
                               Line extra = ch.msgs.back();
                               extra.from = "Brook Hollow: "; extra.sender = "Brook Hollow"; extra.time = "14:07"; extra.color = "#dce1e8ff";
                               extra.text = extra.rich = "The meeting moved to the Meeting Hall, by the way";
                               extra.self = false; extra.sys = false; extra.emote = false;
                               ch.msgs.push_back(extra);
                               ch.findOn = true; ch.findQuery = "meeting"; ch.findLabel = "1 of 3"; ch.findOlderOn = true;
                               for (Line& m : ch.msgs) // the matched words, case-insensitively
                               {
                                   std::string lower = m.rich, out;
                                   for (char& ch2 : lower) ch2 = char(std::tolower(static_cast<unsigned char>(ch2)));
                                   size_t at = 0, from = 0;
                                   while ((at = lower.find("meeting", from)) != std::string::npos)
                                   {
                                       out += m.rich.substr(from, at - from) + "<span class=\"fm\">" + m.rich.substr(at, 7) + "</span>";
                                       from = at + 7;
                                   }
                                   m.rich = out + m.rich.substr(from);
                               }
                               dirtyAll();
                               place(c, d);
                               placeWindow(d[0], 40, 60, 520, 440, true);
                               c->Update(); c->Render(); c->Update();
                               const float dp = c->GetDensityIndependentPixelRatio();
                               Rml::ElementList marks;
                               d[0]->GetElementsByClassName(marks, "fm");
                               for (size_t k = 0; k < marks.size(); ++k)
                               {
                                   Rml::Element* msg = marks[k];
                                   while (msg && !msg->IsClassSet("msg")) msg = msg->GetParentNode();
                                   const int index = msg ? msg->GetAttribute<int>("line-index", -1) : -1;
                                   if (index < 0 || size_t(index) >= ch.msgs.size()) continue;
                                   FindBox b;
                                   b.x = (marks[k]->GetAbsoluteLeft() - msg->GetAbsoluteLeft()) / dp;
                                   b.y = (marks[k]->GetAbsoluteTop() - msg->GetAbsoluteTop()) / dp;
                                   b.w = marks[k]->GetOffsetWidth() / dp;
                                   b.h = marks[k]->GetOffsetHeight() / dp;
                                   b.cur = k + 1 == marks.size(); // the newest
                                   ch.msgs[size_t(index)].findr.push_back(b);
                               }
                               dirtyAll();
                               c->Update();
                           } });
        for (int state = 0; state < 4; ++state)
            scenes.push_back({ "newui-picker-" + std::to_string(state) + "-" + theme, world,
                { themedDoc(LLNewUIWindowDocs::kChatRml, light) },
                [state](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                {
                    resetState();
                    if (state == 3)
                    {
                        // The live path opens an existing, laid-out document, unlike
                        // a screenshot whose picker starts visible before first layout.
                        gModel.chat.pickerLabels.clear(); gModel.chat.pickerStatuses.clear();
                        dirtyAll(); place(c,d); placeWindow(d[0],40,60,600,600,true);
                        c->Update();
                    }
                    gModel.chat.pickerOpen = true;
                    gModel.chat.pickerQuery = state == 0 ? "" : state == 1 ? "Avatar" : "zzzz";
                    gModel.chat.pickerLabels = state == 2 ? std::vector<std::string>{} : state == 1 ? std::vector<std::string>{"Avatar 1", "Avatar 2"} : std::vector<std::string>{"Avatar 1", "Avatar 2", "Example Builders"};
                    gModel.chat.pickerStatuses = state == 2 ? std::vector<std::string>{} : state == 1 ? std::vector<std::string>{"Online", "Offline"} : std::vector<std::string>{"Online", "Offline", "Group"};
                    gModel.chat.pickerFriendCount = state == 2 ? 0 : 2;
                    if (state == 0 || state == 3)
                    {
                        gModel.chat.pickerQuery.clear();
                        gModel.chat.pickerLabels.clear(); gModel.chat.pickerStatuses.clear();
                        for (int i = 0; i < 32; ++i)
                        {
                            gModel.chat.pickerLabels.push_back(i < 16 ?
                                "Example Long Display Name " + std::to_string(i + 1) + " (synthetic.resident)" :
                                "Synthetic Builders and Designers Group " + std::to_string(i - 15));
                            gModel.chat.pickerStatuses.push_back(i >= 16 ? "Group" : i < 8 ? "Online" : "Offline");
                        }
                        gModel.chat.pickerFriendCount = 16;
                    }
                    dirtyAll(); place(c,d); placeWindow(d[0],40,60,600,600,true);
                } });
        scenes.push_back({ "newui-friends-" + theme, world, { themedDoc(LLNewUIWindowDocs::kPeopleRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState(); gModel.open = false;
                               gModel.people.active = true; gModel.people.nearby = false; gModel.people.view = 0;
                               for (size_t i = 0; i < 7; ++i)
                               {
                                   auto& row = gModel.people.rows[i];
                                   row.name = "Example Friend " + std::to_string(i + 1);
                                   row.online = i < 4; row.offline = !row.online; row.friendFlag = true;
                                   row.sub.clear();
                                   row.toOnline = true; row.toMap = i % 2 == 0; row.toModify = i == 1;
                                   row.fromOnline = i % 3 != 0; row.fromMap = i == 2; row.fromModify = i == 3;
                               }
                               dirtyAll(); place(c, d); placeWindow(d[0],40,60,520,520,true);
                           } });
        scenes.push_back({ "newui-people-" + theme, world, { themedDoc(LLNewUIDocs::kToolsRml, light), themedDoc(LLNewUIWindowDocs::kPeopleRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open          = false;
                               gModel.people.active = true;
                               gModel.people.menuOpen = true;
                               gModel.people.menuX  = 120;
                               gModel.people.menuY  = 110;
                               dirtyAll();
                               place(c, d);
                               placeWindow(d[1], 40, 60, 360, 520, true);
                           } });
        // The Menu as board 3 draws it (World open, the pointer on Mini-map's pin), with Status bar
        // open, and the keyboard in Me's second column with Advanced and Develop shown.
        for (int variant = 0; variant < 4; ++variant)
            scenes.push_back({ std::string(variant == 0 ? "newui-menu-board3-" : variant == 1 ? "newui-menu-status-" : variant == 2 ? "newui-menu-keys-"
                                                                                                                : "newui-menu-sub-") + theme, world,
                               { themedDoc(LLNewUIDocs::kBarRml, light), themedDoc(LLNewUIStatusDocs::kStatusRml, light),
                                 themedDoc(LLNewUIStatusDocs::kStatusMenuRml, light) },
                               [variant](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   labStatusBoard1();
                                   gModel.open = false;
                                   dirtyAll();
                                   labPlaceTopBar(c, { d[0], d[1] }, 4.f);
                                   labMenuBoard3(c, d, variant);
                               } });
        for (int append=0;append<2;++append)
            for (const std::string surface : {"chat","rail","picker","people","card","request"})
                scenes.push_back({"newui-display-names-"+surface+"-"+std::to_string(append)+"-"+theme,world,
                    {themedDoc(surface=="people" ? LLNewUIWindowDocs::kPeopleRml : LLNewUIWindowDocs::kChatRml,light)},
                    [append,surface](Rml::Context* c,const std::vector<Rml::ElementDocument*>& d)
                    {
                        resetState(); gModel.open=false;
                        const auto label=slnewui::newuiAvatarName("Aurora Moonflower","example.tester",false,bool(append));
                        gModel.chat.peer=label; gModel.chat.grouped=true; gModel.chat.older=false;
                        for (auto& message:gModel.chat.msgs)
                        {
                            if (!message.sys && !message.object) { message.sender=label; message.from=label+": "; }
                            message.rich="Hello <span class=\"chatlink\">"+LLNewUIKit::escapeText(label)+"</span>, welcome back.";
                            message.cardTitle=label;
                        }
                        if (!gModel.chat.tabs.empty()) gModel.chat.tabs[0].nearby=true;
                        for (auto& tab:gModel.chat.tabs) if (!tab.nearby && !tab.group) tab.name=label;
                        gModel.chat.contacts.clear(); gModel.chat.pickerLabels.assign(4,label);
                        gModel.chat.pickerFriendCount=4;
                        gModel.chat.pickerQuery.clear(); gModel.chat.pickerSelected=0;
                        for (int i=0;i<4;++i)
                        {
                            Contact contact; contact.name=label; contact.online=i<2; contact.offline=!contact.online;
                            contact.toOnline=true; contact.toMap=i==0; contact.fromOnline=true;
                            gModel.chat.contacts.push_back(std::move(contact));
                        }
                        for (auto& row:gModel.people.rows) if (!row.group) row.name=label;
                        gModel.chat.active=true; gModel.people.active=true;
                        gModel.chat.pickerOpen=surface=="picker";
                        if (surface=="request" && !gModel.chat.msgs.empty())
                        {
                            auto& message=gModel.chat.msgs.back();
                            message.rich=LLNewUIKit::escapeText(label)+" has offered to teleport you.";
                            message.requestPresent=true; message.requestId="synthetic-request";
                            message.requestButtons={{"Teleport","Teleport",false},{"Cancel","Cancel",false}};
                        }
                        dirtyAll(); place(c,d); placeWindow(d[0],40,60,600,580,true);
                        c->Update();
                        if(surface=="rail") d[0]->SetAttribute("rail-test-state",1);
                        if(surface=="card")
                        {
                            auto* popup=slnewui::avatarHoverCard(d[0],label,"Synthetic resident profile",gIcons+"/fixture-avatar-1.png",1);
                            c->Update(); slnewui::positionAvatarHoverCard(d[0],popup,260,200);
                        }
                    }});
        const std::vector<std::string> requestKinds={"teleport-offer","teleport-request","friendship","inventory","group-invite","group-notice","payment","debit-permission","restriction-permission"};
        for(size_t kind=0;kind<requestKinds.size();++kind)
            for(int answered=0;answered<2;++answered)
                scenes.push_back({"newui-chat-request-"+requestKinds[kind]+"-"+std::to_string(answered)+"-"+theme,world,
                    {themedDoc(LLNewUIWindowDocs::kChatRml,light)},
                    [kind,answered](Rml::Context* c,const std::vector<Rml::ElementDocument*>& d)
                    {
                        resetState(); gModel.open=false; gModel.chat.msgs.clear(); gModel.chat.older=false;
                        Line line; line.sys=true; line.time="14:00"; line.requestPresent=true; line.requestId="synthetic-request";
                        switch(kind)
                        {
                        case 0: line.text="Example Friend has offered to teleport you to a synthetic destination. Accepting will move your avatar."; line.requestButtons={{"Teleport","Teleport"},{"Cancel","Cancel"}}; break;
                        case 1: line.text="Example Friend would like you to offer them a teleport. Send a teleport offer?"; line.requestButtons={{"Yes","Yes"},{"No","No"}}; break;
                        case 2: line.text="Example Friend is offering friendship. Would you like to become friends?"; line.requestButtons={{"Accept","Accept"},{"Decline","Decline"}}; break;
                        case 3: line.text="Example Friend has given you a synthetic notecard: Example information."; line.requestButtons={{"Accept","Accept"},{"Show","Show"},{"Discard","Discard"},{"Mute","Block"}}; break;
                        case 4: line.text="Example Builders invites you to join their group. The membership fee is L$25."; line.requestButtons={{"Join","Join"},{"Decline","Decline"},{"Info","Info"}}; break;
                        case 5: line.text="Topic: Example meeting. Message: A synthetic group notice with an attached notecard."; line.requestButtons={{"__group_show","Show Example meeting notecard"},{"__group_ok","OK"}}; break;
                        case 6: line.text="Confirm that you want to pay L$250 to Example Friend."; line.requestButtons={{"OK_okcancelignore","Pay"},{"Cancel_okcancelignore","Cancel"}}; break;
                        case 7: line.text="Warning: Synthetic object requests permission to debit your account. Do not allow access unless you fully understand why it needs access to your account."; line.requestButtons={{"Grant","Allow total access"},{"Deny","Deny"}}; break;
                        default: line.text="Example Friend requests a list of your current RLV restrictions. Allow this request?"; line.requestButtons={{"Allow","Allow"},{"Always Allow","Always Allow"},{"Deny","Deny"}}; break;
                        }
                        if(answered)
                        {
                            line.requestStatus=kind==5?"Attachment received; answered":"Answered: "+line.requestButtons.front().label;
                            for(auto& button:line.requestButtons) button.disabled=true;
                        }
                        line.rich=LLNewUIKit::escapeText(line.text); gModel.chat.msgs.push_back(std::move(line));
                        dirtyAll(); place(c,d); placeWindow(d[0],40,60,600,500,true);
                    }});
        for (int state=0;state<4;++state)
            scenes.push_back({ "newui-chat-im-zoom-"+std::to_string(state)+"-"+theme,world,
                {themedDoc(LLNewUIWindowDocs::kChatRml,light)},
                [state](Rml::Context* c,const std::vector<Rml::ElementDocument*>& d)
                {
                    resetState(); gModel.open=false; gModel.chat.peer="Example Friend"; gModel.chat.current=1;
                    gModel.chat.acts={{"Profile",true},{"Offer teleport",true},{"Pay",true},{"Pop out",true}};
                    if(state>0) gModel.chat.acts.insert(gModel.chat.acts.begin(),{"Zoom in",true});
                    dirtyAll(); place(c,d); placeWindow(d[0],40,60,600,620,true);
                    if(state>=2) d[0]->SetAttribute("rail-test-state",1);
                    if(state==3)
                    {
                        gModel.chat.pickerOpen=true; gModel.chat.pickerLabels={"Avatar 1","Avatar 2"};
                        gModel.chat.pickerStatuses={"Online","Offline"}; gModel.chat.pickerFriendCount=2;
                        dirtyAll();
                    }
                }});
        scenes.push_back({ "newui-chat-link-menu-"+theme,world,
            {themedDoc(LLNewUIWindowDocs::kChatRml,light),themedDoc(LLNewUIStatusDocs::kStatusMenuRml,light)},
            [](Rml::Context* c,const std::vector<Rml::ElementDocument*>& d)
            {
                resetState(); gModel.open=false; gModel.chat.msgs.clear();
                Line line; line.sender="Synthetic object"; line.object=true; line.avatarUser=false;
                line.groupHead=true; line.time="14:00";
                line.rich="A person mentioned by an object: <span class=\"chatlink\" chat-url=\"secondlife:///app/agent/00000000-0000-0000-0000-000000000002/about\"><span>Example Friend</span></span>";
                gModel.chat.msgs.push_back(std::move(line)); gModel.chat.grouped=true;
                gModel.menuTitle="Example Friend";
                gModel.menuRows.insert(gModel.menuRows.begin()+3,{"Zoom in"});
                dirtyAll(); placeWindow(d[0],40,60,600,620,true);
                const auto extent=screenDp(c); auto* menu=d[1]->GetElementById("menu");
                menu->SetProperty("right",std::to_string(std::max(8,extent.w-680))+"dp");
                menu->SetProperty("top","280dp");
            }});
        scenes.push_back({ "newui-chat-menu-" + theme, world,
                           {themedDoc(LLNewUIWindowDocs::kChatRml, light), themedDoc(LLNewUIStatusDocs::kStatusMenuRml, light)},
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState(); gModel.open = false; gModel.menuSelected = 0;
                               dirtyAll(); placeWindow(d[0], 40, 60, 520, 440, true);
                               const auto extent = screenDp(c);
                               auto* menu = d[1]->GetElementById("menu");
                               menu->SetProperty("right", std::to_string(std::max(8, extent.w - 620)) + "dp");
                               menu->SetProperty("top", "110dp");
                           } });
        scenes.push_back({ "newui-chat-cards-" + theme, world, { themedDoc(LLNewUIWindowDocs::kChatRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState(); gModel.open = false;
                               gModel.chat.msgs.resize(3); gModel.chat.older = false;
                               for (size_t index = 0; index < 3; ++index)
                               {
                                   auto& line = gModel.chat.msgs[index];
                                   line.cardPresent = line.cardPicture = true;
                                   line.hist = false; line.groupHead = true; line.from = "Example Friend: ";
                                   line.sender = "Example Friend"; line.text.clear(); line.rich.clear();
                                   const auto file = index == 1 ? "fixture-avatar-0.png" : (index == 0 ? "fixture-place.png" : "fixture-preview.png");
                                   line.cardImage = "llphoto('" + gIcons + "/" + file + "')";
                               }
                               auto& placeCard = gModel.chat.msgs[0];
                               placeCard.rich = "Meet at the example park.";
                               placeCard.cardTitle = "Example Park";
                               placeCard.cardText = "A quiet public garden with a small pond, open paths and places to meet.";
                               auto& profileCard = gModel.chat.msgs[1];
                               profileCard.rich = "Here is the profile.";
                               profileCard.cardTitle = "Example Friend";
                               profileCard.cardText = "Resident — Building, exploring and making pictures. Synthetic profile biography.";
                               auto& image = gModel.chat.msgs[2];
                               image.rich = "A pasted image URL:"; image.cardIsImage = true;
                               image.cardTitle = "Image"; image.cardText = "Open image";
                               dirtyAll(); placeWindow(d[0], 20, 30, 660, 640, true);
                           } });
        scenes.push_back({ "newui-nearby-" + theme, world, { themedDoc(LLNewUIWindowDocs::kPeopleRml,light) },
                           [](Rml::Context* c,const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState(); gModel.open=false;
                               gModel.people.nearby=true; gModel.people.view=1;
                               gModel.people.countText="7 nearby"; gModel.people.filterHint="Filter nearby";
                               gModel.people.rangeLimited=false; gModel.people.active=true;
                               dirtyAll(); place(c,d); for (size_t i = 0; i < gModel.people.rows.size(); ++i)
                               {
                                   auto& row = gModel.people.rows[i];
                                   row.name = "Avatar " + std::to_string(i + 1);
                                   char distance[32];
                                   std::snprintf(distance,sizeof(distance),"%.1f m",double(i + 1) * 7.25);
                                   row.sub = distance;
                                   row.friendFlag = (i % 2 == 0); row.typing = (i % 3 == 0);
                                   row.speaking = (i % 4 == 0); row.chatRange = (i % 2 != 0);
                                   row.regionFlag = true; row.notes = (i % 3 == 1);
                                   row.online = true; row.offline = false;
                                   row.voice = true; row.parcelFlag = (i % 2 == 0);
                                   row.sitting = i == 2; row.payment = i == 0; row.muted = i == 3;
                                   if (i == 0) row.typing = row.speaking = row.friendFlag = row.chatRange = row.notes = true;
                               }
                               dirtyAll(); placeWindow(d[0],40,60,520,640,true);
                           } });
        // #703 task 21 (board 9): People at the board's size and place, Nearby with its range groups, friends
        // first (the friend colour, the icon), the first friend selected, and that friend's card beside it.
        scenes.push_back({ "newui-people9-" + theme, world,
                           { themedDoc(LLNewUIWindowDocs::kPeopleRml, light), themedDoc(LLNewUIPersonDocs::kPersonRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open = false;
                               PeopleModel& p = gModel.people;
                               p.active = true; p.view = 0; p.filter.clear(); p.filterHint = "Find someone nearby"; p.menuOpen = false;
                               struct S { const char* n; const char* m; bool f; bool sel; bool head; } rows[] = {
                                   { "Within chat range", "6", false, false, true }, { "Wren Halloway", "3 m", true, true, false },
                                   { "Juniper Vale", "12 m", true, false, false }, { "Fern Ashcombe", "31 m", true, false, false },
                                   { "Pip Larkspur", "8 m", false, false, false }, { "Tamsin Reed", "19 m", false, false, false },
                                   { "Otto Brindle", "24 m", false, false, false }, { "Further away", "3", false, false, true },
                                   { "Hollis Marsh", "52 m", false, false, false }, { "Isla Tanager", "64 m", false, false, false },
                                   { "Basil Fenwick", "88 m", false, false, false } };
                               p.rows.assign(48, PRow());
                               for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
                               {
                                   PRow& r = p.rows[i];
                                   r.used = true; r.header = rows[i].head; r.name = rows[i].n; r.sub = rows[i].m;
                                   r.friendFlag = rows[i].f; r.selected = rows[i].sel; r.person = true; r.more = !rows[i].head;
                                   r.initial = std::string(1, rows[i].n[0]);
                               }
                               { float y = 0.f; for (PRow& r : p.rows) { if (!r.used) continue; r.top = y; y += r.header ? 28.f : 22.f; } }
                               p.rows[1].more = true; // (the selected row shows its more)
                               p.count = 11; p.thumbH = 0;
                               gModel.people.menu.clear();
                               dirtyAll();
                               place(c, d);
                               placeWindow(d[0], 16, 40, 340, 422, true);
                               labPersonSample(true);
                               gPerson.handle.DirtyAllVariables();
                               placeIn(d[1], "pcard", 372, 72);
                           } });
        // #703 decision 19 (board 19): Nearby grouped by place, friends first in each, the marks after the names
        // (speaking, typing, your notes) and a new account's age chip; the order and lines are slpeople's own.
        scenes.push_back({ "newui-people19-" + theme, world, { themedDoc(LLNewUIWindowDocs::kPeopleRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open = false;
                               PeopleModel& p = gModel.people;
                               p.active = true; p.view = 0; p.filter.clear(); p.filterHint = "Find someone nearby"; p.menuOpen = false;
                               struct S { const char* n; float m; bool f, parcel, region, speak, type, notes; int age; } who[] = {
                                   { "Wren Halloway", 3.f, true, true, true, true, false, false, -1 },
                                   { "Pip Larkspur", 8.f, false, true, true, false, true, false, -1 },
                                   { "Tamsin Reed", 19.f, false, false, true, false, false, false, 900 },
                                   { "Juniper Vale", 12.f, true, true, true, false, false, false, -1 },
                                   { "Otto Brindle", 24.f, false, true, true, false, false, true, 1500 },
                                   { "Fern Ashcombe", 31.f, true, true, true, false, false, false, -1 },
                                   { "Clover Dunmore", 44.f, false, true, true, false, false, false, -1 },
                                   { "Hollis Marsh", 52.f, false, false, true, false, false, false, -1 },
                                   { "Isla Tanager", 64.f, false, false, true, false, false, false, 2 },
                                   { "Basil Fenwick", 88.f, false, false, true, false, false, false, -1 },
                                   { "Sable Quill", 210.f, false, false, false, false, false, false, -1 },
                                   { "Rowan Pike", 140.f, false, false, false, false, false, false, -1 } };
                               std::vector<slpeople::Item> items;
                               for (const S& w : who)
                               {
                                   slpeople::Item i; i.isFriend = w.f; i.dist = w.m; i.onParcel = w.parcel; i.inRegion = w.region; i.id = w.n;
                                   items.push_back(i);
                               }
                               std::vector<size_t> ord = slpeople::order(items, 20.f);
                               std::vector<slpeople::Item> sorted;
                               for (size_t i : ord) sorted.push_back(items[i]);
                               const std::vector<slpeople::Line> ls = slpeople::lines(sorted, 20.f);
                               p.rows.assign(48, PRow());
                               float y = 0.f;
                               for (size_t l = 0; l < ls.size() && l < p.rows.size(); ++l)
                               {
                                   PRow& r = p.rows[l];
                                   r.used = true; r.top = y; y += slpeople::lineHeight(ls[l]);
                                   if (ls[l].header)
                                   {
                                       r.header = true; r.name = slpeople::groupLabel(ls[l].group); r.sub = std::to_string(ls[l].count);
                                       continue;
                                   }
                                   const S& w = who[ord[ls[l].item]];
                                   r.name = w.n; r.sub = slpeople::distText(w.m); r.friendFlag = w.f; r.person = true;
                                   r.initial = slpeople::firstLetter(w.n);
                                   const unsigned marks = slpeople::marksShown(w.speak, w.type, w.notes);
                                   r.speakMark = marks & slpeople::kMarkSpeaking; r.typeMark = marks & slpeople::kMarkTyping;
                                   r.noteMark = marks & slpeople::kMarkNotes; r.ageChip = slpeople::ageChip(w.age, 7);
                                   r.marks = marks != 0u || !r.ageChip.empty();
                                   r.selected = std::string(w.n) == "Otto Brindle"; // (the board's pointer is on Otto's row)
                               }
                               p.count = int(ls.size()); p.thumbH = 0;
                               gModel.people.menu.clear();
                               dirtyAll();
                               place(c, d);
                               placeWindow(d[0], 16, 40, 340, 498, true);
                           } });
        // The row's own more (Nearby's radar extras) open on a row, and a search that left one range.
        scenes.push_back({ "newui-people9menu-" + theme, world, { themedDoc(LLNewUIWindowDocs::kPeopleRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open = false;
                               PeopleModel& p = gModel.people;
                               p.active = true; p.view = 0; p.filterHint = "Find someone nearby";
                               p.rows.assign(48, PRow());
                               const char* names[] = { "Pip Larkspur", "Tamsin Reed", "Otto Brindle" };
                               p.rows[0].used = true; p.rows[0].header = true; p.rows[0].name = "Within chat range"; p.rows[0].sub = "3";
                               for (size_t i = 0; i < 3; ++i)
                               {
                                   PRow& r = p.rows[i + 1];
                                   r.used = true; r.name = names[i]; r.sub = std::to_string(8 + 11 * i) + " m"; r.initial = std::string(1, names[i][0]);
                                   r.person = true; r.more = true; r.selected = i == 0; r.friendFlag = false;
                               }
                               { float y = 0.f; for (PRow& r : p.rows) { if (!r.used) continue; r.top = y; y += r.header ? 28.f : 22.f; } }
                               p.count = 4;
                               p.menuOpen = true; p.menuX = 150; p.menuY = 70;
                               p.menu = { { "Zoom in", true }, { "Track on map", true }, { "Face towards avatar", true }, { "Teleport to", true },
                                          { "Add to contact set", true }, { "Copy full name", true }, { "Copy UUID", true },
                                          { "Render normally", true }, { "Do not render", true }, { "Render fully", true } };
                               dirtyAll();
                               place(c, d);
                               placeWindow(d[0], 16, 40, 340, 422, true);
                           } });
        scenes.push_back({ "newui-nearby-menu-" + theme, world, { themedDoc(LLNewUIWindowDocs::kPeopleRml,light) },
                           [](Rml::Context* c,const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState(); gModel.open=false; gModel.people.nearby=true; gModel.people.view=1;
                               gModel.people.menuOpen=true; gModel.people.menuX=0; gModel.people.menuY=0;
                               gModel.people.menu.resize(34);
                               for (auto& item:gModel.people.menu) item={"Synthetic Nearby action",true};
                               dirtyAll(); place(c,d); placeWindow(d[0],40,60,320,460,true);
                           } });
        scenes.push_back({ "newui-inventory-" + theme, world,
                           { themedDoc(LLNewUIDocs::kToolsRml, light), themedDoc(LLNewUIWindowDocs::kInventoryRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               resetState();
                               gModel.open       = false;
                               gModel.inv.active = true;
                               gModel.inv.menuOpen = true;
                               gModel.inv.menuX  = 140;
                               gModel.inv.menuY  = 96;
                               dirtyAll();
                               place(c, d);
                               placeWindow(d[1], 40, 60, 380, 560, true);
                           } });
        // #703 round 3: a script's item menu as the controller builds it (slinv::itemMenu over the entries the
        // classic rules list for a script: no wear rows, Properties at the top level, More open), and a row's
        // inline rename with the whole name selected.
        for (int variant = 0; variant < 2; ++variant)
            scenes.push_back({ std::string(variant == 0 ? "newui-r3inv-menu-" : "newui-r3inv-rename-") + theme, world,
                               { themedDoc(LLNewUIWindowDocs::kInventoryRml, light), themedDoc(LLNewUIStatusDocs::kStatusMenuRml, light) },
                               [variant](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                               {
                                   resetState();
                                   gModel.open       = false;
                                   InvModel& v       = gModel.inv;
                                   v.active          = true;
                                   v.status          = "9 rows  \xc2\xb7  1 selected";
                                   const struct { const char *label, *icon, *twist; int indent; } tree[] = {
                                       { "Objects", "Inv_FolderClosed", "closed", 0 }, { "Scripts", "Inv_FolderOpen", "open", 0 },
                                       { "Door opener", "Inv_Script", "", 14 }, { "Greeter", "Inv_Script", "", 14 },
                                       { "Light switch", "Inv_Script", "", 14 }, { "Sit target", "Inv_Script", "", 14 },
                                       { "Sounds", "Inv_FolderClosed", "closed", 0 }, { "Textures", "Inv_FolderClosed", "closed", 0 },
                                       { "Trash", "Inv_TrashClosed", "closed", 0 } };
                                   for (size_t i = 0; i < v.rows.size(); ++i)
                                   {
                                       IRow& r = v.rows[i];
                                       r       = IRow();
                                       r.deco  = "none";
                                       if (i < sizeof(tree) / sizeof(tree[0]))
                                           r = { tree[i].label, std::string("llimage(") + tree[i].icon + ")", tree[i].twist, tree[i].indent, true, i == 3, false };
                                   }
                                   v.count        = 9;
                                   v.renaming     = variant == 1;
                                   v.renameTop    = 3;
                                   v.renameIndent = 14;
                                   v.rows[3].editing = variant == 1;
                                   dirtyAll();
                                   place(c, d);
                                   placeWindow(d[0], 40, 60, 380, 400, true);
                                   c->Update();
                                   if (variant == 1)
                                   {
                                       if (auto* in = dynamic_cast<Rml::ElementFormControlInput*>(d[0]->GetElementById("rename")))
                                       {
                                           in->SetValue("Greeter");
                                           in->Focus();
                                           in->Select();
                                       }
                                       d[1]->Hide();
                                       c->Update();
                                       return;
                                   }
                                   // the entries the classic rules list for a script (its bridge's buildContextMenu)
                                   const std::vector<std::pair<std::string, std::string>> listed = {
                                       { "Share", "Share" }, { "Open", "Open" }, { "Properties", "Properties" }, { "thumbnail", "Image..." },
                                       { "Copy Asset UUID", "Copy Asset UUID" }, { "Show in Main Panel", "Show in Main Panel" }, { "Rename", "Rename" },
                                       { "Cut", "Cut" }, { "Copy", "Copy" }, { "Paste", "Paste" }, { "Paste As Link", "Paste As Link" },
                                       { "Replace Links", "Replace Links" }, { "Delete", "Delete" }, { "New folder from selected", "Create folder from selected" },
                                       { "Add to Favorites", "Add to Favorites" }, { "Pin to Toolbar", "Pin to Toolbar" } };
                                   std::vector<std::string> shown;
                                   for (const auto& e : listed) shown.push_back(e.first);
                                   auto row = [&listed](const std::string& name)
                                   {
                                       MenuItemSample r;
                                       for (const auto& e : listed) if (e.first == name) r.label = e.second;
                                       r.tick = true;
                                       r.off  = name == "Paste" || name == "Paste As Link" || name == "Copy Asset UUID"; // nothing copied; no full rights
                                       return r;
                                   };
                                   std::vector<MenuItemSample> rows, fly;
                                   int moreAt = -1;
                                   for (const slinv::MenuSlot& slot : slinv::itemMenu(shown))
                                   {
                                       if (slot.lineAbove) { MenuItemSample line; line.sep = true; rows.push_back(line); }
                                       if (slot.isMore)
                                       {
                                           MenuItemSample more{ "More" };
                                           more.tick = more.branch = true;
                                           moreAt = int(rows.size());
                                           rows.push_back(more);
                                           for (const std::string& name : slot.more) fly.push_back(row(name));
                                       }
                                       else
                                       {
                                           rows.push_back(row(slot.name));
                                           rows.back().bad = slot.bad;
                                       }
                                   }
                                   labPinMenu(c, d, 200, 150, rows, moreAt, fly);
                               } });
        // #703 task 20 (board 8): the person card at the board's place, and the person menu where the board
        // draws it apart (top right); board 9: a friend's card; and a friend's card with its more menu open.
        scenes.push_back({ "newui-person8-" + theme, world, { themedDoc(LLNewUIPersonDocs::kPersonRml, light) },
                           [](Rml::Context*, const std::vector<Rml::ElementDocument*>& d)
                           {
                               labPersonSample(false);
                               gPerson.menuOn = true;
                               gPerson.items  = { { "Message" }, { "Profile" }, { "Add friend" }, { "Offer teleport" },
                                                  { "More", true, false, true }, { "Copy this line" },
                                                  { "Block", true, true, false, true }, { "Report" } };
                               gPerson.handle.DirtyAllVariables();
                               placeIn(d[0], "pcard", 336, 440);
                               placeIn(d[0], "pmenu", 1056, 80);
                           } });
        scenes.push_back({ "newui-person9-" + theme, world, { themedDoc(LLNewUIPersonDocs::kPersonRml, light) },
                           [](Rml::Context*, const std::vector<Rml::ElementDocument*>& d)
                           {
                               labPersonSample(true);
                               gPerson.handle.DirtyAllVariables();
                               placeIn(d[0], "pcard", 372, 72);
                           } });
        scenes.push_back({ "newui-personmore-" + theme, world, { themedDoc(LLNewUIPersonDocs::kPersonRml, light) },
                           [](Rml::Context*, const std::vector<Rml::ElementDocument*>& d)
                           {
                               labPersonSample(true);
                               gPerson.picOn = true;
                               gPerson.pic   = "llavatar('" + gIcons + "/Default_Outfit_Photo.png')"; // (a sample picture: round)
                               gPerson.face[2].on = false; // offline: Offer teleport greyed, the empty ring
                               gPerson.dot        = 2;
                               gPerson.cap        = "wren.halloway \xc2\xb7 offline";
                               gPerson.menuOn = true;
                               gPerson.items  = { { "Request teleport" }, { "Find on the map" }, { "Call", false }, { "Share an item" },
                                                  { "Invite to a group" }, { "Look at" }, { "Copy name" }, { "Copy profile link" },
                                                  { "Remove friend", true, true, false, true }, { "Block", true, false, false, true },
                                                  { "Report" } };
                               gPerson.handle.DirtyAllVariables();
                               placeIn(d[0], "pcard", 40, 72);
                               placeIn(d[0], "pmenu", 176, 182);
                           } });
        // #703 decision 14 (board 14): the world menu's eight menus at the board's places.
        scenes.push_back({ "newui-worldmenu-" + theme, world, { themedDoc(LLNewUIWorldMenuDocs::kWorldMenuRml, light) },
                           [](Rml::Context*, const std::vector<Rml::ElementDocument*>&) { labWorldMenus(); } });
        // owner 2026-11-29: a friend's Permissions › from the person menu (Wren, from a name) and the world menu.
        scenes.push_back({ "newui-personperms-" + theme, world, { themedDoc(LLNewUIPersonDocs::kPersonRml, light) },
                           [](Rml::Context*, const std::vector<Rml::ElementDocument*>& d)
                           {
                               labPersonSample(true);
                               gPerson.cardOn = false;
                               const slperson::Facts f = labFriendFacts();
                               const std::vector<slperson::Item> items = slperson::menu(f), sub = slperson::permsMenu(f);
                               gPerson.menuOn   = true;
                               gPerson.subOn    = true;
                               gPerson.items    = labPersonRows(items, slperson::Act::Permissions);
                               gPerson.subItems = labPersonRows(sub, slperson::Act::Message);
                               gPerson.handle.DirtyAllVariables();
                               placeIn(d[0], "pmenu", 40, 72);
                               // (its first row level with Permissions, the menu's third row: slperson::placeSub)
                               placeIn(d[0], "psub", 40 + int(slperson::kMenuW + slperson::kSubGapDp), 72 + 2 * int(slperson::kRowDp));
                           } });
        scenes.push_back({ "newui-worldperms-" + theme, world, { themedDoc(LLNewUIWorldMenuDocs::kWorldMenuRml, light) },
                           [](Rml::Context*, const std::vector<Rml::ElementDocument*>&) { labWorldPerms(); } });
        // #703 Profile (board 9b): Wren's page at the board's place and size with the Copy menu open; your own
        // page with a changed field (the footer); your page as others see it (the bar).
        scenes.push_back({ "newui-profile9b-" + theme, world, { themedDoc(LLNewUIProfileDocs::kProfileRml, light) },
                           [](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
                           {
                               labProfileSample(false, false);
                               placeWindow(d[0], 16, 40, 468, 540, true);
                               labProfilePop(c, d[0], "pcopy", 280.f);
                           } });
        scenes.push_back({ "newui-profileown-" + theme, world, { themedDoc(LLNewUIProfileDocs::kProfileRml, light) },
                           [](Rml::Context*, const std::vector<Rml::ElementDocument*>& d)
                           {
                               labProfileSample(true, false);
                               placeWindow(d[0], 16, 40, 468, 540, true);
                           } });
        scenes.push_back({ "newui-profileprev-" + theme, world, { themedDoc(LLNewUIProfileDocs::kProfileRml, light) },
                           [](Rml::Context*, const std::vector<Rml::ElementDocument*>& d)
                           {
                               labProfileSample(true, true);
                               placeWindow(d[0], 16, 40, 468, 540, true);
                           } });
        for (size_t index = firstScene; index < scenes.size(); ++index)
        {
            auto prepare = std::move(scenes[index].prepare);
            scenes[index].prepare = [prepare = std::move(prepare), light](Rml::Context* c,
                const std::vector<Rml::ElementDocument*>& documents)
            {
                if (prepare) prepare(c, documents);
                // boards 7a-7c draw their own pictures and chat colours (no fixtures)
                const bool boardChat = std::any_of(gModel.chat.tabs.begin(), gModel.chat.tabs.end(), [](const Tab& t) { return !t.initials.empty(); });
                for (size_t i=0;i<gModel.chat.tabs.size() && !boardChat;++i)
                {
                    auto& tab=gModel.chat.tabs[i];
                    tab.nearby=i==0; tab.group=i==2; tab.online=i==1; tab.offline=i>2 && i%2==0;
                    tab.friendFlag=i==1; tab.typing=i==1; tab.pictureReady=i>0;
                    tab.avatar="llavatar('"+gIcons+"/fixture-avatar-"+std::to_string(i%4)+".png')";
                }
                gModel.chat.contacts.clear();
                for (size_t i=0;i<gModel.chat.pickerLabels.size();++i)
                {
                    Contact row; row.name=gModel.chat.pickerLabels[i]; row.group=int(i)>=gModel.chat.pickerFriendCount;
                    row.online=!row.group && gModel.chat.pickerStatuses[i]=="Online"; row.offline=!row.group && !row.online;
                    row.pictureReady=true; row.avatar="llavatar('"+gIcons+"/fixture-avatar-"+std::to_string(i%4)+".png')";
                    row.toOnline=true; row.toMap=i%2==0; row.toModify=i==1;
                    row.fromOnline=i%3!=0; row.fromMap=i==2; row.fromModify=i==3;
                    gModel.chat.contacts.push_back(std::move(row));
                }
                for (size_t message = 0; message < gModel.chat.msgs.size() && !boardChat; ++message)
                {
                    auto& line = gModel.chat.msgs[message];
                    const std::array<float, 4> color = line.self ? std::array{1.f, 1.f, .25f, 1.f} :
                        line.sys ? std::array{.65f, .65f, .65f, 1.f} : message % 3 == 0 ?
                        std::array{.3f, .9f, .9f, 1.f} : std::array{1.f, 1.f, 1.f, 1.f};
                    line.color = LLNewUIKit::chatColor(color, light ? LLNewUIKit::Theme::Light : LLNewUIKit::Theme::Dark);
                    line.friendFlag = line.sender.starts_with("Ada");
                    line.offline = false;
                    line.avatarUser = !line.sys && !line.object;
                    line.pictureReady = line.avatarUser;
                    line.avatar = "llavatar('" + gIcons + "/fixture-avatar-" + std::to_string(message % 4) + ".png')";
                }
                for (size_t rowIndex = 0; rowIndex < gModel.people.rows.size(); ++rowIndex)
                {
                    auto& row = gModel.people.rows[rowIndex];
                    if (!row.initial.empty()) continue; // (task 21's scenes draw the stand-in: no fixture picture)
                    row.person = !row.group;
                    row.pictureReady = row.used && row.person;
                    row.avatar = "llavatar('" + gIcons + "/fixture-avatar-" + std::to_string(rowIndex % 4) + ".png')";
                }
                dirtyAll(); c->Update();
                for (auto* document:documents)
                {
                    const int timestampRow=document->GetAttribute<int>("timestamp-test",-1);
                    if(timestampRow<0) continue;
                    Rml::ElementList messages;
                    document->GetElementById("msgs")->GetElementsByClassName(messages,"msg");
                    messages.erase(std::remove_if(messages.begin(),messages.end(),[](auto* e){return !e->IsVisible(true);}),messages.end());
                    if(timestampRow>=int(messages.size())) continue;
                    auto* message=messages[size_t(timestampRow)];
                    const float pointerX=message->GetAbsoluteLeft()+30*c->GetDensityIndependentPixelRatio();
                    const float pointerY=message->GetAbsoluteTop()+8*c->GetDensityIndependentPixelRatio();
                    c->ProcessMouseMove(int(pointerX),int(pointerY),0);
                    c->Update();
                    if(document->GetAttribute<int>("hover-card-test",0)==1)
                    {
                        auto* popup=slnewui::avatarHoverCard(document,"Example Person","Synthetic cached profile — no new request pathway.",gIcons+"/fixture-avatar-1.png",1);
                        c->Update();
                        slnewui::positionAvatarHoverCard(document,popup,pointerX,pointerY);
                    }
                }
                for (auto* document:documents)
                    if (auto* rail=document->GetElementById("conversationRail"))
                    {
                        const int state=document->GetAttribute<int>("rail-test-state",-1);
                        if (state==1 || state==3) { if (auto* button=document->GetElementById("railConversation-1")) button->Focus(true); }
                        else if (state==2)
                        {
                            const auto p=rail->GetAbsoluteOffset(Rml::BoxArea::Border);
                            c->ProcessMouseMove(int(p.x+12),int(p.y+80),0);
                        }
                        else if (state==4)
                        {
                            const auto p=rail->GetAbsoluteOffset(Rml::BoxArea::Border);
                            c->ProcessMouseMove(int(p.x+8),int(p.y+400),0);
                            document->Focus();
                        }
                        else if (document->GetAttribute<int>("timestamp-test",-1)<0) { c->ProcessMouseMove(0,0,0); if (state==0) document->Focus(); }
                        int beat=-1; slnewui::updateConversationRail(rail,c,0.4,beat,true,state==1 || state==3);
                    }
            };
        }
    }
    // #703 decision 18 (board 18, Slipstream's colours): People with its card and the Chat panel on Wren's
    // conversation together, as the board lays them out: board 9's People scene and board 7b's Chat scene in one;
    // beside the panel the stream with a line addressed to you, its violet next to the purple accent.
    for (const std::string theme : { "dark", "light" })
    {
        const bool light = theme == "light";
        const LabScene* people = nullptr;
        const LabScene* chat   = nullptr;
        for (const LabScene& s : scenes)
        {
            if (s.name == "newui-people9-" + theme) people = &s;
            if (s.name == "newui-chat7b-" + theme) chat = &s;
        }
        if (!people || !chat || people->rmls.size() != 2 || chat->rmls.size() != 1)
            continue;
        LabScene both{ "newui-colours18-" + theme, people->world, people->rmls, nullptr };
        both.rmls.push_back(chat->rmls.front());
        both.rmls.push_back(themedDoc(LLNewUIStreamDocs::kStreamRml, light));
        both.prepare = [p = people->prepare, ch = chat->prepare, light](Rml::Context* c, const std::vector<Rml::ElementDocument*>& d)
        {
            ch(c, { d[2] });
            const ChatModel conversation = gModel.chat; // (People's scene resets the sample)
            p(c, { d[0], d[1] });
            gModel.chat = conversation;
            dirtyAll();
            placeWindow(d[0], 16, 40, 340, 300, true); // the board's People, above the Chat panel
            LabStreamLine said, toYou;
            said.who = "Fern Ashcombe:"; said.sep = " "; said.text = "the walk starts at the tower, right?"; said.color = light ? "#1b1d22ff" : "#e8eaedff";
            toYou = said; toYou.who = "Juniper Vale:"; toYou.text = "save me a lantern?"; toYou.im = true;
            said.first = true; toYou.last = true;
            gStream.lines = { said, toYou };
            gStream.grip = false; gStream.pill.clear();
            gStream.handle.DirtyAllVariables();
            const Places         s = screenDp(c);
            const slstream::Area a{ float(s.w), float(s.h), 44.f };
            placeStream(d[3], slstream::follow(a, slstream::Dock::Floating, { 24.f, float(s.h) - 48.f - 288.f, 428.f, 288.f }, true));
            c->Update();
        };
        scenes.push_back(std::move(both));
    }
    for (LabScene& scene : labNewUIStatusScenes(context)) // the status bar and its menus (rmluilab_newui_status.cpp)
        scenes.push_back(std::move(scene));
    return scenes;
}

void labAppendSyntheticChatMessage()
{
    Line line;
    line.from=line.sender="Synthetic sender";
    line.text=line.rich="Synthetic appended line";
    line.time="14:06";
    auto& lines=gModel.chat.msgs;
    if (lines.size()>=80) lines.erase(lines.begin());
    lines.push_back(std::move(line));
    gModel.chatModel.DirtyVariable("msgs");
}
