/**
 * @file slobjectbrush.h
 * @brief Native Object / Foliage Brush tool and palette floater (Dog Edition).
 */

#ifndef SL_OBJECT_BRUSH_H
#define SL_OBJECT_BRUSH_H

#include "llfloater.h"
#include "lltool.h"
#include "llsingleton.h"
#include "lltimer.h"
#include "lluuid.h"
#include "v3dmath.h"
#include "v3math.h"

#include <deque>
#include <string>
#include <vector>

class LLButton;
class LLCheckBoxCtrl;
class LLComboBox;
class LLScrollListCtrl;
class LLSliderCtrl;
class LLSpinCtrl;
class LLTextBox;
class LLViewerObject;

struct SLObjectBrushPaletteItem
{
    LLUUID      mItemID;
    std::string mName;
    S32         mWeight = 1;
};

class SLToolObjectBrush final : public LLTool, public LLSingleton<SLToolObjectBrush>
{
    LLSINGLETON(SLToolObjectBrush);
    ~SLToolObjectBrush() override;

public:
    enum EOrderMode : S32
    {
        ORDER_RANDOM     = 0,
        ORDER_SHUFFLE    = 1,
        ORDER_SEQUENTIAL = 2
    };

    void activateBrush();
    void deactivateBrush();
    bool isBrushActive() const;

    // Palette management (strictly copy-permitted AT_OBJECT items only).
    bool addInventoryItem(const LLUUID& item_id, std::string& out_feedback);
    void addInventoryCategory(const LLUUID& cat_id, S32& out_added, S32& out_skipped_nocopy);
    void removePaletteIndex(S32 idx);
    void adjustWeight(S32 idx, S32 delta);
    void clearPalette();
    void loadPaletteFromSettings();
    void savePaletteToSettings() const;

    const std::vector<SLObjectBrushPaletteItem>& getPalette() const { return mPalette; }
    S32 getPaletteCount() const { return static_cast<S32>(mPalette.size()); }

    // Placement queue / strokes / status
    void clearQueue();
    S32  getPendingQueueCount() const { return static_cast<S32>(mRezQueue.size()); }
    S32  getUndoStrokeCount() const { return static_cast<S32>(mUndoStack.size()); }
    bool canUndoStroke() const { return !mUndoStack.empty(); }
    void undoLastStroke();

    std::string getParcelStatusSummary() const;
    const std::string& getFeedbackMessage() const { return mFeedbackMsg; }
    void setFeedbackMessage(const std::string& msg) { mFeedbackMsg = msg; }

    // Called from LLViewerObjectList::processUpdateCore when a new root object arrives.
    void onObjectCreated(LLViewerObject* objectp);

    // LLTool overrides
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleScrollWheel(S32 x, S32 y, S32 clicks) override;
    bool handleKey(KEY key, MASK mask) override;
    void handleSelect() override;
    void handleDeselect() override;
    void onMouseCaptureLost() override;
    bool isAlwaysRendered() override { return true; }
    void render() override;

    static void onIdle(void* user_data);

private:
    struct PendingRez
    {
        U64        mStrokeId = 0;
        LLUUID     mItemID;
        LLUUID     mRayTargetID;
        LLVector3d mPosGlobal;
        F32        mYawRadians   = 0.f;
        F32        mScaleFactor  = 1.f;
        F32        mSinkZ        = 0.f;
        bool       mApplyYaw     = true;
        bool       mApplySlope   = false;
        bool       mOnSurface    = false;
        bool       mAllowObjects = false;
        LLVector3  mTargetNormal = LLVector3::z_axis;
        F64        mFetchWaitStart = 0.0;
    };

    struct InFlightRez
    {
        U64        mStrokeId = 0;
        U64        mRegionHandle = 0;
        LLVector3d mPosGlobal;
        F32        mYawRadians   = 0.f;
        F32        mScaleFactor  = 1.f;
        F32        mSinkZ        = 0.f;
        bool       mApplyYaw     = true;
        bool       mApplySlope   = false;
        LLVector3  mTargetNormal = LLVector3::z_axis;
        F64        mExpireTime   = 0.0;
    };

    struct PlacedObjectRef
    {
        LLUUID mObjectID;
        U32    mLocalID      = 0;
        U64    mRegionHandle = 0;
    };

    struct BrushStroke
    {
        U64                          mStrokeId = 0;
        std::vector<PlacedObjectRef> mObjects;
    };

    bool updateHoverRaycast(S32 x, S32 y);
    bool checkBuildAndParcelQuota(const LLVector3d& pos_global, std::string& out_reason) const;
    S32  pickNextPaletteIndex();
    void rebuildShuffleBag();
    void stampBrushAt(const LLVector3d& center_global,
                      const LLUUID& target_obj_id,
                      bool on_surface,
                      const LLVector3& surface_normal);
    void processNextQueuedRez();
    void recordPlacedPoint(const LLVector3d& pos_global);
    void recordPlacedObjectForStroke(U64 stroke_id, const PlacedObjectRef& ref);
    void applyTransformToCreatedObject(LLViewerObject* objectp, const InFlightRez& spec);
    void notifyFloaterChanged();

private:
    std::vector<SLObjectBrushPaletteItem> mPalette;
    std::vector<S32>                      mShuffleBag;
    S32                                   mSequentialIndex = 0;
    bool                                  mPaletteLoaded   = false;

    std::deque<PendingRez>   mRezQueue;
    std::deque<InFlightRez>  mInFlightRezzes;
    std::deque<LLVector3d>   mRecentPlacedPoints;
    std::deque<BrushStroke>  mUndoStack;

    U64        mNextStrokeId     = 1;
    U64        mActiveStrokeId   = 0;
    bool       mIsDragging       = false;
    bool       mHasHoverPos      = false;
    bool       mHoverOnSurface   = false;
    bool       mIdleRegistered   = false;
    LLUUID     mHoverTargetObjID;
    LLVector3  mHoverNormal      = LLVector3::z_axis;
    LLVector3d mHoverPosGlobal;
    LLVector3d mLastStampPosGlobal;

    LLTimer     mRezPaceTimer;
    LLTimer     mSoundThrottleTimer;
    std::string mFeedbackMsg;
};

class SLFloaterObjectBrush final : public LLFloater
{
    LOG_CLASS(SLFloaterObjectBrush);

public:
    explicit SLFloaterObjectBrush(const LLSD& key);
    ~SLFloaterObjectBrush() override = default;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void onClose(bool app_quitting) override;
    void draw() override;

    bool handleDragAndDrop(S32 x, S32 y, MASK mask, bool drop,
                           EDragAndDropType cargo_type,
                           void* cargo_data,
                           EAcceptance* accept,
                           std::string& tooltip_msg) override;

    void refreshUI();

private:
    void onToggleBrushMode();
    void onWeightUp();
    void onWeightDown();
    void onRemoveSelected();
    void onClearPalette();
    void onUndoStroke();
    void onStopQueue();
    void onSettingChanged();

    S32 getSelectedPaletteIndex() const;

private:
    LLButton*         mToggleBtn          = nullptr;
    LLTextBox*        mStatusText         = nullptr;
    LLTextBox*        mFeedbackText       = nullptr;
    LLScrollListCtrl* mPaletteList        = nullptr;
    LLButton*         mWeightUpBtn        = nullptr;
    LLButton*         mWeightDownBtn      = nullptr;
    LLButton*         mRemoveBtn          = nullptr;
    LLButton*         mClearPaletteBtn    = nullptr;
    LLSliderCtrl*     mRadiusSlider       = nullptr;
    LLSliderCtrl*     mDensitySlider      = nullptr;
    LLSliderCtrl*     mSpacingSlider      = nullptr;
    LLComboBox*       mOrderCombo         = nullptr;
    LLCheckBoxCtrl*   mRandomYawCheck     = nullptr;
    LLSliderCtrl*     mScaleJitterSlider  = nullptr;
    LLSliderCtrl*     mSinkZSlider        = nullptr;
    LLCheckBoxCtrl*   mPaintOnObjectsCheck = nullptr;
    LLCheckBoxCtrl*   mAlignSlopeCheck    = nullptr;
    LLSpinCtrl*       mReserveLISpinner   = nullptr;
    LLButton*         mUndoBtn            = nullptr;
    LLButton*         mStopQueueBtn       = nullptr;

    LLTimer mUiRefreshTimer;
};

#endif // SL_OBJECT_BRUSH_H
