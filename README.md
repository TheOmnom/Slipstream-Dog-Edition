# Slipstream — Dog Edition

<img src="indra/newview/icons/slipstream/png/slipstream-icon-128.png" width="84" alt="Slipstream">

My personal fork of [Slipstream Viewer](https://git.slipstreamviewer.org/sky_line/Slipstream), the GPU-driven Vulkan Second Life viewer.

I didn't set out to maintain a viewer fork. I just kept fixing little things that bugged me in-world — Bluetooth headphones dropping into muddy phone-call mode, parcel music not auto-playing unless MOAP spam also auto-played on every shop sign, my selection beam leaking to other avatars even when turned off, mesh LODs failing to auto-fill, 15 years of unorganized inventory folders — until every Jetstream update turned into a half-hour chore of re-applying patches and editing XML files by hand.

So here it is all in one place, set up so updating to a new Jetstream build takes about fifteen seconds.

> Upstream credit belongs completely to the Slipstream contributors for writing a legitimately modern Vulkan / ray-traced viewer from scratch. If you want stock Slipstream, grab it from [slipstreamviewer.org](https://slipstreamviewer.org). Nothing here is affiliated with Linden Lab or upstream Slipstream.

---

## What's different in Dog Edition

Every change here solves a concrete annoyance I actually ran into:

- **Bluetooth headphones stay in stereo (`llwebrtc.dll` patch):** WebRTC on Windows loves opening your headset in `AudioCategory_Communications` (16 kHz mono HFP mode, which sounds like a tin can over VOIP). A tiny two-byte patch flips it to `AudioCategory_Media` so music, world audio, and headset playback stay crisp.
- **Parcel music auto-plays; prim media waits for a click:** You can leave parcel radio streams auto-playing when you hop parcels while forcing Media on a Prim (MOAP) boards to stay silent until you click them yourself. Both checkboxes sit right under Preferences -> Sound & Media.
- **No more selection beam leaks:** In stock Slipstream 1.6/1.7, unchecking *Let others see my selection beam* stopped `BEAM`, `POINT`, and `SPHERE` packets, yet still let `SPIRAL`, `EDIT`, and `POINTAT` packets slip through so people nearby still saw you pointing at things you clicked. Now turning off `SendSelectionBeam` actually keeps it local.
- **Inventory Organizer + Disk Exporter:** Right-click any folder for **Organize...** (bulk category cleanup or pasteable `MKDIR` / `MOVE` / `TRASH` scripts) or **Export Folder to Disk...** for full-perm items in My Inventory and the Governor Linden Library (converts J2K textures cleanly to PNG, dumps scripts/notecards, writes a CSV manifest).
- **Offline Inventory Sorter app (`tools/inventory-sorter/`):** Browser-based sorter (no server, runs locally from disk) with sticky Pinned Folders that generates exact `Scripted Input` commands you can paste straight into the viewer.
- **Live IM / Chat Translator + Lang Match:** Plug in your Gemini API key once in an IM window and toggle **Translate: On/Off**. Flip **Lang Match: On** right beside it and your replies automatically match whatever language the other person just typed to you in that specific IM.
- **Unread Friend IM Glow:** Unread IMs from people on your friends list pulse in warm amber-gold both on the Conversations toolbar button and on their row so you actually spot them in a crowded chat stack.
- **Mesh Uploader Companion LOD Auto-Fill:** Pick your `_HIGH` file and let it fill `_MED`, `_LOW`, `_LOWEST`, `_PHYS`, or `LOD0`-`LOD3` across `.glb`, `.gltf`, `.dae`, and `.fbx` without fighting naming quirks.
- **One-Click `Max DLSS` Toggle:** One checkbox in Quick Prefs and Advanced Graphics cranks up RT GI (ReSTIR), RT Reflections, Full-Res RTAO, RT Mirrors, Ray Reconstruction, BC7 textures, and `-0.75` mip bias — and unchecking it restores every previous value instead of leaving your settings trashed.
- **`[N-O]` Fishing Spy (`Auto-Fish`):** Watches local chat for `[N-O]` rod messages and sends `Ctrl+N` / `Ctrl+X` cleanly via SDL events. Toggleable from the toolbar fish icon, World menu, or Quick Prefs.
- **Saner background defaults:** `BackgroundFPSLimit` bumped from `25` to `60`, plus relaxed media plugin concurrency defaults so multiple web panels don't choke each other.

For walkthroughs and screenshots/locations in the UI, read [FEATURES.md](FEATURES.md).

---

## How this repo handles updates

Because Slipstream cross-compiles the main Windows binary (`SlipstreamViewer.exe`) on Linux via `clang-cl` + `xwin`, recompiling the entire viewer locally on Windows every time a Jetstream build drops isn't practical.

Instead, Dog Edition works two ways cleanly side by side:

1. **All viewer source changes live on `main`:** The native C++ fixes (`indra/newview/llhudmanager.cpp`, `llviewermedia.cpp`, `llviewerparcelmgr.cpp`, `llpanelnearbymedia.cpp`, `llmodelpreview.cpp`), XUI layouts, icons, and defaults are real commits rebased on top of upstream snapshots. If you build Slipstream from source on Linux, everything is baked straight into the binary.
2. **Instant Windows patching via `Update-Slipstream.bat`:** Every runtime feature (`contrib/ngxshim`) lives in the standalone `slipstream_ngx.dll` shim alongside DLSS 4.5 + Frame Generation. Double-clicking **`Update-Slipstream.bat`** downloads the newest official Jetstream installer, runs it, merges all XUI/settings edits, patches `llwebrtc.dll`, checks `SlipstreamViewer.exe` signatures with `tools/resolve_viewer_symbols.py`, rebuilds `slipstream_ngx.dll` if needed, and verifies every hook byte-for-byte.

Read [UPDATING.md](UPDATING.md) when the next Jetstream update hits.

---

## Quick start (Windows)

Requirements if rebuilding the optional DLSS + runtime hooks DLL yourself:
- Windows 10/11 x64 + official Slipstream installed in `%LOCALAPPDATA%\Programs\Slipstream`
- Python 3.10+ on `PATH`
- Only needed if rebuilding `slipstream_ngx.dll`: Visual Studio 2022/2026 (C++ desktop workload), Vulkan SDK, and your own clone of [NVIDIA/DLSS](https://github.com/NVIDIA/DLSS)

Run from a checkout of this repo:

```bat
Update-Slipstream.bat
```

Or to just re-apply all Dog Edition tweaks to your already-installed Slipstream without checking for a new setup download:

```bat
python tools\update_slipstream.py --apply-only --rebuild-dll
```

To open the standalone Inventory Sorter, double-click [tools/inventory-sorter/index.html](tools/inventory-sorter/index.html) in any browser — it runs completely offline on your own machine.

---

## Credits

- Upstream Slipstream Viewer (`sky_line/Slipstream`) — Vulkan engine, RT pipeline, Photo Studio, and the original `slipstream_ngx` DLSS shim (`contrib/ngxshim/LICENSE`, MIT).
- Linden Lab & Alchemy contributors — base Second Life viewer codebase (LGPL 2.1).
