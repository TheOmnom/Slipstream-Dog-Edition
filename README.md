<p align="center">
  <img src="docs/assets/dog-edition-banner.png" alt="Slipstream — Dog Edition" width="100%">
</p>

<p align="center">
  <a href="https://github.com/TheOmnom/Slipstream-Dog-Edition/releases/latest">
    <img src="https://img.shields.io/github/v/release/TheOmnom/Slipstream-Dog-Edition?label=Download&color=38BDF8&style=for-the-badge" alt="Latest Release">
  </a>
  <img src="https://img.shields.io/badge/Platform-Windows%20x64-1E293B?style=for-the-badge&logo=windows" alt="Windows x64">
  <img src="https://img.shields.io/badge/Renderer-Vulkan%201.3%20%2B%20RT-F59E0B?style=for-the-badge" alt="Vulkan 1.3 + Ray Tracing">
  <img src="https://img.shields.io/badge/License-LGPL--2.1%20%2F%20MIT-10B981?style=for-the-badge" alt="License">
</p>

My personal fork of [Slipstream Viewer](https://git.slipstreamviewer.org/sky_line/Slipstream), the GPU-driven Vulkan Second Life viewer.

I didn't set out to maintain a viewer fork. I just kept fixing little things that bugged me in-world — Bluetooth headphones dropping into muddy phone-call mode, parcel music not auto-playing unless MOAP spam also auto-played on every shop sign, my selection beam leaking to other avatars even when turned off, mesh LODs failing to auto-fill, 15 years of unorganized inventory folders — until every Jetstream update turned into a half-hour chore of re-applying patches and editing XML files by hand.

So here it is all in one place, packaged on the **Releases** page and wired up so updating to a new Jetstream build takes about fifteen seconds.

> Upstream credit belongs completely to the Slipstream contributors for writing a legitimately modern Vulkan / ray-traced viewer from scratch. If you want stock Slipstream, grab it from [slipstreamviewer.org](https://slipstreamviewer.org). Nothing here is affiliated with Linden Lab or upstream Slipstream.

---

## Download & Install (Windows x64)

Grab the latest build from **[GitHub Releases](https://github.com/TheOmnom/Slipstream-Dog-Edition/releases/latest)**:

- **`Slipstream_Dog-Edition_<version>_Setup.exe`** — easiest option. Installs the viewer cleanly into `%LOCALAPPDATA%\Programs\Slipstream`, drops the prebuilt `slipstream_ngx.dll` shim into `%APPDATA%\SlipstreamViewer\dlss\`, and adds `Install-DLSS.bat` plus the offline Inventory Sorter to your Start Menu.
- **`Slipstream_Dog-Edition_<version>_win64.zip`** — portable unzip-and-run folder with everything already patched inside.
- **`Slipstream_Dog-Edition_<version>_Overlay.zip`** — lightweight patch pack (`slipstream_ngx.dll`, `Apply-Dog-Edition.bat`, `Install-DLSS.bat`, Inventory Sorter) if you already have stock Slipstream installed and just want the Dog Edition tweaks applied on top.

Every non-DLSS feature works out of the box right after installing. If you have an NVIDIA RTX GPU and want DLSS / Ray Reconstruction / Frame Generation enabled too, run **`Install-DLSS.bat`** once (takes ~15 seconds — see below).

---

## Enabling NVIDIA DLSS & Frame Generation (`Install-DLSS.bat`)

NVIDIA's RTX SDK license does not allow redistributing `nvngx_dlss*.dll` binaries inside open-source releases, so those three vendor files are left out of the download. Your **Dog Edition shim (`slipstream_ngx.dll`) IS already installed and pinned**, and **`Install-DLSS.bat`** puts NVIDIA's files in the right spot automatically once you download them:

1. Download the official **NVIDIA DLSS SDK** ZIP (**`Source code (zip)`** under Assets on the latest release) from **[github.com/NVIDIA/DLSS/releases](https://github.com/NVIDIA/DLSS/releases)**.
2. Run **`Install-DLSS.bat`** (inside the viewer folder or from Start Menu -> *Slipstream - Dog Edition -> Install NVIDIA DLSS DLLs*) — or simply **drag and drop the downloaded `.zip` right onto `Install-DLSS.bat`**.
   - It automatically pulls the clean **`rel/`** release builds (skipping watermarked `dev/` DLLs) and drops `nvngx_dlss.dll`, `nvngx_dlssd.dll`, and `nvngx_dlssg.dll` straight into `%APPDATA%\SlipstreamViewer\dlss\`.
   - No Python or Visual Studio install required — just PowerShell (built into Windows).
3. Restart Slipstream and pick DLSS under **Preferences -> Graphics -> Advanced** (or click the **Max DLSS** checkbox in Quick Prefs).

*(Note: NVIDIA's **DLSS Frame Generation** also requires Windows **Hardware-accelerated GPU scheduling** turned on in Settings -> System -> Display -> Graphics.)*

---

## What's different in Dog Edition

<p align="right">
  <img src="docs/assets/dog-edition-logo.png" alt="Dog Edition Pawprint Emblem" width="96" align="right">
</p>

Every change here solves a concrete annoyance I actually ran into:

- **Bluetooth headphones stay in stereo (`llwebrtc.dll` patch):** WebRTC on Windows loves opening your headset in `AudioCategory_Communications` (16 kHz mono HFP mode, which sounds like a tin can over VOIP). A tiny two-byte patch flips it to `AudioCategory_Media` so music, world audio, and headset playback stay crisp.
- **Parcel music auto-plays; prim media waits for a click:** Leave parcel radio streams auto-playing when you hop parcels while forcing Media on a Prim (MOAP) boards to stay silent until you click them yourself. Both checkboxes sit right under Preferences -> Sound & Media.
- **No more selection beam leaks:** In stock Slipstream 1.6/1.7, unchecking *Let others see my selection beam* stopped `BEAM`, `POINT`, and `SPHERE` packets, yet still let `SPIRAL`, `EDIT`, and `POINTAT` packets slip through so people nearby still saw you pointing at things you clicked. Turning off `SendSelectionBeam` now keeps all of them local.
- **Inventory Organizer + Disk Exporter:** Right-click any folder for **Organize...** (bulk category cleanup or pasteable `MKDIR` / `MOVE` / `TRASH` scripts) or **Export Folder to Disk...** for full-perm items in My Inventory and the Governor Linden Library (converts J2K textures cleanly to PNG, dumps scripts/notecards, writes a CSV manifest).
- **Offline Inventory Sorter app (`tools/inventory-sorter/`):** Browser-based sorter (no server, runs locally from disk) with sticky Pinned Folders that writes exact `Scripted Input` commands you can paste straight into the viewer.
- **Live IM / Chat Translator + Lang Match:** Plug in your Gemini API key once in an IM window and toggle **Translate: On/Off**. Flip **Lang Match: On** right beside it and your replies automatically match whatever language the other person just typed to you in that specific IM.
- **Unread Friend IM Glow:** Unread IMs from people on your friends list pulse in warm amber-gold both on the Conversations toolbar button and on their row so you actually spot them in a crowded chat stack.
- **Mesh Uploader Companion LOD Auto-Fill:** Pick your `_HIGH` file and let it fill `_MED`, `_LOW`, `_LOWEST`, `_PHYS`, or `LOD0`-`LOD3` across `.glb`, `.gltf`, `.dae`, and `.fbx` without fighting naming quirks.
- **One-Click `Max DLSS` Toggle:** One checkbox in Quick Prefs and Advanced Graphics cranks up RT GI (ReSTIR), RT Reflections, Full-Res RTAO, RT Mirrors, Ray Reconstruction, BC7 textures, and `-0.75` mip bias — and unchecking it restores every previous value instead of leaving your settings trashed.
- **`[N-O]` Fishing Spy (`Auto-Fish`):** Watches local chat for `[N-O]` rod messages and sends `Ctrl+N` / `Ctrl+X` cleanly via SDL events. Toggleable from the toolbar fish icon, World menu, or Quick Prefs.
- **Saner background defaults:** `BackgroundFPSLimit` bumped from `25` to `60`, plus relaxed media plugin concurrency defaults so multiple web panels don't choke each other.

For where every button lives in the UI, read [FEATURES.md](FEATURES.md).

---

## Keeping up with Slipstream updates

Because Slipstream cross-compiles the main Windows binary (`SlipstreamViewer.exe`) on Linux via `clang-cl` + `xwin`, recompiling the whole viewer locally on Windows every time a Jetstream build drops isn't necessary:

1. **In a repo checkout on Windows:** Double-click **`Update-Slipstream.bat`** when a new Jetstream build comes out. It checks Forgejo releases, verifies SHA-256, installs the update, merges XUI/settings edits, patches `llwebrtc.dll`, verifies `SlipstreamViewer.exe` hooks via [tools/resolve_viewer_symbols.py](tools/resolve_viewer_symbols.py), rebuilds `slipstream_ngx.dll` if needed, and runs a full check.
2. **All native C++ & XUI fixes also live cleanly on `main`:** `indra/newview/llhudmanager.cpp`, `llviewermedia.cpp`, `llviewerparcelmgr.cpp`, `llpanelnearbymedia.cpp`, `llmodelpreview.cpp`, plus all modified skins/settings. Rebase cleanly with `python tools\sync_upstream.py` and build a new GitHub Release anytime with `python tools\publish_release.py`.

Read [UPDATING.md](UPDATING.md) when the next Jetstream update hits.

---

## Repository tour

- `indra/newview/` — native viewer C++ fixes + Dog Edition XUI/settings changes
- `contrib/ngxshim/` — DLSS Super Resolution / Ray Reconstruction / Frame Generation shim + all 9 runtime modules (`viewer_rvas.h` holds all viewer offsets in one header)
- `tools/install_dlss.ps1` & `Install-DLSS.bat` — user-side `nvngx_dlss*.dll` installer
- `tools/update_slipstream.py` & `Update-Slipstream.bat` — 1-click Windows updater
- `tools/resolve_viewer_symbols.py` — PE64 `.pdata` + string xref analyzer (`--verify` / `--write`)
- `tools/publish_release.py` & `tools/dog_edition_installer.nsi` — package builder (`Setup.exe`, `win64.zip`, `Overlay.zip`, `SHA256SUMS`) and GitHub Release publisher
- `tools/inventory-sorter/` — offline inventory organizer web app
- `docs/assets/` — pawprint emblem, ICO, and README/Release banner

---

## Credits

- Upstream Slipstream Viewer (`sky_line/Slipstream`) — Vulkan engine, RT pipeline, Photo Studio, NSIS installer template, and the original `slipstream_ngx` DLSS shim (`contrib/ngxshim/LICENSE`, MIT).
- Linden Lab & Alchemy contributors — base Second Life viewer codebase (LGPL 2.1).
