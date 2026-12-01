// #703 RmlUi host: process lifecycle, the main-window context and its documents.
//
// UIRenderer (restart required, read once at the first frame):
//   0 = Classic, the LLView renderer (default while the RmlUi presenters grow);
//   1 = Classic on RmlUi: the current UI, presented through RmlUi where every view of a
//       floater has a presenter (llrmluiclassic.h), the LLView renderer elsewhere;
//   2 = New: the new interface (llnewui.h), its own documents over the classic LLView UI.
// RenderVKRmlUiDemo (session only) adds the glass proof document in any mode.
// Camera mode (#1572) installs the host in any mode at its first entry (slRmlUiRequestCamera) and
// keeps it for the session; while camera mode is closed in mode 0 the host records nothing.
#pragma once

#include <cstdint>
#include <string>

#include "llcursortypes.h"

void slRmlUiTick() noexcept;
// The renderer chosen for this session (UIRenderer at startup).
uint32_t slRmlUiMode() noexcept;

// Camera mode is about to open: install the host (any UIRenderer mode, sticky for the session).
void slRmlUiRequestCamera() noexcept;
// Camera mode's overlay can be shown: Vulkan is up and RmlUi is neither poisoned nor failed to
// start the camera document. False: snapshots use the classic snapshot window.
bool slRmlUiCameraUsable() noexcept;
// The overlay cannot come back this session (poisoned, or it kept failing): camera mode gives way
// to the classic window. A device reset being recovered is not a failure.
bool slRmlUiCameraFailed() noexcept;
// Video Studio (#1668), the same way: install the host for it (sticky), whether its overlay can
// show, and whether it failed for the session (the studio then leaves).
void slRmlUiRequestStudio() noexcept;
bool slRmlUiStudioUsable() noexcept;
bool slRmlUiStudioFailed() noexcept;
// #1669 The native-only windows (slnativewindows.h): install the host for them (sticky, any mode), and
// whether they can show (Vulkan up, RmlUi not poisoned).
void slRmlUiRequestNativeWindows() noexcept;
bool slRmlUiNativeWindowsUsable() noexcept;
// #1013 Pop-out windows (slnativewindows.cpp, in LLFloaterPopout's native OS windows): a native-only window out
// in an operating-system window of its own has an RmlUi context of its own there, on a backend of its own (one
// per target, its own copy of the skin atlas), drawn into that window's swapchain through
// LLVulkanContext::renderUIWindow's recorder. The host owns them with its RmlUi session: close() removes them
// before Rml::Shutdown, poison() forgets them without an RmlUi call, a GPU-loss shutdown retires them. A slot
// keeps its backend after its window went back (the next pop-out there reuses it) until the session ends.
namespace Rml
{
class Context;
}
inline constexpr uint32_t kRmlUiAuxSlots = 16;
// The context of pop-out slot `slot` (made at the first call): null while RmlUi is not up (or failed).
Rml::Context* slRmlUiAuxContext(uint32_t slot) noexcept;
// Draws slot `slot` into the native window `surface`: laid out and captured again when `changed`, or when the
// target's size or `density` (framebuffer pixels per dp) changed. False: nothing drawn this time.
bool slRmlUiAuxRender(uint32_t slot, uint64_t surface, float density, bool changed) noexcept;
// The window went back: its context (and the documents in it) go now, its backend later.
void slRmlUiAuxRelease(uint32_t slot) noexcept;
// The cursor the hovered RmlUi element asks for (its RCSS `cursor`: "text", "pointer", ...; empty
// for the default), as RmlUi last reported it.
const std::string& slRmlUiCursor() noexcept;
// ...as the viewer's cursor: the I-beam for "text", the hand for "pointer", the arrow otherwise.
ECursorType slRmlUiCursorType() noexcept;
