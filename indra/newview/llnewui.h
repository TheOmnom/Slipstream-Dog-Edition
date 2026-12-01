// #703 / #1242 The new interface (UIRenderer 2): its own RML documents and C++ controllers,
// bound to the viewer's models, with native layouts. Preferences shares the existing
// widgets' validation/commit authority in hidden controller instances (doc/newui-preferences.md).
//
// C1 today: the bar (top, or bottom with UINewBarAtBottom) with the location, the command field
// and the main windows, and the command surface (Ctrl+K: the menu tree, the floater registry and
// the preferences search, through LLCommandIndex). The classic toolbars and nav bar are hidden
// while it runs; the menu / status bar and the LLView floaters stay (C2+ replaces them).
//
// Rendering: one RmlUi layer recorded above the whole LLView UI (markOverlay at the end of the
// UI draw). Input: a frontmost LLView that hands mouse events to RmlUi only over its elements,
// and the keyboard while the command surface is open. Fixed cost: the models refresh at 4 Hz
// and only push changed values; RmlUi re-captures only when something changed.
#pragma once

#include "stdtypes.h"
#include <cstdint>
#include <string>

namespace Rml
{
class Context;
class Element;
}

class LLCommandIndex;

class LLNewUI
{
public:
    static LLNewUI& instance();

    bool start(Rml::Context* context);
    void stop();
    bool active() const;

    // The RmlUi host failed for the process (llrmluihost.cpp, no RmlUi call is made): the notes stop
    // taking toasts (LLNewUINotices::take asks abandoned()); the classic ones show.
    static void abandon() noexcept;
    static bool abandoned();

    // Each frame from the RmlUi host before it decides to capture: refresh the models, keep
    // the classic chrome hidden. `density` is framebuffer pixels per UI unit, `glass` whether
    // the target supports the glass look (SDR; HDR targets use the solid surfaces).
    // True when the documents changed (capture).
    bool sync(float density, bool glass);

    // Ctrl+K (SLKeyCommands "command_palette", taken before the menus in UIRenderer 2).
    void togglePalette();
    void toggleMenu();
    // The place chip clicked or Alt+L (place_field): the place field (task 22, decision 1.1).
    void openPlaceField();
    LLCommandIndex* commandIndex();
    // The command surface's Pin (Shift+Enter) and the Menu's pin buttons: pinned to the top bar, or
    // (from a bar's Add slot) to that bar; unpinned wherever it is.
    bool toggleCommandPin(const std::string& id);
    // A pin bar's Add slot: the command surface, its Pin pinning to `edge` (slpin::Edge as int).
    void openPinPalette(int edge);
    // A key for the active native window (llnewuiwindow.h: Esc lets it go, Tab moves through its
    // controls, its lists' keys) while no text field types: before the menus and the world. True
    // when handled.
    bool handleWindowKey(KEY key, MASK mask);
    // A native window's text field takes the keyboard now (not at the next frame): a letter typed in the world
    // that opened the chat line lands in it. False when the field cannot.
    bool takeKeyboard(Rml::Element* field);
    // End of the LLView UI draw: the RmlUi layer goes above everything drawn so far.
    void markOverlay();
};
