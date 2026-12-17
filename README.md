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

I didn't set out to maintain a viewer fork. I just kept fixing little things that bugged me in-world — Bluetooth headphones dropping into muddy phone-call mode, parcel music not auto-playing unless MOAP spam also auto-played on every shop sign, my selection beam leaking to other avatars even when turned off, Firestorm logs and `#AO` sets needing a clean path over, night-sky stars getting smeared away by upscalers, mesh LODs failing to auto-fill, 15 years of unorganized inventory folders, dragging trees and rocks out of inventory one by one instead of painting them with a brush — until every Jetstream update turned into a half-hour chore of re-applying patches and editing XML files by hand.

So here it is all in one place, packaged on the **Releases** page and wired up so updating to a new Jetstream build takes about fifteen seconds, with in-viewer update notifications when a new Dog Edition build ships.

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

## Feature Showcase

<table>
  <tr>
    <td colspan="2" align="center">
      <a href="docs/assets/preview-object-brush.png">
        <img src="docs/assets/preview-object-brush.png" alt="Object Brush Mode Showcase" width="100%">
      </a>
      <br>
      <sub><b>Object Brush Mode</b> — Paint copyable objects or entire inventory folders onto terrain or mesh/prims inside a live ground ring with weighted palettes, min spacing, random yaw &amp; scale jitter, Land Impact reserve guard, and one-click <i>Undo Last Stroke</i>.</sub>
    </td>
  </tr>
  <tr>
    <td colspan="2" align="center">
      <a href="docs/assets/preview-external-overlay.png">
        <img src="docs/assets/preview-external-overlay.png" alt="External API Overlay and Physical Night Sky Showcase" width="100%">
      </a>
      <br>
      <sub><b>External API Overlay &amp; Night Sky Controls</b> — Translucent, zero-focus-steal, click-through HUD driven over localhost HTTP/JSON (<code>127.0.0.1:47621</code>) with pinned &amp; inline images, paired with live <i>Physical Night Sky</i> &amp; <i>Enhanced Stars</i> controls.</sub>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <a href="docs/assets/preview-extras-prefs.png">
        <img src="docs/assets/preview-extras-prefs.png" alt="Preferences Extras Tab Showcase" width="100%">
      </a>
      <br>
      <sub><b>Preferences &rarr; Extras</b> — Firestorm teleport/location/chat log merger (with backup &amp; undo), non-destructive <code>#Firestorm/#AO</code> import &amp; AO controller, live <i>Night Sky &amp; Stars</i> controls, and <i>External API Overlay</i> toggles.</sub>
    </td>
    <td width="50%" align="center">
      <a href="docs/assets/preview-translator-im.png">
        <img src="docs/assets/preview-translator-im.png" alt="Live IM Translator and Unread Friend Glow Showcase" width="100%">
      </a>
      <br>
      <sub><b>Live IM Translator, <code>Lang Match</code> &amp; Unread Friend Glow</b> — Fast-lane multi-provider AI translation (Gemini, Antigravity CLI, Grok CLI, OpenAI/OpenRouter/local &amp; custom CLI), per-IM automatic language matching, and warm amber-gold unread friend pulses.</sub>
    </td>
  </tr>
</table>

---

## What's different in Dog Edition

<p align="right">
  <img src="docs/assets/dog-edition-logo.png" alt="Dog Edition Pawprint Emblem" width="96" align="right">
</p>

Every change here solves a concrete annoyance I actually ran into:

- **Object Brush Mode (`Build -> Object Brush...`):** Paint copyable objects or entire inventory folders directly into the world like a foliage/scatter brush instead of placing them one by one. Drag items into the Brush Palette, preview the live ground circle (`[` / `]` or `Shift+Scroll` to resize, `Alt` for camera), and customize per-item spawn weights, placement order, density, minimum spacing, random rotation, scale jitter, ground sink, slope alignment, terrain-only vs. mesh/prims targeting, a parcel Land Impact safety reserve, and one-click **Undo Last Stroke** (`Ctrl+Z`).
- **Graphics Setup & Firestorm Video Migration (`Preferences -> Graphics -> Graphics Setup / Firestorm Import...`):** Detects your GPU/VRAM tier and any Firestorm `settings.xml` (plus custom folders via **Browse...**), imports Firestorm video settings with safe VRAM guardrails for 4–8 GB cards so crowds don't blur textures, or applies tuned Vulkan presets (*Crowded Clubs*, *Balanced*, *High Visuals*) with a plain-English change preview, one-click **Undo Last Apply**, and a gentle one-time first-run offer.
- **External API Overlay (`127.0.0.1:47621`):** Translucent, resizable in-viewer overlay window with a dockable **Overlay** toolbar button, adjustable opacity slider, persistent geometry across show/hide/relogs, zero focus stealing, and a **Click-through** toggle that keeps itself clickable while camera drags pass through to the world. External scripts can push colored/prefixed lines, live in-place updates, inline images, 5 font size presets plus OS system fonts, and a pinned top image slot via localhost HTTP/JSON — see [docs/OVERLAY_API.md](docs/OVERLAY_API.md).
- **Preferences -> Extras — Firestorm Importer & AO Controller:** Non-destructively merge teleport history, typed location history, and nearby/IM chat transcripts from Firestorm (or another viewer) with automatic backup & undo, or switch on the expandable **Firestorm-style AO controller** with instant animation search, local preview, and one-click `#Firestorm/#AO` flag import.
- **Live Night Sky & Stars Controls:** Under **Preferences -> Extras**, toggle **Enhanced stars** (keeps sub-pixel stars crisp against FSR/DLSS upscaling), **Physical night sky** (real star catalogue & Milky Way panorama), and dial **Star density** (`0.00`–`3.00`) in real time with no restart needed.
- **Vulkan Rendering, GPU & Startup Fixes:** Keeps clean upstream `1.7.0.34` shaders, fixes GPU VRAM GB rounding so 16 GB cards classify into top-tier `GPU_CLASS_5`, speeds up cold/warm viewer startup, and includes a one-click **`Max DLSS`** checkbox (with full previous-CVAR snapshot & revert).
- **Multi-Provider Live IM / Chat Translator + Per-IM `Lang Match` + Model Selector:** Pick your AI translation provider in any IM window — **Gemini API (Google)**, **Antigravity CLI (`agy`)**, **Grok CLI (`grok`)**, **xAI Grok Direct API**, **OpenAI API**, **OpenRouter API**, **Local / Custom OpenAI-Compatible API (Ollama, LM Studio)**, or a **Custom CLI Command** (`{prompt}`, `{prompt_file}`, `{model}`, or stdin) — and toggle **Translate: On/Off** across 137 supported languages (including Mohawk). Flip **Lang Match: On** right beside it and your replies automatically match whatever language the other person just typed in that specific IM, backed by a dedicated fast-lane outgoing thread and parallel incoming worker pool.
- **Unread Friend IM Glow:** Unread IMs from people on your friends list pulse in warm amber-gold both on the Conversations toolbar button and on their row so you actually spot them in a crowded chat stack.
- **Bluetooth headphones stay in stereo (`llwebrtc.dll` patch):** WebRTC on Windows loves opening your headset in `AudioCategory_Communications` (16 kHz mono HFP mode, which sounds like a tin can over VOIP). A tiny two-byte patch flips it to `AudioCategory_Media` so music, world audio, and headset playback stay crisp.
- **Parcel music auto-plays; prim media waits for a click:** Leave parcel radio streams auto-playing when you hop parcels while forcing Media on a Prim (MOAP) boards to stay silent until you click them yourself. Both checkboxes sit right under Preferences -> Sound & Media.
- **No more selection beam leaks:** In stock Slipstream 1.6/1.7, unchecking *Let others see my selection beam* stopped `BEAM`, `POINT`, and `SPHERE` packets, yet still let `SPIRAL`, `EDIT`, and `POINTAT` packets slip through so people nearby still saw you pointing at things you clicked. Turning off `SendSelectionBeam` now keeps all of them local.
- **Inventory Organizer, Offline Sorter & Disk Exporter:** Right-click any folder for **Organize...** (bulk category cleanup or pasteable `MKDIR` / `MOVE` / `TRASH` scripts from the offline browser-based `tools/inventory-sorter/` with sticky Pinned Folders) or **Export Folder to Disk...** for full-perm items in My Inventory and the Governor Linden Library (converts J2K textures cleanly to PNG, dumps scripts/notecards, writes a CSV manifest) — plus fixed no-copy drop synchronization.
- **Mesh Uploader Companion LOD Auto-Fill:** Pick your `_HIGH` file and let it fill `_MED`, `_LOW`, `_LOWEST`, `_PHYS`, or `LOD0`-`LOD3` across `.glb`, `.gltf`, `.dae`, and `.fbx` without fighting naming quirks.
- **`[N-O]` Fishing Spy (`Auto-Fish`):** Watches local chat for `[N-O]` rod messages and sends `Ctrl+N` / `Ctrl+X` cleanly via SDL events. Toggleable from the toolbar fish icon, World menu, or Quick Prefs.
- **In-Viewer Update Notifications & Saner Defaults:** Notifies you on the login screen and in-world when a newer Dog Edition build is published on GitHub Releases, bumps `BackgroundFPSLimit` from `25` to `60`, and relaxes media plugin concurrency defaults.

For where every button lives in the UI, read [FEATURES.md](FEATURES.md) and [docs/OVERLAY_API.md](docs/OVERLAY_API.md).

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
- `docs/OVERLAY_API.md` — External API Overlay HTTP/JSON endpoint specification
- `docs/assets/` — pawprint emblem, ICO, README/Release banner, and UI showcase previews (`preview-*.png`)

---

## Credits

- Upstream Slipstream Viewer (`sky_line/Slipstream`) — Vulkan engine, RT pipeline, Photo Studio, NSIS installer template, and the original `slipstream_ngx` DLSS shim (`contrib/ngxshim/LICENSE`, MIT).
- Linden Lab & Alchemy contributors — base Second Life viewer codebase (LGPL 2.1).
