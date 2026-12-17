#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include "chat_translator.h"
#include "viewer_rvas.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <dwmapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")

namespace chat_xl8 {
namespace {

// -----------------------------------------------------------------------------
// Logging
// -----------------------------------------------------------------------------
LogFn g_logFn = nullptr;
void xl8Log(int level, const char* msg)
{
    if (g_logFn) g_logFn(level, msg);
}

// -----------------------------------------------------------------------------
// ABI-compatible Second Life / MSVC types
// -----------------------------------------------------------------------------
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
    std::string toStd() const
    {
        if (size == 0 || size > 16384) return {};
        return std::string(data(), size);
    }
    std::string_view view() const
    {
        if (size > 16384) return {};
        return std::string_view(data(), size);
    }
};

struct ScopedMsvcString
{
    MsvcStdString s{};
    explicit ScopedMsvcString(const std::string& str)
    {
        s.size = str.size();
        if (str.size() < 16)
        {
            std::memcpy(s.buf, str.data(), str.size() + 1);
            s.cap = 15;
        }
        else
        {
            s.ptr = str.c_str();
            s.cap = str.size();
        }
    }
};

// -----------------------------------------------------------------------------
// SlipstreamViewer.exe function signatures & resolved pointers
// -----------------------------------------------------------------------------
using FnAppendMessage         = void(__fastcall*)(void* self, void* chat, const void* args, const void* styleParams);
using FnOnIMSessionMenuAction = void(__fastcall*)(void* self, const void* userdata);
using FnIMSessionSendMsg      = void(__fastcall*)(void* self, const MsvcStdString* msg);
using FnSendChatFromViewer    = void(__fastcall*)(const MsvcStdString* utf8text, int type, bool animate, int defaultChannel);

using FnControlGetBOOL        = bool(__fastcall*)(void* savedSettings, const SLStringView* name);
using FnControlSetBOOL        = void(__fastcall*)(void* savedSettings, const SLStringView* name, bool val);
using FnProcessStyleUpdate    = void(__fastcall*)(bool cleanMessages);
using FnLLSDAsString          = MsvcStdString*(__fastcall*)(const void* llsd, MsvcStdString* sret);
using FnViewerDeleteSized     = void(__fastcall*)(void* ptr, size_t size);

void*                  g_pSavedSettings         = nullptr;
const uint8_t*         g_pAgentID               = nullptr;
FnControlGetBOOL       g_fnGetBOOL              = nullptr;
FnControlSetBOOL       g_fnSetBOOL              = nullptr;
FnProcessStyleUpdate   g_fnProcessStyleUpdate   = nullptr;
FnLLSDAsString         g_fnLLSDAsString         = nullptr;
FnViewerDeleteSized    g_fnViewerDeleteSized    = nullptr;

FnAppendMessage         g_origAppendMessage         = nullptr;
FnOnIMSessionMenuAction g_origOnIMSessionMenuAction = nullptr;
FnIMSessionSendMsg      g_origIMSessionSendMsg      = nullptr;
FnSendChatFromViewer    g_origSendChatFromViewer    = nullptr;

std::atomic<uintptr_t>  g_imSessionVtable{0};
bool                    g_bypassSendMsgHook  = false;
bool                    g_bypassSendChatHook = false;

bool getSettingsBoolOnMainThread(const char* name)
{
    if (!g_pSavedSettings || !g_fnGetBOOL) return false;
    SLStringView sv{name, std::strlen(name)};
    return g_fnGetBOOL(g_pSavedSettings, &sv);
}

// -----------------------------------------------------------------------------
// UTF-8 / Wide / String Helpers
// -----------------------------------------------------------------------------
std::wstring utf8ToWide(const std::string& s)
{
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), len);
    return w;
}

std::string wideToUtf8(const std::wstring& w)
{
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string s(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), len, nullptr, nullptr);
    return s;
}

std::string trimUtf8(std::string_view sv)
{
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n'))
        sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n'))
        sv.remove_suffix(1);
    return std::string(sv);
}

bool hasTranslatableLetters(const std::string& s)
{
    std::string trimmed = trimUtf8(s);
    if (trimmed.empty()) return false;
    // Skip pure URLs / SLURLs
    if (trimmed.rfind("http://", 0) == 0 || trimmed.rfind("https://", 0) == 0 || trimmed.rfind("secondlife://", 0) == 0)
    {
        if (trimmed.find(' ') == std::string::npos) return false;
    }
    if (trimmed.size() <= 8)
    {
        std::string lower = trimmed;
        for (char& c : lower)
        {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        static const char* const kSkipNoise[] = {
            "ok", "okay", "k", "kk", "lol", "lmao", "lmfao", "rofl",
            "xd", "ty", "thx", "np", "gg", "wb", "brb", "afk",
            "rip", "wow", "eh", "eh?", "hmm", "shh", "shhh", "shhhh",
            "grr", "grrr"
        };
        for (const char* w : kSkipNoise)
        {
            if (lower == w) return false;
        }
    }
    for (unsigned char c : trimmed)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80)
            return true;
    }
    return false;
}

std::string hexEncode(const std::string& s)
{
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s)
    {
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 0x0F]);
    }
    return out;
}

int hexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string hexDecode(std::string_view sv)
{
    if (sv.size() % 2 != 0) return {};
    std::string out;
    out.reserve(sv.size() / 2);
    for (size_t i = 0; i < sv.size(); i += 2)
    {
        int hi = hexVal(sv[i]);
        int lo = hexVal(sv[i + 1]);
        if (hi < 0 || lo < 0) return {};
        out.push_back(static_cast<char>((hi << 4) | lo));
    }
    return out;
}

// -----------------------------------------------------------------------------
// Translator Configuration, Multi-Provider Metadata & Persistent Cache
// -----------------------------------------------------------------------------
enum class ProviderKind
{
    GeminiApi,
    OpenAiCompatApi,
    AgyCli,
    GrokCli,
    CustomCli,
};

struct ProviderDef
{
    const char*        id;
    const wchar_t*     displayName;
    ProviderKind       kind;
    bool               usesApiKey;
    bool               apiKeyRequired;
    bool               endpointEditable;
    const char*        defaultEndpointOrCli;
    const char*        defaultModel;
    const wchar_t*     endpointLabel;
    const wchar_t*     endpointCue;
    const wchar_t*     apiKeyLabel;
    const wchar_t*     apiKeyCue;
    const wchar_t* const* modelPresets;
    size_t             modelPresetCount;
};

static const wchar_t* const kGeminiModels[] = {
    L"gemini-3.5-flash-lite (Fastest - Best for Busy Chat)",
    L"gemini-3.1-flash-lite (Ultra-Fast Lite)",
    L"gemma-4-26b-a4b-it (Fast MoE - Natural Slang)",
    L"gemini-3.6-flash (Balanced Speed & Phrasing)",
    L"gemini-3.8-flash (Standard Flash)",
    L"gemini-4-hydrogen (Gemini 4 Fast - Deep Context)",
    L"gemini-4-neon (Gemini 4 Pro-Tier - Best Nuance)",
};

static const wchar_t* const kAgyCliModels[] = {
    L"gemini-4-hydrogen-low (Fastest - Best for Busy Chat)",
    L"gemini-4-neon-low (Fast Frontier)",
    L"gemini-4-hydrogen-medium (Balanced)",
    L"gemini-4-neon-medium (High Quality)",
    L"claude-sonnet-5-5-low (Claude Sonnet Fast)",
    L"claude-opus-5-5-low (Claude Opus Fast)",
    L"(CLI Default)",
};

static const wchar_t* const kGrokCliModels[] = {
    L"grok-4.7-build-fast (Fastest - Best for Busy Chat)",
    L"grok-4.7 (Default Grok)",
    L"grok-4.6",
    L"grok-4.5",
    L"(CLI Default)",
};

static const wchar_t* const kGrokApiModels[] = {
    L"grok-3-mini-fast (Fastest)",
    L"grok-3-mini (Balanced)",
    L"grok-3-fast (High Quality)",
    L"grok-4-fast-non-reasoning (Grok 4 Fast)",
};

static const wchar_t* const kOpenAiModels[] = {
    L"gpt-4o-mini (Fastest)",
    L"gpt-4.1-mini (Balanced)",
    L"gpt-4.1-nano (Ultra-Fast)",
    L"gpt-4o (High Quality)",
};

static const wchar_t* const kOpenRouterModels[] = {
    L"google/gemini-2.5-flash-lite (Fastest)",
    L"x-ai/grok-3-mini-beta (Grok Mini)",
    L"openai/gpt-4o-mini (GPT-4o Mini)",
    L"anthropic/claude-3.5-haiku (Claude Haiku)",
};

static const wchar_t* const kOpenAiCompatModels[] = {
    L"gemma3:4b (Ollama Fast)",
    L"qwen2.5:7b (Ollama Multilingual)",
    L"llama3.2:3b (Ollama Lightweight)",
    L"local-model (LM Studio Default)",
};

static const wchar_t* const kCustomCliModels[] = {
    L"(None / Built into Command)",
};

static const ProviderDef kProviders[] = {
    {
        "gemini",
        L"Gemini API (Google)",
        ProviderKind::GeminiApi,
        true,
        true,
        false,
        "https://generativelanguage.googleapis.com",
        "gemini-3.5-flash-lite",
        L"API Endpoint (Built-in):",
        L"https://generativelanguage.googleapis.com",
        L"Gemini API Key:",
        L"Paste your Google Gemini API key (AIza...)",
        kGeminiModels,
        sizeof(kGeminiModels) / sizeof(kGeminiModels[0]),
    },
    {
        "agy_cli",
        L"Antigravity CLI (agy)",
        ProviderKind::AgyCli,
        false,
        false,
        true,
        "agy",
        "gemini-4-hydrogen-low",
        L"CLI Executable (agy.exe or name on PATH):",
        L"agy (auto-detects %LOCALAPPDATA%\\agy\\bin\\agy.exe)",
        L"API Key (Not used \x2014 uses Antigravity CLI login):",
        L"(Not needed for Antigravity CLI)",
        kAgyCliModels,
        sizeof(kAgyCliModels) / sizeof(kAgyCliModels[0]),
    },
    {
        "grok_cli",
        L"Grok CLI (grok)",
        ProviderKind::GrokCli,
        false,
        false,
        true,
        "grok",
        "grok-4.7-build-fast",
        L"CLI Executable (grok.exe or name on PATH):",
        L"grok (auto-detects %USERPROFILE%\\.grok\\bin\\grok.exe)",
        L"API Key (Not used \x2014 uses Grok CLI login):",
        L"(Not needed for Grok CLI)",
        kGrokCliModels,
        sizeof(kGrokCliModels) / sizeof(kGrokCliModels[0]),
    },
    {
        "grok_api",
        L"xAI Grok API (Direct)",
        ProviderKind::OpenAiCompatApi,
        true,
        true,
        true,
        "https://api.x.ai/v1/chat/completions",
        "grok-3-mini-fast",
        L"API Endpoint URL:",
        L"https://api.x.ai/v1/chat/completions",
        L"xAI API Key:",
        L"Paste your xAI API key (xai-...)",
        kGrokApiModels,
        sizeof(kGrokApiModels) / sizeof(kGrokApiModels[0]),
    },
    {
        "openai_api",
        L"OpenAI API",
        ProviderKind::OpenAiCompatApi,
        true,
        true,
        true,
        "https://api.openai.com/v1/chat/completions",
        "gpt-4o-mini",
        L"API Endpoint URL:",
        L"https://api.openai.com/v1/chat/completions",
        L"OpenAI API Key:",
        L"Paste your OpenAI API key (sk-...)",
        kOpenAiModels,
        sizeof(kOpenAiModels) / sizeof(kOpenAiModels[0]),
    },
    {
        "openrouter_api",
        L"OpenRouter API",
        ProviderKind::OpenAiCompatApi,
        true,
        true,
        true,
        "https://openrouter.ai/api/v1/chat/completions",
        "google/gemini-2.5-flash-lite",
        L"API Endpoint URL:",
        L"https://openrouter.ai/api/v1/chat/completions",
        L"OpenRouter API Key:",
        L"Paste your OpenRouter API key (sk-or-...)",
        kOpenRouterModels,
        sizeof(kOpenRouterModels) / sizeof(kOpenRouterModels[0]),
    },
    {
        "openai_compat",
        L"Local / Custom OpenAI API (Ollama, LM Studio)",
        ProviderKind::OpenAiCompatApi,
        true,
        false,
        true,
        "http://127.0.0.1:11434/v1/chat/completions",
        "gemma3:4b",
        L"API Endpoint URL (e.g. Ollama / LM Studio):",
        L"http://127.0.0.1:11434/v1/chat/completions",
        L"API Key (optional for local servers):",
        L"Optional Bearer key (leave blank for Ollama / LM Studio)",
        kOpenAiCompatModels,
        sizeof(kOpenAiCompatModels) / sizeof(kOpenAiCompatModels[0]),
    },
    {
        "custom_cli",
        L"Custom CLI Command",
        ProviderKind::CustomCli,
        false,
        false,
        true,
        "claude -p {prompt}",
        "",
        L"CLI Command Template ({prompt}, {prompt_file}, {model}, or stdin):",
        L"e.g. claude -p {prompt}   or   codex exec {prompt}",
        L"API Key (Not used for Custom CLI):",
        L"(Configure credentials in your CLI tool)",
        kCustomCliModels,
        sizeof(kCustomCliModels) / sizeof(kCustomCliModels[0]),
    },
};

constexpr size_t kProviderCount = sizeof(kProviders) / sizeof(kProviders[0]);

const ProviderDef& findProviderDef(std::string_view id)
{
    std::string lower(id);
    for (char& c : lower)
    {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    for (const auto& p : kProviders)
    {
        if (lower == p.id) return p;
    }
    return kProviders[0]; // default: gemini
}

struct TranslatorConfig
{
    std::string provider     = "gemini";
    std::string apiKey;
    std::string baseUrl;
    std::string cliCommand;
    std::string outgoingLang = "Spanish";
    std::string incomingLang = "English";
    std::string model        = "gemini-3.5-flash-lite";
    bool        translateNearbyChat = true;
};

struct ProviderDraft
{
    std::string apiKey;
    std::string baseUrl;
    std::string cliCommand;
    std::string model;
};

std::string normalizeModelForProvider(const std::string& providerId, std::string_view raw)
{
    const ProviderDef& def = findProviderDef(providerId);
    std::string s = trimUtf8(raw);
    if (s == "(CLI Default)" || s == "(None / Built into Command)" || s == "(default)")
    {
        return {};
    }
    // Strip trailing description like " (Fastest - Best for Busy Chat)" if present
    size_t cut = s.find(" (");
    if (cut != std::string::npos)
    {
        s = trimUtf8(std::string_view(s.data(), cut));
    }
    if (def.kind == ProviderKind::GeminiApi)
    {
        for (char& c : s)
        {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        if (s.empty() ||
            s == "gemini-2.5-flash" ||
            s == "gemini-2.5-flash-lite" ||
            s == "gemini-2.5-pro" ||
            s == "gemini-2.0-flash" ||
            s == "gemini-2.0-flash-lite" ||
            s == "gemini-flash-latest")
        {
            return "gemini-3.5-flash-lite";
        }
    }
    return s;
}

std::string effectiveEndpointUrl(const TranslatorConfig& cfg)
{
    const ProviderDef& def = findProviderDef(cfg.provider);
    if (def.kind != ProviderKind::OpenAiCompatApi && def.kind != ProviderKind::GeminiApi)
        return {};
    std::string u = trimUtf8(cfg.baseUrl);
    if (u.empty()) u = def.defaultEndpointOrCli;
    return u;
}

std::wstring getEnvVarW(const wchar_t* name)
{
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring buf(needed, L'\0');
    DWORD got = GetEnvironmentVariableW(name, buf.data(), needed);
    if (got == 0 || got >= needed) return {};
    buf.resize(got);
    return buf;
}

bool fileExistsW(const std::wstring& path)
{
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

std::wstring resolveCliExecutableW(const std::string& providerId, const std::string& configuredExe)
{
    const ProviderDef& def = findProviderDef(providerId);
    std::string reqUtf8 = trimUtf8(configuredExe);
    if (reqUtf8.empty()) reqUtf8 = def.defaultEndpointOrCli;
    std::wstring req = utf8ToWide(reqUtf8);

    // Strip surrounding quotes if user pasted a quoted path
    if (req.size() >= 2 && req.front() == L'\"' && req.back() == L'\"')
    {
        req = req.substr(1, req.size() - 2);
    }
    if (req.empty()) return {};

    // Explicit path?
    if (req.find(L'\\') != std::wstring::npos || req.find(L'/') != std::wstring::npos || req.find(L':') != std::wstring::npos)
    {
        if (fileExistsW(req)) return req;
        if (fileExistsW(req + L".exe")) return req + L".exe";
        if (fileExistsW(req + L".cmd")) return req + L".cmd";
        return {};
    }

    // Search PATH (.exe then .cmd/.bat)
    wchar_t foundBuf[MAX_PATH * 2]{};
    if (SearchPathW(nullptr, req.c_str(), L".exe", static_cast<DWORD>(sizeof(foundBuf) / sizeof(foundBuf[0])), foundBuf, nullptr) > 0)
        return std::wstring(foundBuf);
    if (SearchPathW(nullptr, req.c_str(), L".cmd", static_cast<DWORD>(sizeof(foundBuf) / sizeof(foundBuf[0])), foundBuf, nullptr) > 0)
        return std::wstring(foundBuf);
    if (SearchPathW(nullptr, req.c_str(), L".bat", static_cast<DWORD>(sizeof(foundBuf) / sizeof(foundBuf[0])), foundBuf, nullptr) > 0)
        return std::wstring(foundBuf);

    // Common install locations for agy and grok when user hasn't restarted viewer after CLI install
    if (def.kind == ProviderKind::AgyCli)
    {
        std::wstring localApp = getEnvVarW(L"LOCALAPPDATA");
        if (!localApp.empty())
        {
            std::wstring p = localApp + L"\\agy\\bin\\agy.exe";
            if (fileExistsW(p)) return p;
        }
    }
    else if (def.kind == ProviderKind::GrokCli)
    {
        std::wstring userProf = getEnvVarW(L"USERPROFILE");
        if (!userProf.empty())
        {
            std::wstring p = userProf + L"\\.grok\\bin\\grok.exe";
            if (fileExistsW(p)) return p;
        }
    }
    return {};
}

bool isConfigReadyForTranslation(const TranslatorConfig& cfg, std::string* outReason = nullptr)
{
    const ProviderDef& def = findProviderDef(cfg.provider);
    switch (def.kind)
    {
        case ProviderKind::GeminiApi:
            if (cfg.apiKey.empty())
            {
                if (outReason) *outReason = "Please paste your Gemini API key first.";
                return false;
            }
            return true;

        case ProviderKind::OpenAiCompatApi:
            if (effectiveEndpointUrl(cfg).empty())
            {
                if (outReason) *outReason = "Please enter the API endpoint URL.";
                return false;
            }
            if (def.apiKeyRequired && cfg.apiKey.empty())
            {
                if (outReason) *outReason = std::string("Please enter your ") + wideToUtf8(def.displayName) + " API key first.";
                return false;
            }
            return true;

        case ProviderKind::AgyCli:
        case ProviderKind::GrokCli:
            if (resolveCliExecutableW(def.id, cfg.cliCommand).empty())
            {
                if (outReason)
                {
                    *outReason = std::string("Could not locate '") +
                                 (cfg.cliCommand.empty() ? def.defaultEndpointOrCli : cfg.cliCommand) +
                                 "' on PATH or default install folder.";
                }
                return false;
            }
            return true;

        case ProviderKind::CustomCli:
            if (trimUtf8(cfg.cliCommand).empty())
            {
                if (outReason) *outReason = "Please enter a Custom CLI command template (e.g. claude -p {prompt}).";
                return false;
            }
            return true;
    }
    return false;
}

std::atomic<bool>                 g_shuttingDown{false};

std::mutex                        g_cfgMutex;
TranslatorConfig                  g_cfg;

std::mutex                        g_cacheMutex;
std::unordered_map<std::string, std::string> g_incomingCache;         // key: incomingLang + "\n" + origText -> translatedText
std::unordered_map<std::string, std::string> g_detectedLangCache;     // key: origText -> detected source language (e.g. "Spanish")
std::unordered_set<std::string>              g_alreadyInIncomingLang; // key: incomingLang + "\n" + translatedText
std::unordered_set<std::string>              g_inFlightIncoming;      // key: incomingLang + "\n" + origText

std::wstring getSlipstreamAppDataDir()
{
    wchar_t appData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData)))
    {
        std::wstring dir = std::wstring(appData) + L"\\SlipstreamViewer";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return L".";
}

std::wstring getConfigIniPath()
{
    return getSlipstreamAppDataDir() + L"\\gemini_translate.ini";
}

std::wstring getCacheTsvPath()
{
    return getSlipstreamAppDataDir() + L"\\gemini_translate_cache.tsv";
}

std::wstring getLangCacheTsvPath()
{
    return getSlipstreamAppDataDir() + L"\\gemini_translate_langs.tsv";
}

std::unordered_map<std::string, ProviderDraft> loadAllProviderDraftsFromDisk(const TranslatorConfig& activeCfg)
{
    std::wstring ini = getConfigIniPath();
    std::unordered_map<std::string, ProviderDraft> drafts;
    for (const auto& def : kProviders)
    {
        ProviderDraft d;
        std::wstring wId = utf8ToWide(def.id);
        wchar_t bufKey[512]{}, bufUrl[512]{}, bufCli[512]{}, bufModel[256]{};

        GetPrivateProfileStringW(L"GeminiTranslate", (L"ApiKey_" + wId).c_str(), L"__unset__", bufKey, 512, ini.c_str());
        GetPrivateProfileStringW(L"GeminiTranslate", (L"BaseUrl_" + wId).c_str(), L"__unset__", bufUrl, 512, ini.c_str());
        GetPrivateProfileStringW(L"GeminiTranslate", (L"CliCommand_" + wId).c_str(), L"__unset__", bufCli, 512, ini.c_str());
        GetPrivateProfileStringW(L"GeminiTranslate", (L"Model_" + wId).c_str(), L"__unset__", bufModel, 256, ini.c_str());

        if (std::wcscmp(bufKey, L"__unset__") != 0) d.apiKey = trimUtf8(wideToUtf8(bufKey));
        if (std::wcscmp(bufUrl, L"__unset__") != 0)
            d.baseUrl = trimUtf8(wideToUtf8(bufUrl));
        else if (def.kind == ProviderKind::GeminiApi || def.kind == ProviderKind::OpenAiCompatApi)
            d.baseUrl = def.defaultEndpointOrCli;

        if (std::wcscmp(bufCli, L"__unset__") != 0)
            d.cliCommand = trimUtf8(wideToUtf8(bufCli));
        else if (def.kind == ProviderKind::AgyCli || def.kind == ProviderKind::GrokCli || def.kind == ProviderKind::CustomCli)
            d.cliCommand = def.defaultEndpointOrCli;

        if (std::wcscmp(bufModel, L"__unset__") != 0)
        {
            std::string rawMod = trimUtf8(wideToUtf8(bufModel));
            d.model = rawMod.empty() ? std::string() : normalizeModelForProvider(def.id, rawMod);
        }
        else
        {
            d.model = def.defaultModel;
        }

        drafts[def.id] = std::move(d);
    }

    // Active provider overrides with live active fields
    auto& act = drafts[activeCfg.provider];
    act.apiKey     = activeCfg.apiKey;
    act.baseUrl    = activeCfg.baseUrl;
    act.cliCommand = activeCfg.cliCommand;
    act.model      = activeCfg.model;
    return drafts;
}

void loadConfigFromDisk()
{
    std::wstring ini = getConfigIniPath();
    wchar_t bufProv[64]{};
    wchar_t bufKey[512]{};
    wchar_t bufUrl[512]{};
    wchar_t bufCli[512]{};
    wchar_t bufOut[128]{};
    wchar_t bufIn[128]{};
    wchar_t bufModel[256]{};

    GetPrivateProfileStringW(L"GeminiTranslate", L"Provider", L"gemini", bufProv, 64, ini.c_str());
    GetPrivateProfileStringW(L"GeminiTranslate", L"ApiKey", L"", bufKey, 512, ini.c_str());
    GetPrivateProfileStringW(L"GeminiTranslate", L"BaseUrl", L"", bufUrl, 512, ini.c_str());
    GetPrivateProfileStringW(L"GeminiTranslate", L"CliCommand", L"", bufCli, 512, ini.c_str());
    GetPrivateProfileStringW(L"GeminiTranslate", L"OutgoingLanguage", L"Spanish", bufOut, 128, ini.c_str());
    GetPrivateProfileStringW(L"GeminiTranslate", L"IncomingLanguage", L"English", bufIn, 128, ini.c_str());
    GetPrivateProfileStringW(L"GeminiTranslate", L"Model", L"__unset__", bufModel, 256, ini.c_str());
    UINT nearby = GetPrivateProfileIntW(L"GeminiTranslate", L"TranslateNearbyChat", 1, ini.c_str());

    const ProviderDef& def = findProviderDef(wideToUtf8(bufProv));

    std::lock_guard<std::mutex> lk(g_cfgMutex);
    g_cfg.provider            = def.id;
    g_cfg.apiKey              = trimUtf8(wideToUtf8(bufKey));
    g_cfg.baseUrl             = trimUtf8(wideToUtf8(bufUrl));
    g_cfg.cliCommand          = trimUtf8(wideToUtf8(bufCli));
    g_cfg.outgoingLang        = trimUtf8(wideToUtf8(bufOut));
    g_cfg.incomingLang        = trimUtf8(wideToUtf8(bufIn));

    if (std::wcscmp(bufModel, L"__unset__") == 0)
    {
        g_cfg.model = def.defaultModel;
    }
    else
    {
        std::string rawMod = trimUtf8(wideToUtf8(bufModel));
        g_cfg.model = rawMod.empty() ? std::string() : normalizeModelForProvider(def.id, rawMod);
    }
    if (g_cfg.baseUrl.empty() && (def.kind == ProviderKind::OpenAiCompatApi || def.kind == ProviderKind::GeminiApi))
    {
        g_cfg.baseUrl = def.defaultEndpointOrCli;
    }
    if (g_cfg.cliCommand.empty() &&
        (def.kind == ProviderKind::AgyCli || def.kind == ProviderKind::GrokCli || def.kind == ProviderKind::CustomCli))
    {
        g_cfg.cliCommand = def.defaultEndpointOrCli;
    }

    g_cfg.translateNearbyChat = (nearby != 0);

    if (g_cfg.outgoingLang.empty()) g_cfg.outgoingLang = "Spanish";
    if (g_cfg.incomingLang.empty()) g_cfg.incomingLang = "English";
}

void saveConfigToDisk(const TranslatorConfig& cfg, const std::unordered_map<std::string, ProviderDraft>* drafts = nullptr)
{
    std::wstring ini = getConfigIniPath();
    const ProviderDef& def = findProviderDef(cfg.provider);
    WritePrivateProfileStringW(L"GeminiTranslate", L"Provider", utf8ToWide(def.id).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"GeminiTranslate", L"ApiKey", utf8ToWide(cfg.apiKey).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"GeminiTranslate", L"BaseUrl", utf8ToWide(cfg.baseUrl).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"GeminiTranslate", L"CliCommand", utf8ToWide(cfg.cliCommand).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"GeminiTranslate", L"OutgoingLanguage", utf8ToWide(cfg.outgoingLang).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"GeminiTranslate", L"IncomingLanguage", utf8ToWide(cfg.incomingLang).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"GeminiTranslate", L"Model", utf8ToWide(normalizeModelForProvider(def.id, cfg.model)).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"GeminiTranslate", L"TranslateNearbyChat", cfg.translateNearbyChat ? L"1" : L"0", ini.c_str());

    if (drafts)
    {
        for (const auto& kv : *drafts)
        {
            std::wstring wId = utf8ToWide(kv.first);
            const ProviderDraft& d = kv.second;
            WritePrivateProfileStringW(L"GeminiTranslate", (L"ApiKey_" + wId).c_str(), utf8ToWide(d.apiKey).c_str(), ini.c_str());
            WritePrivateProfileStringW(L"GeminiTranslate", (L"BaseUrl_" + wId).c_str(), utf8ToWide(d.baseUrl).c_str(), ini.c_str());
            WritePrivateProfileStringW(L"GeminiTranslate", (L"CliCommand_" + wId).c_str(), utf8ToWide(d.cliCommand).c_str(), ini.c_str());
            WritePrivateProfileStringW(L"GeminiTranslate", (L"Model_" + wId).c_str(),
                                       utf8ToWide(normalizeModelForProvider(kv.first, d.model)).c_str(), ini.c_str());
        }
    }
}

void loadCacheFromDisk()
{
    {
        std::ifstream ifs(getCacheTsvPath(), std::ios::binary);
        if (ifs.is_open())
        {
            std::lock_guard<std::mutex> lk(g_cacheMutex);
            std::string line;
            while (std::getline(ifs, line))
            {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                size_t tab = line.find('\t');
                if (tab == std::string::npos) continue;
                std::string k = hexDecode(std::string_view(line.data(), tab));
                std::string v = hexDecode(std::string_view(line.data() + tab + 1, line.size() - tab - 1));
                if (!k.empty() && !v.empty())
                {
                    size_t nl = k.find('\n');
                    if (nl != std::string::npos)
                    {
                        if (std::string_view(k).substr(nl + 1) == v)
                        {
                            g_alreadyInIncomingLang.insert(k);
                        }
                        else
                        {
                            g_incomingCache[k] = v;
                            g_alreadyInIncomingLang.insert(k.substr(0, nl + 1) + v);
                        }
                    }
                    else
                    {
                        g_incomingCache[k] = v;
                    }
                }
            }
        }
    }
    {
        std::ifstream ifs(getLangCacheTsvPath(), std::ios::binary);
        if (ifs.is_open())
        {
            std::lock_guard<std::mutex> lk(g_cacheMutex);
            std::string line;
            while (std::getline(ifs, line))
            {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                size_t tab = line.find('\t');
                if (tab == std::string::npos) continue;
                std::string k = hexDecode(std::string_view(line.data(), tab));
                std::string v = hexDecode(std::string_view(line.data() + tab + 1, line.size() - tab - 1));
                if (!k.empty() && !v.empty())
                {
                    g_detectedLangCache[k] = v;
                }
            }
        }
    }
}

void appendCacheToDisk(const std::vector<std::pair<std::string, std::string>>& entries)
{
    if (entries.empty()) return;
    std::ofstream ofs(getCacheTsvPath(), std::ios::binary | std::ios::app);
    if (!ofs.is_open()) return;
    for (const auto& kv : entries)
    {
        ofs << hexEncode(kv.first) << '\t' << hexEncode(kv.second) << '\n';
    }
}

void appendLangCacheToDisk(const std::vector<std::pair<std::string, std::string>>& entries)
{
    if (entries.empty()) return;
    std::ofstream ofs(getLangCacheTsvPath(), std::ios::binary | std::ios::app);
    if (!ofs.is_open()) return;
    for (const auto& kv : entries)
    {
        ofs << hexEncode(kv.first) << '\t' << hexEncode(kv.second) << '\n';
    }
}

void clearTranslationCache()
{
    {
        std::lock_guard<std::mutex> lk(g_cacheMutex);
        g_incomingCache.clear();
        g_detectedLangCache.clear();
        g_alreadyInIncomingLang.clear();
        g_inFlightIncoming.clear();
    }
    DeleteFileW(getCacheTsvPath().c_str());
    DeleteFileW(getLangCacheTsvPath().c_str());
}

// -----------------------------------------------------------------------------
// JSON Escaping / Unescaping & Gemini REST Parsing
// -----------------------------------------------------------------------------
std::string jsonEscape(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 32);
    for (unsigned char c : s)
    {
        switch (c)
        {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20)
                {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                }
                else
                {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

void appendUtf8Codepoint(std::string& out, uint32_t cp)
{
    if (cp <= 0x7F)
    {
        out.push_back(static_cast<char>(cp));
    }
    else if (cp <= 0x7FF)
    {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else if (cp <= 0xFFFF)
    {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else if (cp <= 0x10FFFF)
    {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

uint32_t parseHex4(const std::string& s, size_t pos)
{
    if (pos + 4 > s.size()) return 0;
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i)
    {
        int h = hexVal(s[pos + i]);
        if (h < 0) return 0;
        v = (v << 4) | static_cast<uint32_t>(h);
    }
    return v;
}

// Extract a JSON string literal starting right after the opening '"' at `pos`.
// Updates `pos` to point past the closing '"'.
bool parseJsonStringLiteral(const std::string& json, size_t& pos, std::string& out)
{
    out.clear();
    while (pos < json.size())
    {
        char c = json[pos++];
        if (c == '\"') return true;
        if (c == '\\')
        {
            if (pos >= json.size()) return false;
            char esc = json[pos++];
            switch (esc)
            {
                case '\"': out.push_back('\"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/');  break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u':
                {
                    uint32_t cp = parseHex4(json, pos);
                    pos += 4;
                    // Check UTF-16 surrogate pair
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= json.size() &&
                        json[pos] == '\\' && json[pos + 1] == 'u')
                    {
                        uint32_t low = parseHex4(json, pos + 2);
                        if (low >= 0xDC00 && low <= 0xDFFF)
                        {
                            pos += 6;
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        }
                    }
                    appendUtf8Codepoint(out, cp);
                    break;
                }
                default:
                    out.push_back(esc);
                    break;
            }
        }
        else
        {
            out.push_back(c);
        }
    }
    return false;
}

// Extract the text from a Gemini generateContent JSON response, skipping thought parts if any.
bool extractGeminiResponseText(const std::string& json, std::string& outText)
{
    size_t partsPos = json.find("\"parts\"");
    size_t searchPos = (partsPos != std::string::npos) ? partsPos : 0;

    std::string lastText;
    while (true)
    {
        size_t textKey = json.find("\"text\"", searchPos);
        if (textKey == std::string::npos) break;

        size_t colon = json.find(':', textKey + 6);
        if (colon == std::string::npos) break;

        size_t quote = colon + 1;
        while (quote < json.size() && (json[quote] == ' ' || json[quote] == '\t' || json[quote] == '\r' || json[quote] == '\n'))
            ++quote;

        if (quote >= json.size() || json[quote] != '\"')
        {
            searchPos = colon + 1;
            continue;
        }

        size_t strPos = quote + 1;
        std::string candidate;
        if (!parseJsonStringLiteral(json, strPos, candidate))
            break;

        // Check if this part object has "thought": true nearby
        size_t objEnd = json.find('}', strPos);
        size_t objStart = json.rfind('{', textKey);
        bool isThought = false;
        if (objStart != std::string::npos && objEnd != std::string::npos && objEnd > objStart)
        {
            std::string_view partSlice(json.data() + objStart, objEnd - objStart);
            if (partSlice.find("\"thought\": true") != std::string_view::npos ||
                partSlice.find("\"thought\":true") != std::string_view::npos)
            {
                isThought = true;
            }
        }

        searchPos = strPos;
        if (!isThought && !candidate.empty())
        {
            outText = trimUtf8(candidate);
            return true;
        }
        if (!candidate.empty())
        {
            lastText = trimUtf8(candidate);
        }
    }

    if (!lastText.empty())
    {
        outText = lastText;
        return true;
    }
    return false;
}

enum class ThinkMode
{
    BudgetZero,
    LevelMinimal,
    Default,
};

std::mutex                                  g_thinkMutex;
std::unordered_map<std::string, ThinkMode>  g_modelThinkModes;

ThinkMode getThinkModeForModel(const std::string& m)
{
    {
        std::lock_guard<std::mutex> lk(g_thinkMutex);
        auto it = g_modelThinkModes.find(m);
        if (it != g_modelThinkModes.end())
            return it->second;
    }
    if (m.find("3.5-flash-lite") != std::string::npos ||
        m.find("flash-lite-latest") != std::string::npos ||
        m.find("gemma-4") != std::string::npos)
    {
        return ThinkMode::LevelMinimal;
    }
    if (m.find("3.1-pro") != std::string::npos || m == "gemini-pro-latest")
    {
        return ThinkMode::Default;
    }
    return ThinkMode::BudgetZero;
}

void setThinkModeForModel(const std::string& m, ThinkMode mode)
{
    std::lock_guard<std::mutex> lk(g_thinkMutex);
    g_modelThinkModes[m] = mode;
}

struct TlsWinHttp
{
    HINTERNET hSession = nullptr;
    HINTERNET hConnect = nullptr;

    ~TlsWinHttp() { reset(); }

    void reset()
    {
        if (hConnect)
        {
            WinHttpCloseHandle(hConnect);
            hConnect = nullptr;
        }
        if (hSession)
        {
            WinHttpCloseHandle(hSession);
            hSession = nullptr;
        }
    }

    bool ensureConnected()
    {
        if (!hSession)
        {
            hSession = WinHttpOpen(L"SlipstreamGeminiTranslator/2.0",
                                   WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                   WINHTTP_NO_PROXY_NAME,
                                   WINHTTP_NO_PROXY_BYPASS, 0);
            if (!hSession) return false;
        }
        if (!hConnect)
        {
            hConnect = WinHttpConnect(hSession, L"generativelanguage.googleapis.com",
                                      INTERNET_DEFAULT_HTTPS_PORT, 0);
            if (!hConnect) return false;
        }
        return true;
    }
};

// Perform a single HTTPS POST to generativelanguage.googleapis.com using thread-local keep-alive TLS
bool postGeminiModelRequest(
    const std::string& apiKey,
    const std::string& model,
    const std::string& prompt,
    ThinkMode thinkMode,
    DWORD recvTimeoutMs,
    int& outHttpStatus,
    std::string& outResponseText,
    std::string& outRawError)
{
    outHttpStatus = 0;
    outResponseText.clear();
    outRawError.clear();

    std::string body = "{\"contents\":[{\"parts\":[{\"text\":\"" + jsonEscape(prompt) + "\"}]}],"
                       "\"generationConfig\":{\"temperature\":0.1";
    if (thinkMode == ThinkMode::BudgetZero)
    {
        body += ",\"thinkingConfig\":{\"thinkingBudget\":0}";
    }
    else if (thinkMode == ThinkMode::LevelMinimal)
    {
        body += ",\"thinkingConfig\":{\"thinkingLevel\":\"MINIMAL\"}";
    }
    body += "}}";

    thread_local TlsWinHttp tlsHttp;
    std::wstring path = L"/v1beta/models/" + utf8ToWide(model) + L":generateContent";
    std::wstring headers = L"Content-Type: application/json; charset=utf-8\r\n"
                           L"x-goog-api-key: " + utf8ToWide(apiKey) + L"\r\n";

    std::string respBody;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (!tlsHttp.ensureConnected())
        {
            tlsHttp.reset();
            outRawError = "WinHTTP connection init failed";
            return false;
        }

        HINTERNET hRequest = WinHttpOpenRequest(tlsHttp.hConnect, L"POST", path.c_str(),
                                                nullptr, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                WINHTTP_FLAG_SECURE);
        if (!hRequest)
        {
            tlsHttp.reset();
            outRawError = "WinHttpOpenRequest failed";
            return false;
        }

        WinHttpSetTimeouts(hRequest, 3000, 4000, 6000, static_cast<int>(recvTimeoutMs));

        BOOL ok = WinHttpSendRequest(hRequest,
                                     headers.c_str(), static_cast<DWORD>(headers.size()),
                                     const_cast<char*>(body.data()),
                                     static_cast<DWORD>(body.size()),
                                     static_cast<DWORD>(body.size()), 0) &&
                  WinHttpReceiveResponse(hRequest, nullptr);
        if (!ok)
        {
            DWORD gle = GetLastError();
            WinHttpCloseHandle(hRequest);
            if (gle == ERROR_WINHTTP_TIMEOUT)
            {
                outRawError = "Gemini API timed out";
                return false;
            }
            tlsHttp.reset();
            if (attempt == 0)
            {
                continue;
            }
            outRawError = "Network request to Gemini API failed (" + std::to_string(gle) + ")";
            return false;
        }

        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest,
                            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX,
                            &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
        outHttpStatus = static_cast<int>(statusCode);

        respBody.clear();
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0)
        {
            size_t oldSize = respBody.size();
            respBody.resize(oldSize + avail);
            DWORD readBytes = 0;
            if (WinHttpReadData(hRequest, respBody.data() + oldSize, avail, &readBytes))
            {
                respBody.resize(oldSize + readBytes);
            }
            else
            {
                respBody.resize(oldSize);
                break;
            }
        }

        WinHttpCloseHandle(hRequest);
        break;
    }

    if (outHttpStatus == 200)
    {
        if (extractGeminiResponseText(respBody, outResponseText) && !outResponseText.empty())
        {
            return true;
        }
        outRawError = "Empty response from Gemini";
        return false;
    }

    outRawError = "HTTP " + std::to_string(outHttpStatus);
    std::string errMsg;
    size_t msgPos = respBody.find("\"message\"");
    if (msgPos != std::string::npos)
    {
        size_t colon = respBody.find(':', msgPos);
        size_t quote = (colon != std::string::npos) ? respBody.find('\"', colon) : std::string::npos;
        if (quote != std::string::npos)
        {
            size_t p = quote + 1;
            if (parseJsonStringLiteral(respBody, p, errMsg) && !errMsg.empty())
                outRawError += ": " + errMsg;
        }
    }
    return false;
}

// Call Gemini with cached thinkingConfig probe & automatic fast-model failover
bool callGeminiPrompt(
    const std::string& apiKey,
    const std::string& preferredModel,
    const std::string& prompt,
    bool isUrgentOutgoing,
    bool strictModelOnly,
    std::string& outText,
    std::string* outModelUsed = nullptr,
    std::string* outError = nullptr)
{
    if (apiKey.empty())
    {
        if (outError) *outError = "No Gemini API key configured.";
        return false;
    }

    std::string primary = normalizeModelForProvider("gemini", preferredModel);
    std::vector<std::string> models;
    models.push_back(primary);
    if (!strictModelOnly)
    {
        models.push_back("gemini-3.1-flash-lite");
        models.push_back("gemini-3.5-flash-lite");
        models.push_back("gemini-3.6-flash");
    }

    std::unordered_set<std::string> tried;
    std::string lastErr;

    for (const std::string& m : models)
    {
        if (m.empty() || !tried.insert(m).second) continue;

        bool isHeavy = (m.find("gemini-4") != std::string::npos || m.find("pro") != std::string::npos);
        DWORD recvTimeoutMs = isHeavy ? (isUrgentOutgoing ? 9500u : 12000u) : (isUrgentOutgoing ? 5500u : 8500u);

        int status = 0;
        std::string err;
        ThinkMode firstMode = getThinkModeForModel(m);
        if (postGeminiModelRequest(apiKey, m, prompt, firstMode, recvTimeoutMs, status, outText, err))
        {
            if (outModelUsed) *outModelUsed = m;
            return true;
        }
        if (status == 400)
        {
            static const ThinkMode kProbeOrder[3] = {
                ThinkMode::LevelMinimal, ThinkMode::BudgetZero, ThinkMode::Default
            };
            for (ThinkMode alt : kProbeOrder)
            {
                if (alt == firstMode) continue;
                if (postGeminiModelRequest(apiKey, m, prompt, alt, recvTimeoutMs, status, outText, err))
                {
                    setThinkModeForModel(m, alt);
                    if (outModelUsed) *outModelUsed = m;
                    return true;
                }
                if (status != 400) break;
            }
        }
        lastErr = m + ": " + err;
        // Stop immediately only on invalid API key (401/403); on 404/429/timeout/5xx fail over to backup fast model
        if (status == 401 || status == 403)
            break;
    }

    if (outError) *outError = lastErr;
    return false;
}

std::string stripThinkTags(const std::string& raw)
{
    std::string s = trimUtf8(raw);
    while (s.rfind("<think>", 0) == 0)
    {
        size_t end = s.find("</think>");
        if (end == std::string::npos) break;
        s = trimUtf8(std::string_view(s.data() + end + 8, s.size() - (end + 8)));
    }
    return s;
}

std::string extractJsonErrorMessage(const std::string& respBody)
{
    size_t msgPos = respBody.find("\"message\"");
    if (msgPos != std::string::npos)
    {
        size_t colon = respBody.find(':', msgPos + 9);
        size_t quote = (colon != std::string::npos) ? respBody.find('\"', colon + 1) : std::string::npos;
        if (quote != std::string::npos)
        {
            size_t p = quote + 1;
            std::string errMsg;
            if (parseJsonStringLiteral(respBody, p, errMsg) && !errMsg.empty())
                return errMsg;
        }
    }
    size_t errPos = respBody.find("\"error\"");
    if (errPos != std::string::npos)
    {
        size_t colon = respBody.find(':', errPos + 7);
        size_t pos = colon;
        if (pos != std::string::npos)
        {
            ++pos;
            while (pos < respBody.size() && (respBody[pos] == ' ' || respBody[pos] == '\t' || respBody[pos] == '\r' || respBody[pos] == '\n'))
                ++pos;
            if (pos < respBody.size() && respBody[pos] == '\"')
            {
                ++pos;
                std::string errMsg;
                if (parseJsonStringLiteral(respBody, pos, errMsg) && !errMsg.empty())
                    return errMsg;
            }
        }
    }
    return {};
}

bool extractOpenAIResponseText(const std::string& json, std::string& outText)
{
    outText.clear();
    size_t searchPos = json.find("\"choices\"");
    if (searchPos == std::string::npos) searchPos = 0;

    size_t msgPos = json.find("\"message\"", searchPos);
    if (msgPos != std::string::npos) searchPos = msgPos;

    while (true)
    {
        size_t keyPos = json.find("\"content\"", searchPos);
        if (keyPos == std::string::npos) break;

        size_t colon = keyPos + 9;
        while (colon < json.size() && (json[colon] == ' ' || json[colon] == '\t' || json[colon] == '\r' || json[colon] == '\n'))
            ++colon;
        if (colon >= json.size() || json[colon] != ':')
        {
            searchPos = keyPos + 9;
            continue;
        }

        size_t valPos = colon + 1;
        while (valPos < json.size() && (json[valPos] == ' ' || json[valPos] == '\t' || json[valPos] == '\r' || json[valPos] == '\n'))
            ++valPos;
        if (valPos >= json.size()) break;

        if (json[valPos] == '\"')
        {
            size_t p = valPos + 1;
            std::string candidate;
            if (!parseJsonStringLiteral(json, p, candidate)) break;
            candidate = stripThinkTags(candidate);
            if (!candidate.empty())
            {
                outText = candidate;
                return true;
            }
            searchPos = p;
            continue;
        }
        searchPos = valPos + 1;
    }
    return false;
}

struct OpenAiWinHttp
{
    HINTERNET     hSession = nullptr;
    HINTERNET     hConnect = nullptr;
    std::wstring  host;
    INTERNET_PORT port = 0;
    bool          https = true;

    ~OpenAiWinHttp() { reset(); }

    void reset()
    {
        if (hConnect)
        {
            WinHttpCloseHandle(hConnect);
            hConnect = nullptr;
        }
        if (hSession)
        {
            WinHttpCloseHandle(hSession);
            hSession = nullptr;
        }
        host.clear();
        port = 0;
    }

    bool ensureConnected(const std::wstring& targetHost, INTERNET_PORT targetPort, bool targetHttps)
    {
        if (hConnect && (host != targetHost || port != targetPort || https != targetHttps))
        {
            WinHttpCloseHandle(hConnect);
            hConnect = nullptr;
        }
        if (!hSession)
        {
            hSession = WinHttpOpen(L"SlipstreamAiTranslator/3.0",
                                   WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                   WINHTTP_NO_PROXY_NAME,
                                   WINHTTP_NO_PROXY_BYPASS, 0);
            if (!hSession) return false;
        }
        if (!hConnect)
        {
            hConnect = WinHttpConnect(hSession, targetHost.c_str(), targetPort, 0);
            if (!hConnect) return false;
            host  = targetHost;
            port  = targetPort;
            https = targetHttps;
        }
        return true;
    }
};

bool endsWithAsciiCI(std::wstring_view s, std::wstring_view suffix)
{
    if (s.size() < suffix.size()) return false;
    size_t off = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i)
    {
        wchar_t a = s[off + i], b = suffix[i];
        if (a >= L'A' && a <= L'Z') a = static_cast<wchar_t>(a - L'A' + L'a');
        if (b >= L'A' && b <= L'Z') b = static_cast<wchar_t>(b - L'A' + L'a');
        if (a != b) return false;
    }
    return true;
}

bool callOpenAICompatPrompt(
    const TranslatorConfig& cfg,
    const ProviderDef& def,
    const std::string& prompt,
    bool isUrgentOutgoing,
    std::string& outText,
    std::string* outModelUsed,
    std::string* outError)
{
    outText.clear();
    if (def.apiKeyRequired && cfg.apiKey.empty())
    {
        if (outError) *outError = std::string("No ") + wideToUtf8(def.displayName) + " API key configured.";
        return false;
    }

    std::string urlUtf8 = effectiveEndpointUrl(cfg);
    if (urlUtf8.empty())
    {
        if (outError) *outError = "No API endpoint URL configured.";
        return false;
    }
    if (urlUtf8.find("://") == std::string::npos)
    {
        urlUtf8 = "http://" + urlUtf8;
    }

    std::wstring wUrl = utf8ToWide(urlUtf8);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[1024]{};
    wchar_t extraBuf[512]{};
    URL_COMPONENTSW uc{};
    uc.dwStructSize     = sizeof(uc);
    uc.lpszHostName     = hostBuf;
    uc.dwHostNameLength = static_cast<DWORD>(sizeof(hostBuf) / sizeof(hostBuf[0]));
    uc.lpszUrlPath      = pathBuf;
    uc.dwUrlPathLength  = static_cast<DWORD>(sizeof(pathBuf) / sizeof(pathBuf[0]));
    uc.lpszExtraInfo    = extraBuf;
    uc.dwExtraInfoLength = static_cast<DWORD>(sizeof(extraBuf) / sizeof(extraBuf[0]));

    if (!WinHttpCrackUrl(wUrl.c_str(), 0, 0, &uc) || uc.dwHostNameLength == 0)
    {
        if (outError) *outError = "Invalid API endpoint URL: " + urlUtf8;
        return false;
    }

    const bool isHttps = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    if (uc.nScheme != INTERNET_SCHEME_HTTPS && uc.nScheme != INTERNET_SCHEME_HTTP)
    {
        if (outError) *outError = "Unsupported URL scheme in endpoint: " + urlUtf8;
        return false;
    }

    std::wstring urlPath(pathBuf);
    if (urlPath.empty() || urlPath == L"/")
    {
        urlPath = L"/v1/chat/completions";
    }
    else if (!endsWithAsciiCI(urlPath, L"/chat/completions") && !endsWithAsciiCI(urlPath, L"/completions"))
    {
        if (urlPath.back() == L'/') urlPath.pop_back();
        if (endsWithAsciiCI(urlPath, L"/v1"))
            urlPath += L"/chat/completions";
        else
            urlPath += L"/v1/chat/completions";
    }
    if (extraBuf[0] != L'\0')
    {
        urlPath += extraBuf;
    }

    std::string model = normalizeModelForProvider(def.id, cfg.model);
    if (model.empty()) model = def.defaultModel;

    std::string body = "{\"model\":\"" + jsonEscape(model) +
                       "\",\"temperature\":0.1,\"messages\":[{\"role\":\"user\",\"content\":\"" +
                       jsonEscape(prompt) + "\"}]}";

    std::wstring headers = L"Content-Type: application/json; charset=utf-8\r\n";
    if (!cfg.apiKey.empty())
    {
        headers += L"Authorization: Bearer " + utf8ToWide(cfg.apiKey) + L"\r\n";
    }
    if (std::string_view(def.id) == "openrouter_api")
    {
        headers += L"X-Title: Slipstream Dog Edition\r\n";
    }

    const bool isLocal = (std::string_view(def.id) == "openai_compat");
    DWORD recvTimeoutMs = isLocal ? 25000u : (isUrgentOutgoing ? 8000u : 12000u);

    thread_local OpenAiWinHttp httpClient;
    int httpStatus = 0;
    std::string respBody;

    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (!httpClient.ensureConnected(hostBuf, uc.nPort, isHttps))
        {
            httpClient.reset();
            if (outError) *outError = "WinHTTP connection init failed";
            return false;
        }

        HINTERNET hRequest = WinHttpOpenRequest(
            httpClient.hConnect,
            L"POST",
            urlPath.c_str(),
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            isHttps ? WINHTTP_FLAG_SECURE : 0);
        if (!hRequest)
        {
            httpClient.reset();
            if (outError) *outError = "WinHttpOpenRequest failed";
            return false;
        }

        WinHttpSetTimeouts(hRequest, 3000, 4000, 6000, static_cast<int>(recvTimeoutMs));

        BOOL ok = WinHttpSendRequest(hRequest,
                                     headers.c_str(), static_cast<DWORD>(headers.size()),
                                     const_cast<char*>(body.data()),
                                     static_cast<DWORD>(body.size()),
                                     static_cast<DWORD>(body.size()), 0) &&
                  WinHttpReceiveResponse(hRequest, nullptr);
        if (!ok)
        {
            DWORD gle = GetLastError();
            WinHttpCloseHandle(hRequest);
            if (gle == ERROR_WINHTTP_TIMEOUT)
            {
                if (outError) *outError = std::string(wideToUtf8(def.displayName)) + " timed out";
                return false;
            }
            httpClient.reset();
            if (attempt == 0) continue;
            if (outError) *outError = "Network request failed (" + std::to_string(gle) + ")";
            return false;
        }

        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest,
                            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX,
                            &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
        httpStatus = static_cast<int>(statusCode);

        respBody.clear();
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0)
        {
            size_t oldSize = respBody.size();
            respBody.resize(oldSize + avail);
            DWORD readBytes = 0;
            if (WinHttpReadData(hRequest, respBody.data() + oldSize, avail, &readBytes))
                respBody.resize(oldSize + readBytes);
            else
            {
                respBody.resize(oldSize);
                break;
            }
        }
        WinHttpCloseHandle(hRequest);
        break;
    }

    if (httpStatus == 200)
    {
        if (extractOpenAIResponseText(respBody, outText) && !outText.empty())
        {
            if (outModelUsed) *outModelUsed = model;
            return true;
        }
        if (outError) *outError = std::string("Empty response from ") + wideToUtf8(def.displayName);
        return false;
    }

    std::string rawErr = "HTTP " + std::to_string(httpStatus);
    std::string msg = extractJsonErrorMessage(respBody);
    if (!msg.empty()) rawErr += ": " + msg;
    if (outError) *outError = rawErr;
    return false;
}

std::wstring quoteWinArgW(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
    {
        return arg;
    }
    std::wstring out;
    out.push_back(L'\"');
    for (auto it = arg.begin(); ; ++it)
    {
        size_t numBackslashes = 0;
        while (it != arg.end() && *it == L'\\')
        {
            ++it;
            ++numBackslashes;
        }
        if (it == arg.end())
        {
            out.append(numBackslashes * 2, L'\\');
            break;
        }
        else if (*it == L'\"')
        {
            out.append(numBackslashes * 2 + 1, L'\\');
            out.push_back(L'\"');
        }
        else
        {
            out.append(numBackslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'\"');
    return out;
}

std::string stripAnsiEscapes(std::string_view sv)
{
    std::string out;
    out.reserve(sv.size());
    for (size_t i = 0; i < sv.size(); ++i)
    {
        unsigned char c = static_cast<unsigned char>(sv[i]);
        if (c == 0x1B && i + 1 < sv.size())
        {
            char next = sv[i + 1];
            if (next == '[')
            {
                i += 2;
                while (i < sv.size() && (static_cast<unsigned char>(sv[i]) < 0x40 || static_cast<unsigned char>(sv[i]) > 0x7E))
                    ++i;
                continue;
            }
            if (next == ']')
            {
                i += 2;
                while (i < sv.size() && sv[i] != '\x07')
                {
                    if (sv[i] == 0x1B && i + 1 < sv.size() && sv[i + 1] == '\\')
                    {
                        ++i;
                        break;
                    }
                    ++i;
                }
                continue;
            }
        }
        if (c != '\r')
        {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

struct TempPromptFileW
{
    std::wstring path;
    ~TempPromptFileW()
    {
        if (!path.empty())
        {
            DeleteFileW(path.c_str());
        }
    }
    bool create(const std::string& utf8Content)
    {
        wchar_t tmpDir[MAX_PATH]{};
        DWORD len = GetTempPathW(MAX_PATH, tmpDir);
        if (len == 0 || len >= MAX_PATH) return false;
        static std::atomic<uint64_t> s_seq{0};
        uint64_t seq = s_seq.fetch_add(1, std::memory_order_relaxed);
        wchar_t fileName[128]{};
        std::swprintf(fileName, 128, L"slipstream_xl8_%lu_%lu_%llu.txt",
                      static_cast<unsigned long>(GetCurrentProcessId()),
                      static_cast<unsigned long>(GetCurrentThreadId()),
                      static_cast<unsigned long long>(seq));
        path = std::wstring(tmpDir) + fileName;

        HANDLE hFile = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                   CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            path.clear();
            return false;
        }
        DWORD total = 0;
        const DWORD size = static_cast<DWORD>(utf8Content.size());
        while (total < size)
        {
            DWORD written = 0;
            if (!WriteFile(hFile, utf8Content.data() + total, size - total, &written, nullptr) || written == 0)
            {
                CloseHandle(hFile);
                DeleteFileW(path.c_str());
                path.clear();
                return false;
            }
            total += written;
        }
        CloseHandle(hFile);
        return true;
    }
};

std::wstring getSafeCliWorkDirW()
{
    wchar_t tmpDir[MAX_PATH]{};
    DWORD len = GetTempPathW(MAX_PATH, tmpDir);
    if (len == 0 || len >= MAX_PATH) return {};
    std::wstring dir = std::wstring(tmpDir) + L"slipstream_xl8_cwd";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring replaceAllW(std::wstring text, const std::wstring& needle, const std::wstring& repl)
{
    if (needle.empty()) return text;
    size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::wstring::npos)
    {
        text.replace(pos, needle.size(), repl);
        pos += repl.size();
    }
    return text;
}

bool runHiddenProcessUtf8(
    const std::wstring& cmdLine,
    const std::wstring& workDir,
    const std::string* stdinData,
    DWORD timeoutMs,
    std::string& outStdout,
    std::string& outError)
{
    outStdout.clear();
    outError.clear();

    SECURITY_ATTRIBUTES sa{};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hOutRead = nullptr, hOutWrite = nullptr;
    HANDLE hErrRead = nullptr, hErrWrite = nullptr;
    if (!CreatePipe(&hOutRead, &hOutWrite, &sa, 0))
    {
        outError = "CreatePipe(stdout) failed";
        return false;
    }
    if (!CreatePipe(&hErrRead, &hErrWrite, &sa, 0))
    {
        CloseHandle(hOutRead);
        CloseHandle(hOutWrite);
        outError = "CreatePipe(stderr) failed";
        return false;
    }
    SetHandleInformation(hOutRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(hErrRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE hInRead = nullptr, hInWrite = nullptr;
    if (stdinData != nullptr)
    {
        if (!CreatePipe(&hInRead, &hInWrite, &sa, 0))
        {
            CloseHandle(hOutRead); CloseHandle(hOutWrite);
            CloseHandle(hErrRead); CloseHandle(hErrWrite);
            outError = "CreatePipe(stdin) failed";
            return false;
        }
        SetHandleInformation(hInWrite, HANDLE_FLAG_INHERIT, 0);
    }
    else
    {
        hInRead = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }

    STARTUPINFOW si{};
    si.cb          = sizeof(si);
    si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput   = hInRead;
    si.hStdOutput  = hOutWrite;
    si.hStdError   = hErrWrite;

    PROCESS_INFORMATION pi{};
    std::wstring mutCmd = cmdLine;
    const wchar_t* cwdPtr = workDir.empty() ? nullptr : workDir.c_str();
    BOOL created = CreateProcessW(
        nullptr, mutCmd.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr, cwdPtr, &si, &pi);

    if (!created)
    {
        DWORD gle = GetLastError();
        if (gle == ERROR_FILE_NOT_FOUND || gle == ERROR_BAD_EXE_FORMAT || gle == ERROR_INVALID_PARAMETER)
        {
            std::wstring wrapped = L"cmd.exe /d /s /c \"" + cmdLine + L"\"";
            created = CreateProcessW(
                nullptr, wrapped.data(), nullptr, nullptr, TRUE,
                CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr, cwdPtr, &si, &pi);
        }
    }

    // Parent closes child ends immediately so EOF triggers cleanly on exit
    if (hOutWrite) { CloseHandle(hOutWrite); hOutWrite = nullptr; }
    if (hErrWrite) { CloseHandle(hErrWrite); hErrWrite = nullptr; }
    if (hInRead && hInRead != INVALID_HANDLE_VALUE) { CloseHandle(hInRead); hInRead = nullptr; }

    if (!created)
    {
        DWORD gle = GetLastError();
        if (hInWrite) CloseHandle(hInWrite);
        CloseHandle(hOutRead);
        CloseHandle(hErrRead);
        outError = "Failed to launch CLI process (Win32 error " + std::to_string(gle) + ")";
        return false;
    }

    std::string rawOut, rawErr;
    auto drainPipe = [](HANDLE hPipe, std::string* dst) {
        char buf[4096];
        DWORD readBytes = 0;
        while (ReadFile(hPipe, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0)
        {
            if (dst->size() < 262144)
            {
                dst->append(buf, readBytes);
            }
        }
    };

    std::thread stdinWriter;
    if (hInWrite)
    {
        std::string payload = stdinData ? *stdinData : std::string();
        stdinWriter = std::thread([hInWrite, payload = std::move(payload)]() {
            size_t off = 0;
            while (off < payload.size())
            {
                DWORD chunk = static_cast<DWORD>(std::min<size_t>(payload.size() - off, 32768));
                DWORD written = 0;
                if (!WriteFile(hInWrite, payload.data() + off, chunk, &written, nullptr) || written == 0)
                    break;
                off += written;
            }
            CloseHandle(hInWrite);
        });
    }

    std::thread outThread(drainPipe, hOutRead, &rawOut);
    std::thread errThread(drainPipe, hErrRead, &rawErr);

    bool timedOut = false;
    bool aborted  = false;
    const ULONGLONG t0 = GetTickCount64();
    while (true)
    {
        DWORD w = WaitForSingleObject(pi.hProcess, 50);
        if (w == WAIT_OBJECT_0) break;
        if (g_shuttingDown.load(std::memory_order_relaxed))
        {
            aborted = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 500);
            break;
        }
        if (GetTickCount64() - t0 >= timeoutMs)
        {
            timedOut = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 500);
            break;
        }
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);

    if (stdinWriter.joinable()) stdinWriter.join();
    outThread.join();
    errThread.join();

    CloseHandle(hOutRead);
    CloseHandle(hErrRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    std::string cleanOut = trimUtf8(stripAnsiEscapes(rawOut));
    std::string cleanErr = trimUtf8(stripAnsiEscapes(rawErr));

    if (aborted)
    {
        outError = "Viewer shutting down";
        return false;
    }
    if (timedOut)
    {
        outError = "CLI timed out after " + std::to_string(timeoutMs / 1000) + " s";
        if (!cleanErr.empty()) outError += " (" + cleanErr.substr(0, 180) + ")";
        return false;
    }
    if (exitCode != 0)
    {
        outError = "CLI exited with code " + std::to_string(exitCode);
        std::string detail = !cleanErr.empty() ? cleanErr : cleanOut;
        if (!detail.empty()) outError += ": " + detail.substr(0, 220);
        return false;
    }

    outStdout = cleanOut;
    if (outStdout.empty())
    {
        outError = !cleanErr.empty() ? ("CLI returned empty stdout: " + cleanErr.substr(0, 200))
                                     : "CLI returned empty output";
        return false;
    }
    return true;
}

bool hasExplicitAgyEffortSuffix(const std::string& model)
{
    static const char* const kSuffixes[] = { "-low", "-medium", "-high", "-xhigh", "-none", "-max" };
    std::string lower = model;
    for (char& c : lower)
    {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    for (const char* sfx : kSuffixes)
    {
        size_t len = std::strlen(sfx);
        if (lower.size() >= len && lower.compare(lower.size() - len, len, sfx) == 0)
            return true;
    }
    return false;
}

bool callCliProviderPrompt(
    const TranslatorConfig& cfg,
    const ProviderDef& def,
    const std::string& prompt,
    bool isUrgentOutgoing,
    std::string& outText,
    std::string* outModelUsed,
    std::string* outError)
{
    outText.clear();
    std::string model = normalizeModelForProvider(def.id, cfg.model);
    DWORD timeoutMs = isUrgentOutgoing ? 45000u : 55000u;
    std::wstring workDir = getSafeCliWorkDirW();

    if (def.kind == ProviderKind::AgyCli)
    {
        std::wstring exe = resolveCliExecutableW(def.id, cfg.cliCommand);
        if (exe.empty())
        {
            if (outError) *outError = "Antigravity CLI (agy) not found on PATH or %LOCALAPPDATA%\\agy\\bin\\agy.exe";
            return false;
        }
        std::wstring cmd = quoteWinArgW(exe) +
                           L" --output-format text --disable-slash-commands --print-timeout " +
                           (isUrgentOutgoing ? L"40s" : L"50s");
        if (!model.empty())
        {
            cmd += L" --model " + quoteWinArgW(utf8ToWide(model));
        }
        if (model.empty() || !hasExplicitAgyEffortSuffix(model))
        {
            cmd += L" --effort low";
        }
        // CRITICAL: -p must immediately precede the prompt argument (never put flags after -p).
        cmd += L" -p " + quoteWinArgW(utf8ToWide(prompt));

        std::string localErr;
        if (!runHiddenProcessUtf8(cmd, workDir, nullptr, timeoutMs, outText, localErr))
        {
            if (outError) *outError = localErr;
            return false;
        }
        outText = stripThinkTags(outText);
        if (outModelUsed) *outModelUsed = model.empty() ? "agy-default" : model;
        return !outText.empty();
    }

    if (def.kind == ProviderKind::GrokCli)
    {
        std::wstring exe = resolveCliExecutableW(def.id, cfg.cliCommand);
        if (exe.empty())
        {
            if (outError) *outError = "Grok CLI (grok) not found on PATH or %USERPROFILE%\\.grok\\bin\\grok.exe";
            return false;
        }
        TempPromptFileW tmpPrompt;
        if (!tmpPrompt.create(prompt))
        {
            if (outError) *outError = "Failed to create temporary prompt file for Grok CLI";
            return false;
        }
        std::wstring cmd = quoteWinArgW(exe) +
                           L" --output-format plain --max-turns 1 --no-plan --no-subagents --disable-web-search";
        if (!model.empty())
        {
            cmd += L" --model " + quoteWinArgW(utf8ToWide(model));
        }
        cmd += L" --prompt-file " + quoteWinArgW(tmpPrompt.path);

        std::string localErr;
        bool ok = runHiddenProcessUtf8(cmd, workDir, nullptr, timeoutMs, outText, localErr);
        if (!ok)
        {
            if (outError) *outError = localErr;
            return false;
        }
        outText = stripThinkTags(outText);
        if (outModelUsed) *outModelUsed = model.empty() ? "grok-default" : model;
        return !outText.empty();
    }

    // Custom CLI template
    std::string tmplUtf8 = trimUtf8(cfg.cliCommand);
    if (tmplUtf8.empty())
    {
        if (outError) *outError = "Custom CLI command template is empty.";
        return false;
    }
    std::wstring cmd = utf8ToWide(tmplUtf8);
    cmd = replaceAllW(cmd, L"{model}", model.empty() ? std::wstring() : quoteWinArgW(utf8ToWide(model)));

    TempPromptFileW tmpPrompt;
    const std::string* stdinPtr = nullptr;
    if (cmd.find(L"{prompt_file}") != std::wstring::npos)
    {
        if (!tmpPrompt.create(prompt))
        {
            if (outError) *outError = "Failed to create temporary prompt file for Custom CLI";
            return false;
        }
        cmd = replaceAllW(cmd, L"{prompt_file}", quoteWinArgW(tmpPrompt.path));
    }
    else if (cmd.find(L"{prompt}") != std::wstring::npos)
    {
        cmd = replaceAllW(cmd, L"{prompt}", quoteWinArgW(utf8ToWide(prompt)));
    }
    else
    {
        stdinPtr = &prompt;
    }

    std::string localErr;
    if (!runHiddenProcessUtf8(cmd, workDir, stdinPtr, timeoutMs, outText, localErr))
    {
        if (outError) *outError = localErr;
        return false;
    }
    outText = stripThinkTags(outText);
    if (outModelUsed) *outModelUsed = model.empty() ? "custom-cli" : model;
    return !outText.empty();
}

bool callTranslatorPrompt(
    const TranslatorConfig& cfg,
    const std::string& prompt,
    bool isUrgentOutgoing,
    bool strictModelOnly,
    std::string& outText,
    std::string* outModelUsed = nullptr,
    std::string* outError = nullptr)
{
    const ProviderDef& def = findProviderDef(cfg.provider);
    switch (def.kind)
    {
        case ProviderKind::GeminiApi:
            return callGeminiPrompt(
                cfg.apiKey, cfg.model, prompt, isUrgentOutgoing, strictModelOnly, outText, outModelUsed, outError);
        case ProviderKind::OpenAiCompatApi:
            return callOpenAICompatPrompt(
                cfg, def, prompt, isUrgentOutgoing, outText, outModelUsed, outError);
        case ProviderKind::AgyCli:
        case ProviderKind::GrokCli:
        case ProviderKind::CustomCli:
            return callCliProviderPrompt(
                cfg, def, prompt, isUrgentOutgoing, outText, outModelUsed, outError);
    }
    if (outError) *outError = "Unknown translation provider.";
    return false;
}

// Strip leading "[[LANG:...]]" tag if present, extracting the detected language name.
std::string extractLangTagAndStrip(const std::string& raw, std::string& outDetectedLang)
{
    outDetectedLang.clear();
    std::string s = trimUtf8(raw);
    if (s.rfind("[[LANG:", 0) == 0)
    {
        size_t close = s.find("]]");
        if (close != std::string::npos && close > 7 && close < 64)
        {
            std::string lang = trimUtf8(std::string_view(s.data() + 7, close - 7));
            std::string lower = lang;
            for (char& c : lower)
            {
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            }
            if (!lang.empty() && lower != "unknown" && lower != "none" && lower != "n/a" && lower != "ambiguous")
            {
                outDetectedLang = lang;
            }
            return trimUtf8(std::string_view(s.data() + close + 2, s.size() - (close + 2)));
        }
    }
    return s;
}

// Translate a single chat message into targetLang
bool translateSingleText(
    const TranslatorConfig& cfg,
    const std::string& targetLang,
    const std::string& text,
    bool isUrgentOutgoing,
    std::string& outTranslated,
    std::string* outModelUsed = nullptr,
    std::string* outError = nullptr,
    bool strictModelOnly = false)
{
    std::string prompt =
        "You are a real-time chat translator inside Second Life.\n"
        "Auto-detect the source language of the message below and translate it into " + targetLang + ".\n"
        "Rules:\n"
        "- If the message is already in " + targetLang + ", output it unchanged.\n"
        "- Preserve avatar names/nicknames (such as \"shoop\"), SLURLs, URLs, and emojis.\n"
        "- Understand conversational chat (e.g. \"estas shoop\" = \"are you there shoop\", \"salgo shoop\" = \"I'm leaving shoop\").\n"
        "- Output ONLY the translated message text itself, with no quotes, no prefixes, and no explanation.\n\n"
        "Message:\n" + text;

    return callTranslatorPrompt(
        cfg, prompt, isUrgentOutgoing, strictModelOnly, outTranslated, outModelUsed, outError);
}

// Translate a single incoming message into targetLang AND detect its source language in one API call
bool translateIncomingSingleWithDetect(
    const TranslatorConfig& cfg,
    const std::string& targetLang,
    const std::string& text,
    std::string& outTranslated,
    std::string& outDetectedLang,
    std::string* outError = nullptr)
{
    outTranslated.clear();
    outDetectedLang.clear();

    std::string prompt =
        "You are a real-time chat translator inside Second Life.\n"
        "Auto-detect the source language of the message below and translate it into " + targetLang + ".\n"
        "Rules:\n"
        "- Prefix your response with [[LANG:<SourceLanguage>]] followed by a single space and the translation (e.g. [[LANG:Spanish]] are you there shoop).\n"
        "- Use standard English language names inside [[LANG:...]] (e.g. Spanish, French, Portuguese, German, Italian, Japanese, Korean, Russian, English).\n"
        "- If the message is purely ambiguous (only names, emojis, laughter, or short interjections like \"ok\", \"haha\", \"lol\"), use [[LANG:Unknown]].\n"
        "- If the message is already in " + targetLang + ", keep the message text unchanged after the [[LANG:...]] tag.\n"
        "- Preserve avatar names/nicknames (such as \"shoop\"), SLURLs, URLs, and emojis.\n"
        "- Understand conversational chat (e.g. \"estas shoop\" = \"are you there shoop\", \"salgo shoop\" = \"I'm leaving shoop\").\n"
        "- Output ONLY the [[LANG:...]] tag and translated message text, with no quotes and no explanation.\n\n"
        "Message:\n" + text;

    std::string raw;
    if (!callTranslatorPrompt(cfg, prompt, false, false, raw, nullptr, outError) || raw.empty())
        return false;

    outTranslated = extractLangTagAndStrip(raw, outDetectedLang);
    return !outTranslated.empty();
}

// Single-shot fallback when Language Match is ON and we have a recent incoming message whose language wasn't cached yet
bool translateOutgoingMatchingReference(
    const TranslatorConfig& cfg,
    const std::string& referenceIncomingText,
    const std::string& fallbackTargetLang,
    const std::string& outgoingBody,
    std::string& outTranslated,
    std::string& outDetectedLang,
    std::string* outError = nullptr)
{
    outTranslated.clear();
    outDetectedLang.clear();

    std::string prompt =
        "You are a real-time chat translator inside Second Life.\n"
        "Step 1: Identify the language of the Reference Incoming Message below.\n"
        "  - If the Reference Incoming Message is ambiguous (only names, emojis, or interjections like \"ok\"/\"haha\"), use " + fallbackTargetLang + " as the target language.\n"
        "Step 2: Translate the Outgoing Reply below into that exact target language.\n"
        "Rules:\n"
        "- Prefix your output with [[LANG:<TargetLanguage>]] followed by a single space and the translated Outgoing Reply (e.g. [[LANG:French]] Bonjour!).\n"
        "- If the Outgoing Reply is already in that target language, keep it unchanged after the [[LANG:...]] tag.\n"
        "- Preserve avatar names/nicknames (such as \"shoop\"), SLURLs, URLs, and emojis.\n"
        "- Output ONLY the [[LANG:...]] tag and translated Outgoing Reply, with no quotes and no explanation.\n\n"
        "Reference Incoming Message:\n" + referenceIncomingText + "\n\n"
        "Outgoing Reply:\n" + outgoingBody;

    std::string raw;
    if (!callTranslatorPrompt(cfg, prompt, true, false, raw, nullptr, outError) || raw.empty())
        return false;

    outTranslated = extractLangTagAndStrip(raw, outDetectedLang);
    return !outTranslated.empty();
}

// Lightweight language-only detector for proactive background detection when Lang Match is toggled ON
bool detectLanguageOnly(
    const TranslatorConfig& cfg,
    const std::string& text,
    std::string& outDetectedLang)
{
    outDetectedLang.clear();
    std::string prompt =
        "Identify the language of the following Second Life chat message.\n"
        "Output ONLY [[LANG:<LanguageName>]] in English (e.g. [[LANG:Spanish]], [[LANG:Portuguese]], [[LANG:Japanese]], [[LANG:English]]).\n"
        "If the message is ambiguous (only names, emojis, or interjections like \"ok\"/\"haha\"), output [[LANG:Unknown]].\n\n"
        "Message:\n" + text;

    std::string raw;
    if (!callTranslatorPrompt(cfg, prompt, false, false, raw))
        return false;

    extractLangTagAndStrip(raw, outDetectedLang);
    return !outDetectedLang.empty();
}

struct IncomingJob
{
    void*       chatHistory = nullptr;
    std::string body;
    std::string incomingLang;
};

struct DetectedLangEntry
{
    void*       chatHistory = nullptr;
    std::string origBody;
    std::string detectedLang;
};

// Translate a batch of incoming messages into targetLang in a single API/CLI call, capturing detected languages
void translateIncomingBatch(
    const TranslatorConfig& cfg,
    const std::string& targetLang,
    const std::vector<IncomingJob>& batch,
    std::vector<std::pair<std::string, std::string>>& outCacheEntries,
    std::vector<DetectedLangEntry>& outDetectedLangs)
{
    outCacheEntries.clear();
    outDetectedLangs.clear();
    if (batch.empty() || !isConfigReadyForTranslation(cfg)) return;

    if (batch.size() == 1)
    {
        std::string xl8, detLang, err;
        if (translateIncomingSingleWithDetect(cfg, targetLang, batch[0].body, xl8, detLang, &err) && !xl8.empty())
        {
            outCacheEntries.emplace_back(targetLang + "\n" + batch[0].body, xl8);
            if (!detLang.empty())
            {
                outDetectedLangs.push_back(DetectedLangEntry{batch[0].chatHistory, batch[0].body, detLang});
            }
        }
        else if (!err.empty())
        {
            std::string logMsg = "[ChatTranslator] Incoming translation error: " + err;
            xl8Log(1, logMsg.c_str());
        }
        return;
    }

    std::string prompt =
        "You are a real-time chat translator inside Second Life.\n"
        "Auto-detect the source language of each numbered message below and translate it into " + targetLang + ".\n"
        "Rules:\n"
        "- For each item, output its exact <<<N>>> tag on its own line, followed on the next line by [[LANG:<SourceLanguage>]] <translated text>.\n"
        "- Use standard English language names inside [[LANG:...]] (e.g. Spanish, French, Portuguese, Japanese, English).\n"
        "- If a message is purely ambiguous (only names, emojis, or short interjections like \"ok\"/\"haha\"), use [[LANG:Unknown]].\n"
        "- If a message is already in " + targetLang + ", keep it unchanged after the [[LANG:...]] tag.\n"
        "- Preserve avatar names/nicknames (such as \"shoop\"), SLURLs, URLs, and emojis.\n"
        "- Understand conversational chat (e.g. \"estas shoop\" = \"are you there shoop\", \"salgo shoop\" = \"I'm leaving shoop\").\n"
        "- Output ONLY the <<<N>>> tags and [[LANG:...]] translated lines, with no extra text.\n\n";

    for (size_t i = 0; i < batch.size(); ++i)
    {
        prompt += "<<<" + std::to_string(i) + ">>>\n" + batch[i].body + "\n";
    }

    std::string resp, batchErr;
    if (callTranslatorPrompt(cfg, prompt, false, false, resp, nullptr, &batchErr) && !resp.empty())
    {
        for (size_t i = 0; i < batch.size(); ++i)
        {
            std::string tag = "<<<" + std::to_string(i) + ">>>";
            size_t pos = resp.find(tag);
            if (pos == std::string::npos) continue;
            size_t start = pos + tag.size();
            size_t nextTag = resp.find("<<<", start);
            std::string piece = (nextTag != std::string::npos)
                ? trimUtf8(std::string_view(resp.data() + start, nextTag - start))
                : trimUtf8(std::string_view(resp.data() + start, resp.size() - start));
            std::string detLang;
            std::string clean = extractLangTagAndStrip(piece, detLang);
            if (!clean.empty())
            {
                outCacheEntries.emplace_back(targetLang + "\n" + batch[i].body, clean);
                if (!detLang.empty())
                {
                    outDetectedLangs.push_back(DetectedLangEntry{batch[i].chatHistory, batch[i].body, detLang});
                }
            }
        }
    }
    else if (!batchErr.empty())
    {
        std::string logMsg = "[ChatTranslator] Batch incoming translation error: " + batchErr;
        xl8Log(1, logMsg.c_str());
    }
}

// Forward declarations for per-conversation detected language tracking
void        updateDetectedLangForHistory(void* chatHistoryPtr, const std::string& lang);
std::string getDetectedLangForHistory(void* chatHistoryPtr);

// -----------------------------------------------------------------------------
// Background Worker Thread & Main-Thread Message Pump
// -----------------------------------------------------------------------------
constexpr UINT WM_XL8_MAIN_REFRESH_HISTORY = WM_APP + 301;
constexpr UINT WM_XL8_MAIN_SEND_OUTGOING   = WM_APP + 302;

struct OutgoingIMJob
{
    void*       floater          = nullptr;
    void*       chatHistory      = nullptr;
    std::string text;
    bool        langMatchOn      = false;
    std::string detectedLang;
    std::string lastIncomingBody;
};

struct OutgoingChatJob
{
    std::string text;
    int         type           = 1;
    bool        animate        = true;
    int         defaultChannel = 0;
};

struct DetectLangJob
{
    void*       chatHistory = nullptr;
    std::string body;
};

std::mutex                  g_outMutex;
std::condition_variable     g_outCv;
std::deque<OutgoingIMJob>   g_pendingOutIMs;
std::deque<OutgoingChatJob> g_pendingOutChats;

std::mutex                  g_inMutex;
std::condition_variable     g_inCv;
std::deque<IncomingJob>     g_pendingIncoming;
std::deque<DetectLangJob>   g_pendingDetectLangs;

std::mutex                  g_readyOutMutex;
std::deque<OutgoingIMJob>   g_readyOutIMs;
std::deque<OutgoingChatJob> g_readyOutChats;

std::atomic<HWND>           g_mainPumpHwnd{nullptr};
std::atomic<HWND>           g_settingsHwnd{nullptr};
std::once_flag              g_outWorkerOnce;
std::once_flag              g_inWorkersOnce;
std::once_flag              g_settingsThreadOnce;

LRESULT CALLBACK MainPumpWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
        case WM_XL8_MAIN_REFRESH_HISTORY:
            SetTimer(hwnd, 1, 100, nullptr);
            return 0;

        case WM_TIMER:
            if (wParam == 1)
            {
                KillTimer(hwnd, 1);
                if (g_fnProcessStyleUpdate)
                {
                    g_fnProcessStyleUpdate(false);
                }
                return 0;
            }
            break;

        case WM_XL8_MAIN_SEND_OUTGOING:
        {
            std::deque<OutgoingIMJob>   ims;
            std::deque<OutgoingChatJob> chats;
            {
                std::lock_guard<std::mutex> lk(g_readyOutMutex);
                ims.swap(g_readyOutIMs);
                chats.swap(g_readyOutChats);
            }

            uintptr_t expectedVt = g_imSessionVtable.load();
            for (const auto& job : ims)
            {
                if (!job.floater || !g_origIMSessionSendMsg) continue;
                if (IsBadReadPtr(job.floater, 64)) continue;
                if (expectedVt && *reinterpret_cast<uintptr_t*>(job.floater) != expectedVt) continue;

                ScopedMsvcString scoped(job.text);
                g_bypassSendMsgHook = true;
                g_origIMSessionSendMsg(job.floater, &scoped.s);
                g_bypassSendMsgHook = false;
            }

            for (const auto& chat : chats)
            {
                if (!g_origSendChatFromViewer) continue;
                ScopedMsvcString scoped(chat.text);
                g_bypassSendChatHook = true;
                g_origSendChatFromViewer(&scoped.s, chat.type, chat.animate, chat.defaultChannel);
                g_bypassSendChatHook = false;
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ensureMainThreadPump()
{
    if (g_mainPumpHwnd.load(std::memory_order_relaxed)) return;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = MainPumpWndProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SlipstreamGeminiXl8MainPump";
    RegisterClassExW(&wc);

    HWND h = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0,
                             HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    g_mainPumpHwnd.store(h, std::memory_order_release);
}

// Dedicated fast-lane worker for user-typed outgoing IMs and nearby chat (never blocked by incoming bursts)
void outgoingWorkerMain()
{
    while (!g_shuttingDown.load())
    {
        OutgoingIMJob   outIM{};
        bool            hasOutIM = false;
        OutgoingChatJob outChat{};
        bool            hasOutChat = false;

        {
            std::unique_lock<std::mutex> lk(g_outMutex);
            g_outCv.wait(lk, []() {
                return g_shuttingDown.load() ||
                       !g_pendingOutIMs.empty() ||
                       !g_pendingOutChats.empty();
            });
            if (g_shuttingDown.load()) break;

            if (!g_pendingOutIMs.empty())
            {
                outIM = std::move(g_pendingOutIMs.front());
                g_pendingOutIMs.pop_front();
                hasOutIM = true;
            }
            else if (!g_pendingOutChats.empty())
            {
                outChat = std::move(g_pendingOutChats.front());
                g_pendingOutChats.pop_front();
                hasOutChat = true;
            }
        }

        TranslatorConfig cfg;
        {
            std::lock_guard<std::mutex> lk(g_cfgMutex);
            cfg = g_cfg;
        }

        if (hasOutIM)
        {
            bool isMeSpace = (outIM.text.rfind("/me ", 0) == 0);
            bool isMeApost = (!isMeSpace && outIM.text.rfind("/me'", 0) == 0);
            std::string body = isMeSpace ? outIM.text.substr(4) : (isMeApost ? outIM.text.substr(3) : outIM.text);
            std::string translated, outErr;
            bool ok = false;

            if (outIM.langMatchOn)
            {
                std::string matchLang = getDetectedLangForHistory(outIM.chatHistory);
                if (matchLang.empty()) matchLang = outIM.detectedLang;

                if (!matchLang.empty())
                {
                    ok = translateSingleText(cfg, matchLang, body, true, translated, nullptr, &outErr);
                }
                else if (!outIM.lastIncomingBody.empty())
                {
                    std::string detLang;
                    ok = translateOutgoingMatchingReference(
                        cfg, outIM.lastIncomingBody, cfg.outgoingLang, body, translated, detLang, &outErr);
                    if (!detLang.empty())
                    {
                        updateDetectedLangForHistory(outIM.chatHistory, detLang);
                        {
                            std::lock_guard<std::mutex> lk(g_cacheMutex);
                            g_detectedLangCache[outIM.lastIncomingBody] = detLang;
                        }
                        appendLangCacheToDisk({{outIM.lastIncomingBody, detLang}});
                    }
                }
                else
                {
                    ok = translateSingleText(cfg, cfg.outgoingLang, body, true, translated, nullptr, &outErr);
                }
            }
            else
            {
                ok = translateSingleText(cfg, cfg.outgoingLang, body, true, translated, nullptr, &outErr);
            }

            if (!ok && !outErr.empty())
            {
                std::string msg = "[ChatTranslator] Outgoing IM translation fallback (" + outErr + ")";
                xl8Log(1, msg.c_str());
            }

            if (ok && !translated.empty())
            {
                if (isMeSpace)
                    outIM.text = "/me " + translated;
                else if (isMeApost)
                    outIM.text = (!translated.empty() && translated[0] == '\'') ? ("/me" + translated) : ("/me " + translated);
                else
                    outIM.text = translated;
            }
            {
                std::lock_guard<std::mutex> lk(g_readyOutMutex);
                g_readyOutIMs.push_back(std::move(outIM));
            }
            if (HWND pump = g_mainPumpHwnd.load())
                PostMessageW(pump, WM_XL8_MAIN_SEND_OUTGOING, 0, 0);
        }
        else if (hasOutChat)
        {
            bool isMeSpace = (outChat.text.rfind("/me ", 0) == 0);
            bool isMeApost = (!isMeSpace && outChat.text.rfind("/me'", 0) == 0);
            std::string body = isMeSpace ? outChat.text.substr(4) : (isMeApost ? outChat.text.substr(3) : outChat.text);
            std::string translated, outErr;
            bool ok = translateSingleText(cfg, cfg.outgoingLang, body, true, translated, nullptr, &outErr);
            if (!ok && !outErr.empty())
            {
                std::string msg = "[ChatTranslator] Outgoing chat translation fallback (" + outErr + ")";
                xl8Log(1, msg.c_str());
            }
            if (ok && !translated.empty())
            {
                if (isMeSpace)
                    outChat.text = "/me " + translated;
                else if (isMeApost)
                    outChat.text = (!translated.empty() && translated[0] == '\'') ? ("/me" + translated) : ("/me " + translated);
                else
                    outChat.text = translated;
            }
            {
                std::lock_guard<std::mutex> lk(g_readyOutMutex);
                g_readyOutChats.push_back(std::move(outChat));
            }
            if (HWND pump = g_mainPumpHwnd.load())
                PostMessageW(pump, WM_XL8_MAIN_SEND_OUTGOING, 0, 0);
        }
    }
}

// Parallel incoming pool worker (2 threads, LIFO coalesced batches of up to 10 lines)
void incomingWorkerMain()
{
    while (!g_shuttingDown.load())
    {
        DetectLangJob            detectJob{};
        bool                     hasDetect = false;
        std::vector<IncomingJob> inBatch;
        std::string              targetLang;

        {
            std::unique_lock<std::mutex> lk(g_inMutex);
            g_inCv.wait(lk, []() {
                return g_shuttingDown.load() ||
                       !g_pendingIncoming.empty() ||
                       !g_pendingDetectLangs.empty();
            });
            if (g_shuttingDown.load()) break;

            if (!g_pendingIncoming.empty())
            {
                // Coalesce quick bursts (25 ms) so multiple rapid club lines batch cleanly
                lk.unlock();
                Sleep(25);
                lk.lock();
                if (!g_pendingIncoming.empty())
                {
                    targetLang = g_pendingIncoming.back().incomingLang;
                    while (!g_pendingIncoming.empty() && inBatch.size() < 10 &&
                           g_pendingIncoming.back().incomingLang == targetLang)
                    {
                        inBatch.push_back(std::move(g_pendingIncoming.back()));
                        g_pendingIncoming.pop_back();
                    }
                    std::reverse(inBatch.begin(), inBatch.end());
                }
            }
            else if (!g_pendingDetectLangs.empty())
            {
                detectJob = std::move(g_pendingDetectLangs.front());
                g_pendingDetectLangs.pop_front();
                hasDetect = true;
            }
        }

        TranslatorConfig cfg;
        {
            std::lock_guard<std::mutex> lk(g_cfgMutex);
            cfg = g_cfg;
        }
        if (targetLang.empty()) targetLang = cfg.incomingLang;

        if (!inBatch.empty())
        {
            std::vector<std::pair<std::string, std::string>> results;
            std::vector<DetectedLangEntry> detectedLangs;
            translateIncomingBatch(cfg, targetLang, inBatch, results, detectedLangs);

            std::vector<std::pair<std::string, std::string>> langDiskEntries;
            bool anyTextChanged = false;
            {
                std::lock_guard<std::mutex> lk(g_cacheMutex);
                for (const auto& job : inBatch)
                {
                    g_inFlightIncoming.erase(job.incomingLang + "\n" + job.body);
                    g_inFlightIncoming.erase(targetLang + "\n" + job.body);
                }
                for (const auto& kv : results)
                {
                    if (kv.first == targetLang + "\n" + kv.second)
                    {
                        g_alreadyInIncomingLang.insert(kv.first);
                    }
                    else
                    {
                        g_incomingCache[kv.first] = kv.second;
                        g_alreadyInIncomingLang.insert(targetLang + "\n" + kv.second);
                        anyTextChanged = true;
                    }
                }
                for (const auto& d : detectedLangs)
                {
                    if (!d.origBody.empty() && !d.detectedLang.empty())
                    {
                        auto it = g_detectedLangCache.find(d.origBody);
                        if (it == g_detectedLangCache.end() || it->second != d.detectedLang)
                        {
                            g_detectedLangCache[d.origBody] = d.detectedLang;
                            langDiskEntries.emplace_back(d.origBody, d.detectedLang);
                        }
                    }
                }
            }

            // Update per-conversation detected language in chronological order (newest wins)
            for (const auto& d : detectedLangs)
            {
                updateDetectedLangForHistory(d.chatHistory, d.detectedLang);
            }

            if (!langDiskEntries.empty())
            {
                appendLangCacheToDisk(langDiskEntries);
            }

            if (!results.empty())
            {
                appendCacheToDisk(results);
                if (anyTextChanged)
                {
                    if (HWND pump = g_mainPumpHwnd.load())
                        PostMessageW(pump, WM_XL8_MAIN_REFRESH_HISTORY, 0, 0);
                }
            }
        }
        else if (hasDetect)
        {
            if (isConfigReadyForTranslation(cfg) && !detectJob.body.empty())
            {
                std::string detLang;
                if (detectLanguageOnly(cfg, detectJob.body, detLang) && !detLang.empty())
                {
                    updateDetectedLangForHistory(detectJob.chatHistory, detLang);
                    bool needSave = false;
                    {
                        std::lock_guard<std::mutex> lk(g_cacheMutex);
                        auto it = g_detectedLangCache.find(detectJob.body);
                        if (it == g_detectedLangCache.end() || it->second != detLang)
                        {
                            g_detectedLangCache[detectJob.body] = detLang;
                            needSave = true;
                        }
                    }
                    if (needSave)
                    {
                        appendLangCacheToDisk({{detectJob.body, detLang}});
                    }
                }
            }
        }
    }
}

void ensureOutgoingWorker()
{
    std::call_once(g_outWorkerOnce, []() {
        std::thread(outgoingWorkerMain).detach();
    });
}

void ensureIncomingWorkers()
{
    std::call_once(g_inWorkersOnce, []() {
        std::thread(incomingWorkerMain).detach();
        std::thread(incomingWorkerMain).detach();
    });
}

void ensureWorkerThread()
{
    ensureOutgoingWorker();
    ensureIncomingWorkers();
}

// -----------------------------------------------------------------------------
// Settings Gear Dialog (Dark-Themed Win32 Window)
// -----------------------------------------------------------------------------
constexpr UINT WM_XL8_UI_SHOW      = WM_APP + 401;
constexpr UINT WM_XL8_UI_TEST_DONE = WM_APP + 402;

enum SettingsCtrlId : int
{
    IDC_API_KEY_EDIT     = 2001,
    IDC_CHK_SHOW_KEY     = 2002,
    IDC_BTN_TEST_KEY     = 2003,
    IDC_OUT_LANG_COMBO   = 2004,
    IDC_IN_LANG_COMBO    = 2005,
    IDC_CHK_NEARBY_CHAT  = 2006,
    IDC_BTN_CLEAR_CACHE  = 2007,
    IDC_BTN_SAVE         = 2008,
    IDC_BTN_CLOSE        = 2009,
    IDC_MODEL_COMBO      = 2010,
    IDC_PROVIDER_COMBO   = 2011,
    IDC_ENDPOINT_EDIT    = 2012,
};

struct SettingsUI
{
    HWND    hWnd            = nullptr;
    HWND    hComboProvider  = nullptr;
    HWND    hLblEndpoint    = nullptr;
    HWND    hEditEndpoint   = nullptr;
    HWND    hLblApiKey      = nullptr;
    HWND    hEditKey        = nullptr;
    HWND    hChkShowKey     = nullptr;
    HWND    hBtnTestKey     = nullptr;
    HWND    hComboOutLang   = nullptr;
    HWND    hComboInLang    = nullptr;
    HWND    hComboModel     = nullptr;
    HWND    hChkNearbyChat  = nullptr;
    HWND    hBtnClearCache  = nullptr;
    HWND    hBtnSave        = nullptr;
    HWND    hBtnClose       = nullptr;
    HWND    hLblStatus      = nullptr;

    HFONT   hFontReg        = nullptr;
    HFONT   hFontBold       = nullptr;
    HBRUSH  hBrBg           = nullptr;
    HBRUSH  hBrPanel        = nullptr;
    HBRUSH  hBrBanner       = nullptr;

    std::string                                     activeProvider = "gemini";
    std::unordered_map<std::string, ProviderDraft>  drafts;
    bool                                            populating     = false;
};

SettingsUI* g_settingsUi = nullptr;
std::mutex  g_testStatusMutex;
std::wstring g_testStatusMsg;

static const wchar_t* const kCommonLanguages[] = {
    L"Afrikaans",
    L"Albanian",
    L"Amharic",
    L"Arabic",
    L"Armenian",
    L"Assamese",
    L"Aymara",
    L"Azerbaijani",
    L"Bambara",
    L"Basque",
    L"Belarusian",
    L"Bengali",
    L"Bhojpuri",
    L"Bosnian",
    L"Bulgarian",
    L"Burmese",
    L"Catalan",
    L"Cebuano",
    L"Chichewa",
    L"Chinese (Cantonese)",
    L"Chinese (Simplified)",
    L"Chinese (Traditional)",
    L"Corsican",
    L"Croatian",
    L"Czech",
    L"Danish",
    L"Dhivehi",
    L"Dogri",
    L"Dutch",
    L"English",
    L"Esperanto",
    L"Estonian",
    L"Ewe",
    L"Filipino / Tagalog",
    L"Finnish",
    L"French",
    L"Frisian",
    L"Galician",
    L"Georgian",
    L"German",
    L"Greek",
    L"Guarani",
    L"Gujarati",
    L"Haitian Creole",
    L"Hausa",
    L"Hawaiian",
    L"Hebrew",
    L"Hindi",
    L"Hmong",
    L"Hungarian",
    L"Icelandic",
    L"Igbo",
    L"Ilocano",
    L"Indonesian",
    L"Irish",
    L"Italian",
    L"Japanese",
    L"Javanese",
    L"Kannada",
    L"Kazakh",
    L"Khmer",
    L"Kinyarwanda",
    L"Konkani",
    L"Korean",
    L"Krio",
    L"Kurdish (Kurmanji)",
    L"Kurdish (Sorani)",
    L"Kyrgyz",
    L"Lao",
    L"Latin",
    L"Latvian",
    L"Lingala",
    L"Lithuanian",
    L"Luganda",
    L"Luxembourgish",
    L"Macedonian",
    L"Maithili",
    L"Malagasy",
    L"Malay",
    L"Malayalam",
    L"Maltese",
    L"Maori",
    L"Marathi",
    L"Meiteilon (Manipuri)",
    L"Mizo",
    L"Mohawk",
    L"Mongolian",
    L"Nepali",
    L"Norwegian",
    L"Odia (Oriya)",
    L"Oromo",
    L"Pashto",
    L"Persian (Farsi)",
    L"Polish",
    L"Portuguese (Brazilian)",
    L"Portuguese (European)",
    L"Punjabi",
    L"Quechua",
    L"Romanian",
    L"Russian",
    L"Samoan",
    L"Sanskrit",
    L"Scots Gaelic",
    L"Sepedi",
    L"Serbian",
    L"Sesotho",
    L"Shona",
    L"Sindhi",
    L"Sinhala",
    L"Slovak",
    L"Slovenian",
    L"Somali",
    L"Spanish",
    L"Spanish (Latin American)",
    L"Sundanese",
    L"Swahili",
    L"Swedish",
    L"Tajik",
    L"Tamil",
    L"Tatar",
    L"Telugu",
    L"Thai",
    L"Tigrinya",
    L"Tsonga",
    L"Turkish",
    L"Turkmen",
    L"Twi",
    L"Ukrainian",
    L"Urdu",
    L"Uyghur",
    L"Uzbek",
    L"Vietnamese",
    L"Welsh",
    L"Xhosa",
    L"Yiddish",
    L"Yoruba",
    L"Zulu",
};

void snapshotCurrentProviderDraft(SettingsUI* ui)
{
    if (!ui) return;
    const ProviderDef& def = findProviderDef(ui->activeProvider);
    ProviderDraft& d = ui->drafts[def.id];

    wchar_t bufEndpoint[512]{};
    wchar_t bufKey[512]{};
    wchar_t bufModel[192]{};
    GetWindowTextW(ui->hEditEndpoint, bufEndpoint, 512);
    GetWindowTextW(ui->hComboModel, bufModel, 192);

    if (def.kind == ProviderKind::OpenAiCompatApi || def.kind == ProviderKind::GeminiApi)
    {
        d.baseUrl = trimUtf8(wideToUtf8(bufEndpoint));
    }
    else
    {
        d.cliCommand = trimUtf8(wideToUtf8(bufEndpoint));
    }

    if (def.usesApiKey)
    {
        GetWindowTextW(ui->hEditKey, bufKey, 512);
        d.apiKey = trimUtf8(wideToUtf8(bufKey));
    }

    d.model = normalizeModelForProvider(def.id, wideToUtf8(bufModel));
}

void updateStatusLabelForConfig(SettingsUI* ui, const TranslatorConfig& cfg)
{
    if (!ui) return;
    const ProviderDef& def = findProviderDef(cfg.provider);
    std::string notReadyReason;
    if (!isConfigReadyForTranslation(cfg, &notReadyReason))
    {
        SetWindowTextW(ui->hLblStatus, utf8ToWide(notReadyReason).c_str());
        return;
    }

    std::string normModel = normalizeModelForProvider(def.id, cfg.model);
    std::wstring modelTag = normModel.empty() ? L"default" : utf8ToWide(normModel);
    std::wstring st = L"Ready (" + std::wstring(def.displayName) + L" [" + modelTag + L"]) \x2014 Out -> " +
                      utf8ToWide(cfg.outgoingLang) + L"  |  In -> " + utf8ToWide(cfg.incomingLang);
    SetWindowTextW(ui->hLblStatus, st.c_str());
}

void applyProviderToControls(SettingsUI* ui, const ProviderDef& def, const ProviderDraft& draft)
{
    if (!ui) return;
    ui->populating = true;

    SetWindowTextW(ui->hLblEndpoint, def.endpointLabel);
    std::string endpointVal = (def.kind == ProviderKind::OpenAiCompatApi || def.kind == ProviderKind::GeminiApi)
                                  ? draft.baseUrl
                                  : draft.cliCommand;
    if (endpointVal.empty() && def.kind != ProviderKind::CustomCli)
    {
        endpointVal = def.defaultEndpointOrCli;
    }
    SetWindowTextW(ui->hEditEndpoint, utf8ToWide(endpointVal).c_str());
    SendMessageW(ui->hEditEndpoint, 0x1501 /*EM_SETCUEBANNER*/, TRUE, reinterpret_cast<LPARAM>(def.endpointCue));
    EnableWindow(ui->hEditEndpoint, def.endpointEditable ? TRUE : FALSE);

    SetWindowTextW(ui->hLblApiKey, def.apiKeyLabel);
    EnableWindow(ui->hEditKey, def.usesApiKey ? TRUE : FALSE);
    EnableWindow(ui->hChkShowKey, def.usesApiKey ? TRUE : FALSE);
    if (def.usesApiKey)
    {
        bool show = (SendMessageW(ui->hChkShowKey, BM_GETCHECK, 0, 0) == BST_CHECKED);
        SendMessageW(ui->hEditKey, EM_SETPASSWORDCHAR, show ? 0 : L'\x25CF', 0);
        SetWindowTextW(ui->hEditKey, utf8ToWide(draft.apiKey).c_str());
    }
    else
    {
        SendMessageW(ui->hEditKey, EM_SETPASSWORDCHAR, 0, 0);
        SetWindowTextW(ui->hEditKey, L"");
    }
    SendMessageW(ui->hEditKey, 0x1501 /*EM_SETCUEBANNER*/, TRUE, reinterpret_cast<LPARAM>(def.apiKeyCue));
    InvalidateRect(ui->hEditKey, nullptr, TRUE);

    // Populate model combo presets for this provider
    SendMessageW(ui->hComboModel, CB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < def.modelPresetCount; ++i)
    {
        SendMessageW(ui->hComboModel, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(def.modelPresets[i]));
    }

    std::string normModel = normalizeModelForProvider(def.id, draft.model);
    std::wstring modelDisplay = utf8ToWide(normModel);
    bool matchedPreset = false;
    for (size_t i = 0; i < def.modelPresetCount; ++i)
    {
        std::string choiceId = normalizeModelForProvider(def.id, wideToUtf8(def.modelPresets[i]));
        if (choiceId == normModel)
        {
            modelDisplay = def.modelPresets[i];
            SendMessageW(ui->hComboModel, CB_SETCURSEL, static_cast<WPARAM>(i), 0);
            matchedPreset = true;
            break;
        }
    }
    if (!matchedPreset)
    {
        SetWindowTextW(ui->hComboModel, modelDisplay.c_str());
    }

    ui->populating = false;
}

TranslatorConfig readSettingsControls(SettingsUI* ui);

void populateSettingsControls(SettingsUI* ui)
{
    if (!ui) return;
    TranslatorConfig cfg;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        cfg = g_cfg;
    }

    ui->populating = true;
    ui->drafts = loadAllProviderDraftsFromDisk(cfg);
    const ProviderDef& def = findProviderDef(cfg.provider);
    ui->activeProvider = def.id;

    int provIdx = 0;
    for (size_t i = 0; i < kProviderCount; ++i)
    {
        if (std::strcmp(kProviders[i].id, def.id) == 0)
        {
            provIdx = static_cast<int>(i);
            break;
        }
    }
    SendMessageW(ui->hComboProvider, CB_SETCURSEL, static_cast<WPARAM>(provIdx), 0);

    auto setComboValue = [](HWND hCombo, const std::wstring& val)
    {
        LRESULT idx = SendMessageW(hCombo, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>(val.c_str()));
        if (idx != CB_ERR)
        {
            SendMessageW(hCombo, CB_SETCURSEL, static_cast<WPARAM>(idx), 0);
        }
        else
        {
            SetWindowTextW(hCombo, val.c_str());
        }
    };
    setComboValue(ui->hComboOutLang, utf8ToWide(cfg.outgoingLang));
    setComboValue(ui->hComboInLang,  utf8ToWide(cfg.incomingLang));
    SendMessageW(ui->hChkNearbyChat, BM_SETCHECK, cfg.translateNearbyChat ? BST_CHECKED : BST_UNCHECKED, 0);
    ui->populating = false;

    applyProviderToControls(ui, def, ui->drafts[def.id]);
    updateStatusLabelForConfig(ui, cfg);
}

TranslatorConfig readSettingsControls(SettingsUI* ui)
{
    snapshotCurrentProviderDraft(ui);
    const ProviderDef& def = findProviderDef(ui->activeProvider);
    const ProviderDraft& d = ui->drafts[def.id];

    TranslatorConfig cfg;
    cfg.provider   = def.id;
    cfg.apiKey     = d.apiKey;
    cfg.baseUrl    = d.baseUrl;
    cfg.cliCommand = d.cliCommand;
    cfg.model      = d.model;

    wchar_t bufOut[128]{};
    wchar_t bufIn[128]{};
    GetWindowTextW(ui->hComboOutLang, bufOut, 128);
    GetWindowTextW(ui->hComboInLang, bufIn, 128);

    cfg.outgoingLang        = trimUtf8(wideToUtf8(bufOut));
    cfg.incomingLang        = trimUtf8(wideToUtf8(bufIn));
    cfg.translateNearbyChat = (SendMessageW(ui->hChkNearbyChat, BM_GETCHECK, 0, 0) == BST_CHECKED);

    if (cfg.outgoingLang.empty()) cfg.outgoingLang = "Spanish";
    if (cfg.incomingLang.empty()) cfg.incomingLang = "English";
    return cfg;
}

LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    SettingsUI* ui = g_settingsUi;

    switch (msg)
    {
        case WM_CREATE:
        {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));

            ui->hFontReg  = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
            ui->hFontBold = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

            ui->hBrBg     = CreateSolidBrush(RGB(26, 28, 34));
            ui->hBrPanel  = CreateSolidBrush(RGB(36, 39, 48));
            ui->hBrBanner = CreateSolidBrush(RGB(20, 22, 27));

            HINSTANCE hInst = GetModuleHandleW(nullptr);
            auto mkLabel = [&](const wchar_t* text, int x, int y, int w, int h, bool bold = false) {
                HWND c = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                         x, y, w, h, hwnd, nullptr, hInst, nullptr);
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? ui->hFontBold : ui->hFontReg), TRUE);
                return c;
            };

            // Header Banner
            mkLabel(L"AI Live Chat & IM Translator \x2014 Settings", 18, 12, 528, 22, true);
            mkLabel(L"Switch between Gemini, Antigravity CLI, Grok CLI, OpenAI-compatible APIs, or custom CLIs.",
                    18, 36, 528, 20, false);

            // AI Provider Selector
            mkLabel(L"AI Translation Provider:", 18, 72, 260, 20, true);
            ui->hComboProvider = CreateWindowExW(0, L"COMBOBOX", L"",
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                                 18, 95, 528, 260, hwnd,
                                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PROVIDER_COMBO)), hInst, nullptr);
            SendMessageW(ui->hComboProvider, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);
            for (size_t i = 0; i < kProviderCount; ++i)
            {
                SendMessageW(ui->hComboProvider, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(kProviders[i].displayName));
            }

            // Endpoint URL / CLI Command
            ui->hLblEndpoint = mkLabel(L"API Endpoint / CLI Command:", 18, 132, 528, 20, true);
            ui->hEditEndpoint = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                                18, 155, 528, 26, hwnd,
                                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ENDPOINT_EDIT)), hInst, nullptr);
            SendMessageW(ui->hEditEndpoint, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);

            // API Key + Test Provider
            ui->hLblApiKey = mkLabel(L"API Key:", 18, 192, 414, 20, true);
            ui->hEditKey = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD,
                                           18, 215, 414, 26, hwnd,
                                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_API_KEY_EDIT)), hInst, nullptr);
            SendMessageW(ui->hEditKey, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);

            ui->hBtnTestKey = CreateWindowExW(0, L"BUTTON", L"Test Provider",
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                              442, 214, 104, 28, hwnd,
                                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_TEST_KEY)), hInst, nullptr);
            SendMessageW(ui->hBtnTestKey, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);

            ui->hChkShowKey = CreateWindowExW(0, L"BUTTON", L"Show API Key characters",
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                              18, 247, 220, 22, hwnd,
                                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHK_SHOW_KEY)), hInst, nullptr);
            SendMessageW(ui->hChkShowKey, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);

            // Outgoing Language
            mkLabel(L"Outgoing Language (Translate your sent IMs/chat into):", 18, 278, 460, 20, true);
            ui->hComboOutLang = CreateWindowExW(0, L"COMBOBOX", L"",
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                                                18, 301, 340, 320, hwnd,
                                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_OUT_LANG_COMBO)), hInst, nullptr);
            SendMessageW(ui->hComboOutLang, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);
            SendMessageW(ui->hComboOutLang, 0x1701 /*CB_SETMINVISIBLE*/, 16, 0);

            // Incoming Language
            mkLabel(L"Incoming Language (Auto-detect incoming -> Translate into):", 18, 338, 460, 20, true);
            ui->hComboInLang = CreateWindowExW(0, L"COMBOBOX", L"",
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                                               18, 361, 340, 320, hwnd,
                                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_IN_LANG_COMBO)), hInst, nullptr);
            SendMessageW(ui->hComboInLang, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);
            SendMessageW(ui->hComboInLang, 0x1701 /*CB_SETMINVISIBLE*/, 16, 0);

            for (const wchar_t* lang : kCommonLanguages)
            {
                SendMessageW(ui->hComboOutLang, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lang));
                SendMessageW(ui->hComboInLang,  CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lang));
            }

            // Translation Model
            mkLabel(L"Translation Model (Preset or custom ID; CLI default if blank):", 18, 398, 480, 20, true);
            ui->hComboModel = CreateWindowExW(0, L"COMBOBOX", L"",
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                                              18, 421, 528, 260, hwnd,
                                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MODEL_COMBO)), hInst, nullptr);
            SendMessageW(ui->hComboModel, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);
            SendMessageW(ui->hComboModel, CB_LIMITTEXT, 190, 0);

            // Options & Cache
            ui->hChkNearbyChat = CreateWindowExW(0, L"BUTTON", L"Also translate outgoing Nearby Chat messages (Channel 0)",
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                                 18, 460, 460, 22, hwnd,
                                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHK_NEARBY_CHAT)), hInst, nullptr);
            SendMessageW(ui->hChkNearbyChat, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);

            // Status Line
            ui->hLblStatus = mkLabel(L"Ready.", 18, 488, 528, 42, false);

            // Bottom Action Buttons
            ui->hBtnClearCache = CreateWindowExW(0, L"BUTTON", L"Clear Translation Cache",
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                                 18, 538, 175, 32, hwnd,
                                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_CLEAR_CACHE)), hInst, nullptr);
            SendMessageW(ui->hBtnClearCache, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);

            ui->hBtnSave = CreateWindowExW(0, L"BUTTON", L"Save Settings",
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                           308, 538, 125, 32, hwnd,
                                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_SAVE)), hInst, nullptr);
            SendMessageW(ui->hBtnSave, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontBold), TRUE);

            ui->hBtnClose = CreateWindowExW(0, L"BUTTON", L"Close",
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                            442, 538, 104, 32, hwnd,
                                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_CLOSE)), hInst, nullptr);
            SendMessageW(ui->hBtnClose, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);

            populateSettingsControls(ui);
            return 0;
        }

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(230, 234, 242));
            SetBkColor(hdc, RGB(26, 28, 34));
            return reinterpret_cast<LRESULT>(ui->hBrBg);
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(240, 244, 250));
            SetBkColor(hdc, RGB(36, 39, 48));
            return reinterpret_cast<LRESULT>(ui->hBrPanel);
        }

        case WM_ERASEBKGND:
        {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, ui->hBrBg);
            RECT banner{0, 0, rc.right, 62};
            FillRect(hdc, &banner, ui->hBrBanner);
            return 1;
        }

        case WM_COMMAND:
        {
            int id   = LOWORD(wParam);
            int code = HIWORD(wParam);

            if (id == IDC_PROVIDER_COMBO && code == CBN_SELCHANGE && !ui->populating)
            {
                snapshotCurrentProviderDraft(ui);
                LRESULT sel = SendMessageW(ui->hComboProvider, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && static_cast<size_t>(sel) < kProviderCount)
                {
                    const ProviderDef& newDef = kProviders[sel];
                    ui->activeProvider = newDef.id;
                    applyProviderToControls(ui, newDef, ui->drafts[newDef.id]);
                    TranslatorConfig preview = readSettingsControls(ui);
                    updateStatusLabelForConfig(ui, preview);
                }
                return 0;
            }
            if (id == IDC_CHK_SHOW_KEY && code == BN_CLICKED)
            {
                bool show = (SendMessageW(ui->hChkShowKey, BM_GETCHECK, 0, 0) == BST_CHECKED);
                SendMessageW(ui->hEditKey, EM_SETPASSWORDCHAR, show ? 0 : L'\x25CF', 0);
                InvalidateRect(ui->hEditKey, nullptr, TRUE);
                return 0;
            }
            if (id == IDC_BTN_TEST_KEY && code == BN_CLICKED)
            {
                TranslatorConfig tmp = readSettingsControls(ui);
                std::string notReady;
                if (!isConfigReadyForTranslation(tmp, &notReady))
                {
                    SetWindowTextW(ui->hLblStatus, utf8ToWide(notReady).c_str());
                    return 0;
                }
                const ProviderDef& def = findProviderDef(tmp.provider);
                EnableWindow(ui->hBtnTestKey, FALSE);
                EnableWindow(ui->hComboProvider, FALSE);
                std::string normMod = normalizeModelForProvider(def.id, tmp.model);
                std::wstring testingLbl = L"Testing " + std::wstring(def.displayName) +
                                          (normMod.empty() ? L"" : (L" [" + utf8ToWide(normMod) + L"]")) + L"...";
                SetWindowTextW(ui->hLblStatus, testingLbl.c_str());

                std::thread([hwnd, tmp, defDisplay = std::wstring(def.displayName)]() {
                    std::string out, modelUsed, err;
                    ULONGLONG t0 = GetTickCount64();
                    bool ok = translateSingleText(
                        tmp, tmp.outgoingLang, "Good morning my friend!", true, out, &modelUsed, &err, true);
                    ULONGLONG elapsedMs = GetTickCount64() - t0;
                    std::wstring msgText;
                    if (ok)
                    {
                        msgText = L"Success (" + defDisplay + L" / " + utf8ToWide(modelUsed) + L", " +
                                  std::to_wstring(elapsedMs) + L" ms): \"Good morning my friend!\" -> \"" +
                                  utf8ToWide(out) + L"\"";
                    }
                    else
                    {
                        msgText = defDisplay + L" Error: " + utf8ToWide(err);
                    }
                    {
                        std::lock_guard<std::mutex> lk(g_testStatusMutex);
                        g_testStatusMsg = msgText;
                    }
                    PostMessageW(hwnd, WM_XL8_UI_TEST_DONE, 0, 0);
                }).detach();
                return 0;
            }
            if (id == IDC_BTN_CLEAR_CACHE && code == BN_CLICKED)
            {
                clearTranslationCache();
                SetWindowTextW(ui->hLblStatus, L"Translation cache cleared. Re-translating active conversations...");
                if (HWND pump = g_mainPumpHwnd.load())
                    PostMessageW(pump, WM_XL8_MAIN_REFRESH_HISTORY, 0, 0);
                return 0;
            }
            if (id == IDC_BTN_SAVE && code == BN_CLICKED)
            {
                TranslatorConfig newCfg = readSettingsControls(ui);
                bool langChanged = false;
                {
                    std::lock_guard<std::mutex> lk(g_cfgMutex);
                    langChanged = (g_cfg.incomingLang != newCfg.incomingLang);
                    g_cfg = newCfg;
                }
                saveConfigToDisk(newCfg, &ui->drafts);
                if (langChanged)
                {
                    std::lock_guard<std::mutex> lk(g_cacheMutex);
                    g_inFlightIncoming.clear();
                }
                if (HWND pump = g_mainPumpHwnd.load())
                    PostMessageW(pump, WM_XL8_MAIN_REFRESH_HISTORY, 0, 0);

                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            if (id == IDC_BTN_CLOSE && code == BN_CLICKED)
            {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            break;
        }

        case WM_XL8_UI_TEST_DONE:
        {
            EnableWindow(ui->hBtnTestKey, TRUE);
            EnableWindow(ui->hComboProvider, TRUE);
            std::wstring msgText;
            {
                std::lock_guard<std::mutex> lk(g_testStatusMutex);
                msgText = g_testStatusMsg;
            }
            SetWindowTextW(ui->hLblStatus, msgText.c_str());
            return 0;
        }

        case WM_XL8_UI_SHOW:
        {
            populateSettingsControls(ui);
            ShowWindow(hwnd, SW_SHOWNORMAL);
            SetForegroundWindow(hwnd);
            const ProviderDef& def = findProviderDef(ui->activeProvider);
            if (def.usesApiKey)
            {
                SetFocus(ui->hEditKey);
            }
            else if (def.endpointEditable)
            {
                SetFocus(ui->hEditEndpoint);
            }
            else
            {
                SetFocus(ui->hComboProvider);
            }
            return 0;
        }

        case WM_CLOSE:
            if (!g_shuttingDown.load())
            {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (ui->hFontReg)  DeleteObject(ui->hFontReg);
            if (ui->hFontBold) DeleteObject(ui->hFontBold);
            if (ui->hBrBg)     DeleteObject(ui->hBrBg);
            if (ui->hBrPanel)  DeleteObject(ui->hBrPanel);
            if (ui->hBrBanner) DeleteObject(ui->hBrBanner);
            g_settingsHwnd.store(nullptr);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void settingsUiThreadMain()
{
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    SettingsUI localUi;
    g_settingsUi = &localUi;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = SettingsWndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon         = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"SlipstreamGeminiTranslateSettingsWnd";
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc{0, 0, 564, 584};
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int winW = rc.right - rc.left;
    int winH = rc.bottom - rc.top;
    int posX = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int posY = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Slipstream \x2014 AI Translation Settings",
        style,
        posX, posY, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    localUi.hWnd = hwnd;
    g_settingsHwnd.store(hwnd);

    PostMessageW(hwnd, WM_XL8_UI_SHOW, 0, 0);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && IsWindowVisible(hwnd))
        {
            ShowWindow(hwnd, SW_HIDE);
            continue;
        }
        if (!IsDialogMessageW(hwnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    g_settingsUi = nullptr;
}

void openTranslatorSettingsDialog()
{
    ensureMainThreadPump();
    ensureWorkerThread();

    bool spawned = false;
    std::call_once(g_settingsThreadOnce, [&spawned]() {
        spawned = true;
        std::thread(settingsUiThreadMain).detach();
    });

    if (!spawned)
    {
        if (HWND h = g_settingsHwnd.load())
        {
            PostMessageW(h, WM_XL8_UI_SHOW, 0, 0);
        }
    }
}

// -----------------------------------------------------------------------------
// Per-Conversation Translation & Language-Match State (Keyed by LLFloaterIMSessionTab*)
// -----------------------------------------------------------------------------
// Validated offsets inside LLFloaterIMSessionTab (SlipstreamViewer.exe 1.7.0.34):
//   +0x81C : bool           mIsNearbyChat  (shifted +0x10 by mAutoSplitConnection)
//   +0x830 : LLUUID (16B)   mSessionID     (shifted +0x10 by mAutoSplitConnection)
//   +0x8E8 : LLChatHistory* mChatHistory   (shifted +0x10 by mAutoSplitConnection)
// In LLFloaterIMSession, LLVoiceClientStatusObserver is at +0x00 and
// LLFloaterIMSessionTab subobject is at +0x08.
struct ConvState
{
    void*   tab         = nullptr; // LLFloaterIMSessionTab*
    void*   chatHistory = nullptr; // LLChatHistory*
    uint8_t sessionID[16]{};
    bool    isNearby    = false;
    bool    translateOn = false;
    bool    langMatchOn = false;
};

std::mutex                             g_convMutex;
std::vector<ConvState>                 g_convStates;
std::unordered_map<void*, std::string> g_lastIncomingByHistory; // LLChatHistory* -> latest incoming non-agent message body
std::unordered_map<void*, std::string> g_detectedLangByHistory; // LLChatHistory* -> latest detected incoming language

bool readTabFieldsSEH(void* tabPtr, void*& outChatHistory, bool& outIsNearby, uint8_t outSessionID[16])
{
    __try
    {
        if (!tabPtr) return false;
        const auto* base = static_cast<const uint8_t*>(tabPtr);
        outChatHistory = *reinterpret_cast<void* const*>(base + 0x8E8);
        outIsNearby    = (*reinterpret_cast<const uint8_t*>(base + 0x81C) != 0);
        std::memcpy(outSessionID, base + 0x830, 16);
        return outChatHistory != nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

void recordIncomingForHistory(void* chatHistoryPtr, const std::string& body, const std::string& knownLang)
{
    if (!chatHistoryPtr || body.empty()) return;
    std::lock_guard<std::mutex> lk(g_convMutex);
    if (g_lastIncomingByHistory.size() > 256 && g_lastIncomingByHistory.find(chatHistoryPtr) == g_lastIncomingByHistory.end())
    {
        g_lastIncomingByHistory.clear();
    }
    g_lastIncomingByHistory[chatHistoryPtr] = body;
    if (!knownLang.empty())
    {
        if (g_detectedLangByHistory.size() > 256 && g_detectedLangByHistory.find(chatHistoryPtr) == g_detectedLangByHistory.end())
        {
            g_detectedLangByHistory.clear();
        }
        g_detectedLangByHistory[chatHistoryPtr] = knownLang;
    }
}

void updateDetectedLangForHistory(void* chatHistoryPtr, const std::string& lang)
{
    if (!chatHistoryPtr || lang.empty()) return;
    std::lock_guard<std::mutex> lk(g_convMutex);
    if (g_detectedLangByHistory.size() > 256 && g_detectedLangByHistory.find(chatHistoryPtr) == g_detectedLangByHistory.end())
    {
        g_detectedLangByHistory.clear();
    }
    g_detectedLangByHistory[chatHistoryPtr] = lang;
}

std::string getDetectedLangForHistory(void* chatHistoryPtr)
{
    if (!chatHistoryPtr) return {};
    std::lock_guard<std::mutex> lk(g_convMutex);
    auto it = g_detectedLangByHistory.find(chatHistoryPtr);
    return (it != g_detectedLangByHistory.end()) ? it->second : std::string{};
}

ConvState& findOrCreateConvLocked(void* tabPtr, void* curHistory, bool isNearby, const uint8_t sessID[16])
{
    for (auto& e : g_convStates)
    {
        if (e.tab == tabPtr && e.chatHistory == curHistory)
        {
            std::memcpy(e.sessionID, sessID, 16);
            e.isNearby = isNearby;
            return e;
        }
    }

    // Remove any stale entries that reused either pointer
    g_convStates.erase(
        std::remove_if(g_convStates.begin(), g_convStates.end(),
                       [&](const ConvState& e) {
                           return e.tab == tabPtr || e.chatHistory == curHistory;
                       }),
        g_convStates.end());

    ConvState entry{};
    entry.tab         = tabPtr;
    entry.chatHistory = curHistory;
    std::memcpy(entry.sessionID, sessID, 16);
    entry.isNearby    = isNearby;
    g_convStates.push_back(entry);
    return g_convStates.back();
}

bool toggleTabTranslateState(void* tabPtr)
{
    void*   curHistory = nullptr;
    bool    isNearby   = false;
    uint8_t sessID[16]{};
    if (!readTabFieldsSEH(tabPtr, curHistory, isNearby, sessID))
        return false;

    std::lock_guard<std::mutex> lk(g_convMutex);
    ConvState& st = findOrCreateConvLocked(tabPtr, curHistory, isNearby, sessID);
    st.translateOn = !st.translateOn;
    bool result = st.translateOn;
    if (!st.translateOn && !st.langMatchOn)
    {
        g_convStates.erase(
            std::remove_if(g_convStates.begin(), g_convStates.end(),
                           [&](const ConvState& e) { return e.tab == tabPtr && e.chatHistory == curHistory; }),
            g_convStates.end());
    }
    return result;
}

bool toggleTabLangMatchState(void* tabPtr, void*& outChatHistory, std::string& outNeedsDetectBody)
{
    outChatHistory = nullptr;
    outNeedsDetectBody.clear();

    void*   curHistory = nullptr;
    bool    isNearby   = false;
    uint8_t sessID[16]{};
    if (!readTabFieldsSEH(tabPtr, curHistory, isNearby, sessID))
        return false;

    outChatHistory = curHistory;

    std::lock_guard<std::mutex> lk(g_convMutex);
    ConvState& st = findOrCreateConvLocked(tabPtr, curHistory, isNearby, sessID);
    st.langMatchOn = !st.langMatchOn;
    bool result = st.langMatchOn;
    if (result)
    {
        auto itLang = g_detectedLangByHistory.find(curHistory);
        if (itLang == g_detectedLangByHistory.end() || itLang->second.empty())
        {
            auto itLast = g_lastIncomingByHistory.find(curHistory);
            if (itLast != g_lastIncomingByHistory.end() && !itLast->second.empty())
            {
                outNeedsDetectBody = itLast->second;
            }
        }
    }
    if (!st.translateOn && !st.langMatchOn)
    {
        g_convStates.erase(
            std::remove_if(g_convStates.begin(), g_convStates.end(),
                           [&](const ConvState& e) { return e.tab == tabPtr && e.chatHistory == curHistory; }),
            g_convStates.end());
    }
    return result;
}

bool isChatHistoryTranslateEnabled(void* chatHistoryPtr)
{
    if (!chatHistoryPtr) return false;
    std::lock_guard<std::mutex> lk(g_convMutex);
    for (auto it = g_convStates.begin(); it != g_convStates.end(); )
    {
        if (it->chatHistory == chatHistoryPtr)
        {
            void*   liveHistory = nullptr;
            bool    isNearby    = false;
            uint8_t sessID[16]{};
            if (readTabFieldsSEH(it->tab, liveHistory, isNearby, sessID) && liveHistory == chatHistoryPtr)
            {
                return it->translateOn;
            }
            it = g_convStates.erase(it);
            continue;
        }
        ++it;
    }
    return false;
}

bool getIMSessionOutgoingParams(
    void* imSessionPtr,
    bool& outTranslateOn,
    bool& outLangMatchOn,
    std::string& outDetectedLang,
    std::string& outLastIncoming,
    void*& outChatHistory)
{
    outTranslateOn = false;
    outLangMatchOn = false;
    outDetectedLang.clear();
    outLastIncoming.clear();
    outChatHistory = nullptr;

    if (!imSessionPtr) return false;
    void* tabPtr = static_cast<uint8_t*>(imSessionPtr) + 0x08;
    void*   liveHistory = nullptr;
    bool    isNearby    = false;
    uint8_t sessID[16]{};
    if (!readTabFieldsSEH(tabPtr, liveHistory, isNearby, sessID))
        return false;

    outChatHistory = liveHistory;

    std::lock_guard<std::mutex> lk(g_convMutex);
    for (auto it = g_convStates.begin(); it != g_convStates.end(); )
    {
        if (it->tab == tabPtr)
        {
            if (it->chatHistory == liveHistory)
            {
                outTranslateOn = it->translateOn;
                outLangMatchOn = it->langMatchOn;
                if (outLangMatchOn)
                {
                    auto itLang = g_detectedLangByHistory.find(liveHistory);
                    if (itLang != g_detectedLangByHistory.end())
                        outDetectedLang = itLang->second;
                    auto itLast = g_lastIncomingByHistory.find(liveHistory);
                    if (itLast != g_lastIncomingByHistory.end())
                        outLastIncoming = itLast->second;
                }
                return outTranslateOn;
            }
            it = g_convStates.erase(it);
            continue;
        }
        ++it;
    }
    return false;
}

bool isNearbyChatTranslateEnabled()
{
    std::lock_guard<std::mutex> lk(g_convMutex);
    for (auto it = g_convStates.begin(); it != g_convStates.end(); )
    {
        if (it->isNearby && it->translateOn)
        {
            void*   liveHistory = nullptr;
            bool    isNearby    = false;
            uint8_t sessID[16]{};
            if (readTabFieldsSEH(it->tab, liveHistory, isNearby, sessID) && liveHistory == it->chatHistory && isNearby)
            {
                return true;
            }
            it = g_convStates.erase(it);
            continue;
        }
        ++it;
    }
    return false;
}

// -----------------------------------------------------------------------------
// Hook Implementations (All run on the Viewer Main Thread)
// -----------------------------------------------------------------------------

// Hook 1: LLChatHistory::appendMessage(const LLChat& chat, const LLSD& args, const LLStyle::Params& input_append_params)
void __fastcall Hook_LLChatHistory_appendMessage(void* self, void* chat, const void* args, const void* styleParams)
{
    ensureMainThreadPump();

    if (!chat)
    {
        g_origAppendMessage(self, chat, args, styleParams);
        return;
    }

    auto* chatBytes   = static_cast<uint8_t*>(chat);
    auto* mText       = reinterpret_cast<MsvcStdString*>(chatBytes + 0x00);
    auto* mFromName   = reinterpret_cast<const MsvcStdString*>(chatBytes + 0x20);
    const uint8_t* mFromID  = chatBytes + 0x40;
    const uint8_t* mNotifID = chatBytes + 0x50;
    int32_t mSourceType     = *reinterpret_cast<const int32_t*>(chatBytes + 0x70);

    // Skip system messages (0 = CHAT_SOURCE_SYSTEM, 3 = CHAT_SOURCE_TELEPORT)
    if (mSourceType == 0 || mSourceType == 3)
    {
        g_origAppendMessage(self, chat, args, styleParams);
        return;
    }

    // Skip embedded notification toasts (friendship/teleport offers)
    bool hasNotif = false;
    for (int i = 0; i < 16; ++i)
    {
        if (mNotifID[i] != 0) { hasNotif = true; break; }
    }
    if (hasNotif)
    {
        g_origAppendMessage(self, chat, args, styleParams);
        return;
    }

    // Skip "Second Life" system sender
    std::string_view fromNameView = mFromName->view();
    if (fromNameView == "Second Life")
    {
        g_origAppendMessage(self, chat, args, styleParams);
        return;
    }

    // Skip outgoing messages from the local agent (gAgentID)
    if (g_pAgentID)
    {
        bool agentIdValid = false;
        for (int i = 0; i < 16; ++i)
        {
            if (g_pAgentID[i] != 0) { agentIdValid = true; break; }
        }
        if (agentIdValid && std::memcmp(mFromID, g_pAgentID, 16) == 0)
        {
            g_origAppendMessage(self, chat, args, styleParams);
            return;
        }
    }

    std::string origFull = mText->toStd();
    if (origFull.empty())
    {
        g_origAppendMessage(self, chat, args, styleParams);
        return;
    }

    bool isMeSpace = (origFull.rfind("/me ", 0) == 0);
    bool isMeApost = (!isMeSpace && origFull.rfind("/me'", 0) == 0);
    std::string body = isMeSpace ? origFull.substr(4) : (isMeApost ? origFull.substr(3) : origFull);
    if (!hasTranslatableLetters(body))
    {
        g_origAppendMessage(self, chat, args, styleParams);
        return;
    }

    // Always record the latest incoming non-agent message for Language Match,
    // even if Translate wasn't toggled ON yet when the message first arrived.
    std::string cachedDetectedLang;
    {
        std::lock_guard<std::mutex> lk(g_cacheMutex);
        auto itLang = g_detectedLangCache.find(body);
        if (itLang != g_detectedLangCache.end())
            cachedDetectedLang = itLang->second;
    }
    recordIncomingForHistory(self, body, cachedDetectedLang);

    if (!isChatHistoryTranslateEnabled(self))
    {
        g_origAppendMessage(self, chat, args, styleParams);
        return;
    }

    TranslatorConfig cfgCopy;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        cfgCopy = g_cfg;
    }
    if (!isConfigReadyForTranslation(cfgCopy))
    {
        g_origAppendMessage(self, chat, args, styleParams);
        return;
    }
    std::string incomingLang = cfgCopy.incomingLang;

    std::string cacheKey = incomingLang + "\n" + body;
    std::string translatedBody;
    bool foundInCache = false;
    bool shouldQueue  = false;

    {
        std::lock_guard<std::mutex> lk(g_cacheMutex);
        auto it = g_incomingCache.find(cacheKey);
        if (it != g_incomingCache.end())
        {
            translatedBody = it->second;
            foundInCache   = true;
        }
        else if (g_alreadyInIncomingLang.count(cacheKey) > 0)
        {
            g_origAppendMessage(self, chat, args, styleParams);
            return;
        }
        else if (g_inFlightIncoming.insert(cacheKey).second)
        {
            shouldQueue = true;
        }
    }

    if (foundInCache && !translatedBody.empty())
    {
        std::string finalStr;
        if (isMeSpace)
            finalStr = "/me " + translatedBody;
        else if (isMeApost)
            finalStr = (!translatedBody.empty() && translatedBody[0] == '\'') ? ("/me" + translatedBody) : ("/me " + translatedBody);
        else
            finalStr = translatedBody;

        MsvcStdString origBackup = *mText;
        ScopedMsvcString tempScoped(finalStr);
        *mText = tempScoped.s;
        g_origAppendMessage(self, chat, args, styleParams);
        *mText = origBackup;
        return;
    }

    if (shouldQueue)
    {
        ensureIncomingWorkers();
        std::vector<std::string> evictedKeys;
        {
            std::lock_guard<std::mutex> lk(g_inMutex);
            while (g_pendingIncoming.size() >= 48)
            {
                IncomingJob oldest = std::move(g_pendingIncoming.front());
                g_pendingIncoming.pop_front();
                evictedKeys.push_back(oldest.incomingLang + "\n" + oldest.body);
            }
            g_pendingIncoming.push_back(IncomingJob{self, std::move(body), incomingLang});
        }
        if (!evictedKeys.empty())
        {
            std::lock_guard<std::mutex> lk(g_cacheMutex);
            for (const auto& k : evictedKeys)
                g_inFlightIncoming.erase(k);
        }
        g_inCv.notify_one();
    }

    g_origAppendMessage(self, chat, args, styleParams);
}

// Hook 2: LLFloaterIMSessionTab::onIMSessionMenuItemClicked(const LLSD& userdata)
void __fastcall Hook_OnIMSessionMenuItemClicked(void* self, const void* userdata)
{
    ensureMainThreadPump();

    if (userdata && g_fnLLSDAsString)
    {
        MsvcStdString itemStr{};
        g_fnLLSDAsString(userdata, &itemStr);
        std::string_view item = itemStr.view();

        bool isToggle = (item == "xl8_toggle");
        bool isMatch  = (item == "xl8_match");
        bool isConfig = (item == "xl8_config");

        if (itemStr.cap >= 16 && itemStr.cap < 4095 && itemStr.ptr && g_fnViewerDeleteSized)
        {
            g_fnViewerDeleteSized(const_cast<char*>(itemStr.ptr), itemStr.cap + 1);
        }

        if (isConfig)
        {
            openTranslatorSettingsDialog();
            return;
        }

        if (isToggle)
        {
            // Per-conversation toggle: flip translation state for this LLFloaterIMSessionTab instance
            bool enabled = toggleTabTranslateState(self);
            bool ready = false;
            {
                std::lock_guard<std::mutex> lk(g_cfgMutex);
                ready = isConfigReadyForTranslation(g_cfg);
            }
            if (enabled && !ready)
            {
                openTranslatorSettingsDialog();
            }
            if (g_fnProcessStyleUpdate)
            {
                g_fnProcessStyleUpdate(false);
            }
            return;
        }

        if (isMatch)
        {
            void* chatHist = nullptr;
            std::string needsDetectBody;
            bool matchOn = toggleTabLangMatchState(self, chatHist, needsDetectBody);
            bool ready = false;
            {
                std::lock_guard<std::mutex> lk(g_cfgMutex);
                ready = isConfigReadyForTranslation(g_cfg);
            }
            if (matchOn && !ready)
            {
                openTranslatorSettingsDialog();
            }
            else if (matchOn && ready && chatHist && !needsDetectBody.empty())
            {
                // Proactively detect the language of the latest incoming message right away
                ensureIncomingWorkers();
                {
                    std::lock_guard<std::mutex> lk(g_inMutex);
                    g_pendingDetectLangs.push_back(DetectLangJob{chatHist, std::move(needsDetectBody)});
                }
                g_inCv.notify_one();
            }
            return;
        }
    }

    g_origOnIMSessionMenuAction(self, userdata);
}

// Hook 3: LLFloaterIMSession::sendMsg(const std::string& msg)
void __fastcall Hook_LLFloaterIMSession_sendMsg(void* self, const MsvcStdString* msg)
{
    ensureMainThreadPump();
    if (self)
    {
        g_imSessionVtable.store(*reinterpret_cast<uintptr_t*>(self), std::memory_order_relaxed);
    }

    bool translateOn = false;
    bool langMatchOn = false;
    std::string detectedLang;
    std::string lastIncoming;
    void* chatHistory = nullptr;

    if (g_bypassSendMsgHook || !self || !msg ||
        !getIMSessionOutgoingParams(self, translateOn, langMatchOn, detectedLang, lastIncoming, chatHistory))
    {
        g_origIMSessionSendMsg(self, msg);
        return;
    }

    std::string text = msg->toStd();
    if (!hasTranslatableLetters(text))
    {
        g_origIMSessionSendMsg(self, msg);
        return;
    }

    bool ready = false;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        ready = isConfigReadyForTranslation(g_cfg);
    }
    if (!ready)
    {
        openTranslatorSettingsDialog();
        g_origIMSessionSendMsg(self, msg);
        return;
    }

    ensureOutgoingWorker();
    {
        std::lock_guard<std::mutex> lk(g_outMutex);
        g_pendingOutIMs.push_back(OutgoingIMJob{
            self,
            chatHistory,
            std::move(text),
            langMatchOn,
            std::move(detectedLang),
            std::move(lastIncoming)
        });
    }
    g_outCv.notify_one();
}

// Hook 4: LLFloaterIMNearbyChat::sendChatFromViewer(const std::string& utf8text, EChatType type, bool animate, S32 default_channel)
void __fastcall Hook_SendChatFromViewer(const MsvcStdString* utf8text, int type, bool animate, int defaultChannel)
{
    ensureMainThreadPump();

    if (g_bypassSendChatHook || !utf8text || defaultChannel != 0 || !isNearbyChatTranslateEnabled())
    {
        g_origSendChatFromViewer(utf8text, type, animate, defaultChannel);
        return;
    }

    bool ready          = false;
    bool allowNearbyOut = true;
    {
        std::lock_guard<std::mutex> lk(g_cfgMutex);
        ready          = isConfigReadyForTranslation(g_cfg);
        allowNearbyOut = g_cfg.translateNearbyChat;
    }
    if (!ready || !allowNearbyOut)
    {
        g_origSendChatFromViewer(utf8text, type, animate, defaultChannel);
        return;
    }

    std::string text = utf8text->toStd();
    // Do not intercept "/<channel>" script commands (e.g. "/1menu", "/-99sit")
    if (text.size() >= 2 && text[0] == '/' &&
        ((text[1] >= '0' && text[1] <= '9') || (text.size() >= 3 && text[1] == '-' && text[2] >= '0' && text[2] <= '9')))
    {
        g_origSendChatFromViewer(utf8text, type, animate, defaultChannel);
        return;
    }

    if (!hasTranslatableLetters(text))
    {
        g_origSendChatFromViewer(utf8text, type, animate, defaultChannel);
        return;
    }

    ensureOutgoingWorker();
    {
        std::lock_guard<std::mutex> lk(g_outMutex);
        g_pendingOutChats.push_back(OutgoingChatJob{std::move(text), type, animate, defaultChannel});
    }
    g_outCv.notify_one();
}

// -----------------------------------------------------------------------------
// Detour Installation Helper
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

    // Copy original prologue instructions
    std::memcpy(tramp, targetFn, copyBytes);

    // Jump back to targetFn + copyBytes via RIP-relative indirect jump:
    //   FF 25 00 00 00 00 [8-byte resumeAddr]
    // Clobbers ZERO registers and ZERO flags (critical for __chkstk prologues).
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

bool resolveAndHookChatTranslatorSEH()
{
    __try
    {
        uint8_t* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        if (!base) return false;

        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

        // Resolve globals and helper functions in SlipstreamViewer.exe
        g_pSavedSettings       = base + slip_rvas::RVA_SAVED_SETTINGS;
        g_pAgentID             = base + slip_rvas::RVA_AGENT_ID;
        g_fnGetBOOL            = reinterpret_cast<FnControlGetBOOL>(base + slip_rvas::RVA_CTRL_GET_BOOL);
        g_fnSetBOOL            = reinterpret_cast<FnControlSetBOOL>(base + slip_rvas::RVA_CTRL_SET_BOOL);
        g_fnProcessStyleUpdate = reinterpret_cast<FnProcessStyleUpdate>(base + slip_rvas::RVA_PROCESS_STYLE_UPDATE);
        g_fnLLSDAsString       = reinterpret_cast<FnLLSDAsString>(base + slip_rvas::RVA_LLSD_AS_STRING);
        g_fnViewerDeleteSized  = reinterpret_cast<FnViewerDeleteSized>(base + slip_rvas::RVA_VIEWER_DELETE_SIZED);

        // Verify expected prologue bytes before installing each detour
        // 1. LLChatHistory::appendMessage:
        static const uint8_t kExpAppend[17] = {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53,
            0xB8, 0x38, 0x11, 0x00, 0x00
        };
        g_origAppendMessage = reinterpret_cast<FnAppendMessage>(
            installInlineDetour(base + slip_rvas::RVA_CHAT_HISTORY_APPEND, reinterpret_cast<void*>(&Hook_LLChatHistory_appendMessage),
                                12, kExpAppend, sizeof(kExpAppend)));

        // 2. LLFloaterIMSessionTab::onIMSessionMenuItemClicked (13 bytes)
        static const uint8_t kExpMenu[13] = {
            0x55, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00
        };
        g_origOnIMSessionMenuAction = reinterpret_cast<FnOnIMSessionMenuAction>(
            installInlineDetour(base + slip_rvas::RVA_ON_IM_MENU_ACTION, reinterpret_cast<void*>(&Hook_OnIMSessionMenuItemClicked),
                                13, kExpMenu, sizeof(kExpMenu)));

        // 3. LLFloaterIMSession::sendMsg (13 bytes)
        static const uint8_t kExpSendIM[13] = {
            0x55, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x58, 0x48, 0x8D, 0x6C, 0x24, 0x50
        };
        g_origIMSessionSendMsg = reinterpret_cast<FnIMSessionSendMsg>(
            installInlineDetour(base + slip_rvas::RVA_IM_SESSION_SEND_MSG, reinterpret_cast<void*>(&Hook_LLFloaterIMSession_sendMsg),
                                13, kExpSendIM, sizeof(kExpSendIM)));

        // 4. LLFloaterIMNearbyChat::sendChatFromViewer (15 bytes)
        static const uint8_t kExpSendChat[15] = {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xF8, 0x01, 0x00, 0x00
        };
        g_origSendChatFromViewer = reinterpret_cast<FnSendChatFromViewer>(
            installInlineDetour(base + slip_rvas::RVA_NEARBY_CHAT_SEND, reinterpret_cast<void*>(&Hook_SendChatFromViewer),
                                15, kExpSendChat, sizeof(kExpSendChat)));

        return g_origAppendMessage != nullptr &&
               g_origOnIMSessionMenuAction != nullptr &&
               g_origIMSessionSendMsg != nullptr &&
               g_origSendChatFromViewer != nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

} // namespace

// -----------------------------------------------------------------------------
// Public Entry Points
// -----------------------------------------------------------------------------
void initChatTranslator(LogFn logFn)
{
    g_logFn = logFn;
    static std::once_flag s_initOnce;
    std::call_once(s_initOnce, []() {
        loadConfigFromDisk();
        loadCacheFromDisk();
        bool ok = resolveAndHookChatTranslatorSEH();
        xl8Log(ok ? 2 /*INFO*/ : 1 /*WARN*/,
               ok ? "[ChatTranslator] Hooked Multi-Provider AI Live IM & Chat Translator (Gemini, Antigravity CLI, Grok CLI, OpenAI-compat, Custom CLI)"
                  : "[ChatTranslator] Warning: failed to hook one or more IM/Chat translation targets");
    });
}

void shutdownChatTranslator()
{
    g_shuttingDown.store(true);
    g_outCv.notify_all();
    g_inCv.notify_all();
    if (HWND ui = g_settingsHwnd.load())
    {
        PostMessageW(ui, WM_CLOSE, 0, 0);
    }
}

} // namespace chat_xl8

#endif // _WIN32
