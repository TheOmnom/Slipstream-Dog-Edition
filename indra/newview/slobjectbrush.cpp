/**
 * @file slobjectbrush.cpp
 * @brief Native Object / Foliage Brush tool and palette floater (Dog Edition).
 */

#include "llviewerprecompiledheaders.h"
#include "slobjectbrush.h"

#include "llagent.h"
#include "llappviewer.h"
#include "llbutton.h"
#include "llcallbacklist.h"
#include "llcheckboxctrl.h"
#include "llcombobox.h"
#include "llfloaterreg.h"
#include "llinventoryfunctions.h"
#include "llinventorymodel.h"
#include "llinventorymodelbackgroundfetch.h"
#include "llkeyboard.h"
#include "llparcel.h"
#include "llpermissions.h"
#include "llrand.h"
#include "llrender.h"
#include "llscrolllistctrl.h"
#include "llselectmgr.h"
#include "llsliderctrl.h"
#include "llspinctrl.h"
#include "llstring.h"
#include "lltextbox.h"
#include "lltooldraganddrop.h"
#include "lltoolmgr.h"
#include "lltoolpie.h"
#include "llui.h"
#include "llviewercontrol.h"
#include "llviewerinventory.h"
#include "llviewerobjectlist.h"
#include "llviewerparcelmgr.h"
#include "llviewerregion.h"
#include "llviewerwindow.h"
#include "llworld.h"
#include "message.h"
#include "pipeline.h"
#include "rlvhandler.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <sstream>

namespace
{
constexpr size_t kMaxRezQueueSize         = 120;
constexpr size_t kMaxRecentPlacedPoints   = 256;
constexpr size_t kMaxUndoStrokes          = 20;
constexpr F32    kMinRezIntervalSec       = 0.085f;
constexpr F64    kInFlightExpireSec       = 6.0;
constexpr S32    kRingSegments            = 64;
constexpr F64    kMaxRezDistanceMeters    = 63.0;

F64 computeSurfaceTangentDeltaZ(F64 dx, F64 dy, const LLVector3& normal, F64 max_abs_dz)
{
    if (normal.mV[VZ] <= 0.35f)
        return 0.0;

    const F64 dz = -(static_cast<F64>(normal.mV[VX]) * dx +
                     static_cast<F64>(normal.mV[VY]) * dy) /
                   static_cast<F64>(normal.mV[VZ]);
    return llclamp(dz, -max_abs_dz, max_abs_dz);
}
} // namespace

// ============================================================================
// SLToolObjectBrush
// ============================================================================

SLToolObjectBrush::SLToolObjectBrush()
    : LLTool("ObjectBrush")
{
    mRezPaceTimer.reset();
    mSoundThrottleTimer.reset();
}

SLToolObjectBrush::~SLToolObjectBrush()
{
    if (mIdleRegistered)
    {
        gIdleCallbacks.deleteFunction(&SLToolObjectBrush::onIdle, this);
        mIdleRegistered = false;
    }
}

void SLToolObjectBrush::activateBrush()
{
    if (!mPaletteLoaded)
    {
        loadPaletteFromSettings();
    }

    if (LLToolMgr::getInstance()->getCurrentToolset() != gBasicToolset ||
        LLToolMgr::getInstance()->getBaseTool() != this)
    {
        LLToolMgr::getInstance()->setCurrentToolset(gBasicToolset);
        gBasicToolset->selectTool(this);
    }

    if (!mIdleRegistered)
    {
        gIdleCallbacks.addFunction(&SLToolObjectBrush::onIdle, this);
        mIdleRegistered = true;
    }

    notifyFloaterChanged();
}

void SLToolObjectBrush::deactivateBrush()
{
    mIsDragging = false;
    mHasHoverPos = false;
    if (hasMouseCapture())
    {
        setMouseCapture(false);
    }

    if (LLToolMgr::getInstance()->getBaseTool() == this)
    {
        LLToolMgr::getInstance()->setCurrentToolset(gBasicToolset);
        gBasicToolset->selectTool(LLToolPie::getInstance());
    }

    notifyFloaterChanged();
}

bool SLToolObjectBrush::isBrushActive() const
{
    return LLToolMgr::instanceExists() &&
           LLToolMgr::getInstance()->getBaseTool() == const_cast<SLToolObjectBrush*>(this);
}

void SLToolObjectBrush::handleSelect()
{
    if (!mPaletteLoaded)
    {
        loadPaletteFromSettings();
    }
    if (!mIdleRegistered)
    {
        gIdleCallbacks.addFunction(&SLToolObjectBrush::onIdle, this);
        mIdleRegistered = true;
    }
    notifyFloaterChanged();
}

void SLToolObjectBrush::handleDeselect()
{
    mIsDragging = false;
    mHasHoverPos = false;
    if (hasMouseCapture())
    {
        setMouseCapture(false);
    }
    if (gViewerWindow)
    {
        gViewerWindow->setCursor(UI_CURSOR_ARROW);
    }
    notifyFloaterChanged();
}

void SLToolObjectBrush::onMouseCaptureLost()
{
    mIsDragging = false;
}

bool SLToolObjectBrush::addInventoryItem(const LLUUID& item_id, std::string& out_feedback)
{
    if (!mPaletteLoaded)
    {
        loadPaletteFromSettings();
    }

    LLViewerInventoryItem* raw_item = gInventory.getItem(item_id);
    if (!raw_item)
    {
        out_feedback = "Could not locate inventory item.";
        return false;
    }

    LLUUID canonical_id = raw_item->getLinkedUUID();
    LLViewerInventoryItem* item = gInventory.getItem(canonical_id);
    if (!item)
    {
        item = raw_item;
        canonical_id = raw_item->getUUID();
    }

    if (item->getType() != LLAssetType::AT_OBJECT)
    {
        out_feedback = "Skipped '" + item->getName() + "' (only Object inventory items can be painted).";
        return false;
    }

    if (!item->getPermissions().allowCopyBy(gAgent.getID()))
    {
        out_feedback = "Refused '" + item->getName() + "' (no-copy objects cannot be used in Brush Mode).";
        return false;
    }

    for (const auto& entry : mPalette)
    {
        if (entry.mItemID == canonical_id)
        {
            out_feedback = "'" + item->getName() + "' is already in the brush palette.";
            return false;
        }
    }

    SLObjectBrushPaletteItem added;
    added.mItemID = canonical_id;
    added.mName   = item->getName();
    added.mWeight = 1;
    mPalette.push_back(added);
    if (!item->isFinished())
    {
        LLInventoryModelBackgroundFetch::instance().scheduleItemFetch(canonical_id, true);
    }
    mShuffleBag.clear();
    savePaletteToSettings();

    out_feedback = "Added '" + item->getName() + "' to brush palette.";
    return true;
}

void SLToolObjectBrush::addInventoryCategory(const LLUUID& cat_id, S32& out_added, S32& out_skipped_nocopy)
{
    out_added = 0;
    out_skipped_nocopy = 0;

    if (!mPaletteLoaded)
    {
        loadPaletteFromSettings();
    }

    LLInventoryModel::cat_array_t cats;
    LLInventoryModel::item_array_t items;
    gInventory.collectDescendents(cat_id, cats, items, LLInventoryModel::EXCLUDE_TRASH);

    for (LLViewerInventoryItem* raw_item : items)
    {
        if (!raw_item)
            continue;

        LLUUID canonical_id = raw_item->getLinkedUUID();
        LLViewerInventoryItem* item = gInventory.getItem(canonical_id);
        if (!item)
        {
            item = raw_item;
            canonical_id = raw_item->getUUID();
        }

        if (item->getType() != LLAssetType::AT_OBJECT)
            continue;

        if (!item->getPermissions().allowCopyBy(gAgent.getID()))
        {
            ++out_skipped_nocopy;
            continue;
        }

        bool duplicate = false;
        for (const auto& existing : mPalette)
        {
            if (existing.mItemID == canonical_id)
            {
                duplicate = true;
                break;
            }
        }
        if (duplicate)
            continue;

        SLObjectBrushPaletteItem added;
        added.mItemID = canonical_id;
        added.mName   = item->getName();
        added.mWeight = 1;
        mPalette.push_back(added);
        if (!item->isFinished())
        {
            LLInventoryModelBackgroundFetch::instance().scheduleItemFetch(canonical_id, true);
        }
        ++out_added;
    }

    if (out_added > 0)
    {
        mShuffleBag.clear();
        savePaletteToSettings();
    }
}

void SLToolObjectBrush::removePaletteIndex(S32 idx)
{
    if (idx < 0 || idx >= static_cast<S32>(mPalette.size()))
        return;

    mPalette.erase(mPalette.begin() + idx);
    mShuffleBag.clear();
    if (mSequentialIndex >= static_cast<S32>(mPalette.size()))
    {
        mSequentialIndex = 0;
    }
    savePaletteToSettings();
}

void SLToolObjectBrush::adjustWeight(S32 idx, S32 delta)
{
    if (idx < 0 || idx >= static_cast<S32>(mPalette.size()))
        return;

    mPalette[idx].mWeight = llclamp(mPalette[idx].mWeight + delta, 1, 10);
    mShuffleBag.clear();
    savePaletteToSettings();
}

void SLToolObjectBrush::clearPalette()
{
    mPalette.clear();
    mShuffleBag.clear();
    mSequentialIndex = 0;
    savePaletteToSettings();
}

void SLToolObjectBrush::loadPaletteFromSettings()
{
    mPaletteLoaded = true;
    mPalette.clear();
    mShuffleBag.clear();

    const std::string raw = gSavedPerAccountSettings.getString("SlipstreamObjectBrushPalette");
    if (raw.empty())
        return;

    std::stringstream ss(raw);
    std::string token;
    while (std::getline(ss, token, ','))
    {
        LLStringUtil::trim(token);
        if (token.empty())
            continue;

        std::string uuid_str = token;
        S32 weight = 1;
        const size_t colon = token.find(':');
        if (colon != std::string::npos)
        {
            uuid_str = token.substr(0, colon);
            try
            {
                weight = llclamp(std::stoi(token.substr(colon + 1)), 1, 10);
            }
            catch (...)
            {
                weight = 1;
            }
        }

        LLUUID id;
        if (!id.set(uuid_str, false) || id.isNull())
            continue;

        LLViewerInventoryItem* item = gInventory.getItem(id);
        if (!item)
            continue;

        if (item->getType() != LLAssetType::AT_OBJECT ||
            !item->getPermissions().allowCopyBy(gAgent.getID()))
        {
            continue;
        }

        SLObjectBrushPaletteItem entry;
        entry.mItemID = id;
        entry.mName   = item->getName();
        entry.mWeight = weight;
        mPalette.push_back(entry);
        if (!item->isFinished())
        {
            LLInventoryModelBackgroundFetch::instance().scheduleItemFetch(id, true);
            if (item->getParentUUID().notNull())
            {
                LLInventoryModelBackgroundFetch::instance().scheduleFolderFetch(item->getParentUUID(), false);
            }
        }
    }
    if (mPalette.empty())
    {
        // Inventory may still be loading right after login; retry next time the floater opens.
        mPaletteLoaded = false;
    }
}

void SLToolObjectBrush::savePaletteToSettings() const
{
    std::string serialized;
    for (size_t i = 0; i < mPalette.size(); ++i)
    {
        if (i > 0)
            serialized.push_back(',');
        serialized += mPalette[i].mItemID.asString();
        serialized.push_back(':');
        serialized += std::to_string(mPalette[i].mWeight);
    }
    gSavedPerAccountSettings.setString("SlipstreamObjectBrushPalette", serialized);
}

void SLToolObjectBrush::clearQueue()
{
    mRezQueue.clear();
    notifyFloaterChanged();
}

void SLToolObjectBrush::undoLastStroke()
{
    if (mUndoStack.empty())
        return;

    BrushStroke stroke = mUndoStack.back();
    mUndoStack.pop_back();

    // Cancel any queued items from that stroke before they rez.
    for (auto it = mRezQueue.begin(); it != mRezQueue.end();)
    {
        if (it->mStrokeId == stroke.mStrokeId)
            it = mRezQueue.erase(it);
        else
            ++it;
    }
    for (auto it = mInFlightRezzes.begin(); it != mInFlightRezzes.end();)
    {
        if (it->mStrokeId == stroke.mStrokeId)
            it = mInFlightRezzes.erase(it);
        else
            ++it;
    }

    // Group surviving objects by region and send DeRezObject (DRD_TRASH) directly
    // without touching LLSelectMgr selection.
    std::map<LLViewerRegion*, std::vector<U32>> by_region;
    for (const auto& ref : stroke.mObjects)
    {
        LLViewerObject* obj = gObjectList.findObject(ref.mObjectID);
        if (!obj || obj->isDead() || !obj->getRegion())
            continue;
        by_region[obj->getRegion()].push_back(obj->getLocalID());
    }

    const LLUUID trash_id = gInventory.findCategoryUUIDForType(LLFolderType::FT_TRASH);
    S32 sent_count = 0;
    for (const auto& kv : by_region)
    {
        LLViewerRegion* regionp = kv.first;
        const std::vector<U32>& local_ids = kv.second;
        if (!regionp || local_ids.empty())
            continue;

        const size_t max_per_pkt = 250;
        for (size_t start = 0; start < local_ids.size(); start += max_per_pkt)
        {
            const size_t end = std::min(start + max_per_pkt, local_ids.size());
            LLUUID tid;
            tid.generate();

            LLMessageSystem* msg = gMessageSystem;
            msg->newMessageFast(_PREHASH_DeRezObject);
            msg->nextBlockFast(_PREHASH_AgentData);
            msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
            msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());

            msg->nextBlockFast(_PREHASH_AgentBlock);
            msg->addUUIDFast(_PREHASH_GroupID, gAgent.getGroupID());
            msg->addU8Fast(_PREHASH_Destination, static_cast<U8>(DRD_TRASH));
            msg->addUUIDFast(_PREHASH_DestinationID, trash_id);
            msg->addUUIDFast(_PREHASH_TransactionID, tid);
            const U8 packet_one = 1;
            msg->addU8Fast(_PREHASH_PacketCount, packet_one);
            msg->addU8Fast(_PREHASH_PacketNumber, packet_one);

            for (size_t i = start; i < end; ++i)
            {
                msg->nextBlockFast(_PREHASH_ObjectData);
                msg->addU32Fast(_PREHASH_ObjectLocalID, local_ids[i]);
                ++sent_count;
            }
            msg->sendReliable(regionp->getHost());
        }
    }

    mFeedbackMsg = llformat("Undid last stroke (%d object%s derezzed).",
                            sent_count, sent_count == 1 ? "" : "s");
    notifyFloaterChanged();
}

std::string SLToolObjectBrush::getParcelStatusSummary() const
{
    LLParcel* parcel = LLViewerParcelMgr::getInstance()->getAgentParcel();
    std::string li_info = "LI:--";
    if (parcel)
    {
        const S32 max_prims = parcel->getSimWideMaxPrimCapacity();
        const S32 used_prims = parcel->getSimWidePrimCount();
        const S32 remaining = std::max(0, max_prims - used_prims);
        li_info = llformat("Free LI:%d", remaining);
    }

    const char* mode_label = isBrushActive() ? "ON" : "PAUSED";
    return llformat("%s | Q:%d | %s | Undo:%d",
                    mode_label,
                    static_cast<S32>(mRezQueue.size()),
                    li_info.c_str(),
                    static_cast<S32>(mUndoStack.size()));
}

bool SLToolObjectBrush::updateHoverRaycast(S32 x, S32 y)
{
    mHasHoverPos = false;
    mHoverOnSurface = false;
    mHoverTargetObjID.setNull();
    mHoverNormal = LLVector3::z_axis;

    if (!gViewerWindow)
        return false;

    const bool paint_on_objects = gSavedSettings.getBOOL("SlipstreamObjectBrushPaintOnObjects");
    const bool pick_transparent = gSavedSettings.getBOOL("SelectInvisibleObjects") || LLPipeline::sShowDebugAlpha;
    LLVector4a hit_agent;
    LLVector4a hit_normal;
    hit_agent.clear();
    hit_normal.clear();
    LLViewerObject* hit_obj = gViewerWindow->cursorIntersect(
        x, y, 512.f, nullptr, -1, pick_transparent, false, true, false,
        nullptr, nullptr, nullptr, &hit_agent, nullptr, &hit_normal);
    if (hit_obj && !hit_obj->isDead() && !hit_obj->isHUDAttachment() && !hit_obj->isAvatar()
        && !hit_obj->isAttachment() && hit_obj->getPCode() == LL_PCODE_VOLUME
        && std::isfinite(hit_agent[0]) && std::isfinite(hit_agent[1]) && std::isfinite(hit_agent[2]))
    {
        if (!paint_on_objects)
        {
            // Terrain-only mode: do not paint onto or punch through onto ground beneath
            // prims and meshes when hovering over an object surface.
            if (mFeedbackMsg.empty() || mFeedbackMsg.rfind("Terrain-only:", 0) == 0)
            {
                mFeedbackMsg = "Terrain-only: skipped prim / mesh surface.";
            }
            return false;
        }

        const LLVector3 agent_pos(hit_agent[0], hit_agent[1], hit_agent[2]);
        mHoverPosGlobal   = gAgent.getPosGlobalFromAgent(agent_pos);
        mHoverTargetObjID = hit_obj->getID();
        mHoverOnSurface   = true;
        LLVector3 nrm(hit_normal[0], hit_normal[1], hit_normal[2]);
        if (nrm.magVecSquared() > 0.0001f)
        {
            nrm.normVec();
            if (nrm.mV[VZ] < 0.f)
                nrm = -nrm;
            mHoverNormal = nrm;
        }
        if (mFeedbackMsg.rfind("Terrain-only:", 0) == 0)
        {
            mFeedbackMsg.clear();
        }
        mHasHoverPos = true;
        return true;
    }

    LLVector3d land_pos;
    if (gViewerWindow->mousePointOnLandGlobal(x, y, &land_pos))
    {
        if (paint_on_objects &&
            dist_vec_squared(gAgent.getPositionGlobal(), land_pos) > kMaxRezDistanceMeters * kMaxRezDistanceMeters)
        {
            // When painting on objects inside a high-altitude skybox, never snap through gaps
            // down to distant terrain kilometers below (which always fails server rez distance checks).
            return false;
        }
        if (mFeedbackMsg.rfind("Terrain-only:", 0) == 0)
        {
            mFeedbackMsg.clear();
        }
        mHoverPosGlobal = land_pos;
        mHoverNormal = LLWorld::getInstance()->resolveLandNormalGlobal(land_pos);
        if (mHoverNormal.magVecSquared() > 0.0001f)
            mHoverNormal.normVec();
        else
            mHoverNormal = LLVector3::z_axis;
        mHasHoverPos = true;
        return true;
    }

    return false;
}

bool SLToolObjectBrush::checkBuildAndParcelQuota(const LLVector3d& pos_global, std::string& out_reason) const
{
    if (rlv_handler_t::isEnabled() &&
        (gRlvHandler.hasBehaviour(RLV_BHVR_REZ) || gRlvHandler.hasBehaviour(RLV_BHVR_INTERACT)))
    {
        out_reason = "Blocked by RLVa rez restrictions.";
        return false;
    }

    if (mPalette.empty())
    {
        out_reason = "Palette is empty — drag Copyable objects from Inventory into the list.";
        return false;
    }

    if (!LLViewerParcelMgr::getInstance()->allowAgentBuild())
    {
        out_reason = "Rezzing / building is disabled on this parcel.";
        return false;
    }

    LLViewerRegion* regionp = LLWorld::getInstance()->getRegionFromPosGlobal(pos_global);
    if (!regionp)
    {
        out_reason = "Cursor is outside a loaded region.";
        return false;
    }

    const LLVector3 pos_region = regionp->getPosRegionFromGlobal(pos_global);
    if (!pos_region.isFinite() ||
        pos_region.mV[VX] < 0.05f || pos_region.mV[VX] > 255.95f ||
        pos_region.mV[VY] < 0.05f || pos_region.mV[VY] > 255.95f ||
        pos_region.mV[VZ] < 0.0f  || pos_region.mV[VZ] > 4095.5f)
    {
        out_reason = "Target position is outside region build bounds.";
        return false;
    }

    const F64 dist_sq = dist_vec_squared(gAgent.getPositionGlobal(), pos_global);
    if (dist_sq > kMaxRezDistanceMeters * kMaxRezDistanceMeters)
    {
        out_reason = llformat("Target is too far to rez (%.0f m > %.0f m max).",
                              std::sqrt(dist_sq), kMaxRezDistanceMeters);
        return false;
    }

    LLParcel* parcel = LLViewerParcelMgr::getInstance()->getAgentParcel();
    if (parcel)
    {
        const S32 reserve_li = llmax(0, gSavedSettings.getS32("SlipstreamObjectBrushReserveLI"));
        const S32 remaining = std::max(0, parcel->getSimWideMaxPrimCapacity() - parcel->getSimWidePrimCount());
        if (remaining <= reserve_li)
        {
            out_reason = llformat("Stopped by LI safety guard (%d free <= reserve %d).", remaining, reserve_li);
            return false;
        }
    }

    return true;
}

void SLToolObjectBrush::rebuildShuffleBag()
{
    mShuffleBag.clear();
    for (S32 i = 0; i < static_cast<S32>(mPalette.size()); ++i)
    {
        const S32 w = llclamp(mPalette[i].mWeight, 1, 10);
        for (S32 k = 0; k < w; ++k)
        {
            mShuffleBag.push_back(i);
        }
    }
    for (size_t i = mShuffleBag.size(); i > 1; --i)
    {
        const size_t j = static_cast<size_t>(ll_rand(static_cast<S32>(i)));
        std::swap(mShuffleBag[i - 1], mShuffleBag[j]);
    }
}

S32 SLToolObjectBrush::pickNextPaletteIndex()
{
    if (mPalette.empty())
        return -1;

    const S32 mode = gSavedSettings.getS32("SlipstreamObjectBrushOrderMode");
    if (mode == ORDER_SEQUENTIAL)
    {
        const S32 idx = mSequentialIndex % static_cast<S32>(mPalette.size());
        mSequentialIndex = (idx + 1) % static_cast<S32>(mPalette.size());
        return idx;
    }

    if (mode == ORDER_SHUFFLE)
    {
        if (mShuffleBag.empty())
        {
            rebuildShuffleBag();
        }
        if (!mShuffleBag.empty())
        {
            const S32 idx = mShuffleBag.back();
            mShuffleBag.pop_back();
            if (idx >= 0 && idx < static_cast<S32>(mPalette.size()))
                return idx;
        }
    }

    // Default: ORDER_RANDOM (Weighted)
    S32 total_weight = 0;
    for (const auto& entry : mPalette)
    {
        total_weight += llclamp(entry.mWeight, 1, 10);
    }
    if (total_weight <= 0)
        return 0;

    S32 roll = ll_rand(total_weight);
    for (S32 i = 0; i < static_cast<S32>(mPalette.size()); ++i)
    {
        roll -= llclamp(mPalette[i].mWeight, 1, 10);
        if (roll < 0)
            return i;
    }
    return static_cast<S32>(mPalette.size()) - 1;
}

void SLToolObjectBrush::recordPlacedPoint(const LLVector3d& pos_global)
{
    mRecentPlacedPoints.push_back(pos_global);
    while (mRecentPlacedPoints.size() > kMaxRecentPlacedPoints)
    {
        mRecentPlacedPoints.pop_front();
    }
}

void SLToolObjectBrush::recordPlacedObjectForStroke(U64 stroke_id, const PlacedObjectRef& ref)
{
    for (auto it = mUndoStack.rbegin(); it != mUndoStack.rend(); ++it)
    {
        if (it->mStrokeId == stroke_id)
        {
            it->mObjects.push_back(ref);
            return;
        }
    }

    BrushStroke stroke;
    stroke.mStrokeId = stroke_id;
    stroke.mObjects.push_back(ref);
    mUndoStack.push_back(stroke);
    while (mUndoStack.size() > kMaxUndoStrokes)
    {
        mUndoStack.pop_front();
    }
}

void SLToolObjectBrush::stampBrushAt(const LLVector3d& center_global,
                                     const LLUUID& target_obj_id,
                                     bool on_surface,
                                     const LLVector3& surface_normal)
{
    std::string reason;
    if (!checkBuildAndParcelQuota(center_global, reason))
    {
        mFeedbackMsg = reason;
        notifyFloaterChanged();
        return;
    }

    const F32  radius       = llclamp(gSavedSettings.getF32("SlipstreamObjectBrushRadius"), 0.5f, 30.f);
    const S32  density      = llclamp(gSavedSettings.getS32("SlipstreamObjectBrushDensity"), 1, 12);
    const F32  min_spacing  = llclamp(gSavedSettings.getF32("SlipstreamObjectBrushMinSpacing"), 0.0f, 15.f);
    const bool random_yaw   = gSavedSettings.getBOOL("SlipstreamObjectBrushRandomYaw");
    const F32  scale_pct    = llclamp(gSavedSettings.getF32("SlipstreamObjectBrushScaleJitter"), 0.f, 40.f) * 0.01f;
    const F32  sink_z       = llclamp(gSavedSettings.getF32("SlipstreamObjectBrushSinkZ"), -0.5f, 1.5f);
    const bool align_slope  = gSavedSettings.getBOOL("SlipstreamObjectBrushAlignToSlope");

    const bool allow_objects = gSavedSettings.getBOOL("SlipstreamObjectBrushPaintOnObjects");
    const bool effective_on_surface = allow_objects && on_surface;
    const F64 min_spacing_sq = static_cast<F64>(min_spacing) * static_cast<F64>(min_spacing);

    mLastStampPosGlobal = center_global;
    S32 enqueued = 0;

    for (S32 n = 0; n < density; ++n)
    {
        if (mRezQueue.size() >= kMaxRezQueueSize)
        {
            mFeedbackMsg = "Rez queue full — letting sim catch up.";
            break;
        }

        LLVector3d candidate;
        bool accepted = false;
        const S32 attempts = 16;
        for (S32 a = 0; a < attempts; ++a)
        {
            // Density == 1 on single center click places closer when radius is tiny, or uniformly in disc.
            const F32 r = radius * std::sqrt(ll_frand());
            const F32 theta = ll_frand(F_TWO_PI);
            candidate = center_global;
            candidate.mdV[VX] += static_cast<F64>(r * std::cos(theta));
            candidate.mdV[VY] += static_cast<F64>(r * std::sin(theta));

            if (min_spacing <= 0.05f)
            {
                accepted = true;
                break;
            }

            bool too_close = false;
            for (const auto& prev : mRecentPlacedPoints)
            {
                const F64 dx = candidate.mdV[VX] - prev.mdV[VX];
                const F64 dy = candidate.mdV[VY] - prev.mdV[VY];
                if (dx * dx + dy * dy < min_spacing_sq)
                {
                    too_close = true;
                    break;
                }
            }
            if (!too_close)
            {
                accepted = true;
                break;
            }
        }

        if (!accepted)
            continue;

        LLViewerRegion* pt_region = LLWorld::getInstance()->getRegionFromPosGlobal(candidate);
        if (!pt_region)
            continue;

        if (!effective_on_surface)
        {
            candidate.mdV[VZ] = static_cast<F64>(LLWorld::getInstance()->resolveLandHeightGlobal(candidate));
        }
        else
        {
            const F64 d_x = candidate.mdV[VX] - center_global.mdV[VX];
            const F64 d_y = candidate.mdV[VY] - center_global.mdV[VY];
            candidate.mdV[VZ] = center_global.mdV[VZ] +
                                computeSurfaceTangentDeltaZ(d_x, d_y, surface_normal, static_cast<F64>(radius));
        }

        candidate.mdV[VZ] = llclamp(candidate.mdV[VZ], 0.0, 4095.5);
        const LLVector3 cand_region = pt_region->getPosRegionFromGlobal(candidate);
        if (!cand_region.isFinite() ||
            cand_region.mV[VX] < 0.05f || cand_region.mV[VX] > 255.95f ||
            cand_region.mV[VY] < 0.05f || cand_region.mV[VY] > 255.95f ||
            dist_vec_squared(gAgent.getPositionGlobal(), candidate) > kMaxRezDistanceMeters * kMaxRezDistanceMeters)
        {
            continue;
        }

        const S32 palette_idx = pickNextPaletteIndex();
        if (palette_idx < 0)
            break;

        PendingRez job;
        job.mStrokeId     = mActiveStrokeId;
        job.mItemID       = mPalette[palette_idx].mItemID;
        job.mRayTargetID  = effective_on_surface ? target_obj_id : LLUUID::null;
        job.mPosGlobal    = candidate;
        job.mYawRadians   = random_yaw ? ll_frand(F_TWO_PI) : 0.f;
        job.mApplyYaw     = random_yaw;
        job.mScaleFactor  = (scale_pct > 0.001f)
            ? llclamp(1.0f + ll_frand(scale_pct * 2.f) - scale_pct, 0.25f, 3.0f)
            : 1.0f;
        job.mSinkZ        = sink_z;
        job.mApplySlope   = align_slope;
        job.mOnSurface    = effective_on_surface;
        job.mAllowObjects = allow_objects;
        if (align_slope)
        {
            LLVector3 nrm = effective_on_surface
                ? surface_normal
                : LLWorld::getInstance()->resolveLandNormalGlobal(candidate);
            if (nrm.magVecSquared() > 0.0001f)
                nrm.normVec();
            else
                nrm = LLVector3::z_axis;
            job.mTargetNormal = nrm;
        }

        mRezQueue.push_back(job);
        recordPlacedPoint(candidate);
        ++enqueued;
    }

    if (enqueued > 0 && mFeedbackMsg.find("Refused") == std::string::npos)
    {
        mFeedbackMsg.clear();
    }
    notifyFloaterChanged();
}

void SLToolObjectBrush::processNextQueuedRez()
{
    // Prune expired in-flight records.
    const F64 now = LLTimer::getElapsedSeconds();
    while (!mInFlightRezzes.empty() && now > mInFlightRezzes.front().mExpireTime)
    {
        mInFlightRezzes.pop_front();
    }

    if (mRezQueue.empty())
        return;

    if (mRezPaceTimer.getElapsedTimeF32() < kMinRezIntervalSec)
        return;

    PendingRez& front_job = mRezQueue.front();

    std::string reason;
    if (!checkBuildAndParcelQuota(front_job.mPosGlobal, reason))
    {
        mFeedbackMsg = reason;
        mRezQueue.clear();
        notifyFloaterChanged();
        return;
    }

    LLViewerInventoryItem* item = gInventory.getItem(front_job.mItemID);
    if (!item)
    {
        LL_WARNS("ObjectBrush") << "Skipping missing inventory item " << front_job.mItemID << LL_ENDL;
        mFeedbackMsg = "Skipped missing palette item — try re-adding it from Inventory.";
        mRezQueue.pop_front();
        notifyFloaterChanged();
        return;
    }

    if (!item->isFinished())
    {
        // Saved palette items restored from local disk cache after relog have isFinished()==false
        // until fetched from the server. Request the fetch and keep the job queued briefly
        // instead of silently dropping it.
        if (front_job.mFetchWaitStart <= 0.0)
        {
            front_job.mFetchWaitStart = now;
            LLInventoryModelBackgroundFetch::instance().scheduleItemFetch(item->getUUID(), true);
            if (item->getParentUUID().notNull())
            {
                LLInventoryModelBackgroundFetch::instance().scheduleFolderFetch(item->getParentUUID(), false);
            }
            LL_INFOS("ObjectBrush") << "Fetching cached inventory item '" << item->getName()
                                    << "' (" << item->getUUID() << ") before rezzing" << LL_ENDL;
            mFeedbackMsg = "Fetching '" + item->getName() + "' from inventory server...";
            notifyFloaterChanged();
        }
        if ((now - front_job.mFetchWaitStart) < 8.0)
        {
            return;
        }
        LL_WARNS("ObjectBrush") << "Timed out waiting for inventory fetch of '" << item->getName()
                                << "' (" << item->getUUID() << ")" << LL_ENDL;
        mFeedbackMsg = "Timed out fetching '" + item->getName() + "' — open its folder in Inventory once.";
        mRezQueue.pop_front();
        notifyFloaterChanged();
        return;
    }

    PendingRez job = front_job;
    mRezQueue.pop_front();
    if (mFeedbackMsg.rfind("Fetching '", 0) == 0)
    {
        mFeedbackMsg.clear();
    }

    // Never allow a no-copy item to rez via brush even if modified externally.
    if (!item->getPermissions().allowCopyBy(gAgent.getID()))
    {
        mFeedbackMsg = "Skipped no-copy item '" + item->getName() + "'.";
        notifyFloaterChanged();
        return;
    }

    LLViewerRegion* regionp = LLWorld::getInstance()->getRegionFromPosGlobal(job.mPosGlobal);
    if (!regionp)
        return;

    LLVector3 pos_region = regionp->getPosRegionFromGlobal(job.mPosGlobal);
    pos_region.mV[VX] = llclamp(pos_region.mV[VX], 0.1f, 255.9f);
    pos_region.mV[VY] = llclamp(pos_region.mV[VY], 0.1f, 255.9f);
    pos_region.mV[VZ] = llclamp(pos_region.mV[VZ], 0.0f, 4095.5f);

    // Zero-length ray (RayStart == RayEnd == pos_region) with BypassRaycast=1 matches
    // LibreMetaverse::RequestRezFromInventory and slchatcommand rezplat so the Second Life
    // simulator places the object directly at pos_region without running a terrain/Havok
    // raycast that fails inside high-altitude skyboxes ("failed to calculate rez position").
    const LLVector3 ray_start = pos_region;
    const LLVector3 ray_end   = pos_region;

    const LLUUID trash_id = gInventory.findCategoryUUIDForType(LLFolderType::FT_TRASH);
    const bool is_in_trash = gInventory.isObjectDescendentOf(item->getUUID(), trash_id);
    const LLUUID library_root = gInventory.getLibraryRootFolderID();
    const bool is_in_library = library_root.notNull() && gInventory.isObjectDescendentOf(item->getUUID(), library_root);

    const LLVector3 agent_region = gAgent.getPositionAgent();
    LL_INFOS("ObjectBrush")
        << "RezObject item='" << item->getName()
        << "' on_surface=" << (job.mOnSurface ? 1 : 0)
        << " target=" << job.mRayTargetID
        << " pos=(" << pos_region.mV[VX] << "," << pos_region.mV[VY] << "," << pos_region.mV[VZ] << ")"
        << " agent=(" << agent_region.mV[VX] << "," << agent_region.mV[VY] << "," << agent_region.mV[VZ] << ")"
        << " dist=" << dist_vec(gAgent.getPositionGlobal(), job.mPosGlobal)
        << " bypass=1 ray_eq=1"
        << LL_ENDL;

    LLMessageSystem* msg = gMessageSystem;
    msg->newMessageFast(_PREHASH_RezObject);
    msg->nextBlockFast(_PREHASH_AgentData);
    msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
    msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
    msg->addUUIDFast(_PREHASH_GroupID, gAgent.getGroupForRezzing());

    msg->nextBlock("RezData");
    msg->addUUIDFast(_PREHASH_FromTaskID, LLUUID::null);
    msg->addU8Fast(_PREHASH_BypassRaycast, static_cast<U8>(1));
    msg->addVector3Fast(_PREHASH_RayStart, ray_start);
    msg->addVector3Fast(_PREHASH_RayEnd, ray_end);
    msg->addUUIDFast(_PREHASH_RayTargetID, LLUUID::null);
    msg->addBOOLFast(_PREHASH_RayEndIsIntersection, false);
    msg->addBOOLFast(_PREHASH_RezSelected, false);
    msg->addBOOLFast(_PREHASH_RemoveItem, false);

    pack_permissions_slam(msg, item->getFlags(), item->getPermissions());

    const LLUUID folder_id = item->getParentUUID();
    if (is_in_library || is_in_trash)
    {
        item->setParent(LLUUID::null);
    }
    msg->nextBlockFast(_PREHASH_InventoryData);
    item->packMessage(msg);
    msg->sendReliable(regionp->getHost());
    item->setParent(folder_id);

    InFlightRez tracked;
    tracked.mStrokeId     = job.mStrokeId;
    tracked.mRegionHandle = regionp->getHandle();
    tracked.mPosGlobal    = job.mPosGlobal;
    tracked.mYawRadians   = job.mYawRadians;
    tracked.mScaleFactor  = job.mScaleFactor;
    tracked.mSinkZ        = job.mSinkZ;
    tracked.mApplyYaw     = job.mApplyYaw;
    tracked.mApplySlope   = job.mApplySlope;
    tracked.mTargetNormal = job.mTargetNormal;
    tracked.mExpireTime   = now + kInFlightExpireSec;
    mInFlightRezzes.push_back(tracked);

    if (mSoundThrottleTimer.getElapsedTimeF32() > 0.25f)
    {
        make_ui_sound("UISndObjectRezIn");
        mSoundThrottleTimer.reset();
    }

    add(LLStatViewer::OBJECT_REZ, 1);
    mRezPaceTimer.reset();
    notifyFloaterChanged();
}

void SLToolObjectBrush::onIdle(void* user_data)
{
    SLToolObjectBrush* self = reinterpret_cast<SLToolObjectBrush*>(user_data);
    if (self)
    {
        self->processNextQueuedRez();
    }
}

void SLToolObjectBrush::onObjectCreated(LLViewerObject* objectp)
{
    if (mInFlightRezzes.empty() || !objectp || objectp->isDead() ||
        !objectp->isRoot() || objectp->isAvatar() || objectp->isAttachment())
    {
        return;
    }

    // Verify we own this newly rezzed object when permission owner is already populated.
    LLViewerRegion* regionp = objectp->getRegion();
    if (!regionp)
        return;

    const LLVector3d obj_global = objectp->getPositionGlobal();
    const U64 obj_region_handle = regionp->getHandle();
    const F64 now = LLTimer::getElapsedSeconds();

    auto best_it = mInFlightRezzes.end();
    F64 best_dist_sq = 1e18;
    for (auto it = mInFlightRezzes.begin(); it != mInFlightRezzes.end(); ++it)
    {
        if (it->mExpireTime < now || it->mRegionHandle != obj_region_handle)
            continue;
        const F64 dx = obj_global.mdV[VX] - it->mPosGlobal.mdV[VX];
        const F64 dy = obj_global.mdV[VY] - it->mPosGlobal.mdV[VY];
        const F64 dz = std::abs(obj_global.mdV[VZ] - it->mPosGlobal.mdV[VZ]);
        const F64 horiz_sq = dx * dx + dy * dy;
        if (horiz_sq < 2.25 && dz < 20.0 && horiz_sq < best_dist_sq)
        {
            best_dist_sq = horiz_sq;
            best_it = it;
        }
    }

    if (best_it == mInFlightRezzes.end())
        return;

    const InFlightRez spec = *best_it;
    mInFlightRezzes.erase(best_it);

    LL_INFOS("ObjectBrush")
        << "Created obj=" << objectp->getID()
        << " created_z=" << obj_global.mdV[VZ]
        << " requested_z=" << spec.mPosGlobal.mdV[VZ]
        << " dz=" << (obj_global.mdV[VZ] - spec.mPosGlobal.mdV[VZ])
        << LL_ENDL;

    PlacedObjectRef ref;
    ref.mObjectID     = objectp->getID();
    ref.mLocalID      = objectp->getLocalID();
    ref.mRegionHandle = obj_region_handle;
    recordPlacedObjectForStroke(spec.mStrokeId, ref);

    applyTransformToCreatedObject(objectp, spec);
}

void SLToolObjectBrush::applyTransformToCreatedObject(LLViewerObject* objectp, const InFlightRez& spec)
{
    if (!objectp || objectp->isDead() || !objectp->getRegion())
        return;

    U32 flags = 0;
    LLVector3 new_pos = objectp->getPosition();
    LLQuaternion new_rot = objectp->getRotation();
    LLVector3 new_scale = objectp->getScale();

    if (std::abs(spec.mSinkZ) > 0.001f)
    {
        new_pos.mV[VZ] -= spec.mSinkZ;
        flags |= UPD_POSITION;
        objectp->setPositionRegion(new_pos);
    }

    if (spec.mApplyYaw || spec.mApplySlope)
    {
        LLQuaternion q_total = new_rot;
        if (spec.mApplyYaw)
        {
            LLQuaternion yaw_q;
            yaw_q.setAngleAxis(spec.mYawRadians, LLVector3::z_axis);
            q_total = q_total * yaw_q;
        }
        if (spec.mApplySlope)
        {
            LLQuaternion slope_q;
            slope_q.shortestArc(LLVector3::z_axis, spec.mTargetNormal);
            q_total = q_total * slope_q;
        }
        new_rot = q_total;
        flags |= UPD_ROTATION;
        objectp->setRotation(new_rot);
    }

    if (std::abs(spec.mScaleFactor - 1.0f) > 0.005f)
    {
        new_scale.mV[VX] = llclamp(new_scale.mV[VX] * spec.mScaleFactor, 0.01f, 64.f);
        new_scale.mV[VY] = llclamp(new_scale.mV[VY] * spec.mScaleFactor, 0.01f, 64.f);
        new_scale.mV[VZ] = llclamp(new_scale.mV[VZ] * spec.mScaleFactor, 0.01f, 64.f);
        flags |= UPD_SCALE;
        objectp->setScale(new_scale);
    }

    if (flags == 0)
        return;

    U32 send_flags = flags | UPD_LINKED_SETS;
    U8 data[64];
    S32 offset = 0;
    if (send_flags & UPD_POSITION)
    {
        htolememcpy(&data[offset], &(new_pos.mV), MVT_LLVector3, 12);
        offset += 12;
    }
    if (send_flags & UPD_ROTATION)
    {
        LLVector3 vec = new_rot.packToVector3();
        htolememcpy(&data[offset], &(vec.mV), MVT_LLQuaternion, 12);
        offset += 12;
    }
    if (send_flags & UPD_SCALE)
    {
        htolememcpy(&data[offset], &(new_scale.mV), MVT_LLVector3, 12);
        offset += 12;
    }

    LLMessageSystem* msg = gMessageSystem;
    msg->newMessageFast(_PREHASH_MultipleObjectUpdate);
    msg->nextBlockFast(_PREHASH_AgentData);
    msg->addUUIDFast(_PREHASH_AgentID, gAgent.getID());
    msg->addUUIDFast(_PREHASH_SessionID, gAgent.getSessionID());
    msg->nextBlockFast(_PREHASH_ObjectData);
    msg->addU32Fast(_PREHASH_ObjectLocalID, objectp->getLocalID());
    msg->addU8Fast(_PREHASH_Type, static_cast<U8>(send_flags));
    msg->addBinaryDataFast(_PREHASH_Data, data, offset);
    msg->sendReliable(objectp->getRegion()->getHost());
}

bool SLToolObjectBrush::handleMouseDown(S32 x, S32 y, MASK mask)
{
    if (mask & MASK_ALT)
        return false;

    mActiveStrokeId = ++mNextStrokeId;
    mIsDragging = true;
    setMouseCapture(true);

    if (updateHoverRaycast(x, y))
    {
        stampBrushAt(mHoverPosGlobal, mHoverTargetObjID, mHoverOnSurface, mHoverNormal);
    }
    return true;
}

bool SLToolObjectBrush::handleMouseUp(S32 x, S32 y, MASK mask)
{
    const bool was_dragging = mIsDragging || hasMouseCapture();
    mIsDragging = false;
    if (hasMouseCapture())
    {
        setMouseCapture(false);
    }
    return was_dragging;
}

bool SLToolObjectBrush::handleHover(S32 x, S32 y, MASK mask)
{
    const bool hit = updateHoverRaycast(x, y);

    if (mIsDragging && hasMouseCapture() && hit)
    {
        const F32 radius = llclamp(gSavedSettings.getF32("SlipstreamObjectBrushRadius"), 0.5f, 30.f);
        const F32 spacing = llclamp(gSavedSettings.getF32("SlipstreamObjectBrushMinSpacing"), 0.25f, 15.f);
        const F32 step = llclamp(llmax(spacing, radius * 0.45f), 0.5f, 12.f);

        const F64 dx = mHoverPosGlobal.mdV[VX] - mLastStampPosGlobal.mdV[VX];
        const F64 dy = mHoverPosGlobal.mdV[VY] - mLastStampPosGlobal.mdV[VY];
        if (dx * dx + dy * dy >= static_cast<F64>(step) * static_cast<F64>(step))
        {
            stampBrushAt(mHoverPosGlobal, mHoverTargetObjID, mHoverOnSurface, mHoverNormal);
        }
    }

    if (gViewerWindow)
    {
        gViewerWindow->setCursor(hit ? UI_CURSOR_TOOLCREATE : UI_CURSOR_NO);
    }
    return true;
}

bool SLToolObjectBrush::handleScrollWheel(S32 x, S32 y, S32 clicks)
{
    if (gKeyboard && (gKeyboard->currentMask(true) & MASK_SHIFT))
    {
        const F32 cur = gSavedSettings.getF32("SlipstreamObjectBrushRadius");
        const F32 next = llclamp(cur + static_cast<F32>(clicks) * 0.5f, 0.5f, 30.f);
        gSavedSettings.setF32("SlipstreamObjectBrushRadius", next);
        notifyFloaterChanged();
        return true;
    }
    return false;
}

bool SLToolObjectBrush::handleKey(KEY key, MASK mask)
{
    if (key == KEY_ESCAPE)
    {
        deactivateBrush();
        return true;
    }
    if (key == '[')
    {
        const F32 cur = gSavedSettings.getF32("SlipstreamObjectBrushRadius");
        gSavedSettings.setF32("SlipstreamObjectBrushRadius", llclamp(cur - 1.f, 0.5f, 30.f));
        notifyFloaterChanged();
        return true;
    }
    if (key == ']')
    {
        const F32 cur = gSavedSettings.getF32("SlipstreamObjectBrushRadius");
        gSavedSettings.setF32("SlipstreamObjectBrushRadius", llclamp(cur + 1.f, 0.5f, 30.f));
        notifyFloaterChanged();
        return true;
    }
    if ((key == 'z' || key == 'Z') && (mask & MASK_CONTROL))
    {
        undoLastStroke();
        return true;
    }
    return false;
}

void SLToolObjectBrush::render()
{
    if (!mHasHoverPos || !isBrushActive())
        return;

    const F32 radius = llclamp(gSavedSettings.getF32("SlipstreamObjectBrushRadius"), 0.5f, 30.f);
    const F32 min_spacing = llclamp(gSavedSettings.getF32("SlipstreamObjectBrushMinSpacing"), 0.f, 15.f);

    std::string reason;
    const bool ok = checkBuildAndParcelQuota(mHoverPosGlobal, reason);
    LLColor4 ring_color;
    if (mPalette.empty())
        ring_color = LLColor4(0.96f, 0.65f, 0.12f, 0.92f);
    else if (!ok)
        ring_color = LLColor4(0.95f, 0.25f, 0.25f, 0.92f);
    else
        ring_color = LLColor4(0.22f, 0.86f, 0.96f, 0.94f);

    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    LLRender::DepthScope depth_scope(true, false);
    gGL.pushMatrix();

    std::vector<LLVector3> outer_pts(kRingSegments);
    for (S32 i = 0; i < kRingSegments; ++i)
    {
        const F32 ang = (static_cast<F32>(i) / static_cast<F32>(kRingSegments)) * F_TWO_PI;
        const F64 off_x = static_cast<F64>(radius * std::cos(ang));
        const F64 off_y = static_cast<F64>(radius * std::sin(ang));
        LLVector3d pg = mHoverPosGlobal;
        pg.mdV[VX] += off_x;
        pg.mdV[VY] += off_y;
        if (!mHoverOnSurface)
        {
            pg.mdV[VZ] = static_cast<F64>(LLWorld::getInstance()->resolveLandHeightGlobal(pg));
        }
        else
        {
            pg.mdV[VZ] += computeSurfaceTangentDeltaZ(off_x, off_y, mHoverNormal, static_cast<F64>(radius));
        }
        outer_pts[i] = gAgent.getPosAgentFromGlobal(pg);
    }

    gGL.color4fv(ring_color.mV);
    gGL.begin(LLRender::LINES);
    for (S32 i = 0; i < kRingSegments; ++i)
    {
        const LLVector3& a = outer_pts[i];
        const LLVector3& b = outer_pts[(i + 1) % kRingSegments];
        // Lower terrain-hugging ring (+0.10m)
        gGL.vertex3f(a.mV[VX], a.mV[VY], a.mV[VZ] + 0.10f);
        gGL.vertex3f(b.mV[VX], b.mV[VY], b.mV[VZ] + 0.10f);
        // Subtle upper halo ring (+0.26m)
        gGL.vertex3f(a.mV[VX], a.mV[VY], a.mV[VZ] + 0.26f);
        gGL.vertex3f(b.mV[VX], b.mV[VY], b.mV[VZ] + 0.26f);
        if (i % 8 == 0)
        {
            gGL.vertex3f(a.mV[VX], a.mV[VY], a.mV[VZ] + 0.10f);
            gGL.vertex3f(a.mV[VX], a.mV[VY], a.mV[VZ] + 0.28f);
        }
    }

    // Center crosshair
    const LLVector3 center_agent = gAgent.getPosAgentFromGlobal(mHoverPosGlobal);
    const F32 ch = llmin(0.45f, radius * 0.25f);
    gGL.vertex3f(center_agent.mV[VX] - ch, center_agent.mV[VY], center_agent.mV[VZ] + 0.14f);
    gGL.vertex3f(center_agent.mV[VX] + ch, center_agent.mV[VY], center_agent.mV[VZ] + 0.14f);
    gGL.vertex3f(center_agent.mV[VX], center_agent.mV[VY] - ch, center_agent.mV[VZ] + 0.14f);
    gGL.vertex3f(center_agent.mV[VX], center_agent.mV[VY] + ch, center_agent.mV[VZ] + 0.14f);
    gGL.end();

    // Inner minimum spacing guide ring
    if (min_spacing > 0.2f && min_spacing < radius * 0.92f)
    {
        gGL.color4f(ring_color.mV[0], ring_color.mV[1], ring_color.mV[2], 0.45f);
        gGL.begin(LLRender::LINES);
        for (S32 i = 0; i < 32; ++i)
        {
            const F32 a0 = (static_cast<F32>(i) / 32.f) * F_TWO_PI;
            const F32 a1 = (static_cast<F32>(i + 1) / 32.f) * F_TWO_PI;
            const F64 off0_x = static_cast<F64>(min_spacing * std::cos(a0));
            const F64 off0_y = static_cast<F64>(min_spacing * std::sin(a0));
            const F64 off1_x = static_cast<F64>(min_spacing * std::cos(a1));
            const F64 off1_y = static_cast<F64>(min_spacing * std::sin(a1));
            LLVector3d p0 = mHoverPosGlobal;
            LLVector3d p1 = mHoverPosGlobal;
            p0.mdV[VX] += off0_x;
            p0.mdV[VY] += off0_y;
            p1.mdV[VX] += off1_x;
            p1.mdV[VY] += off1_y;
            if (!mHoverOnSurface)
            {
                p0.mdV[VZ] = static_cast<F64>(LLWorld::getInstance()->resolveLandHeightGlobal(p0));
                p1.mdV[VZ] = static_cast<F64>(LLWorld::getInstance()->resolveLandHeightGlobal(p1));
            }
            else
            {
                p0.mdV[VZ] += computeSurfaceTangentDeltaZ(off0_x, off0_y, mHoverNormal, static_cast<F64>(min_spacing));
                p1.mdV[VZ] += computeSurfaceTangentDeltaZ(off1_x, off1_y, mHoverNormal, static_cast<F64>(min_spacing));
            }
            const LLVector3 ap0 = gAgent.getPosAgentFromGlobal(p0);
            const LLVector3 ap1 = gAgent.getPosAgentFromGlobal(p1);
            gGL.vertex3f(ap0.mV[VX], ap0.mV[VY], ap0.mV[VZ] + 0.10f);
            gGL.vertex3f(ap1.mV[VX], ap1.mV[VY], ap1.mV[VZ] + 0.10f);
        }
        gGL.end();
    }

    // Small vertical markers for queued placements still waiting to rez
    if (!mRezQueue.empty())
    {
        gGL.color4f(0.18f, 0.92f, 0.56f, 0.85f);
        gGL.begin(LLRender::LINES);
        for (const auto& q : mRezQueue)
        {
            const LLVector3 qp = gAgent.getPosAgentFromGlobal(q.mPosGlobal);
            gGL.vertex3f(qp.mV[VX], qp.mV[VY], qp.mV[VZ]);
            gGL.vertex3f(qp.mV[VX], qp.mV[VY], qp.mV[VZ] + 0.85f);
        }
        gGL.end();
    }

    gGL.popMatrix();
}

void SLToolObjectBrush::notifyFloaterChanged()
{
    SLFloaterObjectBrush* floater = LLFloaterReg::findTypedInstance<SLFloaterObjectBrush>("object_brush");
    if (floater && floater->getVisible())
    {
        floater->refreshUI();
    }
}

// ============================================================================
// SLFloaterObjectBrush
// ============================================================================

SLFloaterObjectBrush::SLFloaterObjectBrush(const LLSD& key)
    : LLFloater(key)
{
    mUiRefreshTimer.reset();
}

bool SLFloaterObjectBrush::postBuild()
{
    mToggleBtn           = findChild<LLButton>("brush_toggle_btn");
    mStatusText          = findChild<LLTextBox>("brush_status_text");
    mFeedbackText        = findChild<LLTextBox>("palette_feedback_text");
    mPaletteList         = findChild<LLScrollListCtrl>("palette_list");
    mWeightUpBtn         = findChild<LLButton>("weight_up_btn");
    mWeightDownBtn       = findChild<LLButton>("weight_down_btn");
    mRemoveBtn           = findChild<LLButton>("remove_item_btn");
    mClearPaletteBtn     = findChild<LLButton>("clear_palette_btn");
    mRadiusSlider        = findChild<LLSliderCtrl>("radius_slider");
    mDensitySlider       = findChild<LLSliderCtrl>("density_slider");
    mSpacingSlider       = findChild<LLSliderCtrl>("spacing_slider");
    mOrderCombo          = findChild<LLComboBox>("order_combo");
    mRandomYawCheck      = findChild<LLCheckBoxCtrl>("random_yaw_cb");
    mScaleJitterSlider   = findChild<LLSliderCtrl>("scale_jitter_slider");
    mSinkZSlider         = findChild<LLSliderCtrl>("sink_z_slider");
    mPaintOnObjectsCheck = findChild<LLCheckBoxCtrl>("paint_on_objects_cb");
    mAlignSlopeCheck     = findChild<LLCheckBoxCtrl>("align_slope_cb");
    mReserveLISpinner    = findChild<LLSpinCtrl>("reserve_li_spinner");
    mUndoBtn             = findChild<LLButton>("undo_stroke_btn");
    mStopQueueBtn        = findChild<LLButton>("stop_queue_btn");

    if (mToggleBtn)
        mToggleBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onToggleBrushMode(); });
    if (mWeightUpBtn)
        mWeightUpBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWeightUp(); });
    if (mWeightDownBtn)
        mWeightDownBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onWeightDown(); });
    if (mRemoveBtn)
        mRemoveBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onRemoveSelected(); });
    if (mClearPaletteBtn)
        mClearPaletteBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClearPalette(); });
    if (mUndoBtn)
        mUndoBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onUndoStroke(); });
    if (mStopQueueBtn)
        mStopQueueBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onStopQueue(); });

    if (mPaletteList)
        mPaletteList->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSettingChanged(); });
    if (mOrderCombo)
        mOrderCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSettingChanged(); });

    return true;
}

void SLFloaterObjectBrush::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
    SLToolObjectBrush::getInstance()->activateBrush();
    refreshUI();
}

void SLFloaterObjectBrush::onClose(bool app_quitting)
{
    if (!app_quitting && SLToolObjectBrush::instanceExists())
    {
        SLToolObjectBrush::getInstance()->clearQueue();
        SLToolObjectBrush::getInstance()->deactivateBrush();
    }
    LLFloater::onClose(app_quitting);
}

void SLFloaterObjectBrush::draw()
{
    if (mUiRefreshTimer.getElapsedTimeF32() > 0.25f)
    {
        mUiRefreshTimer.reset();
        SLToolObjectBrush* tool = SLToolObjectBrush::getInstance();
        if (tool)
        {
            const bool active = tool->isBrushActive();
            if (mToggleBtn)
            {
                mToggleBtn->setToggleState(active);
                mToggleBtn->setLabel(active ? "Brush Mode: ON" : "Brush Mode: OFF");
            }
            if (mStatusText)
            {
                mStatusText->setText(tool->getParcelStatusSummary());
            }
            if (mFeedbackText)
            {
                std::string fb = tool->getFeedbackMessage();
                if (fb.empty())
                {
                    fb = tool->getPaletteCount() == 0
                        ? "Drag & drop copyable Objects or Folders here."
                        : llformat("%d item%s loaded in brush palette.",
                                   tool->getPaletteCount(), tool->getPaletteCount() == 1 ? "" : "s");
                }
                mFeedbackText->setText(fb);
            }
            if (mUndoBtn)
            {
                mUndoBtn->setEnabled(tool->canUndoStroke());
            }
            if (mStopQueueBtn)
            {
                mStopQueueBtn->setEnabled(tool->getPendingQueueCount() > 0);
            }
        }
    }
    LLFloater::draw();
}

bool SLFloaterObjectBrush::handleDragAndDrop(S32 x, S32 y, MASK mask, bool drop,
                                             EDragAndDropType cargo_type,
                                             void* cargo_data,
                                             EAcceptance* accept,
                                             std::string& tooltip_msg)
{
    SLToolObjectBrush* tool = SLToolObjectBrush::getInstance();

    if (cargo_type == DAD_OBJECT)
    {
        LLInventoryItem* item = static_cast<LLInventoryItem*>(cargo_data);
        if (!item)
        {
            *accept = ACCEPT_NO;
            return true;
        }

        if (drop)
        {
            std::string feedback;
            tool->addInventoryItem(item->getUUID(), feedback);
            tool->setFeedbackMessage(feedback);
            refreshUI();
        }
        else
        {
            *accept = ACCEPT_YES_MULTI;
            tooltip_msg = "Drop copyable objects here to add them to your Brush Palette.";
        }
        return true;
    }

    if (cargo_type == DAD_CATEGORY)
    {
        LLInventoryCategory* cat = static_cast<LLInventoryCategory*>(cargo_data);
        if (!cat)
        {
            *accept = ACCEPT_NO;
            return true;
        }

        if (drop)
        {
            S32 added = 0;
            S32 skipped = 0;
            tool->addInventoryCategory(cat->getUUID(), added, skipped);
            std::string fb = llformat("Folder '%s': added %d object%s",
                                      cat->getName().c_str(), added, added == 1 ? "" : "s");
            if (skipped > 0)
            {
                fb += llformat(" (skipped %d no-copy)", skipped);
            }
            tool->setFeedbackMessage(fb + ".");
            refreshUI();
        }
        else
        {
            *accept = ACCEPT_YES_SINGLE;
            tooltip_msg = "Drop an inventory folder to load all copyable objects inside it.";
        }
        return true;
    }

    *accept = ACCEPT_NO;
    tooltip_msg = "Only inventory Objects or Folders can be added to Object Brush Mode.";
    return true;
}

S32 SLFloaterObjectBrush::getSelectedPaletteIndex() const
{
    if (!mPaletteList)
        return -1;
    LLScrollListItem* item = mPaletteList->getFirstSelected();
    if (!item)
        return -1;
    return item->getValue().asInteger();
}

void SLFloaterObjectBrush::refreshUI()
{
    SLToolObjectBrush* tool = SLToolObjectBrush::getInstance();
    if (!tool)
        return;

    const bool active = tool->isBrushActive();
    if (mToggleBtn)
    {
        mToggleBtn->setToggleState(active);
        mToggleBtn->setLabel(active ? "Brush Mode: ON" : "Brush Mode: OFF");
    }

    if (mStatusText)
    {
        mStatusText->setText(tool->getParcelStatusSummary());
    }

    if (mFeedbackText)
    {
        std::string fb = tool->getFeedbackMessage();
        if (fb.empty())
        {
            fb = tool->getPaletteCount() == 0
                ? "Drag & drop copyable Objects or Folders here."
                : llformat("%d item%s loaded in brush palette.",
                           tool->getPaletteCount(), tool->getPaletteCount() == 1 ? "" : "s");
        }
        mFeedbackText->setText(fb);
    }

    if (mPaletteList)
    {
        const S32 prev_sel = getSelectedPaletteIndex();
        const S32 scroll_pos = mPaletteList->getScrollPos();
        mPaletteList->deleteAllItems();

        const auto& palette = tool->getPalette();
        for (S32 i = 0; i < static_cast<S32>(palette.size()); ++i)
        {
            LLSD row;
            row["value"] = i;
            row["columns"][0]["column"] = "name";
            row["columns"][0]["value"]  = palette[i].mName;
            row["columns"][1]["column"] = "weight";
            row["columns"][1]["value"]  = llformat("%dx", palette[i].mWeight);
            mPaletteList->addElement(row);
        }

        mPaletteList->setScrollPos(scroll_pos);
        if (prev_sel >= 0 && prev_sel < static_cast<S32>(palette.size()))
        {
            mPaletteList->selectByValue(LLSD(prev_sel));
        }
    }

    const bool has_sel = getSelectedPaletteIndex() >= 0;
    if (mWeightUpBtn)     mWeightUpBtn->setEnabled(has_sel);
    if (mWeightDownBtn)   mWeightDownBtn->setEnabled(has_sel);
    if (mRemoveBtn)       mRemoveBtn->setEnabled(has_sel);
    if (mClearPaletteBtn) mClearPaletteBtn->setEnabled(tool->getPaletteCount() > 0);
    if (mUndoBtn)         mUndoBtn->setEnabled(tool->canUndoStroke());
    if (mStopQueueBtn)    mStopQueueBtn->setEnabled(tool->getPendingQueueCount() > 0);
}

void SLFloaterObjectBrush::onToggleBrushMode()
{
    SLToolObjectBrush* tool = SLToolObjectBrush::getInstance();
    if (!tool)
        return;

    if (tool->isBrushActive())
        tool->deactivateBrush();
    else
        tool->activateBrush();

    refreshUI();
}

void SLFloaterObjectBrush::onWeightUp()
{
    const S32 idx = getSelectedPaletteIndex();
    SLToolObjectBrush::getInstance()->adjustWeight(idx, +1);
    refreshUI();
}

void SLFloaterObjectBrush::onWeightDown()
{
    const S32 idx = getSelectedPaletteIndex();
    SLToolObjectBrush::getInstance()->adjustWeight(idx, -1);
    refreshUI();
}

void SLFloaterObjectBrush::onRemoveSelected()
{
    const S32 idx = getSelectedPaletteIndex();
    SLToolObjectBrush::getInstance()->removePaletteIndex(idx);
    refreshUI();
}

void SLFloaterObjectBrush::onClearPalette()
{
    SLToolObjectBrush::getInstance()->clearPalette();
    SLToolObjectBrush::getInstance()->setFeedbackMessage("Cleared brush palette.");
    refreshUI();
}

void SLFloaterObjectBrush::onUndoStroke()
{
    SLToolObjectBrush::getInstance()->undoLastStroke();
    refreshUI();
}

void SLFloaterObjectBrush::onStopQueue()
{
    SLToolObjectBrush::getInstance()->clearQueue();
    SLToolObjectBrush::getInstance()->setFeedbackMessage("Cleared pending placement queue.");
    refreshUI();
}

void SLFloaterObjectBrush::onSettingChanged()
{
    refreshUI();
}
