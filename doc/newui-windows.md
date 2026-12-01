# New interface: native windows (#703)

The new interface (UIRenderer 2) rebuilds the classic floaters as native RmlUi windows on the kit:
each its own movable panel in camera mode's style. They replace the experimental side docks
(`UINewDocksDev`, retired).

**Rule (decision 12, rule 11.4):** a native panel replaces a classic window once it does the window's
main job. The native windows run whenever `UIRenderer 2` does. One routing table
(`llnewuiwindowroute.h`) decides which classic windows open as native panels:

- **People: native.** Every way of opening the classic People that goes through `LLFloaterReg` or
  `LLFloaterSidePanelContainer::showPanel` opens the native People: pins and the tool grid, the menus
  and their keys, the command surface, SLURLs, other code. People's group info and group creation open
  in the group floaters while People is native (it has neither). At login the classic People's saved
  visibility opens nothing; the native People comes back if it was open.
- **Profile: native** (board 9b). Both classic profile floaters (`profile`, `legacy_profile`) open the
  native Profile, one panel per person: the person card and menu, Menu > Me > Profile, Ctrl+K, the
  Profile toolbar command (it toggles yours), SLURLs, classic lists. "Open classic profile" (its more
  button and its where-it-lives menu) opens that person's classic profile; classifieds, the web feed and
  creating or editing a pick stay there (`SLNewUIClassicProfile` lets those classic paths open it). An
  open native profile counts as an open profile for RLVa.
- **Inventory: native by default.** It renames, cuts / copies / pastes, multi-selects with ranges, takes
  drops, searches and runs the classic item menus, so the classic ways in (Ctrl+I, the menus, its pin,
  the command surface's "Search my inventory for ...", login) open it. "Show in inventory", "Show in
  main inventory" and "Find original" open it on All with the item's folders open and the item selected
  (slNewUIShowInInventory); Received Items and the classic Filters dialog are reached through "Open
  classic Inventory".
- **Conversations: native with the new interface** (the design owner's decision, 2026-11-27; until then
  only with the maintainer's development option `UINewWindowsDev`, which no panel uses now). The ways in
  that go through `LLFloaterReg` and the conversation hooks open the native Conversations; a few classic
  paths still open the classic conversations window directly (decision 12's cost).
- **Appearance: native** (decision 22, the maintainer's of 2026-11-29). The classic Appearance floater
  (`appearance`, floater_my_appearance) is three windows in one; the request's `type` picks the native one
  (`slroute::appearanceTarget`): none or `my_outfits` the outfit chooser (kind `outfits`, titled Appearance; none
  reopens its last view), `now_wearing` its Wearing view, `edit_outfit` Edit outfit (kind `outfit_editor`); any other
  type (`edit_shape`, `edit_physics`) opens the classic wearable editor, and while the classic floater shows or the
  camera customises the avatar every request is the classic floater's (`slNewUIClassicAppearanceBusy`). So the
  Appearance pin, the Menu's My outfits… and Edit outfit parts…, Ctrl+K, the `appearance` SLURL and
  classic code open the native panels. `LLSidepanelAppearance::editWearable` opens the classic floater inside
  `SLNewUIClassicWindow` (the routing table's bypass), since the wearable editor is that floater's own page. The outfit
  list classic code shows after a save (`showPanel("appearance", "panel_outfits_inventory", ...)`) routes to the
  chooser. "Open classic Appearance" (both panels' where-it-lives menu) opens the classic floater on the page the
  panel stands for.
- **Everything else: classic.**

**Slipstream's own windows are native only (#1669).** Like Camera mode and Video Studio they have no
classic version and show in every UIRenderer mode, the classic UI included. Unlike those two they are
ordinary windows over the live interface, not full-screen modes: `slnativewindows.h` hosts them in the
RmlUi host's context (the host installs itself on the first open), gives them first refusal of the pointer
over their documents and the keyboard while one of their fields types, and, with the classic UI, puts the
layer below the classic menus and modal dialogs. The frame is the kit's (`<whead/>`, `<wgrip/>`): move by
the title, resize by the grip, kept on screen, the rect saved in the old floater's rect control. The first
one is **Weather** (`slweatherview.cpp`, document `slweatherdoc.h`; logic `slweatherpanel.cpp`): World >
Weather, the `weather` toolbar command and `secondlife:///app/openfloater/sl_weather` open it; the
`weather-window` check guards it, `scripts/ui/weather_render.py` renders it offscreen.

**Own window (#1013, decision 3).** The more button of a native-only window (Weather, Pose Studio, Pose
Creator) opens its "where it lives" menu: Float, Own window, Back to its first place. Own window moves it
into an operating-system window of its own through the classic pop-out (`LLFloaterPopout`: the SDL window,
its Vulkan swapchain, the input routing and the saved state in `NativeFloaterWindows`, keyed by the
window's name). A chrome-less carrier floater stands in for the window there; its input view takes that
window's pointer, wheel, keys and text, and the document is loaded in an RmlUi context of its own
(`llrmluihost.h`: one backend per window, its own copy of the skin atlas) drawn into that window's
swapchain at that window's display scale x UI scale. The document fills the window (no border, rounding or
grip: the OS frames it). Float, Back to its first place and the OS close button put it back where it
floated; its own close button closes it, and it opens out again next time (the classic "popped" state).
Theme and UI-scale changes reach it at its window's pace (10 Hz unfocused, 60 Hz focused). Its tooltips
do not show (the recorder draws the document only). Photo Studio's pane windows stay windows of its one
in-viewer document. The new interface's panels do not offer Own window yet. The `native-popout` check
guards the wiring; `doc/testplans/native-floater-windows.md` lists the live tests.

The panel's "Open classic ..." row still opens the classic window. With the new interface off, or its
RmlUi host failed, everything is classic as before.

Settings follows the owner-requested Task atlas replacement whenever `UIRenderer=2`,
independently of the development gate for the other windows. It opens one settings
area immediately and shares original commit/validation controllers without opening
classic Preferences. See [Native Settings](newui-preferences.md) for coverage,
transactions and validation limits.

The native Conversations come with the new interface (`--set UIRenderer 2`).

## The framework (`llnewuiwindow.h`)

- **Document.** One RML document per window kind (`llnewuiwindowdocs.h`), with the kit's frame
  templates: `<whead/>` (title, the more button's "where it lives" menu with the classic window last, close; no minimise button, a double-click on the header still folds it) and `<wgrip/>` (the resize grip). The surface is the
  `$solid` token, opaque in both themes. It is translucent (0.92, `$surface`) only where the blur
  backs it, so text never sits on raw glass.
- **Controller.** Each window has an `LLNewUIWindow` controller bound to the viewer's real models.
- **Geometry.** Position and size are kept in UI units (`llnewuiwindowlayout.h`, tested by the
  `newui-windows` check):
  - the title bar moves the window and the grip resizes it;
  - edges snap within 10 dp to the screen edges and to other windows' edges;
  - windows stay fully on screen, and are clamped again when the window size, the UI scale or the
    menu bar changes.
- **Z order and focus.** A click raises a window and makes it the active one: its title is lit and
  it takes the keys.
  - **Esc** lets the active window go (it is no longer the active one; the next Esc is the world's),
    as Esc unfocuses a classic floater. It never closes a window: its close button and its command
    do. In a field, the first Esc leaves the field and the second lets the window go.
  - **Tab / Shift+Tab** move through the window's controls.
  - **Lists** take Up / Down / PgUp / PgDn and Enter.
  - **Losing focus.** A click on the world or on a classic floater, or a classic view taking the
    keyboard, ends the active state.
  - **Limit.** The RmlUi layer draws above all LLView floaters, so native windows are always in
    front of classic ones.
- **Saved state.** Position, size, open and minimised state are saved per window key in
  `UINewWindowState` (Persist 1). Windows that were open come back at login, inventory windows
  included; torn-off conversations do not.
- **Instances.** Kinds that allow it run several instances: torn-off conversations and extra
  inventory windows. Each instance has its own data model (`inv`, `inv2`, ...) and its own saved
  key (`inventory`, `inventory.2`, ...).
- **Theme switch and camera mode.** A theme switch reloads the documents and keeps their state.
  Camera mode hides the windows and shows them again afterwards.

## Viewer vs lab

These were seen in the real viewer (garbage, 4K, GTX 1080) and not in the lab. All are fixed, and
the checks now catch them:

- **`llimage()` in `newui-inventory.rml`.** Empty rows assembled `'llimage(' + icon + ')'` in markup.
  The controller now binds the whole decorator, `none` when empty. newui-kit refuses decorators
  assembled in markup, and the lab's instancer now refuses empty names as the viewer's does.
- **`width: ;` and `decorator: ;`.** Bound styles are applied before the controller fills them, so
  string members bound to a style start with a value. newui-kit checks every such member.
- **See-through windows.** Glass is off on targets above 2560x1600 and on HDR, so a 0.92 surface
  had no blur behind it and showed the scene's detail under the text. Windows are opaque
  (`$solid`) unless the blur is on.
- **Italic.** The kit's Inter has no italic face, so emotes use a bold name.

Still open: the bar, the command surface and the tip card keep the 0.92 glass tokens without the
blur at 4K (`currentTokens` always asks for glass). They are small and mostly sit on the bar, but
the same `$solid` treatment would suit them.

Lab renders comparable with the viewer use `slrmluilab --size 3840x2160 --density 1.7` (garbage's
UI scale at 4K).

Tests without a pointer: the `NewUI` event API (`slctl.py event NewUI '{"op":...}'`) has these ops:
- `open`, `close`, `place`, `minimise`, `list`;
- `peek`: opens the tool grid as if hovered;
- `input`, per window:
  - chat: `line`, `send`, `tab`;
  - people: `view`, `filter`, `select`, `menu`;
  - inventory: `view`, `filter`, `select`, `toggle`, `menu`.

## Tool grid: pull-up tab

- **Tab.** A small tab sits flush with the bottom edge, or on the bar when `UINewBarAtBottom` is set.
- **Hover.** The pointer on the tab slides the grid up. The grid hides 300 ms after the pointer
  leaves it.
- **Lock.** The grid's grip locks it open (the grip turns accent) and unlocks it. The state is kept
  in `UINewToolGridLocked`, which replaces `UINewToolGridCollapsed`.
- **Push to talk.** A held tool keeps the grid open; if the grid is hidden while a tool is held, the
  tool is released.
- **Camera mode** still hides the grid.

## Parity per window

### Conversations (nearby chat + IM): `llnewuichat.cpp`

Done:
- **Conversation rail.** Nearby chat plus every IM session (P2P, group, ad-hoc) has a circular
  picture, selection marker and unread count in a fixed left gutter. Hover or keyboard focus
  expands names over the messages without reflow. One-to-one IMs show presence and a typing
  ellipsis (three opacity steps/second, no model rebuild). The selected conversation is marked
  read under the classic rule. Right-click uses the standard avatar/group menu plus Close
  conversation (`LLIMMgr::leaveSession`, retaining group snooze).
- **Contacts.** The plus opens searchable friends/groups, online/recent first, with pictures and
  the same outgoing/incoming friend permissions as People. Search examines all friends before
  the bounded 16-friends/16-groups display cap. Permission buttons never select/send an IM.
  Outgoing modifications use the classic action and confirmation; incoming rights are read-only.
- **History.**
  - Nearby: `LLNearbyChatLog`, the last 200 lines.
  - IM: this session's messages plus the on-disk history tail (`requestLogTail`), with older lines
    greyed.
  - Timestamps follow `IMShowTime`; names and `/me` emotes are shown as in the classic history;
    system lines are greyed.
  - The wheel and PgUp / PgDn scroll it.
- **Sending nearby.** It uses the chat bar's own path (`LLFloaterIMNearbyChat::sendChatText`, now
  shared): `/N` channels, the channel selector, gestures, `/shout` and `/whisper` triggers, chat
  commands, OOC and poses, auto split.
  - Enter keys: Ctrl+Enter shouts, Shift+Enter whispers, Alt+Enter is OOC (each per its FS setting).
  - Typing plays the typing animation.
- **Sending IM.** It uses the classic conversation's path (`LLFloaterIMSession::composeIM` /
  `filterSendIM`, now shared): RLV IM restrictions, OOC, poses, `/N` to chat channels, auto split.
  Messages are queued until the session is initialised. One-to-one IMs send the typing notice.
- **Line editing.** Up / Down bring back sent lines. Tab completes the name of someone nearby or in
  the conversation, with a suggestion list.
- **Tear-off.** "Pop out" tears a conversation off into its own window (several at once); "Dock"
  puts it back.
- **Peer actions:** Profile, Offer teleport and Pay (one-to-one); Group info (group).
- **Started anywhere.** A conversation started anywhere (People, a profile's IM button, a group's
  chat) opens here with `UINewWindowsDev` on (`sl_show_conversation`).

Missing (the reasons Conversations stays classic by default):
- **Text.** Links (SLURLs, URLs, inline names) are not clickable, there is no text selection or
  copy in the history, and no emoji picker. Emoji glyphs do not render: the RmlUi faces have no
  colour emoji.
- **Participants and voice.** There is no participant list or moderation for group and ad-hoc
  chat, and no voice controls (call / hang up / speaker levels).
- **Offers and the typing notice.** Inline offers (inventory, friendship, teleport) shown in the
  conversation are not drawn as buttons. Incoming one-to-one typing is shown in the rail; the
  textual notice remains a separate parity item.
- **History.** There is no search in the history (Ctrl+F). "Load more" history beyond the on-disk
  tail is missing.
- **Incoming conversations.** New incoming IMs follow the classic notifications (toasts and the
  classic window per the user's settings). Nothing raises the native window on its own.
- **Chat bar.** The mouselook chat bar and the classic nearby chat bar stay classic.

### People: `llnewuipeople.cpp`

Done:
- **Lists.** Friends (online first), Nearby (within `NearMeRange`, by distance), Groups (the active
  one marked), Recent and Blocked, with a filter per list, a count and a scroll position thumb.
- **Actions.** All of them run through the viewer's own functions:
  - avatars: IM, Profile, Offer teleport, Request teleport, Call, Pay, Show on map, Share, Invite to
    group, Add / Remove friend, Block / Unblock;
  - groups: Chat, Group info, Call, Activate, Leave, Create a group, Search groups;
  - blocked: Unblock, Profile.
- **Where they are.** The four main actions are buttons. The rest are in a context menu (right
  click, or the "more" button).
- **Keys.** Double-click or Enter starts an IM (group chat on Groups). Up / Down / PgUp / PgDn move
  the selection, also from the filter field.

Missing:
- **Selection.** Several people cannot be selected at once: no conference IM or multi-person
  teleport offer.
- **Friends.** No contact sets, no online / offline sub-sections, no friend permissions view or
  edit. Friend-count and online-status toasts stay classic.
- **Nearby.** No mini-map pane, voice indicators, distance sort switch or "sort by name" options.
- **Groups.** No group title, notice or profile pane inside the window (Group info opens the classic
  group floater).
- **Recent.** No timestamps or sort options. Blocked has no "block by name" entry.
- **Avatars.** No avatar icons or profile pictures in the rows.

### Profile: `llnewuiprofile.cpp`

Done (board 9b, decision 7; rules in `llnewuiprofilepage.h`):
- **The top.** Picture with presence, name (a friend's in the friend colour, the logo's blue, with the icon), user name and Copy (UUID,
  User name, Name, SLurl, Web profile link), birth date and age, partner as a name handle.
- **Actions.** Message, Offer teleport, Pay, Show on map (a friend who lets you find them); more: Add
  friend, Open classic profile, Remove friend, Block / Unblock, Report. Through `LLNewUIPerson::run`.
- **Tabs.** About (text with links, interests, languages, first two groups), Picks (tiles; a pick opens
  inside with Teleport), Groups, First life, Notes (saved as you type).
- **Yours.** Every field visible: About you, interests, languages, first life, Show me in search, Hide my
  age (where classic offers it); Change picture (upload, inventory, remove; applies at once as classic);
  the footer with Discard and Save; closing with changes asks first; Preview as others.
- **Data.** Only the classic paths: `LLAvatarPropertiesProcessor` (AgentProfile; the UDP reply for
  interests), `LLPanelProfileTab::saveAgentProfileField`, `sendInterestsInfoUpdate`.

Missing:
- **Classifieds, the web feed, creating / editing / deleting picks, friend permissions**: the classic
  profile (one row away).
- **Text selection.** The About text's links open, but its text cannot be drag-selected; a right press
  offers "Copy text" (the whole text).
- **Group roles.** The capability's group list carries no title or role, so no "Member" / "Officer".

### Inventory: `llnewuiinventory.cpp`

Done:
- **Tree.** The folder tree over the real inventory model (`LLInventoryRows`): folders first, by
  name, then the Library. Opening a folder fetches it.
- **Views.** All (the tree; with a search, a flat list of matches with their folder), Recent (since
  the last logoff) and Worn, with a search per view.
- **Actions.** All go through the inventory's own functions:
  - Open (the double click's action) and Properties;
  - Wear (replace) and Add, for items and folders (`LLAppearanceMgr`);
  - Take off / Detach;
  - New folder;
  - Delete, through `LLInventoryGallery::confirmDelete`, now shared: the same worn-item checks and
    confirmations, then to the Trash.
- **Keys.** Up / Down / PgUp / PgDn, Left / Right close and open folders, Enter opens or wears,
  Delete deletes.
- **Drag out.** Items and folders drag onto the world, an avatar or a classic window through the
  classic drag tool.
- **Several windows.** "New window" opens another inventory window.
- **Rows.** Item icons and a "worn" mark.

Missing:
- **Drop in.** Nothing can be dropped onto the native inventory, from the world or between folders,
  so items cannot be moved or reorganised by drag.
- **Edits.** No rename, cut / copy / paste, paste as link or multi-select.
- **Filters and sorting.** No type filters (Filters panel), sort options, folder-only view or
  "show empty folders".
- **Inventory views.** No inbox / received items or marketplace listings handling, no gallery
  view, favourites or outfit editing.
- **Other actions.** No item-specific actions beyond open / wear / delete: give to avatar,
  teleport (landmarks), play (gestures / sounds / animations), edit (scripts / notecards / objects
  in world). "Open" on those opens their classic floaters.
- **Library.** Library items cannot be copied into the inventory by drag.

### Appearance and Edit outfit: `llnewuioutfits.cpp` (decision 22)

The rules are `llnewuioutfitsmodel.h` (tested by `scripts/check/test_newui_outfits.cpp`); the `newui-outfits` check
guards the kinds, documents, doors and write paths; `scripts/ui/outfits_render.py` renders both offscreen.

Done, against the classic floater (LLPanelOutfitsInventory, LLOutfitsList, LLPanelWearing, LLPanelOutfitEdit,
LLSidepanelAppearance):
- **Outfit list** (chooser's Outfits, Edit outfit's Outfits section). My Outfits with its folders, the classic order
  (`OutfitListSortOrder`: by name or favourites first), folding, search (an outfit, or a folder and all it holds).
  One click on an outfit wears it in place of what is worn (`LLAppearanceMgr::replaceCurrentOutfit`, as the gallery's
  click; refused while an outfit change is under way or under RLVa's folder lock). The worn outfit's "worn" /
  "worn, changed".
- **Outfit menu** (menu_outfit_tab.xml): Replace current outfit, Add outfit items, Take off outfit items, Edit outfit,
  Save to this outfit, favourites, Image…, Rename outfit, Delete outfit (asked first, the classic rule asked again on
  the answer; absent for the worn outfit). **Folder menu** (menu_outfit_folder.xml): New folder…, Save current outfit
  here…, favourites, Rename folder, Delete folder. **Gear / sort** (menu_outfit_gear.xml, menu_outfit_list_sort.xml):
  New folder…, Group outfits into folders by prefix…, Sort favorites to top, Expand / Collapse all folders.
- **Wearing** (LLPanelWearing, LLCOFWearables): body parts, clothing (type and layer), attachments by point, temporary
  attachments (Edit outfit); Take off / Detach per row (body parts never, RLVa locks respected), Edit, Touch, Replace,
  Create new, Move closer to / further from the body, Show original; clothing layer and attachment counts.
- **Save** (LLPanelOutfitsInventory / LLPanelOutfitEdit): Save changes (`updateBaseOutfit`, greyed with its reason),
  Save as new… (`LLFloaterSaveOutfitAs`, the new interface's card), Undo changes (`wearBaseOutfit`).
- **Add to outfit** (LLPanelOutfitEdit's add panel): the wearables not worn (`LLFindWearablesEx`), by kind or wearable
  type, a search, Wear / Add (`tryWearItemOnAvatar`, the inventory's Wear and Add), sort by name, most recent or type,
  New… (`LLAgentWearables::createWearable`).
- **Shared, not copied:** the tree's folder actions, the outfit delete and Save to this outfit are `LLOutfitListBase`
  statics the classic list calls too.

Missing (one row away, "Open classic Appearance"):
- **Wearable editor.** Editing shape, skin and clothing is still the classic floater's page.
- **Gallery.** Outfit pictures as tiles; an outfit's picture is set from Image….
- **Several at once:** every list chooses one row; classic takes off, detaches or wears a multi-selection.
- **Add panel:** the classic folder view of the add list, and Shop.
- **Favourites of items:** an item's favourite and the Favorite Wearables rows of the Wearing menu (outfits' and
  folders' favourites are in).
- **Smaller classic options:** "Show entire outfit in search", sorting Wearing by name or complexity, copying the
  outfit's list to the clipboard, the classic outfit list's inline outfit contents (the items of each outfit),
  "Inventory settings...".
- **Temporary attachments' names:** listed by their point (classic asks the region for their names).
- **Drag and drop** in the outfit tree (moving outfits between folders) and onto the panels.

## What was verified in the real viewer (garbage, 2026-11-19)

All of these ran on the 4K box with `UIRenderer 2`, driven through `LLViewerWindow`'s own input
handlers (the TESTCTL `mouse` / `key` commands) or the `NewUI` event API.

**Verified, with native windows on:**
- **Window frame:**
  - dragging a window by its title moves it and snaps it to the screen edge;
  - a double-click on the title minimises it and restores it;
  - the close button closes it;
  - the windows reload under the light theme.
- **Keys:**
  - a click in the chat line takes the keyboard and typing goes into the field;
  - the first Esc leaves the field and the second closed the window (since 2026-11-26 the second
    lets the window go and it stays open);
  - Ctrl+K opens the command surface over the windows and Esc closes it.
- **Pointer:**
  - a right press on an inventory row, moved and released, starts no drag;
  - a left press on a row, moved 10 units and released inside the window, drops nothing;
  - with the Me menu open over People, clicking its first item opened the profile.
- **Chat.** A nearby chat line sent from Conversations went out through the chat bar's path and
  came back in the history.
- **Saved state.** UINewWindowState is written, and all four windows (inventory.2 included) came
  back after a restart.
- **Inventory windows.** Several of them run at once; the Worn view, folders, the context menus and
  the selection all work.
- **Tool grid:**
  - hovering the tab opens the grid and it closes after the pointer leaves;
  - the lock follows its setting;
  - with `UINewWindowsDev` on, the grid's Conversations button toggles the native window.
- **Log.** No RmlUi warnings.

**Verified, with native windows off:**
- The command surface opens, searches and closes.
- The event API is absent.

**Observed but not resolved (injected input only):**
- In one native-windows-on run, the first injected click on the grid's Conversations cell opened
  the classic Map instead; the next click toggled native Conversations.
- In the native-windows-off run, an injected hover on the tab did not open the grid, so the
  "grid opens classic Conversations" path was not exercised.

Neither was seen with the event API's `peek`. Both need a run with a real pointer.

**Not exercised in the viewer** (implemented; unit tests or code review only):
- IM send through `composeIM` / `filterSendIM`, IM tabs and unread badges, closing a tab
  (`leaveSession`), tear-off and dock.
- The start-IM hook (People's IM, a profile's IM).
- Ctrl / Shift / Alt+Enter, and Tab name completion with real nearby names.
- People actions beyond opening the menu.
- Dragging an item out onto the world or an avatar.
- Delete with its confirmations, and wear / take off.
- The UI-scale clamp. It is covered by `test_newui_window_layout.cpp`; a live `UIScaleFactor`
  change did not resize the UI until a restart.
- The always-visible tab close mark (ce54c6ceb7), checked in the lab only.

## What the tool grid opens

| Button | `UINewWindowsDev` off (default) | `UINewWindowsDev` on |
| --- | --- | --- |
| Conversations / Nearby Chat (`chat`) | classic conversations | native Conversations |
| People (`people`) | native People | native People |
| Profile (`profile`) | your native Profile (toggles) | same |
| Inventory (`inventory`) | native Inventory | native Inventory |
| Appearance (`appearance`) | Appearance, the outfit chooser | same |
| everything else | the command, as the classic toolbar | same |

The command surface opens the same windows (it opens the classic names, which the routing table
sends on); its "Search my inventory for ..." opens the native Inventory with the search applied.
A native panel's "Open
classic ..." row opens the classic window.

## Test steps (owner)

1. **Start.** Launch with `--set UIRenderer 2 --set UINewWindowsDev 1` (`UIRenderer 2` needs a
   restart if it was not already set).
2. **Tool grid.**
   - Hover the small tab at the bottom centre: the grid slides up. Move away: it goes after a
     moment.
   - Click its grip: it stays (the grip lit). Click again to unlock.
3. **Conversations.** Open Conversations from the grid.
   - Type in nearby chat. Try Ctrl+Enter (shout), Up (last line) and Tab after typing the start of
     a nearby name.
   - Move the window by its title, resize it by the corner, drag it near an edge (it snaps) and
     minimise it.
4. **People.** Open People.
   - Right-click a friend: try IM (it opens in Conversations), Profile and Offer teleport.
   - Try the Groups list, the filter, and Esc (it lets the window go; it stays open).
5. **Inventory** (Ctrl+I, its button or the command surface's "Search my inventory for ...").
   - Open it, open folders and search. Wear and take off an item, delete a test item (you
     are asked first), and drag an object onto the ground.
   - "New window" opens a second inventory window.
6. **Saved state.** Relaunch: the windows come back where they were.

### Conversations rail follow-up

The rail slides over 180ms with eased width, reserving the same width in the
flex layout so messages, the header and compose row reflow together. Only its
clickable rows or keyboard focus expand it; empty rail space does not. Capture
is marked dirty during the short transition without rebuilding the chat model.

Grouped headers have a single hover timestamp. Avatar-name cards print inline
only for a person posting the link. Object/system name links and other avatar
links without a matching printed card show a pointer-adjacent, screen-clamped
hover card using the existing cached profile presentation. Nearby omits presence
dots; lists where presence is informative keep them.

Avatar links inside messages use the same classic avatar context-menu builder as
sender headers and rail bubbles, targeting the linked person even in object or
system chat. Reply to resolves that person's cached display name at click time.
P2P headers offer Zoom in only while the classic connected-region rule permits
it, refreshed on the existing metadata poll and rechecked at activation.

### Inline requests

Native Conversations reads live LLNotifications forms for inline offers and
visible teleport/friend/inventory/group/payment/permission requests. Buttons use
form names, labels and enable rules; clicks revalidate and pass the existing
response template to the existing responder. No inventory, teleport or payment
protocol is implemented by the native view. Classic group-notice attachment
buttons delegate to the live group toast's handlers and share its outcome state.
Answers, cancellation, expiry and reposted forms update in the existing metadata
poll, including responses from other UI. Supplemental requests without an IM are
shown in Nearby; no new session is started. Retention is capped at 128 references
per window and 80 materialised rows. Core toasts remain available at overflow.


Native resident names use the cached display name independently of classic name-tag preferences.
More > **Append (username) to display names** (also searchable in the command surface) controls
`UINewShowUsernames`, default off. The optional account suffix is omitted for default/equal names.
People and the contacts picker sort by display name and match both names, even with the suffix off.
Unknown UUIDs show Loading... until the existing async name cache resolves them. Object/group/system
names and explicit user-authored link labels are not reformatted.


Settings also absorbs performance/statistics and viewer-meta controllers, with independent `settings_monitor` chart/tree pop-outs. Both are available with the new interface independent of the development window gate. See [native Settings](newui-preferences.md) for destinations, callback authority, numeric validity and CPU/software validation.
