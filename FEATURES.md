# Features in Dog Edition

Where everything lives inside the viewer and how it actually behaves day to day.

---

## 1. Inventory Organizer & `Scripted Input`

Right-click any folder inside Inventory and pick **`Organize...`** (right above the normal `Open` separator).

Two ways to use it:
- **Quick Organize / Auto-Rules:** Tidies flat junk piles (clothing layers, objects, animations, landmarks, textures) into sane subfolders inside the selected folder.
- **Scripted Input:** Paste a plain text plan (`MKDIR`, `MOVE`, `TRASH` lines referencing item/folder UUIDs) exported from the standalone [Inventory Sorter](tools/inventory-sorter/index.html) web app and let the viewer run it cleanly against `LLInventoryModel` using native viewer admission rules.

Tip: `New Folder` (the normal SL context menu action) stays untouched right where you expect it.

---

## 2. Offline Inventory Sorter (`tools/inventory-sorter/`)

Open [tools/inventory-sorter/index.html](tools/inventory-sorter/index.html) in Chrome, Firefox, or Edge. Everything runs locally in your browser with zero uploads.

- Load an inventory dump / tree export.
- Drag or rule-sort folders, and pin your most-used destination folders into the **Pinned Folders** sidebar so they stay in sight while scrolling thousands of items.
- Export the finished batch as a `Scripted Input` script and paste it into **`Organize...`** inside Slipstream.

---

## 3. Full-Perm Folder Exporter to Disk

Right-click any folder (works in **My Inventory** *and* the **Governor Linden Library**) and choose **`Export Folder to Disk...`**.

What it saves:
- **Textures:** Fetches the J2K asset from Slipstream's cache/sim and decodes it to lossless `.png` on disk.
- **Scripts & Notecards:** Saved as readable `.lsl` / `.txt` files.
- **Manifest:** Writes a CSV summary of every exported item, asset UUID, permissions, and relative output path.

Only items where you hold full permissions (`MODIFY | COPY | TRANSFER`) — or public Library items — are exported, keeping creator permissions respected.

---

## 4. Live IM & Chat Translator + Per-IM `Lang Match`

Open any IM window and look right next to the chat search button:

- **`Translate: Off / On`:** Enables live AI translation for incoming and outgoing messages in that conversation (`Ctrl+Shift+T` settings also reachable via the gear icon beside it).
- **`Lang Match: Off / On`:** When both `Translate` and `Lang Match` are **On**, whatever you type out is translated directly into **the language detected in the last real message the other person sent you in that IM**.
  - Short filler like `"ok"`, `"haha"`, or emojis won't clobber the detected language.
  - Even if they messaged you *before* you toggled `Translate` on, clicking `Lang Match: On` catches up on the incoming language in the background.
  - Turning `Lang Match: Off` goes back to your default configured **Outgoing Language**.
- **Gear button:** Opens the settings dialog to choose your **AI Translation Provider** (**Gemini API**, **Antigravity CLI (`agy`)**, **Grok CLI (`grok`)**, **xAI Grok Direct API**, **OpenAI API**, **OpenRouter API**, **Local / Custom OpenAI API** such as Ollama/LM Studio, or **Custom CLI Command**), configure its endpoint/CLI command & API key (saved per-provider locally in `%APPDATA%\SlipstreamViewer\gemini_translate.ini`, never committed to git), default outgoing/incoming languages (137 languages supported, including Mohawk), and per-provider **Translation Model**. Outgoing messages run on a dedicated fast-lane thread with HTTP keep-alive or hidden subprocess piping, backed by a parallel incoming worker pool so heavy club chat won't stall your replies.

---

## 5. Unread Friend IM Pulsing Glow

Missed IM tabs buried behind ten group chats are annoying. Whenever an unread IM arrives from someone on your friends list:
- Their row in the Conversations floater pulses gently in warm amber-gold.
- The Conversations toolbar button itself pulses in the same amber-gold until you open/read their session, then goes right back to normal.

---

## 6. Bluetooth Stereo Fix (`llwebrtc.dll`)

By default, WebRTC on Windows initializes its WASAPI audio client with `AudioCategory_Communications` (`0x03`). On Bluetooth headphones (Sony WH-1000XM6, AirPods, Bose, etc.), Windows responds by switching the whole headset into 16 kHz mono Hands-Free (`HFP`) mode the instant the viewer opens audio/voice — trashing your music and game sound.

`tools/patch_llwebrtc_audio.py` finds the `SetClientProperties` immediate values inside `llwebrtc.dll` and swaps `0x03` to `0x0B` (`AudioCategory_Media`), keeping an untouched `.bak_orig` backup beside it. Music stays full-band stereo while voice still works if you use a separate desktop/headset mic.

---

## 7. Split Parcel Music vs. Media on a Prim (MOAP)

Open **Preferences -> Sound & Media -> General** right under *Auto-play HUD media*:

- **`Auto-play parcel music stream` (`SlipstreamAutoPlayMusic`, default On):** Plays parcel audio streams automatically as you move between parcels, even if `Auto-play media` is set to **Never**.
- **`Auto-play media on prims (MOAP)` (`SlipstreamAutoPlayPrimMedia`, default Off):** Keeps in-world prim media boards (TVs, club Tip Jars, vendor panels) dormant until you actually click the prim face yourself.

---

## 8. True `SendSelectionBeam` Privacy Fix

Second Life's viewer code checks **Let others see my selection beam** (`SendSelectionBeam = false`) only for legacy `BEAM`, `POINT`, and `SPHERE` effect IDs (`7`, `9`, `11`). It misses `LL_HUD_EFFECT_SPIRAL` (`12`), `LL_HUD_EFFECT_EDIT` (`13`), and `LL_HUD_EFFECT_POINTAT` (`15`), which are the exact packets other people's viewers still use to draw your click/edit target and arm pointing when **Enable Selection Hints** (`EnableSelectionHints`) is on.

Dog Edition fixes this both in `indra/newview/llhudmanager.cpp` (source builds) and at runtime via `selection_beam_fix.cpp` in `slipstream_ngx.dll`: when `SendSelectionBeam` is off, `SPIRAL`, `EDIT`, and `POINTAT` target packets stay on your screen only (while still letting a `POINTAT_TARGET_CLEAR` packet through if you turn the setting off mid-edit).

---

## 9. Mesh Uploader Companion LOD Auto-Fill

When picking a High-LOD mesh in the Mesh Uploader (`_HIGH`, `_HI`, `_LOD3`, or even Unreal-style `_LOD0`), Dog Edition scans the same folder case-insensitively across `.glb`, `.gltf`, `.dae`, and `.fbx` and auto-fills `MED`, `LOW`, `LOWEST`, and `PHYS` using `_`, `-`, or space separators — plus standalone filenames (`high.glb` -> `med.glb`, `low.glb`, `lowest.glb`, `phys.glb`).

---

## 10. One-Click `Max DLSS` Toggle + Revert

Checking **`Max DLSS`** (available both in **Quick Prefs** and in **Preferences -> Graphics -> Advanced** beside Ray Reconstruction) snapshots your current graphics CVARs to `%APPDATA%\SlipstreamViewer\max_dlss_prev.ini`, then turns on:
- DLSS + Ray Reconstruction Auto
- RT GI (ReSTIR), RT Reflections, Full-Res RTAO, RT Mirrors
- Full-Res DLSS Signals, High-Quality BC7 textures, sharper `-0.75` mip bias

Uncheck it anytime and every snapped value reverts right back to where you had it.

---

## 11. `[N-O]` Fishing Spy (`Auto-Fish`)

Watches Slipstream's chat log for `[N-O]` Fishing rod status lines (`You cast your line` / `You set the hook and reel`) and dispatches `Ctrl+N` / `Ctrl+X` via SDL3 keyboard events so your in-world gestures fire reliably without stealing OS focus.

Toggleable from:
- The toolbar fish icon (**Auto-Fish**, drag onto any toolbar from Toolbar Buttons if not pinned)
- Top menu: **World -> Auto-Fish ([N-O] Fishing Spy)**
- **Quick Prefs** (`Auto-Fish ([N-O] Fishing Spy)` checkbox at the bottom)

---

## 12. External API Overlay (`127.0.0.1:47621`)

Resizable in-viewer overlay window designed for external tools (such as realtime voice/chat translators, captions, or alerts). See **[docs/OVERLAY_API.md](docs/OVERLAY_API.md)** for full HTTP/JSON endpoints and examples.

- **Dockable toolbar button:** Add **Overlay** to any dock from **Toolbar Buttons** (or open from **Avatar -> External Overlay...** / **Preferences -> Extras**).
- **Controls:** Adjustable bottom **Opacity** slider, **Clear** button, and a **Click-through** checkbox that lets clicks and scroll pass straight into the 3D world while keeping the checkbox itself clickable.
- **Images, Text & Fonts:** Supports colored/prefixed scrolling text, live in-place line updates (`/update`), inline images (`image_base64` / `image_path`), a resizable pinned image slot (`POST /api/v1/image`), 5 preset font sizes (`small`, `medium`, `large`, `xlarge`, `huge` + custom sizes), and OS system fonts (`font_family` / `font_path`, `GET /api/v1/fonts`).

---

## 13. Object / Foliage Brush Mode

Open from **Build -> Object Brush...** or add the dockable **Object Brush** button to any toolbar via **Toolbar Buttons**.

- **Brush Palette:** Drag and drop any copy-permitted inventory Objects or Folders into the palette list, tune per-item **Wt + / Wt -** relative spawn weights, or remove/clear items.
- **Painting & Hotkeys:** Toggle **Brush Mode: ON** and click or drag across your ground/surface inside the live projected circle. Resize the brush with **`[` / `]`** or **`Shift+Scroll`**, hold **`Alt`** to orbit/move your camera cleanly, and press **`Esc`** to exit Brush Mode.
- **Scatter & Placement Controls:** Configure **Brush Size (m)**, **Objects / Click** density, **Min Spacing (m)** (prevents trunk stacking), **Placement Order** (*Random (Weighted)*, *Balanced Shuffle*, *Sequential*), **Random rotation (0 - 360 deg)**, **Scale Jitter (%)**, **Ground Sink (m)**, **Paint onto mesh / prims (not terrain only)** (unchecked paints terrain-only; checked includes prims/mesh surfaces too), and **Align upright axis to ground slope**.
- **Safety & Undo:** **Parcel LI Safety Reserve** automatically stops painting once free parcel Land Impact drops to your buffer, **Stop Queue** cancels pending placements, and **Undo Last Stroke** (`Ctrl+Z`) de-rezzes everything placed in the most recent stroke.

---

## 14. Graphics Setup & Firestorm Video Migration

Open from **Preferences -> Graphics -> Graphics Setup / Firestorm Import...** (also offered once gently on first run).

- **Hardware & VRAM Detection:** Shows your detected GPU, rounded VRAM tier (`<=4 GB`, `6 GB`, `8 GB`, `12 GB`, `16+ GB`), laptop/mobile hints, ray-tracing capability, and whether DLSS DLLs are installed.
- **Three Setup Modes:**
  - **Copy Firestorm settings + Tune for my GPU (Recommended):** Reads Firestorm's `user_settings/settings.xml` (auto-detected or chosen via **Browse...**) and applies safe Vulkan/VRAM guardrails (such as `1024 px` texture caps and Adaptive compression on `6 GB` cards like a mobile RTX 3060) alongside a **Prioritize** choice (*Crowded Clubs*, *Balanced*, *High Visuals*).
  - **Recommended for my GPU only:** Fresh Slipstream Vulkan settings tuned for your GPU tier.
  - **Copy Firestorm settings as-is:** Imports mapped Firestorm video settings without GPU clamping.
- **Plain-English Preview & Undo:** Lists every **Setting**, **Change** (`old -> new`), and **Why** before you click **Apply**, and saves a disk snapshot (`user_settings/graphics_advisor_backup.xml`) so **Undo Last Apply** restores your previous setup cleanly anytime.
