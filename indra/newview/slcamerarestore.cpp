/**
 * @file slcamerarestore.cpp
 * @brief Camera mode (#1572): put back everything camera mode changed. See slcamerarestore.h.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Slipstream Viewer Source Code
 * Copyright (C) 2026, Slipstream Viewer contributors
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "slcamerarestore.h"

#include "slphotostudio.h"
#include "slcameralight.h"
#include "slcameralightctl.h"

#include "llagentcamera.h"
#include "llenvironment.h"
#include "llfloaterreg.h"
#include "llpresetsmanager.h"
#include "llsdutil.h"
#include "llviewercontrol.h"

#include <set>

namespace
{
constexpr const char* RECORD = "SLCameraModeRestore";

// Written last on restore: putting back a Look's or a camera preset's keys one by one marks the
// preset "modified" (clears its active name) on the way.
const char* const PRESET_NAMES[] = { "PresetLooksActive", "PresetLooksLastApplied", "PresetCameraActive" };

struct Session
{
    bool captured = false;
    F32 roll = 0.f;
    bool skyTouched = false;
    bool heldAtEntry = false; // Photo Studio's own hold was in place (not merely some personal environment)
    F32 skyPosition = 0.f;
};
Session sSession;
// Which changes of the personal environment were camera mode's own (slcamlight::Watch), and its listener.
slcamlight::Watch sWatch;
LLEnvironment::connection_t sWatchConnection;

void onEnvironmentChanged(LLEnvironment::EnvSelection_t env, S32)
{
    if (env == LLEnvironment::ENV_LOCAL)
        sWatch.localChanged();
}

bool isPresetName(const std::string& name)
{
    for (const char* p : PRESET_NAMES)
        if (name == p) return true;
    return false;
}

void put(const std::string& name, const LLSD& value)
{
    LLControlVariable* control = gSavedSettings.getControl(name);
    if (control && !llsd_equals(control->getValue(), value))
    {
        control->setValue(value);
    }
}

// Put the recorded values back; false when there was no record.
bool restoreRecord(const LLSD& record)
{
    if (!record.isMap() || !record.has("settings")) return false;
    const LLSD& settings = record["settings"];
    for (LLSD::map_const_iterator it = settings.beginMap(); it != settings.endMap(); ++it)
    {
        if (!isPresetName(it->first)) put(it->first, it->second);
    }
    for (const char* p : PRESET_NAMES)
    {
        if (settings.has(p)) put(p, settings[p]);
    }
    return true;
}
} // namespace

namespace SLCameraRestore
{
const std::vector<std::string>& guardedSettings()
{
    static std::vector<std::string> s_names;
    if (!s_names.empty()) return s_names;
    std::set<std::string> names = {
        // The dials (#1575 / #1576) and the DoF preview.
        "CameraFNumber", "RenderVKMotionBlurShutter", "RenderVKMotionBlur", "RenderDepthOfField",
        "RenderExposure", "RenderDynamicExposureEnabled",
        "RenderColorGrade", "RenderColorGradeWhiteBalanceCCT", "RenderColorGradeWhiteBalanceDuv",
        "CameraAngle",
        // The rail (#1578): sky, haze, effects, scene. (Its Look rows are the Look keys below.)
        "RenderAuroraIntensity",
        "RenderVKHazeStartDistance", "RenderVKHazeMaxOpacity", "RenderVKVolumetricFogSunScatter", "RenderVKWaterMist",
        "SLFxEnabled", "SLFxActivePreset",
        "RenderBloomStrength", "RenderLensFlareStrength", "RenderVignetteAmount", "RenderFilmGrainAmount",
        "RenderCASSharpness",
        "RenderShadowDetail", "RenderDeferredSSAO", "RenderVKGodRays", "RenderFarClip", "SLSnapshotAvatarScope",
        // Lighting (decision 9.4): the sun's and the moon's beacons (the window's Show Beacon boxes).
        "sunbeacon", "moonbeacon",
        // Camera presets (the rail's preset row): LLPresetsManager's camera keys.
        "CameraOffsetScale", "CameraOffsetBuild", "TrackFocusObject", "CameraOffsetRearView",
        "FocusOffsetRearView", "AvatarSitRotation", "ZoomTime", "CameraPositionSmoothing",
        // #703 The new interface's windows' saved state (decision 9.3): a panel opened over camera mode is never
        // stored as open in play (a quit or a crash in camera mode does not reopen it at the next login).
        "UINewWindowState",
    };
    // A Look (the rail's Look row, the Q menu's picture style) writes every key on its list.
    std::vector<std::string> looks;
    LLPresetsManager::getInstance()->getLooksControlNames(looks);
    names.insert(looks.begin(), looks.end());
    for (const char* p : PRESET_NAMES) names.insert(p);
    s_names.assign(names.begin(), names.end());
    return s_names;
}

void capture()
{
    LLSD settings = LLSD::emptyMap();
    for (const std::string& name : guardedSettings())
    {
        if (LLControlVariable* control = gSavedSettings.getControl(name))
        {
            settings[name] = control->getValue();
        }
    }
    LLSD record = LLSD::emptyMap();
    record["settings"] = settings;
    gSavedSettings.setLLSD(RECORD, record);

    sSession = Session();
    sSession.captured = true;
    sSession.roll = gAgentCamera.getRollAngle();
    LLEnvironment& env = LLEnvironment::instance();
    if (SLPhotoStudio* studio = SLPhotoStudio::find())
    {
        sSession.skyPosition = studio->getDayCycleState().mPosition;
        sSession.heldAtEntry = studio->holdsSky();
    }
    else
    {
        sSession.skyPosition = llmax(env.getProgress(), 0.f);
    }
    sWatch.start();
    sWatchConnection.disconnect();
    sWatchConnection = env.setEnvironmentChanged(onEnvironmentChanged);
}

void restore(bool in_session)
{
    restoreRecord(gSavedSettings.getLLSD(RECORD));
    gSavedSettings.setLLSD(RECORD, LLSD::emptyMap());
    sWatchConnection.disconnect();
    if (!sSession.captured)
    {
        SLCameraLight::leave();
        return;
    }
    if (in_session)
    {
        gAgentCamera.setRollAngle(sSession.roll);
        // The sky (slcamlight::skyOnLeave): the person's lighting stays (the classic Personal Lighting window's
        // way); only Photo Studio's hold made by the rail is released, or held again where it was held before.
        SLPhotoStudio* studio = SLPhotoStudio::find();
        slcamlight::LeaveIn in;
        in.canChange    = SLCameraLight::canChange();
        in.foreign      = sWatch.foreign();
        in.lightingLive = SLCameraLight::lightingLive();
        in.skyTouched   = sSession.skyTouched;
        in.heldAtEntry  = sSession.heldAtEntry;
        in.holdingNow   = studio && studio->holdsSky();
        switch (slcamlight::skyOnLeave(in))
        {
            case slcamlight::SkyLeave::Thaw:
                if (studio) studio->setDayFrozen(false); // gives back what the hold covered
                break;
            case slcamlight::SkyLeave::HoldAgain:
                if (studio) studio->scrubDay(sSession.skyPosition);
                break;
            case slcamlight::SkyLeave::Keep:
                break;
        }
    }
    SLCameraLight::leave();
    sSession = Session();
}

void restoreAfterCrash()
{
    const LLSD record = gSavedSettings.getLLSD(RECORD);
    if (restoreRecord(record))
    {
        LL_INFOS("CameraMode") << "the viewer last closed in camera mode: its settings are put back ("
                               << record["settings"].size() << " checked)" << LL_ENDL;
    }
    gSavedSettings.setLLSD(RECORD, LLSD::emptyMap());
}

void noteSkyTouched()
{
    sSession.skyTouched = true;
}

OwnSky::OwnSky() { sWatch.begin(); }
OwnSky::~OwnSky() { sWatch.end(); }
} // namespace SLCameraRestore
