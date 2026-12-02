#include "media_autoplay_split.h"
#include "viewer_rvas.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace media_split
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

using FnControlGetBOOL        = bool(__fastcall*)(void* savedSettings, const SLStringView* name);
using FnIsAutoPlayable        = bool(__fastcall*)(void* self, bool ignoreHudSetting);
using FnOptionallyStartMusic  = void(__fastcall*)(void* a1, void* a2, void* a3, uint64_t a4);

uint8_t*                g_exeBase                   = nullptr;
void*                   g_pSavedSettings            = nullptr;
FnControlGetBOOL        g_fnGetBOOL                 = nullptr;
void**                  g_ppMusicAutoPlayCtrl       = nullptr; // base + 0xDF1CAF8 (LLCachedControl<S32> ParcelMediaAutoPlayEnable)
FnIsAutoPlayable        g_origIsAutoPlayable        = nullptr;
FnOptionallyStartMusic  g_origOptionallyStartMusic  = nullptr;

bool getBool(const char* name, bool fallback)
{
    if (!g_pSavedSettings || !g_fnGetBOOL) return fallback;
    __try
    {
        SLStringView sv{name, std::strlen(name)};
        return g_fnGetBOOL(g_pSavedSettings, &sv);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return fallback;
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

// Check if LLViewerMediaImpl is attached to a HUD object (matches LLViewerMediaImpl::isAutoPlayable)
bool isImplOnHudSEH(void* self, bool ignoreHudSetting)
{
    if (ignoreHudSetting) return true;
    __try
    {
        if (!self) return false;
        // mObjectList std::list<LLViewerObject*> head node at [self + 0x268]
        struct ListNode
        {
            ListNode* next;
            ListNode* prev;
            void*     obj;
        };
        ListNode* head = *reinterpret_cast<ListNode**>(static_cast<uint8_t*>(self) + 0x268);
        if (!head) return false;
        int guard = 0;
        for (ListNode* cur = head->next; cur && cur != head && guard < 128; cur = cur->next, ++guard)
        {
            void* obj = cur->obj;
            if (!obj) continue;
            void** vt = *reinterpret_cast<void***>(obj);
            using FnIsHUD = bool(__fastcall*)(void*);
            if (reinterpret_cast<FnIsHUD>(vt[0x138 / 8])(obj))
                return true;
        }
        return false;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// Hook 1: LLViewerMediaImpl::isAutoPlayable(bool ignore_hud_setting) at 0x1F40FE0
// Keeps every Media on a Prim (MOAP) object click-to-activate whenever SlipstreamAutoPlayPrimMedia is false.
bool __fastcall Hook_IsAutoPlayable(void* self, bool ignoreHudSetting)
{
    if (!g_origIsAutoPlayable) return false;

    if (getBool("SlipstreamAutoPlayPrimMedia", false))
    {
        return g_origIsAutoPlayable(self, ignoreHudSetting);
    }

    // Prim media auto-play is disabled: only allow HUD auto-play if the user explicitly enabled MediaAutoPlayHuds.
    if (getBool("MediaAutoPlayHuds", false) && isImplOnHudSEH(self, ignoreHudSetting))
    {
        return g_origIsAutoPlayable(self, ignoreHudSetting);
    }

    return false;
}

// Helper to run optionallyStartMusic with temporary S32 override on cached ParcelMediaAutoPlayEnable
void callOptionallyStartMusicWithOverrideSEH(void* a1, void* a2, void* a3, uint64_t a4)
{
    __try
    {
        void* ctrl = g_ppMusicAutoPlayCtrl ? *g_ppMusicAutoPlayCtrl : nullptr;
        if (!ctrl)
        {
            // First call since login: let original initialize the static LLCachedControl<S32>
            g_origOptionallyStartMusic(a1, a2, a3, a4);
            ctrl = g_ppMusicAutoPlayCtrl ? *g_ppMusicAutoPlayCtrl : nullptr;
            if (!ctrl) return;

            int32_t* pVal = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(ctrl) + 0x48);
            if (*pVal == 0)
            {
                *pVal = 1; // Temporarily treat ParcelMediaAutoPlayEnable as Always (1) for parcel music only
                g_origOptionallyStartMusic(a1, a2, a3, a4);
                *pVal = 0;
            }
            return;
        }

        int32_t* pVal = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(ctrl) + 0x48);
        int32_t oldVal = *pVal;
        if (oldVal == 0)
        {
            *pVal = 1;
            g_origOptionallyStartMusic(a1, a2, a3, a4);
            *pVal = oldVal;
        }
        else
        {
            g_origOptionallyStartMusic(a1, a2, a3, a4);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        g_origOptionallyStartMusic(a1, a2, a3, a4);
    }
}

// Hook 2: LLViewerParcelMgr::optionallyStartMusic(...) at 0x2095320
// Allows parcel music streams to auto-play even when ParcelMediaAutoPlayEnable is Never (0).
void __fastcall Hook_OptionallyStartMusic(void* a1, void* a2, void* a3, uint64_t a4)
{
    if (!g_origOptionallyStartMusic) return;

    if (!getBool("SlipstreamAutoPlayMusic", true))
    {
        g_origOptionallyStartMusic(a1, a2, a3, a4);
        return;
    }

    callOptionallyStartMusicWithOverrideSEH(a1, a2, a3, a4);
}

bool resolveAndHookSEH()
{
    __try
    {
        uint8_t* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        if (!base) return false;

        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

        g_exeBase             = base;
        g_pSavedSettings      = base + slip_rvas::RVA_SAVED_SETTINGS;
        g_fnGetBOOL           = reinterpret_cast<FnControlGetBOOL>(base + slip_rvas::RVA_CTRL_GET_BOOL);
        g_ppMusicAutoPlayCtrl = reinterpret_cast<void**>(base + slip_rvas::RVA_MUSIC_AUTOPLAY_CTRL_PTR);

        // Hook 1: LLViewerMediaImpl::isAutoPlayable (19-byte prologue)
        static const uint8_t kExpIsAutoPlayable[21] = {
            0x55, 0x41, 0x56, 0x56, 0x57, 0x53,
            0x48, 0x81, 0xEC, 0xA0, 0x00, 0x00, 0x00,
            0x48, 0x8D, 0xAC, 0x24, 0x80, 0x00, 0x00, 0x00
        };
        g_origIsAutoPlayable = reinterpret_cast<FnIsAutoPlayable>(
            installInlineDetour(base + slip_rvas::RVA_MEDIA_IS_AUTO_PLAYABLE, reinterpret_cast<void*>(&Hook_IsAutoPlayable),
                                sizeof(kExpIsAutoPlayable), kExpIsAutoPlayable, sizeof(kExpIsAutoPlayable)));

        // Hook 2: LLViewerParcelMgr::optionallyStartMusic (19-byte prologue)
        static const uint8_t kExpOptMusic[19] = {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53,
            0x48, 0x81, 0xEC, 0x98, 0x01, 0x00, 0x00
        };
        g_origOptionallyStartMusic = reinterpret_cast<FnOptionallyStartMusic>(
            installInlineDetour(base + slip_rvas::RVA_PARCEL_OPTIONALLY_START_MUSIC, reinterpret_cast<void*>(&Hook_OptionallyStartMusic),
                                sizeof(kExpOptMusic), kExpOptMusic, sizeof(kExpOptMusic)));

        return g_origIsAutoPlayable != nullptr && g_origOptionallyStartMusic != nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}
} // namespace

void initMediaAutoPlaySplit(LogFn logFn)
{
    g_logFn = logFn;
    static std::once_flag s_once;
    std::call_once(s_once, []() {
        bool ok = resolveAndHookSEH();
        logMsg(ok ? 2 /*INFO*/ : 1 /*WARN*/,
               ok ? "[MediaAutoPlaySplit] Active: Parcel music auto-plays independently; MOAP is click-to-activate"
                  : "[MediaAutoPlaySplit] Warning: failed to hook media autoplay functions");
    });
}

void shutdownMediaAutoPlaySplit()
{
}

} // namespace media_split

#endif // _WIN32
