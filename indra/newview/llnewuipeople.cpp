// #703 The new interface's People window on the window framework (llnewuiwindow.h): friends,
// nearby, groups, recent and blocked, bound to the viewer's models (LLAvatarTracker, LLWorld,
// gAgent's groups, LLRecentPeople, LLMuteList), with the classic actions run through the viewer's
// own functions (LLAvatarActions, LLGroupActions): IM, profile, teleport offer / request, pay, map,
// share, call, friendship, group invite, block. The parity list: doc/newui-windows.md.
#include "llviewerprecompiledheaders.h"

#include "llnewuiwindow.h"
#include "llnewuiavatar.h"
#include "llnewuiperson.h" // #703 task 20: the person card and menu
#include "llnewuipeoplelist.h" // #703 task 21, decision 19: views, place groups, marks, tooltip
#include "llrmluiatlas.h"
#include "llnewuiwindowdocs.h"
#include "llnewuiwindowkinds.h"
#include "llnewuiwinparts.h"

#include "llagent.h"
#include "llanimationstates.h"
#include "lluictrlfactory.h"
#include "llui.h"
#include "llviewerregion.h"
#include "llviewerobjectlist.h"
#include "llvoavatar.h"
#include "llvoiceclient.h"
#include "fsradar.h"
#include "fscommon.h"
#include "rlvactions.h"
#include "llavataractions.h"
#include "slavataractions.h"
#include "fsradarmenu.h"
#include "fsfloateravataralign.h"
#include "lllogchat.h"
#include "llavatarnamecache.h"
#include "llcallingcard.h"
#include "llgroupactions.h"
#include "llmutelist.h"
#include "llrecentpeople.h"
#include "llviewercontrol.h"
#include "llviewerparcelmgr.h"
#include "llworld.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>
#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace
{
constexpr int   kPool  = 48; // row slots: the most a tall window shows
constexpr char  kViewSetting[] = "UINewPeopleView"; // the last view (a plain open reopens it; the first time Nearby)

// Board 9's order (slpeople::View).
enum View
{
    Nearby,
    Friends,
    Groups,
    Recent,
    Blocked,
    ViewCount
};
static_assert(int(ViewCount) == slpeople::kViews && int(Nearby) == slpeople::kDefaultView, "the views are slpeople's");
const char* const kViewHints[ViewCount] = { "Find someone nearby", "Find a friend", "Find a group", "Find someone you met",
                                            "Find someone blocked" };

struct Row
{
    std::string name, sub, statusTip, id, initial;
    std::string avatar = "none", pictureSource;
    bool        pictureReady = false, person = true;
    bool        friendFlag = false; // the friend colour with the friend icon (rule 6.5), in lists only
    bool        online = false, used = false, selected = false, group = false, offline = false;
    float       top    = 0.f;    // dp from the list's top
    bool        header = false;  // a range's line ("Within chat range", its count in `sub`)
    bool        showDot = false; // presence on the picture's corner (Friends, Recent)
    bool        more = false;    // Nearby: the row's own "more" (the radar extras)
    std::string nameTip;         // the name's own tooltip: the row's, or the name alone where it has none
    bool        speakMark = false, typeMark = false, noteMark = false; // decision 19: the marks after the name
    bool        marks = false;   // any mark or the age chip (their box after the name)
    std::string ageChip;         // decision 19: "2 days" for an account no older than the age alert's value
};
struct Entry
{
    bool        typing = false, speaking = false, notes = false; // Nearby's live readouts (decision 19)
    bool        onParcel = false, inRegion = false;              // Nearby's place (decision 19)
    std::string ageChip;                                         // a new account's age in words
    LLUUID      id;
    std::string name, sub, folded, status, statusTip, sortName;
    bool resident = true;
    bool        isFriend = false; // a friend (the friend colour and icon; false under @shownames)
    bool        online = false, group = false;
    F32         dist   = 0.f;
    LLMute      mute{ LLUUID::null };
};

std::string fold(std::string s)
{
    return utf8str_tolower(s);
}

std::string nameOf(const LLUUID& id)
{
    return slnewui::newuiAvatarName(id);
}

class PeopleWindow final : public LLNewUIWindow
{
public:
    PeopleWindow()
    {
        for (int v = 0; v < ViewCount; ++v)
            mViews.push_back(slpeople::viewName(v));
        mRows.resize(kPool);
        // A plain open reopens the last view (UINewPeopleView); the first time, and for a garbage value, Nearby.
        mView       = gSavedSettings.controlExists(kViewSetting) ? slpeople::clampView(gSavedSettings.getU32(kViewSetting)) : int(Nearby);
        mFilterHint = kViewHints[mView];
    }
    const char* rml() const override { return LLNewUIWindowDocs::kPeopleRml; }
    const char* model() const override { return "people"; }
    const char* openField() const override { return "filter"; }
    bool bind(Rml::DataModelConstructor& m) override
    {
        if (auto r = m.RegisterStruct<Row>())
        {
            r.RegisterMember("name", &Row::name);
            r.RegisterMember("id", &Row::id);
            r.RegisterMember("initial", &Row::initial);
            r.RegisterMember("avatar", &Row::avatar);
            r.RegisterMember("pictureReady", &Row::pictureReady);
            r.RegisterMember("person", &Row::person);
            r.RegisterMember("sub", &Row::sub);
            r.RegisterMember("friendFlag", &Row::friendFlag);
            r.RegisterMember("statusTip", &Row::statusTip);
            r.RegisterMember("online", &Row::online);
            r.RegisterMember("offline", &Row::offline);
            r.RegisterMember("used", &Row::used);
            r.RegisterMember("selected", &Row::selected);
            r.RegisterMember("group", &Row::group);
            r.RegisterMember("header", &Row::header);
            r.RegisterMember("showDot", &Row::showDot);
            r.RegisterMember("more", &Row::more);
            r.RegisterMember("top", &Row::top);
            r.RegisterMember("nameTip", &Row::nameTip);
            r.RegisterMember("speakMark", &Row::speakMark);
            r.RegisterMember("typeMark", &Row::typeMark);
            r.RegisterMember("noteMark", &Row::noteMark);
            r.RegisterMember("ageChip", &Row::ageChip);
            r.RegisterMember("marks", &Row::marks);
        }
        m.RegisterArray<std::vector<Row>>();
        m.RegisterArray<std::vector<std::string>>();
        llnewuiRegisterItems(m);
        m.Bind("views", &mViews);
        m.Bind("view", &mView);
        m.Bind("filter", &mFilter);
        m.Bind("filterHint", &mFilterHint);
        m.Bind("rows", &mRows);
        m.Bind("count", &mScroll.count);
        m.Bind("emptyText", &mEmptyText);
        m.Bind("thumbTop", &mScroll.thumbTop);
        m.Bind("thumbH", &mScroll.thumbH);
        m.Bind("menu", &mMenu);
        m.Bind("menuOpen", &mMenuOpen);
        m.Bind("menuX", &mMenuX);
        m.Bind("menuY", &mMenuY);
        m.BindEventCallback("setView", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            { if (!a.empty()) setView(a[0].Get<int>()); });
        m.BindEventCallback("scroll", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                if (a.empty()) return;
                                mScroll.first += a[0].Get<float>() > 0 ? 3 : -3;
                                fill();
                            });
        // Rows are named by the avatar (or group) id the row showed, never by its slot: the list may have been
        // redrawn between the pointer arriving and the press.
        m.BindEventCallback("press", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                if (!selectId(idArg(a)))
                                    return; // a range's line, or someone who has left: nothing to open
                                // #703 task 20 (rule 7.9, board 9): a person's row opens their card beside
                                // the panel on a click (not on the row's own more), their menu on a
                                // right-click; groups keep the panel's menu.
                                // The panel's own menu for someone else closes first (it never acts on the
                                // new selection: it runs on mMenuFor). Where the card cannot open (camera
                                // mode, Video Studio, before login), the panel's own menu as before.
                                // RLVa's @shownames as classic: in the Nearby list only.
                                const Entry* sel = selectedEntry();
                                const bool person = sel && personRow(*sel);
                                const slperson::List rlv = listKind();
                                if (buttonOf(e) == 1)
                                {
                                    closeMenu();
                                    if (!person || !LLNewUIPerson::instance().openMenu(sel->id, e, rlv))
                                        openMenu(&e);
                                }
                                else if (person && buttonOf(e) == 0 && !onRowControl(e))
                                    if (Rml::Element* at = e.GetCurrentElement())
                                    {
                                        closeMenu();
                                        LLNewUIPerson::instance().openCard(sel->id, at->GetOwnerDocument(), true, 32.f, rlv);
                                    }
                            });
        m.BindEventCallback("activate", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& a)
                            {
                                if (onRowControl(event) || !selectId(idArg(a))) return;
                                LLNewUIPerson::instance().close(); // (task 20: the double click's card)
                                run(mView == Groups ? "chat" : mView == Nearby ? "zoom" : mView == Blocked ? "profile" : "im");
                            });
        // The row's own more (Nearby): the radar extras, People's own menu for that person.
        m.BindEventCallback("rowMore", [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList& a)
                            {
                                if (buttonOf(event) != 0) return; // (a right press goes on to the row: the person menu)
                                event.StopPropagation();
                                if (!selectId(idArg(a))) return;
                                LLNewUIPerson::instance().close();
                                const bool wasOpen = mMenuOpen && mMenuFor == mSelected;
                                closeMenu();
                                if (!wasOpen) openMenu(&event);
                            });
        // A right press on the list's empty space in Groups: the panel's menu (Create a group, Search groups).
        m.BindEventCallback("listDown", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&)
                            {
                                if (mView != Groups || buttonOf(e) != 1) return;
                                for (Rml::Element* t = e.GetTargetElement(); t; t = t->GetParentNode())
                                    if (t->IsClassSet("vrow")) return;
                                closeMenu();
                                mMenuFor = LLUUID::null;
                                mSelected.setNull();
                                fill();
                                openMenu(&e);
                            });
        // The Groups view's empty state: the two things that are not about a group yet.
        m.BindEventCallback("groupAct", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                if (a.empty()) return;
                                if (a[0].Get<int>() == 0) LLGroupActions::createGroup();
                                else LLGroupActions::search();
                            });
        m.BindEventCallback("menuRun", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                const size_t i = a.empty() ? mMenu.size() : size_t(a[0].Get<int>());
                                if (i < mMenu.size() && mMenu[i].on)
                                {
                                    const std::string id = mMenu[i].id;
                                    const LLUUID      who = mMenuFor; // (who it was opened for, not the selection now)
                                    closeMenu();
                                    run(id, entryOf(who));
                                }
                            });
        m.BindEventCallback("bodyDown", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&)
                            {
                                // A press outside the menu closes it (the right press that opened it excepted).
                                if (!mMenuOpen) return;
                                for (Rml::Element* t = e.GetTargetElement(); t; t = t->GetParentNode())
                                    if (t->GetId() == "menu" || (buttonOf(e) == 1 && (t->IsClassSet("vrow") || t->GetId() == "list")) || t->IsClassSet("more"))
                                        return;
                                closeMenu();
                            });
        return true;
    }

    void mediaChanged() override { mImageNext = 0; }

    bool sync(F64 now) override
    {
        // The list follows its model at 1 Hz (names arriving, people coming and going), the
        // filter and the window's height at once.
        const float height = listHeightDp();
        bool        again  = height != mListH || mFilter != mLastFilter;
        if (now >= mNext)
        {
            mNext = now + 1.0;
            collect();
            again = true;
        }
        if (again)
        {
            if (mFilter != mLastFilter)
            {
                mLastFilter   = mFilter;
                mScroll.first = 0;
                applyFilter();
            }
            mListH = height;
            fill();
        }
        if (now >= mImageNext) { mImageNext = now + .25; refreshPictures(); }
        return false;
    }

    bool onKey(KEY key, MASK mask) override
    {
        // The views by keyboard: Ctrl+PageDown / Ctrl+PageUp, wrapping.
        if (mask == MASK_CONTROL && (key == KEY_PAGE_UP || key == KEY_PAGE_DOWN))
        {
            setView((mView + (key == KEY_PAGE_DOWN ? 1 : ViewCount - 1)) % ViewCount);
            return true;
        }
        // Shift+F10: the selected row's menu, as a right-click on it (the person menu for a person).
        if (mask == MASK_SHIFT && key == KEY_F10)
            return openRowMenu(false);
        if (mask != MASK_NONE)
            return false;
        const int sel = selectedIndex();
        switch (key)
        {
            case KEY_RIGHT: return openRowMenu(true); // the row's more (the radar extras, a group's actions)
            case KEY_UP: select(std::max(0, sel - 1)); return true;
            case KEY_DOWN: select(std::min(int(mShown.size()) - 1, sel + 1)); return true;
            case KEY_PAGE_UP: select(std::max(0, sel - mScroll.fit)); return true;
            case KEY_PAGE_DOWN: select(std::min(int(mShown.size()) - 1, sel + mScroll.fit)); return true;
            case KEY_RETURN:
                if (sel >= 0)
                    run(mView == Groups ? "chat" : "im");
                return sel >= 0;
            default: return false;
        }
    }
    bool onFieldKey(Rml::Element*, KEY key, MASK mask) override
    {
        if ((key == KEY_DOWN || key == KEY_UP) ||
            (mask == MASK_SHIFT && key == KEY_F10) || (mask == MASK_CONTROL && (key == KEY_PAGE_UP || key == KEY_PAGE_DOWN)))
            return onKey(key, mask); // from the filter straight into the list
        return false;
    }
    bool onReturn(Rml::Element* field, MASK) override
    {
        if (field && field->IsClassSet("permission")) return false; // the button owns Enter
        if (selectedIndex() < 0 && !mShown.empty())
            select(0);
        return onKey(KEY_RETURN, MASK_NONE);
    }

    bool showing(const std::string& arg) const override // (task 18: the menu's view toggles)
    {
        return (arg == "friends_panel" && mView == Friends) || (arg == "nearby_panel" && mView == Nearby) ||
               (arg == "groups_panel" && mView == Groups) || (arg == "recent_panel" && mView == Recent) ||
               (arg == "blocked_panel" && mView == Blocked);
    }

    // What a way in asks for: a classic tab ("nearby_panel"), a short word, "people:<tab>" (the routing
    // table's words); none named (a plain open): the view as it was.
    void reveal(const std::string& arg) override
    {
        const int v = slpeople::viewFromArg(arg);
        if (v >= 0) setView(v);
    }

    bool onTest(const LLSD& args) override
    {
        if (args.has("view"))
            setView(args["view"].asInteger());
        if (args.has("filter"))
        {
            mFilter = args["filter"].asString();
            dirty("filter");
        }
        if (args.has("select"))
        {
            collect();
            applyFilter();
            select(args["select"].asInteger());
        }
        if (args["menu"].asBoolean())
            openMenu(nullptr);
        return true;
    }

private:
    // #703 task 20: a row that is a person (their card and menu), not a group or a blocked object.
    bool personRow(const Entry& e) const { return !e.group && mView != Groups && (mView != Blocked || e.mute.mType == LLMute::AGENT); }
    // A press on the row's own more: not the card.
    static bool onRowControl(const Rml::Event& e)
    {
        for (Rml::Element* t = e.GetTargetElement(); t; t = t->GetParentNode())
            if (t->IsClassSet("more"))
                return true;
        return false;
    }
    void setView(int v)
    {
        v = std::clamp(v, 0, int(ViewCount) - 1);
        if (v == mView)
            return;
        mView         = v;
        mOrderIds.clear(); // (Nearby sorts afresh when it is shown again)
        if (gSavedSettings.controlExists(kViewSetting))
            gSavedSettings.setU32(kViewSetting, U32(v));
        mScroll.first = 0;
        mSelected.setNull();
        closeMenu();
        dirty("view");
        mFilterHint = kViewHints[v];
        dirty("filterHint");
        collect();
        applyFilter();
        fill();
    }

    // The current view's list from its model.
    void collect()
    {
        std::vector<Entry> out;
        switch (mView)
        {
            case Friends:
            {
                LLAvatarTracker::buddy_map_t buddies;
                LLAvatarTracker::instance().copyBuddyList(buddies);
                for (const auto& [id, rel] : buddies)
                {
                    Entry e;
                    e.id     = id;
                    e.name   = nameOf(id);
                    e.online = rel && rel->isOnline();
                    e.sub.clear(); // the dot carries presence; the right column carries permissions
                    out.push_back(std::move(e));
                }
                std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b)
                          { return a.online != b.online ? a.online : LLStringUtil::compareDict(a.name, b.name) < 0; });
                break;
            }
            case Nearby:
            {
                if (!RlvActions::canShowNearbyAgents()) break;
                std::vector<LLSD> radarRows; LLSD radarStats;
                FSRadar::instance().getCurrentData(radarRows, radarStats);
                std::unordered_map<LLUUID, LLSD> radar;
                for (const LLSD& row : radarRows) radar.emplace(row["entry"]["id"].asUUID(), row["entry"]);
                uuid_vec_t              ids;
                std::vector<LLVector3d> positions;
                const LLVector3d        me    = gAgent.getPositionGlobal();
                const LLViewerRegion*   here  = gAgent.getRegion();
                const F32               sayRange = here ? F32(here->getChatRange()) : 20.f;
                // (the classic age alert's threshold: a new account's chip shows while it is no older)
                const S32 ageAlert = gSavedSettings.controlExists("RadarAvatarAgeAlertValue") ? gSavedSettings.getS32("RadarAvatarAgeAlertValue") : 7;
                // (the whole list, as board 9: the classic radar's range limit has no control here, so it is not applied)
                LLWorld::getInstance()->getAvatars(&ids, &positions);
                for (size_t i = 0; i < ids.size() && out.size() < 1024; ++i)
                {
                    if (ids[i] == gAgentID)
                        continue;
                    Entry e;
                    e.id     = ids[i];
                    e.isFriend = slnewui::avatarNameState(e.id, true).friendFlag; // (never under @shownames)
                    const bool showName=RlvActions::canShowName(RlvActions::SNC_DEFAULT, ids[i]);
                    e.name = showName ? nameOf(ids[i]) : LLNewUIPerson::anonym(ids[i]); // (the anonym every surface shows, B-M2)
                    // Radar labels follow classic name-tag preferences, not the native name policy.
                    // An avatar at an unknown altitude has no distance (the radar's rule, AVATAR_UNKNOWN_Z_OFFSET):
                    // further away, last, nothing at the right.
                    e.dist   = positions[i].mdV[VZ] == AVATAR_UNKNOWN_Z_OFFSET ? slpeople::unknownDist() : F32(dist_vec(positions[i], me));
                    e.sub    = slpeople::distText(e.dist);
                    // Decision 19: the place, by the classic radar's own tests (FSRadar::updateRadarList), here so
                    // the groups hold whatever the radar's range limit; the parcel test runs once a second.
                    const LLViewerRegion* inside = LLWorld::getInstance()->getRegionFromPosGlobal(positions[i]);
                    e.inRegion = inside && inside == here;
                    e.onParcel = e.inRegion && LLViewerParcelMgr::getInstance()->inAgentParcel(positions[i]);
                    auto* object = gObjectList.findObject(e.id);
                    auto* avatar = object && object->isAvatar() ? static_cast<LLVOAvatar*>(object) : nullptr;
                    e.typing = avatar && avatar->isTyping();
                    e.speaking = LLVoiceClient::instanceExists() && LLVoiceClient::getInstance()->getIsSpeaking(e.id);
                    slpeople::Tip tip;
                    tip.name  = e.name;
                    tip.group = slpeople::placeOf(e.dist, sayRange, e.onParcel, e.inRegion);
                    tip.dist  = e.sub;
                    // (the radar's sitting test, FSRadar::updateRadarList)
                    tip.sitting = avatar && (avatar->getParent() || avatar->isMotionActive(ANIM_AGENT_SIT_GROUND) ||
                                             avatar->isMotionActive(ANIM_AGENT_SIT_GROUND_CONSTRAINED));
                    // The radar's model for the rest: when it first saw them, and the account's age and your notes
                    // from the avatar properties it asks for once per person and keeps (FSRadarEntry). Under
                    // @shownames the radar blanks notes and age; the list shows neither, as classic.
                    if (const auto it = radar.find(e.id); it != radar.end())
                    {
                        const LLSD& data = it->second;
                        if (data.has("seen_secs")) tip.arrivedSecs = data["seen_secs"].asInteger();
                        const bool showDetails = showName && RlvActions::canShowName(RlvActions::SNC_DEFAULT);
                        if (showDetails)
                        {
                            tip.notes = data["notes"].asString();
                            e.notes   = !slpeople::notesLine(tip.notes).empty();
                            if (data.has("age_days"))
                            {
                                tip.ageDays = data["age_days"].asInteger();
                                e.ageChip   = slpeople::ageChip(tip.ageDays, ageAlert);
                            }
                        }
                    }
                    e.statusTip = slpeople::tipText(tip);
                    e.online = true;
                    if (!showName) e.statusTip.clear(); // (RLVa: a hidden name's row says nothing more of them on pointing)
                    out.push_back(std::move(e));
                }
                break; // (ordered below: by name, then by place, friends first, then distance)
            }
            case Groups:
                for (const LLGroupData& g : gAgent.mGroups)
                {
                    Entry e;
                    e.id    = g.mID;
                    e.name  = g.mName;
                    e.group = true;
                    e.sub   = g.mID == gAgent.getGroupID() ? "active" : "";
                    out.push_back(std::move(e));
                }
                std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return LLStringUtil::compareDict(a.name, b.name) < 0; });
                break;
            case Recent:
            {
                uuid_vec_t ids;
                LLRecentPeople::instance().get(ids);
                for (const LLUUID& id : ids)
                {
                    Entry e;
                    e.id     = id;
                    e.name   = nameOf(id);
                    e.online = LLAvatarTracker::instance().isBuddyOnline(id);
                    out.push_back(std::move(e));
                }
                break;
            }
            case Blocked:
                for (const LLMute& mute : LLMuteList::getInstance()->getMutes())
                {
                    Entry e;
                    e.id   = mute.mID;
                    e.resident = mute.mType == LLMute::AGENT;
                    e.name = e.resident ? nameOf(e.id) : mute.mName;
                    e.sub  = mute.getDisplayType();
                    e.mute = mute;
                    out.push_back(std::move(e));
                }
                break;
            default: break;
        }
        for (Entry& e : out)
        {
            e.folded = fold(e.group || !e.resident ? e.name : slnewui::newuiAvatarSearch(e.id));
            e.sortName = e.group || !e.resident ? e.name : slnewui::newuiAvatarSortName(e.id);
        }
        std::stable_sort(out.begin(),out.end(),[](const Entry& a,const Entry& b)
            { return LLStringUtil::compareDict(a.sortName,b.sortName)<0; });
        if (mView == Nearby)
        {
            // Decision 19: the place groups (first fit), friends first in each, then nearest (people at one
            // distance stay in name order).
            mChatRange = gAgent.getRegion() ? F32(gAgent.getRegion()->getChatRange()) : 20.f;
            std::vector<slpeople::Item> items;
            items.reserve(out.size());
            for (const Entry& e : out)
                items.push_back(item(e, true));
            // The order holds still while the list is used (the pointer over it, a card or menu open) and
            // moves only for a clear change otherwise (slpeople::arrange).
            std::vector<Entry> ordered;
            ordered.reserve(out.size());
            std::vector<std::string> shown;
            shown.reserve(out.size());
            for (const size_t i : slpeople::arrange(items, mOrderIds, mChatRange, holdStill()))
            {
                shown.push_back(items[i].id);
                ordered.push_back(std::move(out[i]));
            }
            mOrderIds.swap(shown);
            out.swap(ordered);
        }
        mAll.swap(out);
        applyFilter();
    }

    void applyFilter()
    {
        const std::string f = fold(mFilter);
        mShown.clear();
        for (size_t i = 0; i < mAll.size(); ++i)
            if (f.empty() || mAll[i].folded.find(f) != std::string::npos)
                mShown.push_back(i);
        // The lines: Nearby's place groups (their counts are of what the search left), else one per person.
        if (mView == Nearby)
        {
            std::vector<slpeople::Item> items;
            items.reserve(mShown.size());
            for (const size_t i : mShown)
                items.push_back(item(mAll[i], false));
            mLines = slpeople::lines(items, mChatRange);
        }
        else
            mLines = slpeople::plainLines(mShown.size());
    }

    // What slpeople's rules need of a Nearby entry (with its id where the order keeps it).
    static slpeople::Item item(const Entry& e, bool withId)
    {
        slpeople::Item i;
        i.isFriend = e.isFriend;
        i.dist     = e.dist;
        i.onParcel = e.onParcel;
        i.inRegion = e.inRegion;
        if (withId)
            i.id = e.id.asString();
        return i;
    }

    // The line of the shown person `i` (-1: none).
    int lineOf(int i) const
    {
        for (size_t l = 0; l < mLines.size(); ++l)
            if (!mLines[l].header && int(mLines[l].item) == i)
                return int(l);
        return -1;
    }

    int selectedIndex() const
    {
        for (size_t i = 0; i < mShown.size(); ++i)
            if (mAll[mShown[i]].id == mSelected && mSelected.notNull())
                return int(i);
        return -1;
    }

    // The entry of `id` in the view's list now (gone: none).
    const Entry* entryOf(const LLUUID& id) const
    {
        if (id.isNull())
            return nullptr;
        for (const Entry& e : mAll)
            if (e.id == id)
                return &e;
        return nullptr;
    }
    const Entry* selectedEntry() const
    {
        const int i = selectedIndex();
        return i < 0 ? nullptr : &mAll[mShown[size_t(i)]];
    }

    void select(int i)
    {
        if (i < 0 || i >= int(mShown.size()))
            return;
        mSelected = mAll[mShown[size_t(i)]].id;
        const int   line = lineOf(i);
        const float h    = listHeightDp();
        if (line > 0 && mLines[size_t(line) - 1].header)
            mScroll.first = slpeople::revealFirst(mLines, mScroll.first, line - 1, h); // (the first of a range shows its line)
        mScroll.first = slpeople::revealFirst(mLines, mScroll.first, line, h);
        fill();
    }
    // The id a row's press carries (the second argument: r.id); empty for a range's line.
    static std::string idArg(const Rml::VariantList& a) { return a.size() > 1 ? a[1].Get<std::string>() : std::string(); }
    // A press on the row that showed `id`: selects that person (or group) now, wherever it has moved to;
    // false for a range's line, or someone who is gone.
    bool selectId(const std::string& id)
    {
        LLUUID who;
        if (!who.set(id, false) || who.isNull())
            return false;
        for (size_t i = 0; i < mShown.size(); ++i)
            if (mAll[mShown[i]].id == who)
            {
                select(int(i));
                return true;
            }
        return false;
    }
    // How tall the list is, in dp (a stand-in before it has a layout).
    float listHeightDp() const
    {
        Rml::Element* e = doc ? doc->GetElementById("list") : nullptr;
        Rml::Context* c = doc ? doc->GetContext() : nullptr;
        if (!e || !c || c->GetDensityIndependentPixelRatio() <= 0.f)
            return mListH > 0.f ? mListH : 440.f;
        return e->GetClientHeight() / c->GetDensityIndependentPixelRatio();
    }
    // Whether the order must hold still: the pointer is over the list, or a card or a menu is open.
    bool holdStill() const
    {
        if (mMenuOpen || LLNewUIPerson::instance().isOpen())
            return true;
        Rml::Context* c = doc ? doc->GetContext() : nullptr;
        for (Rml::Element* t = c ? c->GetHoverElement() : nullptr; t; t = t->GetParentNode())
            if (t->GetId() == "list" && t->GetOwnerDocument() == doc)
                return true;
        return false;
    }

    void refreshPictures()
    {
        bool changed = false;
        const float density = doc && doc->GetContext() ? doc->GetContext()->GetDensityIndependentPixelRatio() : 1.f;
        const float area = 20.f * 20.f * density * density;
        for (auto& row : mRows)
        {
            if (!row.used || !row.person) continue;
            LLUUID id;
            if (!id.set(row.id, false)) continue;
            auto source = slnewui::avatarPictureSource(id, area);
            if (source.empty() && slnewui::avatarPresentationAllowed(id) &&
                LLRmlUiAtlas::instance().touchViewerImageSource(row.pictureSource, area))
                source = row.pictureSource;
            const bool ready = !source.empty();
            if (source == row.pictureSource && ready == row.pictureReady) continue;
            row.pictureSource = std::move(source); row.pictureReady = ready;
            row.avatar = ready ? "llavatar('" + row.pictureSource + "')" : "none";
            changed = true;
        }
        if (changed) dirty("rows");
    }

    // The visible window of the lines into the row slots.
    void fill()
    {
        const float height  = listHeightDp();
        const int   most    = slpeople::lastFirst(mLines, height); // the furthest it scrolls
        if (mScroll.update(int(mLines.size()), std::max(1, int(mLines.size()) - most)))
        {
            dirty("thumbTop");
            dirty("thumbH");
        }
        const int shown = std::min(kPool, slpeople::fitFrom(mLines, mScroll.first, height));
        float     top   = 0.f;
        for (int i = 0; i < kPool; ++i)
        {
            Row&       r   = mRows[size_t(i)];
            auto previousID = std::move(r.id), previousPicture = std::move(r.pictureSource), previousAvatar = std::move(r.avatar);
            const bool previousReady = r.pictureReady;
            const int  idx = mScroll.first + i;
            const bool use = i < shown && idx < mScroll.count;
            r              = Row();
            r.used         = use;
            if (!use)
                continue;
            const slpeople::Line& line = mLines[size_t(idx)];
            r.top = top;
            top += slpeople::lineHeight(line);
            if (line.header)
            {
                r.header = true;
                r.name   = slpeople::groupLabel(line.group);
                r.sub    = std::to_string(line.count);
                continue;
            }
            const Entry& e = mAll[mShown[line.item]];
            r.name         = e.name;
            r.id = e.id.asString();
            r.person = !e.group && (mView != Blocked || e.mute.mType == LLMute::AGENT);
            if (r.person)
                r.initial = slpeople::firstLetter(e.name);
            if (r.person && previousID == r.id)
            { r.pictureSource = std::move(previousPicture); r.avatar = std::move(previousAvatar); r.pictureReady = previousReady; }
            r.sub          = e.sub;
            r.statusTip    = e.statusTip;
            r.nameTip      = e.statusTip.empty() ? e.name : e.statusTip; // (the name says the row's tooltip, or itself)
            if (mView == Nearby)
            {
                const unsigned marks = slpeople::marksShown(e.speaking, e.typing, e.notes);
                r.speakMark = marks & slpeople::kMarkSpeaking;
                r.typeMark  = marks & slpeople::kMarkTyping;
                r.noteMark  = marks & slpeople::kMarkNotes;
                r.ageChip   = e.ageChip;
                r.marks     = marks != 0u || !r.ageChip.empty();
            }
            const auto nameState = slnewui::avatarNameState(e.id, mView == Nearby);
            r.friendFlag = !e.group && nameState.friendFlag;
            r.offline = !e.group && nameState.offline;
            r.online       = e.online;
            r.showDot      = r.person && (mView == Friends || mView == Recent) && nameState.friendFlag;
            r.group        = e.group;
            r.more         = mView == Nearby ? r.person : (mView == Groups || mView == Blocked);
            r.selected     = e.id == mSelected && mSelected.notNull();
        }
        dirty("rows");
        mImageNext = 0;
        dirty("count");
        static const char* const empty[ViewCount] = { "Nobody nearby.", "No friends yet. Right-click someone nearby to add them.",
                                                      "You are in no groups.", "Nobody you met recently.", "Nobody is blocked." };
        mEmptyText = mFilter.empty() ? empty[mView] : "No matches.";
        dirty("emptyText");
    }

    // The full set for the selection, as the classic People panel's context menu.
    std::vector<LLNewUIItem> menuItems() const
    {
        const Entry* e = selectedEntry();
        if (mView == Groups)
        {
            const bool sel = e != nullptr;
            return { { "Chat", "chat", sel },
                     { "Group info", "info", sel },
                     { "Call", "call", sel && LLAvatarActions::canCall() },
                     { "Activate", "activate", sel && e->id != gAgent.getGroupID() },
                     { "Leave group", "leave", sel },
                     { "Create a group", "create", true },
                     { "Search groups", "search", true } };
        }
        if (!e)
            return {};
        if (mView == Blocked)
            return { { "Unblock", "unblock", true }, { "Profile", "profile", e->mute.mType == LLMute::AGENT } }; // (a contacts list: no name check)
        // A person's own menu is the person card's (llnewuiperson.cpp: Message, Profile, Offer teleport,
        // Pay, Add / Remove friend, Block, Report ...). What only the radar has (task 20's ruling) is
        // here, from the Nearby row's own more: Zoom in, Track, Face, Teleport to, contact
        // sets, the copy rows, render modes, and the land and estate tools. Each is greyed by
        // LLNewUIPerson::allowed for the radar (RLVa).
        std::vector<LLNewUIItem> items;
        if (mView == Nearby)
        {
            const bool named=RlvActions::canShowName(RlvActions::SNC_DEFAULT,e->id);
            items = {
                { "Zoom in", "zoom", SLAvatarActions::canZoomIn(e->id) },
                { "Track on map", "track", true },
                { "Face towards avatar", "face", FSAvatarAlignBase::canFaceAvatarID(e->id) },
                { "Teleport to", "teleport_to", SLAvatarActions::canTeleportTo(e->id) },
                { "Add to contact set", "contact_set", named },
                { "Copy full name", "copy_full", named },
                { "Copy display name", "copy_display", named },
                { "Copy agent name", "copy_username", named },
                { "Copy UUID", "copy_id", true },
                { "Render normally", "render_normal", true },
                { "Do not render", "render_never", true },
                { "Render fully", "render_always", true } };
            if (SLAvatarActions::canFreezeEject(e->id))
            {
                items.push_back({ "Freeze on parcel", "freeze", true });
                items.push_back({ "Eject from parcel", "eject", true });
            }
            if (SLAvatarActions::canManageAvatarsEstate(e->id))
            {
                items.push_back({ "Estate teleport home", "estate_home", true });
                items.push_back({ "Estate kick", "estate_kick", true });
                items.push_back({ "Estate ban", "estate_ban", true });
            }
        }
        else
            items = { { "Profile", "profile", true } }; // (Friends, Recent: the card is the menu; reached only if it cannot open)
        greyRefused(items, e->id); // (task 20: what run() refuses under RLVa is greyed, never a silent no-op)
        return items;
    }
    // #703 task 20: the kind of list this view is, for RLVa's @shownames as classic checks it (Nearby is
    // the radar: nothing for a hidden name; the others are contact lists).
    slperson::List listKind() const { return mView == Nearby ? slperson::List::Radar : slperson::List::Contacts; }
    void greyRefused(std::vector<LLNewUIItem>& items, const LLUUID& who) const
    {
        for (LLNewUIItem& item : items)
            item.on = item.on && LLNewUIPerson::allowed(item.id, who, listKind());
    }

    // The selected row's menu from the keyboard. `own`: People's own (the row's more); else the person menu
    // for a person, People's own for a group or a blocked object. Where the row is: its place in the list.
    bool openRowMenu(bool own)
    {
        const Entry* sel = selectedEntry();
        if (!sel && mView != Groups)
            return false;
        float rx = 40.f, ry = 40.f, bx = 40.f, by = 40.f; // (root coordinates, then the panel body's)
        Rml::Element* list = doc ? doc->GetElementById("list") : nullptr;
        Rml::Element* body = doc ? doc->GetElementById("pbody") : nullptr;
        Rml::Context* c    = doc ? doc->GetContext() : nullptr;
        if (list && body && c && c->GetDensityIndependentPixelRatio() > 0.f)
        {
            const float d = c->GetDensityIndependentPixelRatio();
            float       off = 0.f;
            const int   line = sel ? lineOf(selectedIndex()) : 0;
            for (int l = mScroll.first; l < line && l < int(mLines.size()); ++l)
                off += slpeople::lineHeight(mLines[size_t(l)]);
            rx = list->GetAbsoluteLeft() / d + 40.f;
            ry = list->GetAbsoluteTop() / d + off + 11.f;
            bx = (list->GetAbsoluteLeft() - body->GetAbsoluteLeft()) / d + 40.f;
            by = (list->GetAbsoluteTop() - body->GetAbsoluteTop()) / d + off + 11.f;
        }
        closeMenu();
        if (!own && sel && personRow(*sel) && LLNewUIPerson::instance().openMenu(sel->id, rx, ry, listKind()))
            return true;
        if (sel && own && mView != Nearby && mView != Groups && mView != Blocked)
            return false; // (Friends, Recent: the person menu is their menu)
        openMenuAt(bx, by);
        return mMenuOpen;
    }
    void openMenu(const Rml::Event* event)
    {
        float x = 120, y = 100, w = 1000, h = 1000; // no pointer (tests): near the list's top
        if (event)
            pointerIn(*event, "pbody", x, y, w, h);
        showMenu(x, y, w, h);
    }
    // At a place in the panel body (dp).
    void openMenuAt(float x, float y)
    {
        float w = 1000, h = 1000;
        Rml::Element* body = doc ? doc->GetElementById("pbody") : nullptr;
        Rml::Context* c    = doc ? doc->GetContext() : nullptr;
        if (body && c && c->GetDensityIndependentPixelRatio() > 0.f)
        {
            w = body->GetClientWidth() / c->GetDensityIndependentPixelRatio();
            h = body->GetClientHeight() / c->GetDensityIndependentPixelRatio();
        }
        showMenu(x, y, w, h);
    }
    void showMenu(float x, float y, float w, float h)
    {
        const Entry* sel = selectedEntry();
        mMenuFor         = sel ? sel->id : LLUUID::null; // the menu acts on this one (task 20 review I1)
        mMenu = menuItems();
        if (mMenu.empty())
            return;
        llnewuiPlaceMenu(x, y, w, h, mMenu.size(), mMenuX, mMenuY);
        mMenuOpen = true;
        for (const char* v : { "menu", "menuOpen", "menuX", "menuY" })
            dirty(v);
    }
    void closeMenu()
    {
        if (!mMenuOpen)
            return;
        mMenuOpen = false;
        dirty("menuOpen");
    }

    void run(const std::string& id) { run(id, selectedEntry()); }
    void run(const std::string& id, const Entry* e)
    {
        if (id == "create")
            LLGroupActions::createGroup();
        else if (id == "search")
            LLGroupActions::search();
        if (!e)
            return;
        const LLUUID who = e->id;
        if (mView == Groups)
        {
            if (id == "chat")
                LLGroupActions::startIM(who); // shows in the conversations window while it is on
            else if (id == "info")
                LLGroupActions::show(who);
            else if (id == "call")
                LLGroupActions::startCall(who);
            else if (id == "activate")
                LLGroupActions::activate(who);
            else if (id == "leave")
                LLGroupActions::leave(who); // asks first
            mNext = 0;
            return;
        }
        if (id == "unblock" && mView == Blocked)
        {
            LLMuteList::getInstance()->remove(e->mute);
            mNext = 0;
            return;
        }
        // #703 task 20: the person actions are the person card's (llnewuiperson.h): one action code, the
        // same RLVa handling (a hidden name's teleport sent with the name hidden).
        LLNewUIPerson::run(id, who, listKind());
        mNext = 0;
    }

    std::vector<std::string> mViews;
    int                      mView = Nearby;
    float mListH = 0.f; // the list's height in dp as last laid out
    std::vector<std::string> mOrderIds; // Nearby's order as last shown (it holds still while it is used)
    F32 mChatRange = 20.f;
    std::string              mFilter, mLastFilter, mFilterHint = "Find someone nearby", mEmptyText;
    std::vector<Row>         mRows;
    std::vector<Entry>       mAll;
    std::vector<size_t>      mShown;
    LLNewUIScroll            mScroll;
    LLUUID                   mSelected;
    std::vector<LLNewUIItem> mMenu;
    std::vector<slpeople::Line> mLines; // the list as drawn: Nearby's range lines and the people, in order
    bool                     mMenuOpen = false;
    LLUUID                   mMenuFor; // whom the open menu was opened for (it acts on them)
    float                    mMenuX = 0, mMenuY = 0;
    F64                      mNext = 0, mImageNext = 0;
};
} // namespace

void slNewUIRegisterPeople(LLNewUIWindows& windows)
{
    LLNewUIWindows::Kind k;
    k.kind  = "people";
    k.title = "People";
    k.place = { 16.f, 56.f, 340.f, 422.f }; // top left, under the bar (board 9)
    k.minW  = 300.f;
    k.minH  = 240.f;
    k.make  = [](const std::string&) -> std::unique_ptr<LLNewUIWindow> { return std::make_unique<PeopleWindow>(); };
    windows.registerKind(k);
}
