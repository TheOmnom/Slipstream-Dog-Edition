#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include "folder_exporter.h"
#include "viewer_rvas.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <objbase.h>
#include <shlobj.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <wincodec.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <queue>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "dwmapi.lib")

namespace folder_exp {
namespace {

namespace fs = std::filesystem;

LogFn g_logFn = nullptr;
void expLog(int level, const char* msg)
{
    if (g_logFn && msg) g_logFn(level, msg);
}

// -----------------------------------------------------------------------------
// ABI-compatible Second Life & OpenJPEG 2.5.4 structures
// -----------------------------------------------------------------------------
struct ExpUUID
{
    uint8_t b[16]{};

    bool isNull() const
    {
        for (int i = 0; i < 16; ++i)
            if (b[i] != 0) return false;
        return true;
    }
    bool operator==(const ExpUUID& o) const { return std::memcmp(b, o.b, 16) == 0; }
    bool operator!=(const ExpUUID& o) const { return std::memcmp(b, o.b, 16) != 0; }

    std::string toString() const
    {
        char buf[40];
        std::snprintf(buf, sizeof(buf),
            "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
            b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
            b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
        return buf;
    }
};

struct ExpUUIDHash
{
    size_t operator()(const ExpUUID& u) const noexcept
    {
        uint64_t a = 0, c = 0;
        std::memcpy(&a, u.b, 8);
        std::memcpy(&c, u.b + 8, 8);
        return static_cast<size_t>(a ^ (c * 0x9e3779b97f4a7c15ULL));
    }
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
        if (size == 0 || size > 8192) return {};
        return std::string(data(), size);
    }
};

struct MsvcPtrVector
{
    void** first;
    void** last;
    void** end;
};

struct LLHostBin
{
    uint32_t mPort = 0;
    uint32_t mIP   = 0;
};

// MSVC x64 Release std::function<void(const ExpUUID&, int32_t, void*, int32_t, int32_t)>
// Matches SlipstreamViewer.exe _Func_impl_no_alloc<LLGetAssetCallback> at base + 0x3F93AA8
struct MsvcStdFunctionAssetCb
{
    uintptr_t vtable = 0;
    void*     fnPtr  = nullptr;
    uint64_t  pad[5]{};
    void*     implPtr = nullptr; // Points to &this->vtable
};
static_assert(sizeof(MsvcStdFunctionAssetCb) == 64, "std::function size must be 64 bytes");

enum SLAssetType : int32_t
{
    AT_TEXTURE      = 0,
    AT_SOUND        = 1,
    AT_CALLINGCARD  = 2,
    AT_LANDMARK     = 3,
    AT_SCRIPT       = 4,
    AT_CLOTHING     = 5,
    AT_OBJECT       = 6,
    AT_NOTECARD     = 7,
    AT_CATEGORY     = 8,
    AT_LSL_TEXT     = 10,
    AT_LSL_BYTECODE = 11,
    AT_TEXTURE_TGA  = 12,
    AT_BODYPART     = 13,
    AT_SOUND_WAV    = 17,
    AT_IMAGE_TGA    = 18,
    AT_IMAGE_JPEG   = 19,
    AT_ANIMATION    = 20,
    AT_GESTURE      = 21,
    AT_LINK         = 24,
    AT_LINK_FOLDER  = 25,
    AT_MESH         = 49,
    AT_SETTINGS     = 56,
    AT_MATERIAL     = 57,
};

enum SLFolderType : int32_t
{
    FT_ROOT_INVENTORY       = 8,
    FT_TRASH                = 14,
    FT_CURRENT_OUTFIT       = 46,
    FT_MARKETPLACE_LISTINGS = 53,
    FT_MARKETPLACE_STOCK    = 54,
    FT_MARKETPLACE_VERSION  = 55,
};

constexpr uint32_t PERM_ITEM_UNRESTRICTED = 0x0000E000u; // PERM_MODIFY | PERM_COPY | PERM_TRANSFER

// -----------------------------------------------------------------------------
// Resolved SlipstreamViewer.exe (1.6.0.24 / e6107ec629) functions & globals
// -----------------------------------------------------------------------------
using FnFetchDescendentsOf     = bool(__fastcall*)(const void* inv, const ExpUUID* folderId);
using FnGetCategory            = void*(__fastcall*)(const void* inv, const ExpUUID* folderId);
using FnGetDirectDescendentsOf = void(__fastcall*)(const void* inv, const ExpUUID* folderId, MsvcPtrVector** outCats, MsvcPtrVector** outItems);
using FnCheckPermissionsSet    = bool(__fastcall*)(const void* item, uint32_t permMask);
using FnAgentGetRegion         = void*(__fastcall*)(void* agent);
using FnGetInvItemAsset        = void(__fastcall*)(void* assetStorage,
                                                   const LLHostBin* objectSim,
                                                   const ExpUUID* agentId,
                                                   const ExpUUID* sessionId,
                                                   const ExpUUID* ownerId,
                                                   const ExpUUID* taskId,
                                                   const ExpUUID* itemId,
                                                   const ExpUUID* assetId,
                                                   int32_t atype,
                                                   void* stdFuncCb,
                                                   void* userData,
                                                   bool isPriority);
using FnLLFileSystemCtor       = void*(__fastcall*)(void* self, const ExpUUID* assetId, int32_t atype, int32_t mode);
using FnLLFileSystemGetSize    = int32_t(__fastcall*)(void* self);
using FnLLFileSystemRead       = bool(__fastcall*)(void* self, uint8_t* buf, int32_t bytes);
using FnLLFileSystemDtor       = void(__fastcall*)(void* self);

void*                    g_pInventory               = nullptr;
FnFetchDescendentsOf     g_fnFetchDescendentsOf     = nullptr;
FnGetCategory            g_fnGetCategory            = nullptr;
FnGetDirectDescendentsOf g_fnGetDirectDescendentsOf = nullptr;

uint8_t*                 g_exeBase                  = nullptr;
void**                   g_ppAssetStorage           = nullptr; // base + 0xE006AC8
void*                    g_pAgent                   = nullptr; // base + 0xDC65518
const ExpUUID*           g_pAgentID                 = nullptr; // base + 0xDC6A9B4
const ExpUUID*           g_pSessionID               = nullptr; // base + 0xDC6A9C4
FnAgentGetRegion         g_fnAgentGetRegion         = nullptr; // base + 0x891160
FnCheckPermissionsSet    g_fnCheckPermissionsSet    = nullptr; // base + 0x1F0D470
FnGetInvItemAsset        g_fnGetInvItemAsset        = nullptr; // base + 0x2D221E0
uintptr_t                g_assetCbVtable            = 0;       // base + 0x3F93AA8
FnLLFileSystemCtor       g_fnFsCtor                 = nullptr; // base + 0x31912E0
FnLLFileSystemGetSize    g_fnFsGetSize              = nullptr; // base + 0x3192D40
FnLLFileSystemRead       g_fnFsRead                 = nullptr; // base + 0x3192A50
FnLLFileSystemDtor       g_fnFsDtor                 = nullptr; // base + 0x3191F50
int32_t                  g_fsReadMode               = 1;

// Helper accessors on LLViewerInventoryCategory / LLViewerInventoryItem
inline const ExpUUID& objUUID(const void* obj)
{
    return *reinterpret_cast<const ExpUUID*>(static_cast<const uint8_t*>(obj) + 0x10);
}
inline const ExpUUID& objParentUUID(const void* obj)
{
    return *reinterpret_cast<const ExpUUID*>(static_cast<const uint8_t*>(obj) + 0x20);
}
inline int32_t objRawAssetType(const void* obj)
{
    return *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(obj) + 0x44);
}
inline std::string objName(const void* obj)
{
    return reinterpret_cast<const MsvcStdString*>(static_cast<const uint8_t*>(obj) + 0x48)->toStd();
}
inline int32_t catPreferredType(const void* cat)
{
    return *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(cat) + 0x70);
}

inline const ExpUUID* itemGetAssetUUID(const void* item)
{
    void** vt = *reinterpret_cast<void** const*>(item);
    using FnGetAssetUUID = const ExpUUID*(__fastcall*)(const void*);
    return reinterpret_cast<FnGetAssetUUID>(vt[0x98 / 8])(item);
}

inline const ExpUUID* itemGetOwnerUUID(const void* item)
{
    void** vt = *reinterpret_cast<void** const*>(item);
    using FnGetPerms = const uint8_t*(__fastcall*)(const void*);
    const uint8_t* perms = reinterpret_cast<FnGetPerms>(vt[0x88 / 8])(item);
    return perms ? reinterpret_cast<const ExpUUID*>(perms + 0x10) : nullptr;
}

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

// Sanitize a Second Life folder or item name into a valid Windows path component
std::wstring sanitizeWinName(const std::string& utf8Name, const wchar_t* fallback)
{
    std::wstring w = utf8ToWide(utf8Name);
    std::wstring out;
    out.reserve(w.size());
    for (wchar_t c : w)
    {
        if (c < 0x20 || c == L'<' || c == L'>' || c == L':' || c == L'"' ||
            c == L'/' || c == L'\\' || c == L'|' || c == L'?' || c == L'*')
        {
            out.push_back(L'_');
        }
        else
        {
            out.push_back(c);
        }
    }
    while (!out.empty() && (out.front() == L' ' || out.front() == L'.')) out.erase(out.begin());
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    if (out.empty()) out = fallback;
    if (out.size() > 110) out.resize(110);

    // Avoid reserved Windows DOS device names
    std::wstring up = out;
    for (wchar_t& c : up) c = static_cast<wchar_t>(towupper(c));
    static const wchar_t* kReserved[] = {
        L"CON", L"PRN", L"AUX", L"NUL",
        L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9",
        L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"
    };
    for (const wchar_t* r : kReserved)
    {
        if (up == r) { out = L"_" + out; break; }
    }
    return out;
}

// -----------------------------------------------------------------------------
// OpenJPEG 2.5.4 (openjp2.dll) + Windows WIC PNG Decoder
// -----------------------------------------------------------------------------
struct OpjImageComp25
{
    uint32_t dx;            // +0x00
    uint32_t dy;            // +0x04
    uint32_t w;             // +0x08
    uint32_t h;             // +0x0C
    uint32_t x0;            // +0x10
    uint32_t y0;            // +0x14
    uint32_t prec;          // +0x18
    uint32_t bpp;           // +0x1C
    uint32_t sgnd;          // +0x20
    uint32_t resno_decoded; // +0x24
    uint32_t factor;        // +0x28
    uint32_t pad;           // +0x2C
    int32_t* data;          // +0x30 (verified via opj_image_destroy)
    uint16_t alpha;         // +0x38
    uint16_t pad2[3];       // +0x3A..0x3F
};
static_assert(sizeof(OpjImageComp25) == 0x40, "OpjImageComp25 must be 64 bytes");

struct OpjImage25
{
    uint32_t        x0, y0, x1, y1; // +0x00..0x0F
    uint32_t        numcomps;       // +0x10
    int32_t         color_space;    // +0x14
    OpjImageComp25* comps;          // +0x18
    uint8_t*        icc_buf;        // +0x20
    uint32_t        icc_len;        // +0x28
};

struct OpjApi
{
    bool loaded = false;
    void*    (*create_decompress)(int format) = nullptr;
    void     (*set_default_decoder_parameters)(void* params) = nullptr;
    int      (*setup_decoder)(void* codec, void* params) = nullptr;
    void*    (*stream_default_create)(int is_input) = nullptr;
    void     (*stream_destroy)(void* stream) = nullptr;
    void     (*stream_set_read_function)(void* stream, size_t(*fn)(void*, size_t, void*)) = nullptr;
    void     (*stream_set_skip_function)(void* stream, int64_t(*fn)(int64_t, void*)) = nullptr;
    void     (*stream_set_seek_function)(void* stream, int(*fn)(int64_t, void*)) = nullptr;
    void     (*stream_set_user_data)(void* stream, void* data, void(*free_fn)(void*)) = nullptr;
    void     (*stream_set_user_data_length)(void* stream, uint64_t len) = nullptr;
    int      (*read_header)(void* stream, void* codec, OpjImage25** out_img) = nullptr;
    int      (*decode)(void* codec, void* stream, OpjImage25* img) = nullptr;
    void     (*image_destroy)(OpjImage25* img) = nullptr;
    void     (*destroy_codec)(void* codec) = nullptr;
};

OpjApi g_opj;
std::once_flag g_opjOnce;

void ensureOpenJpegLoaded()
{
    std::call_once(g_opjOnce, []() {
        HMODULE h = GetModuleHandleW(L"openjp2.dll");
        if (!h) h = LoadLibraryW(L"openjp2.dll");
        if (!h) return;

        auto gp = [h](const char* n) -> FARPROC { return GetProcAddress(h, n); };
        g_opj.create_decompress              = reinterpret_cast<decltype(g_opj.create_decompress)>(gp("opj_create_decompress"));
        g_opj.set_default_decoder_parameters = reinterpret_cast<decltype(g_opj.set_default_decoder_parameters)>(gp("opj_set_default_decoder_parameters"));
        g_opj.setup_decoder                  = reinterpret_cast<decltype(g_opj.setup_decoder)>(gp("opj_setup_decoder"));
        g_opj.stream_default_create          = reinterpret_cast<decltype(g_opj.stream_default_create)>(gp("opj_stream_default_create"));
        g_opj.stream_destroy                 = reinterpret_cast<decltype(g_opj.stream_destroy)>(gp("opj_stream_destroy"));
        g_opj.stream_set_read_function       = reinterpret_cast<decltype(g_opj.stream_set_read_function)>(gp("opj_stream_set_read_function"));
        g_opj.stream_set_skip_function       = reinterpret_cast<decltype(g_opj.stream_set_skip_function)>(gp("opj_stream_set_skip_function"));
        g_opj.stream_set_seek_function       = reinterpret_cast<decltype(g_opj.stream_set_seek_function)>(gp("opj_stream_set_seek_function"));
        g_opj.stream_set_user_data           = reinterpret_cast<decltype(g_opj.stream_set_user_data)>(gp("opj_stream_set_user_data"));
        g_opj.stream_set_user_data_length    = reinterpret_cast<decltype(g_opj.stream_set_user_data_length)>(gp("opj_stream_set_user_data_length"));
        g_opj.read_header                    = reinterpret_cast<decltype(g_opj.read_header)>(gp("opj_read_header"));
        g_opj.decode                         = reinterpret_cast<decltype(g_opj.decode)>(gp("opj_decode"));
        g_opj.image_destroy                  = reinterpret_cast<decltype(g_opj.image_destroy)>(gp("opj_image_destroy"));
        g_opj.destroy_codec                  = reinterpret_cast<decltype(g_opj.destroy_codec)>(gp("opj_destroy_codec"));

        g_opj.loaded = g_opj.create_decompress && g_opj.set_default_decoder_parameters &&
                       g_opj.setup_decoder && g_opj.stream_default_create && g_opj.stream_destroy &&
                       g_opj.stream_set_read_function && g_opj.stream_set_skip_function &&
                       g_opj.stream_set_seek_function && g_opj.stream_set_user_data &&
                       g_opj.stream_set_user_data_length && g_opj.read_header && g_opj.decode &&
                       g_opj.image_destroy && g_opj.destroy_codec;
    });
}

struct MemStreamBuf
{
    const uint8_t* data;
    size_t         size;
    size_t         pos;
};

size_t opjMemRead(void* outBuf, size_t nbBytes, void* userData)
{
    auto* m = static_cast<MemStreamBuf*>(userData);
    if (!m || m->pos >= m->size) return static_cast<size_t>(-1);
    size_t avail = m->size - m->pos;
    size_t n = std::min(nbBytes, avail);
    std::memcpy(outBuf, m->data + m->pos, n);
    m->pos += n;
    return n;
}

int64_t opjMemSkip(int64_t nbBytes, void* userData)
{
    auto* m = static_cast<MemStreamBuf*>(userData);
    if (!m) return -1;
    if (nbBytes < 0)
    {
        size_t back = static_cast<size_t>(-nbBytes);
        if (back > m->pos) m->pos = 0;
        else m->pos -= back;
        return nbBytes;
    }
    size_t avail = m->size - m->pos;
    size_t step = std::min(static_cast<size_t>(nbBytes), avail);
    m->pos += step;
    return static_cast<int64_t>(step);
}

int opjMemSeek(int64_t pos, void* userData)
{
    auto* m = static_cast<MemStreamBuf*>(userData);
    if (!m || pos < 0 || static_cast<size_t>(pos) > m->size) return 0;
    m->pos = static_cast<size_t>(pos);
    return 1;
}

bool savePixelsToPngWIC(const std::wstring& outPath, uint32_t w, uint32_t h, bool hasAlpha, const std::vector<uint8_t>& bgraOrBgr)
{
    IWICImagingFactory* factory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) return false;

    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    bool ok = false;

    do
    {
        if (FAILED(factory->CreateStream(&stream))) break;
        if (FAILED(stream->InitializeFromFilename(outPath.c_str(), GENERIC_WRITE))) break;
        if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))) break;
        if (FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache))) break;
        if (FAILED(encoder->CreateNewFrame(&frame, nullptr))) break;
        if (FAILED(frame->Initialize(nullptr))) break;
        if (FAILED(frame->SetSize(w, h))) break;

        WICPixelFormatGUID fmt = hasAlpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
        if (FAILED(frame->SetPixelFormat(&fmt))) break;

        uint32_t stride = w * (hasAlpha ? 4u : 3u);
        if (FAILED(frame->WritePixels(h, stride, static_cast<UINT>(bgraOrBgr.size()),
                                      const_cast<BYTE*>(bgraOrBgr.data())))) break;
        if (FAILED(frame->Commit())) break;
        if (FAILED(encoder->Commit())) break;
        ok = true;
    } while (false);

    if (frame)   frame->Release();
    if (encoder) encoder->Release();
    if (stream)  stream->Release();
    factory->Release();
    return ok;
}

bool decodeJ2cToPngFile(const std::vector<uint8_t>& j2cBytes, const std::wstring& outPngPath)
{
    ensureOpenJpegLoaded();
    if (!g_opj.loaded || j2cBytes.size() < 12) return false;

    // Detect JP2 file wrapper (00 00 00 0C 6A 50 20 20) vs raw J2K codestream (FF 4F FF 51)
    int codecFormat = 0; // OPJ_CODEC_J2K = 0, OPJ_CODEC_JP2 = 2
    if (j2cBytes[0] == 0x00 && j2cBytes[1] == 0x00 && j2cBytes[2] == 0x00 && j2cBytes[3] == 0x0C &&
        j2cBytes[4] == 0x6A && j2cBytes[5] == 0x50)
    {
        codecFormat = 2; // OPJ_CODEC_JP2
    }

    void* codec = g_opj.create_decompress(codecFormat);
    if (!codec) return false;

    alignas(16) uint8_t dparams[16384]{};
    g_opj.set_default_decoder_parameters(dparams);
    if (!g_opj.setup_decoder(codec, dparams))
    {
        g_opj.destroy_codec(codec);
        return false;
    }

    MemStreamBuf mem{j2cBytes.data(), j2cBytes.size(), 0};
    void* stream = g_opj.stream_default_create(1 /*OPJ_TRUE input*/);
    if (!stream)
    {
        g_opj.destroy_codec(codec);
        return false;
    }
    g_opj.stream_set_read_function(stream, opjMemRead);
    g_opj.stream_set_skip_function(stream, opjMemSkip);
    g_opj.stream_set_seek_function(stream, opjMemSeek);
    g_opj.stream_set_user_data(stream, &mem, nullptr);
    g_opj.stream_set_user_data_length(stream, static_cast<uint64_t>(j2cBytes.size()));

    OpjImage25* img = nullptr;
    bool ok = false;
    if (g_opj.read_header(stream, codec, &img) && img && g_opj.decode(codec, stream, img))
    {
        uint32_t nc = img->numcomps;
        if (nc >= 1 && nc <= 4 && img->comps && img->comps[0].w > 0 && img->comps[0].h > 0 &&
            img->comps[0].w <= 8192 && img->comps[0].h <= 8192)
        {
            uint32_t w = img->comps[0].w;
            uint32_t h = img->comps[0].h;
            bool dimsMatch = true;
            for (uint32_t c = 0; c < nc; ++c)
            {
                if (!img->comps[c].data || img->comps[c].w != w || img->comps[c].h != h)
                {
                    dimsMatch = false;
                    break;
                }
            }
            if (dimsMatch)
            {
                auto toU8 = [](int32_t v, uint32_t prec, uint32_t sgnd) -> uint8_t {
                    if (sgnd) v += (1 << (prec > 0 ? (prec - 1) : 7));
                    if (prec > 8) v >>= (prec - 8);
                    else if (prec < 8 && prec > 0) v <<= (8 - prec);
                    if (v < 0) return 0;
                    if (v > 255) return 255;
                    return static_cast<uint8_t>(v);
                };

                bool hasAlpha = (nc == 2 || nc == 4);
                size_t pxCount = static_cast<size_t>(w) * static_cast<size_t>(h);
                std::vector<uint8_t> pixels(pxCount * (hasAlpha ? 4u : 3u));

                const auto& c0 = img->comps[0];
                if (nc == 1)
                {
                    for (size_t i = 0; i < pxCount; ++i)
                    {
                        uint8_t g = toU8(c0.data[i], c0.prec, c0.sgnd);
                        pixels[i * 3 + 0] = g;
                        pixels[i * 3 + 1] = g;
                        pixels[i * 3 + 2] = g;
                    }
                }
                else if (nc == 2)
                {
                    const auto& c1 = img->comps[1];
                    for (size_t i = 0; i < pxCount; ++i)
                    {
                        uint8_t g = toU8(c0.data[i], c0.prec, c0.sgnd);
                        uint8_t a = toU8(c1.data[i], c1.prec, c1.sgnd);
                        pixels[i * 4 + 0] = g;
                        pixels[i * 4 + 1] = g;
                        pixels[i * 4 + 2] = g;
                        pixels[i * 4 + 3] = a;
                    }
                }
                else if (nc == 3)
                {
                    const auto& c1 = img->comps[1];
                    const auto& c2 = img->comps[2];
                    for (size_t i = 0; i < pxCount; ++i)
                    {
                        pixels[i * 3 + 0] = toU8(c2.data[i], c2.prec, c2.sgnd); // B
                        pixels[i * 3 + 1] = toU8(c1.data[i], c1.prec, c1.sgnd); // G
                        pixels[i * 3 + 2] = toU8(c0.data[i], c0.prec, c0.sgnd); // R
                    }
                }
                else // nc == 4 (RGBA -> BGRA)
                {
                    const auto& c1 = img->comps[1];
                    const auto& c2 = img->comps[2];
                    const auto& c3 = img->comps[3];
                    for (size_t i = 0; i < pxCount; ++i)
                    {
                        pixels[i * 4 + 0] = toU8(c2.data[i], c2.prec, c2.sgnd); // B
                        pixels[i * 4 + 1] = toU8(c1.data[i], c1.prec, c1.sgnd); // G
                        pixels[i * 4 + 2] = toU8(c0.data[i], c0.prec, c0.sgnd); // R
                        pixels[i * 4 + 3] = toU8(c3.data[i], c3.prec, c3.sgnd); // A
                    }
                }

                ok = savePixelsToPngWIC(outPngPath, w, h, hasAlpha, pixels);
            }
        }
    }

    if (img) g_opj.image_destroy(img);
    g_opj.stream_destroy(stream);
    g_opj.destroy_codec(codec);
    return ok;
}

// -----------------------------------------------------------------------------
// WinHTTP GET helper (for ViewerAsset capability URLs)
// -----------------------------------------------------------------------------
bool httpGetBytes(HINTERNET hSession, const std::string& urlUtf8, std::vector<uint8_t>& outBytes, DWORD* outStatus = nullptr)
{
    outBytes.clear();
    if (outStatus) *outStatus = 0;

    std::wstring wUrl = utf8ToWide(urlUtf8);
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[1024]{};
    uc.lpszHostName     = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath      = path;
    uc.dwUrlPathLength  = 1023;
    if (!WinHttpCrackUrl(wUrl.c_str(), 0, 0, &uc)) return false;

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) return false;

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq)
    {
        WinHttpCloseHandle(hConnect);
        return false;
    }

    // 25-second timeout per asset
    WinHttpSetTimeouts(hReq, 10000, 10000, 15000, 25000);

    bool ok = false;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr))
    {
        DWORD statusCode = 0;
        DWORD scSize = sizeof(statusCode);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSize, WINHTTP_NO_HEADER_INDEX);
        if (outStatus) *outStatus = statusCode;

        if (statusCode == 200)
        {
            DWORD avail = 0;
            uint8_t chunk[16384];
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0)
            {
                DWORD toRead = std::min<DWORD>(avail, sizeof(chunk));
                DWORD got = 0;
                if (!WinHttpReadData(hReq, chunk, toRead, &got) || got == 0) break;
                outBytes.insert(outBytes.end(), chunk, chunk + got);
                if (outBytes.size() > 64 * 1024 * 1024) break; // Safety cap 64 MB
            }
            ok = !outBytes.empty();
        }
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    return ok;
}

// -----------------------------------------------------------------------------
// Asset Type Mapping
// -----------------------------------------------------------------------------
enum class FetchChannel : int
{
    HTTP_VIEWER_ASSET = 0, // Fast HTTPS via ViewerAsset capability
    SIM_INV_TRANSFER  = 1, // gAssetStorage->getInvItemAsset (Notecards & Scripts)
    UNEXPORTABLE_OBJ  = 2, // In-world rezzable Objects / Calling cards (recorded in manifest)
};

struct AssetExportSpec
{
    FetchChannel channel;
    const char*  capQueryType; // e.g. "texture", "sound", "animatn"
    const wchar_t* ext;        // e.g. L".png", L".ogg"
    const char*  typeLabel;
};

AssetExportSpec getAssetSpec(int32_t atype, bool decodeJ2cToPng)
{
    switch (atype)
    {
        case AT_TEXTURE:      return {FetchChannel::HTTP_VIEWER_ASSET, "texture",  decodeJ2cToPng ? L".png" : L".j2c", "Texture"};
        case AT_TEXTURE_TGA:  return {FetchChannel::HTTP_VIEWER_ASSET, "txtr_tga", L".tga",          "Texture TGA"};
        case AT_IMAGE_TGA:    return {FetchChannel::HTTP_VIEWER_ASSET, "img_tga",  L".tga",          "Image TGA"};
        case AT_IMAGE_JPEG:   return {FetchChannel::HTTP_VIEWER_ASSET, "img_jpeg", L".jpg",          "Image JPEG"};
        case AT_SOUND:        return {FetchChannel::HTTP_VIEWER_ASSET, "sound",    L".ogg",          "Sound"};
        case AT_SOUND_WAV:    return {FetchChannel::HTTP_VIEWER_ASSET, "snd_wav",  L".wav",          "Sound WAV"};
        case AT_ANIMATION:    return {FetchChannel::HTTP_VIEWER_ASSET, "animatn",  L".anim",         "Animation"};
        case AT_LANDMARK:     return {FetchChannel::HTTP_VIEWER_ASSET, "landmark", L".landmark.txt", "Landmark"};
        case AT_GESTURE:      return {FetchChannel::HTTP_VIEWER_ASSET, "gesture",  L".gesture.txt",  "Gesture"};
        case AT_CLOTHING:     return {FetchChannel::HTTP_VIEWER_ASSET, "clothing", L".clothing.txt", "Clothing"};
        case AT_BODYPART:     return {FetchChannel::HTTP_VIEWER_ASSET, "bodypart", L".bodypart.txt", "Body Part"};
        case AT_SETTINGS:     return {FetchChannel::HTTP_VIEWER_ASSET, "settings", L".xml",          "Settings"};
        case AT_MATERIAL:     return {FetchChannel::HTTP_VIEWER_ASSET, "material", L".gltf",         "Material"};
        case AT_MESH:         return {FetchChannel::HTTP_VIEWER_ASSET, "mesh",     L".slmesh",       "Mesh"};
        case AT_NOTECARD:     return {FetchChannel::SIM_INV_TRANSFER,  "notecard", L".txt",          "Notecard"};
        case AT_LSL_TEXT:
        case AT_SCRIPT:       return {FetchChannel::SIM_INV_TRANSFER,  "lsltext",  L".lsl",          "Script"};
        case AT_OBJECT:       return {FetchChannel::UNEXPORTABLE_OBJ,  "object",   L"",              "Object (in-world prim)"};
        case AT_CALLINGCARD:  return {FetchChannel::UNEXPORTABLE_OBJ,  "callcard", L"",              "Calling Card"};
        default:              return {FetchChannel::UNEXPORTABLE_OBJ,  "",         L"",              "Other"};
    }
}

// -----------------------------------------------------------------------------
// Export Job Data Structures & Cross-Thread State
// -----------------------------------------------------------------------------
struct ExportItemEntry
{
    ExpUUID      itemUuid;
    ExpUUID      assetUuid;
    ExpUUID      ownerUuid;
    int32_t      assetType = 0;
    bool         isFullPerm = false;
    std::string  name;
    std::wstring relDir;   // Relative subfolder path inside export destination
    std::wstring relFile;  // Computed unique relative file path (filled when export starts)
    std::string  status;   // Filled during export for manifest
};

struct ExportScanSnapshot
{
    ExpUUID                      rootFolderId;
    std::string                  rootFolderName;
    std::string                  viewerAssetUrl;
    int                          fetchingCount    = 0;
    int                          folderCount      = 0;
    int                          fullPermExport   = 0;
    int                          fullPermSim      = 0;
    int                          fullPermObjects  = 0;
    int                          skippedNotFull   = 0;
    std::vector<std::wstring>    relDirs;
    std::vector<ExportItemEntry> items;
};

constexpr UINT WM_EXP_MAIN_SCAN          = WM_APP + 301;
constexpr UINT WM_EXP_MAIN_SIM_STEP      = WM_APP + 302;

constexpr UINT WM_EXP_UI_OPEN_TARGET     = WM_APP + 401;
constexpr UINT WM_EXP_UI_SCAN_READY      = WM_APP + 402;
constexpr UINT WM_EXP_UI_PROGRESS        = WM_APP + 403;
constexpr UINT WM_EXP_UI_DONE            = WM_APP + 404;

std::mutex         g_expMutex;
ExpUUID            g_targetFolderId;
ExportScanSnapshot g_latestScan;
std::wstring       g_progText;
int                g_progDone   = 0;
int                g_progTotal  = 0;
std::atomic<bool>  g_cancelReq{false};
std::atomic<bool>  g_exporting{false};
std::atomic<bool>  g_shuttingDown{false};
std::atomic<HWND>  g_mainPumpHwnd{nullptr};
std::atomic<HWND>  g_uiHwnd{nullptr};
std::once_flag     g_uiThreadOnce;

// Sim transfer queue for Notecards & Scripts (run on Main Thread)
struct SimTransferJob
{
    ExportItemEntry item;
    std::wstring    fullOutPath;
    bool            skipIfExists = true;
};

struct SimInFlight
{
    SimTransferJob job;
    uint64_t       startMs = 0;
    bool           done    = false;
    int32_t        result  = -1;
};

std::vector<SimTransferJob> g_simQueue;
size_t                      g_simNextIdx   = 0;
int                         g_simInFlight  = 0;
int                         g_simSucceeded = 0;
int                         g_simSkipped   = 0;
int                         g_simFailed    = 0;
std::atomic<bool>           g_simFinished{true};

// -----------------------------------------------------------------------------
// Main-Thread Inventory Scanner & ViewerAsset URL Resolver
// -----------------------------------------------------------------------------
bool copyViewerAssetUrlSEH(char* outBuf, size_t cap)
{
    __try
    {
        if (!outBuf || cap == 0) return false;
        outBuf[0] = '\0';
        const MsvcStdString* s = nullptr;
        if (g_ppAssetStorage && *g_ppAssetStorage)
        {
            // LLViewerAssetStorage::mViewerAssetUrl at +0x108 in 1.7.0.34 (shifted from +0xD0 by mDeferredReads/mRequestGeneration)
            s = reinterpret_cast<const MsvcStdString*>(
                static_cast<const uint8_t*>(*g_ppAssetStorage) + 0x108);
            if (s->size == 0 || s->size >= cap) s = nullptr;
        }
        if (!s && g_pAgent && g_fnAgentGetRegion)
        {
            void* region = g_fnAgentGetRegion(g_pAgent);
            if (region)
            {
                s = reinterpret_cast<const MsvcStdString*>(
                    static_cast<const uint8_t*>(region) + 0x210);
                if (s->size == 0 || s->size >= cap) s = nullptr;
            }
        }
        if (s && s->data())
        {
            std::memcpy(outBuf, s->data(), s->size);
            outBuf[s->size] = '\0';
            return true;
        }
        return false;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

std::string getViewerAssetUrlOnMainThread()
{
    char buf[1024]{};
    if (copyViewerAssetUrlSEH(buf, sizeof(buf)))
        return std::string(buf);
    return {};
}

bool checkItemFullPermSEH(const void* item)
{
    __try
    {
        if (!item || !g_fnCheckPermissionsSet) return false;
        if (g_fnCheckPermissionsSet(item, PERM_ITEM_UNRESTRICTED))
            return true;

        // Official Second Life Library items are owned by Governor Linden (not gAgentID),
        // so LLViewerInventoryItem::checkPermissionsSet() evaluates mMaskEveryone — which
        // deliberately clears PERM_MODIFY (0x4000) so the shared Library cannot be edited
        // in-place (e.g. everyone_mask = 0x7fffbfff / 0x8a000 / 0xa000), while next_owner_mask
        // grants full Copy+Modify+Transfer (0xE000) to anyone copying it.
        // Allow non-agent-owned Library items strictly when everyone_mask has PERM_COPY (0x8000)
        // AND base_mask, owner_mask, and next_owner_mask ALL have PERM_ITEM_UNRESTRICTED (0xE000).
        void** vt = *reinterpret_cast<void** const*>(item);
        using FnGetPerms = const uint8_t*(__fastcall*)(const void*);
        const uint8_t* perms = reinterpret_cast<FnGetPerms>(vt[0x88 / 8])(item);
        if (!perms) return false;

        const ExpUUID* owner = reinterpret_cast<const ExpUUID*>(perms + 0x10);
        if (g_pAgentID && *owner == *g_pAgentID)
            return false; // Agent-owned item already failed checkPermissionsSet

        constexpr uint32_t PERM_COPY = 0x00008000u;
        uint32_t baseMask      = *reinterpret_cast<const uint32_t*>(perms + 0x40);
        uint32_t ownerMask     = *reinterpret_cast<const uint32_t*>(perms + 0x44);
        uint32_t everyoneMask  = *reinterpret_cast<const uint32_t*>(perms + 0x48);
        uint32_t nextOwnerMask = *reinterpret_cast<const uint32_t*>(perms + 0x50);

        return ((everyoneMask  & PERM_COPY) == PERM_COPY) &&
               ((baseMask      & PERM_ITEM_UNRESTRICTED) == PERM_ITEM_UNRESTRICTED) &&
               ((ownerMask     & PERM_ITEM_UNRESTRICTED) == PERM_ITEM_UNRESTRICTED) &&
               ((nextOwnerMask & PERM_ITEM_UNRESTRICTED) == PERM_ITEM_UNRESTRICTED);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

void readItemFieldsSEH(const void* item, ExpUUID& outAssetId, ExpUUID& outOwnerId)
{
    __try
    {
        if (const ExpUUID* a = itemGetAssetUUID(item)) outAssetId = *a;
        if (const ExpUUID* o = itemGetOwnerUUID(item)) outOwnerId = *o;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

void scanSubtreeDFSOnMainThread(
    const ExpUUID& catUuid,
    const std::wstring& relDir,
    int depth,
    ExportScanSnapshot& out,
    std::unordered_set<ExpUUID, ExpUUIDHash>& visited)
{
    if (depth > 48 || visited.count(catUuid)) return;
    visited.insert(catUuid);

    void* cat = g_fnGetCategory(g_pInventory, &catUuid);
    if (!cat) return;

    int32_t ft = catPreferredType(cat);
    if (depth > 0 && (ft == FT_TRASH || ft == FT_CURRENT_OUTFIT ||
                      ft == FT_MARKETPLACE_LISTINGS || ft == FT_MARKETPLACE_STOCK || ft == FT_MARKETPLACE_VERSION))
    {
        return;
    }

    if (g_fnFetchDescendentsOf && g_fnFetchDescendentsOf(g_pInventory, &catUuid))
    {
        ++out.fetchingCount;
    }

    ++out.folderCount;
    if (!relDir.empty())
        out.relDirs.push_back(relDir);

    MsvcPtrVector* catVec  = nullptr;
    MsvcPtrVector* itemVec = nullptr;
    g_fnGetDirectDescendentsOf(g_pInventory, &catUuid, &catVec, &itemVec);

    if (itemVec && itemVec->first && itemVec->last >= itemVec->first)
    {
        size_t n = static_cast<size_t>(itemVec->last - itemVec->first);
        if (n < 100000)
        {
            for (size_t i = 0; i < n; ++i)
            {
                void* itm = itemVec->first[i];
                if (!itm) continue;
                int32_t at = objRawAssetType(itm);
                if (at == AT_LINK || at == AT_LINK_FOLDER) continue;

                ExportItemEntry e;
                e.itemUuid   = objUUID(itm);
                e.assetType  = at;
                e.name       = objName(itm);
                e.relDir     = relDir;
                e.isFullPerm = checkItemFullPermSEH(itm);
                readItemFieldsSEH(itm, e.assetUuid, e.ownerUuid);

                if (!e.isFullPerm)
                {
                    ++out.skippedNotFull;
                }
                else
                {
                    auto spec = getAssetSpec(at, true);
                    if (spec.channel == FetchChannel::HTTP_VIEWER_ASSET) ++out.fullPermExport;
                    else if (spec.channel == FetchChannel::SIM_INV_TRANSFER) ++out.fullPermSim;
                    else ++out.fullPermObjects;
                }
                out.items.push_back(std::move(e));
            }
        }
    }

    if (catVec && catVec->first && catVec->last >= catVec->first)
    {
        size_t n = static_cast<size_t>(catVec->last - catVec->first);
        if (n < 50000)
        {
            // Deduplicate sibling folder names safely
            std::unordered_map<std::wstring, int> usedSubNames;
            for (size_t i = 0; i < n; ++i)
            {
                void* child = catVec->first[i];
                if (!child) continue;
                std::wstring safe = sanitizeWinName(objName(child), L"Folder");
                std::wstring low = safe;
                for (wchar_t& c : low) c = static_cast<wchar_t>(towlower(c));
                int cnt = ++usedSubNames[low];
                if (cnt > 1) safe += L" (" + std::to_wstring(cnt) + L")";

                std::wstring childRel = relDir.empty() ? safe : (relDir + L"\\" + safe);
                scanSubtreeDFSOnMainThread(objUUID(child), childRel, depth + 1, out, visited);
            }
        }
    }
}

bool buildScanSnapshotOnMainThread(const ExpUUID& folderId, ExportScanSnapshot& out)
{
    if (!g_pInventory || !g_fnGetCategory || folderId.isNull()) return false;
    void* cat = g_fnGetCategory(g_pInventory, &folderId);
    if (!cat) return false;

    out = ExportScanSnapshot{};
    out.rootFolderId   = folderId;
    out.rootFolderName = objName(cat);
    if (out.rootFolderName.empty()) out.rootFolderName = "Folder";
    out.viewerAssetUrl = getViewerAssetUrlOnMainThread();

    std::unordered_set<ExpUUID, ExpUUIDHash> visited;
    scanSubtreeDFSOnMainThread(folderId, L"", 0, out, visited);
    return true;
}

// -----------------------------------------------------------------------------
// Main-Thread Sim Asset Transfer (for Notecards & LSL Scripts)
// -----------------------------------------------------------------------------
bool readAssetFromLLFileSystemSEH(const ExpUUID& assetId, int32_t atype, std::vector<uint8_t>& outBytes)
{
    __try
    {
        if (!g_fnFsCtor || !g_fnFsGetSize || !g_fnFsRead || !g_fnFsDtor) return false;
        alignas(16) uint8_t fsObj[0x100]{};
        g_fnFsCtor(fsObj, &assetId, atype, g_fsReadMode);
        int32_t sz = g_fnFsGetSize(fsObj);
        bool ok = false;
        if (sz > 0 && sz < 16 * 1024 * 1024)
        {
            outBytes.resize(static_cast<size_t>(sz));
            ok = g_fnFsRead(fsObj, outBytes.data(), sz);
            if (!ok) outBytes.clear();
        }
        g_fnFsDtor(fsObj);
        return ok;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        outBytes.clear();
        return false;
    }
}

bool writeBytesToFile(const std::wstring& path, const std::vector<uint8_t>& bytes)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    if (!bytes.empty())
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

void onSimAssetCallback(const ExpUUID& assetId, int32_t atype, void* userData, int32_t status, int32_t /*extStatus*/)
{
    auto* fl = static_cast<SimInFlight*>(userData);
    if (!fl) return;

    if (status == 0 && !g_cancelReq.load())
    {
        std::vector<uint8_t> bytes;
        if (readAssetFromLLFileSystemSEH(assetId, atype, bytes) && writeBytesToFile(fl->job.fullOutPath, bytes))
        {
            ++g_simSucceeded;
        }
        else
        {
            ++g_simFailed;
        }
    }
    else
    {
        ++g_simFailed;
    }

    if (g_simInFlight > 0) --g_simInFlight;
    delete fl;
}

void pumpSimTransfersOnMainThread(HWND mainHwnd)
{
    if (g_simFinished.load()) return;

    if (g_cancelReq.load())
    {
        if (g_simInFlight <= 0)
        {
            KillTimer(mainHwnd, 3);
            g_simQueue.clear();
            g_simNextIdx = 0;
            g_simFinished.store(true);
        }
        else
        {
            SetTimer(mainHwnd, 3, 100, nullptr);
        }
        return;
    }

    void* assetStorage = (g_ppAssetStorage && *g_ppAssetStorage) ? *g_ppAssetStorage : nullptr;
    if (!assetStorage || !g_fnGetInvItemAsset || !g_assetCbVtable || !g_pAgentID || !g_pSessionID)
    {
        g_simFailed += static_cast<int>(g_simQueue.size() - g_simNextIdx);
        g_simNextIdx = g_simQueue.size();
        KillTimer(mainHwnd, 3);
        g_simFinished.store(true);
        return;
    }

    constexpr int kMaxInFlight = 4;
    while (g_simInFlight < kMaxInFlight && g_simNextIdx < g_simQueue.size())
    {
        SimTransferJob job = std::move(g_simQueue[g_simNextIdx++]);

        if (job.skipIfExists && fs::exists(job.fullOutPath))
        {
            ++g_simSkipped;
            continue;
        }

        auto* fl = new SimInFlight{};
        fl->job     = std::move(job);
        fl->startMs = GetTickCount64();
        ++g_simInFlight;

        LLHostBin emptyHost{};
        ExpUUID nullTask{};
        MsvcStdFunctionAssetCb cb{};
        cb.vtable  = g_assetCbVtable;
        cb.fnPtr   = reinterpret_cast<void*>(&onSimAssetCallback);
        cb.implPtr = &cb.vtable;

        g_fnGetInvItemAsset(
            assetStorage,
            &emptyHost,
            g_pAgentID,
            g_pSessionID,
            &fl->job.item.ownerUuid,
            &nullTask,
            &fl->job.item.itemUuid,
            &fl->job.item.assetUuid,
            fl->job.item.assetType,
            &cb,
            fl,
            true);
    }

    if (g_simNextIdx >= g_simQueue.size() && g_simInFlight <= 0)
    {
        KillTimer(mainHwnd, 3);
        g_simQueue.clear();
        g_simNextIdx = 0;
        g_simFinished.store(true);
    }
    else
    {
        SetTimer(mainHwnd, 3, 100, nullptr);
    }
}

LRESULT CALLBACK ExpMainPumpWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
        case WM_EXP_MAIN_SCAN:
        {
            ExpUUID target;
            {
                std::lock_guard<std::mutex> lk(g_expMutex);
                target = g_targetFolderId;
            }
            ExportScanSnapshot snap;
            if (buildScanSnapshotOnMainThread(target, snap))
            {
                std::lock_guard<std::mutex> lk(g_expMutex);
                g_latestScan = std::move(snap);
            }
            if (HWND ui = g_uiHwnd.load())
                PostMessageW(ui, WM_EXP_UI_SCAN_READY, 0, 0);
            return 0;
        }
        case WM_EXP_MAIN_SIM_STEP:
            pumpSimTransfersOnMainThread(hwnd);
            return 0;

        case WM_TIMER:
            if (wParam == 3) pumpSimTransfersOnMainThread(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ensureMainPump()
{
    if (g_mainPumpHwnd.load()) return;
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = ExpMainPumpWndProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SlipstreamFolderExpMainPump";
    RegisterClassExW(&wc);
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    g_mainPumpHwnd.store(h);
}

// -----------------------------------------------------------------------------
// Background Export Worker (HTTP Multi-Threaded + Main-Thread Sim Transfers)
// -----------------------------------------------------------------------------
struct ExportOptions
{
    std::wstring outRootDir;
    bool         decodePng        = true;
    bool         includeSimAssets = true;
    bool         skipExisting     = true;
    bool         writeManifest    = true;
};

void postUiProgress(const std::wstring& txt, int done, int total)
{
    {
        std::lock_guard<std::mutex> lk(g_expMutex);
        g_progText  = txt;
        g_progDone  = done;
        g_progTotal = total;
    }
    if (HWND ui = g_uiHwnd.load())
        PostMessageW(ui, WM_EXP_UI_PROGRESS, 0, 0);
}

void runExportWorker(ExportScanSnapshot snap, ExportOptions opts)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    std::error_code ec;
    fs::create_directories(opts.outRootDir, ec);
    for (const auto& rd : snap.relDirs)
    {
        fs::create_directories(fs::path(opts.outRootDir) / rd, ec);
    }

    // Assign collision-free relative filenames and partition HTTP vs Sim-Transfer vs Skipped
    std::unordered_map<std::wstring, int> usedPaths;
    std::vector<size_t> httpIndices;
    std::vector<SimTransferJob> simJobs;

    int nonFullPermSkipped = 0;
    int objectSkipped      = 0;

    for (size_t i = 0; i < snap.items.size(); ++i)
    {
        auto& itm = snap.items[i];
        if (!itm.isFullPerm)
        {
            itm.status = "skipped_not_full_perm";
            ++nonFullPermSkipped;
            continue;
        }

        auto spec = getAssetSpec(itm.assetType, opts.decodePng);
        if (spec.channel == FetchChannel::UNEXPORTABLE_OBJ)
        {
            itm.status = "unexportable_inworld_object";
            ++objectSkipped;
            continue;
        }
        if (spec.channel == FetchChannel::SIM_INV_TRANSFER && !opts.includeSimAssets)
        {
            itm.status = "skipped_by_option";
            continue;
        }

        std::wstring base = sanitizeWinName(itm.name, L"Asset");
        std::wstring ext  = spec.ext;
        std::wstring dirPrefix = itm.relDir.empty() ? L"" : (itm.relDir + L"\\");

        std::wstring keyLow = dirPrefix + base + ext;
        for (wchar_t& c : keyLow) c = static_cast<wchar_t>(towlower(c));
        int cnt = ++usedPaths[keyLow];
        std::wstring finalName = (cnt > 1) ? (base + L" (" + std::to_wstring(cnt) + L")" + ext) : (base + ext);
        itm.relFile = dirPrefix + finalName;

        if (spec.channel == FetchChannel::HTTP_VIEWER_ASSET)
        {
            httpIndices.push_back(i);
        }
        else if (spec.channel == FetchChannel::SIM_INV_TRANSFER)
        {
            SimTransferJob sj;
            sj.item         = itm;
            sj.fullOutPath  = (fs::path(opts.outRootDir) / itm.relFile).wstring();
            sj.skipIfExists = opts.skipExisting;
            simJobs.push_back(std::move(sj));
        }
    }

    const int totalWork = static_cast<int>(httpIndices.size() + simJobs.size());
    std::atomic<int> doneCount{0};
    std::atomic<int> httpOk{0};
    std::atomic<int> httpSkipped{0};
    std::atomic<int> httpFailed{0};
    std::atomic<size_t> nextHttp{0};

    // 1. Download HTTP ViewerAsset items using 4 worker threads
    if (!httpIndices.empty() && !snap.viewerAssetUrl.empty())
    {
        HINTERNET hSession = WinHttpOpen(L"SlipstreamFolderExporter/1.0",
                                         WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (hSession)
        {
            constexpr int kThreads = 4;
            std::vector<std::thread> workers;
            workers.reserve(kThreads);

            for (int t = 0; t < kThreads; ++t)
            {
                workers.emplace_back([&]() {
                    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    std::vector<uint8_t> rawBytes;

                    while (!g_cancelReq.load() && !g_shuttingDown.load())
                    {
                        size_t slot = nextHttp.fetch_add(1);
                        if (slot >= httpIndices.size()) break;

                        auto& itm = snap.items[httpIndices[slot]];
                        auto spec = getAssetSpec(itm.assetType, opts.decodePng);
                        fs::path fullPath = fs::path(opts.outRootDir) / itm.relFile;

                        if (opts.skipExisting && fs::exists(fullPath))
                        {
                            itm.status = "skipped_exists";
                            ++httpSkipped;
                            int d = ++doneCount;
                            if ((d % 5) == 0 || d == totalWork)
                            {
                                wchar_t buf[256];
                                std::swprintf(buf, 256, L"Exporting... (%d / %d)  %ls", d, totalWork, fullPath.filename().c_str());
                                postUiProgress(buf, d, totalWork);
                            }
                            continue;
                        }

                        if (itm.assetUuid.isNull())
                        {
                            itm.status = "failed_null_asset_uuid";
                            ++httpFailed;
                            ++doneCount;
                            continue;
                        }

                        std::string url = snap.viewerAssetUrl + "/?" + spec.capQueryType + "_id=" + itm.assetUuid.toString();
                        bool fetched = false;
                        DWORD httpCode = 0;
                        for (int attempt = 0; attempt < 3 && !g_cancelReq.load(); ++attempt)
                        {
                            if (httpGetBytes(hSession, url, rawBytes, &httpCode))
                            {
                                fetched = true;
                                break;
                            }
                            if (httpCode == 404 || httpCode == 403 || httpCode == 400) break;
                            Sleep(250 * (attempt + 1));
                        }

                        if (fetched)
                        {
                            bool saved = false;
                            if (itm.assetType == AT_TEXTURE && opts.decodePng)
                            {
                                saved = decodeJ2cToPngFile(rawBytes, fullPath.wstring());
                                if (!saved)
                                {
                                    // Fallback to raw .j2c if decoder rejected an exotic codestream
                                    fs::path fb = fullPath;
                                    fb.replace_extension(L".j2c");
                                    saved = writeBytesToFile(fb.wstring(), rawBytes);
                                    if (saved) itm.status = "exported_j2c_fallback";
                                }
                                else
                                {
                                    itm.status = "exported_png";
                                }
                            }
                            else
                            {
                                saved = writeBytesToFile(fullPath.wstring(), rawBytes);
                                if (saved) itm.status = "exported";
                            }

                            if (saved) ++httpOk;
                            else
                            {
                                itm.status = "failed_write";
                                ++httpFailed;
                            }
                        }
                        else
                        {
                            itm.status = "failed_http_" + std::to_string(httpCode);
                            ++httpFailed;
                        }

                        int d = ++doneCount;
                        if ((d % 4) == 0 || d == totalWork)
                        {
                            wchar_t buf[256];
                            std::swprintf(buf, 256, L"Exporting... (%d / %d)  %ls", d, totalWork, fullPath.filename().c_str());
                            postUiProgress(buf, d, totalWork);
                        }
                    }

                    CoUninitialize();
                });
            }

            for (auto& w : workers) w.join();
            WinHttpCloseHandle(hSession);
        }
        else
        {
            httpFailed.store(static_cast<int>(httpIndices.size()));
        }
    }
    else if (!httpIndices.empty())
    {
        httpFailed.store(static_cast<int>(httpIndices.size()));
    }

    // 2. Run Sim-Transfer items (Notecards & Scripts) via Main Thread pump
    if (!simJobs.empty() && !g_cancelReq.load() && !g_shuttingDown.load())
    {
        g_simQueue     = std::move(simJobs);
        g_simNextIdx   = 0;
        g_simInFlight  = 0;
        g_simSucceeded = 0;
        g_simSkipped   = 0;
        g_simFailed    = 0;
        g_simFinished.store(false);

        if (HWND mp = g_mainPumpHwnd.load())
            PostMessageW(mp, WM_EXP_MAIN_SIM_STEP, 0, 0);

        uint64_t lastProgressTick = GetTickCount64();
        while (!g_simFinished.load() && !g_shuttingDown.load())
        {
            Sleep(120);
            int curDone = doneCount.load() + g_simSucceeded + g_simSkipped + g_simFailed;
            if (GetTickCount64() - lastProgressTick >= 200)
            {
                lastProgressTick = GetTickCount64();
                wchar_t buf[256];
                std::swprintf(buf, 256, L"Exporting scripts & notecards... (%d / %d)", curDone, totalWork);
                postUiProgress(buf, curDone, totalWork);
            }
        }
    }

    // 3. Write export_manifest.csv if enabled
    if (opts.writeManifest)
    {
        fs::path mpath = fs::path(opts.outRootDir) / L"export_manifest.csv";
        std::ofstream mf(mpath, std::ios::binary | std::ios::trunc);
        if (mf.is_open())
        {
            mf << "Name,Type,FullPerm,ItemUUID,AssetUUID,RelativePath,Status\r\n";
            auto csvEsc = [](const std::string& s) -> std::string {
                std::string o = "\"";
                for (char c : s)
                {
                    if (c == '"') o += "\"\"";
                    else if (c != '\r' && c != '\n') o.push_back(c);
                }
                o += "\"";
                return o;
            };
            for (const auto& itm : snap.items)
            {
                auto spec = getAssetSpec(itm.assetType, opts.decodePng);
                mf << csvEsc(itm.name) << ","
                   << csvEsc(spec.typeLabel) << ","
                   << (itm.isFullPerm ? "YES" : "NO") << ","
                   << itm.itemUuid.toString() << ","
                   << itm.assetUuid.toString() << ","
                   << csvEsc(wideToUtf8(itm.relFile)) << ","
                   << csvEsc(itm.status.empty() ? "sim_transfer" : itm.status) << "\r\n";
            }
        }
    }

    int totExported = httpOk.load() + g_simSucceeded;
    int totSkipped  = httpSkipped.load() + g_simSkipped;
    int totFailed   = httpFailed.load() + g_simFailed;

    wchar_t summary[320];
    if (g_cancelReq.load())
    {
        std::swprintf(summary, 320, L"Cancelled — exported %d file(s), %d skipped, %d failed.",
                      totExported, totSkipped, totFailed);
    }
    else
    {
        std::swprintf(summary, 320,
                      L"Done! Exported %d file(s) (%d existing skipped, %d failed, %d non-full-perm skipped, %d in-world objects logged).",
                      totExported, totSkipped, totFailed, nonFullPermSkipped, objectSkipped);
    }

    {
        std::lock_guard<std::mutex> lk(g_expMutex);
        g_progText  = summary;
        g_progDone  = totalWork;
        g_progTotal = totalWork;
    }

    g_exporting.store(false);
    if (HWND ui = g_uiHwnd.load())
        PostMessageW(ui, WM_EXP_UI_DONE, 0, 0);

    CoUninitialize();
}

// -----------------------------------------------------------------------------
// Dark-Themed Win32 UI Dialog
// -----------------------------------------------------------------------------
enum ExpCtrlId : int
{
    IDC_EXP_EDIT_DIR   = 2001,
    IDC_EXP_BTN_BROWSE = 2002,
    IDC_EXP_CHK_PNG    = 2003,
    IDC_EXP_CHK_SIM    = 2004,
    IDC_EXP_CHK_SKIP   = 2005,
    IDC_EXP_CHK_CSV    = 2006,
    IDC_EXP_BTN_RESCAN = 2007,
    IDC_EXP_BTN_OPEN   = 2008,
    IDC_EXP_BTN_START  = 2009,
    IDC_EXP_BTN_CLOSE  = 2010,
};

constexpr UINT_PTR TIMER_EXP_FETCH_POLL = 20;

struct ExporterUI
{
    HWND   hWnd        = nullptr;
    HWND   hLblTitle   = nullptr;
    HWND   hLblSummary = nullptr;
    HWND   hLblDir     = nullptr;
    HWND   hEditDir    = nullptr;
    HWND   hBtnBrowse  = nullptr;
    HWND   hChkPng     = nullptr;
    HWND   hChkSim     = nullptr;
    HWND   hChkSkip    = nullptr;
    HWND   hChkCsv     = nullptr;
    HWND   hProgBar    = nullptr;
    HWND   hLblStatus  = nullptr;
    HWND   hBtnRescan  = nullptr;
    HWND   hBtnOpen    = nullptr;
    HWND   hBtnStart   = nullptr;
    HWND   hBtnClose   = nullptr;

    HFONT  hFontReg    = nullptr;
    HFONT  hFontBold   = nullptr;
    HBRUSH hBrBg       = nullptr;
    HBRUSH hBrPanel    = nullptr;
    HBRUSH hBrBanner   = nullptr;

    ExportScanSnapshot snap;
};

ExporterUI* g_expUi = nullptr;

std::wstring defaultExportPath(const std::string& folderName)
{
    wchar_t docs[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_MYDOCUMENTS, nullptr, 0, docs)))
    {
        return std::wstring(docs) + L"\\SL_Exports\\" + sanitizeWinName(folderName, L"SL_Library");
    }
    return L"C:\\SL_Exports\\" + sanitizeWinName(folderName, L"SL_Library");
}

bool pickFolderDialog(HWND owner, std::wstring& inOutPath)
{
    IFileOpenDialog* dlg = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg));
    if (FAILED(hr) || !dlg) return false;

    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(L"Choose Export Destination Folder");

    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner)))
    {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item)
        {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p)
            {
                inOutPath = p;
                CoTaskMemFree(p);
                ok = true;
            }
            item->Release();
        }
    }
    dlg->Release();
    return ok;
}

void updateScanUi(ExporterUI* ui, bool updateDefaultDir)
{
    if (!ui) return;

    std::wstring title = L"Source Folder:  \xD83D\xDCC1 " + utf8ToWide(ui->snap.rootFolderName);
    SetWindowTextW(ui->hLblTitle, title.c_str());

    if (updateDefaultDir)
    {
        std::wstring defDir = defaultExportPath(ui->snap.rootFolderName);
        SetWindowTextW(ui->hEditDir, defDir.c_str());
    }

    int exportableTotal = ui->snap.fullPermExport + ui->snap.fullPermSim;
    wchar_t sum[512];
    std::swprintf(sum, 512,
                  L"Folders: %d   |   Full-Perm Exportable: %d (%d textures/sounds/anims/etc., %d scripts/notecards)\r\n"
                  L"Non-Full-Perm Skipped: %d   |   In-World Objects (manifest only): %d%ls",
                  ui->snap.folderCount,
                  exportableTotal,
                  ui->snap.fullPermExport,
                  ui->snap.fullPermSim,
                  ui->snap.skippedNotFull,
                  ui->snap.fullPermObjects,
                  ui->snap.fetchingCount > 0 ? L"   [Fetching more subfolders from SL...]" : L"");
    SetWindowTextW(ui->hLblSummary, sum);

    if (!g_exporting.load())
    {
        if (ui->snap.fetchingCount > 0)
        {
            wchar_t st[160];
            std::swprintf(st, 160, L"Fetching %d subfolder(s) from Second Life... wait a moment for complete count.", ui->snap.fetchingCount);
            SetWindowTextW(ui->hLblStatus, st);
            SetTimer(ui->hWnd, TIMER_EXP_FETCH_POLL, 1200, nullptr);
        }
        else
        {
            KillTimer(ui->hWnd, TIMER_EXP_FETCH_POLL);
            if (ui->snap.viewerAssetUrl.empty())
                SetWindowTextW(ui->hLblStatus, L"Warning: ViewerAsset URL unavailable (wait until region finishes loading, then click Rescan).");
            else
                SetWindowTextW(ui->hLblStatus, L"Ready to export full-perm assets with full folder hierarchy.");
        }

        wchar_t btnTxt[64];
        std::swprintf(btnTxt, 64, exportableTotal > 0 ? L"Export (%d)" : L"Export", exportableTotal);
        SetWindowTextW(ui->hBtnStart, btnTxt);
        EnableWindow(ui->hBtnStart, (exportableTotal > 0 && !ui->snap.viewerAssetUrl.empty()) ? TRUE : FALSE);
        InvalidateRect(ui->hBtnStart, nullptr, TRUE);
    }
}

LRESULT CALLBACK ExporterWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    ExporterUI* ui = g_expUi;

    switch (msg)
    {
        case WM_CREATE:
        {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));

            ui->hFontReg  = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            ui->hFontBold = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            ui->hBrBg     = CreateSolidBrush(RGB(30, 31, 36));
            ui->hBrPanel  = CreateSolidBrush(RGB(42, 45, 54));
            ui->hBrBanner = CreateSolidBrush(RGB(37, 40, 49));

            HINSTANCE hInst = GetModuleHandleW(nullptr);
            auto mk = [&](DWORD ex, const wchar_t* cls, const wchar_t* txt, DWORD style, int id, int x, int y, int w, int h) -> HWND {
                HWND c = CreateWindowExW(ex, cls, txt, style | WS_CHILD | WS_VISIBLE,
                                         x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);
                return c;
            };

            ui->hLblTitle = mk(0, L"STATIC", L"Source Folder: ...", SS_LEFTNOWORDWRAP | SS_PATHELLIPSIS, 0, 14, 12, 610, 24);
            SendMessageW(ui->hLblTitle, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontBold), TRUE);

            ui->hLblSummary = mk(0, L"STATIC", L"Scanning folder...", SS_LEFT, 0, 14, 42, 610, 38);

            ui->hLblDir    = mk(0, L"STATIC", L"Export To:", SS_LEFT, 0, 14, 92, 74, 22);
            ui->hEditDir   = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_EXP_EDIT_DIR, 90, 89, 444, 26);
            ui->hBtnBrowse = mk(0, L"BUTTON", L"Browse...", BS_OWNERDRAW | WS_TABSTOP, IDC_EXP_BTN_BROWSE, 542, 89, 82, 26);

            ui->hChkPng  = mk(0, L"BUTTON", L"Decode SL textures (.j2c) to lossless PNG", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_EXP_CHK_PNG, 14, 126, 300, 22);
            ui->hChkSim  = mk(0, L"BUTTON", L"Include Scripts (.lsl) && Notecards (.txt)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_EXP_CHK_SIM, 326, 126, 298, 22);
            ui->hChkSkip = mk(0, L"BUTTON", L"Skip files already exported on disk (resume)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_EXP_CHK_SKIP, 14, 152, 300, 22);
            ui->hChkCsv  = mk(0, L"BUTTON", L"Write export_manifest.csv", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_EXP_CHK_CSV, 326, 152, 298, 22);

            for (HWND chk : {ui->hChkPng, ui->hChkSim, ui->hChkSkip, ui->hChkCsv})
            {
                SetWindowTheme(chk, L"", L"");
                SendMessageW(chk, BM_SETCHECK, BST_CHECKED, 0);
            }

            ui->hProgBar   = mk(0, PROGRESS_CLASSW, L"", PBS_SMOOTH, 0, 14, 188, 610, 20);
            ui->hLblStatus = mk(0, L"STATIC", L"Scanning...", SS_LEFTNOWORDWRAP | SS_ENDELLIPSIS, 0, 14, 214, 610, 22);

            ui->hBtnRescan = mk(0, L"BUTTON", L"Rescan",      BS_OWNERDRAW | WS_TABSTOP, IDC_EXP_BTN_RESCAN, 14,  248, 86,  32);
            ui->hBtnOpen   = mk(0, L"BUTTON", L"Open Folder", BS_OWNERDRAW | WS_TABSTOP, IDC_EXP_BTN_OPEN,   108, 248, 110, 32);
            ui->hBtnStart  = mk(0, L"BUTTON", L"Export",      BS_OWNERDRAW | WS_TABSTOP, IDC_EXP_BTN_START,  390, 248, 140, 32);
            ui->hBtnClose  = mk(0, L"BUTTON", L"Close",       BS_OWNERDRAW | WS_TABSTOP, IDC_EXP_BTN_CLOSE,  538, 248, 86,  32);
            EnableWindow(ui->hBtnStart, FALSE);
            return 0;
        }

        case WM_ERASEBKGND:
        {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, ui->hBrBg);
            return 1;
        }

        case WM_CTLCOLORSTATIC:
        {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctl = reinterpret_cast<HWND>(lParam);
            SetBkMode(hdc, OPAQUE);
            if (ctl == ui->hLblTitle)
            {
                SetTextColor(hdc, RGB(130, 195, 255));
                SetBkColor(hdc, RGB(37, 40, 49));
                return reinterpret_cast<LRESULT>(ui->hBrBanner);
            }
            SetTextColor(hdc, RGB(230, 233, 240));
            SetBkColor(hdc, RGB(30, 31, 36));
            return reinterpret_cast<LRESULT>(ui->hBrBg);
        }

        case WM_CTLCOLOREDIT:
        {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(240, 242, 246));
            SetBkColor(hdc, RGB(42, 45, 54));
            return reinterpret_cast<LRESULT>(ui->hBrPanel);
        }

        case WM_DRAWITEM:
        {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (dis->CtlType != ODT_BUTTON) break;

            bool isAccent = (dis->CtlID == IDC_EXP_BTN_START);
            bool disabled = (dis->itemState & ODS_DISABLED) != 0;
            bool pressed  = (dis->itemState & ODS_SELECTED) != 0;

            COLORREF bg = isAccent
                ? (disabled ? RGB(52, 62, 78) : (pressed ? RGB(36, 108, 185) : RGB(48, 130, 218)))
                : (disabled ? RGB(40, 42, 48) : (pressed ? RGB(62, 66, 78)  : RGB(50, 54, 65)));
            COLORREF border = isAccent
                ? (disabled ? RGB(68, 78, 96) : RGB(82, 160, 245))
                : RGB(76, 82, 98);
            COLORREF fg = disabled ? RGB(130, 135, 148) : RGB(242, 244, 248);

            HBRUSH br = CreateSolidBrush(bg);
            FillRect(dis->hDC, &dis->rcItem, br);
            DeleteObject(br);
            HBRUSH fr = CreateSolidBrush(border);
            FrameRect(dis->hDC, &dis->rcItem, fr);
            DeleteObject(fr);

            wchar_t txt[64]{};
            GetWindowTextW(dis->hwndItem, txt, 63);
            SetBkMode(dis->hDC, TRANSPARENT);
            SetTextColor(dis->hDC, fg);
            SelectObject(dis->hDC, isAccent ? ui->hFontBold : ui->hFontReg);
            DrawTextW(dis->hDC, txt, -1, const_cast<RECT*>(&dis->rcItem), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            return TRUE;
        }

        case WM_COMMAND:
        {
            int id   = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (code != BN_CLICKED) break;

            if (id == IDC_EXP_BTN_BROWSE && !g_exporting.load())
            {
                wchar_t cur[MAX_PATH * 2]{};
                GetWindowTextW(ui->hEditDir, cur, MAX_PATH * 2 - 1);
                std::wstring chosen(cur);
                if (pickFolderDialog(hwnd, chosen))
                {
                    SetWindowTextW(ui->hEditDir, chosen.c_str());
                }
                return 0;
            }
            if (id == IDC_EXP_BTN_RESCAN && !g_exporting.load())
            {
                SetWindowTextW(ui->hLblStatus, L"Rescanning folder...");
                if (HWND mp = g_mainPumpHwnd.load())
                    PostMessageW(mp, WM_EXP_MAIN_SCAN, 0, 0);
                return 0;
            }
            if (id == IDC_EXP_BTN_OPEN)
            {
                wchar_t cur[MAX_PATH * 2]{};
                GetWindowTextW(ui->hEditDir, cur, MAX_PATH * 2 - 1);
                if (cur[0])
                {
                    std::error_code ec;
                    fs::create_directories(cur, ec);
                    ShellExecuteW(hwnd, L"open", cur, nullptr, nullptr, SW_SHOWNORMAL);
                }
                return 0;
            }
            if (id == IDC_EXP_BTN_START)
            {
                if (g_exporting.load())
                {
                    g_cancelReq.store(true);
                    SetWindowTextW(ui->hLblStatus, L"Cancelling export...");
                    return 0;
                }

                wchar_t dirBuf[MAX_PATH * 2]{};
                GetWindowTextW(ui->hEditDir, dirBuf, MAX_PATH * 2 - 1);
                if (!dirBuf[0])
                {
                    SetWindowTextW(ui->hLblStatus, L"Please choose a destination folder first.");
                    return 0;
                }

                ExportOptions opts;
                opts.outRootDir       = dirBuf;
                opts.decodePng        = (SendMessageW(ui->hChkPng,  BM_GETCHECK, 0, 0) == BST_CHECKED);
                opts.includeSimAssets = (SendMessageW(ui->hChkSim,  BM_GETCHECK, 0, 0) == BST_CHECKED);
                opts.skipExisting     = (SendMessageW(ui->hChkSkip, BM_GETCHECK, 0, 0) == BST_CHECKED);
                opts.writeManifest    = (SendMessageW(ui->hChkCsv,  BM_GETCHECK, 0, 0) == BST_CHECKED);

                g_cancelReq.store(false);
                g_exporting.store(true);
                KillTimer(hwnd, TIMER_EXP_FETCH_POLL);

                SendMessageW(ui->hProgBar, PBM_SETRANGE32, 0, 100);
                SendMessageW(ui->hProgBar, PBM_SETPOS, 0, 0);
                SetWindowTextW(ui->hBtnStart, L"Cancel");
                InvalidateRect(ui->hBtnStart, nullptr, TRUE);
                EnableWindow(ui->hBtnRescan, FALSE);
                EnableWindow(ui->hBtnBrowse, FALSE);
                SetWindowTextW(ui->hLblStatus, L"Starting export...");

                ExportScanSnapshot snapCopy = ui->snap;
                std::thread(runExportWorker, std::move(snapCopy), std::move(opts)).detach();
                return 0;
            }
            if (id == IDC_EXP_BTN_CLOSE)
            {
                if (g_exporting.load()) g_cancelReq.store(true);
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            break;
        }

        case WM_TIMER:
            if (wParam == TIMER_EXP_FETCH_POLL)
            {
                if (IsWindowVisible(hwnd) && !g_exporting.load())
                {
                    if (HWND mp = g_mainPumpHwnd.load())
                        PostMessageW(mp, WM_EXP_MAIN_SCAN, 0, 0);
                }
                return 0;
            }
            break;

        case WM_EXP_UI_OPEN_TARGET:
        {
            {
                std::lock_guard<std::mutex> lk(g_expMutex);
                ui->snap = g_latestScan;
            }
            SendMessageW(ui->hProgBar, PBM_SETPOS, 0, 0);
            updateScanUi(ui, true);
            ShowWindow(hwnd, SW_SHOWNORMAL);
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            SetForegroundWindow(hwnd);
            return 0;
        }

        case WM_EXP_UI_SCAN_READY:
        {
            {
                std::lock_guard<std::mutex> lk(g_expMutex);
                ui->snap = g_latestScan;
            }
            updateScanUi(ui, false);
            return 0;
        }

        case WM_EXP_UI_PROGRESS:
        {
            std::wstring txt;
            int done = 0, tot = 1;
            {
                std::lock_guard<std::mutex> lk(g_expMutex);
                txt  = g_progText;
                done = g_progDone;
                tot  = std::max(1, g_progTotal);
            }
            SendMessageW(ui->hProgBar, PBM_SETRANGE32, 0, tot);
            SendMessageW(ui->hProgBar, PBM_SETPOS, done, 0);
            SetWindowTextW(ui->hLblStatus, txt.c_str());
            return 0;
        }

        case WM_EXP_UI_DONE:
        {
            std::wstring txt;
            int tot = 1;
            {
                std::lock_guard<std::mutex> lk(g_expMutex);
                txt = g_progText;
                tot = std::max(1, g_progTotal);
            }
            SendMessageW(ui->hProgBar, PBM_SETRANGE32, 0, tot);
            SendMessageW(ui->hProgBar, PBM_SETPOS, tot, 0);
            SetWindowTextW(ui->hLblStatus, txt.c_str());
            EnableWindow(ui->hBtnRescan, TRUE);
            EnableWindow(ui->hBtnBrowse, TRUE);
            updateScanUi(ui, false);
            SetWindowTextW(ui->hLblStatus, txt.c_str());
            return 0;
        }

        case WM_CLOSE:
            if (!g_shuttingDown.load())
            {
                if (g_exporting.load()) g_cancelReq.store(true);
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
            g_uiHwnd.store(nullptr);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void expUiThreadMain()
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    ExporterUI localUi;
    g_expUi = &localUi;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = ExporterWndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon         = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"SlipstreamFolderExporterWnd";
    RegisterClassExW(&wc);

    int winW = 656, winH = 330;
    int posX = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int posY = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Slipstream \x2014 Export Full-Perm Folder to Disk",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        posX, posY, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    localUi.hWnd = hwnd;
    g_uiHwnd.store(hwnd);
    PostMessageW(hwnd, WM_EXP_UI_OPEN_TARGET, 0, 0);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && IsWindowVisible(hwnd))
        {
            if (!g_exporting.load()) ShowWindow(hwnd, SW_HIDE);
            continue;
        }
        if (!IsDialogMessageW(hwnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    g_expUi = nullptr;
    CoUninitialize();
}

void resolveExporterSymbolsSEH()
{
    __try
    {
        HMODULE exe = GetModuleHandleW(nullptr);
        if (!exe) return;
        uint8_t* base = reinterpret_cast<uint8_t*>(exe);
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return;

        g_exeBase               = base;
        g_ppAssetStorage        = reinterpret_cast<void**>(base + slip_rvas::RVA_ASSET_STORAGE_PTR);
        g_pAgent                = base + slip_rvas::RVA_AGENT_PTR;
        g_pAgentID              = reinterpret_cast<const ExpUUID*>(base + slip_rvas::RVA_AGENT_ID);
        g_pSessionID            = reinterpret_cast<const ExpUUID*>(base + slip_rvas::RVA_SESSION_ID);
        g_fnAgentGetRegion      = reinterpret_cast<FnAgentGetRegion>(base + slip_rvas::RVA_AGENT_GET_REGION);
        g_fnCheckPermissionsSet = reinterpret_cast<FnCheckPermissionsSet>(base + slip_rvas::RVA_CHECK_PERMISSIONS_SET);
        g_fnGetInvItemAsset     = reinterpret_cast<FnGetInvItemAsset>(base + slip_rvas::RVA_GET_INV_ITEM_ASSET);
        g_assetCbVtable         = reinterpret_cast<uintptr_t>(base + slip_rvas::RVA_ASSET_CB_VTABLE);
        g_fnFsCtor              = reinterpret_cast<FnLLFileSystemCtor>(base + slip_rvas::RVA_FS_CTOR);
        g_fnFsGetSize           = reinterpret_cast<FnLLFileSystemGetSize>(base + slip_rvas::RVA_FS_GET_SIZE);
        g_fnFsRead              = reinterpret_cast<FnLLFileSystemRead>(base + slip_rvas::RVA_FS_READ);
        g_fnFsDtor              = reinterpret_cast<FnLLFileSystemDtor>(base + slip_rvas::RVA_FS_DTOR);
        g_fsReadMode            = *reinterpret_cast<const int32_t*>(base + slip_rvas::RVA_FS_READ_MODE);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

} // namespace

void initFolderExporter(LogFn logFn,
                        void* pInventory,
                        void* fnFetchDescendentsOf,
                        void* fnGetCategory,
                        void* fnGetDirectDescendentsOf)
{
    g_logFn                    = logFn;
    g_pInventory               = pInventory;
    g_fnFetchDescendentsOf     = reinterpret_cast<FnFetchDescendentsOf>(fnFetchDescendentsOf);
    g_fnGetCategory            = reinterpret_cast<FnGetCategory>(fnGetCategory);
    g_fnGetDirectDescendentsOf = reinterpret_cast<FnGetDirectDescendentsOf>(fnGetDirectDescendentsOf);
    resolveExporterSymbolsSEH();
    expLog(0, "[FolderExporter] Initialized right-click 'Export Folder to Disk...' (full-perm My Inventory & Library)");
}

bool isFolderExportableOnMainThread(const RawUUID& folderId)
{
    if (!g_pInventory || !g_fnGetCategory) return false;
    ExpUUID cur{};
    std::memcpy(cur.b, folderId.b, 16);
    if (cur.isNull()) return false;

    for (int hop = 0; hop < 64; ++hop)
    {
        void* cat = g_fnGetCategory(g_pInventory, &cur);
        if (!cat) return false;

        int32_t ft = catPreferredType(cat);
        if (ft == FT_TRASH || ft == FT_CURRENT_OUTFIT ||
            ft == FT_MARKETPLACE_LISTINGS || ft == FT_MARKETPLACE_STOCK || ft == FT_MARKETPLACE_VERSION)
        {
            return false;
        }

        const ExpUUID& par = objParentUUID(cat);
        if (par.isNull())
        {
            // Allow both My Inventory root and Library root (plus any subfolders inside them)
            return true;
        }
        cur = par;
    }
    return false;
}

void openFolderExporterFromMainThread(const RawUUID& folderId)
{
    ensureMainPump();
    ExpUUID id{};
    std::memcpy(id.b, folderId.b, 16);

    ExportScanSnapshot snap;
    if (!buildScanSnapshotOnMainThread(id, snap)) return;

    {
        std::lock_guard<std::mutex> lk(g_expMutex);
        g_targetFolderId = id;
        g_latestScan     = std::move(snap);
    }

    std::call_once(g_uiThreadOnce, []() {
        std::thread(expUiThreadMain).detach();
    });

    if (HWND ui = g_uiHwnd.load())
    {
        PostMessageW(ui, WM_EXP_UI_OPEN_TARGET, 0, 0);
    }
}

void shutdownFolderExporter()
{
    g_shuttingDown.store(true);
    g_cancelReq.store(true);
    if (HWND ui = g_uiHwnd.load())
        PostMessageW(ui, WM_CLOSE, 0, 0);
    if (HWND mp = g_mainPumpHwnd.exchange(nullptr))
        DestroyWindow(mp);
}

} // namespace folder_exp

#endif // _WIN32
