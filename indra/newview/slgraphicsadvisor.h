/**
 * @file slgraphicsadvisor.h
 * @brief Guided Firestorm Video Migration & Hardware-Aware Graphics Setup floater.
 *
 * Detects the active Vulkan GPU / VRAM tier and any local Firestorm installation,
 * translates Firestorm graphics settings safely to Slipstream's Vulkan renderer
 * (with VRAM guardrails so smaller GPUs don't degrade textures in crowds),
 * previews every change in plain English, and keeps a disk-backed Undo snapshot.
 */

#ifndef SL_GRAPHICS_ADVISOR_H
#define SL_GRAPHICS_ADVISOR_H

#include "llfloater.h"

#include <filesystem>
#include <string>
#include <vector>

class LLButton;
class LLComboBox;
class LLRadioGroup;
class LLScrollListCtrl;
class LLTextBox;

namespace SLGraphicsAdvisor
{
    // Shows a gentle one-time offer notification shortly after reaching in-world startup.
    void idle();
}

class SLFloaterGraphicsAdvisor final : public LLFloater
{
public:
    enum EVramTier
    {
        TIER_LOW = 0,     // Integrated or <= 4 GB VRAM
        TIER_6GB,         // 5-6 GB VRAM (e.g., Mobile RTX 3060 / RTX 4050)
        TIER_8GB,         // 7-9 GB VRAM (e.g., RTX 3070 / RTX 4060)
        TIER_12GB,        // 10-13 GB VRAM (e.g., RTX 3080 / RTX 4070)
        TIER_16GB_PLUS    // >= 14 GB VRAM (e.g., RTX 4080 / 4090 / 5080 / 5090)
    };

    enum EMode
    {
        MODE_FIRESTORM_TUNED = 0, // Copy Firestorm settings + apply GPU/VRAM guardrails
        MODE_RECOMMENDED     = 1, // Fresh Slipstream Vulkan settings for detected GPU
        MODE_FIRESTORM_RAW   = 2  // Copy Firestorm mapped settings as-is
    };

    enum EStyle
    {
        STYLE_SMOOTH   = 0, // Crowded Clubs (prioritize FPS & sharp textures under pressure)
        STYLE_BALANCED = 1, // Balanced (Recommended)
        STYLE_VISUALS  = 2  // High Visuals
    };

    struct HardwareProfile
    {
        std::string gpu_name;
        U32         vram_mb = 0;
        U32         vram_gb = 0;
        bool        integrated = false;
        bool        mobile_hint = false;
        bool        is_nvidia = false;
        bool        is_amd = false;
        bool        is_intel = false;
        bool        hw_rt = false;
        bool        dlss_ready = false;
        EVramTier   tier = TIER_8GB;
    };

    struct PlanEntry
    {
        std::string key;
        std::string label;
        std::string change_text;
        std::string reason;
        LLSD        new_value;
        bool        is_info_only = false;
        bool        differs = true;
    };

    explicit SLFloaterGraphicsAdvisor(const LLSD& key);
    ~SLFloaterGraphicsAdvisor() override = default;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;

private:
    void detectHardware();
    void detectFirestorm(const std::filesystem::path& custom_dir = {});
    bool loadFirestormSettings(const std::filesystem::path& xml_path, LLSD& out_map) const;

    void rebuildPlan();
    void refreshPreview();
    void updateUndoButton();
    void setStatusText(const std::string& msg);

    void onModeOrStyleChanged();
    void onBrowseFirestorm();
    void onFolderPicked(const std::vector<std::string>& filenames);
    void onApply();
    void onUndo();

    std::vector<PlanEntry> buildEntriesFor(EMode mode, EStyle style) const;
    std::string formatSettingValue(const std::string& key, const LLSD& val) const;
    std::string backupFilePath() const;
    bool hasBackup() const;

    HardwareProfile         mHardware;
    std::filesystem::path   mFirestormDir;
    std::filesystem::path   mFirestormSettingsXml;
    std::string             mFirestormLabel;
    bool                    mHasFirestorm = false;
    LLSD                    mFirestormMap;

    std::vector<PlanEntry>  mPlan;

    LLTextBox*              mGpuSummaryText = nullptr;
    LLTextBox*              mGpuAdviceText = nullptr;
    LLTextBox*              mFirestormStatusText = nullptr;
    LLRadioGroup*           mModeRadio = nullptr;
    LLComboBox*             mStyleCombo = nullptr;
    LLScrollListCtrl*       mPreviewList = nullptr;
    LLTextBox*              mStatusText = nullptr;
    LLButton*               mBrowseBtn = nullptr;
    LLButton*               mApplyBtn = nullptr;
    LLButton*               mUndoBtn = nullptr;
    LLButton*               mCloseBtn = nullptr;
};

#endif // SL_GRAPHICS_ADVISOR_H
