// #703 The new interface's outfit windows (decision 22, the design owner's of 2026-11-29) on the window framework
// (llnewuiwindow.h), the classic Appearance floater's two front ends in the kit:
//  - Appearance, the outfit chooser (kind "outfits"): small, docks and folds like every panel. Outfits (My Outfits
//    as the inventory holds it; one click on an outfit wears it in place of what is worn, the worn one marked) and
//    Wearing (what is worn, each thing but a body part taken off on its own); Save changes, Save as new…, Edit outfit.
//  - Edit outfit (kind "outfit_editor"): the temporary window for outfit work, every tool of the classic floater's
//    outfit list, Wearing tab and outfit editor in one pane of sections (Outfits, This outfit, Add to outfit).
// Every action is the classic panels' own call: LLAppearanceMgr (wear, add, take off, save, rename, undo, layer
// order), LLAgentWearables (edit, create), LLOutfitListBase's tree actions (folders, delete with its confirmation,
// group by prefix, save to this outfit), LLFloaterSaveOutfitAs (save as new), the inventory functions (favourites,
// show original, touch, edit) and, for a temporary attachment only, LLPanelWearing's LLSelectMgr detach. Nothing here
// writes the inventory itself, and nothing is retried (#1734: the managers admit or refuse, and say so). The rules
// are llnewuioutfitsmodel.h's; the parity list is doc/newui-windows.md.
#include "llviewerprecompiledheaders.h"

#include "llnewuiwindow.h"
#include "llnewuifieldfocus.h"
#include "llnewuimenus.h"
#include "llnewuioutfitsmodel.h"
#include "llnewuiwindowdocs.h"
#include "llnewuiwindowkinds.h"
#include "llnewuiwinparts.h"

#include "llagent.h"
#include "llagentcamera.h"
#include "llagentwearables.h"
#include "llappearancemgr.h"
#include "llfloaterreg.h"
#include "llfloatersaveoutfitas.h"
#include "llfloatersidepanelcontainer.h"
#include "llinventoryfunctions.h"
#include "llinventoryicon.h"
#include "llinventorymodel.h"
#include "llinventorymodelbackgroundfetch.h"
#include "lloutfitslist.h"
#include "llselectmgr.h"
#include "lltrans.h"
#include "llviewercontrol.h"
#include "llviewerfoldertype.h"
#include "llviewerinventory.h"
#include "llviewerjointattachment.h"
#include "llviewermenu.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llvoavatarself.h"
#include "llwearabletype.h"
#include "rlvactions.h"
#include "rlvcommon.h"
#include "rlvhandler.h"
#include "rlvlocks.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/Elements/ElementFormControlSelect.h>
#include <algorithm>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace
{
constexpr int   kPool       = 60;   // row slots: the most a tall list shows
constexpr int   kIndentDp   = 14;   // a tree level (as Inventory)
constexpr char  kSortSetting[] = "OutfitListSortOrder"; // the classic list's order: 0 by name, 1 favourites first
using Action = LLNewUIMenus::Action;
using sloutfits::Group;

// A row slot of a list (the pool shows the visible part of a list of any length).
struct Row
{
    std::string label, word, meta, act1, act2, tip, id, twist;
    std::string deco = "none"; // a decorator is never empty ("decorator: ;" before a row is filled)
    int         indent = 0;
    float       top    = 0.f;
    bool        used = false, selected = false, header = false, tree = false;
    // Edit outfit's clothing (Bakes on Mesh layers): move one layer closer to / further from the body, as
    // classic's Edit Outfit arrows (LLAppearanceMgr::moveWearable); `layers` shows the pair, each greyed
    // when it cannot move that way (gAgentWearables.canMoveWearable).
    bool        layers = false, closer = false, further = false;
};

void registerRow(Rml::DataModelConstructor& m)
{
    if (auto r = m.RegisterStruct<Row>())
    {
        r.RegisterMember("label", &Row::label);
        r.RegisterMember("word", &Row::word);
        r.RegisterMember("meta", &Row::meta);
        r.RegisterMember("act1", &Row::act1);
        r.RegisterMember("act2", &Row::act2);
        r.RegisterMember("tip", &Row::tip);
        r.RegisterMember("id", &Row::id);
        r.RegisterMember("twist", &Row::twist);
        r.RegisterMember("deco", &Row::deco);
        r.RegisterMember("indent", &Row::indent);
        r.RegisterMember("top", &Row::top);
        r.RegisterMember("used", &Row::used);
        r.RegisterMember("selected", &Row::selected);
        r.RegisterMember("layers", &Row::layers);
        r.RegisterMember("closer", &Row::closer);
        r.RegisterMember("further", &Row::further);
        r.RegisterMember("header", &Row::header);
        r.RegisterMember("tree", &Row::tree);
    }
    m.RegisterArray<std::vector<Row>>();
}

// A virtualised list: every line built from the model (`all`), the pool showing the part in view.
struct ListView
{
    std::vector<Row> all;
    std::vector<Row> rows;
    LLNewUIScroll    scroll;
    std::string      selected; // the selected line's id ("" none)
    float            heightDp = 0.f;
    int              count    = 0;

    ListView() { rows.resize(kPool); }

    int indexOf(const std::string& id) const
    {
        if (id.empty())
            return -1;
        for (size_t i = 0; i < all.size(); ++i)
            if (!all[i].header && all[i].id == id)
                return int(i);
        return -1;
    }
    const Row* selectedRow() const
    {
        const int i = indexOf(selected);
        return i < 0 ? nullptr : &all[size_t(i)];
    }
    // The pool from the first line shown, at `height` dp; true when the thumb moved.
    bool fill(float height)
    {
        heightDp         = height;
        count            = int(all.size());
        const int  most  = sloutfits::lastFirst(all, height);
        const bool moved = scroll.update(count, std::max(1, count - most));
        const int  shown = std::min(kPool, sloutfits::fitFrom(all, scroll.first, height));
        float      top   = 0.f;
        for (int i = 0; i < kPool; ++i)
        {
            const int idx = scroll.first + i;
            Row&      r   = rows[size_t(i)];
            if (i < shown && idx < count)
            {
                r          = all[size_t(idx)];
                r.used     = true;
                r.top      = top;
                r.selected = !r.header && !selected.empty() && r.id == selected;
                top += sloutfits::lineHeight(r);
            }
            else
                r = Row();
        }
        return moved;
    }
    void reveal(int idx) { scroll.first = sloutfits::revealFirst(all, scroll.first, idx, heightDp > 0.f ? heightDp : 400.f); }
    // The next line that is not a group's line, `delta` lines on from the selected one (clamped).
    int step(int delta) const
    {
        if (all.empty())
            return -1;
        int at = indexOf(selected);
        if (at < 0)
            at = delta > 0 ? -1 : int(all.size());
        int target = std::clamp(at + delta, 0, int(all.size()) - 1);
        const int dir = delta >= 0 ? 1 : -1;
        while (target >= 0 && target < int(all.size()) && all[size_t(target)].header)
            target += dir;
        if (target < 0 || target >= int(all.size()))
        {
            target = std::clamp(at + delta, 0, int(all.size()) - 1);
            while (target >= 0 && target < int(all.size()) && all[size_t(target)].header)
                target -= dir;
        }
        return target >= 0 && target < int(all.size()) ? target : -1;
    }
};

LLUUID uuidOf(const std::string& s)
{
    LLUUID id;
    if (!id.set(s, false))
        id.setNull();
    return id;
}

std::string fold(const std::string& s) { return utf8str_tolower(s); }

std::string decoOf(const std::string& icon) { return icon.empty() ? std::string("none") : "llimage(" + icon + ")"; }

// ---- reading the viewer's models ----

const LLUUID myOutfits() { return gInventory.findCategoryUUIDForType(LLFolderType::FT_MY_OUTFITS); }

bool isOutfit(const LLUUID& id)
{
    const LLViewerInventoryCategory* cat = gInventory.getCategory(id);
    return cat && LLOutfitListBase::isOutfitFolder(cat);
}

// The My Outfits tree as nodes, each folder's children sorted as the classic list sorts them (OutfitListSortOrder:
// favourites first, then by name). An unknown folder is fetched once (`fetched`), as the classic list fetches it.
void collectOutfits(std::vector<sloutfits::Node>& out, std::set<LLUUID>& fetched)
{
    out.clear();
    const LLUUID root = myOutfits();
    if (root.isNull())
        return;
    const bool favFirst = gSavedSettings.controlExists(kSortSetting) && gSavedSettings.getS32(kSortSetting) == 1;
    struct Frame
    {
        LLUUID id;
        int    depth;
    };
    std::vector<Frame> todo{ { root, 0 } };
    while (!todo.empty() && out.size() < 8000)
    {
        const Frame f = todo.back();
        todo.pop_back();
        LLInventoryModel::cat_array_t*  cats  = nullptr;
        LLInventoryModel::item_array_t* items = nullptr;
        gInventory.getDirectDescendentsOf(f.id, cats, items);
        if (!cats)
            continue;
        std::vector<LLViewerInventoryCategory*> kids;
        for (const LLPointer<LLViewerInventoryCategory>& cat : *cats)
            if (cat)
                kids.push_back(cat);
        std::sort(kids.begin(), kids.end(), [favFirst](const LLViewerInventoryCategory* a, const LLViewerInventoryCategory* b)
                  {
                      if (favFirst && a->getIsFavorite() != b->getIsFavorite())
                          return a->getIsFavorite();
                      return LLStringUtil::compareDict(a->getName(), b->getName()) < 0;
                  });
        for (LLViewerInventoryCategory* cat : kids)
        {
            sloutfits::Node n;
            n.id       = cat->getUUID().asString();
            n.parent   = f.id.asString();
            n.name     = cat->getName();
            n.folded   = fold(n.name);
            n.folder   = !LLOutfitListBase::isOutfitFolder(cat);
            n.favorite = cat->getIsFavorite();
            if (cat->getVersion() == LLViewerInventoryCategory::VERSION_UNKNOWN && fetched.insert(cat->getUUID()).second)
                cat->fetch(); // (a read, as the classic list asks for it)
            const bool folder = n.folder;
            out.push_back(std::move(n));
            if (folder && f.depth + 1 < sloutfits::kMaxDepth)
                todo.push_back({ cat->getUUID(), f.depth + 1 });
        }
    }
}

// What is worn: body parts and clothing by type and layer, the attachments with their points, and (`temporary`) the
// temporary attachments. Removable as classic takes things off: never a body part, not what RLVa locks.
void collectWorn(std::vector<sloutfits::Worn>& out, bool temporary)
{
    out.clear();
    LLWearableType* types = LLWearableType::getInstance();
    const bool      rlv   = rlv_handler_t::isEnabled();
    for (S32 t = LLWearableType::WT_SHAPE; t < LLWearableType::WT_COUNT; ++t)
    {
        const auto type = LLWearableType::EType(t);
        const bool body = types->getAssetType(type) == LLAssetType::AT_BODYPART;
        const U32  n    = gAgentWearables.getWearableCount(type);
        for (U32 i = 0; i < n; ++i)
        {
            const LLUUID item_id = gAgentWearables.getWearableItemID(type, i);
            if (item_id.isNull())
                continue;
            const LLViewerInventoryItem* item = gInventory.getItem(item_id);
            sloutfits::Worn w;
            w.id        = item_id.asString();
            w.name      = item ? item->getName() : types->getTypeLabel(type);
            w.folded    = fold(w.name);
            w.group     = body ? Group::BodyParts : Group::Clothing;
            w.order     = t * 100 + int(i);
            w.where     = types->getTypeLabel(type);
            w.removable = !body && (!rlv || rlvPredCanRemoveItem(item_id));
            w.icon      = item ? LLInventoryIcon::getIconName(item->getType(), item->getInventoryType(), item->getFlags()) : std::string();
            out.push_back(std::move(w));
        }
    }
    if (!isAgentAvatarValid())
        return;
    for (auto& point : gAgentAvatarp->mAttachmentPoints)
    {
        LLViewerJointAttachment* attachment = point.second;
        if (!attachment)
            continue;
        const std::string where = LLTrans::getString(attachment->getName());
        for (auto& attached : attachment->mAttachedObjects)
        {
            LLViewerObject* object = attached.get();
            if (!object)
                continue;
            sloutfits::Worn w;
            w.where = where;
            w.icon  = LLInventoryIcon::getIconName(LLAssetType::AT_OBJECT, LLInventoryType::IT_OBJECT);
            if (object->isTempAttachment())
            {
                if (!temporary)
                    continue;
                w.id        = object->getID().asString();
                w.name      = where; // (no inventory item: its point names it)
                w.group     = Group::Temporary;
                w.removable = !rlv;
            }
            else
            {
                const LLUUID item_id = object->getAttachmentItemID();
                const LLViewerInventoryItem* item = gInventory.getItem(item_id);
                w.id        = item_id.asString();
                w.name      = item ? item->getName() : where;
                w.group     = Group::Attachments;
                w.removable = !rlv || rlvPredCanRemoveItem(item_id);
            }
            w.folded  = fold(w.name);
            w.sortKey = fold(w.where) + '\x1f' + w.folded;
            out.push_back(std::move(w));
        }
    }
}

// A signature of what is worn: the lists rebuild when it changes.
std::string wornSignature(const std::vector<sloutfits::Worn>& worn)
{
    std::string s;
    for (const sloutfits::Worn& w : worn)
        s += w.id + w.name + (w.removable ? "+" : "-");
    return s;
}

// ---- the classic actions (the calls the classic panels make) ----

// One click on an outfit: it is worn in place of what is worn (classic "Replace current outfit", the outfit
// gallery's click). Not while an outfit change is under way, nor where the classic rule refuses it (RLVa's folder
// lock, nothing wearable in it); an outfit whose contents are not loaded yet goes to the same call, which loads it
// first (getCanReplaceCOF only sees what is loaded). Never queued again after a refusal: the manager says so.
void wearOutfit(const LLUUID& id)
{
    if (id.isNull() || !isOutfit(id) || gAgentWearables.isCOFChangeInProgress())
        return;
    if (RlvActions::isRlvEnabled() && RlvFolderLocks::instance().isLockedFolder(id, RLV_LOCK_ADD))
        return;
    if (!gInventory.isCategoryComplete(id) || LLAppearanceMgr::instance().getCanReplaceCOF(id))
        LLAppearanceMgr::instance().replaceCurrentOutfit(id);
}

// Save changes (classic Save): what is worn into the worn outfit. Tested again at the click (the button's state
// is a frame old; updateBaseOutfit locks the outfit before it looks for the base).
void saveChanges(const LLUUID& folder)
{
    LLAppearanceMgr& mgr = LLAppearanceMgr::instance();
    if (mgr.isOutfitLocked() || !mgr.isOutfitDirty() || mgr.getBaseOutfitUUID().isNull())
        return;
    if (!mgr.updateBaseOutfit())
        LLFloaterSaveOutfitAs::show(folder); // (classic: when the save cannot go into the base outfit, ask for a name)
}

void saveAsNew(const LLUUID& folder)
{
    if (!LLAppearanceMgr::instance().isOutfitLocked())
        LLFloaterSaveOutfitAs::show(folder);
}

// The folder a new folder or "Save as new…" goes into: the selected folder, the selected outfit's folder, else
// the worn outfit's, else My Outfits (LLOutfitListBase::getCurrentFolderID's rule).
LLUUID folderFor(const LLUUID& selected)
{
    if (LLOutfitListBase::isTreeFolder(selected))
        return selected;
    for (const LLUUID& outfit : { selected, LLAppearanceMgr::instance().getBaseOutfitUUID() })
        if (const LLViewerInventoryCategory* cat = outfit.notNull() ? gInventory.getCategory(outfit) : nullptr)
            if (LLOutfitListBase::isTreeFolder(cat->getParentUUID()))
                return cat->getParentUUID();
    return myOutfits();
}

void takeOff(const sloutfits::Worn& w)
{
    if (!w.removable)
        return;
    if (w.group == Group::Temporary)
    {
        // (not in the inventory: LLPanelWearing::onRemoveAttachment's detach of the object itself)
        if (LLViewerObject* object = gObjectList.findObject(uuidOf(w.id)))
        {
            LLSelectMgr::getInstance()->deselectAll();
            LLSelectMgr::getInstance()->selectObjectAndFamily(object);
            LLSelectMgr::getInstance()->sendDetach();
        }
        return;
    }
    if (w.group != Group::BodyParts)
        LLAppearanceMgr::instance().removeItemsFromAvatar(uuid_vec_t{ uuidOf(w.id) });
}

void editWorn(const sloutfits::Worn& w)
{
    const LLUUID id = uuidOf(w.id);
    if (w.group == Group::Temporary)
    {
        if (LLViewerObject* object = gObjectList.findObject(id)) // (LLPanelWearing::onEditAttachment)
        {
            LLSelectMgr::getInstance()->deselectAll();
            LLSelectMgr::getInstance()->selectObjectAndFamily(object);
            handle_object_edit();
        }
        return;
    }
    if (w.group == Group::Attachments)
        handle_item_edit(id);
    else
        LLAgentWearables::editWearable(id); // (the classic appearance editor, for shape, skin and clothing)
}

LLWearableType::EType wornType(const sloutfits::Worn& w)
{
    const LLViewerInventoryItem* item = gInventory.getItem(uuidOf(w.id));
    return item && item->isWearableType() ? item->getWearableType() : LLWearableType::WT_NONE;
}

// "New ›" for every wearable type (classic COF gear: New clothes, New body parts).
std::vector<Action> createMenu()
{
    Action clothes, body;
    clothes.label = "New clothes";
    body.label    = "New body parts";
    LLWearableType* types = LLWearableType::getInstance();
    for (S32 t = LLWearableType::WT_SHAPE; t < LLWearableType::WT_COUNT; ++t)
    {
        const auto type = LLWearableType::EType(t);
        Action     a;
        a.label = types->getTypeLabel(type);
        a.run   = [type]() { LLAgentWearables::createWearable(type, true); };
        (types->getAssetType(type) == LLAssetType::AT_BODYPART ? body : clothes).sub.push_back(std::move(a));
    }
    return { std::move(clothes), std::move(body) };
}

Action menuRow(const std::string& label, std::function<void()> run, bool off = false)
{
    Action a;
    a.label = label;
    a.run   = std::move(run);
    a.off   = off;
    return a;
}

// The classic outfit menu (menu_outfit_tab.xml), its entries that apply to an outfit here, harm last (rule 8.4).
std::vector<Action> outfitMenu(const LLUUID& id, const std::function<void()>& openEditor)
{
    LLAppearanceMgr&          mgr = LLAppearanceMgr::instance();
    const LLViewerInventoryCategory* cat = gInventory.getCategory(id);
    if (!cat)
        return {};
    const bool locked = mgr.isOutfitLocked();
    std::vector<Action> rows;
    rows.push_back(menuRow("Replace current outfit", [id]() { wearOutfit(id); },
                        gAgentWearables.isCOFChangeInProgress() || (gInventory.isCategoryComplete(id) && !mgr.getCanReplaceCOF(id))));
    rows.push_back(menuRow("Add outfit items", [id]() { LLAppearanceMgr::instance().addCategoryToCurrentOutfit(id); }, !LLAppearanceMgr::getCanAddToCOF(id)));
    rows.push_back(menuRow("Take off outfit items", [id]() { LLAppearanceMgr::instance().takeOffOutfit(id); }, !LLAppearanceMgr::getCanRemoveFromCOF(id)));
    if (openEditor && mgr.getBaseOutfitUUID() == id) // (classic shows it for the worn outfit only)
    {
        Action edit  = menuRow("Edit outfit", openEditor);
        edit.lineAbove = true;
        rows.push_back(std::move(edit));
    }
    Action save = menuRow("Save to this outfit", [id]() { LLOutfitListBase::confirmSaveToOutfit(id); }, locked);
    save.lineAbove = !openEditor || mgr.getBaseOutfitUUID() != id;
    rows.push_back(std::move(save));
    rows.push_back(menuRow(cat->getIsFavorite() ? "Remove from favorites" : "Add to favorites", [id]() { toggle_favorite(id); }));
    rows.push_back(menuRow("Image…", [id]() { LLFloaterReg::showInstance("change_item_thumbnail", LLSD(id)); }));
    rows.push_back(menuRow("Rename outfit", [id]() { LLAppearanceMgr::instance().renameOutfit(id); }, !get_is_category_renameable(&gInventory, id)));
    if (mgr.getCanRemoveOutfit(id)) // (absent for the worn outfit, as classic hides it, rule 2.10)
    {
        Action del   = menuRow("Delete outfit", [id]() { LLOutfitListBase::confirmRemoveOutfit(id); });
        del.lineAbove = true;
        del.bad       = true;
        rows.push_back(std::move(del));
    }
    return rows;
}

// The classic folder menu (menu_outfit_folder.xml).
std::vector<Action> folderMenu(const LLUUID& id)
{
    const LLViewerInventoryCategory* cat = gInventory.getCategory(id);
    if (!cat || !LLOutfitListBase::isTreeFolder(id))
        return {};
    std::vector<Action> rows;
    rows.push_back(menuRow("New folder…", [id]() { LLOutfitListBase::createFolderIn(id); }));
    rows.push_back(menuRow("Save current outfit here…", [id]() { saveAsNew(id); }, LLAppearanceMgr::instance().isOutfitLocked()));
    rows.push_back(menuRow(cat->getIsFavorite() ? "Remove from favorites" : "Add to favorites", [id]() { toggle_favorite(id); }));
    rows.push_back(menuRow("Rename folder", [id]() { LLOutfitListBase::renameFolder(id); }, !get_is_category_renameable(&gInventory, id)));
    if (get_is_category_removable(&gInventory, id))
    {
        Action del   = menuRow("Delete folder", [id]() { LLOutfitListBase::removeFolder(id); });
        del.lineAbove = true;
        del.bad       = true;
        rows.push_back(std::move(del));
    }
    return rows;
}

// A worn thing's menu (classic menu_cof_clothing / body_part / attachment and menu_wearing_tab): what it is for,
// then the way it goes, last. `replace`: show the wearables that could replace it (Edit outfit's add list).
std::vector<Action> wornMenu(const sloutfits::Worn& w, const std::function<void(LLWearableType::EType)>& replace)
{
    std::vector<Action> rows;
    const LLUUID id   = uuidOf(w.id);
    const auto   type = wornType(w);
    if (w.group == Group::Attachments)
        rows.push_back(menuRow("Touch", [id]() { handle_attachment_touch(id); }, !enable_attachment_touch(id)));
    rows.push_back(menuRow("Edit", [w]() { editWorn(w); }));
    if ((w.group == Group::Clothing || w.group == Group::BodyParts) && type != LLWearableType::WT_NONE)
    {
        if (replace)
            rows.push_back(menuRow("Replace", [replace, type]() { replace(type); }));
        rows.push_back(menuRow("Create new", [type]() { LLAgentWearables::createWearable(type, true); }));
    }
    if (w.group == Group::Clothing)
    {
        rows.push_back(menuRow("Move closer to the body", [id]() { LLAppearanceMgr::instance().moveWearable(gInventory.getItem(id), true); },
                            !gAgentWearables.canMoveWearable(id, true)));
        rows.push_back(menuRow("Move further from the body", [id]() { LLAppearanceMgr::instance().moveWearable(gInventory.getItem(id), false); },
                            !gAgentWearables.canMoveWearable(id, false)));
    }
    if (w.group != Group::Temporary)
        rows.push_back(menuRow("Show original", [id]() { show_item_original(id); }));
    if (const char* word = sloutfits::actionWord(w); *word)
    {
        Action off   = menuRow(word, [w]() { takeOff(w); });
        off.lineAbove = true;
        rows.push_back(std::move(off));
    }
    return rows;
}

// The tree's lines as rows: folders with their twist and icon, outfits with the worn outfit's word.
void treeRows(ListView& list, const std::vector<sloutfits::Node>& nodes, const std::set<std::string>& closed, const std::string& filter,
              const LLUUID& base, bool dirty)
{
    std::set<std::string> open;
    for (const sloutfits::Node& n : nodes)
        if (n.folder && !closed.count(n.id))
            open.insert(n.id);
    const std::string baseId = base.asString();
    list.all.clear();
    for (const sloutfits::Line& l : sloutfits::lines(nodes, myOutfits().asString(), open, fold(filter)))
    {
        const sloutfits::Node& n = nodes[l.node];
        Row r;
        r.id     = n.id;
        r.label  = n.name;
        r.tree   = true;
        r.indent = l.depth * kIndentDp;
        r.twist  = n.folder ? (l.open ? "open" : "closed") : "";
        r.deco   = decoOf(LLViewerFolderType::lookupIconName(n.folder ? LLFolderType::FT_NONE : LLFolderType::FT_OUTFIT, n.folder && l.open));
        r.word   = sloutfits::wornWord(!n.folder && n.id == baseId, dirty);
        r.tip    = n.folder ? std::string() : "Click to wear " + n.name + " in place of what you wear";
        list.all.push_back(std::move(r));
    }
}

// What is worn as rows: each group's line, then its things with their caption and controls.
void wornRows(ListView& list, const std::vector<sloutfits::Worn>& worn, const std::string& filter, bool withEdit)
{
    list.all.clear();
    for (const sloutfits::WornLine& l : sloutfits::wornLines(worn, fold(filter)))
    {
        Row r;
        if (l.header)
        {
            r.header = true;
            r.label  = sloutfits::groupLabel(l.group);
            r.word   = std::to_string(l.count);
            list.all.push_back(std::move(r));
            continue;
        }
        const sloutfits::Worn& w = worn[l.item];
        r.id    = w.id;
        r.label = w.name;
        r.meta  = w.where;
        r.act1  = sloutfits::actionWord(w);
        r.act2  = withEdit ? "Edit" : "";
        if (withEdit && w.group == Group::Clothing)
        {
            const LLUUID item = uuidOf(w.id);
            r.layers  = true;
            r.closer  = gAgentWearables.canMoveWearable(item, true);
            r.further = gAgentWearables.canMoveWearable(item, false);
        }
        r.deco  = decoOf(w.icon);
        r.tip   = w.group == Group::Attachments || w.group == Group::Temporary ? "Worn on " + w.where : "Worn as " + w.where;
        list.all.push_back(std::move(r));
    }
}

const sloutfits::Worn* wornOf(const std::vector<sloutfits::Worn>& worn, const std::string& id)
{
    for (const sloutfits::Worn& w : worn)
        if (w.id == id)
            return &w;
    return nullptr;
}

const sloutfits::Node* nodeOf(const std::vector<sloutfits::Node>& nodes, const std::string& id)
{
    for (const sloutfits::Node& n : nodes)
        if (n.id == id)
            return &n;
    return nullptr;
}

// ---- what both windows share ----

class OutfitPanel : public LLNewUIWindow
{
protected:
    // the worn outfit and its state, polled (the outfit observer's signals have no disconnect: a window's callback
    // would outlive it)
    LLUUID      mBase;
    std::string mBaseName;
    bool        mDirty = false, mLocked = false;
    std::vector<sloutfits::Node> mNodes;
    std::vector<sloutfits::Worn> mWorn;
    std::string                  mWornSig;
    std::set<std::string>        mClosed;  // folders the person closed (a new one shows open)
    std::set<LLUUID>             mFetched; // folders asked for once
    F64 mStateNext = 0, mTreeNext = 0, mWornNext = 0;
    unsigned mMenuSerial = 0;
    sloutfits::Save mSave;

    // The worn outfit's state now; true when it changed.
    bool pollState()
    {
        LLAppearanceMgr& mgr = LLAppearanceMgr::instance();
        const LLUUID base = mgr.getBaseOutfitUUID();
        std::string  name;
        if (base.notNull())
            mgr.getBaseOutfitName(name);
        const bool dirty = mgr.isOutfitDirty(), locked = mgr.isOutfitLocked() || gAgentWearables.isCOFChangeInProgress();
        if (base == mBase && name == mBaseName && dirty == mDirty && locked == mLocked)
            return false;
        mBase     = base;
        mBaseName = name;
        mDirty    = dirty;
        mLocked   = locked;
        mSave     = sloutfits::saveState(base.notNull(), dirty, locked, name);
        return true;
    }
    // What is worn now; true when it changed.
    bool pollWorn(bool temporary)
    {
        std::vector<sloutfits::Worn> worn;
        collectWorn(worn, temporary);
        std::string sig = wornSignature(worn);
        if (sig == mWornSig)
            return false;
        mWorn.swap(worn);
        mWornSig.swap(sig);
        return true;
    }
    float heightOf(const char* id, float fallback) const
    {
        Rml::Element* e = doc ? doc->GetElementById(id) : nullptr;
        Rml::Context* c = doc ? doc->GetContext() : nullptr;
        if (!e || !c || c->GetDensityIndependentPixelRatio() <= 0.f)
            return fallback;
        const float h = e->GetClientHeight() / c->GetDensityIndependentPixelRatio();
        return h > 0.f ? h : fallback;
    }
    // Where a menu opens: at the pointer, or (the keyboard) at the selected row of the list `id`.
    void menuPlace(const Rml::Event* e, const char* id, const ListView& list, int& left, int& top) const
    {
        Rml::Context* c = doc ? doc->GetContext() : nullptr;
        const float   d = c ? c->GetDensityIndependentPixelRatio() : 1.f;
        left = 40;
        top  = 120;
        if (e && d > 0.f)
        {
            left = int(float(e->GetParameter<int>("mouse_x", 0)) / d);
            top  = std::max(0, int(float(e->GetParameter<int>("mouse_y", 0)) / d));
            return;
        }
        Rml::Element* l = doc ? doc->GetElementById(id) : nullptr;
        if (!l || d <= 0.f)
            return;
        float off = 0.f;
        const int at = list.indexOf(list.selected);
        for (int i = list.scroll.first; i < at && i < int(list.all.size()); ++i)
            off += sloutfits::lineHeight(list.all[size_t(i)]);
        left = int(l->GetAbsoluteLeft() / d) + 40;
        top  = int(l->GetAbsoluteTop() / d + off) + 11;
    }
    void showMenu(std::vector<Action> rows, int left, int top)
    {
        closeMenu();
        if (!rows.empty())
            mMenuSerial = LLNewUIMenus::instance().showActions(std::move(rows), left, top, false);
    }
    void closeMenu()
    {
        if (mMenuSerial && LLNewUIMenus::instance().actionsOpen(mMenuSerial))
            LLNewUIMenus::instance().close();
        mMenuSerial = 0;
    }
    static bool onRowPart(const Rml::Event& e)
    {
        for (Rml::Element* t = e.GetTargetElement(); t; t = t->GetParentNode())
            if (t->IsClassSet("vrow"))
                return true;
        return false;
    }
    // The list's empty space: New folder, group by prefix, sort, expand / collapse (classic gear and sort menus).
    std::vector<Action> treeMenu(const LLUUID& selected)
    {
        std::vector<Action> rows;
        const LLUUID into = folderFor(selected);
        rows.push_back(menuRow("New folder…", [into]() { LLOutfitListBase::createFolderIn(into); }));
        rows.push_back(menuRow("Group outfits into folders by prefix…", []() { LLOutfitListBase::groupOutfitsByPrefix(); }));
        Action fav = menuRow("Sort favorites to top", [this]()
                          {
                              if (gSavedSettings.controlExists(kSortSetting))
                                  gSavedSettings.setS32(kSortSetting, gSavedSettings.getS32(kSortSetting) ? 0 : 1);
                              mTreeNext = 0;
                          });
        fav.check     = true;
        fav.on        = gSavedSettings.controlExists(kSortSetting) && gSavedSettings.getS32(kSortSetting) == 1;
        fav.lineAbove = true;
        rows.push_back(std::move(fav));
        Action expand = menuRow("Expand all folders", [this]() { mClosed.clear(); mTreeNext = 0; });
        expand.lineAbove = true;
        rows.push_back(std::move(expand));
        rows.push_back(menuRow("Collapse all folders", [this]()
                            {
                                for (const sloutfits::Node& n : mNodes)
                                    if (n.folder)
                                        mClosed.insert(n.id);
                                mTreeNext = 0;
                            }));
        return rows;
    }
    // A press on a tree row's twist or folder: fold it; on an outfit: wear it.
    void pickTree(const std::string& id)
    {
        const sloutfits::Node* n = nodeOf(mNodes, id);
        if (!n)
            return;
        if (n->folder)
        {
            if (!mClosed.erase(id))
                mClosed.insert(id);
            mTreeNext = 0;
        }
        else
            wearOutfit(uuidOf(id));
    }
    std::vector<Action> treeRowMenu(const std::string& id, const std::function<void()>& openEditor)
    {
        const sloutfits::Node* n = nodeOf(mNodes, id);
        if (!n)
            return {};
        return n->folder ? folderMenu(uuidOf(id)) : outfitMenu(uuidOf(id), openEditor);
    }

public:
    ~OutfitPanel() override { closeMenu(); }
    void onClosed() override
    {
        closeMenu();
        mFetched.clear();
    }
};

// ---- Appearance, the outfit chooser ----

enum ChooserView
{
    OutfitsView,
    WearingView,
    ChooserViews
};
const char* const kChooserHints[ChooserViews] = { "Search outfits", "Search what you wear" };

class OutfitsWindow final : public OutfitPanel
{
public:
    OutfitsWindow()
    {
        mViews = { "Outfits", "Wearing" };
        mFilterHint = kChooserHints[mView];
    }
    const char* rml() const override { return LLNewUIWindowDocs::kOutfitsRml; }
    const char* model() const override { return "outfits"; }
    const char* openField() const override { return "ofind"; }

    bool bind(Rml::DataModelConstructor& m) override
    {
        registerRow(m);
        m.RegisterArray<std::vector<std::string>>();
        m.Bind("views", &mViews);
        m.Bind("view", &mView);
        m.Bind("filter", &mFilter);
        m.Bind("filterHint", &mFilterHint);
        m.Bind("rows", &mList.rows);
        m.Bind("count", &mList.count);
        m.Bind("emptyText", &mEmptyText);
        m.Bind("thumbTop", &mList.scroll.thumbTop);
        m.Bind("thumbH", &mList.scroll.thumbH);
        m.Bind("saveOn", &mSaveOn);
        m.Bind("saveTip", &mSaveTip);
        m.Bind("asNewOn", &mAsNewOn);
        m.Bind("asNewTip", &mAsNewTip);
        m.BindEventCallback("setView", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            { if (!a.empty()) setView(a[0].Get<int>()); });
        m.BindEventCallback("scroll", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                if (a.empty()) return;
                                closeMenu();
                                mList.scroll.first += a[0].Get<float>() > 0 ? 3 : -3;
                                fill();
                            });
        // Rows are named by the id they showed, never by their slot: the list may have moved since.
        m.BindEventCallback("press", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                const std::string id = a.size() > 1 ? a[1].Get<std::string>() : std::string();
                                if (id.empty() || mList.indexOf(id) < 0) return; // (a group's line)
                                leaveField();
                                select(id);
                                if (buttonOf(e) == 1)
                                    openRowMenu(&e);
                                else
                                    closeMenu();
                            });
        // A click (a press and its release on the row): an outfit is worn, a folder folds. Selecting never wears.
        m.BindEventCallback("pick", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                const std::string id = a.size() > 1 ? a[1].Get<std::string>() : std::string();
                                if (id.empty() || buttonOf(e) != 0 || mView != OutfitsView) return;
                                pickTree(id);
                            });
        m.BindEventCallback("act", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                e.StopPropagation(); // (not the row's click too)
                                const std::string id = a.size() > 1 ? a[1].Get<std::string>() : std::string();
                                if (mView != WearingView) return;
                                if (const sloutfits::Worn* w = wornOf(mWorn, id))
                                    takeOff(*w);
                                mWornNext = 0;
                            });
        m.BindEventCallback("listDown", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&)
                            {
                                if (buttonOf(e) != 1 || onRowPart(e) || mView != OutfitsView) return;
                                int left = 0, top = 0;
                                menuPlace(&e, "olist", mList, left, top);
                                showMenu(treeMenu(uuidOf(mList.selected)), left, top);
                            });
        m.BindEventCallback("clearFilter", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&)
                            {
                                mFilter.clear();
                                dirty("filter");
                                if (Rml::Element* t = e.GetTargetElement())
                                    if (Rml::Element* f = t->GetOwnerDocument()->GetElementById("ofind"))
                                        f->Focus();
                            });
        m.BindEventCallback("openEditor", [](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { openEditor(); });
        m.BindEventCallback("save", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                            { saveChanges(folderFor(uuidOf(mSel[OutfitsView]))); mStateNext = 0; });
        m.BindEventCallback("saveAsNew", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                            { saveAsNew(folderFor(uuidOf(mSel[OutfitsView]))); });
        return true;
    }

    bool sync(F64 now) override
    {
        const float height = heightOf("olist", 360.f);
        bool again = height != mList.heightDp || mFilter != mLastFilter;
        if (mFilter != mLastFilter)
        {
            // (a search starts with nothing chosen: Enter in it chooses the first match before anything is worn)
            mLastFilter         = mFilter;
            mList.scroll.first = 0;
            mList.selected.clear();
            mSel[mView].clear();
            mRebuild            = true;
        }
        if (now >= mStateNext)
        {
            mStateNext = now + 0.25;
            if (pollState())
            {
                footer();
                mRebuild = true; // (the worn outfit's word)
            }
        }
        if (mView == OutfitsView && now >= mTreeNext)
        {
            mTreeNext = now + 1.0;
            collectOutfits(mNodes, mFetched);
            mRebuild = true;
        }
        if (mView == WearingView && now >= mWornNext)
        {
            mWornNext = now + 0.5;
            if (pollWorn(false))
                mRebuild = true;
        }
        if (mRebuild)
        {
            mRebuild = false;
            rebuild();
            again = true;
        }
        if (again)
            fill();
        return false;
    }

    bool onKey(KEY key, MASK mask) override
    {
        if (mask == MASK_CONTROL && (key == KEY_PAGE_UP || key == KEY_PAGE_DOWN))
        {
            setView(mView == OutfitsView ? WearingView : OutfitsView);
            return true;
        }
        if (mask == MASK_SHIFT && key == KEY_F10)
            return openRowMenu(nullptr);
        if (mask != MASK_NONE)
            return false;
        switch (key)
        {
            case KEY_UP: return move(-1);
            case KEY_DOWN: return move(1);
            case KEY_PAGE_UP: return move(-std::max(1, mList.scroll.fit));
            case KEY_PAGE_DOWN: return move(std::max(1, mList.scroll.fit));
            case KEY_HOME: return move(-int(mList.all.size()));
            case KEY_END: return move(int(mList.all.size()));
            case KEY_LEFT:
            case KEY_RIGHT:
                if (mView == OutfitsView)
                    if (const sloutfits::Node* n = nodeOf(mNodes, mList.selected); n && n->folder && (mClosed.count(n->id) == 0) == (key == KEY_LEFT))
                        pickTree(n->id);
                return mList.selectedRow() != nullptr;
            case KEY_RETURN:
                if (mView == OutfitsView && mList.selectedRow())
                    pickTree(mList.selected); // (Enter: the highlighted row's action, rule 7.3)
                return mList.selectedRow() != nullptr;
            case KEY_DELETE:
                return removeSelected();
            case KEY_F2:
                if (mView == OutfitsView)
                    if (const sloutfits::Node* n = nodeOf(mNodes, mList.selected))
                    {
                        if (n->folder) LLOutfitListBase::renameFolder(uuidOf(n->id));
                        else if (get_is_category_renameable(&gInventory, uuidOf(n->id))) LLAppearanceMgr::instance().renameOutfit(uuidOf(n->id));
                        return true;
                    }
                return false;
            default: return false;
        }
    }
    bool onFieldKey(Rml::Element*, KEY key, MASK mask) override
    {
        if (key == KEY_DOWN || key == KEY_UP || (mask == MASK_CONTROL && (key == KEY_PAGE_UP || key == KEY_PAGE_DOWN)))
            return onKey(key, mask); // (from the search straight into the list)
        return false;
    }
    bool onReturn(Rml::Element*, MASK) override
    {
        // Enter in the search with nothing chosen yet chooses the first match: it wears nothing until a second Enter.
        if (!mList.selectedRow())
            return move(1);
        return onKey(KEY_RETURN, MASK_NONE);
    }

    bool showing(const std::string& arg) const override
    {
        return (arg == "outfits" && mView == OutfitsView) || (arg == "wearing" && mView == WearingView);
    }
    void reveal(const std::string& arg) override
    {
        if (arg == "outfits")
            setView(OutfitsView);
        else if (arg == "wearing")
            setView(WearingView);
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
        if (mView == OutfitsView)
            collectOutfits(mNodes, mFetched);
        else
            pollWorn(false);
        pollState();
        footer();
        rebuild();
        if (args.has("select"))
        {
            // the n-th line that is not a group's: selected, never worn
            int n = args["select"].asInteger();
            for (const Row& r : mList.all)
                if (!r.header && n-- == 0)
                {
                    select(r.id);
                    break;
                }
        }
        if (args["wear"].asBoolean() && mView == OutfitsView && mList.selectedRow())
            pickTree(mList.selected);
        if (args["menu"].asBoolean())
            openRowMenu(nullptr);
        fill();
        return true;
    }

private:
    static void openEditor() { LLNewUIWindows::instance().open("outfit_editor"); }

    void setView(int v)
    {
        v = std::clamp(v, 0, int(ChooserViews) - 1);
        if (v == mView)
            return;
        mSel[mView] = mList.selected;
        mView       = v;
        mList.selected     = mSel[mView];
        mList.scroll.first = 0;
        mFilterHint        = kChooserHints[mView];
        closeMenu();
        dirty("view");
        dirty("filterHint");
        mTreeNext = mWornNext = 0;
        mWornSig.clear();
        mRebuild = true;
    }
    void leaveField()
    {
        if (!doc || !doc->GetContext())
            return;
        Rml::Element* field = doc->GetContext()->GetFocusElement();
        if (field && field->GetTagName() == "input")
            slnewui::leaveField(field);
    }
    void select(const std::string& id)
    {
        mList.selected = id;
        mSel[mView]    = id;
        const int at   = mList.indexOf(id);
        if (at >= 0)
            mList.reveal(at);
        fill();
    }
    bool move(int delta)
    {
        const int at = mList.step(delta);
        if (at < 0)
            return false;
        closeMenu();
        select(mList.all[size_t(at)].id);
        return true;
    }
    bool openRowMenu(const Rml::Event* e)
    {
        const Row* r = mList.selectedRow();
        if (!r)
            return false;
        int left = 0, top = 0;
        menuPlace(e, "olist", mList, left, top);
        if (mView == OutfitsView)
            showMenu(treeRowMenu(r->id, []() { openEditor(); }), left, top);
        else if (const sloutfits::Worn* w = wornOf(mWorn, r->id))
            showMenu(wornMenu(*w, [](LLWearableType::EType type)
                              {
                                  // (the replacements are Edit outfit's add list, on that type)
                                  if (LLNewUIWindow* editor = LLNewUIWindows::instance().open("outfit_editor"))
                                      editor->reveal("add:" + LLWearableType::getInstance()->getTypeName(type));
                              }),
                     left, top);
        return true;
    }
    bool removeSelected()
    {
        const Row* r = mList.selectedRow();
        if (!r)
            return false;
        if (mView == WearingView)
        {
            if (const sloutfits::Worn* w = wornOf(mWorn, r->id))
                takeOff(*w);
            mWornNext = 0;
            return true;
        }
        const LLUUID id = uuidOf(r->id);
        if (const sloutfits::Node* n = nodeOf(mNodes, r->id); n && n->folder)
            LLOutfitListBase::removeFolder(id); // (asks first, as classic)
        else
            LLOutfitListBase::confirmRemoveOutfit(id); // (asks first; not the worn outfit)
        return true;
    }
    void rebuild()
    {
        if (mView == OutfitsView)
        {
            treeRows(mList, mNodes, mClosed, mFilter, mBase, mDirty);
            mEmptyText = !mFilter.empty() ? "No matches." : myOutfits().isNull() ? "Loading..." : "No outfits yet. Save what you wear as a new outfit.";
        }
        else
        {
            wornRows(mList, mWorn, mFilter, false);
            mEmptyText = !mFilter.empty() ? "No matches." : "Nothing worn.";
        }
        dirty("emptyText");
    }
    void fill()
    {
        if (mList.fill(heightOf("olist", 360.f)))
        {
            dirty("thumbTop");
            dirty("thumbH");
        }
        dirty("rows");
        dirty("count");
    }
    void footer()
    {
        mSaveOn   = mSave.on;
        mSaveTip  = mSave.why;
        mAsNewOn  = mSave.asNewOn;
        mAsNewTip = mSave.asNewWhy;
        for (const char* v : { "saveOn", "saveTip", "asNewOn", "asNewTip" })
            dirty(v);
    }

    std::vector<std::string> mViews;
    int                      mView = OutfitsView;
    std::string              mFilter, mLastFilter, mFilterHint, mEmptyText = "Loading...";
    std::string              mSel[ChooserViews];
    ListView                 mList;
    bool                     mRebuild = true;
    bool                     mSaveOn = false, mAsNewOn = true;
    std::string              mSaveTip, mAsNewTip;
};

// ---- Edit outfit ----

enum EditorList
{
    LibList,
    WornList,
    AddList,
    EditorLists
};
const char* const kListIds[EditorLists] = { "llist", "wlist", "alist" };

// A wearable the add list can show.
struct AddEntry
{
    LLUUID              id;
    std::string         name, folded, where, icon;
    sloutfits::AddKind  kind = sloutfits::AddKind::Clothing;
    int                 type = -1;
    time_t              made = 0;
};

class OutfitEditorWindow final : public OutfitPanel
{
public:
    const char* rml() const override { return LLNewUIWindowDocs::kOutfitEditorRml; }
    const char* model() const override { return "outfitedit"; }

    bool bind(Rml::DataModelConstructor& m) override
    {
        registerRow(m);
        m.Bind("libRows", &mLists[LibList].rows);
        m.Bind("libCount", &mLists[LibList].count);
        m.Bind("libThumbTop", &mLists[LibList].scroll.thumbTop);
        m.Bind("libThumbH", &mLists[LibList].scroll.thumbH);
        m.Bind("libFilter", &mLibFilter);
        m.Bind("libEmpty", &mLibEmpty);
        m.Bind("wornRows", &mLists[WornList].rows);
        m.Bind("wornCount", &mLists[WornList].count);
        m.Bind("wornThumbTop", &mLists[WornList].scroll.thumbTop);
        m.Bind("wornThumbH", &mLists[WornList].scroll.thumbH);
        m.Bind("addRows", &mLists[AddList].rows);
        m.Bind("addCount", &mLists[AddList].count);
        m.Bind("addThumbTop", &mLists[AddList].scroll.thumbTop);
        m.Bind("addThumbH", &mLists[AddList].scroll.thumbH);
        m.Bind("addFilter", &mAddFilter);
        m.Bind("addEmpty", &mAddEmpty);
        m.Bind("addStatus", &mAddStatus);
        m.Bind("curName", &mCurName);
        m.Bind("curState", &mCurState);
        m.Bind("saveOn", &mSaveOn);
        m.Bind("saveTip", &mSaveTip);
        m.Bind("asNewOn", &mAsNewOn);
        m.Bind("asNewTip", &mAsNewTip);
        m.Bind("undoOn", &mUndoOn);
        m.Bind("counts", &mCounts);
        m.BindEventCallback("scroll", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a)
                            {
                                if (a.size() < 2) return;
                                const int l = std::clamp(a[0].Get<int>(), 0, int(EditorLists) - 1);
                                closeMenu();
                                mLists[l].scroll.first += a[1].Get<float>() > 0 ? 3 : -3;
                                fill(l);
                            });
        m.BindEventCallback("press", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                if (a.size() < 3) return;
                                const int         l  = std::clamp(a[0].Get<int>(), 0, int(EditorLists) - 1);
                                const std::string id = a[2].Get<std::string>();
                                if (id.empty() || mLists[l].indexOf(id) < 0) return;
                                mActive = l;
                                select(l, id);
                                if (buttonOf(e) == 1)
                                    openRowMenu(l, &e);
                                else
                                    closeMenu();
                            });
        m.BindEventCallback("pick", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                if (a.size() < 3 || buttonOf(e) != 0 || a[0].Get<int>() != LibList) return;
                                pickTree(a[2].Get<std::string>()); // (an outfit is worn, a folder folds; the other lists select)
                            });
        m.BindEventCallback("act", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                e.StopPropagation();
                                if (a.size() < 4) return;
                                act(a[0].Get<int>(), a[2].Get<std::string>(), a[3].Get<int>());
                            });
        m.BindEventCallback("listDown", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                if (a.empty() || buttonOf(e) != 1 || onRowPart(e)) return;
                                sectionMenu(a[0].Get<int>(), &e);
                            });
        m.BindEventCallback("sectionMenu", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            { if (!a.empty()) sectionMenu(a[0].Get<int>(), &e); });
        m.BindEventCallback("newFolder", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                            { LLOutfitListBase::createFolderIn(folderFor(uuidOf(mLists[LibList].selected))); });
        m.BindEventCallback("newWearable", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&)
                            {
                                int left = 0, top = 0;
                                menuPlace(&e, "alist", mLists[AddList], left, top);
                                showMenu(createMenu(), left, top);
                            });
        // (the select's options are fixed in the document; its change for the first option when a document is
        // built is no choice: mSelectGuard, and a document sync has not seen yet, a theme switch's, is guarded too)
        m.BindEventCallback("addKind", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList& a)
                            {
                                if (a.empty() || mSelectGuard > 0) return;
                                const Rml::Element* t = e.GetTargetElement();
                                if (!t || t->GetOwnerDocument() != mDocSeen) return;
                                setAddChoice(a[0].Get<std::string>(), false);
                            });
        m.BindEventCallback("save", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                            { saveChanges(folderFor(uuidOf(mLists[LibList].selected))); mStateNext = 0; });
        m.BindEventCallback("saveAsNew", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                            { saveAsNew(folderFor(uuidOf(mLists[LibList].selected))); });
        m.BindEventCallback("undo", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                            {
                                // classic Undo changes (REVERT_BTN): the worn outfit as saved, tested again at the click
                                LLAppearanceMgr& mgr = LLAppearanceMgr::instance();
                                if (mgr.isOutfitDirty() && mgr.getBaseOutfitUUID().notNull() && !gAgentWearables.isCOFChangeInProgress())
                                    mgr.wearBaseOutfit();
                                mStateNext = 0;
                            });
        return true;
    }

    bool sync(F64 now) override
    {
        if (doc != mDocSeen) // (a document built or rebuilt: its select's first change is no choice)
        {
            mDocSeen     = doc;
            mSelectGuard = 3;
        }
        if (mSelectGuard > 0 && --mSelectGuard == 1)
            if (auto* sel = doc ? dynamic_cast<Rml::ElementFormControlSelect*>(doc->GetElementById("addKind")) : nullptr)
                sel->SetValue(mAddChoice); // (the choice kept across the rebuild)
        bool again[EditorLists] = {};
        for (int l = 0; l < EditorLists; ++l)
            again[l] = heightOf(kListIds[l], 300.f) != mLists[l].heightDp;
        // (a search starts with nothing chosen: Enter in it chooses the first match before anything is worn)
        if (mLibFilter != mLibLast)
        {
            mLibLast                      = mLibFilter;
            mLists[LibList].scroll.first = 0;
            mLists[LibList].selected.clear();
            mTreeNext                     = 0;
        }
        if (mAddFilter != mAddLast)
        {
            mAddLast                      = mAddFilter;
            mLists[AddList].scroll.first = 0;
            mLists[AddList].selected.clear();
            addRows();
            again[AddList] = true;
        }
        if (now >= mStateNext)
        {
            mStateNext = now + 0.25;
            if (pollState())
            {
                header();
                mTreeNext = 0; // (the worn outfit's word)
            }
        }
        if (now >= mTreeNext)
        {
            mTreeNext = now + 1.0;
            collectOutfits(mNodes, mFetched);
            treeRows(mLists[LibList], mNodes, mClosed, mLibFilter, mBase, mDirty);
            mLibEmpty = !mLibFilter.empty() ? "No matches." : "No outfits yet.";
            dirty("libEmpty");
            again[LibList] = true;
        }
        if (now >= mWornNext)
        {
            mWornNext = now + 0.5;
            counts();
            if (pollWorn(true))
            {
                wornRows(mLists[WornList], mWorn, std::string(), true);
                again[WornList] = true;
                mAddNext = 0; // (what is not worn changed)
            }
        }
        // the add list reads the whole inventory: when its choice or what is worn changes, and while the
        // inventory is still loading, every 5 s
        if (now >= mAddNext)
        {
            const bool loading = !LLInventoryModelBackgroundFetch::instance().isEverythingFetched();
            mAddNext = loading ? now + 5.0 : now + 3600.0;
            collectAdd();
            addRows();
            again[AddList] = true;
        }
        for (int l = 0; l < EditorLists; ++l)
            if (again[l])
                fill(l);
        return false;
    }

    bool onKey(KEY key, MASK mask) override
    {
        if (mask == MASK_SHIFT && key == KEY_F10)
            return openRowMenu(mActive, nullptr);
        // (the sections, as tabs)
        if (mask == MASK_CONTROL && (key == KEY_PAGE_UP || key == KEY_PAGE_DOWN))
        {
            mActive = (mActive + (key == KEY_PAGE_DOWN ? 1 : EditorLists - 1)) % EditorLists;
            return true;
        }
        if (mask != MASK_NONE)
            return false;
        ListView& list = mLists[mActive];
        switch (key)
        {
            case KEY_UP: return move(-1);
            case KEY_DOWN: return move(1);
            case KEY_PAGE_UP: return move(-std::max(1, list.scroll.fit));
            case KEY_PAGE_DOWN: return move(std::max(1, list.scroll.fit));
            case KEY_LEFT:
            case KEY_RIGHT:
                if (mActive == LibList)
                    if (const sloutfits::Node* n = nodeOf(mNodes, list.selected); n && n->folder && (mClosed.count(n->id) == 0) == (key == KEY_LEFT))
                        pickTree(n->id);
                return list.selectedRow() != nullptr;
            case KEY_RETURN:
                if (!list.selectedRow())
                    return false;
                if (mActive == LibList)
                    pickTree(list.selected);
                else if (mActive == AddList)
                    act(AddList, list.selected, 1); // (Wear)
                else if (const sloutfits::Worn* w = wornOf(mWorn, list.selected))
                    editWorn(*w);
                return true;
            case KEY_DELETE:
                if (!list.selectedRow())
                    return false;
                if (mActive == WornList)
                    act(WornList, list.selected, 1);
                else if (mActive == LibList)
                {
                    const sloutfits::Node* n = nodeOf(mNodes, list.selected);
                    if (n && n->folder) LLOutfitListBase::removeFolder(uuidOf(n->id));
                    else if (n) LLOutfitListBase::confirmRemoveOutfit(uuidOf(n->id));
                }
                return true;
            default: return false;
        }
    }
    bool onFieldKey(Rml::Element* field, KEY key, MASK mask) override
    {
        if (field)
            mActive = field->GetId() == "afind" ? AddList : LibList;
        if (key == KEY_DOWN || key == KEY_UP)
            return onKey(key, mask);
        return false;
    }
    bool onReturn(Rml::Element* field, MASK) override
    {
        if (field)
            mActive = field->GetId() == "afind" ? AddList : LibList;
        if (!mLists[mActive].selectedRow())
            return move(1); // (Enter in a search first chooses the first match; a second Enter acts)
        return onKey(KEY_RETURN, MASK_NONE);
    }

    // "add:<wearable type>": the add list on that type (a worn thing's Replace, from the outfit chooser).
    void reveal(const std::string& arg) override
    {
        if (arg.rfind("add:", 0) == 0)
            setAddChoice(arg.substr(4), true);
    }

    bool onTest(const LLSD& args) override
    {
        if (args.has("list"))
            mActive = std::clamp(int(args["list"].asInteger()), 0, int(EditorLists) - 1);
        if (args.has("kind"))
            setAddChoice(args["kind"].asString(), true);
        if (args.has("filter"))
        {
            (mActive == AddList ? mAddFilter : mLibFilter) = args["filter"].asString();
            dirty(mActive == AddList ? "addFilter" : "libFilter");
        }
        pollState();
        header();
        collectOutfits(mNodes, mFetched);
        treeRows(mLists[LibList], mNodes, mClosed, mLibFilter, mBase, mDirty);
        pollWorn(true);
        wornRows(mLists[WornList], mWorn, std::string(), true);
        collectAdd();
        addRows();
        if (args.has("select"))
        {
            int n = args["select"].asInteger();
            for (const Row& r : mLists[mActive].all)
                if (!r.header && n-- == 0)
                {
                    select(mActive, r.id);
                    break;
                }
        }
        if (args["menu"].asBoolean())
            openRowMenu(mActive, nullptr);
        for (int l = 0; l < EditorLists; ++l)
            fill(l);
        return true;
    }

private:
    void select(int l, const std::string& id)
    {
        ListView& list = mLists[l];
        list.selected  = id;
        const int at   = list.indexOf(id);
        if (at >= 0)
            list.reveal(at);
        fill(l);
    }
    bool move(int delta)
    {
        ListView& list = mLists[mActive];
        const int at   = list.step(delta);
        if (at < 0)
            return false;
        closeMenu();
        select(mActive, list.all[size_t(at)].id);
        return true;
    }
    void fill(int l)
    {
        static const char* const rows[EditorLists]   = { "libRows", "wornRows", "addRows" };
        static const char* const counts[EditorLists] = { "libCount", "wornCount", "addCount" };
        static const char* const tops[EditorLists]   = { "libThumbTop", "wornThumbTop", "addThumbTop" };
        static const char* const hs[EditorLists]     = { "libThumbH", "wornThumbH", "addThumbH" };
        if (mLists[l].fill(heightOf(kListIds[l], 300.f)))
        {
            dirty(tops[l]);
            dirty(hs[l]);
        }
        dirty(rows[l]);
        dirty(counts[l]);
    }
    void header()
    {
        mCurName  = sloutfits::currentName(mBase.notNull(), mBaseName);
        mCurState = mLocked ? "changing…" : mBase.isNull() ? "not saved" : mDirty ? "changed" : "saved";
        mSaveOn   = mSave.on;
        mSaveTip  = mSave.why;
        mAsNewOn  = mSave.asNewOn;
        mAsNewTip = mSave.asNewWhy;
        mUndoOn   = mDirty && mBase.notNull() && !mLocked;
        for (const char* v : { "curName", "curState", "saveOn", "saveTip", "asNewOn", "asNewTip", "undoOn" })
            dirty(v);
    }
    void counts()
    {
        std::string c = llformat("Clothing layers %u of %u", gAgentWearables.getClothingLayerCount(), (U32)LLAgentWearables::MAX_CLOTHING_LAYERS);
        if (isAgentAvatarValid())
            c += llformat("  ·  Attachments %u of %d", gAgentAvatarp->getNumAttachments(), gAgentAvatarp->getMaxAttachments());
        if (c != mCounts)
        {
            mCounts = c;
            dirty("counts");
        }
    }

    // The add list's choice: "all", "clothing", "bodyparts", "attachments" or a wearable type's name.
    void setAddChoice(const std::string& choice, bool showSelect)
    {
        sloutfits::AddKind kind = sloutfits::AddKind::All;
        int                type = -1;
        if (choice == "clothing") kind = sloutfits::AddKind::Clothing;
        else if (choice == "bodyparts") kind = sloutfits::AddKind::BodyParts;
        else if (choice == "attachments") kind = sloutfits::AddKind::Attachments;
        else if (choice != "all")
        {
            const LLWearableType::EType t = LLWearableType::getInstance()->typeNameToType(choice);
            if (t == LLWearableType::WT_INVALID || t == LLWearableType::WT_NONE)
                return;
            kind = sloutfits::AddKind::Type;
            type = int(t);
        }
        if (choice == mAddChoice)
            return;
        mAddChoice = choice;
        mAddKind   = kind;
        mAddType   = type;
        mLists[AddList].scroll.first = 0;
        if (showSelect)
            if (auto* sel = doc ? dynamic_cast<Rml::ElementFormControlSelect*>(doc->GetElementById("addKind")) : nullptr)
            {
                mSelectGuard = std::max(mSelectGuard, 2); // (setting it fires its change)
                sel->SetValue(choice);
            }
        addRows();
        fill(AddList);
    }

    // The wearables not worn, in the person's inventory (not the Library, the Trash or links), as the classic
    // outfit editor's list finds them (LLFindWearablesEx).
    void collectAdd()
    {
        mAdd.clear();
        LLInventoryModel::cat_array_t  cats;
        LLInventoryModel::item_array_t items;
        LLFindWearablesEx              notWorn(/*is_worn=*/false, /*include_body_parts=*/true);
        gInventory.collectDescendentsIf(gInventory.getRootFolderID(), cats, items, LLInventoryModel::EXCLUDE_TRASH, notWorn);
        LLWearableType* types = LLWearableType::getInstance();
        for (const LLPointer<LLViewerInventoryItem>& it : items)
        {
            const LLViewerInventoryItem* i = it;
            if (!i || i->getIsLinkType() || i->getType() == LLAssetType::AT_GESTURE)
                continue;
            AddEntry e;
            e.id     = i->getUUID();
            e.name   = i->getName();
            e.folded = fold(e.name);
            e.made   = i->getCreationDate();
            e.icon   = LLInventoryIcon::getIconName(i->getType(), i->getInventoryType(), i->getFlags());
            if (i->getType() == LLAssetType::AT_OBJECT)
            {
                e.kind  = sloutfits::AddKind::Attachments;
                e.where = "Object";
            }
            else
            {
                e.kind  = i->getType() == LLAssetType::AT_BODYPART ? sloutfits::AddKind::BodyParts : sloutfits::AddKind::Clothing;
                e.type  = int(i->getWearableType());
                e.where = types->getTypeLabel(i->getWearableType());
            }
            mAdd.push_back(std::move(e));
        }
        sortAdd();
    }
    void sortAdd()
    {
        std::stable_sort(mAdd.begin(), mAdd.end(), [this](const AddEntry& a, const AddEntry& b)
                         {
                             if (mAddSort == 1 && a.made != b.made) return a.made > b.made; // most recent first
                             if (mAddSort == 2 && (a.kind != b.kind || a.type != b.type))
                                 return a.kind != b.kind ? int(a.kind) < int(b.kind) : a.type < b.type;
                             return LLStringUtil::compareDict(a.name, b.name) < 0;
                         });
    }
    void addRows()
    {
        ListView&         list   = mLists[AddList];
        const std::string filter = fold(mAddFilter);
        list.all.clear();
        size_t matches = 0;
        for (const AddEntry& e : mAdd)
        {
            if (!sloutfits::addMatches(mAddKind, mAddType, e.kind, e.type) || (!filter.empty() && e.folded.find(filter) == std::string::npos))
                continue;
            if (++matches > sloutfits::kAddMost)
                continue;
            Row r;
            r.id    = e.id.asString();
            r.label = e.name;
            r.meta  = e.where;
            r.deco  = decoOf(e.icon);
            r.act1  = "Wear";
            r.act2  = e.kind == sloutfits::AddKind::BodyParts ? "" : "Add"; // (a body part only replaces)
            r.tip   = e.kind == sloutfits::AddKind::BodyParts ? "Wear it in place of your " + e.where : "Wear it, or add it to what you wear";
            list.all.push_back(std::move(r));
        }
        mAddEmpty  = !filter.empty() || mAddKind != sloutfits::AddKind::All ? "No matches." : "Nothing to add: every wearable you have is worn.";
        mAddStatus = matches > sloutfits::kAddMost ? llformat("%u of %u shown: search to narrow them", U32(sloutfits::kAddMost), U32(matches))
                                                   : llformat("%u found", U32(matches));
        if (!LLInventoryModelBackgroundFetch::instance().isEverythingFetched())
            mAddStatus += "  ·  Fetching items...";
        dirty("addEmpty");
        dirty("addStatus");
    }

    // A row's control: Worn: 1 take off / detach, 2 edit. Add: 1 wear, 2 add.
    void act(int l, const std::string& id, int which)
    {
        if (l == WornList)
        {
            if (const sloutfits::Worn* w = wornOf(mWorn, id))
            {
                if (which == 3 || which == 4) // a layer closer (3) or further (4): classic's arrows
                {
                    const LLUUID item = uuidOf(w->id);
                    if (w->group == Group::Clothing && gAgentWearables.canMoveWearable(item, which == 3))
                        LLAppearanceMgr::instance().moveWearable(gInventory.getItem(item), which == 3);
                }
                else
                    which == 2 ? editWorn(*w) : takeOff(*w);
            }
            mWornNext = 0;
        }
        else if (l == AddList)
        {
            const LLUUID item_id = uuidOf(id);
            if (item_id.isNull() || !get_can_item_be_worn(item_id))
                return;
            // the inventory's own Wear and Add (LLWearableBridge::wearOnAvatar / wearAddOnAvatar)
            const auto retained = LLAppearanceMgr::instance().tryWearItemOnAvatar(item_id, true, which != 2);
            if (!inventory_operation_admitted(retained))
                return;
            mWornNext = 0;
        }
    }

    bool openRowMenu(int l, const Rml::Event* e)
    {
        ListView&  list = mLists[l];
        const Row* r    = list.selectedRow();
        if (!r)
            return false;
        int left = 0, top = 0;
        menuPlace(e, kListIds[l], list, left, top);
        if (l == LibList)
            showMenu(treeRowMenu(r->id, std::function<void()>()), left, top); // (Edit outfit is this window)
        else if (l == WornList)
        {
            if (const sloutfits::Worn* w = wornOf(mWorn, r->id))
                showMenu(wornMenu(*w, [this](LLWearableType::EType type)
                                  { setAddChoice(LLWearableType::getInstance()->getTypeName(type), true); }),
                         left, top);
        }
        else
        {
            const LLUUID id    = uuidOf(r->id);
            const bool   wear  = get_can_item_be_worn(id);
            std::vector<Action> rows;
            rows.push_back(menuRow("Wear", [this, rid = r->id]() { act(AddList, rid, 1); }, !wear));
            if (!r->act2.empty())
                rows.push_back(menuRow("Add", [this, rid = r->id]() { act(AddList, rid, 2); }, !wear));
            rows.push_back(menuRow("Show in inventory", [id]() { show_item_original(id); }));
            showMenu(std::move(rows), left, top);
        }
        return true;
    }

    // A section's more button (and a right click on its list's empty space).
    void sectionMenu(int l, const Rml::Event* e)
    {
        int left = 0, top = 0;
        l = std::clamp(l, 0, int(EditorLists) - 1);
        menuPlace(e, kListIds[l], mLists[l], left, top);
        if (l == LibList)
        {
            showMenu(treeMenu(uuidOf(mLists[LibList].selected)), left, top);
            return;
        }
        std::vector<Action> rows;
        if (l == WornList)
        {
            // the classic Appearance floater's own: the wearable editor on the shape, on the worn physics (the classic
            // floater has no page of its own for physics: its wearable is edited, greyed while none is worn), hover height
            rows.push_back(menuRow("Edit shape", []() { LLFloaterSidePanelContainer::showPanel("appearance", LLSD().with("type", "edit_shape")); }));
            const LLUUID physics = gAgentWearables.getWearableCount(LLWearableType::WT_PHYSICS)
                                   ? gAgentWearables.getWearableItemID(LLWearableType::WT_PHYSICS, 0) : LLUUID::null;
            rows.push_back(menuRow("Edit physics", [physics]() { LLAgentWearables::editWearable(physics); }, physics.isNull()));
            rows.push_back(menuRow("Hover height", []() { LLFloaterReg::showInstance("edit_hover_height"); }));
            Action create = menuRow("Create new", std::function<void()>());
            create.sub       = createMenu();
            create.lineAbove = true;
            rows.push_back(std::move(create));
        }
        else
        {
            static const char* const labels[] = { "Sort by name", "Sort by most recent", "Sort by type" };
            for (int s = 0; s < 3; ++s)
            {
                Action a = menuRow(labels[s], [this, s]()
                                {
                                    mAddSort = s;
                                    sortAdd();
                                    addRows();
                                    fill(AddList);
                                });
                a.check = true;
                a.on    = mAddSort == s;
                rows.push_back(std::move(a));
            }
        }
        showMenu(std::move(rows), left, top);
    }

    ListView    mLists[EditorLists];
    int         mActive = WornList; // the list the keys move in (the last pressed)
    std::string mLibFilter, mLibLast, mLibEmpty = "Loading...";
    std::string mAddFilter, mAddLast, mAddEmpty = "Loading...", mAddStatus;
    std::string mAddChoice = "all";
    sloutfits::AddKind mAddKind = sloutfits::AddKind::All;
    int         mAddType = -1, mAddSort = 0;
    std::vector<AddEntry> mAdd;
    F64         mAddNext = 0;
    std::string mCurName = "Unsaved outfit", mCurState, mSaveTip, mAsNewTip, mCounts;
    bool        mSaveOn = false, mAsNewOn = true, mUndoOn = false;
    int         mSelectGuard = 0;
    const Rml::ElementDocument* mDocSeen = nullptr;
};
} // namespace

bool slNewUIClassicAppearanceBusy()
{
    const LLFloater* classic = LLFloaterReg::findInstance("appearance");
    return (classic && classic->getVisible()) || gAgentCamera.cameraCustomizeAvatar();
}

void slNewUIRegisterOutfits(LLNewUIWindows& windows)
{
    {
        // Appearance, the outfit chooser: top right under the bar, small (its default home is Inventory's, rule 8.1)
        LLNewUIWindows::Kind k;
        k.kind  = "outfits";
        k.title = "Appearance";
        k.place = { -12.f, 56.f, 320.f, 480.f };
        k.minW  = 280.f;
        k.minH  = 260.f;
        k.make  = [](const std::string&) -> std::unique_ptr<LLNewUIWindow> { return std::make_unique<OutfitsWindow>(); };
        windows.registerKind(k);
    }
    {
        // Edit outfit: temporary, floating at the left under the bar, beside the chooser; not reopened at login
        LLNewUIWindows::Kind k;
        k.kind    = "outfit_editor";
        k.title   = "Edit outfit";
        k.place   = { 16.f, 56.f, 940.f, 620.f };
        k.minW    = 720.f;
        k.minH    = 380.f;
        k.restore = false;
        k.make    = [](const std::string&) -> std::unique_ptr<LLNewUIWindow> { return std::make_unique<OutfitEditorWindow>(); };
        windows.registerKind(k);
    }
}
