#include "dog_branding.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cwchar>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>

namespace dog_brand
{
namespace
{

LogFn             g_logFn = nullptr;
std::atomic<bool> g_stop{false};
std::once_flag    g_once;

void brandLog(int level, const char* msg)
{
    if (g_logFn && msg) g_logFn(level, msg);
}

std::wstring findDogIconPath()
{
    wchar_t exePath[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    std::wstring path(exePath, n);
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    std::wstring ico = path.substr(0, slash + 1) + L"dog_edition.ico";
    DWORD attr = GetFileAttributesW(ico.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY))
        return {};
    return ico;
}

struct EnumCtx
{
    DWORD                        pid        = 0;
    HICON                        hBig       = nullptr;
    HICON                        hSmall     = nullptr;
    std::unordered_set<HWND>*    iconDone   = nullptr;
    bool                         appliedAny = false;
};

BOOL CALLBACK enumWindowsProc(HWND hwnd, LPARAM lParam)
{
    auto* ctx = reinterpret_cast<EnumCtx*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;

    wchar_t cls[128]{};
    GetClassNameW(hwnd, cls, 128);
    if (std::wcscmp(cls, L"SlipstreamGeminiTranslateSettingsWnd") == 0 ||
        std::wcscmp(cls, L"SlipstreamGeminiXl8MainPump") == 0)
    {
        return TRUE;
    }

    wchar_t title[512]{};
    int tlen = GetWindowTextW(hwnd, title, 512);
    if (tlen < 0) tlen = 0;

    bool isSdl = (std::wcscmp(cls, L"SDL_app") == 0);
    bool startsSlip = (tlen >= 10 && std::wcsncmp(title, L"Slipstream", 10) == 0);
    if (!isSdl && !startsSlip)
        return TRUE;

    // 1. Apply Dog Edition icon once per top-level viewer window
    if (ctx->iconDone && ctx->iconDone->find(hwnd) == ctx->iconDone->end() && (ctx->hBig || ctx->hSmall))
    {
        DWORD_PTR res1 = 0, res2 = 0;
        BOOL ok1 = TRUE, ok2 = TRUE;
        if (ctx->hBig)
        {
            ok1 = SendMessageTimeoutW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(ctx->hBig),
                                      SMTO_ABORTIFHUNG, 200, &res1);
        }
        if (ctx->hSmall)
        {
            ok2 = SendMessageTimeoutW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(ctx->hSmall),
                                      SMTO_ABORTIFHUNG, 200, &res2);
        }
        if (ok1 && ok2)
        {
            ctx->iconDone->insert(hwnd);
            ctx->appliedAny = true;
        }
    }

    // 2. Retitle "Slipstream Jetstream ..." / "Slipstream ..." -> "Slipstream - Dog Edition ..."
    constexpr const wchar_t* kDogPrefix       = L"Slipstream - Dog Edition";
    constexpr size_t         kDogPrefixLen    = 24;
    constexpr const wchar_t* kJetstreamPrefix = L"Slipstream Jetstream";
    constexpr size_t         kJetstreamLen    = 20;
    constexpr size_t         kSlipLen         = 10;

    if (tlen >= static_cast<int>(kDogPrefixLen) && std::wcsncmp(title, kDogPrefix, kDogPrefixLen) == 0)
    {
        return TRUE;
    }

    std::wstring newTitle;
    if (tlen >= static_cast<int>(kJetstreamLen) && std::wcsncmp(title, kJetstreamPrefix, kJetstreamLen) == 0)
    {
        newTitle = std::wstring(kDogPrefix) + std::wstring(title + kJetstreamLen);
    }
    else if (startsSlip)
    {
        newTitle = std::wstring(kDogPrefix) + std::wstring(title + kSlipLen);
    }

    if (!newTitle.empty())
    {
        DWORD_PTR res = 0;
        if (SendMessageTimeoutW(hwnd, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(newTitle.c_str()),
                                SMTO_ABORTIFHUNG, 200, &res))
        {
            ctx->appliedAny = true;
        }
    }

    return TRUE;
}

void brandingWorkerMain()
{
    std::unordered_set<HWND> iconDone;
    HICON hBig   = nullptr;
    HICON hSmall = nullptr;
    bool loggedActive = false;

    for (int iter = 0; !g_stop.load(std::memory_order_relaxed); ++iter)
    {
        if (!hBig && !hSmall)
        {
            std::wstring ico = findDogIconPath();
            if (!ico.empty())
            {
                int cxBig = GetSystemMetrics(SM_CXICON);
                int cyBig = GetSystemMetrics(SM_CYICON);
                int cxSm  = GetSystemMetrics(SM_CXSMICON);
                int cySm  = GetSystemMetrics(SM_CYSMICON);
                hBig   = static_cast<HICON>(LoadImageW(nullptr, ico.c_str(), IMAGE_ICON, cxBig, cyBig, LR_LOADFROMFILE));
                hSmall = static_cast<HICON>(LoadImageW(nullptr, ico.c_str(), IMAGE_ICON, cxSm, cySm, LR_LOADFROMFILE));
            }
        }

        EnumCtx ctx{};
        ctx.pid      = GetCurrentProcessId();
        ctx.hBig     = hBig;
        ctx.hSmall   = hSmall;
        ctx.iconDone = &iconDone;
        EnumWindows(enumWindowsProc, reinterpret_cast<LPARAM>(&ctx));

        if (!loggedActive && ctx.appliedAny)
        {
            loggedActive = true;
            brandLog(2 /*INFO*/, "[DogBranding] Active: main viewer window titled Slipstream - Dog Edition");
        }

        DWORD sleepMs = (iter < 120) ? 250u : 1000u;
        Sleep(sleepMs);
    }
}

} // namespace

void initDogBranding(LogFn logFn)
{
    g_logFn = logFn;
    std::call_once(g_once, []() {
        g_stop.store(false, std::memory_order_relaxed);
        std::thread(brandingWorkerMain).detach();
    });
}

void shutdownDogBranding()
{
    g_stop.store(true, std::memory_order_relaxed);
}

} // namespace dog_brand

#else

namespace dog_brand
{
void initDogBranding(LogFn) {}
void shutdownDogBranding() {}
} // namespace dog_brand

#endif // _WIN32
