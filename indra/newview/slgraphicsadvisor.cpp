/**
 * @file slgraphicsadvisor.cpp
 * @brief Guided Firestorm Video Migration & Hardware-Aware Graphics Setup floater.
 */

#include "llviewerprecompiledheaders.h"

#include "slgraphicsadvisor.h"
#include "fsyspath.h"
#include "slfloaterviewerimport.h"
#include "slviewerimportcore.h"

#include "llbutton.h"
#include "llcombobox.h"
#include "llcontrol.h"
#include "lldir.h"
#include "lldirpicker.h"
#include "llfile.h"
#include "llfloaterpreference.h"
#include "llfloaterreg.h"
#include "llgpuinfo.h"
#include "llnotificationsutil.h"
#include "llradiogroup.h"
#include "llscrolllistctrl.h"
#include "llsdserialize.h"
#include "llstartup.h"
#include "lltextbox.h"
#include "lltimer.h"
#include "llviewercontrol.h"
#include "llvoavatar.h"
#include "vkgfx/llvulkancontext.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;

namespace
{
std::string utf8Path(const fs::path& p)
{
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::string toLowerCopy(std::string s)
{
    LLStringUtil::toLower(s);
    return s;
}

bool containsAnyCI(const std::string& hay_lower, std::initializer_list<const char*> needles)
{
    for (const char* n : needles)
    {
        if (hay_lower.find(n) != std::string::npos) return true;
    }
    return false;
}

bool getSavedBool(const LLSD& map, const char* key, bool& out)
{
    if (!map.isMap() || !map.has(key)) return false;
    const LLSD& entry = map[key];
    if (!entry.isMap() || !entry.has("Value")) return false;
    const LLSD& v = entry["Value"];
    if (v.isBoolean()) { out = v.asBoolean(); return true; }
    if (v.isInteger()) { out = v.asInteger() != 0; return true; }
    return false;
}

bool getSavedInt(const LLSD& map, const char* key, S32& out)
{
    if (!map.isMap() || !map.has(key)) return false;
    const LLSD& entry = map[key];
    if (!entry.isMap() || !entry.has("Value")) return false;
    const LLSD& v = entry["Value"];
    if (v.isInteger() || v.isReal() || v.isBoolean())
    {
        out = v.asInteger();
        return true;
    }
    return false;
}

bool getSavedReal(const LLSD& map, const char* key, F32& out)
{
    if (!map.isMap() || !map.has(key)) return false;
    const LLSD& entry = map[key];
    if (!entry.isMap() || !entry.has("Value")) return false;
    const LLSD& v = entry["Value"];
    if (v.isReal() || v.isInteger())
    {
        const F64 d = v.asReal();
        if (std::isfinite(d))
        {
            out = static_cast<F32>(d);
            return true;
        }
    }
    return false;
}

bool valuesEqual(LLControlVariable* ctrl, const LLSD& a, const LLSD& b)
{
    if (!ctrl) return false;
    if (ctrl->isType(TYPE_BOOLEAN))
        return a.asBoolean() == b.asBoolean();
    if (ctrl->isType(TYPE_S32) || ctrl->isType(TYPE_U32))
        return a.asInteger() == b.asInteger();
    if (ctrl->isType(TYPE_F32))
        return std::fabs(a.asReal() - b.asReal()) < 0.01;
    return llsd_equals(a, b);
}

LLSD coerceForControl(LLControlVariable* ctrl, const LLSD& v)
{
    if (!ctrl) return v;
    if (ctrl->isType(TYPE_BOOLEAN))
        return LLSD(v.asBoolean());
    if (ctrl->isType(TYPE_U32))
        return LLSD(std::max<LLSD::Integer>(0, v.asInteger()));
    if (ctrl->isType(TYPE_S32))
        return LLSD(v.asInteger());
    if (ctrl->isType(TYPE_F32))
        return LLSD(v.asReal());
    return v;
}

std::string timestampNow()
{
    time_t now = time(nullptr);
    struct tm t{};
#if LL_WINDOWS
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    char buf[32]{};
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &t);
    return buf;
}

bool sOfferChecked = false;
F64  sStartedTime  = 0.0;
} // namespace

namespace SLGraphicsAdvisor
{
void idle()
{
    if (sOfferChecked) return;
    if (LLStartUp::getStartupState() < STATE_STARTED) return;

    const F64 now = LLTimer::getTotalSeconds();
    if (sStartedTime <= 0.0)
    {
        sStartedTime = now;
        return;
    }
    if ((now - sStartedTime) < 4.0) return;

    sOfferChecked = true;
    if (gSavedSettings.getBOOL("SlipstreamGraphicsAdvisorOffered")) return;

    gSavedSettings.setBOOL("SlipstreamGraphicsAdvisorOffered", TRUE);

    const U32 vram_gb = (gGPUInfo.mVRAM + 512) / 1024;
    const std::string gpu = gGPUInfo.rendererOrPlaceholder();

    bool has_firestorm = false;
    for (const auto& v : SLFloaterViewerImport::findInstalledViewers())
    {
        if (v.id == "firestorm")
        {
            has_firestorm = true;
            break;
        }
    }

    std::string detail;
    if (has_firestorm)
    {
        detail = "Firestorm settings were found on this PC. We can import your familiar video settings and tune them for your graphics card so crowds stay smooth and textures stay sharp.";
    }
    else if (vram_gb > 0 && vram_gb <= 6)
    {
        detail = "Your GPU has ~6 GB VRAM or less. Running the quick Graphics Setup applies safe texture limits so nearby avatars don't cause textures to turn blurry.";
    }
    else
    {
        detail = "You can automatically tune Slipstream's Vulkan, upscaler, and avatar settings for your graphics card in one click.";
    }

    LLSD args;
    args["GPU"]    = gpu;
    args["VRAM"]   = vram_gb > 0 ? llformat("%u GB VRAM", vram_gb) : "Vulkan GPU";
    args["DETAIL"] = detail;

    LLNotificationsUtil::add("SlipstreamGraphicsAdvisorOffer", args, LLSD(),
        [](const LLSD& notification, const LLSD& response)
        {
            if (LLNotificationsUtil::getSelectedOption(notification, response) == 0)
            {
                LLFloaterReg::showInstance("graphics_advisor");
            }
        });
}
} // namespace SLGraphicsAdvisor

SLFloaterGraphicsAdvisor::SLFloaterGraphicsAdvisor(const LLSD& key)
:   LLFloater(key)
{
}

bool SLFloaterGraphicsAdvisor::postBuild()
{
    mGpuSummaryText      = getChild<LLTextBox>("gpu_summary_text");
    mGpuAdviceText       = getChild<LLTextBox>("gpu_advice_text");
    mFirestormStatusText = getChild<LLTextBox>("firestorm_status_text");
    mModeRadio           = getChild<LLRadioGroup>("mode_radio");
    mStyleCombo          = getChild<LLComboBox>("style_combo");
    mPreviewList         = getChild<LLScrollListCtrl>("preview_list");
    mStatusText          = getChild<LLTextBox>("status_text");
    mBrowseBtn           = getChild<LLButton>("browse_fs_btn");
    mApplyBtn            = getChild<LLButton>("apply_btn");
    mUndoBtn             = getChild<LLButton>("undo_btn");
    mCloseBtn            = getChild<LLButton>("close_btn");

    mModeRadio->setCommitCallback([this](LLUICtrl*, const LLSD&) { onModeOrStyleChanged(); });
    mStyleCombo->setCommitCallback([this](LLUICtrl*, const LLSD&) { onModeOrStyleChanged(); });
    mBrowseBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBrowseFirestorm(); });
    mApplyBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onApply(); });
    mUndoBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onUndo(); });
    mCloseBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { closeFloater(); });

    return true;
}

void SLFloaterGraphicsAdvisor::onOpen(const LLSD&)
{
    detectHardware();
    detectFirestorm(mFirestormDir);

    if (mHasFirestorm)
    {
        mModeRadio->setSelectedByValue(LLSD(static_cast<S32>(MODE_FIRESTORM_TUNED)), true);
    }
    else
    {
        mModeRadio->setSelectedByValue(LLSD(static_cast<S32>(MODE_RECOMMENDED)), true);
    }
    mStyleCombo->setSelectedByValue(LLSD(static_cast<S32>(STYLE_BALANCED)), true);

    rebuildPlan();
    updateUndoButton();
    setStatusText("Nothing is changed until you click Apply Settings. Every apply can be undone.");
}

void SLFloaterGraphicsAdvisor::detectHardware()
{
    LLVulkanContext& vk = LLVulkanContext::instance();
    mHardware = HardwareProfile{};
    mHardware.gpu_name    = gGPUInfo.rendererOrPlaceholder();
    mHardware.vram_mb     = gGPUInfo.mVRAM;
    mHardware.vram_gb     = (gGPUInfo.mVRAM + 512) / 1024;
    mHardware.integrated  = vk.isIntegratedGPU();
    mHardware.is_nvidia   = gGPUInfo.mIsNVIDIA;
    mHardware.is_amd      = gGPUInfo.mIsAMD;
    mHardware.is_intel    = gGPUInfo.mIsIntel;
    mHardware.hw_rt       = vk.supportsHardwareRayTracing();

    const std::string low = toLowerCopy(mHardware.gpu_name);
    mHardware.mobile_hint = mHardware.integrated || containsAnyCI(low, { "laptop", "mobile", "max-q", "max-p" });

    std::error_code ec;
    const fs::path dlss_appdata = fsyspath(gDirUtilp->getOSUserAppDir()) / "dlss" / "nvngx_dlss.dll";
    const fs::path dlss_exe     = fsyspath(gDirUtilp->getExecutableDir()) / "nvngx_dlss.dll";
    mHardware.dlss_ready = mHardware.is_nvidia && mHardware.hw_rt
                           && (fs::is_regular_file(dlss_appdata, ec) || fs::is_regular_file(dlss_exe, ec));

    if (mHardware.integrated || mHardware.vram_gb <= 4)
        mHardware.tier = TIER_LOW;
    else if (mHardware.vram_gb <= 6)
        mHardware.tier = TIER_6GB;
    else if (mHardware.vram_gb <= 9)
        mHardware.tier = TIER_8GB;
    else if (mHardware.vram_gb <= 13)
        mHardware.tier = TIER_12GB;
    else
        mHardware.tier = TIER_16GB_PLUS;

    const char* tier_label = "Balanced 8 GB Tier";
    std::string advice;
    switch (mHardware.tier)
    {
        case TIER_LOW:
            tier_label = "Low-VRAM / Integrated Tier";
            advice = "With <= 4 GB VRAM or integrated graphics, 1024 px textures, strong compression, and keeping ray tracing off prevent stutters and blurry textures in crowds.";
            break;
        case TIER_6GB:
            tier_label = mHardware.mobile_hint ? "6 GB Laptop Tier" : "6 GB VRAM Tier";
            advice = "Capping textures to 1024 px with Adaptive compression and keeping heavy ray tracing off stops incoming avatars from pushing VRAM over budget and blurring textures.";
            break;
        case TIER_8GB:
            tier_label = mHardware.mobile_hint ? "8 GB Laptop Tier" : "8 GB VRAM Tier";
            advice = "Adaptive texture compression and sensible avatar/draw limits keep 8 GB cards smooth; enable DLSS/FSR Quality for extra headroom and cleaner edges.";
            break;
        case TIER_12GB:
            tier_label = "12 GB Performance Tier";
            advice = "Plenty of room for 2048 px textures with Adaptive compression, higher draw distances, and light ray tracing (sun/projector shadows).";
            break;
        case TIER_16GB_PLUS:
            tier_label = "16+ GB Enthusiast Tier";
            advice = "High VRAM headroom for 2048 px High Quality BC7 textures, larger avatar limits, and DLSS / Ray Tracing features.";
            break;
    }

    if (mHardware.is_nvidia && mHardware.hw_rt && !mHardware.dlss_ready)
    {
        advice += " (RTX card detected without DLSS DLLs yet: using FSR cleanly — run Install-DLSS.bat anytime to unlock DLSS.)";
    }

    const std::string vram_str = mHardware.vram_gb > 0
        ? llformat("%u GB VRAM", mHardware.vram_gb)
        : llformat("%u MB VRAM", mHardware.vram_mb);

    mGpuSummaryText->setText(llformat("Detected: %s  (%s)  -  %s", mHardware.gpu_name.c_str(), vram_str.c_str(), tier_label));
    mGpuAdviceText->setText(advice);
}

bool SLFloaterGraphicsAdvisor::loadFirestormSettings(const fs::path& xml_path, LLSD& out_map) const
{
    std::error_code ec;
    if (!fs::is_regular_file(xml_path, ec)) return false;
    const auto sz = fs::file_size(xml_path, ec);
    if (ec || sz == 0 || sz > 16u * 1024u * 1024u) return false;

    std::ifstream in(xml_path, std::ios::binary);
    if (!in) return false;
    std::string text(static_cast<size_t>(sz), '\0');
    in.read(text.data(), static_cast<std::streamsize>(sz));
    if (!in && !in.eof()) return false;

    std::istringstream ss(text);
    LLSD parsed;
    if (LLSDSerialize::fromXML(parsed, ss, false) == LLSDParser::PARSE_FAILURE || !parsed.isMap())
        return false;

    out_map = std::move(parsed);
    return true;
}

void SLFloaterGraphicsAdvisor::detectFirestorm(const fs::path& custom_dir)
{
    mFirestormMap = LLSD::emptyMap();
    mHasFirestorm = false;
    mFirestormSettingsXml.clear();

    auto tryDir = [&](const fs::path& base, const std::string& label) -> bool
    {
        std::error_code ec;
        for (const fs::path& cand : { base / "user_settings" / "settings.xml", base / "settings.xml" })
        {
            if (fs::is_regular_file(cand, ec))
            {
                LLSD loaded;
                if (loadFirestormSettings(cand, loaded))
                {
                    mFirestormDir         = base;
                    mFirestormSettingsXml = cand;
                    mFirestormLabel       = label;
                    mFirestormMap         = std::move(loaded);
                    mHasFirestorm         = true;
                    return true;
                }
            }
        }
        return false;
    };

    if (!custom_dir.empty())
    {
        tryDir(custom_dir, "Custom Firestorm Folder");
    }

    if (!mHasFirestorm)
    {
        for (const slimport::SourceViewer& v : SLFloaterViewerImport::findInstalledViewers())
        {
            if (v.id == "firestorm" && tryDir(v.dir, v.label))
                break;
        }
    }

    const bool has_fs = mHasFirestorm;
    mModeRadio->setIndexEnabled(static_cast<S32>(MODE_FIRESTORM_TUNED), has_fs);
    mModeRadio->setIndexEnabled(static_cast<S32>(MODE_FIRESTORM_RAW), has_fs);

    if (has_fs)
    {
        mFirestormStatusText->setText("Firestorm detected: " + utf8Path(mFirestormSettingsXml));
    }
    else
    {
        mFirestormStatusText->setText(std::string("Firestorm not found automatically (click Browse... if stored in a custom folder)."));
        if (mModeRadio->getSelectedIndex() != static_cast<S32>(MODE_RECOMMENDED))
        {
            mModeRadio->setSelectedByValue(LLSD(static_cast<S32>(MODE_RECOMMENDED)), true);
        }
    }
}

void SLFloaterGraphicsAdvisor::onModeOrStyleChanged()
{
    rebuildPlan();
}

void SLFloaterGraphicsAdvisor::onBrowseFirestorm()
{
    LLHandle<LLFloater> handle = getHandle();
    (new LLDirPickerThread([handle](const std::vector<std::string>& filenames, const std::string&)
    {
        if (SLFloaterGraphicsAdvisor* self = static_cast<SLFloaterGraphicsAdvisor*>(handle.get()))
        {
            self->onFolderPicked(filenames);
        }
    }, std::string()))->getFile();
}

void SLFloaterGraphicsAdvisor::onFolderPicked(const std::vector<std::string>& filenames)
{
    if (filenames.empty() || filenames[0].empty()) return;
    const fs::path picked = fsyspath(filenames[0]);
    std::error_code ec;
    if (!fs::is_directory(picked, ec)) return;

    detectFirestorm(picked);
    if (mHasFirestorm)
    {
        mModeRadio->setSelectedByValue(LLSD(static_cast<S32>(MODE_FIRESTORM_TUNED)), true);
        setStatusText("Loaded Firestorm settings from " + utf8Path(mFirestormSettingsXml));
    }
    else
    {
        setStatusText("No Firestorm settings.xml found inside " + utf8Path(picked));
    }
    rebuildPlan();
}

std::string SLFloaterGraphicsAdvisor::formatSettingValue(const std::string& key, const LLSD& val) const
{
    if (key == "RenderMaxTextureResolution")
        return llformat("%d px", val.asInteger());
    if (key == "RenderVKTextureCompression")
    {
        switch (val.asInteger())
        {
            case 0: return "Off (uncompressed)";
            case 1: return "High quality (BC7)";
            case 2: return "Balanced (BC7 fast)";
            case 3: return "Max savings (BC1/BC3)";
            case 4: return "Adaptive (BC1/BC3/BC7)";
            default: return llformat("%d", val.asInteger());
        }
    }
    if (key == "RenderVKUpscaler")
    {
        switch (val.asInteger())
        {
            case 0: return "Off (native)";
            case 1: return "FSR Native AA";
            case 2: return "FSR Quality";
            case 3: return "FSR Balanced";
            case 4: return "FSR Performance";
            case 7: return "DLSS DLAA";
            case 8: return "DLSS Quality";
            case 9: return "DLSS Balanced";
            case 10: return "DLSS Performance";
            default: return llformat("Mode %d", val.asInteger());
        }
    }
    if (key == "RenderFarClip")
        return llformat("%d m", static_cast<S32>(std::lround(val.asReal())));
    if (key == "RenderAvatarMaxComplexity")
        return val.asInteger() == 0 ? "Unlimited" : llformat("%d", val.asInteger());
    if (key == "RenderAvatarMaxNonImpostors")
        return val.asInteger() == 0 ? "Unlimited" : llformat("%d avatars", val.asInteger());
    if (key == "RenderAvatarComplexityMode")
    {
        switch (val.asInteger())
        {
            case 0: return "Everyone";
            case 1: return "Always show friends";
            case 2: return "Only show friends";
            default: return llformat("%d", val.asInteger());
        }
    }
    if (key == "RenderShadowDetail")
    {
        switch (val.asInteger())
        {
            case 0: return "None";
            case 1: return "Sun/Moon";
            case 2: return "Sun/Moon + Projectors";
            case 3: return "All + Soft Shadows";
            default: return llformat("%d", val.asInteger());
        }
    }
    if (key == "RenderVKSunShadows" || key == "RenderVKProjectorShadows")
    {
        switch (val.asInteger())
        {
            case 0: return "Off";
            case 1: return "Shadow maps";
            case 2: return "Ray traced";
            default: return llformat("%d", val.asInteger());
        }
    }
    if (key == "RenderVKTexHoldIdleSec")
        return llformat("%d s", static_cast<S32>(std::lround(val.asReal())));
    if (key == "RenderVKRTBlasBudgetMB")
        return val.asInteger() == 0 ? "Auto" : llformat("%d MB", val.asInteger());
    if (key == "RenderAnisotropicLevel")
        return val.asInteger() == 0 ? "Off" : llformat("%dx", val.asInteger());
    if (key == "RenderFPSLimit")
        return val.asInteger() == 0 ? "Unlimited" : llformat("%d FPS", val.asInteger());
    if (key == "RenderVolumeLODFactor" || key == "RenderTerrainLODFactor" || key == "RenderTreeLODFactor" || key == "RenderAvatarLODFactor")
        return llformat("%.2f", val.asReal());

    LLControlVariable* ctrl = gSavedSettings.getControl(key).get();
    if (ctrl && ctrl->isType(TYPE_BOOLEAN))
        return val.asBoolean() ? "On" : "Off";
    if (val.isBoolean())
        return val.asBoolean() ? "On" : "Off";
    if (val.isReal())
        return llformat("%.2f", val.asReal());
    return val.asString();
}

std::vector<SLFloaterGraphicsAdvisor::PlanEntry> SLFloaterGraphicsAdvisor::buildEntriesFor(EMode mode, EStyle style) const
{
    std::vector<PlanEntry> entries;
    std::map<std::string, size_t> index_by_key;

    auto setEntry = [&](const std::string& key, const std::string& label, const LLSD& raw_val, const std::string& reason)
    {
        LLControlVariable* ctrl = gSavedSettings.getControl(key).get();
        if (!ctrl) return;
        const LLSD val = coerceForControl(ctrl, raw_val);
        const LLSD cur = ctrl->getValue();
        const bool same = valuesEqual(ctrl, cur, val);

        PlanEntry e;
        e.key         = key;
        e.label       = label;
        e.new_value   = val;
        e.reason      = reason;
        e.differs     = !same;
        e.change_text = same ? (formatSettingValue(key, val) + " (unchanged)")
                             : (formatSettingValue(key, cur) + "  ->  " + formatSettingValue(key, val));

        auto it = index_by_key.find(key);
        if (it == index_by_key.end())
        {
            index_by_key[key] = entries.size();
            entries.push_back(std::move(e));
        }
        else
        {
            entries[it->second] = std::move(e);
        }
    };

    const bool apply_gpu_tuning = (mode == MODE_RECOMMENDED || mode == MODE_FIRESTORM_TUNED);
    const bool import_firestorm = (mode == MODE_FIRESTORM_TUNED || mode == MODE_FIRESTORM_RAW) && mHasFirestorm;

    // Step A: Baseline hardware/Vulkan recommendations (used for MODE_RECOMMENDED and MODE_FIRESTORM_TUNED).
    if (apply_gpu_tuning)
    {
        U32 tex_res   = 2048;
        U32 tex_comp  = 4; // Adaptive
        F32 hold_idle = 120.f;
        U32 press_cap = 3;
        U32 rt_blas   = 0;
        U32 upscaler  = 0;
        U32 sun_sh    = 1;
        U32 proj_sh   = 1;
        U32 rt_gi     = 0;
        U32 rt_refl   = 0;
        U32 rt_mir    = 0;
        bool mirrors  = false;
        F32 draw_dist = 192.f;
        U32 max_impos = 12;
        U32 max_comp  = 300000;
        F32 vol_lod   = 2.0f;
        S32 shadow_d  = 2;
        U32 aniso     = 8;

        switch (mHardware.tier)
        {
            case TIER_LOW:
                tex_res = 1024; tex_comp = 3; hold_idle = 30.f; press_cap = 2; rt_blas = 256;
                draw_dist = (style == STYLE_VISUALS) ? 128.f : 96.f;
                max_impos = (style == STYLE_SMOOTH) ? 6 : 8;
                max_comp  = 150000;
                vol_lod   = 1.25f; shadow_d = (style == STYLE_VISUALS) ? 1 : 0; aniso = 4;
                upscaler  = (style == STYLE_SMOOTH) ? 4 : 2; // FSR Perf / Quality
                break;

            case TIER_6GB:
                tex_res = 1024;
                tex_comp = (style == STYLE_SMOOTH) ? 3 : 4;
                hold_idle = 45.f; press_cap = 2; rt_blas = 512;
                draw_dist = (style == STYLE_SMOOTH) ? 112.f : ((style == STYLE_VISUALS) ? 160.f : 128.f);
                max_impos = (style == STYLE_SMOOTH) ? 8 : ((style == STYLE_VISUALS) ? 12 : 10);
                max_comp  = (style == STYLE_SMOOTH) ? 180000 : ((style == STYLE_VISUALS) ? 280000 : 220000);
                vol_lod   = (style == STYLE_VISUALS) ? 2.0f : 1.5f;
                shadow_d  = (style == STYLE_SMOOTH) ? 1 : 2;
                aniso     = 8;
                upscaler  = mHardware.dlss_ready ? (style == STYLE_SMOOTH ? 9 : 8)
                                                 : (style == STYLE_SMOOTH ? 3 : 2);
                if (style == STYLE_VISUALS && mHardware.hw_rt) sun_sh = 2;
                break;

            case TIER_8GB:
                tex_res = (style == STYLE_VISUALS) ? 2048 : 1024;
                tex_comp = 4; hold_idle = 90.f; press_cap = 2; rt_blas = 1024;
                draw_dist = (style == STYLE_SMOOTH) ? 128.f : ((style == STYLE_VISUALS) ? 224.f : 160.f);
                max_impos = (style == STYLE_SMOOTH) ? 10 : ((style == STYLE_VISUALS) ? 18 : 14);
                max_comp  = (style == STYLE_SMOOTH) ? 220000 : 350000;
                vol_lod   = 2.0f; shadow_d = 2; aniso = 8;
                upscaler  = mHardware.dlss_ready ? 8 : 2;
                if (style != STYLE_SMOOTH && mHardware.hw_rt) sun_sh = 2;
                break;

            case TIER_12GB:
                tex_res = (style == STYLE_SMOOTH) ? 1024 : 2048;
                tex_comp = 4; hold_idle = 180.f; press_cap = 3; rt_blas = 0;
                draw_dist = (style == STYLE_SMOOTH) ? 160.f : ((style == STYLE_VISUALS) ? 256.f : 224.f);
                max_impos = (style == STYLE_SMOOTH) ? 14 : ((style == STYLE_VISUALS) ? 25 : 18);
                max_comp  = (style == STYLE_SMOOTH) ? 280000 : 0;
                vol_lod   = 2.0f; shadow_d = 2; aniso = 16;
                upscaler  = mHardware.dlss_ready ? 8 : 1;
                if (mHardware.hw_rt)
                {
                    sun_sh = 2;
                    if (style == STYLE_VISUALS) { proj_sh = 2; rt_refl = 1; }
                }
                break;

            case TIER_16GB_PLUS:
                tex_res = 2048;
                tex_comp = (style == STYLE_VISUALS) ? 1 : 4; // High Quality BC7 or Adaptive
                hold_idle = 300.f; press_cap = 3; rt_blas = 0;
                draw_dist = (style == STYLE_SMOOTH) ? 192.f : 256.f;
                max_impos = (style == STYLE_SMOOTH) ? 18 : 0;
                max_comp  = 0;
                vol_lod   = (style == STYLE_VISUALS) ? 2.5f : 2.0f;
                shadow_d  = 2; aniso = 16;
                upscaler  = mHardware.dlss_ready ? 8 : 1;
                if (mHardware.hw_rt)
                {
                    sun_sh = 2; proj_sh = 2;
                    if (style == STYLE_VISUALS) { rt_gi = 1; rt_refl = 1; }
                }
                break;
        }

        const std::string gpu_reason = mHardware.tier == TIER_6GB
            ? "Tuned for 6 GB VRAM so incoming avatars keep textures sharp"
            : "Tuned for your GPU & VRAM tier";

        setEntry("RenderMaxTextureResolution", "Max texture size", LLSD(static_cast<S32>(tex_res)),
                 tex_res <= 1024 ? "Cuts 2K texture VRAM by 4x to prevent avatar blur" : "Full 2048 px texture cap");
        setEntry("RenderVKTextureCompression", "Texture compression", LLSD(static_cast<S32>(tex_comp)),
                 tex_comp == 3 ? "Max savings compression for tight VRAM in crowds" : "Keeps avatars/skin crisp while saving 4-8x VRAM");
        setEntry("RenderVKTexHoldIdleSec", "Off-screen texture hold", LLSD(static_cast<F64>(hold_idle)),
                 hold_idle < 120.f ? "Frees hidden textures faster when avatars arrive" : "Balances camera-turn caching and free VRAM");
        setEntry("RenderVKTexPressureMaxBias", "Max soft blur step", LLSD(static_cast<S32>(press_cap)),
                 "Bounds resolution step-downs under soft memory pressure");
        setEntry("RenderVKUpscaler", "Upscaling / AA", LLSD(static_cast<S32>(upscaler)),
                 mHardware.dlss_ready ? "DLSS sharpens image & boosts frame rate" : "FSR saves GPU time while keeping edges clean");
        setEntry("SlipstreamMaxDLSS", "Max DLSS preset", LLSD(false),
                 mHardware.tier >= TIER_16GB_PLUS ? "Left manual (use checkbox if desired)" : "Avoids excessive VRAM use from full-res RT signals");
        setEntry("RenderVKRTBlasBudgetMB", "Ray tracing memory cap", LLSD(static_cast<S32>(rt_blas)),
                 rt_blas > 0 ? "Stops RT structures from starving avatar/world textures" : "Auto RT budget");
        setEntry("RenderVKSunShadows", "Sun/Moon shadows", LLSD(static_cast<S32>(sun_sh)), gpu_reason);
        setEntry("RenderVKProjectorShadows", "Spot light shadows", LLSD(static_cast<S32>(proj_sh)), gpu_reason);
        setEntry("RenderVKGI", "Ray-traced GI bounce", LLSD(static_cast<S32>(rt_gi)), gpu_reason);
        setEntry("RenderVKRTReflections", "Ray-traced reflections", LLSD(static_cast<S32>(rt_refl)), gpu_reason);
        setEntry("RenderVKRTMirrors", "Ray-traced mirrors", LLSD(static_cast<S32>(rt_mir)), gpu_reason);
        setEntry("RenderMirrors", "Realtime mirrors", LLSD(mirrors), gpu_reason);

        if (!import_firestorm)
        {
            setEntry("RenderFarClip", "Draw distance", LLSD(static_cast<F64>(draw_dist)), gpu_reason);
            setEntry("RenderAvatarMaxNonImpostors", "Max full avatars", LLSD(static_cast<S32>(max_impos)),
                     max_impos > 0 ? "Turns distant avatars into impostors in crowds" : "Full avatars uncapped");
            setEntry("RenderAvatarMaxComplexity", "Avatar complexity limit", LLSD(static_cast<S32>(max_comp)),
                     max_comp > 0 ? "Turns ultra-heavy jelly/unoptimized avatars into stand-ins" : "No complexity limit");
            setEntry("RenderVolumeLODFactor", "Object detail (LOD)", LLSD(static_cast<F64>(vol_lod)), "Vulkan friendly mesh detail factor");
            setEntry("RenderShadowDetail", "Shadow level", LLSD(static_cast<S32>(shadow_d)), gpu_reason);
            setEntry("RenderAnisotropicLevel", "Anisotropic filtering", LLSD(static_cast<S32>(aniso)), "Keeps ground & sloped textures crisp");
            setEntry("RenderDeferredSSAO", "Ambient occlusion", LLSD(mHardware.tier != TIER_LOW || style != STYLE_SMOOTH), gpu_reason);
            setEntry("RenderVKVramShare", "Multi-viewer VRAM share", LLSD(true), "Shares GPU fairly if another viewer runs");
        }
    }

    // Step B: Import mapped Firestorm preferences (and clamp dangerously high ones if MODE_FIRESTORM_TUNED).
    if (import_firestorm)
    {
        const std::string fs_src = "Copied from Firestorm";

        F32 far_clip = 0.f;
        if (getSavedReal(mFirestormMap, "RenderFarClip", far_clip))
        {
            far_clip = std::clamp(far_clip, 32.f, 512.f);
            std::string why = fs_src;
            if (apply_gpu_tuning)
            {
                const F32 cap = (mHardware.tier <= TIER_LOW) ? 128.f
                              : (mHardware.tier == TIER_6GB) ? (style == STYLE_VISUALS ? 176.f : 144.f)
                              : (mHardware.tier == TIER_8GB) ? 224.f : 320.f;
                if (far_clip > cap)
                {
                    far_clip = cap;
                    why = "From Firestorm (capped for GPU/VRAM headroom)";
                }
            }
            setEntry("RenderFarClip", "Draw distance", LLSD(static_cast<F64>(far_clip)), why);
        }

        S32 non_impostors = 0;
        if (getSavedInt(mFirestormMap, "RenderAvatarMaxNonImpostors", non_impostors))
        {
            std::string why = fs_src;
            if (apply_gpu_tuning && mHardware.tier <= TIER_8GB)
            {
                const S32 cap = (mHardware.tier == TIER_LOW) ? 8
                              : (mHardware.tier == TIER_6GB) ? (style == STYLE_SMOOTH ? 8 : 12)
                              : 16;
                if (non_impostors == 0 || non_impostors > cap)
                {
                    non_impostors = cap;
                    why = "From Firestorm (capped so avatar textures fit VRAM)";
                }
            }
            setEntry("RenderAvatarMaxNonImpostors", "Max full avatars", LLSD(non_impostors), why);
        }

        S32 max_comp = 0;
        if (getSavedInt(mFirestormMap, "RenderAvatarMaxComplexity", max_comp))
        {
            std::string why = fs_src;
            if (apply_gpu_tuning && mHardware.tier <= TIER_8GB)
            {
                const S32 cap = (mHardware.tier == TIER_LOW) ? 180000
                              : (mHardware.tier == TIER_6GB) ? (style == STYLE_VISUALS ? 300000 : 220000)
                              : 350000;
                if (max_comp == 0 || max_comp > cap)
                {
                    max_comp = cap;
                    why = "From Firestorm (capped against extreme-complexity avatars)";
                }
            }
            setEntry("RenderAvatarMaxComplexity", "Avatar complexity limit", LLSD(max_comp), why);
        }

        S32 comp_mode = 0;
        if (getSavedInt(mFirestormMap, "RenderAvatarComplexityMode", comp_mode))
            setEntry("RenderAvatarComplexityMode", "Complexity mode", LLSD(std::clamp(comp_mode, 0, 2)), fs_src);

        F32 vol_lod = 0.f;
        if (getSavedReal(mFirestormMap, "RenderVolumeLODFactor", vol_lod))
        {
            std::string why = fs_src;
            if (apply_gpu_tuning && vol_lod > 2.5f && mHardware.tier <= TIER_8GB)
            {
                vol_lod = 2.5f;
                why = "From Firestorm (clamped to 2.5 to save GPU memory)";
            }
            setEntry("RenderVolumeLODFactor", "Object detail (LOD)", LLSD(static_cast<F64>(std::clamp(vol_lod, 0.5f, 4.0f))), why);
        }

        F32 fval = 0.f;
        if (getSavedReal(mFirestormMap, "RenderTerrainLODFactor", fval))
            setEntry("RenderTerrainLODFactor", "Terrain detail", LLSD(static_cast<F64>(std::clamp(fval, 0.5f, 4.0f))), fs_src);
        if (getSavedReal(mFirestormMap, "RenderTreeLODFactor", fval))
            setEntry("RenderTreeLODFactor", "Tree detail", LLSD(static_cast<F64>(std::clamp(fval, 0.5f, 4.0f))), fs_src);
        if (getSavedReal(mFirestormMap, "RenderAvatarLODFactor", fval))
            setEntry("RenderAvatarLODFactor", "Avatar detail", LLSD(static_cast<F64>(std::clamp(fval, 0.5f, 4.0f))), fs_src);

        S32 max_parts = 0;
        if (getSavedInt(mFirestormMap, "RenderMaxPartCount", max_parts))
        {
            if (apply_gpu_tuning && mHardware.tier <= TIER_6GB && max_parts > 4096) max_parts = 4096;
            setEntry("RenderMaxPartCount", "Max particles", LLSD(std::clamp(max_parts, 0, 8192)), fs_src);
        }

        S32 shadow_det = 0;
        if (getSavedInt(mFirestormMap, "RenderShadowDetail", shadow_det))
        {
            std::string why = fs_src;
            if (apply_gpu_tuning && mHardware.tier == TIER_LOW && shadow_det > 1)
            {
                shadow_det = 1;
                why = "From Firestorm (sun shadows only for low VRAM)";
            }
            setEntry("RenderShadowDetail", "Shadow level", LLSD(std::clamp(shadow_det, 0, 3)), why);
        }

        bool bval = false;
        if (getSavedBool(mFirestormMap, "RenderVSyncEnable", bval))
            setEntry("RenderVSyncEnable", "VSync", LLSD(bval), fs_src);

        S32 fps_lim = 0;
        if (getSavedInt(mFirestormMap, "RenderFPSLimit", fps_lim) || getSavedInt(mFirestormMap, "MaxFPS", fps_lim))
            setEntry("RenderFPSLimit", "FPS limit", LLSD(std::clamp(fps_lim, 0, 300)), fs_src);

        if (getSavedBool(mFirestormMap, "RenderTransparentWater", bval))
            setEntry("RenderTransparentWater", "Transparent water", LLSD(bval), fs_src);
        if (getSavedBool(mFirestormMap, "RenderReflectionsEnabled", bval))
            setEntry("RenderReflectionsEnabled", "Reflections", LLSD(bval), fs_src);

        if (getSavedBool(mFirestormMap, "RenderMirrors", bval))
        {
            std::string why = fs_src;
            if (apply_gpu_tuning && bval && mHardware.tier <= TIER_6GB)
            {
                bval = false;
                why = "Turned off for 6 GB VRAM (realtime mirrors use heavy memory)";
            }
            setEntry("RenderMirrors", "Realtime mirrors", LLSD(bval), why);
        }

        if (getSavedBool(mFirestormMap, "RenderDeferredSSAO", bval))
            setEntry("RenderDeferredSSAO", "Ambient occlusion", LLSD(bval), fs_src);

        S32 aniso_lvl = -1;
        if (getSavedInt(mFirestormMap, "RenderAnisotropicLevel", aniso_lvl))
        {
            setEntry("RenderAnisotropicLevel", "Anisotropic filtering", LLSD(std::clamp(aniso_lvl, 0, 16)), fs_src);
        }
        else if (getSavedBool(mFirestormMap, "RenderAnisotropic", bval))
        {
            setEntry("RenderAnisotropicLevel", "Anisotropic filtering", LLSD(bval ? 8 : 0), "Converted from Firestorm Anisotropic toggle");
        }

        if (mode == MODE_FIRESTORM_RAW)
        {
            S32 tex_res = 0;
            if (getSavedInt(mFirestormMap, "RenderMaxTextureResolution", tex_res) && tex_res >= 512)
                setEntry("RenderMaxTextureResolution", "Max texture size", LLSD(tex_res >= 2048 ? 2048 : 1024), fs_src);

            if (mHardware.vram_gb > 0 && mHardware.vram_gb <= 8)
            {
                PlanEntry warn;
                warn.label        = "Note (<= 8 GB VRAM)";
                warn.change_text  = "As-Is mode skips GPU protection";
                warn.reason       = "If textures blur in crowds, switch back to Copy Firestorm + Tune for My GPU";
                warn.is_info_only = true;
                entries.push_back(std::move(warn));
            }
        }
    }

    return entries;
}

void SLFloaterGraphicsAdvisor::rebuildPlan()
{
    const S32 m_raw = mModeRadio->getSelectedIndex();
    const EMode mode = (m_raw >= 0 && m_raw <= 2) ? static_cast<EMode>(m_raw) : MODE_RECOMMENDED;
    const S32 s_raw = mStyleCombo->getValue().asInteger();
    const EStyle style = (s_raw >= 0 && s_raw <= 2) ? static_cast<EStyle>(s_raw) : STYLE_BALANCED;

    // Style selector applies in Recommended and Firestorm+Tuned modes.
    mStyleCombo->setEnabled(mode != MODE_FIRESTORM_RAW);

    mPlan = buildEntriesFor(mode, style);
    refreshPreview();
}

void SLFloaterGraphicsAdvisor::refreshPreview()
{
    mPreviewList->deleteAllItems();

    size_t changes = 0;
    for (const PlanEntry& e : mPlan)
    {
        LLSD row;
        row["columns"][0]["column"] = "setting";
        row["columns"][0]["value"]  = e.label;
        row["columns"][1]["column"] = "change";
        row["columns"][1]["value"]  = e.change_text;
        row["columns"][2]["column"] = "why";
        row["columns"][2]["value"]  = e.reason;
        mPreviewList->addElement(row, ADD_BOTTOM);
        if (!e.is_info_only && e.differs) ++changes;
    }

    mApplyBtn->setEnabled(!mPlan.empty());
    mApplyBtn->setLabel(changes > 0 ? llformat("Apply %u Change%s", static_cast<U32>(changes), changes == 1 ? "" : "s")
                                    : std::string("Apply Settings"));
}

std::string SLFloaterGraphicsAdvisor::backupFilePath() const
{
    return utf8Path(fsyspath(gDirUtilp->getOSUserAppDir()) / "user_settings" / "graphics_advisor_backup.xml");
}

bool SLFloaterGraphicsAdvisor::hasBackup() const
{
    std::error_code ec;
    return fs::is_regular_file(fsyspath(backupFilePath()), ec);
}

void SLFloaterGraphicsAdvisor::updateUndoButton()
{
    mUndoBtn->setEnabled(hasBackup());
}

void SLFloaterGraphicsAdvisor::setStatusText(const std::string& msg)
{
    if (mStatusText) mStatusText->setText(msg);
}

void SLFloaterGraphicsAdvisor::onApply()
{
    if (mPlan.empty()) return;

    // Snapshot previous values to disk before mutating gSavedSettings.
    LLSD snapshot = LLSD::emptyMap();
    LLSD settings_map = LLSD::emptyMap();
    for (const PlanEntry& e : mPlan)
    {
        if (e.is_info_only || e.key.empty()) continue;
        if (LLControlVariable* ctrl = gSavedSettings.getControl(e.key).get())
        {
            settings_map[e.key] = ctrl->getValue();
        }
    }
    snapshot["timestamp"] = timestampNow();
    snapshot["settings"]  = settings_map;

    {
        const fs::path bpath = fsyspath(backupFilePath());
        std::error_code ec;
        fs::create_directories(bpath.parent_path(), ec);
        std::ofstream out(bpath, std::ios::binary | std::ios::trunc);
        if (out)
        {
            LLSDSerialize::toPrettyXML(snapshot, out);
        }
    }

    size_t applied = 0;
    for (const PlanEntry& e : mPlan)
    {
        if (e.is_info_only || e.key.empty()) continue;
        LLControlVariable* ctrl = gSavedSettings.getControl(e.key).get();
        if (!ctrl) continue;
        ctrl->setValue(e.new_value);
        ++applied;
    }

    LLAvatarComplexityControls::setIndirectControls();
    LLVOAvatar::updateImpostorRendering(gSavedSettings.getU32("RenderAvatarMaxNonImpostors"));
    LLFloaterPreference::refreshEnabledGraphics();
    if (LLFloaterPreference* pref = LLFloaterReg::findTypedInstance<LLFloaterPreference>("preferences"))
    {
        pref->refresh();
    }
    gSavedSettings.saveToFile(gSavedSettings.getString("ClientSettingsFile"), true);

    rebuildPlan();
    updateUndoButton();
    setStatusText(llformat("Applied %u setting%s cleanly. You can revert anytime with Undo Last Apply.",
                           static_cast<U32>(applied), applied == 1 ? "" : "s"));
}

void SLFloaterGraphicsAdvisor::onUndo()
{
    const fs::path bpath = fsyspath(backupFilePath());
    std::error_code ec;
    if (!fs::is_regular_file(bpath, ec))
    {
        updateUndoButton();
        setStatusText("No previous Graphics Setup snapshot was found.");
        return;
    }

    std::ifstream in(bpath, std::ios::binary);
    LLSD snapshot;
    if (!in || LLSDSerialize::fromXML(snapshot, in, false) == LLSDParser::PARSE_FAILURE || !snapshot.isMap() || !snapshot["settings"].isMap())
    {
        setStatusText("Could not read Graphics Setup backup file.");
        return;
    }

    size_t restored = 0;
    const LLSD& smap = snapshot["settings"];
    for (auto it = smap.beginMap(); it != smap.endMap(); ++it)
    {
        if (LLControlVariable* ctrl = gSavedSettings.getControl(it->first).get())
        {
            ctrl->setValue(coerceForControl(ctrl, it->second));
            ++restored;
        }
    }
    in.close();
    fs::remove(bpath, ec);

    LLAvatarComplexityControls::setIndirectControls();
    LLVOAvatar::updateImpostorRendering(gSavedSettings.getU32("RenderAvatarMaxNonImpostors"));
    LLFloaterPreference::refreshEnabledGraphics();
    if (LLFloaterPreference* pref = LLFloaterReg::findTypedInstance<LLFloaterPreference>("preferences"))
    {
        pref->refresh();
    }
    gSavedSettings.saveToFile(gSavedSettings.getString("ClientSettingsFile"), true);

    rebuildPlan();
    updateUndoButton();
    setStatusText(llformat("Restored %u previous setting%s.", static_cast<U32>(restored), restored == 1 ? "" : "s"));
}
