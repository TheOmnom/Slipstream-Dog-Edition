/**
 * @file slexternaloverlay.h
 * @brief External API Overlay floater and loopback HTTP/JSON server.
 *
 * Exposes a localhost-only (127.0.0.1) HTTP JSON/image API so external tools
 * (translators, captions, alerts, image widgets, etc.) can push text and images
 * into an optional resizable, adjustable-opacity, click-through-capable
 * in-viewer overlay window.
 */

#ifndef SL_EXTERNALOVERLAY_H
#define SL_EXTERNALOVERLAY_H

#include <map>
#include <memory>
#include <string>

#include "llfloater.h"
#include "llpointer.h"
#include "lluiimage.h"
#include "llviewertexture.h"

class LLButton;
class LLCheckBoxCtrl;
class LLSliderCtrl;
class LLTextBox;
class LLTextEditor;

namespace SLExternalOverlayAPI
{
    void start();
    void stop();
    void idle();
    bool isRunning();
    U32 activePort();
    std::string lastError();
}

class SLFloaterExternalOverlay final : public LLFloater
{
    LOG_CLASS(SLFloaterExternalOverlay);
public:
    explicit SLFloaterExternalOverlay(const LLSD& key);
    ~SLFloaterExternalOverlay() override;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void onClose(bool app_quitting) override;
    bool applyRectControl() override;
    void handleReshape(const LLRect& new_rect, bool by_user = false) override;
    void reshape(S32 width, S32 height, bool called_from_parent = true) override;
    void updateTitleButtons() override;
    void draw() override;
    F32 getCurrentTransparency() override;

    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleMiddleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMiddleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleDoubleClick(S32 x, S32 y, MASK mask) override;
    bool handleScrollWheel(S32 x, S32 y, S32 clicks) override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;

    void applyExternalOpacity(F32 opacity);
    void applyExternalClickThrough(bool click_through);

private:
    struct InlineImageCache
    {
        U64                        imageId = 0;
        S32                        origW   = 0;
        S32                        origH   = 0;
        LLPointer<LLViewerTexture> tex;
    };

    void onOpacitySliderChanged();
    void onClickThroughToggled();
    void onClearClicked();
    void applyClickThroughState();
    void saveOverlayRect();
    bool isInClickThroughCheck(S32 x, S32 y) const;
    void updateLayoutForPinnedImage();
    void drawPinnedImage(const LLRect& area);
    void syncFromStore(bool force);
    const LLFontGL* resolveOverlayFont(const std::string& font_size, const std::string& font_path);

    LLTextEditor*              mOutputEditor       = nullptr;
    LLTextBox*                 mOpacityLabel       = nullptr;
    LLSliderCtrl*              mOpacitySlider      = nullptr;
    LLButton*                  mClearBtn           = nullptr;
    LLCheckBoxCtrl*            mClickThroughCheck  = nullptr;

    F32                        mOpacity            = 0.75f;
    bool                       mClickThrough       = false;
    U64                        mSyncedRevision     = 0;
    U64                        mSyncedImageRevision = 0;
    bool                       mHasSyncedOnce      = false;
    bool                       mHasTextEntries     = false;
    bool                       mRectRestored       = false;

    LLPointer<LLViewerTexture> mPinnedTexture;
    S32                        mPinnedOrigW        = 0;
    S32                        mPinnedOrigH        = 0;
    F32                        mPinnedAlpha        = 1.0f;
    std::string                mPinnedFit          = "contain";
    std::string                mPinnedPosition     = "top";
    LLRect                     mPinnedDrawRect;

    std::map<U64, InlineImageCache>          mInlineTextures;
    std::map<std::string, std::unique_ptr<LLFontGL>> mCustomFonts;
    S32                                      mFontResGen = -1;
};

#endif // SL_EXTERNALOVERLAY_H
