#pragma once

#ifdef _WIN32

#include <cstdint>

namespace folder_exp {

using LogFn = void(*)(int level, const char* msg);

// Raw 16-byte UUID pointer passed from inventory_organizer's context-menu hook
struct RawUUID
{
    uint8_t b[16];
};

// Initializes the Folder Exporter resolver (called once alongside InventoryOrganizer).
void initFolderExporter(LogFn logFn,
                        void* pInventory,
                        void* fnFetchDescendentsOf,
                        void* fnGetCategory,
                        void* fnGetDirectDescendentsOf);

// Checks on the main thread whether folderId is a valid exportable folder
// (any folder in My Inventory or Library, excluding Trash / COF / Marketplace).
bool isFolderExportableOnMainThread(const RawUUID& folderId);

// Opens the Folder Exporter dialog targeting folderId (called on Slipstream's main thread).
void openFolderExporterFromMainThread(const RawUUID& folderId);

// Cleanly closes any open Folder Exporter window and stops background workers on viewer exit.
void shutdownFolderExporter();

} // namespace folder_exp

#endif // _WIN32
