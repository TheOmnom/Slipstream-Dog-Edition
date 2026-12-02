#include "max_dlss_toggle.h"
#include "viewer_rvas.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

namespace max_dlss
{
namespace
{
LogFn             g_logFn       = nullptr;
std::atomic<bool> g_shuttingDown{false};
std::atomic<bool> g_inApply     {false};

void logMsg(int level, const char* msg)
{
    if (g_logFn && msg)
        g_logFn(level, msg);
}

void logFmt(int level, const char* fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    logMsg(level, buf);
}

// ABI-compatible std::string_view (MSVC x64: ptr + len)
struct SLStringView
{
    const char* data;
    size_t      size;
};

// MSVC x64 std::string layout inside LLControlVariable::mName (+0x10)
struct MsvcString
{
    union
    {
        char        buf[16];
        const char* ptr;
    } bx;
    size_t mysize;
    size_t myres;

    const char* c_str() const noexcept
    {
        return myres >= 16 ? bx.ptr : bx.buf;
    }
};

// -----------------------------------------------------------------------------
// Resolved SlipstreamViewer.exe (1.6.0.24 / e6107ec629) functions & globals
// -----------------------------------------------------------------------------
using FnControlGetBOOL = bool     (__fastcall*)(void* savedSettings, const SLStringView* name);
using FnControlGetU32  = uint32_t (__fastcall*)(void* savedSettings, const SLStringView* name);
using FnControlGetF32  = float    (__fastcall*)(void* savedSettings, const SLStringView* name);
using FnControlSetBOOL = void     (__fastcall*)(void* savedSettings, const SLStringView* name, bool val);
using FnControlSetU32  = void     (__fastcall*)(void* savedSettings, const SLStringView* name, uint32_t val);
using FnControlSetF32  = void     (__fastcall*)(void* savedSettings, const SLStringView* name, float val);
using FnCtrlVarSetVal  = void     (__fastcall*)(void* self, const void* newVal, bool savedVal, bool fireSignal);

void*            g_pSavedSettings     = nullptr;
FnControlGetBOOL g_fnGetBOOL          = nullptr;
FnControlGetU32  g_fnGetU32           = nullptr;
FnControlGetF32  g_fnGetF32           = nullptr;
FnControlSetBOOL g_fnSetBOOL          = nullptr;
FnControlSetU32  g_fnSetU32           = nullptr;
FnControlSetF32  g_fnSetF32           = nullptr;
FnCtrlVarSetVal  g_origCtrlVarSetVal  = nullptr;

// Helper wrappers around gSavedSettings
bool getBool(const char* name)
{
    if (!g_pSavedSettings || !g_fnGetBOOL) return false;
    SLStringView sv{name, std::strlen(name)};
    return g_fnGetBOOL(g_pSavedSettings, &sv);
}

uint32_t getU32(const char* name)
{
    if (!g_pSavedSettings || !g_fnGetU32) return 0;
    SLStringView sv{name, std::strlen(name)};
    return g_fnGetU32(g_pSavedSettings, &sv);
}

float getF32(const char* name)
{
    if (!g_pSavedSettings || !g_fnGetF32) return 0.0f;
    SLStringView sv{name, std::strlen(name)};
    return g_fnGetF32(g_pSavedSettings, &sv);
}

void setBool(const char* name, bool val)
{
    if (!g_pSavedSettings || !g_fnSetBOOL) return;
    SLStringView sv{name, std::strlen(name)};
    g_fnSetBOOL(g_pSavedSettings, &sv, val);
}

void setU32(const char* name, uint32_t val)
{
    if (!g_pSavedSettings || !g_fnSetU32) return;
    SLStringView sv{name, std::strlen(name)};
    g_fnSetU32(g_pSavedSettings, &sv, val);
}

void setF32(const char* name, float val)
{
    if (!g_pSavedSettings || !g_fnSetF32) return;
    SLStringView sv{name, std::strlen(name)};
    g_fnSetF32(g_pSavedSettings, &sv, val);
}

// -----------------------------------------------------------------------------
// Snapshot persistence (%APPDATA%\SlipstreamViewer\max_dlss_prev.ini)
// -----------------------------------------------------------------------------
struct SavedSnapshot
{
    bool     active                     = false;
    uint32_t renderVKUpscaler           = 7;
    uint32_t renderVKGI                 = 0;
    uint32_t renderVKRTReflections      = 0;
    uint32_t renderVKAOMethod           = 1;
    bool     renderVKAOHalfRes          = true;
    bool     renderDeferredSSAO         = true;
    bool     renderVKRTMirrors          = false;
    uint32_t renderVKDlssFullResSignals = 0;
    uint32_t renderVKDlssRR             = 2;
    uint32_t renderVKTexCompression     = 4;
    float    renderVKTAAMipBias         = -0.5f;
    float    renderVKRTShadowMaskScale  = 0.5f;
};

std::wstring getSnapshotPath()
{
    wchar_t appData[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return L"max_dlss_prev.ini";
    std::wstring dir = std::wstring(appData) + L"\\SlipstreamViewer";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\max_dlss_prev.ini";
}

bool loadSnapshot(SavedSnapshot& out)
{
    out = SavedSnapshot{};
    std::ifstream in(getSnapshotPath());
    if (!in.is_open()) return false;

    std::string line;
    bool sawActive = false;
    while (std::getline(in, line))
    {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == '\n' || v.back() == ' '))
            v.pop_back();

        if (k == "active")                           { out.active = (std::atoi(v.c_str()) != 0); sawActive = true; }
        else if (k == "RenderVKUpscaler")            { out.renderVKUpscaler = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10)); }
        else if (k == "RenderVKGI")                  { out.renderVKGI = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10)); }
        else if (k == "RenderVKRTReflections")       { out.renderVKRTReflections = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10)); }
        else if (k == "RenderVKAOMethod")            { out.renderVKAOMethod = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10)); }
        else if (k == "RenderVKAOHalfRes")           { out.renderVKAOHalfRes = (std::atoi(v.c_str()) != 0); }
        else if (k == "RenderDeferredSSAO")          { out.renderDeferredSSAO = (std::atoi(v.c_str()) != 0); }
        else if (k == "RenderVKRTMirrors")           { out.renderVKRTMirrors = (std::atoi(v.c_str()) != 0); }
        else if (k == "RenderVKDlssFullResSignalsMode") { out.renderVKDlssFullResSignals = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10)); }
        else if (k == "RenderVKDlssRayReconstruction")  { out.renderVKDlssRR = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10)); }
        else if (k == "RenderVKTextureCompression")  { out.renderVKTexCompression = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10)); }
        else if (k == "RenderVKTAAMipBias")          { out.renderVKTAAMipBias = static_cast<float>(std::atof(v.c_str())); }
        else if (k == "RenderVKRTShadowMaskScale")   { out.renderVKRTShadowMaskScale = static_cast<float>(std::atof(v.c_str())); }
    }
    return sawActive && out.active;
}

bool saveSnapshot(const SavedSnapshot& s)
{
    std::wstring path = getSnapshotPath();
    std::wstring tmp  = path + L".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out.is_open()) return false;
        out << "active=" << (s.active ? 1 : 0) << "\n";
        out << "RenderVKUpscaler=" << s.renderVKUpscaler << "\n";
        out << "RenderVKGI=" << s.renderVKGI << "\n";
        out << "RenderVKRTReflections=" << s.renderVKRTReflections << "\n";
        out << "RenderVKAOMethod=" << s.renderVKAOMethod << "\n";
        out << "RenderVKAOHalfRes=" << (s.renderVKAOHalfRes ? 1 : 0) << "\n";
        out << "RenderDeferredSSAO=" << (s.renderDeferredSSAO ? 1 : 0) << "\n";
        out << "RenderVKRTMirrors=" << (s.renderVKRTMirrors ? 1 : 0) << "\n";
        out << "RenderVKDlssFullResSignalsMode=" << s.renderVKDlssFullResSignals << "\n";
        out << "RenderVKDlssRayReconstruction=" << s.renderVKDlssRR << "\n";
        out << "RenderVKTextureCompression=" << s.renderVKTexCompression << "\n";
        out << "RenderVKTAAMipBias=" << s.renderVKTAAMipBias << "\n";
        out << "RenderVKRTShadowMaskScale=" << s.renderVKRTShadowMaskScale << "\n";
    }
    MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    return true;
}

void clearSnapshotFile()
{
    std::wstring path = getSnapshotPath();
    DeleteFileW(path.c_str());
}

void applyMaxDlssState(bool enabled)
{
    if (g_inApply.exchange(true, std::memory_order_acq_rel))
        return;

    if (enabled)
    {
        SavedSnapshot existing{};
        const bool alreadyActive = loadSnapshot(existing);
        if (!alreadyActive)
        {
            SavedSnapshot snap{};
            snap.active                     = true;
            snap.renderVKUpscaler           = getU32("RenderVKUpscaler");
            snap.renderVKGI                 = getU32("RenderVKGI");
            snap.renderVKRTReflections      = getU32("RenderVKRTReflections");
            snap.renderVKAOMethod           = getU32("RenderVKAOMethod");
            snap.renderVKAOHalfRes          = getBool("RenderVKAOHalfRes");
            snap.renderDeferredSSAO         = getBool("RenderDeferredSSAO");
            snap.renderVKRTMirrors          = getBool("RenderVKRTMirrors");
            snap.renderVKDlssFullResSignals = getU32("RenderVKDlssFullResSignalsMode");
            snap.renderVKDlssRR             = getU32("RenderVKDlssRayReconstruction");
            snap.renderVKTexCompression     = getU32("RenderVKTextureCompression");
            snap.renderVKTAAMipBias         = getF32("RenderVKTAAMipBias");
            snap.renderVKRTShadowMaskScale  = getF32("RenderVKRTShadowMaskScale");
            saveSnapshot(snap);
            logFmt(0, "[MaxDLSS] Saved previous settings (Upscaler=%u GI=%u RTRefl=%u AO=%u HalfAO=%d Mirrors=%d FullRes=%u RR=%u TexComp=%u MipBias=%.2f RTShadowScale=%.2f)",
                   snap.renderVKUpscaler, snap.renderVKGI, snap.renderVKRTReflections, snap.renderVKAOMethod,
                   snap.renderVKAOHalfRes ? 1 : 0, snap.renderVKRTMirrors ? 1 : 0,
                   snap.renderVKDlssFullResSignals, snap.renderVKDlssRR,
                   snap.renderVKTexCompression, snap.renderVKTAAMipBias,
                   snap.renderVKRTShadowMaskScale);
        }

        // If user is not already on a DLSS mode (7..11), enable DLSS DLAA (7).
        // If they already selected DLSS Quality / Balanced / etc., respect it.
        const uint32_t curUp = getU32("RenderVKUpscaler");
        if (curUp < 7 || curUp > 11)
        {
            setU32("RenderVKUpscaler", 7);
        }
        setU32("RenderVKGI", 3);
        setU32("RenderVKRTReflections", 1);
        setBool("RenderDeferredSSAO", true);
        setU32("RenderVKAOMethod", 2);
        setBool("RenderVKAOHalfRes", false);
        setBool("RenderVKRTMirrors", true);
        setU32("RenderVKDlssFullResSignalsMode", 1);
        setU32("RenderVKDlssRayReconstruction", 2);
        setU32("RenderVKTextureCompression", 1);
        setF32("RenderVKTAAMipBias", -0.75f);
        setF32("RenderVKRTShadowMaskScale", 1.0f);

        logMsg(0, "[MaxDLSS] Enabled Max DLSS (RT GI=3, RT Reflections=1, Full-Res RTAO, RT Mirrors, Full-Res RT Shadows, Full-Res DLSS Signals=On, RR=Auto, BC7 HQ, MipBias=-0.75)");
    }
    else
    {
        SavedSnapshot snap{};
        if (loadSnapshot(snap))
        {
            setU32("RenderVKUpscaler", snap.renderVKUpscaler);
            setU32("RenderVKGI", snap.renderVKGI);
            setU32("RenderVKRTReflections", snap.renderVKRTReflections);
            setU32("RenderVKAOMethod", snap.renderVKAOMethod);
            setBool("RenderVKAOHalfRes", snap.renderVKAOHalfRes);
            setBool("RenderDeferredSSAO", snap.renderDeferredSSAO);
            setBool("RenderVKRTMirrors", snap.renderVKRTMirrors);
            setU32("RenderVKDlssFullResSignalsMode", snap.renderVKDlssFullResSignals);
            setU32("RenderVKDlssRayReconstruction", snap.renderVKDlssRR);
            setU32("RenderVKTextureCompression", snap.renderVKTexCompression);
            setF32("RenderVKTAAMipBias", snap.renderVKTAAMipBias);
            setF32("RenderVKRTShadowMaskScale", snap.renderVKRTShadowMaskScale);
            clearSnapshotFile();
            logFmt(0, "[MaxDLSS] Disabled Max DLSS -> reverted settings (Upscaler=%u GI=%u RTRefl=%u AO=%u HalfAO=%d Mirrors=%d FullRes=%u RR=%u TexComp=%u MipBias=%.2f RTShadowScale=%.2f)",
                   snap.renderVKUpscaler, snap.renderVKGI, snap.renderVKRTReflections, snap.renderVKAOMethod,
                   snap.renderVKAOHalfRes ? 1 : 0, snap.renderVKRTMirrors ? 1 : 0,
                   snap.renderVKDlssFullResSignals, snap.renderVKDlssRR,
                   snap.renderVKTexCompression, snap.renderVKTAAMipBias,
                   snap.renderVKRTShadowMaskScale);
        }
    }

    g_inApply.store(false, std::memory_order_release);
}

// Pure SEH wrapper (no C++ objects with destructors in this frame)
bool isMaxDlssControlSEH(void* self)
{
    __try
    {
        if (!self) return false;
        const auto* name = reinterpret_cast<const MsvcString*>(static_cast<const uint8_t*>(self) + 0x10);
        if (name->mysize != 17) return false; // strlen("SlipstreamMaxDLSS") == 17
        const char* p = name->c_str();
        if (!p) return false;
        return std::memcmp(p, "SlipstreamMaxDLSS", 17) == 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

void onMaxDlssChangedSEH()
{
    __try
    {
        bool enabled = getBool("SlipstreamMaxDLSS");
        applyMaxDlssState(enabled);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        g_inApply.store(false, std::memory_order_release);
    }
}

void __fastcall Hook_LLControlVariable_setValue(void* self, const void* newVal, bool savedVal, bool fireSignal)
{
    g_origCtrlVarSetVal(self, newVal, savedVal, fireSignal);

    if (!fireSignal || g_shuttingDown.load(std::memory_order_relaxed) || g_inApply.load(std::memory_order_relaxed))
        return;

    if (isMaxDlssControlSEH(self))
    {
        onMaxDlssChangedSEH();
    }
}

// -----------------------------------------------------------------------------
// Minimal x64 inline detour helper (copies exact prologue bytes without RIP-rel)
// -----------------------------------------------------------------------------
void* installInlineDetour(uint8_t* targetFn, void* hookFn, size_t copyBytes,
                          const uint8_t* expectedPrologue, size_t expectedLen)
{
    if (!targetFn || !hookFn || copyBytes < 12) return nullptr;
    if (expectedPrologue && expectedLen > 0)
    {
        if (std::memcmp(targetFn, expectedPrologue, expectedLen) != 0)
            return nullptr;
    }

    uint8_t* tramp = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return nullptr;

    std::memcpy(tramp, targetFn, copyBytes);
    uint64_t backAddr = reinterpret_cast<uint64_t>(targetFn + copyBytes);
    tramp[copyBytes + 0] = 0x48;
    tramp[copyBytes + 1] = 0xB8;
    std::memcpy(tramp + copyBytes + 2, &backAddr, 8);
    tramp[copyBytes + 10] = 0xFF;
    tramp[copyBytes + 11] = 0xE0;

    DWORD oldProt = 0;
    if (!VirtualProtect(targetFn, copyBytes, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return nullptr;
    }

    uint8_t patch[32];
    std::memset(patch, 0x90, sizeof(patch));
    uint64_t hookAddr = reinterpret_cast<uint64_t>(hookFn);
    patch[0] = 0x48;
    patch[1] = 0xB8;
    std::memcpy(patch + 2, &hookAddr, 8);
    patch[10] = 0xFF;
    patch[11] = 0xE0;
    std::memcpy(targetFn, patch, copyBytes);

    DWORD dummy = 0;
    VirtualProtect(targetFn, copyBytes, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), targetFn, copyBytes);
    return tramp;
}

bool resolveAndHookMaxDlssSEH()
{
    __try
    {
        uint8_t* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        if (!base) return false;

        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

        g_pSavedSettings = base + slip_rvas::RVA_SAVED_SETTINGS;
        g_fnGetBOOL      = reinterpret_cast<FnControlGetBOOL>(base + slip_rvas::RVA_CTRL_GET_BOOL);
        g_fnGetU32       = reinterpret_cast<FnControlGetU32> (base + slip_rvas::RVA_CTRL_GET_U32);
        g_fnGetF32       = reinterpret_cast<FnControlGetF32> (base + slip_rvas::RVA_CTRL_GET_F32);
        g_fnSetBOOL      = reinterpret_cast<FnControlSetBOOL>(base + slip_rvas::RVA_CTRL_SET_BOOL);
        g_fnSetU32       = reinterpret_cast<FnControlSetU32> (base + slip_rvas::RVA_CTRL_SET_U32);
        g_fnSetF32       = reinterpret_cast<FnControlSetF32> (base + slip_rvas::RVA_CTRL_SET_F32);

        // LLControlVariable::setValue (15 bytes, zero RIP-rel)
        static const uint8_t kExpSetVal[15] = {
            0x55, 0x41, 0x56, 0x56, 0x57, 0x53,
            0x48, 0x83, 0xEC, 0x60,
            0x48, 0x8D, 0x6C, 0x24, 0x60
        };
        g_origCtrlVarSetVal = reinterpret_cast<FnCtrlVarSetVal>(
            installInlineDetour(base + slip_rvas::RVA_CTRL_VAR_SET_VALUE,
                                reinterpret_cast<void*>(&Hook_LLControlVariable_setValue),
                                15, kExpSetVal, sizeof(kExpSetVal)));

        return g_origCtrlVarSetVal != nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

} // namespace

void initMaxDlssToggle(LogFn logFn)
{
    g_logFn = logFn;
    static std::once_flag s_initOnce;
    std::call_once(s_initOnce, []() {
        bool ok = resolveAndHookMaxDlssSEH();
        logMsg(0, ok ? "[MaxDLSS] Hooked LLControlVariable::setValue for 'Max DLSS' toggle"
                     : "[MaxDLSS] Warning: failed to hook LLControlVariable::setValue");
    });
}

void shutdownMaxDlssToggle()
{
    g_shuttingDown.store(true, std::memory_order_release);
}

} // namespace max_dlss

#else
namespace max_dlss
{
void initMaxDlssToggle(LogFn) {}
void shutdownMaxDlssToggle() {}
} // namespace max_dlss
#endif
