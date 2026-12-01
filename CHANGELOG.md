# Changelog

## 1.7.0.34-dog.2 (2026-12-01)

- **IM & Chat Translator fixes and model selector (`contrib/ngxshim/src/chat_translator.cpp`):**
  - Fixed crash when toggling **Translate** inside an IM window (`RVA_PROCESS_STYLE_UPDATE` now points at `LLFloaterIMSessionTab::processChatHistoryStyleUpdate(bool)`, and outgoing IM hooks target `LLFloaterIMSession::sendMsg(const std::string&)` at `0x11D5190`).
  - Added **Translation Model** dropdown in Gemini Translator Settings (`gemini-3.5-flash-lite` default for busy clubs, `gemini-3.1-flash-lite`, `gemma-4-26b-a4b-it`, `gemini-3.6-flash`, `gemini-3.8-flash`, `gemini-4-hydrogen`, `gemini-4-neon`, or custom model ID) with live response timing in **Test API Key**.
  - Split outgoing user messages onto a dedicated fast-lane thread with warm TLS keep-alive sockets and fast-model failover, backed by a 2-thread LIFO incoming pool so crowded club chat doesn't stall or leak raw English.
- **Dog Edition retitling & update checker:**
  - Retitled viewer window, taskbar icon (`ll_icon.BMP` / `dog_branding.cpp`), About dialog (`slipstream_128.png` + `AboutHeader`), login/help menus, and notifications to **Slipstream - Dog Edition**.
  - Pointed the built-in viewer update checker (`Help -> Check for Dog Edition updates` via `docs/update-feed.json`), `Update-Slipstream.bat`, and the zero-Python `Update-Dog-Edition.bat` / `tools/update_dog_edition.ps1` directly at `https://github.com/TheOmnom/Slipstream-Dog-Edition/releases` (keeping `--upstream` in `tools/update_slipstream.py` for pulling new upstream Jetstream drops).

## 1.7.0.34-dog.1 (2026-12-01)

First public snapshot of **Slipstream — Dog Edition**, rebased on upstream `jetstream-1.7.0.34` (`0b0de59be6`).

### What's in this release
- **Viewer (`indra/newview/`):**
  - Fixed `SendSelectionBeam = false` leak in `LLHUDManager` so `SPIRAL`, `EDIT`, and `POINTAT` target packets stay local instead of still showing nearby avatars what you're clicking.
  - Added split parcel music (`SlipstreamAutoPlayMusic`, default on) vs. Media on a Prim (`SlipstreamAutoPlayPrimMedia`, default off) controls and sound preferences UI.
  - Expanded companion LOD / Physics file lookup in `LLModelPreview` (`_HIGH`/`_MED`/`_LOW`/`_LOWEST`/`_PHYS`, `LOD0`-`LOD3`, `.glb`/`.gltf`/`.dae`/`.fbx`).
  - Integrated all Dog Edition XUI additions (`floater_im_session.xml`, `menu_inventory.xml`, `floater_quick_prefs.xml`, `floater_preferences_graphics_advanced.xml`, `panel_preferences_sound_general.xml`, `menu_viewer.xml`, `commands.xml`, `strings.xml`, `textures.xml`, and `settings.xml` defaults).
- **Runtime Shim (`contrib/ngxshim/`, ABI `v1.4.1` with DLSS Frame Generation):**
  - Ported all 8 existing custom runtime modules to `1.7.0.34` and added `selection_beam_fix.cpp` as module #9.
  - Fixed Inventory Organizer `MKDIR` crash after upstream `1.7` changed `LLInventoryModel::createNewCategory` to an 8-argument `LLAdmission` ABI with a hidden `LLUUID` return pointer.
  - Centralized every `SlipstreamViewer.exe` offset into `contrib/ngxshim/src/viewer_rvas.h` instead of scattering magic addresses across 7 `.cpp` files.
- **Tools (`tools/` & `Update-Slipstream.bat`):**
  - Added `Update-Slipstream.bat` / `tools/update_slipstream.py` for 1-click installer updates, XUI merging, Bluetooth patching, shim rebuilds, and verification.
  - Added `Install-DLSS.bat` + `tools/install_dlss.ps1` so users can drop official NVIDIA `rel/` `nvngx_dlss*.dll` files straight from a downloaded SDK ZIP or folder without Python or Visual Studio.
  - Added `tools/publish_release.py` + `tools/dog_edition_installer.nsi` and pawprint branding assets (`docs/assets/`) to build `Setup.exe`, `win64.zip`, `Overlay.zip`, and `SHA256SUMS` cleanly for GitHub Releases.
  - Pinned `slipstream_ngx.dll` at load time (`GET_MODULE_HANDLE_EX_FLAG_PIN`) so runtime hooks stay active even when user-supplied NVIDIA `nvngx_dlss*.dll` files aren't installed yet.
  - Added `tools/resolve_viewer_symbols.py` to locate viewer RVAs dynamically and flag any drift before rebuilding `slipstream_ngx.dll`.
  - Bundled `tools/inventory-sorter/` (with sticky Pinned Folders) and `tools/patch_llwebrtc_audio.py` (`llwebrtc.dll` stereo Media fix).
  - Added `tools/sync_upstream.py` + `upstream-sync` branch tracking to keep Git rebases fast without exceeding GitHub's 2 GB push cap.
