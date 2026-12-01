// #703 The native windows the framework knows (llnewuiwindow.h): each window's file registers its
// kind. Doc: doc/newui-windows.md (parity per window).
#pragma once

#include "llnewuiwindowroute.h"

#include <string>

class LLNewUIWindows;
class LLUUID;
// The routing table's state now (llnewuiwindowroute.h; classic code asks it: the group floaters).
slroute::State slNewUIRouteState();
bool slNewUIShowConversation(const LLUUID& session);
// Enter in play (the start_chat key): with the native Chat panel showing, its line in the conversation it
// shows; closed, it opens on Nearby chat with its line. `typing`: a letter typed in the world
// (LetterKeysFocusChatBar), the line takes the keyboard at once so the letter lands in it. False when the
// native chat is off (the classic bar).
bool slNewUIStartChat(bool typing = false);
// #703 Stream: a Chat panel shows Nearby chat now (open, not folded or behind a tab, not on Contacts): the
// stream is empty meanwhile (rule 8.6).
bool slNewUIChatShowsNearby();
// Ctrl+F with the pointer over a Chat panel and nothing else taking it: that panel's find bar opens (true).
bool slNewUIChatFindUnderPointer();
// A Chat panel shows `session`'s conversation now (as above): its messages need no line in the stream.
bool slNewUIChatShows(const LLUUID& session);
// #1711 A message whose kind's new message action is Open Conversations (notify_of_message; null: nearby):
// with no Chat panel showing, one opens on its conversation without taking the keyboard or activation
// from what had them; one showing stays as it is (its counts say it). False while the native chat is off.
bool slNewUIOpenForMessage(const LLUUID& session);
// #703 Login: the new interface is this session's but its windows have not started (slroute::coming): offline
// IMs come in before. Their conversations are still the Chat panel's: nothing classic opens for them, and
// slNewUIOpenForMessage meanwhile keeps the newest for when the windows run.
bool slNewUIChatComing();
// The windows run and the ones open last time are back (llnewuiwindow.cpp): the Chat panel opens on the
// conversation kept at login, if any, as slNewUIOpenForMessage would have.
void slNewUIChatStarted();
// The status area's chat chip: unread conversations, waiting requests, the newest unread one (read only).
void slNewUIChatWaiting(int& conversations, int& requests, LLUUID& newest);

// ---- Inventory (llnewuiinventory.cpp) ----
// "Show in inventory" / "Show in main inventory" / "Find original": while the native Inventory is routed,
// it opens (or comes up) on All with no search, `item`'s folders open, `item` selected and scrolled to.
// False while it is not routed: the classic code shows it in the classic Inventory.
bool slNewUIShowInInventory(const LLUUID& item);

// ---- Profile (board 9b, llnewuiprofile.cpp) ----
// `who`'s native profile, one per person (open: raised; `view` a tab or "pick:<id>", slprofile::reveal);
// `toggle`: open and in front, it closes (asking first with unsaved changes). True when the native profile
// took the request (shown, or refused as the classic one would be: nothing opens); false while Profile is
// not routed (the new interface off or abandoned): the classic profile opens.
bool slNewUIShowProfile(const LLUUID& who, const std::string& view = std::string(), bool toggle = false);
// A native profile of `who` is open (RLVa counts an open profile: LLAvatarActions::profileVisible).
bool slNewUIProfileOpen(const LLUUID& who);
// Closes `who`'s native profile (LLAvatarActions::hideProfile), unsaved changes dropped as classic's hide.
void slNewUICloseProfile(const LLUUID& who);
// The person a Profile panel shows (null for another kind).
class LLNewUIWindow;
LLUUID slNewUIProfileWho(const LLNewUIWindow* w);
// `who`'s classic profile, once (the panel's "Open classic profile"): classifieds and the web feed live there.
void slNewUIOpenClassicProfile(const LLUUID& who);
// While one lives, the classic profile floaters open classic (the routing table's bypass): classic code that
// needs the classic floater itself (a pick or a classified created or edited there).
struct SLNewUIClassicProfile
{
    SLNewUIClassicProfile();
    ~SLNewUIClassicProfile();
    SLNewUIClassicProfile(const SLNewUIClassicProfile&) = delete;
    SLNewUIClassicProfile& operator=(const SLNewUIClassicProfile&) = delete;
    bool was;
};

// ---- Appearance (decision 22, llnewuioutfits.cpp) ----
// While one lives, every classic floater opens classic (the routing table's bypass): classic code that needs the
// classic floater itself, e.g. the Appearance floater as the wearable editor (LLSidepanelAppearance::editWearable).
struct SLNewUIClassicWindow
{
    SLNewUIClassicWindow();
    ~SLNewUIClassicWindow();
    SLNewUIClassicWindow(const SLNewUIClassicWindow&) = delete;
    SLNewUIClassicWindow& operator=(const SLNewUIClassicWindow&) = delete;
    bool was;
};
// The classic Appearance floater is busy: it shows (a wearable is being edited in it, or it was opened from a
// panel's classic row), or the camera customises the avatar. Its requests then stay classic (slroute::appearanceTarget).
bool slNewUIClassicAppearanceBusy();

void slNewUIRegisterChat(LLNewUIWindows& windows);      // llnewuichat.cpp: "chat" (conversations)
void slNewUIRegisterPeople(LLNewUIWindows& windows);    // llnewuipeople.cpp: "people"
void slNewUIRegisterInventory(LLNewUIWindows& windows); // llnewuiinventory.cpp: "inventory" (several)
void slNewUIRegisterProfile(LLNewUIWindows& windows);   // llnewuiprofile.cpp: "profile" (one per person)
void slNewUIRegisterOutfits(LLNewUIWindows& windows);   // llnewuioutfits.cpp: "outfits" and "outfit_editor"

void slNewUIRegisterPreferences(LLNewUIWindows& windows); // llnewuiprefs.cpp: "preferences"

void slNewUIRegisterMetricMonitors(LLNewUIWindows& windows);

// `chat`: the native chat is on (the maintainer's UINewWindowsDev, llnewuiwindowroute.h); off, its kind,
// command and conversation hook are not registered and the classic conversations stay as they were.
inline void slNewUIRegisterWindows(LLNewUIWindows& windows, bool chat)
{
    if (chat)
        slNewUIRegisterChat(windows);
    slNewUIRegisterPeople(windows);
    slNewUIRegisterInventory(windows);
    slNewUIRegisterPreferences(windows);
    slNewUIRegisterMetricMonitors(windows);
    slNewUIRegisterProfile(windows);
    slNewUIRegisterOutfits(windows);
}
