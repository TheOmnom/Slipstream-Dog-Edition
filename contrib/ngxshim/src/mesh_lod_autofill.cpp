#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include "mesh_lod_autofill.h"
#include "viewer_rvas.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace mesh_autofill {
namespace {

LogFn g_logFn = nullptr;
void afLog(int level, const char* msg)
{
    if (g_logFn) g_logFn(level, msg);
}

std::atomic<bool> g_shuttingDown{false};

// -----------------------------------------------------------------------------
// ABI-compatible MSVC x64 Release std::string (32 bytes)
// -----------------------------------------------------------------------------
struct MsvcStdString
{
    union
    {
        char  buf[16];
        char* ptr;
    };
    size_t size;
    size_t cap;

    const char* data() const { return (cap >= 16) ? ptr : buf; }
    std::string toStd() const
    {
        if (size == 0 || size > 32768) return {};
        return std::string(data(), size);
    }
};

// -----------------------------------------------------------------------------
// Resolved SlipstreamViewer.exe (1.6.0.24 / e6107ec629) functions & globals
// -----------------------------------------------------------------------------
using FnLoadModel           = void(__fastcall*)(void* self, MsvcStdString* filenameByVal, int32_t lod, bool forceDisableSlm, bool physicsPreset);
using FnLookupLODModelFiles = void(__fastcall*)(void* self, int32_t lod);
using FnSetCtrlLoadFromFile = void(__fastcall*)(void* fmp, int32_t lod);
using FnViewerNew           = void*(__fastcall*)(size_t bytes);
using FnViewerDeleteSized   = void(__fastcall*)(void* ptr, size_t bytes);

void**                g_ppFloaterModelPreview = nullptr;
FnSetCtrlLoadFromFile g_fnSetCtrlLoadFromFile = nullptr;
FnViewerNew           g_fnViewerNew           = nullptr;
FnViewerDeleteSized   g_fnViewerDeleteSized   = nullptr;

FnLoadModel           g_origLoadModel         = nullptr;
FnLookupLODModelFiles g_origLookupLODFiles    = nullptr;

// -----------------------------------------------------------------------------
// Viewer-heap MsvcStdString construction / destruction (exact MSVC ABI match)
// -----------------------------------------------------------------------------
void constructViewerString(MsvcStdString& dst, const std::string& src)
{
    std::memset(&dst, 0, sizeof(dst));
    const size_t len = src.size();
    if (len < 16)
    {
        if (len > 0) std::memcpy(dst.buf, src.data(), len);
        dst.buf[len] = '\0';
        dst.size = len;
        dst.cap = 15;
        return;
    }

    size_t cap = std::max<size_t>(22, len | 15);
    if (cap >= 0xFFF)
    {
        // MSVC big-allocation 32-byte aligned sentinel header
        void* raw = g_fnViewerNew(cap + 0x28);
        uintptr_t aligned = (reinterpret_cast<uintptr_t>(raw) + 0x27) & ~static_cast<uintptr_t>(0x1F);
        *reinterpret_cast<void**>(aligned - 8) = raw;
        dst.ptr = reinterpret_cast<char*>(aligned);
    }
    else
    {
        dst.ptr = static_cast<char*>(g_fnViewerNew(cap + 1));
    }
    std::memcpy(dst.ptr, src.data(), len);
    dst.ptr[len] = '\0';
    dst.size = len;
    dst.cap = cap;
}

void destroyViewerString(MsvcStdString* s)
{
    if (!s || s->cap < 16 || !s->ptr || !g_fnViewerDeleteSized) return;
    size_t cap = s->cap;
    char* ptr = s->ptr;
    s->ptr = nullptr;
    s->size = 0;
    s->cap = 15;

    if (cap + 1 >= 0x1000)
    {
        void* raw = *reinterpret_cast<void**>(ptr - 8);
        g_fnViewerDeleteSized(raw, cap + 0x28);
    }
    else
    {
        g_fnViewerDeleteSized(ptr, cap + 1);
    }
}

// -----------------------------------------------------------------------------
// UTF-8 / Windows Filesystem Helpers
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

std::string toLowerAscii(std::string_view sv)
{
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

bool fileExistsAndCanonical(const std::string& candidateUtf8, std::string& actualPathOut)
{
    std::wstring wpath = utf8ToWide(candidateUtf8);
    if (wpath.empty()) return false;

    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(wpath.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);

    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;

    // Preserve exact on-disk casing of the matched filename for clean display in the UI box
    size_t slash = candidateUtf8.find_last_of("\\/");
    std::string dirPart = (slash == std::string::npos) ? "" : candidateUtf8.substr(0, slash + 1);
    actualPathOut = dirPart + wideToUtf8(fd.cFileName);
    return true;
}

// -----------------------------------------------------------------------------
// Smart Multi-Convention Mesh Path Parsing & Matching
// -----------------------------------------------------------------------------
// LLModel LOD constants:
//   0 = LOD_IMPOSTOR (Lowest)
//   1 = LOD_LOW      (Low)
//   2 = LOD_MEDIUM   (Medium)
//   3 = LOD_HIGH     (High)
//   4 = LOD_PHYSICS  (Physics)
struct ParsedMeshPath
{
    std::string dir;        // includes trailing separator if present
    std::string stem;       // filename without extension
    std::string ext;        // original extension including '.', e.g. ".glb"
    std::string base;       // stem with recognized LOD/PHYS suffix stripped (empty if standalone e.g. "high.glb")
    int         role = -1;  // 0..4 if a known suffix/standalone role was detected, else -1
    bool        isLod0High = false; // true if High file used _LOD0 (Unreal/Unity reversed order: LOD0=High..LOD3=Lowest)
};

bool isSupportedMeshExt(const std::string& extLower)
{
    return extLower == ".glb" || extLower == ".gltf" || extLower == ".dae" || extLower == ".fbx";
}

ParsedMeshPath parseMeshPath(const std::string& fullPath)
{
    ParsedMeshPath p;
    size_t slash = fullPath.find_last_of("\\/");
    std::string fname;
    if (slash != std::string::npos)
    {
        p.dir = fullPath.substr(0, slash + 1);
        fname = fullPath.substr(slash + 1);
    }
    else
    {
        fname = fullPath;
    }

    size_t dot = fname.find_last_of('.');
    if (dot != std::string::npos)
    {
        std::string extCand = fname.substr(dot);
        if (isSupportedMeshExt(toLowerAscii(extCand)))
        {
            p.stem = fname.substr(0, dot);
            p.ext = extCand;
        }
        else
        {
            p.stem = fname;
        }
    }
    else
    {
        p.stem = fname;
    }

    p.base = p.stem;
    std::string stemLower = toLowerAscii(p.stem);

    struct TokenDef { const char* tok; int role; };
    // Ordered longest-first so "lowest" matches before "low", "physics" before "phys", "medium" before "med"
    static const TokenDef kTokens[] = {
        {"lowest",    0},
        {"impostor",  0},
        {"physics",   4},
        {"collision", 4},
        {"medium",    2},
        {"high",      3},
        {"lod3",      3},
        {"lod2",      2},
        {"lod1",      1},
        {"lod0",      0},
        {"phys",      4},
        {"hull",      4},
        {"med",       2},
        {"low",       1},
        {"col",       4},
        {"hi",        3},
    };

    // 1. Check exact standalone name (e.g. "high.glb", "med.glb", "low.glb", "lowest.glb", "phys.glb")
    for (const auto& td : kTokens)
    {
        if (stemLower == td.tok)
        {
            p.base.clear();
            p.role = td.role;
            p.isLod0High = (std::strcmp(td.tok, "lod0") == 0);
            return p;
        }
    }

    // 2. Check suffix with delimiter '_', '-', or ' ' (e.g. "11_Tetherball_Pole_HIGH")
    for (const auto& td : kTokens)
    {
        size_t tlen = std::strlen(td.tok);
        if (stemLower.size() > tlen + 1)
        {
            size_t pos = stemLower.size() - tlen;
            char sep = stemLower[pos - 1];
            if ((sep == '_' || sep == '-' || sep == ' ') && stemLower.compare(pos, tlen, td.tok) == 0)
            {
                p.base = p.stem.substr(0, pos - 1);
                p.role = td.role;
                p.isLod0High = (std::strcmp(td.tok, "lod0") == 0);
                return p;
            }
        }
    }

    return p;
}

std::vector<const char*> tokensForTargetLod(int targetLod, bool isLod0High)
{
    switch (targetLod)
    {
    case 3: // HIGH
        return {"HIGH", "HI", "LOD3"};
    case 2: // MEDIUM
        return isLod0High ? std::vector<const char*>{"LOD1", "MED", "MEDIUM"}
                          : std::vector<const char*>{"MED", "MEDIUM", "LOD2"};
    case 1: // LOW
        return isLod0High ? std::vector<const char*>{"LOD2", "LOW"}
                          : std::vector<const char*>{"LOW", "LOD1"};
    case 0: // LOWEST
        return isLod0High ? std::vector<const char*>{"LOD3", "LOWEST", "IMPOSTOR"}
                          : std::vector<const char*>{"LOWEST", "LOD0", "IMPOSTOR"};
    case 4: // PHYSICS
        return {"PHYS", "PHYSICS", "COL", "COLLISION", "HULL"};
    default:
        return {};
    }
}

bool findCompanionMeshFile(const ParsedMeshPath& ref, int targetLod, const std::string& excludePath, std::string& foundOut)
{
    if (ref.ext.empty()) return false;

    const std::string excludeLower = toLowerAscii(excludePath);
    const std::vector<const char*> tokens = tokensForTargetLod(targetLod, ref.isLod0High);
    if (tokens.empty()) return false;

    // Build extension priority list: same extension first, then other SL-supported formats
    std::vector<std::string> exts;
    exts.push_back(ref.ext);
    const std::string refExtLower = toLowerAscii(ref.ext);
    for (const char* e : {".glb", ".gltf", ".dae", ".fbx"})
    {
        if (refExtLower != e) exts.emplace_back(e);
    }

    auto tryCandidate = [&](const std::string& cand) -> bool {
        std::string actual;
        if (!fileExistsAndCanonical(cand, actual)) return false;
        if (toLowerAscii(actual) == excludeLower) return false;
        foundOut = actual;
        return true;
    };

    // Pass 1: Matching base prefix with '_', '-', or ' ' (e.g. 11_Tetherball_Pole_MED.glb)
    if (!ref.base.empty())
    {
        for (const std::string& ext : exts)
        {
            for (const char* tok : tokens)
            {
                for (char sep : {'_', '-', ' '})
                {
                    if (tryCandidate(ref.dir + ref.base + sep + tok + ext))
                        return true;
                }
            }
        }
    }

    // Pass 2: Standalone files in the same folder (e.g. high.glb / med.glb / low.glb / lowest.glb / phys.glb)
    for (const std::string& ext : exts)
    {
        for (const char* tok : tokens)
        {
            if (tryCandidate(ref.dir + tok + ext))
                return true;
        }
    }

    // Pass 3: For HIGH redirect only — also allow base without suffix (e.g. Chair.glb next to Chair_MED.glb)
    if (targetLod == 3 && !ref.base.empty())
    {
        for (const std::string& ext : exts)
        {
            if (tryCandidate(ref.dir + ref.base + ext))
                return true;
        }
    }

    return false;
}

const char* lodLabel(int lod)
{
    switch (lod)
    {
    case 0: return "LOWEST";
    case 1: return "LOW";
    case 2: return "MED";
    case 3: return "HIGH";
    case 4: return "PHYS";
    default: return "?";
    }
}

// -----------------------------------------------------------------------------
// Hook 1: LLModelPreview::lookupLODModelFiles(void* self, int32_t lod)
// -----------------------------------------------------------------------------
void lookupLodFilesBody(void* self, int32_t lod)
{
    if (!self || g_shuttingDown.load(std::memory_order_relaxed))
    {
        if (g_origLookupLODFiles) g_origLookupLODFiles(self, lod);
        return;
    }

    // mLookUpLodFiles at [self + 0x622]
    uint8_t* pLookUpFlag = static_cast<uint8_t*>(self) + 0x622;
    if (lod == 4 /* LLModel::LOD_PHYSICS */)
    {
        *pLookUpFlag = 0;
        return;
    }

    const int32_t nextLod = (lod - 1 >= 0) ? (lod - 1) : 4;

    // mLODFile[LLModel::LOD_HIGH] at [self + 0x5D8]
    const MsvcStdString* highStr = reinterpret_cast<const MsvcStdString*>(static_cast<const uint8_t*>(self) + 0x5D8);
    const std::string highPath = highStr ? highStr->toStd() : std::string();

    if (!highPath.empty())
    {
        ParsedMeshPath parsed = parseMeshPath(highPath);
        std::string foundFile;
        if (findCompanionMeshFile(parsed, nextLod, highPath, foundFile))
        {
            if (g_ppFloaterModelPreview && *g_ppFloaterModelPreview && g_fnSetCtrlLoadFromFile)
            {
                g_fnSetCtrlLoadFromFile(*g_ppFloaterModelPreview, nextLod);
            }

            char logBuf[512];
            size_t sl = foundFile.find_last_of("\\/");
            const char* baseName = (sl != std::string::npos) ? (foundFile.c_str() + sl + 1) : foundFile.c_str();
            std::snprintf(logBuf, sizeof(logBuf),
                          "[MeshLodAutofill] Auto-filled %s (LOD %d) from file: %s",
                          lodLabel(nextLod), nextLod, baseName);
            afLog(0, logBuf);

            MsvcStdString viewerFile{};
            constructViewerString(viewerFile, foundFile);
            g_origLoadModel(self, &viewerFile, nextLod, false, false);
            return;
        }
    }

    // Companion not found for this slot -> chain to next LOD slot
    lookupLodFilesBody(self, nextLod);
}

void lookupLodFilesImplSEH(void* self, int32_t lod)
{
    __try
    {
        lookupLodFilesBody(self, lod);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        if (g_origLookupLODFiles) g_origLookupLODFiles(self, lod);
    }
}

void __fastcall Hook_LLModelPreview_lookupLODModelFiles(void* self, int32_t lod)
{
    lookupLodFilesImplSEH(self, lod);
}

// -----------------------------------------------------------------------------
// Hook 2: LLModelPreview::loadModel(void* self, MsvcStdString* filenameByVal, S32 lod, bool forceDisableSlm, bool physicsPreset)
// - Ensures mLookUpLodFiles = true for single-upload High LOD loads (including drag-and-drop and High Browse).
// - If user picks a _MED/_LOW/_LOWEST/_PHYS file for High LOD while a matching _HIGH file exists
//   in the same folder, redirects High LOD to the _HIGH file so all 5 slots fill into their proper places.
// -----------------------------------------------------------------------------
void __fastcall Hook_LLModelPreview_loadModel(void* self, MsvcStdString* filenameByVal, int32_t lod, bool forceDisableSlm, bool physicsPreset)
{
    if (!self || !filenameByVal || g_shuttingDown.load(std::memory_order_relaxed))
    {
        g_origLoadModel(self, filenameByVal, lod, forceDisableSlm, physicsPreset);
        return;
    }

    // Single-upload High LOD load (bulk uploader passes forceDisableSlm == true)
    if (lod == 3 /* LLModel::LOD_HIGH */ && !forceDisableSlm && !physicsPreset)
    {
        std::string picked = filenameByVal->toStd();
        if (!picked.empty())
        {
            // Enable companion lookup even on drag-and-drop or manual High Browse
            *(static_cast<uint8_t*>(self) + 0x622) = 1;

            ParsedMeshPath parsed = parseMeshPath(picked);
            // If user picked MED/LOW/LOWEST/PHYS in the High picker, redirect to matching HIGH file if present
            if (parsed.role != -1 && parsed.role != 3 && !parsed.isLod0High)
            {
                std::string highFile;
                if (findCompanionMeshFile(parsed, 3, picked, highFile))
                {
                    char logBuf[512];
                    size_t sl = highFile.find_last_of("\\/");
                    const char* baseName = (sl != std::string::npos) ? (highFile.c_str() + sl + 1) : highFile.c_str();
                    std::snprintf(logBuf, sizeof(logBuf),
                                  "[MeshLodAutofill] Redirected High LOD to companion HIGH file: %s", baseName);
                    afLog(0, logBuf);

                    // Destroy caller's by-value string and pass viewer-allocated redirected string
                    destroyViewerString(filenameByVal);
                    MsvcStdString redirected{};
                    constructViewerString(redirected, highFile);
                    g_origLoadModel(self, &redirected, lod, forceDisableSlm, physicsPreset);
                    return;
                }
            }
        }
    }

    g_origLoadModel(self, filenameByVal, lod, forceDisableSlm, physicsPreset);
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

bool resolveAndHookMeshAutofillSEH()
{
    __try
    {
        uint8_t* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        if (!base) return false;

        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

        g_ppFloaterModelPreview = reinterpret_cast<void**>(base + slip_rvas::RVA_FLOATER_MODEL_PREVIEW_INST);
        g_fnSetCtrlLoadFromFile = reinterpret_cast<FnSetCtrlLoadFromFile>(base + slip_rvas::RVA_SET_CTRL_LOAD_FROM_FILE);
        g_fnViewerNew           = reinterpret_cast<FnViewerNew>(base + slip_rvas::RVA_VIEWER_NEW);
        g_fnViewerDeleteSized   = reinterpret_cast<FnViewerDeleteSized>(base + slip_rvas::RVA_VIEWER_DELETE_SIZED);

        // 1. LLModelPreview::loadModel (19 bytes)
        static const uint8_t kExpLoadModel[19] = {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53,
            0x48, 0x81, 0xEC, 0x48, 0x06, 0x00, 0x00
        };
        g_origLoadModel = reinterpret_cast<FnLoadModel>(
            installInlineDetour(base + slip_rvas::RVA_MODEL_PREVIEW_LOAD, reinterpret_cast<void*>(&Hook_LLModelPreview_loadModel),
                                19, kExpLoadModel, sizeof(kExpLoadModel)));

        // 2. LLModelPreview::lookupLODModelFiles (19 bytes)
        static const uint8_t kExpLookupLod[19] = {
            0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53,
            0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00
        };
        g_origLookupLODFiles = reinterpret_cast<FnLookupLODModelFiles>(
            installInlineDetour(base + slip_rvas::RVA_MODEL_PREVIEW_LOOKUP_LOD, reinterpret_cast<void*>(&Hook_LLModelPreview_lookupLODModelFiles),
                                19, kExpLookupLod, sizeof(kExpLookupLod)));

        return g_origLoadModel != nullptr && g_origLookupLODFiles != nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

} // namespace

void initMeshLodAutofill(LogFn logFn)
{
    g_logFn = logFn;
    static std::once_flag s_initOnce;
    std::call_once(s_initOnce, []() {
        bool ok = resolveAndHookMeshAutofillSEH();
        afLog(0 /*SLIP_NR_LOG_INFO*/,
              ok ? "[MeshLodAutofill] Hooked Mesh Uploader auto-fill for HIGH/MED/LOW/LOWEST/PHYS & LOD0-3 companion files"
                 : "[MeshLodAutofill] Warning: failed to hook LLModelPreview::loadModel or lookupLODModelFiles");
    });
}

void shutdownMeshLodAutofill()
{
    g_shuttingDown.store(true, std::memory_order_relaxed);
}

} // namespace mesh_autofill

#endif // _WIN32
