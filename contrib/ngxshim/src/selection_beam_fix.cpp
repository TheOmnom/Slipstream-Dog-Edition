#include "selection_beam_fix.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "viewer_rvas.h"

#include <cstdint>
#include <cstring>
#include <mutex>

namespace sel_beam
{
namespace
{

LogFn g_logFn = nullptr;

void logMsg(int level, const char* msg)
{
    if (g_logFn && msg)
        g_logFn(level, msg);
}

struct SLStringView
{
    const char* data;
    size_t      size;
};

using FnControlGetBOOL = bool(__fastcall*)(void* savedSettings, const SLStringView* name);
using FnSendEffects    = void(__fastcall*)(void* hudManager);

void*            g_pSavedSettings  = nullptr;
FnControlGetBOOL g_fnGetBOOL       = nullptr;
FnSendEffects    g_origSendEffects = nullptr;

bool getSendSelectionBeamEnabledSEH()
{
    if (!g_pSavedSettings || !g_fnGetBOOL) return true;
    __try
    {
        static const char kSettingName[] = "SendSelectionBeam";
        SLStringView sv{kSettingName, sizeof(kSettingName) - 1};
        return g_fnGetBOOL(g_pSavedSettings, &sv);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return true;
    }
}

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
        VirtualAlloc(nullptr, copyBytes + 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return nullptr;

    std::memcpy(tramp, targetFn, copyBytes);

    uintptr_t resumeAddr = reinterpret_cast<uintptr_t>(targetFn + copyBytes);
    tramp[copyBytes + 0] = 0xFF;
    tramp[copyBytes + 1] = 0x25;
    tramp[copyBytes + 2] = 0x00;
    tramp[copyBytes + 3] = 0x00;
    tramp[copyBytes + 4] = 0x00;
    tramp[copyBytes + 5] = 0x00;
    std::memcpy(tramp + copyBytes + 6, &resumeAddr, 8);
    FlushInstructionCache(GetCurrentProcess(), tramp, copyBytes + 16);

    DWORD oldProt = 0;
    if (!VirtualProtect(targetFn, copyBytes, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return nullptr;
    }

    uintptr_t hookAddr = reinterpret_cast<uintptr_t>(hookFn);
    uint8_t patch[32];
    std::memset(patch, 0x90, sizeof(patch));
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

void filterBeamEffectsSEH(void* hudManager)
{
    __try
    {
        if (!hudManager) return;

        auto* mgr = static_cast<uint8_t*>(hudManager);
        uint8_t** begin = *reinterpret_cast<uint8_t***>(mgr + 0x50);
        uint8_t** end   = *reinterpret_cast<uint8_t***>(mgr + 0x58);
        if (!begin || end <= begin) return;
        const ptrdiff_t count = end - begin;
        if (count > 4096) return;

        // Avoid touching gSavedSettings unless at least one effect is actually pending send.
        bool anyPending = false;
        for (ptrdiff_t i = 0; i < count; ++i)
        {
            uint8_t* hep = begin[i];
            if (hep && hep[0x60] != 0 && hep[0x61] != 0)
            {
                anyPending = true;
                break;
            }
        }
        if (!anyPending) return;

        if (getSendSelectionBeamEnabledSEH()) return;

        // Suppress BEAM(7), POINT(9), SPHERE(11), SPIRAL(12), EDIT(13), and non-clear POINTAT(15).
        // Let POINTAT_TARGET_CLEAR(3) pass so turning SendSelectionBeam off mid-edit clears existing server state.
        for (ptrdiff_t i = 0; i < count; ++i)
        {
            uint8_t* hep = begin[i];
            if (!hep) continue;
            if (hep[0x60] == 0 || hep[0x61] == 0) continue;

            const uint8_t type = hep[0x18];
            if (type == 7 || type == 9 || type == 11 || type == 12 || type == 13)
            {
                hep[0x60] = 0;
            }
            else if (type == 15)
            {
                const int32_t ptType = *reinterpret_cast<const int32_t*>(hep + 0x68);
                if (ptType == 1 || ptType == 2)
                    hep[0x60] = 0;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

void __fastcall Hook_LLHUDManager_sendEffects(void* hudManager)
{
    filterBeamEffectsSEH(hudManager);
    if (g_origSendEffects)
        g_origSendEffects(hudManager);
}

uint8_t* findSendEffectsDynamicSEH(uint8_t* base, const IMAGE_NT_HEADERS64* nt)
{
    uint8_t *textStart = nullptr, *textEnd = nullptr;
    uint8_t *rdataStart = nullptr, *rdataEnd = nullptr;
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
    {
        char nm[9] = {};
        std::memcpy(nm, sec[i].Name, 8);
        if (std::strcmp(nm, ".text") == 0)
        {
            textStart = base + sec[i].VirtualAddress;
            textEnd   = textStart + sec[i].Misc.VirtualSize;
        }
        else if (std::strcmp(nm, ".rdata") == 0)
        {
            rdataStart = base + sec[i].VirtualAddress;
            rdataEnd   = rdataStart + sec[i].Misc.VirtualSize;
        }
    }
    if (!textStart || !rdataStart) return nullptr;

    static const char kNeedle[] = "Trying to send dead effect!";
    uint8_t* strPtr = nullptr;
    for (uint8_t* p = rdataStart; p + sizeof(kNeedle) <= rdataEnd; ++p)
    {
        if (std::memcmp(p, kNeedle, sizeof(kNeedle)) == 0)
        {
            strPtr = p;
            break;
        }
    }
    if (!strPtr) return nullptr;

    for (uint8_t* p = textStart + 16; p + 16 < textEnd; ++p)
    {
        if ((p[0] == 0x48 || p[0] == 0x4C) && p[1] == 0x8D && (p[2] & 0xC7) == 0x05)
        {
            const int32_t disp = *reinterpret_cast<const int32_t*>(p + 3);
            if (p + 7 + disp != strPtr) continue;
            DWORD64 imgBase = 0;
            PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(p), &imgBase, nullptr);
            if (rf && rf->BeginAddress)
                return reinterpret_cast<uint8_t*>(imgBase + rf->BeginAddress);
        }
    }
    return nullptr;
}

bool resolveAndHookSelectionBeamSEH()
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

        // LLHUDManager::sendEffects at slip_rvas::RVA_HUD_SEND_EFFECTS (19-byte prologue, zero RIP-rel)
        static const uint8_t kExpSendEffects[19] = {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53,
            0x48, 0x81, 0xEC, 0x48, 0x01, 0x00, 0x00
        };
        uint8_t* target = base + slip_rvas::RVA_HUD_SEND_EFFECTS;
        if (std::memcmp(target, kExpSendEffects, sizeof(kExpSendEffects)) != 0)
        {
            target = findSendEffectsDynamicSEH(base, nt);
            if (!target) return false;
        }

        g_origSendEffects = reinterpret_cast<FnSendEffects>(
            installInlineDetour(target, reinterpret_cast<void*>(&Hook_LLHUDManager_sendEffects),
                                12, kExpSendEffects, 12));

        return g_origSendEffects != nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

} // namespace

void initSelectionBeamFix(LogFn logFn)
{
    g_logFn = logFn;
    static std::once_flag s_once;
    std::call_once(s_once, []() {
        bool ok = resolveAndHookSelectionBeamSEH();
        logMsg(ok ? 2 : 1,
               ok ? "[SelectionBeamFix] Active: SendSelectionBeam=Off also blocks EDIT, SPIRAL, and POINTAT broadcast"
                  : "[SelectionBeamFix] Warning: failed to hook LLHUDManager::sendEffects");
    });
}

void shutdownSelectionBeamFix()
{
}

} // namespace sel_beam

#else

namespace sel_beam
{
void initSelectionBeamFix(LogFn) {}
void shutdownSelectionBeamFix() {}
} // namespace sel_beam

#endif // _WIN32
