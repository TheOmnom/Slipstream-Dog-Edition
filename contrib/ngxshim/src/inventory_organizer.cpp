#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include "inventory_organizer.h"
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
#include <uxtheme.h>
#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace inv_org {
namespace {

// -----------------------------------------------------------------------------
// Logging
// -----------------------------------------------------------------------------
LogFn g_logFn = nullptr;
void orgLog(int level, const char* msg)
{
    if (g_logFn) g_logFn(level, msg);
}

// -----------------------------------------------------------------------------
// ABI-compatible Second Life / MSVC types
// -----------------------------------------------------------------------------
struct InvUUID
{
    uint8_t b[16]{};

    bool isNull() const
    {
        for (int i = 0; i < 16; ++i)
            if (b[i] != 0) return false;
        return true;
    }
    bool operator==(const InvUUID& o) const { return std::memcmp(b, o.b, 16) == 0; }
    bool operator!=(const InvUUID& o) const { return std::memcmp(b, o.b, 16) != 0; }
    bool operator<(const InvUUID& o) const { return std::memcmp(b, o.b, 16) < 0; }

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

struct InvUUIDHash
{
    size_t operator()(const InvUUID& u) const noexcept
    {
        uint64_t a = 0, c = 0;
        std::memcpy(&a, u.b, 8);
        std::memcpy(&c, u.b + 8, 8);
        return static_cast<size_t>(a ^ (c * 0x9e3779b97f4a7c15ULL));
    }
};

// MSVC x64 Release std::string layout (32 bytes)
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
        if (size == 0 || size > 4096) return {};
        return std::string(data(), size);
    }
    std::string_view view() const
    {
        if (size > 4096) return {};
        return std::string_view(data(), size);
    }
};

// MSVC x64 Release std::vector<LLPointer<T>> layout (24 bytes; sizeof(LLPointer<T>) == 8)
struct MsvcPtrVector
{
    void** first;
    void** last;
    void** end;
};

// MSVC x64 Release std::list<LLView*> node layout
struct MsvcListNode
{
    MsvcListNode* next;
    MsvcListNode* prev;
    void*         val;
};

// Second Life LLAssetType::EType constants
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

// Second Life LLFolderType::EType constants
enum SLFolderType : int32_t
{
    FT_ROOT_INVENTORY       = 8,
    FT_TRASH                = 14,
    FT_LOST_AND_FOUND       = 16,
    FT_FAVORITE             = 23,
    FT_ENSEMBLE_START       = 26,
    FT_ENSEMBLE_END         = 45,
    FT_CURRENT_OUTFIT       = 46,
    FT_OUTFIT               = 47,
    FT_MY_OUTFITS           = 48,
    FT_INBOX                = 50,
    FT_MARKETPLACE_LISTINGS = 53,
    FT_MARKETPLACE_STOCK    = 54,
    FT_MARKETPLACE_VERSION  = 55,
    FT_NONE                 = -1,
};

// Context menu flags from llfolderview.h
constexpr uint32_t FLAG_ITEM_IN_MULTI_SELECTION = 0x4;

// -----------------------------------------------------------------------------
// Resolved SlipstreamViewer.exe function pointers & globals
// -----------------------------------------------------------------------------
using FnBuildContextMenu       = void(__fastcall*)(void* self, void* menu, uint32_t flags);
using FnPerformAction          = void(__fastcall*)(void* self, void* model, MsvcStdString* action);
using FnGetUUID                = const InvUUID*(__fastcall*)(const void* self);
using FnFetchDescendentsOf     = bool(__fastcall*)(const void* inv, const InvUUID* folderId);
using FnGetCategory            = void*(__fastcall*)(const void* inv, const InvUUID* folderId);
using FnGetDirectDescendentsOf = void(__fastcall*)(const void* inv, const InvUUID* folderId, MsvcPtrVector** outCats, MsvcPtrVector** outItems);
using FnDeferredMoveCtor       = void*(__fastcall*)(void* self, const char* what);
using FnDeferredMoveDtor       = void(__fastcall*)(void* self);
using FnChangeCategoryParent   = void(__fastcall*)(void* inv, void* cat, const InvUUID* newParentId, bool restamp);
using FnChangeItemParent       = void(__fastcall*)(void* inv, void* item, const InvUUID* newParentId, bool restamp);
using FnNotifyObservers        = void(__fastcall*)(void* inv, const InvUUID* txId);
// Slipstream 1.7.0.34 ABI: LLAdmission LLInventoryModel::createNewCategory(parent_id, preferred_type, pname, callback, thumbnail_id, retainedCallbackBytes)
// Non-trivial LLAdmission is returned via hidden pointer in RDX!
using FnCreateNewCategory      = void*(__fastcall*)(void* inv, int32_t* outAdmission, const InvUUID* parentId, int32_t preferredType,
                                                    const MsvcStdString* name, const void* emptyCallback, const InvUUID* thumbnailId,
                                                    size_t retainedCallbackBytes);

void*                    g_pInventory               = nullptr;
FnBuildContextMenu       g_origBuildContextMenu     = nullptr;
FnPerformAction          g_origPerformAction        = nullptr;
FnFetchDescendentsOf     g_fnFetchDescendentsOf     = nullptr;
FnGetCategory            g_fnGetCategory            = nullptr;
FnGetDirectDescendentsOf g_fnGetDirectDescendentsOf = nullptr;
FnDeferredMoveCtor       g_fnDeferredMoveCtor       = nullptr;
FnDeferredMoveDtor       g_fnDeferredMoveDtor       = nullptr;
FnChangeCategoryParent   g_fnChangeCategoryParent   = nullptr;
FnChangeItemParent       g_fnChangeItemParent       = nullptr;
FnNotifyObservers        g_fnNotifyObservers        = nullptr;
FnCreateNewCategory      g_fnCreateNewCategory      = nullptr;
void**                   g_patchedVtable            = nullptr;

MsvcStdString makeReadOnlySLString(const std::string& s)
{
    MsvcStdString out{};
    if (s.size() < 16)
    {
        if (!s.empty()) std::memcpy(out.buf, s.data(), s.size());
        out.buf[s.size()] = '\0';
        out.size = s.size();
        out.cap  = 15;
    }
    else
    {
        out.ptr  = s.c_str();
        out.size = s.size();
        out.cap  = s.size();
    }
    return out;
}

// Helper accessors on LLViewerInventoryCategory* / LLViewerInventoryItem*
inline const InvUUID& objUUID(const void* obj)
{
    return *reinterpret_cast<const InvUUID*>(static_cast<const uint8_t*>(obj) + 0x10);
}
inline const InvUUID& objParentUUID(const void* obj)
{
    return *reinterpret_cast<const InvUUID*>(static_cast<const uint8_t*>(obj) + 0x20);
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

inline bool isMovableUserFolderType(int32_t ft)
{
    return (ft == FT_NONE) || (ft >= FT_ENSEMBLE_START && ft <= FT_ENSEMBLE_END);
}

inline bool isExcludedSpecialBranchType(int32_t ft)
{
    return ft == FT_TRASH ||
           ft == FT_CURRENT_OUTFIT ||
           ft == FT_MY_OUTFITS ||
           ft == FT_OUTFIT ||
           ft == FT_MARKETPLACE_LISTINGS ||
           ft == FT_MARKETPLACE_STOCK ||
           ft == FT_MARKETPLACE_VERSION;
}

// Walk parent chain in gInventory (MAIN THREAD ONLY) to check if folderId is a valid
// destination/source folder in "My Inventory" (and not Trash/COF/Outfits/Marketplace/Library).
bool isFolderOrganizableOnMainThread(const InvUUID& folderId, InvUUID* outRootId = nullptr)
{
    if (!g_pInventory || !g_fnGetCategory || folderId.isNull()) return false;

    InvUUID cur = folderId;
    for (int hop = 0; hop < 64; ++hop)
    {
        void* cat = g_fnGetCategory(g_pInventory, &cur);
        if (!cat) return false;

        int32_t ft = catPreferredType(cat);
        if (isExcludedSpecialBranchType(ft)) return false;

        const InvUUID& parent = objParentUUID(cat);
        if (parent.isNull())
        {
            if (ft == FT_ROOT_INVENTORY)
            {
                if (outRootId) *outRootId = cur;
                return true;
            }
            return false; // Library or orphaned root
        }
        cur = parent;
    }
    return false;
}

// Check on MAIN THREAD if candidateAncestor is an ancestor of node (or equal to node)
bool isAncestorOrEqualOnMainThread(const InvUUID& candidateAncestor, const InvUUID& node)
{
    if (candidateAncestor == node) return true;
    InvUUID cur = node;
    for (int hop = 0; hop < 64; ++hop)
    {
        void* cat = g_fnGetCategory(g_pInventory, &cur);
        if (!cat) return false;
        const InvUUID& parent = objParentUUID(cat);
        if (parent.isNull()) return false;
        if (parent == candidateAncestor) return true;
        cur = parent;
    }
    return false;
}

// -----------------------------------------------------------------------------
// Forward declarations for Main-Thread <-> UI-Thread coordination
// -----------------------------------------------------------------------------
void openOrganizerFromMainThread(const InvUUID& destFolderId);

// -----------------------------------------------------------------------------
// Hook 1: LLFolderBridge::buildContextMenu(LLMenuGL& menu, U32 flags)
// -----------------------------------------------------------------------------
void __fastcall Hook_BuildContextMenu(void* self, void* menu, uint32_t flags)
{
    g_origBuildContextMenu(self, menu, flags);

    if (!self || !menu) return;
    if ((flags & FLAG_ITEM_IN_MULTI_SELECTION) != 0) return;

    // Virtual slot 63 (0x1f8) on LLFolderBridge is getUUID()
    void** vt = *reinterpret_cast<void***>(self);
    auto fnGetUUID = reinterpret_cast<FnGetUUID>(vt[63]);
    const InvUUID* pUuid = fnGetUUID(self);
    if (!pUuid || pUuid->isNull()) return;

    bool allowOrg = isFolderOrganizableOnMainThread(*pUuid);
    folder_exp::RawUUID rawExpId{};
    std::memcpy(rawExpId.b, pUuid->b, 16);
    bool allowExp = folder_exp::isFolderExportableOnMainThread(rawExpId);
    if (!allowOrg && !allowExp) return;

    // Walk menu.mChildList at [menu + 0x78] to show "Organize Folder" and/or "Export Folder"
    MsvcListNode* head = *reinterpret_cast<MsvcListNode**>(static_cast<uint8_t*>(menu) + 0x78);
    if (!head) return;

    bool shown = false;
    for (MsvcListNode* node = head->next; node && node != head; node = node->next)
    {
        void* child = node->val;
        if (!child) continue;

        void** cvt = *reinterpret_cast<void***>(child);
        // LLView::getName() const is at vtable offset 0x68 (slot 13)
        using FnGetName = const MsvcStdString*(__fastcall*)(const void*);
        const MsvcStdString* nameStr = reinterpret_cast<FnGetName>(cvt[0x68 / 8])(child);
        if (!nameStr) continue;
        std::string_view v = nameStr->view();
        if ((allowOrg && v == "Organize Folder") || (allowExp && v == "Export Folder"))
        {
            // setVisible(true) (slot 0xf0 / 8 = 30) + pushVisible(true) + setEnabled(true) (slot 0xf8 / 8 = 31)
            using FnSetBool = void(__fastcall*)(void*, bool);
            reinterpret_cast<FnSetBool>(cvt[0xf0 / 8])(child, true);
            *(static_cast<uint8_t*>(child) + 0x18c) = 1;
            reinterpret_cast<FnSetBool>(cvt[0xf8 / 8])(child, true);
            shown = true;
        }
    }

    if (shown)
    {
        // Re-arrange menu so the newly visible "Organize..." row gets proper height & position
        void** mvt = *reinterpret_cast<void***>(menu);
        using FnMenuVoid = void(__fastcall*)(void*);
        reinterpret_cast<FnMenuVoid>(mvt[0x2d0 / 8])(menu); // needsArrange()
        reinterpret_cast<FnMenuVoid>(mvt[0x2e0 / 8])(menu); // arrangeAndClear()
    }
}

// -----------------------------------------------------------------------------
// Hook 2: LLFolderBridge::performAction(LLInventoryModel* model, std::string action)
// -----------------------------------------------------------------------------
void __fastcall Hook_PerformAction(void* self, void* model, MsvcStdString* action)
{
    if (self && action)
    {
        std::string_view act = action->view();
        if (act == "organize_folder" || act == "export_folder")
        {
            void** vt = *reinterpret_cast<void***>(self);
            auto fnGetUUID = reinterpret_cast<FnGetUUID>(vt[63]);
            const InvUUID* pUuid = fnGetUUID(self);
            if (pUuid && !pUuid->isNull())
            {
                if (act == "organize_folder")
                {
                    openOrganizerFromMainThread(*pUuid);
                }
                else
                {
                    folder_exp::RawUUID raw{};
                    std::memcpy(raw.b, pUuid->b, 16);
                    folder_exp::openFolderExporterFromMainThread(raw);
                }
            }
        }
    }
    // Always forward to original performAction so Slipstream's CRT destroys `action` cleanly.
    g_origPerformAction(self, model, action);
}

// -----------------------------------------------------------------------------
// Dynamic RTTI & Pattern Resolver (SEH-protected POD helper)
// -----------------------------------------------------------------------------
void** findVtableByRTTI(uint8_t* base, IMAGE_SECTION_HEADER* sec, WORD numSec, const char* mangledName)
{
    const size_t needleLen = std::strlen(mangledName) + 1;

    IMAGE_SECTION_HEADER* rdataSec = nullptr;
    IMAGE_SECTION_HEADER* dataSec  = nullptr;
    for (WORD i = 0; i < numSec; ++i)
    {
        if (std::memcmp(sec[i].Name, ".rdata", 6) == 0) rdataSec = &sec[i];
        else if (std::memcmp(sec[i].Name, ".data", 5) == 0) dataSec = &sec[i];
    }
    if (!rdataSec || !dataSec) return nullptr;

    uint32_t tdRva = 0;
    uint8_t* dataStart = base + dataSec->VirtualAddress;
    size_t   dataSize  = dataSec->Misc.VirtualSize;
    for (size_t off = 16; off + needleLen <= dataSize; ++off)
    {
        if (std::memcmp(dataStart + off, mangledName, needleLen) == 0)
        {
            tdRva = static_cast<uint32_t>((dataStart + off - 16) - base);
            break;
        }
    }
    if (!tdRva) return nullptr;

    uint8_t* rdataStart = base + rdataSec->VirtualAddress;
    size_t   rdataSize  = rdataSec->Misc.VirtualSize;
    uintptr_t colAddr = 0;
    for (size_t off = 0; off + 24 <= rdataSize; off += 4)
    {
        auto* col = reinterpret_cast<const uint32_t*>(rdataStart + off);
        uint32_t selfRva = static_cast<uint32_t>((rdataStart + off) - base);
        if (col[0] == 1 && col[1] == 0 && col[3] == tdRva && col[5] == selfRva)
        {
            colAddr = reinterpret_cast<uintptr_t>(rdataStart + off);
            break;
        }
    }
    if (!colAddr) return nullptr;

    for (size_t off = 0; off + 16 <= rdataSize; off += 8)
    {
        uintptr_t val = *reinterpret_cast<const uintptr_t*>(rdataStart + off);
        if (val == colAddr)
        {
            return reinterpret_cast<void**>(rdataStart + off + 8);
        }
    }
    return nullptr;
}

bool resolveAndHookSEH()
{
    __try
    {
        HMODULE exe = GetModuleHandleW(nullptr);
        if (!exe) return false;

        auto* base = reinterpret_cast<uint8_t*>(exe);
        auto* dos  = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        auto* nt   = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

        auto* sec = IMAGE_FIRST_SECTION(nt);
        WORD numSec = nt->FileHeader.NumberOfSections;

        IMAGE_SECTION_HEADER* textSec  = nullptr;
        IMAGE_SECTION_HEADER* rdataSec = nullptr;
        for (WORD i = 0; i < numSec; ++i)
        {
            if (std::memcmp(sec[i].Name, ".text", 5) == 0) textSec = &sec[i];
            else if (std::memcmp(sec[i].Name, ".rdata", 6) == 0) rdataSec = &sec[i];
        }
        if (!textSec || !rdataSec) return false;

        uint8_t* textStart = base + textSec->VirtualAddress;
        size_t   textSize  = textSec->Misc.VirtualSize;
        uint8_t* textEnd   = textStart + textSize;

        void** vtFolder = findVtableByRTTI(base, sec, numSec, ".?AVLLFolderBridge@@");
        if (!vtFolder) return false;

        // 1. Extract gInventory and fetchDescendentsOf from vtFolder[37] (LLFolderBridge::buildContextMenu)
        auto* fnBcm = reinterpret_cast<uint8_t*>(vtFolder[37]);
        if (fnBcm < textStart || fnBcm + 160 > textEnd) return false;

        for (size_t k = 0; k < 140; ++k)
        {
            // 48 8d 0d <disp32> (LEA rcx, [gInventory]) followed within 16 bytes by E8 <disp32> (CALL fetchDescendentsOf)
            if (fnBcm[k] == 0x48 && fnBcm[k + 1] == 0x8D && fnBcm[k + 2] == 0x0D)
            {
                int32_t dLea = *reinterpret_cast<const int32_t*>(fnBcm + k + 3);
                uint8_t* candInv = fnBcm + k + 7 + dLea;
                if (k + 10 < 150 && fnBcm[k + 7] == 0x48 && fnBcm[k + 8] == 0x89 && fnBcm[k + 9] == 0xC2 && fnBcm[k + 10] == 0xE8)
                {
                    int32_t dCall = *reinterpret_cast<const int32_t*>(fnBcm + k + 11);
                    uint8_t* candFetch = fnBcm + k + 15 + dCall;
                    if (candFetch >= textStart && candFetch < textEnd)
                    {
                        g_pInventory           = candInv;
                        g_fnFetchDescendentsOf = reinterpret_cast<FnFetchDescendentsOf>(candFetch);
                        break;
                    }
                }
            }
        }
        if (!g_pInventory || !g_fnFetchDescendentsOf) return false;

        // 2. Extract getCategory from vtFolder[68] (LLFolderBridge::getPreferredType)
        auto* fnPref = reinterpret_cast<uint8_t*>(vtFolder[68]);
        if (fnPref < textStart || fnPref + 64 > textEnd) return false;
        for (size_t k = 0; k < 56; ++k)
        {
            if (fnPref[k] == 0xE8)
            {
                int32_t dCall = *reinterpret_cast<const int32_t*>(fnPref + k + 1);
                uint8_t* target = fnPref + k + 5 + dCall;
                if (target >= textStart && target < textEnd)
                {
                    g_fnGetCategory = reinterpret_cast<FnGetCategory>(target);
                    break;
                }
            }
        }
        if (!g_fnGetCategory) return false;

        // 3. Find "ungroup_folder_items\0" in .rdata and locate ungroup_folder_items() in .text
        uint8_t* rdataStart = base + rdataSec->VirtualAddress;
        size_t   rdataSize  = rdataSec->Misc.VirtualSize;
        const char kUngroup[] = "ungroup_folder_items";
        uint8_t* strUngroup = nullptr;
        for (size_t off = 1; off + sizeof(kUngroup) <= rdataSize; ++off)
        {
            if (rdataStart[off - 1] == 0 && std::memcmp(rdataStart + off, kUngroup, sizeof(kUngroup)) == 0)
            {
                strUngroup = rdataStart + off;
                break;
            }
        }
        if (!strUngroup) return false;

        for (size_t off = 0; off + 200 < textSize; ++off)
        {
            // Match: 48 8d 15 <disp32 to "ungroup_folder_items"> 48 8d 4d <disp8> e8 <disp32 to LLDeferredMoveNotify ctor>
            if (textStart[off] == 0x48 && textStart[off + 1] == 0x8D && textStart[off + 2] == 0x15)
            {
                int32_t dStr = *reinterpret_cast<const int32_t*>(textStart + off + 3);
                if (textStart + off + 7 + dStr != strUngroup) continue;

                if (textStart[off + 7] != 0x48 || textStart[off + 8] != 0x8D || textStart[off + 9] != 0x4D || textStart[off + 11] != 0xE8)
                    continue;

                uint8_t* leaPtr = textStart + off;
                int32_t dCtor = *reinterpret_cast<const int32_t*>(leaPtr + 12);
                g_fnDeferredMoveCtor = reinterpret_cast<FnDeferredMoveCtor>(leaPtr + 16 + dCtor);

                // Scan backwards up to 450 bytes for LEA rcx, [gInventory] -> CALL getDirectDescendentsOf
                uint8_t* backStart = (off > 450) ? (leaPtr - 450) : textStart;
                for (uint8_t* p = leaPtr - 20; p >= backStart; --p)
                {
                    if (p[0] == 0x48 && p[1] == 0x8D && p[2] == 0x0D)
                    {
                        int32_t dInv = *reinterpret_cast<const int32_t*>(p + 3);
                        if (p + 7 + dInv == g_pInventory)
                        {
                            for (size_t m = 7; m <= 20; ++m)
                            {
                                if (p[m] == 0xE8)
                                {
                                    int32_t dDesc = *reinterpret_cast<const int32_t*>(p + m + 1);
                                    uint8_t* cand = p + m + 5 + dDesc;
                                    if (cand >= textStart && cand < textEnd)
                                    {
                                        g_fnGetDirectDescendentsOf = reinterpret_cast<FnGetDirectDescendentsOf>(cand);
                                        break;
                                    }
                                }
                            }
                            if (g_fnGetDirectDescendentsOf) break;
                        }
                    }
                }

                // Scan forward up to 160 bytes for the two `45 31 c9 e8 <disp32>` calls:
                // 1st = changeCategoryParent, 2nd = changeItemParent, followed by `48 8d 4d <disp8> e8 <disp32>` = dtor
                int foundMoves = 0;
                for (size_t f = 16; f < 160; ++f)
                {
                    uint8_t* fp = leaPtr + f;
                    if (fp[0] == 0x45 && fp[1] == 0x31 && fp[2] == 0xC9 && fp[3] == 0xE8)
                    {
                        int32_t dMv = *reinterpret_cast<const int32_t*>(fp + 4);
                        uint8_t* cand = fp + 8 + dMv;
                        if (cand >= textStart && cand < textEnd)
                        {
                            if (foundMoves == 0) g_fnChangeCategoryParent = reinterpret_cast<FnChangeCategoryParent>(cand);
                            else if (foundMoves == 1)
                            {
                                g_fnChangeItemParent = reinterpret_cast<FnChangeItemParent>(cand);
                                // Right after `eb <disp8>` is `48 8d 4d <disp8> e8 <disp32>` (dtor)
                                for (size_t d = 8; d < 24; ++d)
                                {
                                    if (fp[d] == 0x48 && fp[d + 1] == 0x8D && fp[d + 2] == 0x4D && fp[d + 4] == 0xE8)
                                    {
                                        int32_t dDt = *reinterpret_cast<const int32_t*>(fp + d + 5);
                                        g_fnDeferredMoveDtor = reinterpret_cast<FnDeferredMoveDtor>(fp + d + 9 + dDt);
                                        break;
                                    }
                                }
                                break;
                            }
                            ++foundMoves;
                        }
                    }
                }

                // Also find notifyObservers right after removeCategory
                for (size_t f = 100; f < 210; ++f)
                {
                    uint8_t* fp = leaPtr + f;
                    if (fp[0] == 0x48 && fp[1] == 0x8D && fp[2] == 0x0D)
                    {
                        int32_t dInv = *reinterpret_cast<const int32_t*>(fp + 3);
                        if (fp + 7 + dInv == g_pInventory && fp[7] == 0x48 && fp[8] == 0x8D && fp[9] == 0x15 && fp[14] == 0xE8)
                        {
                            int32_t dNot = *reinterpret_cast<const int32_t*>(fp + 15);
                            g_fnNotifyObservers = reinterpret_cast<FnNotifyObservers>(fp + 19 + dNot);
                            break;
                        }
                    }
                }
                break;
            }
        }

        if (!g_fnGetDirectDescendentsOf || !g_fnChangeCategoryParent || !g_fnChangeItemParent)
            return false;

        // 3b. Resolve LLInventoryModel::createNewCategory (1.7.0.34: RVA 0x1719460, verified via "CreateInventoryCategory" + prologue)
        {
            static const uint8_t kExpCreateCat[19] = {
                0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53,
                0x48, 0x81, 0xEC, 0x08, 0x04, 0x00, 0x00
            };
            uint8_t* directCand = base + slip_rvas::RVA_INV_CREATE_NEW_CATEGORY;
            if (directCand >= textStart && directCand + sizeof(kExpCreateCat) <= textEnd &&
                std::memcmp(directCand, kExpCreateCat, sizeof(kExpCreateCat)) == 0)
            {
                g_fnCreateNewCategory = reinterpret_cast<FnCreateNewCategory>(directCand);
            }
            else
            {
                // Fallback dynamic lookup via "CreateInventoryCategory\0" + .pdata runtime function table
                const char kCapName[] = "CreateInventoryCategory";
                uint8_t* strCap = nullptr;
                for (size_t off = 1; off + sizeof(kCapName) <= rdataSize; ++off)
                {
                    if (rdataStart[off - 1] == 0 && std::memcmp(rdataStart + off, kCapName, sizeof(kCapName)) == 0)
                    {
                        strCap = rdataStart + off;
                        break;
                    }
                }
                if (strCap)
                {
                    for (size_t off = 64; off + 16 < textSize; ++off)
                    {
                        if ((textStart[off] == 0x48 || textStart[off] == 0x4C) &&
                            textStart[off + 1] == 0x8D && (textStart[off + 2] & 0xC7) == 0x05)
                        {
                            int32_t dStr = *reinterpret_cast<const int32_t*>(textStart + off + 3);
                            if (textStart + off + 7 + dStr != strCap) continue;
                            DWORD64 imgBase = 0;
                            PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(
                                reinterpret_cast<DWORD64>(textStart + off), &imgBase, nullptr);
                            if (rf && rf->BeginAddress)
                            {
                                uint8_t* fnStart = reinterpret_cast<uint8_t*>(imgBase + rf->BeginAddress);
                                if (fnStart >= textStart && fnStart + 12 <= textEnd &&
                                    std::memcmp(fnStart, kExpCreateCat, 12) == 0)
                                {
                                    g_fnCreateNewCategory = reinterpret_cast<FnCreateNewCategory>(fnStart);
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }

        // 4. Patch LLFolderBridge vtable slots [37] (buildContextMenu) and [73] (performAction)
        DWORD oldProt = 0;
        if (!VirtualProtect(&vtFolder[37], (74 - 37) * sizeof(void*), PAGE_READWRITE, &oldProt))
            return false;

        g_origBuildContextMenu = reinterpret_cast<FnBuildContextMenu>(vtFolder[37]);
        g_origPerformAction    = reinterpret_cast<FnPerformAction>(vtFolder[73]);
        vtFolder[37]           = reinterpret_cast<void*>(&Hook_BuildContextMenu);
        vtFolder[73]           = reinterpret_cast<void*>(&Hook_PerformAction);
        g_patchedVtable        = vtFolder;

        DWORD dummy = 0;
        VirtualProtect(&vtFolder[37], (74 - 37) * sizeof(void*), oldProt, &dummy);
        FlushInstructionCache(GetCurrentProcess(), &vtFolder[37], (74 - 37) * sizeof(void*));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// -----------------------------------------------------------------------------
// Inventory Snapshot & Organizer Data Structures
// -----------------------------------------------------------------------------
struct SnapItem
{
    InvUUID     uuid;
    InvUUID     parentUuid;
    int32_t     assetType = 0;
    std::string name;
};

struct SnapFolder
{
    InvUUID                 uuid;
    InvUUID                 parentUuid;
    int32_t                 preferredType = FT_NONE;
    std::string             name;
    std::string             fullPath;
    int                     depth = 0;
    std::vector<InvUUID>    childFolders;
    std::vector<SnapItem>   items;
};

struct InventorySnapshot
{
    InvUUID                                         rootUuid;
    InvUUID                                         destUuid;
    InvUUID                                         trashUuid;
    std::string                                     destName;
    std::string                                     destPath;
    int                                             fetchingCount = 0;
    std::unordered_map<InvUUID, SnapFolder, InvUUIDHash> folders;
    std::vector<InvUUID>                            orderedSourceFolders; // DFS order for Filter source tree UI (excludes dest subtree)
    std::vector<InvUUID>                            allOrderedFolders;    // Complete DFS order for Scripted Input / Tree Export
};

enum OrganizerMode : int
{
    MODE_FOLDER_NAME_MATCH = 0,
    MODE_FOLDER_CONTAINS_ITEM,
    MODE_OBJECTS_ONLY,
    MODE_SCRIPTS_ONLY,
    MODE_NOTECARDS_ONLY,
    MODE_WEARABLES_ONLY,
    MODE_TEXTURES_ONLY,
    MODE_ANIMATIONS_ONLY,
    MODE_SOUNDS_ONLY,
    MODE_GESTURES_ONLY,
    MODE_LANDMARKS_ONLY,
    MODE_SETTINGS_MATERIALS_ONLY,
    MODE_ALL_ITEMS_ONLY,
};

struct PreviewMatch
{
    InvUUID     uuid;
    InvUUID     parentUuid;
    bool        isFolder = false;
    std::string name;
    std::string typeLabel;
    std::string sourcePath;
};

struct MoveCommand
{
    InvUUID uuid;
    InvUUID parentUuid;
    bool    isFolder = false;
};

enum class ScriptOp : int
{
    MKDIR = 0,
    MOVE  = 1,
    TRASH = 2,
    SKIP  = 3,
    ERR   = 4,
};

struct ScriptAction
{
    int         lineNumber  = 0;
    ScriptOp    op          = ScriptOp::ERR;
    bool        isFolder    = false;    // For MOVE / TRASH
    InvUUID     srcUuid;                // Resolved source item or folder UUID
    InvUUID     srcParentUuid;          // Resolved parent folder UUID of source item
    InvUUID     destUuid;               // Resolved destination folder UUID (or null if newly created by MKDIR)
    std::string parentNormPath;         // For MKDIR: normalized path of parent folder (empty = My Inventory root)
    std::string newFolderName;          // For MKDIR: single segment name to create
    std::string destNormPath;           // For MKDIR & MOVE: normalized path of target folder
    std::string colAction;              // Display col 0
    std::string colTarget;              // Display col 1
    std::string colDetails;             // Display col 2
    bool        executable  = false;
};

struct ScriptExecSummary
{
    int created = 0;
    int moved   = 0;
    int trashed = 0;
    int skipped = 0;
    int failed  = 0;
};

// Custom window messages
constexpr UINT WM_ORG_MAIN_SNAPSHOT     = WM_APP + 101;
constexpr UINT WM_ORG_MAIN_START_MOVE   = WM_APP + 102;
constexpr UINT WM_ORG_MAIN_START_SCRIPT = WM_APP + 103;

constexpr UINT WM_ORG_UI_NEW_TARGET     = WM_APP + 201;
constexpr UINT WM_ORG_UI_SNAP_READY     = WM_APP + 202;
constexpr UINT WM_ORG_UI_MOVE_PROG      = WM_APP + 203;
constexpr UINT WM_ORG_UI_MOVE_DONE      = WM_APP + 204;
constexpr UINT WM_ORG_UI_SCRIPT_PROG    = WM_APP + 205;
constexpr UINT WM_ORG_UI_SCRIPT_DONE    = WM_APP + 206;

// Shared cross-thread state protected by g_stateMutex
std::mutex                g_stateMutex;
InventorySnapshot         g_latestSnapshot;
InvUUID                   g_activeDestUuid;
std::vector<MoveCommand>  g_moveQueue;
size_t                    g_moveIndex      = 0;
int                       g_movedCount     = 0;
int                       g_skippedCount   = 0;
InvUUID                   g_moveDestUuid;

// Script execution state (protected by g_stateMutex for handoff; mutated on main thread during run)
std::vector<ScriptAction> g_scriptQueue;
size_t                    g_scriptIndex        = 0;
bool                      g_scriptWaitingMkdir = false;
uint64_t                  g_scriptWaitStartMs  = 0;
InvUUID                   g_scriptWaitParent;
std::string               g_scriptWaitName;
std::string               g_scriptWaitNormPath;
std::unordered_map<std::string, InvUUID> g_scriptPathMap;
ScriptExecSummary         g_scriptSummary;
std::wstring              g_scriptProgText;

std::atomic<HWND>        g_mainPumpHwnd{nullptr};
std::atomic<HWND>        g_uiHwnd{nullptr};
std::atomic<bool>        g_shuttingDown{false};
std::once_flag           g_uiThreadOnce;

// -----------------------------------------------------------------------------
// UTF-8 <-> UTF-16 helpers & Phrase Matching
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

std::wstring toLowerWide(std::wstring w)
{
    if (!w.empty()) CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
    return w;
}

bool containsPhrase(const std::string& nameUtf8, const std::string& phraseUtf8, const std::wstring& phraseLowerW, bool caseInsensitive)
{
    if (phraseUtf8.empty()) return false;
    if (!caseInsensitive)
    {
        return nameUtf8.find(phraseUtf8) != std::string::npos;
    }
    std::wstring nameLower = toLowerWide(utf8ToWide(nameUtf8));
    return nameLower.find(phraseLowerW) != std::wstring::npos;
}

const char* assetTypeLabel(int32_t at)
{
    switch (at)
    {
        case AT_OBJECT:       return "Object";
        case AT_LSL_TEXT:
        case AT_LSL_BYTECODE:
        case AT_SCRIPT:       return "Script";
        case AT_NOTECARD:     return "Notecard";
        case AT_CLOTHING:     return "Clothing";
        case AT_BODYPART:     return "Body Part";
        case AT_TEXTURE:
        case AT_TEXTURE_TGA:
        case AT_IMAGE_TGA:
        case AT_IMAGE_JPEG:   return "Texture";
        case AT_ANIMATION:    return "Animation";
        case AT_SOUND:
        case AT_SOUND_WAV:    return "Sound";
        case AT_GESTURE:      return "Gesture";
        case AT_LANDMARK:     return "Landmark";
        case AT_CALLINGCARD:  return "Calling Card";
        case AT_MESH:         return "Mesh";
        case AT_SETTINGS:     return "Settings";
        case AT_MATERIAL:     return "Material";
        default:              return "Item";
    }
}

bool itemMatchesMode(int32_t at, OrganizerMode mode)
{
    switch (mode)
    {
        case MODE_OBJECTS_ONLY:            return at == AT_OBJECT;
        case MODE_SCRIPTS_ONLY:            return at == AT_LSL_TEXT || at == AT_LSL_BYTECODE || at == AT_SCRIPT;
        case MODE_NOTECARDS_ONLY:          return at == AT_NOTECARD;
        case MODE_WEARABLES_ONLY:          return at == AT_CLOTHING || at == AT_BODYPART;
        case MODE_TEXTURES_ONLY:           return at == AT_TEXTURE || at == AT_TEXTURE_TGA || at == AT_IMAGE_TGA || at == AT_IMAGE_JPEG;
        case MODE_ANIMATIONS_ONLY:         return at == AT_ANIMATION;
        case MODE_SOUNDS_ONLY:             return at == AT_SOUND || at == AT_SOUND_WAV;
        case MODE_GESTURES_ONLY:           return at == AT_GESTURE;
        case MODE_LANDMARKS_ONLY:          return at == AT_LANDMARK;
        case MODE_SETTINGS_MATERIALS_ONLY: return at == AT_SETTINGS || at == AT_MATERIAL;
        case MODE_ALL_ITEMS_ONLY:          return true;
        default:                           return true;
    }
}

// -----------------------------------------------------------------------------
// Main-Thread Inventory Snapshot & Batch Move Engine
// -----------------------------------------------------------------------------
void collectSnapshotDFSOnMainThread(
    const InvUUID& catUuid,
    const std::string& parentPath,
    int depth,
    const InvUUID& skipDestUuid,
    bool insideSkippedDest,
    InventorySnapshot& snap,
    std::unordered_set<InvUUID, InvUUIDHash>& visited)
{
    if (depth > 48 || visited.count(catUuid)) return;
    visited.insert(catUuid);

    void* cat = g_fnGetCategory(g_pInventory, &catUuid);
    if (!cat) return;

    int32_t ft = catPreferredType(cat);
    if (depth > 0 && isExcludedSpecialBranchType(ft)) return;

    // Trigger background AISv3 fetch if this category isn't fetched yet
    if (g_fnFetchDescendentsOf && g_fnFetchDescendentsOf(g_pInventory, &catUuid))
    {
        ++snap.fetchingCount;
    }

    SnapFolder sf;
    sf.uuid          = catUuid;
    sf.parentUuid    = objParentUUID(cat);
    sf.preferredType = ft;
    sf.name          = (depth == 0) ? "My Inventory" : objName(cat);
    sf.fullPath      = parentPath.empty() ? sf.name : (parentPath + " / " + sf.name);
    sf.depth         = depth;

    MsvcPtrVector* catVec  = nullptr;
    MsvcPtrVector* itemVec = nullptr;
    g_fnGetDirectDescendentsOf(g_pInventory, &catUuid, &catVec, &itemVec);

    // Collect direct items (skipping links)
    if (itemVec && itemVec->first && itemVec->last >= itemVec->first)
    {
        size_t nItems = static_cast<size_t>(itemVec->last - itemVec->first);
        if (nItems < 100000)
        {
            for (size_t i = 0; i < nItems; ++i)
            {
                void* itm = itemVec->first[i];
                if (!itm) continue;
                int32_t rawAt = objRawAssetType(itm);
                if (rawAt == AT_LINK || rawAt == AT_LINK_FOLDER) continue;

                SnapItem si;
                si.uuid       = objUUID(itm);
                si.parentUuid = objParentUUID(itm);
                si.assetType  = rawAt;
                si.name       = objName(itm);
                sf.items.push_back(std::move(si));
            }
        }
    }

    // Collect child categories (sorted case-insensitively by name, system folders first at depth 1)
    struct ChildEntry
    {
        InvUUID     uuid;
        int32_t     ft;
        std::string name;
    };
    std::vector<ChildEntry> children;
    if (catVec && catVec->first && catVec->last >= catVec->first)
    {
        size_t nCats = static_cast<size_t>(catVec->last - catVec->first);
        if (nCats < 50000)
        {
            children.reserve(nCats);
            for (size_t i = 0; i < nCats; ++i)
            {
                void* childCat = catVec->first[i];
                if (!childCat) continue;
                int32_t cft = catPreferredType(childCat);
                if (depth == 0 && cft == FT_TRASH)
                {
                    snap.trashUuid = objUUID(childCat);
                }
                if (isExcludedSpecialBranchType(cft)) continue;
                InvUUID cid = objUUID(childCat);
                children.push_back({cid, cft, objName(childCat)});
            }
        }
    }

    std::sort(children.begin(), children.end(), [](const ChildEntry& a, const ChildEntry& b) {
        bool aSys = !isMovableUserFolderType(a.ft);
        bool bSys = !isMovableUserFolderType(b.ft);
        if (aSys != bSys) return aSys > bSys;
        return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });

    for (const auto& ch : children)
    {
        sf.childFolders.push_back(ch.uuid);
    }

    const bool thisSkipped = insideSkippedDest || (!skipDestUuid.isNull() && catUuid == skipDestUuid);
    snap.folders[catUuid] = std::move(sf);
    snap.allOrderedFolders.push_back(catUuid);
    if (!thisSkipped && depth >= 1 && depth <= 3)
    {
        snap.orderedSourceFolders.push_back(catUuid);
    }

    const std::string curPath = snap.folders[catUuid].fullPath;
    for (const auto& ch : children)
    {
        collectSnapshotDFSOnMainThread(ch.uuid, curPath, depth + 1, skipDestUuid, thisSkipped, snap, visited);
    }
}

bool buildSnapshotOnMainThread(const InvUUID& destUuid, InventorySnapshot& outSnap)
{
    InvUUID rootUuid;
    if (!isFolderOrganizableOnMainThread(destUuid, &rootUuid)) return false;

    void* destCat = g_fnGetCategory(g_pInventory, &destUuid);
    if (!destCat) return false;

    outSnap = InventorySnapshot{};
    outSnap.rootUuid = rootUuid;
    outSnap.destUuid = destUuid;
    outSnap.destName = (destUuid == rootUuid) ? "My Inventory" : objName(destCat);

    // Build destination full path
    std::vector<std::string> parts;
    InvUUID cur = destUuid;
    for (int hop = 0; hop < 64 && !cur.isNull(); ++hop)
    {
        void* c = g_fnGetCategory(g_pInventory, &cur);
        if (!c) break;
        const InvUUID& par = objParentUUID(c);
        parts.push_back(par.isNull() ? "My Inventory" : objName(c));
        cur = par;
    }
    std::reverse(parts.begin(), parts.end());
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (i > 0) outSnap.destPath += "  \xE2\x96\xB8  "; // UTF-8 '▸'
        outSnap.destPath += parts[i];
    }

    std::unordered_set<InvUUID, InvUUIDHash> visited;
    InvUUID skipSubtree = (destUuid == rootUuid) ? InvUUID{} : destUuid;
    collectSnapshotDFSOnMainThread(rootUuid, "", 0, skipSubtree, false, outSnap, visited);
    return true;
}

// Execute up to 35 queued moves per main-thread tick so large reorganizations never
// stall a viewer frame or overflow Second Life's UDP reliable packet buffer.
void processMoveBatchOnMainThread(HWND mainHwnd)
{
    constexpr size_t kBatchSize = 35;

    std::vector<MoveCommand> batch;
    InvUUID destUuid;
    size_t progressCur = 0;
    size_t progressTot = 0;
    bool   finished    = false;

    {
        std::lock_guard<std::mutex> lk(g_stateMutex);
        destUuid    = g_moveDestUuid;
        progressTot = g_moveQueue.size();
        while (g_moveIndex < g_moveQueue.size() && batch.size() < kBatchSize)
        {
            batch.push_back(g_moveQueue[g_moveIndex++]);
        }
        progressCur = g_moveIndex;
        finished    = (g_moveIndex >= g_moveQueue.size());
    }

    if (!batch.empty() && g_pInventory && g_fnGetCategory(g_pInventory, &destUuid))
    {
        alignas(8) uint8_t deferGuard[16]{};
        if (g_fnDeferredMoveCtor) g_fnDeferredMoveCtor(deferGuard, "inventory_organizer");

        int batchMoved   = 0;
        int batchSkipped = 0;

        for (const auto& cmd : batch)
        {
            if (cmd.isFolder)
            {
                void* cat = g_fnGetCategory(g_pInventory, &cmd.uuid);
                if (!cat ||
                    cmd.uuid == destUuid ||
                    objParentUUID(cat) == destUuid ||
                    !isMovableUserFolderType(catPreferredType(cat)) ||
                    isAncestorOrEqualOnMainThread(cmd.uuid, destUuid))
                {
                    ++batchSkipped;
                    continue;
                }
                g_fnChangeCategoryParent(g_pInventory, cat, &destUuid, false);
                ++batchMoved;
            }
            else
            {
                // Locate live LLViewerInventoryItem* in its parent category
                MsvcPtrVector* catVec  = nullptr;
                MsvcPtrVector* itemVec = nullptr;
                g_fnGetDirectDescendentsOf(g_pInventory, &cmd.parentUuid, &catVec, &itemVec);
                void* foundItem = nullptr;
                if (itemVec && itemVec->first && itemVec->last >= itemVec->first)
                {
                    size_t n = static_cast<size_t>(itemVec->last - itemVec->first);
                    for (size_t i = 0; i < n; ++i)
                    {
                        void* itm = itemVec->first[i];
                        if (itm && objUUID(itm) == cmd.uuid)
                        {
                            foundItem = itm;
                            break;
                        }
                    }
                }
                if (!foundItem || objParentUUID(foundItem) == destUuid)
                {
                    ++batchSkipped;
                    continue;
                }
                g_fnChangeItemParent(g_pInventory, foundItem, &destUuid, false);
                ++batchMoved;
            }
        }

        if (g_fnDeferredMoveDtor && g_fnDeferredMoveCtor)
            g_fnDeferredMoveDtor(deferGuard);
        else if (g_fnNotifyObservers)
        {
            InvUUID nullId{};
            g_fnNotifyObservers(g_pInventory, &nullId);
        }

        std::lock_guard<std::mutex> lk(g_stateMutex);
        g_movedCount   += batchMoved;
        g_skippedCount += batchSkipped;
    }

    HWND ui = g_uiHwnd.load();
    if (!finished)
    {
        if (ui) PostMessageW(ui, WM_ORG_UI_MOVE_PROG, static_cast<WPARAM>(progressCur), static_cast<LPARAM>(progressTot));
        SetTimer(mainHwnd, 1, 25, nullptr);
    }
    else
    {
        KillTimer(mainHwnd, 1);
        int finalMoved = 0, finalSkipped = 0;
        InvUUID snapDest;
        {
            std::lock_guard<std::mutex> lk(g_stateMutex);
            finalMoved   = g_movedCount;
            finalSkipped = g_skippedCount;
            snapDest     = g_activeDestUuid;
            g_moveQueue.clear();
            g_moveIndex = 0;
        }

        // Capture a fresh post-move snapshot so the UI immediately reflects moved items/folders
        InventorySnapshot fresh;
        if (buildSnapshotOnMainThread(snapDest, fresh))
        {
            std::lock_guard<std::mutex> lk(g_stateMutex);
            g_latestSnapshot = std::move(fresh);
        }
        if (ui) PostMessageW(ui, WM_ORG_UI_MOVE_DONE, static_cast<WPARAM>(finalMoved), static_cast<LPARAM>(finalSkipped));
    }
}

// Helper on MAIN THREAD: locate direct child category of parentId matching folderName
InvUUID findDirectChildFolderOnMainThread(const InvUUID& parentId, const std::string& folderName)
{
    if (!g_pInventory || !g_fnGetDirectDescendentsOf || parentId.isNull()) return {};
    MsvcPtrVector* catVec  = nullptr;
    MsvcPtrVector* itemVec = nullptr;
    g_fnGetDirectDescendentsOf(g_pInventory, &parentId, &catVec, &itemVec);
    if (!catVec || !catVec->first || catVec->last < catVec->first) return {};

    size_t n = static_cast<size_t>(catVec->last - catVec->first);
    InvUUID ciFallback{};
    for (size_t i = 0; i < n; ++i)
    {
        void* c = catVec->first[i];
        if (!c) continue;
        std::string nm = objName(c);
        if (nm == folderName) return objUUID(c);
        if (ciFallback.isNull() && _stricmp(nm.c_str(), folderName.c_str()) == 0)
            ciFallback = objUUID(c);
    }
    return ciFallback;
}

// Helper on MAIN THREAD: locate live item by UUID across its recorded parent (or fallback scan if moved earlier in script)
void* findLiveItemOnMainThread(const InvUUID& itemUuid, const InvUUID& hintParentUuid)
{
    auto scanParent = [&](const InvUUID& pid) -> void* {
        if (pid.isNull()) return nullptr;
        MsvcPtrVector* catVec  = nullptr;
        MsvcPtrVector* itemVec = nullptr;
        g_fnGetDirectDescendentsOf(g_pInventory, &pid, &catVec, &itemVec);
        if (itemVec && itemVec->first && itemVec->last >= itemVec->first)
        {
            size_t n = static_cast<size_t>(itemVec->last - itemVec->first);
            for (size_t i = 0; i < n; ++i)
            {
                void* itm = itemVec->first[i];
                if (itm && objUUID(itm) == itemUuid) return itm;
            }
        }
        return nullptr;
    };

    if (void* hit = scanParent(hintParentUuid)) return hit;

    // Fallback: check any folders created/touched during this script
    for (const auto& kv : g_scriptPathMap)
    {
        if (void* hit = scanParent(kv.second)) return hit;
    }
    return nullptr;
}

void postScriptProgress(const std::wstring& txt)
{
    {
        std::lock_guard<std::mutex> lk(g_stateMutex);
        g_scriptProgText = txt;
    }
    if (HWND ui = g_uiHwnd.load())
        PostMessageW(ui, WM_ORG_UI_SCRIPT_PROG, 0, 0);
}

void finishScriptRunOnMainThread(HWND mainHwnd)
{
    KillTimer(mainHwnd, 2);
    g_scriptWaitingMkdir = false;
    InvUUID snapDest;
    {
        std::lock_guard<std::mutex> lk(g_stateMutex);
        snapDest = g_activeDestUuid;
        g_scriptQueue.clear();
        g_scriptIndex = 0;
        g_scriptPathMap.clear();
    }

    InventorySnapshot fresh;
    if (buildSnapshotOnMainThread(snapDest, fresh))
    {
        std::lock_guard<std::mutex> lk(g_stateMutex);
        g_latestSnapshot = std::move(fresh);
    }
    if (HWND ui = g_uiHwnd.load())
        PostMessageW(ui, WM_ORG_UI_SCRIPT_DONE, 0, 0);
}

// Main-thread batched script executor:
// - MKDIR steps create 1 folder at a time via LLInventoryModel::createNewCategory and poll until AISv3 inserts it.
// - Consecutive MOVE / TRASH steps batch up to 35 per tick inside DeferredMove so SL UDP/AIS never stalls.
void processScriptBatchOnMainThread(HWND mainHwnd)
{
    if (!g_pInventory || !g_fnGetCategory)
    {
        finishScriptRunOnMainThread(mainHwnd);
        return;
    }

    // 1. If we are waiting for an async AISv3 createNewCategory to land in gInventory, check it first.
    if (g_scriptWaitingMkdir)
    {
        InvUUID found = findDirectChildFolderOnMainThread(g_scriptWaitParent, g_scriptWaitName);
        if (!found.isNull())
        {
            g_scriptPathMap[g_scriptWaitNormPath] = found;
            g_scriptWaitingMkdir = false;
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                g_scriptSummary.created++;
            }
            ++g_scriptIndex;
        }
        else if (GetTickCount64() - g_scriptWaitStartMs >= 10000ULL)
        {
            orgLog(0, "[InvOrganizer] Script MKDIR timed out waiting for Second Life server.");
            g_scriptWaitingMkdir = false;
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                g_scriptSummary.failed++;
            }
            ++g_scriptIndex;
        }
        else
        {
            SetTimer(mainHwnd, 2, 75, nullptr);
            return;
        }
    }

    // 2. Check completion
    if (g_scriptIndex >= g_scriptQueue.size())
    {
        finishScriptRunOnMainThread(mainHwnd);
        return;
    }

    // 3. Process next step(s): if MKDIR, handle 1 MKDIR; if MOVE/TRASH, batch up to 35 consecutive moves.
    const ScriptAction& nextAct = g_scriptQueue[g_scriptIndex];
    if (nextAct.op == ScriptOp::MKDIR)
    {
        InvUUID parentUuid = nextAct.srcParentUuid; // Pre-resolved if parent already existed at parse time
        if (parentUuid.isNull() && !nextAct.parentNormPath.empty())
        {
            auto it = g_scriptPathMap.find(nextAct.parentNormPath);
            if (it != g_scriptPathMap.end()) parentUuid = it->second;
        }
        if (parentUuid.isNull() || !g_fnGetCategory(g_pInventory, &parentUuid))
        {
            std::lock_guard<std::mutex> lk(g_stateMutex);
            g_scriptSummary.failed++;
            ++g_scriptIndex;
            SetTimer(mainHwnd, 2, 25, nullptr);
            return;
        }

        // Check if folder already exists right now (e.g. created earlier or by user)
        InvUUID existing = findDirectChildFolderOnMainThread(parentUuid, nextAct.newFolderName);
        if (!existing.isNull())
        {
            g_scriptPathMap[nextAct.destNormPath] = existing;
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                g_scriptSummary.skipped++;
            }
            ++g_scriptIndex;
            SetTimer(mainHwnd, 2, 25, nullptr);
            return;
        }

        if (!g_fnCreateNewCategory)
        {
            orgLog(0, "[InvOrganizer] Cannot run MKDIR: createNewCategory not resolved.");
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                g_scriptSummary.failed++;
            }
            ++g_scriptIndex;
            SetTimer(mainHwnd, 2, 25, nullptr);
            return;
        }

        wchar_t msg[256];
        std::swprintf(msg, 256, L"Creating folder (%zu / %zu): %ls...",
                      g_scriptIndex + 1, g_scriptQueue.size(), utf8ToWide(nextAct.colTarget).c_str());
        postScriptProgress(msg);

        MsvcStdString slName = makeReadOnlySLString(nextAct.newFolderName);
        alignas(16) uint8_t emptyCb[64]{}; // boost::function vtable == nullptr -> empty no-op
        InvUUID nullThumb{};
        int32_t outAdm[4]{};
        g_fnCreateNewCategory(g_pInventory, outAdm, &parentUuid, FT_NONE, &slName, emptyCb, &nullThumb, 0);

        g_scriptWaitingMkdir = true;
        g_scriptWaitStartMs  = GetTickCount64();
        g_scriptWaitParent   = parentUuid;
        g_scriptWaitName     = nextAct.newFolderName;
        g_scriptWaitNormPath = nextAct.destNormPath;
        SetTimer(mainHwnd, 2, 75, nullptr);
        return;
    }

    // Batch up to 35 consecutive MOVE / TRASH actions
    constexpr size_t kBatchSize = 35;
    size_t batchEnd = g_scriptIndex;
    while (batchEnd < g_scriptQueue.size() &&
           (batchEnd - g_scriptIndex) < kBatchSize &&
           (g_scriptQueue[batchEnd].op == ScriptOp::MOVE || g_scriptQueue[batchEnd].op == ScriptOp::TRASH))
    {
        ++batchEnd;
    }

    alignas(8) uint8_t deferGuard[16]{};
    if (g_fnDeferredMoveCtor) g_fnDeferredMoveCtor(deferGuard, "inventory_organizer_script");

    int bMoved = 0, bTrashed = 0, bSkipped = 0, bFailed = 0;

    for (size_t i = g_scriptIndex; i < batchEnd; ++i)
    {
        const ScriptAction& cmd = g_scriptQueue[i];
        InvUUID destUuid = cmd.destUuid;
        if (destUuid.isNull() && !cmd.destNormPath.empty())
        {
            auto it = g_scriptPathMap.find(cmd.destNormPath);
            if (it != g_scriptPathMap.end()) destUuid = it->second;
        }

        if (destUuid.isNull() || !g_fnGetCategory(g_pInventory, &destUuid))
        {
            ++bFailed;
            continue;
        }

        if (cmd.isFolder)
        {
            void* cat = g_fnGetCategory(g_pInventory, &cmd.srcUuid);
            if (!cat ||
                cmd.srcUuid == destUuid ||
                objParentUUID(cat) == destUuid ||
                !isMovableUserFolderType(catPreferredType(cat)) ||
                isAncestorOrEqualOnMainThread(cmd.srcUuid, destUuid))
            {
                ++bSkipped;
                continue;
            }
            g_fnChangeCategoryParent(g_pInventory, cat, &destUuid, false);
            if (cmd.op == ScriptOp::TRASH) ++bTrashed;
            else ++bMoved;
        }
        else
        {
            void* itm = findLiveItemOnMainThread(cmd.srcUuid, cmd.srcParentUuid);
            if (!itm || objParentUUID(itm) == destUuid)
            {
                ++bSkipped;
                continue;
            }
            g_fnChangeItemParent(g_pInventory, itm, &destUuid, false);
            if (cmd.op == ScriptOp::TRASH) ++bTrashed;
            else ++bMoved;
        }
    }

    if (g_fnDeferredMoveDtor && g_fnDeferredMoveCtor)
        g_fnDeferredMoveDtor(deferGuard);
    else if (g_fnNotifyObservers)
    {
        InvUUID nullId{};
        g_fnNotifyObservers(g_pInventory, &nullId);
    }

    g_scriptIndex = batchEnd;
    {
        std::lock_guard<std::mutex> lk(g_stateMutex);
        g_scriptSummary.moved   += bMoved;
        g_scriptSummary.trashed += bTrashed;
        g_scriptSummary.skipped += bSkipped;
        g_scriptSummary.failed  += bFailed;
    }

    if (g_scriptIndex < g_scriptQueue.size())
    {
        wchar_t msg[128];
        std::swprintf(msg, 128, L"Executing script... (%zu / %zu)", g_scriptIndex, g_scriptQueue.size());
        postScriptProgress(msg);
        SetTimer(mainHwnd, 2, 25, nullptr);
    }
    else
    {
        finishScriptRunOnMainThread(mainHwnd);
    }
}

LRESULT CALLBACK MainPumpWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
        case WM_ORG_MAIN_SNAPSHOT:
        {
            InvUUID dest;
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                dest = g_activeDestUuid;
            }
            InventorySnapshot snap;
            if (buildSnapshotOnMainThread(dest, snap))
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                g_latestSnapshot = std::move(snap);
            }
            if (HWND ui = g_uiHwnd.load())
                PostMessageW(ui, WM_ORG_UI_SNAP_READY, 0, 0);
            return 0;
        }
        case WM_ORG_MAIN_START_MOVE:
            processMoveBatchOnMainThread(hwnd);
            return 0;

        case WM_ORG_MAIN_START_SCRIPT:
            processScriptBatchOnMainThread(hwnd);
            return 0;

        case WM_TIMER:
            if (wParam == 1) processMoveBatchOnMainThread(hwnd);
            else if (wParam == 2) processScriptBatchOnMainThread(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ensureMainThreadPump()
{
    if (g_mainPumpHwnd.load()) return;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = MainPumpWndProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SlipstreamInvOrgMainPump";
    RegisterClassExW(&wc);

    HWND h = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    g_mainPumpHwnd.store(h);
}

// -----------------------------------------------------------------------------
// Organizer UI Thread (Dark-Themed Win32 Window)
// -----------------------------------------------------------------------------
enum OrganizerTab : int
{
    TAB_FILTER = 0,
    TAB_SCRIPT = 1,
};

enum CtrlId : int
{
    IDC_MODE_COMBO        = 1001,
    IDC_PHRASE_EDIT       = 1002,
    IDC_CHK_RECURSIVE     = 1003,
    IDC_CHK_CASE_INS      = 1004,
    IDC_BTN_SRC_ALL       = 1005,
    IDC_BTN_SRC_NONE      = 1006,
    IDC_BTN_REFRESH       = 1007,
    IDC_LV_SOURCES        = 1008,
    IDC_BTN_PREV_ALL      = 1009,
    IDC_BTN_PREV_NONE     = 1010,
    IDC_LV_PREVIEW        = 1011,
    IDC_BTN_MOVE          = 1012,
    IDC_BTN_CLOSE         = 1013,

    // Tabs + Scripted Input controls
    IDC_TAB_FILTER        = 1020,
    IDC_TAB_SCRIPT        = 1021,
    IDC_BTN_SCR_COPY_DIRS = 1022,
    IDC_BTN_SCR_COPY_ALL  = 1023,
    IDC_CHK_SCR_WHOLE_INV = 1024,
    IDC_BTN_SCR_PASTE     = 1025,
    IDC_BTN_SCR_CLEAR     = 1026,
    IDC_BTN_SCR_REFRESH   = 1027,
    IDC_BTN_SCR_HELP      = 1028,
    IDC_EDIT_SCRIPT       = 1029,
    IDC_BTN_SCR_ALL       = 1030,
    IDC_BTN_SCR_NONE      = 1031,
    IDC_BTN_SCR_PARSE     = 1032,
    IDC_LV_SCR_PREVIEW    = 1033,
};

constexpr UINT_PTR TIMER_DEBOUNCE_PREVIEW = 10;
constexpr UINT_PTR TIMER_FETCH_POLL       = 11;
constexpr UINT_PTR TIMER_FOREGROUND_SYNC  = 12;
constexpr UINT_PTR TIMER_DEBOUNCE_SCRIPT  = 13;

struct SourceRow
{
    InvUUID     uuid;
    InvUUID     parentUuid;
    bool        isLooseRootOnly = false;
    bool        isRlvFolder     = false;
    int         depth           = 0;
    std::string label;
};

struct OrganizerUI
{
    HWND hWnd          = nullptr;
    HWND hLblDestTitle = nullptr;
    HWND hLblDestPath  = nullptr;

    // Mode tabs
    HWND hTabFilter    = nullptr;
    HWND hTabScript    = nullptr;

    // Filter & Match controls
    HWND hLblMode      = nullptr;
    HWND hComboMode    = nullptr;
    HWND hLblPhrase    = nullptr;
    HWND hEditPhrase   = nullptr;
    HWND hChkRecursive = nullptr;
    HWND hChkCaseIns   = nullptr;

    HWND hLblSrcHeader = nullptr;
    HWND hBtnSrcAll    = nullptr;
    HWND hBtnSrcNone   = nullptr;
    HWND hBtnRefresh   = nullptr;
    HWND hLvSources    = nullptr;
    HWND hHdrSources   = nullptr;

    HWND hLblPrevHdr   = nullptr;
    HWND hBtnPrevAll   = nullptr;
    HWND hBtnPrevNone  = nullptr;
    HWND hLvPreview    = nullptr;
    HWND hHdrPreview   = nullptr;

    // Scripted Input controls
    HWND hBtnScrCopyDirs = nullptr;
    HWND hBtnScrCopyAll  = nullptr;
    HWND hChkScrWholeInv = nullptr;
    HWND hBtnScrPaste    = nullptr;
    HWND hBtnScrClear    = nullptr;
    HWND hBtnScrRefresh  = nullptr;
    HWND hBtnScrHelp     = nullptr;
    HWND hLblScrInHdr    = nullptr;
    HWND hEditScript     = nullptr;
    HWND hLblScrPrevHdr  = nullptr;
    HWND hBtnScrAll      = nullptr;
    HWND hBtnScrNone     = nullptr;
    HWND hBtnScrParse    = nullptr;
    HWND hLvScrPreview   = nullptr;
    HWND hHdrScrPreview  = nullptr;

    HWND hLblStatus    = nullptr;
    HWND hBtnMove      = nullptr;
    HWND hBtnClose     = nullptr;

    HFONT  hFontReg    = nullptr;
    HFONT  hFontBold   = nullptr;
    HFONT  hFontMono   = nullptr;
    HBRUSH hBrBg       = nullptr;
    HBRUSH hBrPanel    = nullptr;
    HBRUSH hBrBanner   = nullptr;

    OrganizerTab              activeTab = TAB_FILTER;
    InventorySnapshot         snap;
    std::vector<SourceRow>    sourceRows;
    std::vector<PreviewMatch> previewMatches;
    std::vector<ScriptAction> scriptActions;
    bool                      updatingChecks = false;
    bool                      moveInProgress = false;
    bool                      isTopmost      = false;
};

OrganizerUI* g_ui = nullptr;

// Helper to test if ancestorId is an ancestor of folderId using the local snapshot
bool isSnapAncestor(const InventorySnapshot& snap, const InvUUID& ancestorId, const InvUUID& folderId)
{
    if (ancestorId == folderId) return true;
    InvUUID cur = folderId;
    for (int hop = 0; hop < 64 && !cur.isNull(); ++hop)
    {
        auto it = snap.folders.find(cur);
        if (it == snap.folders.end()) return false;
        if (it->second.parentUuid == ancestorId) return true;
        cur = it->second.parentUuid;
    }
    return false;
}

void setStatusText(OrganizerUI* ui, const std::wstring& txt)
{
    if (ui && ui->hLblStatus) SetWindowTextW(ui->hLblStatus, txt.c_str());
}

void updateMoveButtonLabel(OrganizerUI* ui)
{
    if (!ui || !ui->hBtnMove) return;

    if (ui->activeTab == TAB_SCRIPT)
    {
        int total = ui->hLvScrPreview ? ListView_GetItemCount(ui->hLvScrPreview) : 0;
        int checked = 0;
        for (int i = 0; i < total && i < static_cast<int>(ui->scriptActions.size()); ++i)
        {
            if (ui->scriptActions[i].executable && ListView_GetCheckState(ui->hLvScrPreview, i))
                ++checked;
        }
        wchar_t buf[64];
        if (checked > 0)
            std::swprintf(buf, 64, L"Run Script (%d)", checked);
        else
            std::swprintf(buf, 64, L"Run Script");
        SetWindowTextW(ui->hBtnMove, buf);
        EnableWindow(ui->hBtnMove, (!ui->moveInProgress && checked > 0) ? TRUE : FALSE);
        InvalidateRect(ui->hBtnMove, nullptr, TRUE);
        return;
    }

    if (!ui->hLvPreview) return;
    int total = ListView_GetItemCount(ui->hLvPreview);
    int checked = 0;
    for (int i = 0; i < total; ++i)
    {
        if (ListView_GetCheckState(ui->hLvPreview, i)) ++checked;
    }
    wchar_t buf[64];
    if (checked > 0)
        std::swprintf(buf, 64, L"Move Selected (%d)", checked);
    else
        std::swprintf(buf, 64, L"Move Selected");
    SetWindowTextW(ui->hBtnMove, buf);
    EnableWindow(ui->hBtnMove, (!ui->moveInProgress && checked > 0) ? TRUE : FALSE);
    InvalidateRect(ui->hBtnMove, nullptr, TRUE);
}

// -----------------------------------------------------------------------------
// Scripted Input: Helpers, Tree Export, Parser & Preview
// -----------------------------------------------------------------------------
std::string trimAscii(std::string_view sv)
{
    size_t a = 0;
    while (a < sv.size() && (sv[a] == ' ' || sv[a] == '\t' || sv[a] == '\r' || sv[a] == '\n')) ++a;
    size_t b = sv.size();
    while (b > a && (sv[b - 1] == ' ' || sv[b - 1] == '\t' || sv[b - 1] == '\r' || sv[b - 1] == '\n')) --b;
    return std::string(sv.substr(a, b - a));
}

std::string stripQuotes(std::string s)
{
    s = trimAscii(s);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\'')))
    {
        s = s.substr(1, s.size() - 2);
    }
    return trimAscii(s);
}

std::string toLowerAsciiUtf8(const std::string& s)
{
    return wideToUtf8(toLowerWide(utf8ToWide(s)));
}

int hexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parseUuidString(std::string_view sv, InvUUID& out)
{
    std::string s = stripQuotes(std::string(sv));
    if (s.size() != 36) return false;
    if (s[8] != '-' || s[13] != '-' || s[18] != '-' || s[23] != '-') return false;

    static const int kPos[16] = { 0,2,4,6, 9,11, 14,16, 19,21, 24,26,28,30,32,34 };
    InvUUID tmp{};
    for (int i = 0; i < 16; ++i)
    {
        int hi = hexVal(s[kPos[i]]);
        int lo = hexVal(s[kPos[i] + 1]);
        if (hi < 0 || lo < 0) return false;
        tmp.b[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    out = tmp;
    return true;
}

// Split an inventory path like "My Inventory / Clothing / Shoes" or "./Shoes" into clean segments
std::vector<std::string> splitPathSegments(const std::string& raw, const std::vector<std::string>& baseDestSegments)
{
    std::string s = stripQuotes(raw);
    // Normalize UTF-8 '▸' (\xE2\x96\xB8) and backslashes to '/'
    std::string norm;
    norm.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (i + 2 < s.size() &&
            static_cast<uint8_t>(s[i]) == 0xE2 &&
            static_cast<uint8_t>(s[i + 1]) == 0x96 &&
            static_cast<uint8_t>(s[i + 2]) == 0xB8)
        {
            norm.push_back('/');
            i += 2;
        }
        else if (s[i] == '\\')
        {
            norm.push_back('/');
        }
        else
        {
            norm.push_back(s[i]);
        }
    }

    std::vector<std::string> segs;
    size_t start = 0;
    while (start <= norm.size())
    {
        size_t slash = norm.find('/', start);
        std::string part = trimAscii(slash == std::string::npos ? norm.substr(start) : norm.substr(start, slash - start));
        if (!part.empty()) segs.push_back(part);
        if (slash == std::string::npos) break;
        start = slash + 1;
    }

    if (segs.empty()) return segs;

    // Leading "." expands to currently-opened Organizer target folder
    if (segs[0] == ".")
    {
        std::vector<std::string> expanded = baseDestSegments;
        for (size_t i = 1; i < segs.size(); ++i) expanded.push_back(segs[i]);
        return expanded;
    }

    // Optional leading "My Inventory" is stripped so paths normalize relative to My Inventory root
    if (_stricmp(segs[0].c_str(), "My Inventory") == 0)
    {
        segs.erase(segs.begin());
    }
    return segs;
}

std::string joinSegmentsDisplay(const std::vector<std::string>& segs, size_t count)
{
    std::string out;
    for (size_t i = 0; i < count && i < segs.size(); ++i)
    {
        if (i > 0) out += " / ";
        out += segs[i];
    }
    return out.empty() ? "My Inventory" : out;
}

std::string joinSegmentsNorm(const std::vector<std::string>& segs, size_t count)
{
    std::string out;
    for (size_t i = 0; i < count && i < segs.size(); ++i)
    {
        if (i > 0) out += '/';
        out += toLowerAsciiUtf8(segs[i]);
    }
    return out;
}

std::vector<std::string> getFolderSegmentsFromSnap(const InventorySnapshot& snap, const InvUUID& folderId)
{
    std::vector<std::string> segs;
    InvUUID cur = folderId;
    for (int hop = 0; hop < 64 && !cur.isNull(); ++hop)
    {
        if (cur == snap.rootUuid) break;
        auto it = snap.folders.find(cur);
        if (it == snap.folders.end()) break;
        segs.push_back(it->second.name);
        cur = it->second.parentUuid;
    }
    std::reverse(segs.begin(), segs.end());
    return segs;
}

bool copyWideTextToClipboard(HWND owner, const std::wstring& wtext)
{
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    size_t bytes = (wtext.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem)
    {
        CloseClipboard();
        return false;
    }
    void* ptr = GlobalLock(hMem);
    if (ptr)
    {
        std::memcpy(ptr, wtext.c_str(), bytes);
        GlobalUnlock(hMem);
        SetClipboardData(CF_UNICODETEXT, hMem);
    }
    else
    {
        GlobalFree(hMem);
    }
    CloseClipboard();
    return true;
}

std::wstring readWideTextFromClipboard(HWND owner)
{
    std::wstring out;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return out;
    if (!OpenClipboard(owner)) return out;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData)
    {
        const wchar_t* psz = static_cast<const wchar_t*>(GlobalLock(hData));
        if (psz)
        {
            out = psz;
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return out;
}

void exportInventoryTreeToClipboard(OrganizerUI* ui, bool includeItems)
{
    if (!ui) return;
    bool wholeInv = (SendMessageW(ui->hChkScrWholeInv, BM_GETCHECK, 0, 0) == BST_CHECKED) ||
                    (ui->snap.destUuid == ui->snap.rootUuid);
    InvUUID scopeRoot = wholeInv ? ui->snap.rootUuid : ui->snap.destUuid;

    std::string scopeLabel = wholeInv ? "My Inventory" : joinSegmentsDisplay(getFolderSegmentsFromSnap(ui->snap, scopeRoot), 64);

    std::string out;
    out.reserve(includeItems ? 262144 : 32768);
    out += "# Slipstream Inventory Tree Export — Scope: " + scopeLabel + "\r\n";
    out += "# Format:  F <uuid> | <path>   (folders)\r\n";
    if (includeItems)
        out += "#          I <uuid> | <type> | <path>   (items)\r\n";
    out += "#\r\n";
    out += "# Return sorting actions in this exact plain-text script format (1 action per line):\r\n";
    out += "#   MKDIR <folder / subfolder>\r\n";
    out += "#   MOVE <source_uuid_or_path> -> <dest_folder_path_or_uuid>\r\n";
    out += "#   TRASH <source_uuid_or_path>\r\n";
    out += "# (Missing destination folders in MOVE are auto-created; lines starting with # are comments.)\r\n\r\n";

    size_t folderCount = 0;
    size_t itemCount   = 0;

    for (const auto& fid : ui->snap.allOrderedFolders)
    {
        if (!wholeInv && !isSnapAncestor(ui->snap, scopeRoot, fid)) continue;
        auto it = ui->snap.folders.find(fid);
        if (it == ui->snap.folders.end()) continue;
        const SnapFolder& sf = it->second;

        auto segs = getFolderSegmentsFromSnap(ui->snap, fid);
        std::string relPath = joinSegmentsDisplay(segs, segs.size());

        if (fid != ui->snap.rootUuid)
        {
            out += "F ";
            out += fid.toString();
            out += " | ";
            out += relPath;
            if (!isMovableUserFolderType(sf.preferredType))
                out += " [SYSTEM]";
            out += "\r\n";
            ++folderCount;
        }

        if (includeItems)
        {
            for (const auto& itm : sf.items)
            {
                out += "I ";
                out += itm.uuid.toString();
                out += " | ";
                out += assetTypeLabel(itm.assetType);
                out += " | ";
                if (fid != ui->snap.rootUuid)
                {
                    out += relPath;
                    out += " / ";
                }
                out += itm.name;
                out += "\r\n";
                ++itemCount;
            }
        }
    }

    if (copyWideTextToClipboard(ui->hWnd, utf8ToWide(out)))
    {
        wchar_t msg[256];
        if (includeItems)
            std::swprintf(msg, 256, L"Copied %zu folder(s) & %zu item(s) from \"%ls\" to clipboard! Paste into an external tool/AI.",
                          folderCount, itemCount, utf8ToWide(scopeLabel).c_str());
        else
            std::swprintf(msg, 256, L"Copied %zu folder(s) from \"%ls\" to clipboard! Paste into an external tool/AI.",
                          folderCount, utf8ToWide(scopeLabel).c_str());
        setStatusText(ui, msg);
    }
    else
    {
        setStatusText(ui, L"Failed to open Windows clipboard.");
    }
}

void recomputeScriptPreview(OrganizerUI* ui)
{
    if (!ui || !ui->hEditScript || !ui->hLvScrPreview) return;

    int len = GetWindowTextLengthW(ui->hEditScript);
    std::wstring wScript;
    if (len > 0)
    {
        wScript.resize(static_cast<size_t>(len) + 1);
        int got = GetWindowTextW(ui->hEditScript, wScript.data(), len + 1);
        wScript.resize(static_cast<size_t>(std::max(0, got)));
    }
    std::string scriptUtf8 = wideToUtf8(wScript);

    ui->scriptActions.clear();

    // Build lookup indexes from live InventorySnapshot
    const auto baseDestSegs = getFolderSegmentsFromSnap(ui->snap, ui->snap.destUuid);

    std::unordered_map<std::string, InvUUID> folderByNormPath;
    std::unordered_map<InvUUID, std::string, InvUUIDHash> folderNormPathByUuid;
    std::unordered_map<InvUUID, const SnapItem*, InvUUIDHash> itemByUuid;
    std::unordered_map<std::string, const SnapItem*> itemByNormPath;

    folderByNormPath[""] = ui->snap.rootUuid;
    folderNormPathByUuid[ui->snap.rootUuid] = "";

    for (const auto& fid : ui->snap.allOrderedFolders)
    {
        auto it = ui->snap.folders.find(fid);
        if (it == ui->snap.folders.end()) continue;
        const SnapFolder& sf = it->second;

        auto segs = getFolderSegmentsFromSnap(ui->snap, fid);
        std::string normPath = joinSegmentsNorm(segs, segs.size());
        if (folderByNormPath.find(normPath) == folderByNormPath.end())
            folderByNormPath[normPath] = fid;
        folderNormPathByUuid[fid] = normPath;

        for (const auto& itm : sf.items)
        {
            itemByUuid[itm.uuid] = &itm;
            std::string itemNorm = normPath.empty()
                ? toLowerAsciiUtf8(itm.name)
                : (normPath + "/" + toLowerAsciiUtf8(itm.name));
            if (itemByNormPath.find(itemNorm) == itemByNormPath.end())
                itemByNormPath[itemNorm] = &itm;
        }
    }

    // Track folders planned to be created by MKDIR so later nested MKDIRs and MOVEs can target them
    std::unordered_set<std::string> plannedMkdirPaths;

    auto ensureFolderChain = [&](int lineNum, const std::vector<std::string>& segs, bool explicitMkdir) -> std::string
    {
        if (segs.empty()) return "";
        std::string finalNorm = joinSegmentsNorm(segs, segs.size());
        if (folderByNormPath.count(finalNorm))
        {
            if (explicitMkdir)
            {
                ScriptAction a;
                a.lineNumber = lineNum;
                a.op         = ScriptOp::SKIP;
                a.colAction  = "SKIP";
                a.colTarget  = joinSegmentsDisplay(segs, segs.size());
                a.colDetails = "Folder already exists";
                a.executable = false;
                ui->scriptActions.push_back(std::move(a));
            }
            return finalNorm;
        }
        if (plannedMkdirPaths.count(finalNorm))
        {
            return finalNorm;
        }

        // Emit missing ancestor folders top-down
        for (size_t depth = 1; depth <= segs.size(); ++depth)
        {
            std::string curNorm = joinSegmentsNorm(segs, depth);
            if (folderByNormPath.count(curNorm) || plannedMkdirPaths.count(curNorm))
                continue;

            std::string parNorm = joinSegmentsNorm(segs, depth - 1);
            ScriptAction mk;
            mk.lineNumber     = lineNum;
            mk.op             = ScriptOp::MKDIR;
            mk.parentNormPath = parNorm;
            mk.newFolderName  = segs[depth - 1];
            mk.destNormPath   = curNorm;
            if (auto pit = folderByNormPath.find(parNorm); pit != folderByNormPath.end())
                mk.srcParentUuid = pit->second;

            mk.colAction  = "MKDIR";
            mk.colTarget  = joinSegmentsDisplay(segs, depth);
            mk.colDetails = explicitMkdir ? "Create new folder" : "Auto-create destination folder";
            mk.executable = (g_fnCreateNewCategory != nullptr);
            if (!mk.executable)
            {
                mk.op         = ScriptOp::ERR;
                mk.colAction  = "ERROR";
                mk.colDetails = "createNewCategory unavailable in this viewer build";
            }
            plannedMkdirPaths.insert(curNorm);
            ui->scriptActions.push_back(std::move(mk));
        }
        return finalNorm;
    };

    // Split text into lines
    size_t pos = 0;
    int lineNum = 0;
    int cntMkdir = 0, cntMove = 0, cntTrash = 0, cntSkip = 0, cntErr = 0;

    while (pos <= scriptUtf8.size())
    {
        size_t nl = scriptUtf8.find('\n', pos);
        std::string rawLine = (nl == std::string::npos)
            ? scriptUtf8.substr(pos)
            : scriptUtf8.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? (scriptUtf8.size() + 1) : (nl + 1);
        ++lineNum;

        std::string line = trimAscii(rawLine);
        if (line.empty()) continue;
        if (line[0] == '#' || (line.size() >= 2 && line[0] == '/' && line[1] == '/')) continue;
        if (line.size() >= 3 && line[0] == '`' && line[1] == '`' && line[2] == '`') continue; // Ignore Markdown code fences

        // Extract verb (first whitespace-delimited token)
        size_t sp = 0;
        while (sp < line.size() && line[sp] != ' ' && line[sp] != '\t') ++sp;
        std::string verb = toLowerAsciiUtf8(line.substr(0, sp));
        std::string rest = trimAscii(sp < line.size() ? line.substr(sp) : "");

        auto pushError = [&](const std::string& target, const std::string& reason)
        {
            ScriptAction err;
            err.lineNumber = lineNum;
            err.op         = ScriptOp::ERR;
            err.colAction  = "ERROR";
            err.colTarget  = target.empty() ? ("Line " + std::to_string(lineNum)) : target;
            err.colDetails = "Line " + std::to_string(lineNum) + ": " + reason;
            err.executable = false;
            ui->scriptActions.push_back(std::move(err));
        };

        if (verb == "mkdir" || verb == "create" || verb == "folder")
        {
            if (rest.empty())
            {
                pushError(line, "Missing folder path after MKDIR");
                continue;
            }
            auto segs = splitPathSegments(rest, baseDestSegs);
            if (segs.empty())
            {
                pushError(rest, "Invalid folder path");
                continue;
            }
            ensureFolderChain(lineNum, segs, true);
        }
        else if (verb == "move" || verb == "mv")
        {
            // Find separator: "->", "=>", "|", or "\t"
            size_t sepPos = std::string::npos;
            size_t sepLen = 0;
            if (auto p = rest.find("->"); p != std::string::npos)      { sepPos = p; sepLen = 2; }
            else if (auto p = rest.find("=>"); p != std::string::npos) { sepPos = p; sepLen = 2; }
            else if (auto p = rest.find('|'); p != std::string::npos)  { sepPos = p; sepLen = 1; }
            else if (auto p = rest.find('\t'); p != std::string::npos) { sepPos = p; sepLen = 1; }

            if (sepPos == std::string::npos)
            {
                pushError(rest, "Expected 'MOVE <source> -> <destination>'");
                continue;
            }

            std::string srcTok = stripQuotes(rest.substr(0, sepPos));
            std::string dstTok = stripQuotes(rest.substr(sepPos + sepLen));
            if (srcTok.empty() || dstTok.empty())
            {
                pushError(rest, "Source or destination is empty");
                continue;
            }

            // 1. Resolve source (UUID or path)
            bool srcIsFolder = false;
            InvUUID srcUuid{};
            InvUUID srcParentUuid{};
            std::string srcLabel;
            int32_t srcFolderType = FT_NONE;

            InvUUID parsedSrcId{};
            if (parseUuidString(srcTok, parsedSrcId))
            {
                if (auto fit = ui->snap.folders.find(parsedSrcId); fit != ui->snap.folders.end())
                {
                    srcIsFolder   = true;
                    srcUuid       = parsedSrcId;
                    srcParentUuid = fit->second.parentUuid;
                    srcFolderType = fit->second.preferredType;
                    srcLabel      = "\xF0\x9F\x93\x81 " + fit->second.name;
                }
                else if (auto iit = itemByUuid.find(parsedSrcId); iit != itemByUuid.end())
                {
                    srcIsFolder   = false;
                    srcUuid       = parsedSrcId;
                    srcParentUuid = iit->second->parentUuid;
                    srcLabel      = iit->second->name + " [" + assetTypeLabel(iit->second->assetType) + "]";
                }
                else
                {
                    pushError(srcTok, "Source UUID not found in inventory (try Refresh if still fetching)");
                    continue;
                }
            }
            else
            {
                auto segs = splitPathSegments(srcTok, baseDestSegs);
                std::string norm = joinSegmentsNorm(segs, segs.size());
                if (auto fit = folderByNormPath.find(norm); fit != folderByNormPath.end() && fit->second != ui->snap.rootUuid)
                {
                    const auto& sf = ui->snap.folders[fit->second];
                    srcIsFolder   = true;
                    srcUuid       = sf.uuid;
                    srcParentUuid = sf.parentUuid;
                    srcFolderType = sf.preferredType;
                    srcLabel      = "\xF0\x9F\x93\x81 " + joinSegmentsDisplay(segs, segs.size());
                }
                else if (auto iit = itemByNormPath.find(norm); iit != itemByNormPath.end())
                {
                    srcIsFolder   = false;
                    srcUuid       = iit->second->uuid;
                    srcParentUuid = iit->second->parentUuid;
                    srcLabel      = iit->second->name + " [" + assetTypeLabel(iit->second->assetType) + "]";
                }
                else
                {
                    pushError(srcTok, "Source path not found in inventory");
                    continue;
                }
            }

            if (srcIsFolder && !isMovableUserFolderType(srcFolderType))
            {
                pushError(srcLabel, "Cannot move protected Second Life system folder");
                continue;
            }

            // 2. Resolve destination (UUID, ".", or folder path — auto-creating missing folders!)
            InvUUID dstUuid{};
            std::string dstNormPath;
            std::string dstDisplay;

            InvUUID parsedDstId{};
            if (dstTok == ".")
            {
                dstUuid    = ui->snap.destUuid;
                dstDisplay = joinSegmentsDisplay(baseDestSegs, baseDestSegs.size());
            }
            else if (parseUuidString(dstTok, parsedDstId))
            {
                auto fit = ui->snap.folders.find(parsedDstId);
                if (fit == ui->snap.folders.end())
                {
                    pushError(dstTok, "Destination folder UUID not found");
                    continue;
                }
                dstUuid    = parsedDstId;
                auto dsegs = getFolderSegmentsFromSnap(ui->snap, dstUuid);
                dstDisplay = joinSegmentsDisplay(dsegs, dsegs.size());
            }
            else
            {
                auto dsegs = splitPathSegments(dstTok, baseDestSegs);
                dstDisplay = joinSegmentsDisplay(dsegs, dsegs.size());
                if (dsegs.empty())
                {
                    dstUuid = ui->snap.rootUuid;
                }
                else
                {
                    dstNormPath = ensureFolderChain(lineNum, dsegs, false);
                    if (auto fit = folderByNormPath.find(dstNormPath); fit != folderByNormPath.end())
                        dstUuid = fit->second;
                }
            }

            // Safety checks: cycle / already in destination
            if (srcIsFolder && !dstUuid.isNull() && isSnapAncestor(ui->snap, srcUuid, dstUuid))
            {
                pushError(srcLabel, "Cannot move a folder into itself or its own subfolder");
                continue;
            }
            if (srcIsFolder && dstUuid.isNull() && !dstNormPath.empty())
            {
                auto sit = folderNormPathByUuid.find(srcUuid);
                if (sit != folderNormPathByUuid.end() && !sit->second.empty())
                {
                    const std::string& sn = sit->second;
                    if (dstNormPath == sn || (dstNormPath.size() > sn.size() && dstNormPath.compare(0, sn.size(), sn) == 0 && dstNormPath[sn.size()] == '/'))
                    {
                        pushError(srcLabel, "Cannot move a folder into itself or its own subfolder");
                        continue;
                    }
                }
            }

            if (!dstUuid.isNull() && srcParentUuid == dstUuid)
            {
                ScriptAction sk;
                sk.lineNumber = lineNum;
                sk.op         = ScriptOp::SKIP;
                sk.colAction  = "SKIP";
                sk.colTarget  = srcLabel;
                sk.colDetails = "Already in " + dstDisplay;
                sk.executable = false;
                ui->scriptActions.push_back(std::move(sk));
                continue;
            }

            ScriptAction mv;
            mv.lineNumber    = lineNum;
            mv.op            = ScriptOp::MOVE;
            mv.isFolder      = srcIsFolder;
            mv.srcUuid       = srcUuid;
            mv.srcParentUuid = srcParentUuid;
            mv.destUuid      = dstUuid;
            mv.destNormPath  = dstNormPath;
            mv.colAction     = "MOVE";
            mv.colTarget     = srcLabel;
            mv.colDetails    = "\xE2\x86\x92 " + dstDisplay; // UTF-8 '→'
            mv.executable    = true;
            ui->scriptActions.push_back(std::move(mv));
        }
        else if (verb == "trash" || verb == "delete" || verb == "rm")
        {
            std::string srcTok = stripQuotes(rest);
            if (srcTok.empty())
            {
                pushError(line, "Missing UUID or path after TRASH");
                continue;
            }
            if (ui->snap.trashUuid.isNull())
            {
                pushError(srcTok, "Trash folder UUID unavailable");
                continue;
            }

            bool srcIsFolder = false;
            InvUUID srcUuid{};
            InvUUID srcParentUuid{};
            std::string srcLabel;
            int32_t srcFolderType = FT_NONE;

            InvUUID parsedSrcId{};
            if (parseUuidString(srcTok, parsedSrcId))
            {
                if (auto fit = ui->snap.folders.find(parsedSrcId); fit != ui->snap.folders.end())
                {
                    srcIsFolder   = true;
                    srcUuid       = parsedSrcId;
                    srcParentUuid = fit->second.parentUuid;
                    srcFolderType = fit->second.preferredType;
                    srcLabel      = "\xF0\x9F\x93\x81 " + fit->second.name;
                }
                else if (auto iit = itemByUuid.find(parsedSrcId); iit != itemByUuid.end())
                {
                    srcIsFolder   = false;
                    srcUuid       = parsedSrcId;
                    srcParentUuid = iit->second->parentUuid;
                    srcLabel      = iit->second->name + " [" + assetTypeLabel(iit->second->assetType) + "]";
                }
                else
                {
                    pushError(srcTok, "Source UUID not found in inventory");
                    continue;
                }
            }
            else
            {
                auto segs = splitPathSegments(srcTok, baseDestSegs);
                std::string norm = joinSegmentsNorm(segs, segs.size());
                if (auto fit = folderByNormPath.find(norm); fit != folderByNormPath.end() && fit->second != ui->snap.rootUuid)
                {
                    const auto& sf = ui->snap.folders[fit->second];
                    srcIsFolder   = true;
                    srcUuid       = sf.uuid;
                    srcParentUuid = sf.parentUuid;
                    srcFolderType = sf.preferredType;
                    srcLabel      = "\xF0\x9F\x93\x81 " + joinSegmentsDisplay(segs, segs.size());
                }
                else if (auto iit = itemByNormPath.find(norm); iit != itemByNormPath.end())
                {
                    srcIsFolder   = false;
                    srcUuid       = iit->second->uuid;
                    srcParentUuid = iit->second->parentUuid;
                    srcLabel      = iit->second->name + " [" + assetTypeLabel(iit->second->assetType) + "]";
                }
                else
                {
                    pushError(srcTok, "Source path not found in inventory");
                    continue;
                }
            }

            if (srcIsFolder && !isMovableUserFolderType(srcFolderType))
            {
                pushError(srcLabel, "Cannot trash protected Second Life system folder");
                continue;
            }

            ScriptAction tr;
            tr.lineNumber    = lineNum;
            tr.op            = ScriptOp::TRASH;
            tr.isFolder      = srcIsFolder;
            tr.srcUuid       = srcUuid;
            tr.srcParentUuid = srcParentUuid;
            tr.destUuid      = ui->snap.trashUuid;
            tr.colAction     = "TRASH";
            tr.colTarget     = srcLabel;
            tr.colDetails    = "\xE2\x86\x92 Trash (reversible)";
            tr.executable    = true;
            ui->scriptActions.push_back(std::move(tr));
        }
        else
        {
            pushError(line, "Unknown command '" + verb + "' (use MKDIR, MOVE, or TRASH)");
        }
    }

    // Populate Script Preview ListView
    ui->updatingChecks = true;
    SendMessageW(ui->hLvScrPreview, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(ui->hLvScrPreview);

    int rowIdx = 0;
    for (const auto& a : ui->scriptActions)
    {
        if (a.op == ScriptOp::MKDIR) ++cntMkdir;
        else if (a.op == ScriptOp::MOVE) ++cntMove;
        else if (a.op == ScriptOp::TRASH) ++cntTrash;
        else if (a.op == ScriptOp::SKIP) ++cntSkip;
        else ++cntErr;

        std::wstring wAct = utf8ToWide(a.colAction);
        std::wstring wTgt = utf8ToWide(a.colTarget);
        std::wstring wDet = utf8ToWide(a.colDetails);

        LVITEMW lvi{};
        lvi.mask    = LVIF_TEXT;
        lvi.iItem   = rowIdx;
        lvi.pszText = wAct.data();
        ListView_InsertItem(ui->hLvScrPreview, &lvi);
        ListView_SetItemText(ui->hLvScrPreview, rowIdx, 1, wTgt.data());
        ListView_SetItemText(ui->hLvScrPreview, rowIdx, 2, wDet.data());
        ListView_SetCheckState(ui->hLvScrPreview, rowIdx, a.executable ? TRUE : FALSE);
        ++rowIdx;
    }

    SendMessageW(ui->hLvScrPreview, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(ui->hLvScrPreview, nullptr, TRUE);
    ui->updatingChecks = false;

    if (ui->activeTab == TAB_SCRIPT)
    {
        wchar_t msg[256];
        if (ui->scriptActions.empty())
        {
            if (ui->snap.fetchingCount > 0)
                std::swprintf(msg, 256, L"Fetching %d folder(s)... Click 'Copy Folders' / 'Copy Full Tree', then paste your sort script.", ui->snap.fetchingCount);
            else
                std::swprintf(msg, 256, L"Click 'Copy Folders' or 'Copy Full Tree' to export for an external tool, then paste actions here.");
        }
        else
        {
            std::swprintf(msg, 256, L"Script preview: %d MKDIR, %d MOVE, %d TRASH  (%d skipped, %d error%ls)",
                          cntMkdir, cntMove, cntTrash, cntSkip, cntErr, cntErr == 1 ? L"" : L"s");
        }
        setStatusText(ui, msg);
        updateMoveButtonLabel(ui);
    }
}

void recomputePreview(OrganizerUI* ui);
void layoutControls(OrganizerUI* ui, int clientW, int clientH);

void switchOrganizerTab(OrganizerUI* ui, OrganizerTab tab)
{
    if (!ui) return;
    ui->activeTab = tab;

    const int swF = (tab == TAB_FILTER) ? SW_SHOW : SW_HIDE;
    const int swS = (tab == TAB_SCRIPT) ? SW_SHOW : SW_HIDE;

    HWND filterCtrls[] = {
        ui->hLblMode, ui->hComboMode, ui->hLblPhrase, ui->hEditPhrase,
        ui->hChkRecursive, ui->hChkCaseIns,
        ui->hLblSrcHeader, ui->hBtnSrcAll, ui->hBtnSrcNone, ui->hBtnRefresh, ui->hLvSources,
        ui->hLblPrevHdr, ui->hBtnPrevAll, ui->hBtnPrevNone, ui->hLvPreview
    };
    for (HWND h : filterCtrls)
        if (h) ShowWindow(h, swF);

    HWND scriptCtrls[] = {
        ui->hBtnScrCopyDirs, ui->hBtnScrCopyAll, ui->hChkScrWholeInv,
        ui->hBtnScrPaste, ui->hBtnScrClear, ui->hBtnScrRefresh, ui->hBtnScrHelp,
        ui->hLblScrInHdr, ui->hEditScript,
        ui->hLblScrPrevHdr, ui->hBtnScrAll, ui->hBtnScrNone, ui->hBtnScrParse, ui->hLvScrPreview
    };
    for (HWND h : scriptCtrls)
        if (h) ShowWindow(h, swS);

    if (ui->hTabFilter) InvalidateRect(ui->hTabFilter, nullptr, TRUE);
    if (ui->hTabScript) InvalidateRect(ui->hTabScript, nullptr, TRUE);

    RECT rc{};
    GetClientRect(ui->hWnd, &rc);
    layoutControls(ui, rc.right - rc.left, rc.bottom - rc.top);

    if (tab == TAB_SCRIPT)
    {
        recomputeScriptPreview(ui);
        if (ui->hEditScript) SetFocus(ui->hEditScript);
    }
    else
    {
        recomputePreview(ui);
        if (ui->hEditPhrase) SetFocus(ui->hEditPhrase);
    }
}

void recomputePreview(OrganizerUI* ui)
{
    if (!ui || !ui->hLvPreview) return;

    // Read UI filter controls
    int selMode = static_cast<int>(SendMessageW(ui->hComboMode, CB_GETCURSEL, 0, 0));
    if (selMode < 0) selMode = 0;
    OrganizerMode mode = static_cast<OrganizerMode>(selMode);

    wchar_t wPhrase[512]{};
    GetWindowTextW(ui->hEditPhrase, wPhrase, 511);
    std::wstring phraseW(wPhrase);
    std::string  phraseUtf8 = wideToUtf8(phraseW);

    bool recursive = (SendMessageW(ui->hChkRecursive, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool caseIns   = (SendMessageW(ui->hChkCaseIns, BM_GETCHECK, 0, 0) == BST_CHECKED);
    std::wstring phraseLowerW = caseIns ? toLowerWide(phraseW) : std::wstring{};

    ui->previewMatches.clear();

    if (phraseUtf8.empty())
    {
        ui->updatingChecks = true;
        SendMessageW(ui->hLvPreview, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(ui->hLvPreview);
        SendMessageW(ui->hLvPreview, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(ui->hLvPreview, nullptr, TRUE);
        ui->updatingChecks = false;

        if (ui->snap.fetchingCount > 0)
        {
            wchar_t msg[128];
            std::swprintf(msg, 128, L"Fetching %d folder(s) from Second Life... Enter a phrase (e.g. -exampletag-) to preview matches.", ui->snap.fetchingCount);
            setStatusText(ui, msg);
        }
        else
        {
            setStatusText(ui, L"Enter a phrase (e.g. -exampletag-) above to preview matching folders or items.");
        }
        updateMoveButtonLabel(ui);
        return;
    }

    // Gather checked/unchecked states from Source Folders ListView
    bool scanRootLoose = false;
    std::unordered_set<InvUUID, InvUUIDHash> checkedFolders;
    std::unordered_set<InvUUID, InvUUIDHash> explicitlyUncheckedFolders;

    int srcCount = static_cast<int>(ui->sourceRows.size());
    for (int i = 0; i < srcCount; ++i)
    {
        bool chk = ListView_GetCheckState(ui->hLvSources, i) != 0;
        const auto& row = ui->sourceRows[i];
        if (row.isLooseRootOnly)
        {
            scanRootLoose = chk;
        }
        else if (chk)
        {
            checkedFolders.insert(row.uuid);
        }
        else
        {
            explicitlyUncheckedFolders.insert(row.uuid);
        }
    }

    const InvUUID& destUuid = ui->snap.destUuid;

    if (mode == MODE_FOLDER_NAME_MATCH)
    {
        // Match user folders whose own name contains phraseUtf8
        std::unordered_set<InvUUID, InvUUIDHash> visited;
        std::unordered_set<InvUUID, InvUUIDHash> matchedSet;

        auto scanFolder = [&](auto& self, const InvUUID& catId, bool checkSelfName) -> void
        {
            if (visited.count(catId) || catId == destUuid) return;
            visited.insert(catId);

            auto it = ui->snap.folders.find(catId);
            if (it == ui->snap.folders.end()) return;
            const SnapFolder& sf = it->second;

            if (checkSelfName &&
                isMovableUserFolderType(sf.preferredType) &&
                sf.parentUuid != destUuid &&
                !isSnapAncestor(ui->snap, sf.uuid, destUuid) &&
                containsPhrase(sf.name, phraseUtf8, phraseLowerW, caseIns))
            {
                if (matchedSet.insert(sf.uuid).second)
                {
                    std::string parPath = "My Inventory";
                    auto pit = ui->snap.folders.find(sf.parentUuid);
                    if (pit != ui->snap.folders.end()) parPath = pit->second.fullPath;
                    ui->previewMatches.push_back({sf.uuid, sf.parentUuid, true, sf.name, "Folder + Contents", parPath});
                }
                // Whole folder moves with all contents intact; don't split children out of it
                return;
            }

            if (!recursive && checkSelfName) return;

            for (const auto& childId : sf.childFolders)
            {
                if (explicitlyUncheckedFolders.count(childId)) continue;
                self(self, childId, true);
            }
        };

        for (const auto& row : ui->sourceRows)
        {
            if (row.isLooseRootOnly) continue;
            if (!checkedFolders.count(row.uuid)) continue;
            // Check both the selected source folder itself (if it's a movable user folder) and its children
            scanFolder(scanFolder, row.uuid, true);
        }
    }
    else if (mode == MODE_FOLDER_CONTAINS_ITEM)
    {
        // Match movable user folders that directly contain >= 1 matching item
        std::unordered_set<InvUUID, InvUUIDHash> visited;
        std::map<InvUUID, int> folderHitCounts;
        std::vector<InvUUID>   folderOrder;

        auto scanFolder = [&](auto& self, const InvUUID& catId) -> void
        {
            if (visited.count(catId) || catId == destUuid) return;
            visited.insert(catId);

            auto it = ui->snap.folders.find(catId);
            if (it == ui->snap.folders.end()) return;
            const SnapFolder& sf = it->second;

            if (isMovableUserFolderType(sf.preferredType) &&
                sf.parentUuid != destUuid &&
                !isSnapAncestor(ui->snap, sf.uuid, destUuid))
            {
                int hits = 0;
                for (const auto& itm : sf.items)
                {
                    if (containsPhrase(itm.name, phraseUtf8, phraseLowerW, caseIns))
                        ++hits;
                }
                if (hits > 0)
                {
                    if (folderHitCounts.find(sf.uuid) == folderHitCounts.end())
                        folderOrder.push_back(sf.uuid);
                    folderHitCounts[sf.uuid] += hits;
                }
            }

            if (!recursive) return;
            for (const auto& childId : sf.childFolders)
            {
                if (explicitlyUncheckedFolders.count(childId)) continue;
                self(self, childId);
            }
        };

        for (const auto& row : ui->sourceRows)
        {
            if (row.isLooseRootOnly) continue;
            if (!checkedFolders.count(row.uuid)) continue;
            scanFolder(scanFolder, row.uuid);
        }

        // Deduplicate nested folders: if an ancestor user folder is ALREADY moving, skip moving its child separately
        std::unordered_set<InvUUID, InvUUIDHash> movingSet(folderOrder.begin(), folderOrder.end());
        for (const auto& fid : folderOrder)
        {
            bool ancestorAlreadyMoving = false;
            InvUUID cur = ui->snap.folders[fid].parentUuid;
            for (int hop = 0; hop < 64 && !cur.isNull(); ++hop)
            {
                if (movingSet.count(cur)) { ancestorAlreadyMoving = true; break; }
                auto pit = ui->snap.folders.find(cur);
                if (pit == ui->snap.folders.end()) break;
                cur = pit->second.parentUuid;
            }
            if (ancestorAlreadyMoving) continue;

            const auto& sf = ui->snap.folders[fid];
            std::string parPath = "My Inventory";
            auto pit = ui->snap.folders.find(sf.parentUuid);
            if (pit != ui->snap.folders.end()) parPath = pit->second.fullPath;

            char typeBuf[48];
            int hits = folderHitCounts[fid];
            std::snprintf(typeBuf, sizeof(typeBuf), hits == 1 ? "Folder (1 match)" : "Folder (%d matches)", hits);
            ui->previewMatches.push_back({sf.uuid, sf.parentUuid, true, sf.name, typeBuf, parPath});
        }
    }
    else
    {
        // Item-only modes (Objects only, Scripts only, Notecards only, Wearables, etc.)
        std::unordered_set<InvUUID, InvUUIDHash> visitedFolders;

        auto collectItemsFromFolder = [&](const SnapFolder& sf)
        {
            if (sf.uuid == destUuid) return;
            for (const auto& itm : sf.items)
            {
                if (itm.parentUuid == destUuid) continue;
                if (!itemMatchesMode(itm.assetType, mode)) continue;
                if (!containsPhrase(itm.name, phraseUtf8, phraseLowerW, caseIns)) continue;

                ui->previewMatches.push_back({
                    itm.uuid,
                    itm.parentUuid,
                    false,
                    itm.name,
                    assetTypeLabel(itm.assetType),
                    sf.fullPath
                });
            }
        };

        if (scanRootLoose)
        {
            auto rit = ui->snap.folders.find(ui->snap.rootUuid);
            if (rit != ui->snap.folders.end())
                collectItemsFromFolder(rit->second);
        }

        auto scanFolder = [&](auto& self, const InvUUID& catId) -> void
        {
            if (visitedFolders.count(catId) || catId == destUuid) return;
            visitedFolders.insert(catId);

            auto it = ui->snap.folders.find(catId);
            if (it == ui->snap.folders.end()) return;
            const SnapFolder& sf = it->second;

            collectItemsFromFolder(sf);

            if (!recursive) return;
            for (const auto& childId : sf.childFolders)
            {
                if (explicitlyUncheckedFolders.count(childId)) continue;
                self(self, childId);
            }
        };

        for (const auto& row : ui->sourceRows)
        {
            if (row.isLooseRootOnly) continue;
            if (!checkedFolders.count(row.uuid)) continue;
            scanFolder(scanFolder, row.uuid);
        }
    }

    // Populate Preview ListView
    ui->updatingChecks = true;
    SendMessageW(ui->hLvPreview, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(ui->hLvPreview);

    int rowIdx = 0;
    for (const auto& m : ui->previewMatches)
    {
        std::wstring wName = (m.isFolder ? L"\xD83D\xDCC1 " : L"") + utf8ToWide(m.name);
        std::wstring wType = utf8ToWide(m.typeLabel);
        std::wstring wPath = utf8ToWide(m.sourcePath);

        LVITEMW lvi{};
        lvi.mask    = LVIF_TEXT;
        lvi.iItem   = rowIdx;
        lvi.pszText = wName.data();
        ListView_InsertItem(ui->hLvPreview, &lvi);
        ListView_SetItemText(ui->hLvPreview, rowIdx, 1, wType.data());
        ListView_SetItemText(ui->hLvPreview, rowIdx, 2, wPath.data());
        ListView_SetCheckState(ui->hLvPreview, rowIdx, TRUE);
        ++rowIdx;
    }

    SendMessageW(ui->hLvPreview, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(ui->hLvPreview, nullptr, TRUE);
    ui->updatingChecks = false;

    wchar_t statusBuf[256];
    if (ui->snap.fetchingCount > 0)
    {
        std::swprintf(statusBuf, 256, L"Found %zu match(es) (fetching %d more folder(s) from Second Life...)",
                      ui->previewMatches.size(), ui->snap.fetchingCount);
    }
    else if (ui->previewMatches.empty())
    {
        std::swprintf(statusBuf, 256, L"No matches found for \"%ls\" in the selected source folders.", phraseW.c_str());
    }
    else
    {
        std::swprintf(statusBuf, 256, L"%zu match(es) ready to move into \"%ls\".",
                      ui->previewMatches.size(), utf8ToWide(ui->snap.destName).c_str());
    }
    setStatusText(ui, statusBuf);
    updateMoveButtonLabel(ui);
}

void populateSourceFoldersUI(OrganizerUI* ui, bool preserveSelection)
{
    if (!ui || !ui->hLvSources) return;

    // Remember previous selection if requested
    std::unordered_map<InvUUID, bool, InvUUIDHash> prevChecked;
    bool prevLooseRoot = true;
    if (preserveSelection && !ui->sourceRows.empty())
    {
        for (size_t i = 0; i < ui->sourceRows.size(); ++i)
        {
            bool chk = ListView_GetCheckState(ui->hLvSources, static_cast<int>(i)) != 0;
            if (ui->sourceRows[i].isLooseRootOnly) prevLooseRoot = chk;
            else prevChecked[ui->sourceRows[i].uuid] = chk;
        }
    }

    std::wstring wDest = L"Destination:  \xD83D\xDCC1 " + utf8ToWide(ui->snap.destPath) +
                         L"   (automatically excluded from scan)";
    SetWindowTextW(ui->hLblDestPath, wDest.c_str());

    ui->sourceRows.clear();

    // Row 0: Loose items directly in My Inventory root (only if destination itself isn't My Inventory root)
    if (ui->snap.destUuid != ui->snap.rootUuid)
    {
        SourceRow rootRow;
        rootRow.uuid            = ui->snap.rootUuid;
        rootRow.isLooseRootOnly = true;
        rootRow.depth           = 0;
        rootRow.label           = "My Inventory (Loose root items)";
        ui->sourceRows.push_back(std::move(rootRow));
    }

    for (const auto& fid : ui->snap.orderedSourceFolders)
    {
        auto it = ui->snap.folders.find(fid);
        if (it == ui->snap.folders.end()) continue;
        const SnapFolder& sf = it->second;

        SourceRow sr;
        sr.uuid        = sf.uuid;
        sr.parentUuid  = sf.parentUuid;
        sr.depth       = sf.depth - 1;
        sr.isRlvFolder = (sf.depth == 1 && sf.name == "#RLV");
        sr.label       = sf.name;
        ui->sourceRows.push_back(std::move(sr));
    }

    ui->updatingChecks = true;
    SendMessageW(ui->hLvSources, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(ui->hLvSources);

    for (int i = 0; i < static_cast<int>(ui->sourceRows.size()); ++i)
    {
        const auto& r = ui->sourceRows[i];
        std::wstring indent(static_cast<size_t>(std::max(0, r.depth)) * 3, L' ');
        std::wstring text = indent + L"\xD83D\xDCC1 " + utf8ToWide(r.label);

        LVITEMW lvi{};
        lvi.mask    = LVIF_TEXT;
        lvi.iItem   = i;
        lvi.pszText = text.data();
        ListView_InsertItem(ui->hLvSources, &lvi);

        bool check = !r.isRlvFolder;
        if (preserveSelection && !prevChecked.empty())
        {
            if (r.isLooseRootOnly) check = prevLooseRoot;
            else if (auto pit = prevChecked.find(r.uuid); pit != prevChecked.end()) check = pit->second;
        }
        ListView_SetCheckState(ui->hLvSources, i, check ? TRUE : FALSE);
    }

    SendMessageW(ui->hLvSources, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(ui->hLvSources, nullptr, TRUE);
    ui->updatingChecks = false;

    if (ui->snap.fetchingCount > 0)
        SetTimer(ui->hWnd, TIMER_FETCH_POLL, 1200, nullptr);
    else
        KillTimer(ui->hWnd, TIMER_FETCH_POLL);

    if (ui->activeTab == TAB_SCRIPT)
        recomputeScriptPreview(ui);
    else
        recomputePreview(ui);
}

void layoutControls(OrganizerUI* ui, int clientW, int clientH)
{
    if (!ui) return;

    const int pad   = 12;
    const int botH  = 46;

    // Destination banner + Mode tab row
    MoveWindow(ui->hLblDestPath, pad, 10, clientW - pad * 2, 24, TRUE);
    MoveWindow(ui->hTabFilter,   pad, 38, 130, 26, TRUE);
    MoveWindow(ui->hTabScript,   pad + 136, 38, 140, 26, TRUE);

    if (ui->activeTab == TAB_FILTER)
    {
        const int topY  = 72;
        const int midY  = topY + 72;
        const int midH  = std::max(140, clientH - midY - botH - pad);

        const int leftW  = std::clamp(clientW * 38 / 100, 270, 420);
        const int gap    = 12;
        const int rightX = pad + leftW + gap;
        const int rightW = std::max(260, clientW - rightX - pad);

        // Filter row 1: Mode + Phrase
        MoveWindow(ui->hLblMode,    pad, topY + 3, 46, 22, TRUE);
        MoveWindow(ui->hComboMode,  pad + 48, topY, 310, 260, TRUE);
        MoveWindow(ui->hLblPhrase,  pad + 372, topY + 3, 54, 22, TRUE);
        MoveWindow(ui->hEditPhrase, pad + 428, topY, std::max(160, clientW - pad * 2 - 428), 26, TRUE);

        // Filter row 2: Checkboxes
        MoveWindow(ui->hChkRecursive, pad + 48, topY + 35, 230, 22, TRUE);
        MoveWindow(ui->hChkCaseIns,   pad + 290, topY + 35, 210, 22, TRUE);

        // Left pane: Source Folders
        MoveWindow(ui->hLblSrcHeader, pad, midY, leftW, 20, TRUE);
        MoveWindow(ui->hBtnSrcAll,    pad, midY + 24, 88, 26, TRUE);
        MoveWindow(ui->hBtnSrcNone,   pad + 94, midY + 24, 92, 26, TRUE);
        MoveWindow(ui->hBtnRefresh,   pad + 192, midY + 24, 78, 26, TRUE);
        MoveWindow(ui->hLvSources,    pad, midY + 56, leftW, midH - 56, TRUE);
        if (ui->hLvSources)
            ListView_SetColumnWidth(ui->hLvSources, 0, std::max(180, leftW - 24));

        // Right pane: Preview Matches
        MoveWindow(ui->hLblPrevHdr,  rightX, midY, rightW, 20, TRUE);
        MoveWindow(ui->hBtnPrevAll,  rightX, midY + 24, 110, 26, TRUE);
        MoveWindow(ui->hBtnPrevNone, rightX + 116, midY + 24, 118, 26, TRUE);
        MoveWindow(ui->hLvPreview,   rightX, midY + 56, rightW, midH - 56, TRUE);
        if (ui->hLvPreview)
        {
            int wType = 120;
            int wName = std::max(150, (rightW - wType - 24) * 52 / 100);
            int wPath = std::max(130, rightW - wType - wName - 24);
            ListView_SetColumnWidth(ui->hLvPreview, 0, wName);
            ListView_SetColumnWidth(ui->hLvPreview, 1, wType);
            ListView_SetColumnWidth(ui->hLvPreview, 2, wPath);
        }

        int botY = midY + midH + 10;
        MoveWindow(ui->hLblStatus, pad, botY + 7, std::max(200, clientW - pad * 2 - 260), 24, TRUE);
        MoveWindow(ui->hBtnMove,   clientW - pad - 244, botY, 150, 32, TRUE);
        MoveWindow(ui->hBtnClose,  clientW - pad - 86,  botY, 86,  32, TRUE);
    }
    else
    {
        // Scripted Input tab layout
        const int barY  = 72;
        const int midY  = barY + 34;
        const int midH  = std::max(160, clientH - midY - botH - pad);

        const int leftW  = std::clamp(clientW * 47 / 100, 320, 620);
        const int gap    = 12;
        const int rightX = pad + leftW + gap;
        const int rightW = std::max(280, clientW - rightX - pad);

        // Top Scripted Input toolbar
        int x = pad;
        MoveWindow(ui->hBtnScrCopyDirs, x, barY, 106, 26, TRUE); x += 112;
        MoveWindow(ui->hBtnScrCopyAll,  x, barY, 112, 26, TRUE); x += 120;
        MoveWindow(ui->hChkScrWholeInv, x, barY + 2, 130, 22, TRUE); x += 136;
        MoveWindow(ui->hBtnScrPaste,    x, barY, 72,  26, TRUE); x += 78;
        MoveWindow(ui->hBtnScrClear,    x, barY, 64,  26, TRUE); x += 70;
        MoveWindow(ui->hBtnScrRefresh,  x, barY, 74,  26, TRUE); x += 80;
        MoveWindow(ui->hBtnScrHelp,     x, barY, 76,  26, TRUE);

        // Left pane: Multi-line script text editor
        MoveWindow(ui->hLblScrInHdr, pad, midY, leftW, 20, TRUE);
        MoveWindow(ui->hEditScript,  pad, midY + 24, leftW, midH - 24, TRUE);

        // Right pane: Parsed actions preview
        MoveWindow(ui->hLblScrPrevHdr, rightX, midY, rightW, 20, TRUE);
        MoveWindow(ui->hBtnScrAll,     rightX, midY + 24, 96, 26, TRUE);
        MoveWindow(ui->hBtnScrNone,    rightX + 102, midY + 24, 104, 26, TRUE);
        MoveWindow(ui->hBtnScrParse,   rightX + 212, midY + 24, 86, 26, TRUE);
        MoveWindow(ui->hLvScrPreview,  rightX, midY + 56, rightW, midH - 56, TRUE);
        if (ui->hLvScrPreview)
        {
            int wAct = 80;
            int wTgt = std::max(130, (rightW - wAct - 24) * 46 / 100);
            int wDet = std::max(130, rightW - wAct - wTgt - 24);
            ListView_SetColumnWidth(ui->hLvScrPreview, 0, wAct);
            ListView_SetColumnWidth(ui->hLvScrPreview, 1, wTgt);
            ListView_SetColumnWidth(ui->hLvScrPreview, 2, wDet);
        }

        int botY = midY + midH + 10;
        MoveWindow(ui->hLblStatus, pad, botY + 7, std::max(200, clientW - pad * 2 - 260), 24, TRUE);
        MoveWindow(ui->hBtnMove,   clientW - pad - 244, botY, 150, 32, TRUE);
        MoveWindow(ui->hBtnClose,  clientW - pad - 86,  botY, 86,  32, TRUE);
    }
}

LRESULT drawDarkHeader(LPNMCUSTOMDRAW cd)
{
    switch (cd->dwDrawStage)
    {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT:
        {
            HBRUSH br = CreateSolidBrush(RGB(45, 48, 58));
            FillRect(cd->hdc, &cd->rc, br);
            DeleteObject(br);

            HPEN pen = CreatePen(PS_SOLID, 1, RGB(65, 70, 84));
            HGDIOBJ oldPen = SelectObject(cd->hdc, pen);
            MoveToEx(cd->hdc, cd->rc.right - 1, cd->rc.top + 3, nullptr);
            LineTo(cd->hdc, cd->rc.right - 1, cd->rc.bottom - 3);
            MoveToEx(cd->hdc, cd->rc.left, cd->rc.bottom - 1, nullptr);
            LineTo(cd->hdc, cd->rc.right, cd->rc.bottom - 1);
            SelectObject(cd->hdc, oldPen);
            DeleteObject(pen);

            wchar_t text[128]{};
            HDITEMW hdi{};
            hdi.mask       = HDI_TEXT;
            hdi.pszText    = text;
            hdi.cchTextMax = 127;
            Header_GetItem(cd->hdr.hwndFrom, static_cast<int>(cd->dwItemSpec), &hdi);

            SetBkMode(cd->hdc, TRANSPARENT);
            SetTextColor(cd->hdc, RGB(215, 220, 230));
            RECT rcTxt = cd->rc;
            rcTxt.left += 8;
            DrawTextW(cd->hdc, text, -1, &rcTxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            return CDRF_SKIPDEFAULT;
        }
    }
    return CDRF_DODEFAULT;
}

LRESULT CALLBACK OrganizerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    OrganizerUI* ui = g_ui;

    switch (msg)
    {
        case WM_CREATE:
        {
            // Enable Windows 11 dark title bar
            BOOL dark = TRUE;
            DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));

            ui->hFontReg  = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            ui->hFontBold = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            ui->hFontMono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
            ui->hBrBg     = CreateSolidBrush(RGB(30, 31, 36));
            ui->hBrPanel  = CreateSolidBrush(RGB(42, 45, 54));
            ui->hBrBanner = CreateSolidBrush(RGB(37, 40, 49));

            HINSTANCE hInst = GetModuleHandleW(nullptr);
            auto mk = [&](DWORD exStyle, const wchar_t* cls, const wchar_t* txt, DWORD style, int id) -> HWND {
                HWND c = CreateWindowExW(exStyle, cls, txt, style | WS_CHILD | WS_VISIBLE,
                                         0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontReg), TRUE);
                return c;
            };

            ui->hLblDestPath = mk(0, L"STATIC", L"Destination: ...", SS_LEFTNOWORDWRAP | SS_PATHELLIPSIS, 0);
            SendMessageW(ui->hLblDestPath, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontBold), TRUE);

            // Top mode tabs
            ui->hTabFilter = mk(0, L"BUTTON", L"Filter & Match", BS_OWNERDRAW | WS_TABSTOP, IDC_TAB_FILTER);
            ui->hTabScript = mk(0, L"BUTTON", L"Scripted Input", BS_OWNERDRAW | WS_TABSTOP, IDC_TAB_SCRIPT);

            ui->hLblMode   = mk(0, L"STATIC", L"Mode:", SS_LEFT, 0);
            ui->hComboMode = mk(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_MODE_COMBO);
            SetWindowTheme(ui->hComboMode, L"DarkMode_CFD", nullptr);

            const wchar_t* kModes[] = {
                L"Move folder & contents (folder name matches)",
                L"Move folder & contents (contains matching item)",
                L"Objects only",
                L"Scripts only",
                L"Notecards only",
                L"Clothing & Body Parts only",
                L"Textures only",
                L"Animations only",
                L"Sounds only",
                L"Gestures only",
                L"Landmarks only",
                L"Settings & Materials only",
                L"All items only (any item type)",
            };
            for (const wchar_t* m : kModes)
                SendMessageW(ui->hComboMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
            SendMessageW(ui->hComboMode, CB_SETCURSEL, 0, 0);

            ui->hLblPhrase  = mk(0, L"STATIC", L"Phrase:", SS_LEFT, 0);
            ui->hEditPhrase = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_PHRASE_EDIT);
            SendMessageW(ui->hEditPhrase, 0x1501 /*EM_SETCUEBANNER*/, TRUE, reinterpret_cast<LPARAM>(L"e.g. -exampletag-"));

            ui->hChkRecursive = mk(0, L"BUTTON", L"Search subfolders recursively", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_RECURSIVE);
            ui->hChkCaseIns   = mk(0, L"BUTTON", L"Case-insensitive match", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_CASE_INS);
            // Disable uxtheme black-text override on checkboxes so dark-mode white text renders cleanly
            SetWindowTheme(ui->hChkRecursive, L"", L"");
            SetWindowTheme(ui->hChkCaseIns,   L"", L"");
            SendMessageW(ui->hChkRecursive, BM_SETCHECK, BST_CHECKED, 0);

            ui->hLblSrcHeader = mk(0, L"STATIC", L"Source Folders (Destination is auto-ignored):", SS_LEFT, 0);
            SendMessageW(ui->hLblSrcHeader, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontBold), TRUE);
            ui->hBtnSrcAll    = mk(0, L"BUTTON", L"Select All",  BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SRC_ALL);
            ui->hBtnSrcNone   = mk(0, L"BUTTON", L"Select None", BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SRC_NONE);
            ui->hBtnRefresh   = mk(0, L"BUTTON", L"Refresh",     BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_REFRESH);

            ui->hLvSources = mk(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SHOWSELALWAYS | LVS_SINGLESEL | WS_TABSTOP, IDC_LV_SOURCES);
            ListView_SetExtendedListViewStyle(ui->hLvSources, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            ListView_SetBkColor(ui->hLvSources, RGB(36, 38, 46));
            ListView_SetTextBkColor(ui->hLvSources, RGB(36, 38, 46));
            ListView_SetTextColor(ui->hLvSources, RGB(235, 237, 242));
            SetWindowTheme(ui->hLvSources, L"DarkMode_Explorer", nullptr);
            {
                LVCOLUMNW col{};
                col.mask    = LVCF_WIDTH | LVCF_TEXT;
                col.cx      = 300;
                col.pszText = const_cast<wchar_t*>(L"Folder");
                ListView_InsertColumn(ui->hLvSources, 0, &col);
            }

            ui->hLblPrevHdr  = mk(0, L"STATIC", L"Live Preview — Matching Folders / Items to Move:", SS_LEFT, 0);
            SendMessageW(ui->hLblPrevHdr, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontBold), TRUE);
            ui->hBtnPrevAll  = mk(0, L"BUTTON", L"Check All",   BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_PREV_ALL);
            ui->hBtnPrevNone = mk(0, L"BUTTON", L"Uncheck All", BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_PREV_NONE);

            ui->hLvPreview = mk(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                LVS_REPORT | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LV_PREVIEW);
            ListView_SetExtendedListViewStyle(ui->hLvPreview, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            ListView_SetBkColor(ui->hLvPreview, RGB(36, 38, 46));
            ListView_SetTextBkColor(ui->hLvPreview, RGB(36, 38, 46));
            ListView_SetTextColor(ui->hLvPreview, RGB(235, 237, 242));
            SetWindowTheme(ui->hLvPreview, L"DarkMode_Explorer", nullptr);
            ui->hHdrPreview = ListView_GetHeader(ui->hLvPreview);
            {
                const wchar_t* cols[3] = {L"Name", L"Type", L"Current Location"};
                int widths[3] = {240, 120, 220};
                for (int c = 0; c < 3; ++c)
                {
                    LVCOLUMNW col{};
                    col.mask    = LVCF_WIDTH | LVCF_TEXT;
                    col.cx      = widths[c];
                    col.pszText = const_cast<wchar_t*>(cols[c]);
                    ListView_InsertColumn(ui->hLvPreview, c, &col);
                }
            }

            ui->hLblStatus = mk(0, L"STATIC", L"Ready.", SS_LEFTNOWORDWRAP | SS_ENDELLIPSIS, 0);
            ui->hBtnMove   = mk(0, L"BUTTON", L"Move Selected", BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_MOVE);
            ui->hBtnClose  = mk(0, L"BUTTON", L"Close",         BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_CLOSE);
            EnableWindow(ui->hBtnMove, FALSE);

            // Scripted Input controls (created hidden until Scripted Input tab is selected)
            ui->hBtnScrCopyDirs = mk(0, L"BUTTON", L"Copy Folders",   BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SCR_COPY_DIRS);
            ui->hBtnScrCopyAll  = mk(0, L"BUTTON", L"Copy Full Tree", BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SCR_COPY_ALL);
            ui->hChkScrWholeInv = mk(0, L"BUTTON", L"Whole Inventory", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_SCR_WHOLE_INV);
            SetWindowTheme(ui->hChkScrWholeInv, L"", L"");
            ui->hBtnScrPaste    = mk(0, L"BUTTON", L"Paste",   BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SCR_PASTE);
            ui->hBtnScrClear    = mk(0, L"BUTTON", L"Clear",   BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SCR_CLEAR);
            ui->hBtnScrRefresh  = mk(0, L"BUTTON", L"Refresh", BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SCR_REFRESH);
            ui->hBtnScrHelp     = mk(0, L"BUTTON", L"Syntax",  BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SCR_HELP);

            ui->hLblScrInHdr = mk(0, L"STATIC", L"Script Input (paste MKDIR / MOVE / TRASH lines):", SS_LEFT, 0);
            SendMessageW(ui->hLblScrInHdr, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontBold), TRUE);

            ui->hEditScript = mk(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | ES_AUTOHSCROLL | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP,
                                 IDC_EDIT_SCRIPT);
            SendMessageW(ui->hEditScript, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontMono), TRUE);
            SendMessageW(ui->hEditScript, EM_SETLIMITTEXT, 4 * 1024 * 1024, 0); // Support huge scripts up to 4 MB

            ui->hLblScrPrevHdr = mk(0, L"STATIC", L"Parsed Actions Preview (auto-validated):", SS_LEFT, 0);
            SendMessageW(ui->hLblScrPrevHdr, WM_SETFONT, reinterpret_cast<WPARAM>(ui->hFontBold), TRUE);
            ui->hBtnScrAll     = mk(0, L"BUTTON", L"Check All",   BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SCR_ALL);
            ui->hBtnScrNone    = mk(0, L"BUTTON", L"Uncheck All", BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SCR_NONE);
            ui->hBtnScrParse   = mk(0, L"BUTTON", L"Re-Parse",    BS_OWNERDRAW | WS_TABSTOP, IDC_BTN_SCR_PARSE);

            ui->hLvScrPreview = mk(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                   LVS_REPORT | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LV_SCR_PREVIEW);
            ListView_SetExtendedListViewStyle(ui->hLvScrPreview, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            ListView_SetBkColor(ui->hLvScrPreview, RGB(36, 38, 46));
            ListView_SetTextBkColor(ui->hLvScrPreview, RGB(36, 38, 46));
            ListView_SetTextColor(ui->hLvScrPreview, RGB(235, 237, 242));
            SetWindowTheme(ui->hLvScrPreview, L"DarkMode_Explorer", nullptr);
            ui->hHdrScrPreview = ListView_GetHeader(ui->hLvScrPreview);
            {
                const wchar_t* cols[3] = {L"Action", L"Target / Source", L"Destination / Details"};
                int widths[3] = {80, 200, 220};
                for (int c = 0; c < 3; ++c)
                {
                    LVCOLUMNW col{};
                    col.mask    = LVCF_WIDTH | LVCF_TEXT;
                    col.cx      = widths[c];
                    col.pszText = const_cast<wchar_t*>(cols[c]);
                    ListView_InsertColumn(ui->hLvScrPreview, c, &col);
                }
            }

            // Start on Filter & Match tab cleanly
            switchOrganizerTab(ui, TAB_FILTER);

            SetTimer(hwnd, TIMER_FOREGROUND_SYNC, 250, nullptr);
            return 0;
        }

        case WM_SIZE:
            layoutControls(ui, LOWORD(lParam), HIWORD(lParam));
            return 0;

        case WM_GETMINMAXINFO:
        {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = 780;
            mmi->ptMinTrackSize.y = 480;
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
            if (ctl == ui->hLblDestPath)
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
        case WM_CTLCOLORLISTBOX:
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

            bool isActiveTab = (dis->CtlID == IDC_TAB_FILTER && ui->activeTab == TAB_FILTER) ||
                               (dis->CtlID == IDC_TAB_SCRIPT && ui->activeTab == TAB_SCRIPT);
            bool isAccent = (dis->CtlID == IDC_BTN_MOVE) || isActiveTab;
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

        case WM_NOTIFY:
        {
            auto* nm = reinterpret_cast<LPNMHDR>(lParam);
            if ((nm->hwndFrom == ui->hHdrPreview || nm->hwndFrom == ui->hHdrScrPreview) && nm->code == NM_CUSTOMDRAW)
            {
                return drawDarkHeader(reinterpret_cast<LPNMCUSTOMDRAW>(lParam));
            }
            if (nm->hwndFrom == ui->hLvScrPreview && nm->code == NM_CUSTOMDRAW)
            {
                auto* lvcd = reinterpret_cast<LPNMLVCUSTOMDRAW>(lParam);
                if (lvcd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (lvcd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT)
                {
                    size_t row = static_cast<size_t>(lvcd->nmcd.dwItemSpec);
                    if (row < ui->scriptActions.size())
                    {
                        switch (ui->scriptActions[row].op)
                        {
                            case ScriptOp::MKDIR: lvcd->clrText = RGB(125, 215, 255); break; // Cyan
                            case ScriptOp::MOVE:  lvcd->clrText = RGB(165, 240, 175); break; // Soft green
                            case ScriptOp::TRASH: lvcd->clrText = RGB(255, 195, 115); break; // Amber
                            case ScriptOp::SKIP:  lvcd->clrText = RGB(145, 150, 165); break; // Muted grey
                            case ScriptOp::ERR:   lvcd->clrText = RGB(255, 115, 115); break; // Soft red
                        }
                    }
                    return CDRF_DODEFAULT;
                }
            }
            if (nm->code == LVN_ITEMCHANGED && !ui->updatingChecks)
            {
                auto* nmlv = reinterpret_cast<LPNMLISTVIEW>(lParam);
                if ((nmlv->uChanged & LVIF_STATE) && ((nmlv->uNewState ^ nmlv->uOldState) & LVIS_STATEIMAGEMASK))
                {
                    if (nm->hwndFrom == ui->hLvSources)
                    {
                        // Cascade check/uncheck to listed child rows when recursive is checked
                        int idx = nmlv->iItem;
                        bool recursive = (SendMessageW(ui->hChkRecursive, BM_GETCHECK, 0, 0) == BST_CHECKED);
                        if (recursive && idx >= 0 && idx < static_cast<int>(ui->sourceRows.size()) && !ui->sourceRows[idx].isLooseRootOnly)
                        {
                            bool newChk = ListView_GetCheckState(ui->hLvSources, idx) != 0;
                            const InvUUID clickedId = ui->sourceRows[idx].uuid;
                            ui->updatingChecks = true;
                            for (int j = idx + 1; j < static_cast<int>(ui->sourceRows.size()); ++j)
                            {
                                if (isSnapAncestor(ui->snap, clickedId, ui->sourceRows[j].uuid))
                                    ListView_SetCheckState(ui->hLvSources, j, newChk ? TRUE : FALSE);
                            }
                            ui->updatingChecks = false;
                        }
                        SetTimer(hwnd, TIMER_DEBOUNCE_PREVIEW, 60, nullptr);
                    }
                    else if (nm->hwndFrom == ui->hLvPreview)
                    {
                        updateMoveButtonLabel(ui);
                    }
                    else if (nm->hwndFrom == ui->hLvScrPreview)
                    {
                        // Prevent checking non-executable ERROR/SKIP rows
                        int idx = nmlv->iItem;
                        if (idx >= 0 && idx < static_cast<int>(ui->scriptActions.size()) &&
                            !ui->scriptActions[idx].executable &&
                            ListView_GetCheckState(ui->hLvScrPreview, idx))
                        {
                            ui->updatingChecks = true;
                            ListView_SetCheckState(ui->hLvScrPreview, idx, FALSE);
                            ui->updatingChecks = false;
                        }
                        updateMoveButtonLabel(ui);
                    }
                }
            }
            break;
        }

        case WM_COMMAND:
        {
            int id   = LOWORD(wParam);
            int code = HIWORD(wParam);

            if (id == IDC_TAB_FILTER && code == BN_CLICKED && !ui->moveInProgress)
            {
                switchOrganizerTab(ui, TAB_FILTER);
                return 0;
            }
            if (id == IDC_TAB_SCRIPT && code == BN_CLICKED && !ui->moveInProgress)
            {
                switchOrganizerTab(ui, TAB_SCRIPT);
                return 0;
            }
            if (id == IDC_EDIT_SCRIPT && code == EN_CHANGE)
            {
                SetTimer(hwnd, TIMER_DEBOUNCE_SCRIPT, 160, nullptr);
                return 0;
            }
            if (id == IDC_BTN_SCR_COPY_DIRS && code == BN_CLICKED)
            {
                exportInventoryTreeToClipboard(ui, false);
                return 0;
            }
            if (id == IDC_BTN_SCR_COPY_ALL && code == BN_CLICKED)
            {
                exportInventoryTreeToClipboard(ui, true);
                return 0;
            }
            if (id == IDC_BTN_SCR_PASTE && code == BN_CLICKED)
            {
                std::wstring clip = readWideTextFromClipboard(hwnd);
                if (clip.empty())
                {
                    setStatusText(ui, L"Clipboard is empty (or does not contain text).");
                }
                else
                {
                    // Normalize lone LF to CRLF so Win32 EDIT displays line breaks cleanly
                    std::wstring crlf;
                    crlf.reserve(clip.size() + 256);
                    for (size_t i = 0; i < clip.size(); ++i)
                    {
                        if (clip[i] == L'\n' && (i == 0 || clip[i - 1] != L'\r'))
                            crlf.push_back(L'\r');
                        crlf.push_back(clip[i]);
                    }
                    SetWindowTextW(ui->hEditScript, crlf.c_str());
                    recomputeScriptPreview(ui);
                }
                return 0;
            }
            if (id == IDC_BTN_SCR_CLEAR && code == BN_CLICKED)
            {
                SetWindowTextW(ui->hEditScript, L"");
                recomputeScriptPreview(ui);
                return 0;
            }
            if (id == IDC_BTN_SCR_REFRESH && code == BN_CLICKED)
            {
                setStatusText(ui, L"Refreshing inventory snapshot...");
                if (HWND mp = g_mainPumpHwnd.load())
                    PostMessageW(mp, WM_ORG_MAIN_SNAPSHOT, 0, 0);
                return 0;
            }
            if (id == IDC_BTN_SCR_PARSE && code == BN_CLICKED)
            {
                recomputeScriptPreview(ui);
                return 0;
            }
            if (id == IDC_BTN_SCR_HELP && code == BN_CLICKED)
            {
                const wchar_t* helpTxt =
                    L"Scripted Input — Plain-Text Inventory Actions (1 action per line)\r\n\r\n"
                    L"1. Click 'Copy Folders' or 'Copy Full Tree' to export your inventory (with exact UUIDs) to clipboard.\r\n"
                    L"2. Paste that tree into an external tool (or AI assistant) and ask it to output actions.\r\n"
                    L"3. Click 'Paste' (or Ctrl+V) to load the script, review the live preview, and click 'Run Script'.\r\n\r\n"
                    L"Supported Commands:\r\n"
                    L"  MKDIR <path>                       Create folder(s) (nested paths auto-created)\r\n"
                    L"  MOVE <uuid_or_path> -> <dest>      Move folder/item into existing or new folder\r\n"
                    L"  TRASH <uuid_or_path>               Move folder/item to Trash (reversible)\r\n\r\n"
                    L"Tips:\r\n"
                    L"  - Missing destination folders in MOVE are created automatically.\r\n"
                    L"  - Use '.' for the folder you opened Organizer on, or './Sub' relative to it.\r\n"
                    L"  - Lines starting with '#', '//', or '```' (Markdown fences) are ignored.\r\n"
                    L"  - Protected SL system folders and folder-into-self cycles are safely blocked.";
                MessageBoxW(hwnd, helpTxt, L"Scripted Input — Syntax Reference", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if ((id == IDC_BTN_SCR_ALL || id == IDC_BTN_SCR_NONE) && code == BN_CLICKED)
            {
                bool wantCheck = (id == IDC_BTN_SCR_ALL);
                ui->updatingChecks = true;
                int n = ListView_GetItemCount(ui->hLvScrPreview);
                for (int i = 0; i < n && i < static_cast<int>(ui->scriptActions.size()); ++i)
                {
                    BOOL chk = (wantCheck && ui->scriptActions[i].executable) ? TRUE : FALSE;
                    ListView_SetCheckState(ui->hLvScrPreview, i, chk);
                }
                ui->updatingChecks = false;
                updateMoveButtonLabel(ui);
                return 0;
            }
            if (id == IDC_MODE_COMBO && code == CBN_SELCHANGE)
            {
                recomputePreview(ui);
                return 0;
            }
            if (id == IDC_PHRASE_EDIT && code == EN_CHANGE)
            {
                SetTimer(hwnd, TIMER_DEBOUNCE_PREVIEW, 120, nullptr);
                return 0;
            }
            if ((id == IDC_CHK_RECURSIVE || id == IDC_CHK_CASE_INS) && code == BN_CLICKED)
            {
                recomputePreview(ui);
                return 0;
            }
            if (id == IDC_BTN_SRC_ALL && code == BN_CLICKED)
            {
                ui->updatingChecks = true;
                for (int i = 0; i < static_cast<int>(ui->sourceRows.size()); ++i)
                {
                    ListView_SetCheckState(ui->hLvSources, i, ui->sourceRows[i].isRlvFolder ? FALSE : TRUE);
                }
                ui->updatingChecks = false;
                recomputePreview(ui);
                return 0;
            }
            if (id == IDC_BTN_SRC_NONE && code == BN_CLICKED)
            {
                ui->updatingChecks = true;
                for (int i = 0; i < static_cast<int>(ui->sourceRows.size()); ++i)
                {
                    ListView_SetCheckState(ui->hLvSources, i, FALSE);
                }
                ui->updatingChecks = false;
                recomputePreview(ui);
                return 0;
            }
            if (id == IDC_BTN_REFRESH && code == BN_CLICKED)
            {
                setStatusText(ui, L"Refreshing inventory folders...");
                if (HWND mp = g_mainPumpHwnd.load())
                    PostMessageW(mp, WM_ORG_MAIN_SNAPSHOT, 0, 0);
                return 0;
            }
            if ((id == IDC_BTN_PREV_ALL || id == IDC_BTN_PREV_NONE) && code == BN_CLICKED)
            {
                BOOL chk = (id == IDC_BTN_PREV_ALL) ? TRUE : FALSE;
                ui->updatingChecks = true;
                int n = ListView_GetItemCount(ui->hLvPreview);
                for (int i = 0; i < n; ++i) ListView_SetCheckState(ui->hLvPreview, i, chk);
                ui->updatingChecks = false;
                updateMoveButtonLabel(ui);
                return 0;
            }
            if (id == IDC_BTN_MOVE && code == BN_CLICKED && !ui->moveInProgress)
            {
                if (ui->activeTab == TAB_SCRIPT)
                {
                    std::vector<ScriptAction> toRun;
                    int n = ListView_GetItemCount(ui->hLvScrPreview);
                    for (int i = 0; i < n && i < static_cast<int>(ui->scriptActions.size()); ++i)
                    {
                        if (ui->scriptActions[i].executable && ListView_GetCheckState(ui->hLvScrPreview, i))
                        {
                            toRun.push_back(ui->scriptActions[i]);
                        }
                    }
                    if (toRun.empty()) return 0;

                    {
                        std::lock_guard<std::mutex> lk(g_stateMutex);
                        g_scriptQueue        = std::move(toRun);
                        g_scriptIndex        = 0;
                        g_scriptWaitingMkdir = false;
                        g_scriptPathMap.clear();
                        g_scriptPathMap[""]  = ui->snap.rootUuid;
                        g_scriptSummary      = ScriptExecSummary{};
                    }
                    ui->moveInProgress = true;
                    updateMoveButtonLabel(ui);
                    setStatusText(ui, L"Running script actions in Second Life...");

                    if (HWND mp = g_mainPumpHwnd.load())
                        PostMessageW(mp, WM_ORG_MAIN_START_SCRIPT, 0, 0);
                    return 0;
                }

                std::vector<MoveCommand> cmds;
                int n = ListView_GetItemCount(ui->hLvPreview);
                for (int i = 0; i < n && i < static_cast<int>(ui->previewMatches.size()); ++i)
                {
                    if (ListView_GetCheckState(ui->hLvPreview, i))
                    {
                        const auto& pm = ui->previewMatches[i];
                        cmds.push_back({pm.uuid, pm.parentUuid, pm.isFolder});
                    }
                }
                if (cmds.empty()) return 0;

                {
                    std::lock_guard<std::mutex> lk(g_stateMutex);
                    g_moveQueue    = std::move(cmds);
                    g_moveIndex    = 0;
                    g_movedCount   = 0;
                    g_skippedCount = 0;
                    g_moveDestUuid = ui->snap.destUuid;
                }
                ui->moveInProgress = true;
                updateMoveButtonLabel(ui);
                setStatusText(ui, L"Moving selected items/folders in Second Life...");

                if (HWND mp = g_mainPumpHwnd.load())
                    PostMessageW(mp, WM_ORG_MAIN_START_MOVE, 0, 0);
                return 0;
            }
            if (id == IDC_BTN_CLOSE && code == BN_CLICKED)
            {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            break;
        }

        case WM_TIMER:
        {
            if (wParam == TIMER_DEBOUNCE_PREVIEW)
            {
                KillTimer(hwnd, TIMER_DEBOUNCE_PREVIEW);
                recomputePreview(ui);
                return 0;
            }
            if (wParam == TIMER_DEBOUNCE_SCRIPT)
            {
                KillTimer(hwnd, TIMER_DEBOUNCE_SCRIPT);
                recomputeScriptPreview(ui);
                return 0;
            }
            if (wParam == TIMER_FETCH_POLL)
            {
                if (IsWindowVisible(hwnd) && !ui->moveInProgress)
                {
                    if (HWND mp = g_mainPumpHwnd.load())
                        PostMessageW(mp, WM_ORG_MAIN_SNAPSHOT, 0, 0);
                }
                return 0;
            }
            if (wParam == TIMER_FOREGROUND_SYNC)
            {
                if (IsWindowVisible(hwnd))
                {
                    HWND fg = GetForegroundWindow();
                    DWORD fgPid = 0;
                    if (fg) GetWindowThreadProcessId(fg, &fgPid);
                    bool appActive = (fgPid == GetCurrentProcessId());
                    if (appActive != ui->isTopmost)
                    {
                        ui->isTopmost = appActive;
                        SetWindowPos(hwnd, appActive ? HWND_TOPMOST : HWND_NOTOPMOST,
                                     0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    }
                }
                return 0;
            }
            break;
        }

        case WM_ORG_UI_NEW_TARGET:
        {
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                ui->snap = g_latestSnapshot;
            }
            populateSourceFoldersUI(ui, false);
            ShowWindow(hwnd, SW_SHOWNORMAL);
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            ui->isTopmost = true;
            SetForegroundWindow(hwnd);
            SetFocus(ui->activeTab == TAB_SCRIPT ? ui->hEditScript : ui->hEditPhrase);
            return 0;
        }

        case WM_ORG_UI_SNAP_READY:
        {
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                ui->snap = g_latestSnapshot;
            }
            populateSourceFoldersUI(ui, true);
            return 0;
        }

        case WM_ORG_UI_MOVE_PROG:
        {
            wchar_t buf[128];
            std::swprintf(buf, 128, L"Moving items/folders... (%zu / %zu)", static_cast<size_t>(wParam), static_cast<size_t>(lParam));
            setStatusText(ui, buf);
            return 0;
        }

        case WM_ORG_UI_MOVE_DONE:
        {
            ui->moveInProgress = false;
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                ui->snap = g_latestSnapshot;
            }
            populateSourceFoldersUI(ui, true);

            int moved   = static_cast<int>(wParam);
            int skipped = static_cast<int>(lParam);
            wchar_t buf[256];
            if (skipped > 0)
            {
                std::swprintf(buf, 256, L"Moved %d item(s)/folder(s) into \"%ls\" (%d skipped).",
                              moved, utf8ToWide(ui->snap.destName).c_str(), skipped);
            }
            else
            {
                std::swprintf(buf, 256, L"Moved %d item(s)/folder(s) into \"%ls\"!",
                              moved, utf8ToWide(ui->snap.destName).c_str());
            }
            setStatusText(ui, buf);
            updateMoveButtonLabel(ui);
            return 0;
        }

        case WM_ORG_UI_SCRIPT_PROG:
        {
            std::wstring txt;
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                txt = g_scriptProgText;
            }
            setStatusText(ui, txt);
            return 0;
        }

        case WM_ORG_UI_SCRIPT_DONE:
        {
            ui->moveInProgress = false;
            ScriptExecSummary sum{};
            {
                std::lock_guard<std::mutex> lk(g_stateMutex);
                ui->snap = g_latestSnapshot;
                sum      = g_scriptSummary;
            }
            populateSourceFoldersUI(ui, true);

            wchar_t buf[256];
            std::swprintf(buf, 256, L"Script done: %d folder(s) created, %d moved, %d trashed (%d skipped, %d failed).",
                          sum.created, sum.moved, sum.trashed, sum.skipped, sum.failed);
            setStatusText(ui, buf);
            updateMoveButtonLabel(ui);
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
            if (ui->hFontMono) DeleteObject(ui->hFontMono);
            if (ui->hBrBg)     DeleteObject(ui->hBrBg);
            if (ui->hBrPanel)  DeleteObject(ui->hBrPanel);
            if (ui->hBrBanner) DeleteObject(ui->hBrBanner);
            g_uiHwnd.store(nullptr);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void uiThreadMain()
{
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    OrganizerUI localUi;
    g_ui = &localUi;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = OrganizerWndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon         = LoadIconW(hInst, MAKEINTRESOURCEW(101)); // Viewer exe icon if present
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"SlipstreamInventoryOrganizerWnd";
    RegisterClassExW(&wc);

    // Center on primary monitor / active viewer monitor
    int winW = 960, winH = 650;
    int posX = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int posY = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Slipstream \x2014 Inventory Organizer",
        WS_OVERLAPPEDWINDOW,
        posX, posY, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    localUi.hWnd = hwnd;
    g_uiHwnd.store(hwnd);

    // Immediately load initial target snapshot
    PostMessageW(hwnd, WM_ORG_UI_NEW_TARGET, 0, 0);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && IsWindowVisible(hwnd))
        {
            ShowWindow(hwnd, SW_HIDE);
            continue;
        }
        // Enable Ctrl+A select-all inside multi-line Script Input editor
        if (msg.message == WM_KEYDOWN && msg.wParam == 'A' &&
            (GetKeyState(VK_CONTROL) & 0x8000) != 0 &&
            msg.hwnd == localUi.hEditScript)
        {
            SendMessageW(localUi.hEditScript, EM_SETSEL, 0, -1);
            continue;
        }
        if (!IsDialogMessageW(hwnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    g_ui = nullptr;
}

void openOrganizerFromMainThread(const InvUUID& destFolderId)
{
    ensureMainThreadPump();

    InventorySnapshot snap;
    if (!buildSnapshotOnMainThread(destFolderId, snap))
        return;

    {
        std::lock_guard<std::mutex> lk(g_stateMutex);
        g_activeDestUuid = destFolderId;
        g_latestSnapshot = std::move(snap);
    }

    bool spawned = false;
    std::call_once(g_uiThreadOnce, [&spawned]() {
        spawned = true;
        std::thread(uiThreadMain).detach();
    });

    if (!spawned)
    {
        if (HWND ui = g_uiHwnd.load())
        {
            PostMessageW(ui, WM_ORG_UI_NEW_TARGET, 0, 0);
        }
    }
}

} // namespace

// -----------------------------------------------------------------------------
// Public Entry Points
// -----------------------------------------------------------------------------
void initInventoryOrganizer(LogFn logFn)
{
    g_logFn = logFn;
    static std::once_flag s_initOnce;
    std::call_once(s_initOnce, []() {
        bool ok = resolveAndHookSEH();
        if (ok)
        {
            folder_exp::initFolderExporter(
                g_logFn,
                g_pInventory,
                reinterpret_cast<void*>(g_fnFetchDescendentsOf),
                reinterpret_cast<void*>(g_fnGetCategory),
                reinterpret_cast<void*>(g_fnGetDirectDescendentsOf));
        }
        orgLog(ok ? 2 /*INFO*/ : 1 /*WARN*/,
               ok ? "[InventoryOrganizer] Hooked LLFolderBridge context menu ('Organize...' & 'Export Folder to Disk...' ready)"
                  : "[InventoryOrganizer] Warning: failed to resolve LLInventoryModel / LLFolderBridge");
    });
}

void shutdownInventoryOrganizer()
{
    folder_exp::shutdownFolderExporter();
    g_shuttingDown.store(true);
    if (HWND ui = g_uiHwnd.load())
    {
        PostMessageW(ui, WM_CLOSE, 0, 0);
    }
}

} // namespace inv_org

#endif // _WIN32
