#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include "friend_im_glow.h"
#include "viewer_rvas.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string_view>

namespace friend_glow {
namespace {

LogFn g_logFn = nullptr;
void glowLog(int level, const char* msg)
{
    if (g_logFn) g_logFn(level, msg);
}

std::atomic<bool> g_shuttingDown{false};
std::atomic<bool> g_ensuredFlashSetting{false};

// -----------------------------------------------------------------------------
// ABI-compatible Second Life / MSVC x64 Release types (Slipstream 1.6.0.24)
// -----------------------------------------------------------------------------
struct GlowUUID
{
    uint8_t b[16]{};

    bool isNull() const
    {
        for (int i = 0; i < 16; ++i)
            if (b[i] != 0) return false;
        return true;
    }
};

struct SLStringView
{
    const char* data;
    size_t      size;
};

struct MsvcStdString
{
    union
    {
        char        buf[16];
        const char* ptr;
    };
    size_t size;
    size_t cap;

    const char* data() const { return (cap >= 16) ? ptr : buf; }
    std::string_view view() const
    {
        if (size > 4096) return {};
        return std::string_view(data(), size);
    }
};

// MSVC x64 std::_Tree_node<std::pair<const LLUUID, LLIMSession*>>
struct SessionMapNode
{
    SessionMapNode* left;     // +0x00
    SessionMapNode* parent;   // +0x08
    SessionMapNode* right;    // +0x10
    char            color;    // +0x18
    uint8_t         isNil;    // +0x19 (1 on _Myhead sentinel, 0 on valid nodes)
    uint8_t         pad[6];   // +0x1A..0x1F
    GlowUUID        key;      // +0x20..0x2F (session_id)
    void*           val;      // +0x30..0x37 (LLIMSession*)
};

// -----------------------------------------------------------------------------
// Resolved SlipstreamViewer.exe (1.6.0.24 / e6107ec629) functions & globals
// -----------------------------------------------------------------------------
using FnViewDraw              = void(__fastcall*)(void* self);
using FnIMModelGetInstance    = void*(__fastcall*)();
using FnFindIMSession         = void*(__fastcall*)(void* imModel, const GlowUUID* sessionId);
using FnSendNoUnreadMessages  = void(__fastcall*)(void* imModel, const GlowUUID* sessionId);
using FnGetBuddyInfo          = const void*(__fastcall*)(void* avatarTracker, const GlowUUID* buddyId);
using FnIMContainerFindInst   = void*(__fastcall*)();
using FnFindConversation      = void*(__fastcall*)(const GlowUUID* sessionId);
using FnIsConvVisible         = bool(__fastcall*)(void* imContainer, const GlowUUID* sessionId);
using FnFloaterIsVisible      = bool(__fastcall*)(void* floater);
using FnFloaterOnRetainedDirty= void(__fastcall*)(void* floater);
using FnGlRect2dColor         = void(__fastcall*)(int32_t left, int32_t top, int32_t right, int32_t bottom, const float* color4, bool filled);
using FnControlSetBOOL        = void(__fastcall*)(void* savedSettings, const SLStringView* name, bool val);

void*                    g_pSavedSettings          = nullptr;
void*                    g_pAvatarTracker          = nullptr;
FnControlSetBOOL         g_fnSetBOOL               = nullptr;
FnIMModelGetInstance     g_fnIMModelGetInstance    = nullptr;
FnFindIMSession          g_fnFindIMSession         = nullptr;
FnSendNoUnreadMessages   g_fnSendNoUnreadMessages  = nullptr;
FnGetBuddyInfo           g_fnGetBuddyInfo          = nullptr;
FnIMContainerFindInst    g_fnIMContainerFindInst   = nullptr;
FnFindConversation       g_fnFindConversation      = nullptr;
FnIsConvVisible          g_fnIsConvVisible         = nullptr;
FnFloaterIsVisible       g_fnFloaterIsVisible      = nullptr;
FnFloaterOnRetainedDirty g_fnFloaterOnRetainedDirty= nullptr;
FnGlRect2dColor          g_fnGlRect2dColor         = nullptr;

FnViewDraw               g_origConvSessionDraw     = nullptr;
FnViewDraw               g_origLLButtonDraw        = nullptr;

// Cached per-frame result so checking unread friend IMs costs almost zero
uint64_t g_cachedCheckTick   = 0;
bool     g_cachedAnyUnread   = false;

// -----------------------------------------------------------------------------
// Helpers on Slipstream UI & IM objects
// -----------------------------------------------------------------------------
bool floaterHasFocus(void* floater)
{
    if (!floater) return false;
    // LLFloater inherits LLFocusableElement at +0x08; slot 2 (+0x10) is virtual bool hasFocus() const
    void* focusable = static_cast<uint8_t*>(floater) + 0x08;
    void** fvt = *reinterpret_cast<void***>(focusable);
    if (!fvt || !fvt[0x10 / 8]) return false;
    using FnHasFocus = bool(__fastcall*)(const void*);
    return reinterpret_cast<FnHasFocus>(fvt[0x10 / 8])(focusable);
}

void markFloaterAnimating(void* floater)
{
    if (!floater) return;
    if (g_fnFloaterOnRetainedDirty)
    {
        g_fnFloaterOnRetainedDirty(floater);
    }
    // Also directly set mRetained->dirty = true ([floater + 0x458] -> +0xA9) in case sRetainedDirtyMute > 0 during capture
    uint8_t* retained = *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(floater) + 0x458);
    if (retained)
    {
        retained[0xA9] = 1;
    }
}

bool isSessionUnreadFromFriend(void* imModel, void* imBox, const GlowUUID* sessionId, void* session)
{
    if (!session || !sessionId || sessionId->isNull()) return false;

    // LLIMSession::mParticipantUnreadMessageCount at +0xE0 (shifted +8 by RemoteTyping in 1.7.0.34)
    const int32_t unread = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(session) + 0xE0);
    if (unread <= 0) return false;

    // LLIMSession::mSessionType at +0x4C (0 == P2P_SESSION)
    const int32_t sessionType = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(session) + 0x4C);
    if (sessionType != 0) return false;

    // LLIMSession::mOtherParticipantID at +0x50
    const GlowUUID* otherId = reinterpret_cast<const GlowUUID*>(static_cast<const uint8_t*>(session) + 0x50);
    if (otherId->isNull() || !g_pAvatarTracker || !g_fnGetBuddyInfo || !g_fnGetBuddyInfo(g_pAvatarTracker, otherId))
        return false;

    // If this exact friend's conversation floater is visible AND focused, clear unread count immediately
    void* convFloater = g_fnFindConversation ? g_fnFindConversation(sessionId) : nullptr;
    if (imBox && convFloater && g_fnIsConvVisible && g_fnIsConvVisible(imBox, sessionId) && floaterHasFocus(convFloater))
    {
        if (imModel && g_fnSendNoUnreadMessages)
        {
            g_fnSendNoUnreadMessages(imModel, sessionId);
        }
        return false;
    }

    return true;
}

bool queryAnyUnreadFriendIM()
{
    if (!g_fnIMModelGetInstance || !g_fnGetBuddyInfo) return false;

    // Ensure NotificationFriendIMFlashConversation is true once on the main thread
    if (!g_ensuredFlashSetting.load(std::memory_order_relaxed))
    {
        if (g_pSavedSettings && g_fnSetBOOL)
        {
            static constexpr char kKey[] = "NotificationFriendIMFlashConversation";
            SLStringView sv{kKey, sizeof(kKey) - 1};
            g_fnSetBOOL(g_pSavedSettings, &sv, true);
            g_ensuredFlashSetting.store(true, std::memory_order_relaxed);
        }
    }

    void* imModel = g_fnIMModelGetInstance();
    if (!imModel) return false;

    void* imBox = g_fnIMContainerFindInst ? g_fnIMContainerFindInst() : nullptr;

    // Walk LLIMModel::mId2SessionMap red-black tree at [imModel + 0x50]
    SessionMapNode* head = *reinterpret_cast<SessionMapNode**>(static_cast<uint8_t*>(imModel) + 0x50);
    if (!head) return false;

    SessionMapNode* node = head->left; // begin()
    int guard = 0;
    while (node && node != head && node->isNil == 0 && guard++ < 512)
    {
        if (isSessionUnreadFromFriend(imModel, imBox, &node->key, node->val))
        {
            markFloaterAnimating(imBox);
            return true;
        }

        // Standard MSVC std::_Tree in-order increment
        SessionMapNode* r = node->right;
        if (r && r->isNil == 0)
        {
            node = r;
            while (node->left && node->left->isNil == 0 && guard++ < 512)
                node = node->left;
        }
        else
        {
            SessionMapNode* p = node->parent;
            while (p && p->isNil == 0 && node == p->right && guard++ < 512)
            {
                node = p;
                p = p->parent;
            }
            node = p;
        }
    }

    return false;
}

// -----------------------------------------------------------------------------
// Smooth Multi-Ring Pulsing Glow Renderer (60-154 FPS breathing wave)
// -----------------------------------------------------------------------------
float currentPulseWave()
{
    // Smooth 1.35 Hz cosine breathing cycle in [0.0 .. 1.0]
    const double t = static_cast<double>(GetTickCount64()) * 0.001;
    const float phase = static_cast<float>(t * 6.283185307179586 * 1.35);
    return 0.5f - 0.5f * std::cos(phase);
}

void drawPulsingGlowBox(int32_t left, int32_t top, int32_t right, int32_t bottom)
{
    if (!g_fnGlRect2dColor) return;
    if (right - left < 6 || top - bottom < 6) return;

    const float w = currentPulseWave();

    // Warm luminous amber-gold palette (classic SL/Firestorm unread IM glow, vivid on Slipstream dark navy)
    // 1. Soft breathing interior sheen so text & icon stay 100% sharp and readable
    const float fillCol[4]  = {1.00f, 0.68f, 0.14f, 0.06f + 0.18f * w};
    g_fnGlRect2dColor(left + 1, top - 1, right - 1, bottom + 1, fillCol, true);

    // 2. Outer halo ring (1px outside when unclipped)
    const float outerCol[4] = {1.00f, 0.60f, 0.08f, 0.18f + 0.50f * w};
    g_fnGlRect2dColor(left - 1, top + 1, right + 1, bottom - 1, outerCol, false);

    // 3. Primary bright rim
    const float rimCol[4]   = {1.00f, 0.82f, 0.28f, 0.38f + 0.62f * w};
    g_fnGlRect2dColor(left, top, right, bottom, rimCol, false);

    // 4. Inner feathered glow rings (3px soft falloff inward)
    const float in1Col[4]   = {1.00f, 0.72f, 0.18f, 0.24f + 0.52f * w};
    g_fnGlRect2dColor(left + 1, top - 1, right - 1, bottom + 1, in1Col, false);

    if (right - left >= 10 && top - bottom >= 10)
    {
        const float in2Col[4] = {1.00f, 0.65f, 0.12f, 0.10f + 0.30f * w};
        g_fnGlRect2dColor(left + 2, top - 2, right - 2, bottom + 2, in2Col, false);
    }

    if (right - left >= 14 && top - bottom >= 14)
    {
        const float in3Col[4] = {1.00f, 0.58f, 0.08f, 0.04f + 0.15f * w};
        g_fnGlRect2dColor(left + 3, top - 3, right - 3, bottom + 3, in3Col, false);
    }
}

// -----------------------------------------------------------------------------
// Hook 1: LLConversationViewSession::draw(void* self)
// Draws pulsing glow around individual unread friend conversations in the list.
// -----------------------------------------------------------------------------
void drawConvSessionGlowSEH(void* self)
{
    __try
    {
        if (!self || g_shuttingDown.load(std::memory_order_relaxed)) return;

        // mViewModelItem at [self + 0x1D0]
        void* vmi = *reinterpret_cast<void**>(static_cast<uint8_t*>(self) + 0x1D0);
        if (!vmi) return;

        // vmi->getUUID() at vtable + 0x1F8
        void** vmiVt = *reinterpret_cast<void***>(vmi);
        if (!vmiVt || !vmiVt[0x1F8 / 8]) return;
        using FnGetUUID = const GlowUUID*(__fastcall*)(const void*);
        const GlowUUID* sessionId = reinterpret_cast<FnGetUUID>(vmiVt[0x1F8 / 8])(vmi);
        if (!sessionId || sessionId->isNull()) return;

        void* imModel = g_fnIMModelGetInstance ? g_fnIMModelGetInstance() : nullptr;
        if (!imModel || !g_fnFindIMSession) return;

        void* session = g_fnFindIMSession(imModel, sessionId);
        if (!session) return;

        // mContainer at [self + 0x3F8]
        void* imBox = *reinterpret_cast<void**>(static_cast<uint8_t*>(self) + 0x3F8);
        if (!isSessionUnreadFromFriend(imModel, imBox, sessionId, session))
            return;

        // Keep parent Conversations floater animating smoothly at full FPS while pulsing
        markFloaterAnimating(imBox);

        // Compute session row header rectangle (matches LLFolderViewItem::drawHighlight)
        const uint8_t* b = static_cast<const uint8_t*>(self);
        const int32_t mLeft      = *reinterpret_cast<const int32_t*>(b + 0x8C);
        const int32_t mTop       = *reinterpret_cast<const int32_t*>(b + 0x90);
        const int32_t mRight     = *reinterpret_cast<const int32_t*>(b + 0x94);
        const int32_t mBottom    = *reinterpret_cast<const int32_t*>(b + 0x98);
        const int32_t itemHeight = *reinterpret_cast<const int32_t*>(b + 0x228);

        const int32_t width      = mRight - mLeft;
        const int32_t focusTop   = mTop - mBottom;
        const int32_t focusBot   = (itemHeight > 0 && itemHeight <= focusTop) ? (focusTop - itemHeight) : 0;

        drawPulsingGlowBox(1, focusTop, width - 2, focusBot);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

void __fastcall Hook_LLConversationViewSession_draw(void* self)
{
    g_origConvSessionDraw(self);
    drawConvSessionGlowSEH(self);
}

// -----------------------------------------------------------------------------
// Hook 2: LLButton::draw(void* self)
// Draws pulsing glow around the "Conversations" ("chat") toolbar button whenever
// any friend conversation has unread messages.
// -----------------------------------------------------------------------------
void drawToolbarChatButtonGlowSEH(void* self)
{
    __try
    {
        if (!self || g_shuttingDown.load(std::memory_order_relaxed)) return;

        // Fast-path filter: LLView::getName() const at vtable + 0x68
        void** vt = *reinterpret_cast<void***>(self);
        if (!vt || !vt[0x68 / 8]) return;
        using FnGetName = const MsvcStdString*(__fastcall*)(const void*);
        const MsvcStdString* nameStr = reinterpret_cast<FnGetName>(vt[0x68 / 8])(self);
        if (!nameStr || nameStr->size != 4) return;
        const char* p = nameStr->data();
        if (p[0] != 'c' || p[1] != 'h' || p[2] != 'a' || p[3] != 't') return;

        // Cache unread walk for ~16 ms max so even multiple "chat" buttons cost nothing
        const uint64_t nowTick = GetTickCount64();
        if (nowTick - g_cachedCheckTick >= 8)
        {
            g_cachedCheckTick = nowTick;
            g_cachedAnyUnread = queryAnyUnreadFriendIM();
        }
        if (!g_cachedAnyUnread) return;

        const uint8_t* b = static_cast<const uint8_t*>(self);
        const int32_t mLeft   = *reinterpret_cast<const int32_t*>(b + 0x8C);
        const int32_t mTop    = *reinterpret_cast<const int32_t*>(b + 0x90);
        const int32_t mRight  = *reinterpret_cast<const int32_t*>(b + 0x94);
        const int32_t mBottom = *reinterpret_cast<const int32_t*>(b + 0x98);

        const int32_t width   = mRight - mLeft;
        const int32_t height  = mTop - mBottom;

        drawPulsingGlowBox(0, height, width, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

void __fastcall Hook_LLButton_draw(void* self)
{
    g_origLLButtonDraw(self);
    drawToolbarChatButtonGlowSEH(self);
}

// -----------------------------------------------------------------------------
// Detour Installation
// -----------------------------------------------------------------------------
void* installInlineDetour(uint8_t* targetFn, void* hookFn, size_t copyBytes, const uint8_t* expectedPrologue, size_t expectedLen)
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

bool resolveAndHookFriendGlowSEH()
{
    __try
    {
        uint8_t* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        if (!base) return false;

        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

        g_pSavedSettings           = base + slip_rvas::RVA_SAVED_SETTINGS;
        g_pAvatarTracker           = base + slip_rvas::RVA_AVATAR_TRACKER;
        g_fnSetBOOL                = reinterpret_cast<FnControlSetBOOL>(base + slip_rvas::RVA_CTRL_SET_BOOL);
        g_fnIMModelGetInstance     = reinterpret_cast<FnIMModelGetInstance>(base + slip_rvas::RVA_IM_MODEL_GET_INSTANCE);
        g_fnFindIMSession          = reinterpret_cast<FnFindIMSession>(base + slip_rvas::RVA_FIND_IM_SESSION);
        g_fnSendNoUnreadMessages   = reinterpret_cast<FnSendNoUnreadMessages>(base + slip_rvas::RVA_SEND_NO_UNREAD_MESSAGES);
        g_fnGetBuddyInfo           = reinterpret_cast<FnGetBuddyInfo>(base + slip_rvas::RVA_GET_BUDDY_INFO);
        g_fnIMContainerFindInst    = reinterpret_cast<FnIMContainerFindInst>(base + slip_rvas::RVA_IM_CONTAINER_FIND_INST);
        g_fnFindConversation       = reinterpret_cast<FnFindConversation>(base + slip_rvas::RVA_FIND_CONVERSATION);
        g_fnIsConvVisible          = reinterpret_cast<FnIsConvVisible>(base + slip_rvas::RVA_IS_CONV_VISIBLE);
        g_fnFloaterIsVisible       = reinterpret_cast<FnFloaterIsVisible>(base + slip_rvas::RVA_FLOATER_IS_VISIBLE);
        g_fnFloaterOnRetainedDirty = reinterpret_cast<FnFloaterOnRetainedDirty>(base + slip_rvas::RVA_FLOATER_ON_RETAINED_DIRTY);
        g_fnGlRect2dColor          = reinterpret_cast<FnGlRect2dColor>(base + slip_rvas::RVA_GL_RECT_2D_COLOR);

        // 1. LLConversationViewSession::draw (13 bytes)
        static const uint8_t kExpConvDraw[13] = {
            0x55, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x68, 0x48, 0x8D, 0x6C, 0x24, 0x60
        };
        g_origConvSessionDraw = reinterpret_cast<FnViewDraw>(
            installInlineDetour(base + slip_rvas::RVA_CONV_SESSION_DRAW, reinterpret_cast<void*>(&Hook_LLConversationViewSession_draw),
                                13, kExpConvDraw, sizeof(kExpConvDraw)));

        // 2. LLButton::draw (19 bytes)
        static const uint8_t kExpBtnDraw[19] = {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53,
            0x48, 0x81, 0xEC, 0x08, 0x02, 0x00, 0x00
        };
        g_origLLButtonDraw = reinterpret_cast<FnViewDraw>(
            installInlineDetour(base + slip_rvas::RVA_LLBUTTON_DRAW, reinterpret_cast<void*>(&Hook_LLButton_draw),
                                19, kExpBtnDraw, sizeof(kExpBtnDraw)));

        return g_origConvSessionDraw != nullptr && g_origLLButtonDraw != nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

} // namespace

void initFriendIMGlow(LogFn logFn)
{
    g_logFn = logFn;
    static std::once_flag s_initOnce;
    std::call_once(s_initOnce, []() {
        bool ok = resolveAndHookFriendGlowSEH();
        glowLog(0 /*SLIP_NR_LOG_INFO*/,
                ok ? "[FriendIMGlow] Hooked continuous pulsing glow for unread Friend IMs (Conversations toolbar + session rows)"
                   : "[FriendIMGlow] Warning: failed to hook LLConversationViewSession::draw or LLButton::draw");
    });
}

void shutdownFriendIMGlow()
{
    g_shuttingDown.store(true, std::memory_order_relaxed);
}

} // namespace friend_glow

#endif // _WIN32
