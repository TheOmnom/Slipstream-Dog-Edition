# Updating Slipstream — Dog Edition

Upstream Slipstream pushes Jetstream test builds pretty often. This repo is structured so updating takes almost zero guesswork.

---

## Part 1: Checking for & Installing Dog Edition Updates

- **Inside Slipstream — Dog Edition:** Click **Help -> Check for Dog Edition updates** (or **Preferences -> Setup -> Check now**). The viewer checks `docs/update-feed.json` on this GitHub repository and opens the Dog Edition release/download page whenever a newer Dog Edition build (`v<version>-dog.<n>`) is live.
- **One-click Windows updater (no Python needed):** Launch **Check for Dog Edition Updates** from your Start Menu folder or double-click `Update-Dog-Edition.bat` (`tools/update_dog_edition.ps1`). It checks GitHub Releases, verifies `SHA256SUMS`, and launches the latest `Slipstream_Dog-Edition_*_Setup.exe`.
- **From this repo (`Update-Slipstream.bat`):** By default, `Update-Slipstream.bat` / `python tools\update_slipstream.py` now checks **Dog Edition GitHub Releases** too.

### Maintainer Mode: Pulling a New Upstream Slipstream Drop (`--upstream`)

Close Slipstream first, or let the updater park any locked DLLs in `%TEMP%`, then run:

```bat
python tools\update_slipstream.py --upstream
```

Here is what `--upstream` does, in order:
1. Checks upstream Forgejo's releases API for the latest `Slipstream_*_Setup.exe` and compares it against your installed `build_data.json`.
2. If a newer upstream build is out, downloads the installer to `%TEMP%`, verifies its `SHA256` against upstream's `SHA256SUMS`, and runs it.
3. Re-applies all Dog Edition XUI/settings/branding/icon changes via `tools/apply_custom_xui.py` and validates that every modified XML parses cleanly.
4. Patches `llwebrtc.dll` via `tools/patch_llwebrtc_audio.py` so Bluetooth headsets stay in stereo Media mode.
5. Runs `tools/resolve_viewer_symbols.py --verify` against the new `SlipstreamViewer.exe`:
   - **If all symbols match (or once `viewer_rvas.h` is updated):** rebuilds `slipstream_ngx.dll` (if missing or `--rebuild-dll` was passed) into `%APPDATA%\SlipstreamViewer\dlss\`.
   - **If a new Slipstream build moved functions around:** it prints the exact `RVA_*` lines that shifted and stops *before* writing a mismatched DLL.
6. Runs `tools/verify_install.py` and checks all 13 detour prologues byte-for-byte.

### Useful flags

- **Just check if a new Dog Edition release is out:**
  `python tools\update_slipstream.py --check`
- **Check if a new upstream Forgejo Jetstream build is out:**
  `python tools\update_slipstream.py --upstream --check`
- **I already ran Setup.exe manually — just put my patches back:**
  `python tools\update_slipstream.py --apply-only --rebuild-dll`
- **Point to a specific NVIDIA DLSS SDK folder:**
  `python tools\update_slipstream.py --rebuild-dll --dlss-sdk-dir C:\path\to\DLSS`

---

## Part 2: When a new `SlipstreamViewer.exe` shifts RVAs

Upstream Slipstream rebuilds move function offsets inside `SlipstreamViewer.exe`. Because `tools/resolve_viewer_symbols.py` locates functions by `.rdata` strings, RTTI vtables, and `.pdata` unwind bounds rather than guessing blind byte patterns, run it first:

```bat
python tools\resolve_viewer_symbols.py --write
```

Any line marked `[DRIFT]` shows you the exact new `0x...` address that replaced the old one in `contrib\ngxshim\src\viewer_rvas.h` (`--write` updates those constants in place, while globals not yet in the dynamic resolver still keep their existing slots until verified). Check any prologue bytes printed beside `prologue=`, then run:

```bat
python tools\update_slipstream.py --apply-only --rebuild-dll
```

---

## Part 3: Syncing the Git fork itself with upstream (`upstream-sync`)

Upstream Slipstream's full Git history is over 2.1 GB (~62k commits), which is too huge to push straight to GitHub and tedious to clone fresh. To keep this repo fast while still doing true 3-way Git rebases when upstream changes:

- `upstream-sync` holds clean snapshot commits of upstream Slipstream (created with `commit-tree` from each upstream release/head tree).
- `main` sits directly on top of `upstream-sync` as clean, readable Dog Edition commits.

When you want to pull upstream's latest source changes onto your fork:

```bat
python tools\sync_upstream.py
```

(Pass `--ref jetstream-1.7.0.35` if you want a specific Jetstream tag instead of `main`, or `--dry-run` to peek first.)

If a rebase hits a conflict in an XUI file or `indra/newview/*.cpp`, fix the conflict like normal, finish with `git rebase --continue`, test your XMLs with:

```bat
python -I scripts\check\run.py --only xui --only framegen-abi --only framegen-addon
```

and push both branches to GitHub:

```bat
git push --force-with-lease origin main
git push origin upstream-sync
```

If you want to publish updated `Setup.exe`, `win64.zip`, and `Overlay.zip` packages to GitHub Releases right afterward, run:

```bat
python tools\publish_release.py --tag v<version>-dog.1
```

(Pass `--build-only` if you just want to generate the packages locally without uploading.)

---

## Field Notes / Troubleshooting

- **`apply_custom_xui.py` stopped with "anchor not found":** That means upstream actually refactored one of the XUI panels (for example renaming a button in `floater_quick_prefs.xml`). It bails out intentionally instead of corrupting the XML. Open the mentioned file in `%LOCALAPPDATA%\Programs\Slipstream\skins\...`, check the new widget name, and update the anchor in `tools/apply_custom_xui.py` + commit it under `indra/newview/skins/...`.
- **"Could not install slipstream_ngx.dll — file is locked":** Slipstream is still open (or closing in the background). Wait two seconds for `SlipstreamViewer.exe` to exit and run `Update-Slipstream.bat` again.
- **`cmake not found` during DLL rebuild:** `tools/update_slipstream.py` auto-checks Visual Studio 2022/2026's bundled CMake via `vswhere.exe`. If you run `contrib\ngxshim\build.ps1` directly from a terminal where VS's CMake isn't on `PATH`, either open a *Developer PowerShell for VS* or run via `tools/update_slipstream.py --rebuild-dll`.
