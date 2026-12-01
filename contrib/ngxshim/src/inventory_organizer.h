#pragma once

#ifdef _WIN32

namespace inv_org {

using LogFn = void(*)(int level, const char* msg);

// Resolves Slipstream Viewer's inventory model & hooks LLFolderBridge's context menu
// so right-clicking any folder in My Inventory offers "Organize...".
void initInventoryOrganizer(LogFn logFn);

// Shuts down any open Inventory Organizer UI window cleanly on DLL unload / viewer exit.
void shutdownInventoryOrganizer();

} // namespace inv_org

#endif // _WIN32
