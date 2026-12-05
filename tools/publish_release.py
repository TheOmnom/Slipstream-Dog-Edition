"""Build clean Slipstream - Dog Edition release packages (Setup.exe, win64.zip, Overlay.zip) and publish to GitHub Releases."""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_INSTALL_DIR = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "Slipstream"
DEFAULT_APPDATA_DIR = Path(os.environ.get("APPDATA", "")) / "SlipstreamViewer"
GITHUB_REPO = "TheOmnom/Slipstream-Dog-Edition"
NSIS_URL = "https://downloads.sourceforge.net/project/nsis/NSIS%203/3.11/nsis-3.11.zip"

RUNTIME_DIRS = [
    "app_settings",
    "character",
    "fonts",
    "llplugin",
    "res-sdl",
    "skins",
]

RUNTIME_FILES = [
    "SlipstreamViewer.exe",
    "SLPlugin.exe",
    "llwebrtc.dll",
    "SDL3.dll",
    "alut.dll",
    "amd_fidelityfx_framegeneration_vk.dll",
    "amd_fidelityfx_loader_vk.dll",
    "amd_fidelityfx_upscaler_vk.dll",
    "build_data.json",
    "ca-bundle.crt",
    "cube.dae",
    "featuretable.txt",
    "licenses.txt",
    "msvcp140.dll",
    "msvcp140_1.dll",
    "msvcp140_2.dll",
    "msvcp140_atomic_wait.dll",
    "msvcp140_codecvt_ids.dll",
    "openal32.dll",
    "openjp2.dll",
    "openxr_loader.dll",
    "slwhisper.dll",
    "vcruntime140.dll",
    "vcruntime140_1.dll",
    "vcruntime140_threads.dll",
]

FORBIDDEN_NAME_RE = re.compile(
    r"^(nvngx_dlss.*\.dll|chat_translator\.ini|gemini_translate.*\.ini|max_dlss_prev\.ini|.*\.(bak.*|old.*|dmp|tsv|key)|.*running.*)$",
    re.IGNORECASE,
)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def find_7z() -> Path:
    found = shutil.which("7z")
    if found:
        return Path(found)
    default_7z = Path(r"C:\Program Files\7-Zip\7z.exe")
    if default_7z.exists():
        return default_7z
    raise FileNotFoundError("7z.exe not found on PATH or C:\\Program Files\\7-Zip\\7z.exe")


def find_or_fetch_makensis() -> Path:
    found = shutil.which("makensis")
    if found:
        return Path(found)
    for c in (
        Path(r"C:\Program Files (x86)\NSIS\makensis.exe"),
        Path(r"C:\Program Files\NSIS\makensis.exe"),
    ):
        if c.exists():
            return c

    cache_dir = Path(tempfile.gettempdir()) / "nsis-3.11-cache"
    for p in cache_dir.rglob("makensis.exe"):
        return p

    cache_dir.mkdir(parents=True, exist_ok=True)
    zip_path = cache_dir / "nsis-3.11.zip"
    print(f"Fetching portable NSIS 3.11 into {cache_dir} ...")
    subprocess.run(["curl.exe", "-fsSL", NSIS_URL, "-o", str(zip_path)], check=True)
    seven_z = find_7z()
    subprocess.run([str(seven_z), "x", "-y", f"-o{cache_dir}", str(zip_path)], check=True, stdout=subprocess.DEVNULL)
    for p in cache_dir.rglob("makensis.exe"):
        return p
    raise FileNotFoundError("makensis.exe not found after extracting nsis-3.11.zip")


def get_version(install_dir: Path) -> str:
    bd = install_dir / "build_data.json"
    if bd.exists():
        return json.loads(bd.read_text(encoding="utf-8")).get("Version", "1.7.0.34")
    return "1.7.0.34"


def audit_stage(stage_dir: Path) -> None:
    bad: list[str] = []
    for p in stage_dir.rglob("*"):
        if not p.is_file():
            continue
        if FORBIDDEN_NAME_RE.match(p.name):
            bad.append(str(p.relative_to(stage_dir)))
    if bad:
        raise RuntimeError(f"Refusing to package forbidden/proprietary/local files: {bad[:10]}")


def write_dog_readme(dest: Path, version: str) -> None:
    text = f"""Slipstream - Dog Edition ({version})
=====================================

Included in this package:
  - Pre-patched Slipstream Viewer ({version}) with:
      * Bluetooth headphone stereo fix (llwebrtc.dll)
      * Selection beam full privacy fix (SendSelectionBeam = Off)
      * Split parcel music auto-play vs. click-to-activate MOAP prim media
      * Inventory Organizer (Organize... + Scripted Input), Folder Disk Exporter
      * Live IM Translator + Per-IM Lang Match + Unread Friend IM Glow
      * Mesh Uploader companion LOD auto-fill & One-Click Max DLSS toggle (+ full-res RT shadows revert)
      * Preferences -> Extras: Firestorm log/AO importer, optional Firestorm AO controller, Enhanced Stars & Star Density slider
      * Fixed no-copy inventory transfer desync & 16 GB GPU VRAM tier detection
      * [N-O] Fishing Spy (Auto-Fish) & Offline Inventory Sorter (tools\\inventory-sorter\\)
      * External API Overlay window (resizable, opacity/click-through, localhost HTTP/JSON/image API — see OVERLAY_API.md)
      * Object / Foliage Brush Mode (Build -> Object Brush...) for painting copyable objects or folders onto terrain or mesh/prims

Enabling NVIDIA DLSS (Super Resolution / Ray Reconstruction / Frame Generation):
  NVIDIA's SDK license does not allow redistributing nvngx_dlss*.dll inside
  open-source releases. Your Dog Edition shim (slipstream_ngx.dll) is already
  included, so all Dog Edition features work immediately. To turn on DLSS:

  1. Download the official NVIDIA DLSS SDK ZIP from:
       https://github.com/NVIDIA/DLSS/releases
     (Click "Source code (zip)" under the latest release's Assets.)
  2. Double-click Install-DLSS.bat in this folder (or drag-and-drop the
     downloaded ZIP directly onto Install-DLSS.bat).
  3. Restart Slipstream and pick DLSS under Preferences -> Graphics -> Advanced.

Full documentation:
  https://github.com/{GITHUB_REPO}
"""
    dest.write_text(text, encoding="utf-8")


def write_apply_overlay_bat(dest: Path) -> None:
    bat = r"""@echo off
setlocal
cd /d "%~dp0"
echo === Applying Slipstream - Dog Edition Overlay ===
python "%~dp0tools\apply_custom_xui.py"
if %ERRORLEVEL% NEQ 0 goto :fail
python "%~dp0tools\patch_llwebrtc_audio.py" "%LOCALAPPDATA%\Programs\Slipstream\llwebrtc.dll"
if %ERRORLEVEL% NEQ 0 goto :fail
powershell -NoProfile -ExecutionPolicy Bypass -Command "$dlss = Join-Path $env:APPDATA 'SlipstreamViewer\dlss'; New-Item -ItemType Directory -Force -Path $dlss | Out-Null; Copy-Item -LiteralPath '%~dp0slipstream_ngx.dll' -Destination (Join-Path $dlss 'slipstream_ngx.dll') -Force; Write-Host ('[OK] Installed slipstream_ngx.dll -> ' + $dlss)"
if %ERRORLEVEL% NEQ 0 goto :fail
echo.
echo [OK] Overlay applied! To also install NVIDIA DLSS DLLs, run Install-DLSS.bat.
pause
exit /b 0
:fail
echo.
echo ERROR: Overlay step failed (exit %ERRORLEVEL%). Make sure Python 3.10+ is on PATH and Slipstream is closed.
pause
exit /b 1
"""
    dest.write_text(bat, encoding="utf-8")


def compute_feed_build(version: str, tag: str) -> tuple[str, str]:
    parts = [int(x) for x in re.findall(r"\d+", version)[:4]]
    while len(parts) < 4:
        parts.append(0)
    m_dog = re.search(r"-dog\.(\d+)", tag)
    dog_rev = int(m_dog.group(1)) if m_dog else 1
    feed_build = f"{parts[0]}.{parts[1]}.{parts[2]}.{parts[3] * 100 + dog_rev}"
    label = f"{version} (dog.{dog_rev})"
    return feed_build, label


def update_feed_json(tag: str, version: str) -> str:
    feed_build, label = compute_feed_build(version, tag)
    feed = {
        "build": feed_build,
        "label": label,
        "notes_url": f"https://github.com/{GITHUB_REPO}/releases/tag/{tag}",
        "downloads": {
            "windows_setup": f"https://github.com/{GITHUB_REPO}/releases/download/{tag}/Slipstream_Dog-Edition_{version}_Setup.exe",
            "windows_zip": f"https://github.com/{GITHUB_REPO}/releases/download/{tag}/Slipstream_Dog-Edition_{version}_win64.zip",
        },
    }
    feed_path = REPO_ROOT / "docs" / "update-feed.json"
    feed_path.parent.mkdir(parents=True, exist_ok=True)
    feed_path.write_text(json.dumps(feed, indent=2) + "\n", encoding="utf-8")
    return feed_build


def stage_viewer(stage_dir: Path, install_dir: Path, shim_dll: Path, version: str, dog_tag: str, feed_build: str) -> None:
    print(f"Staging clean viewer tree into {stage_dir} ...")
    if stage_dir.exists():
        shutil.rmtree(stage_dir)
    stage_dir.mkdir(parents=True, exist_ok=True)

    for d in RUNTIME_DIRS:
        src_d = install_dir / d
        if not src_d.is_dir():
            raise FileNotFoundError(f"Missing runtime dir: {src_d}")
        shutil.copytree(
            src_d,
            stage_dir / d,
            ignore=shutil.ignore_patterns("*.bak*", "*.orig", "__pycache__", "*.pyc"),
        )

    for fn in RUNTIME_FILES:
        src_f = install_dir / fn
        if not src_f.is_file():
            raise FileNotFoundError(f"Missing runtime file: {src_f}")
        shutil.copy2(src_f, stage_dir / fn)

    shutil.copy2(shim_dll, stage_dir / "slipstream_ngx.dll")
    shutil.copy2(REPO_ROOT / "Install-DLSS.bat", stage_dir / "Install-DLSS.bat")
    shutil.copy2(REPO_ROOT / "Update-Dog-Edition.bat", stage_dir / "Update-Dog-Edition.bat")
    tools_dst = stage_dir / "tools"
    tools_dst.mkdir(parents=True, exist_ok=True)
    shutil.copy2(REPO_ROOT / "tools" / "install_dlss.ps1", tools_dst / "install_dlss.ps1")
    shutil.copy2(REPO_ROOT / "tools" / "update_dog_edition.ps1", tools_dst / "update_dog_edition.ps1")
    shutil.copytree(REPO_ROOT / "tools" / "inventory-sorter", tools_dst / "inventory-sorter")
    shutil.copy2(REPO_ROOT / "docs" / "assets" / "dog_edition.ico", stage_dir / "dog_edition.ico")
    shutil.copy2(REPO_ROOT / "indra" / "newview" / "res-sdl" / "ll_icon.BMP", stage_dir / "res-sdl" / "ll_icon.BMP")
    shutil.copy2(
        REPO_ROOT / "indra" / "newview" / "skins" / "default" / "textures" / "slipstream" / "slipstream_128.png",
        stage_dir / "skins" / "default" / "textures" / "slipstream" / "slipstream_128.png",
    )

    bd_path = stage_dir / "build_data.json"
    if bd_path.exists():
        bd = json.loads(bd_path.read_text(encoding="utf-8"))
        bd["AppName"] = "Slipstream - Dog Edition"
        bd_path.write_text(json.dumps(bd), encoding="utf-8")

    (stage_dir / "dog_edition.json").write_text(
        json.dumps(
            {
                "name": "Slipstream - Dog Edition",
                "tag": dog_tag,
                "version": version,
                "feed_build": feed_build,
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )

    staged_settings = stage_dir / "app_settings" / "settings.xml"
    if staged_settings.is_file():
        stxt = staged_settings.read_text(encoding="utf-8")
        stxt, n = re.subn(
            r'(<key>UpdateCheckFakeVersion</key>\s*<map>.*?<key>Value</key>\s*<string>)([^<]*)(</string>)',
            lambda m: f"{m.group(1)}{feed_build}{m.group(3)}",
            stxt,
            count=1,
            flags=re.DOTALL,
        )
        if n == 1:
            staged_settings.write_text(stxt, encoding="utf-8")

    shutil.copy2(REPO_ROOT / "docs" / "OVERLAY_API.md", stage_dir / "OVERLAY_API.md")
    write_dog_readme(stage_dir / "DOG_EDITION_README.txt", version)
    audit_stage(stage_dir)


def stage_overlay(overlay_dir: Path, shim_dll: Path, version: str) -> None:
    print(f"Staging overlay pack into {overlay_dir} ...")
    if overlay_dir.exists():
        shutil.rmtree(overlay_dir)
    overlay_dir.mkdir(parents=True, exist_ok=True)

    shutil.copy2(shim_dll, overlay_dir / "slipstream_ngx.dll")
    shutil.copy2(REPO_ROOT / "Install-DLSS.bat", overlay_dir / "Install-DLSS.bat")
    shutil.copy2(REPO_ROOT / "Update-Dog-Edition.bat", overlay_dir / "Update-Dog-Edition.bat")
    write_apply_overlay_bat(overlay_dir / "Apply-Dog-Edition.bat")
    write_dog_readme(overlay_dir / "DOG_EDITION_README.txt", version)

    t_dst = overlay_dir / "tools"
    t_dst.mkdir(parents=True, exist_ok=True)
    for script in ("apply_custom_xui.py", "patch_llwebrtc_audio.py", "install_dlss.ps1", "update_dog_edition.ps1", "verify_install.py"):
        shutil.copy2(REPO_ROOT / "tools" / script, t_dst / script)
    shutil.copytree(REPO_ROOT / "tools" / "inventory-sorter", t_dst / "inventory-sorter")

    # apply_custom_xui.py looks for repo branding + fish.svg when run from overlay
    (overlay_dir / "docs" / "assets").mkdir(parents=True, exist_ok=True)
    shutil.copy2(REPO_ROOT / "docs" / "assets" / "dog_edition.ico", overlay_dir / "docs" / "assets" / "dog_edition.ico")
    (overlay_dir / "indra" / "newview" / "res-sdl").mkdir(parents=True, exist_ok=True)
    shutil.copy2(REPO_ROOT / "indra" / "newview" / "res-sdl" / "ll_icon.BMP", overlay_dir / "indra" / "newview" / "res-sdl" / "ll_icon.BMP")
    slip_tex_dst = overlay_dir / "indra" / "newview" / "skins" / "default" / "textures" / "slipstream"
    slip_tex_dst.mkdir(parents=True, exist_ok=True)
    shutil.copy2(
        REPO_ROOT / "indra" / "newview" / "skins" / "default" / "textures" / "slipstream" / "slipstream_128.png",
        slip_tex_dst / "slipstream_128.png",
    )
    fish_dst = overlay_dir / "indra" / "newview" / "skins" / "default" / "textures" / "phosphor"
    fish_dst.mkdir(parents=True, exist_ok=True)
    shutil.copy2(
        REPO_ROOT / "indra" / "newview" / "skins" / "default" / "textures" / "phosphor" / "fish.svg",
        fish_dst / "fish.svg",
    )
    shutil.copy2(REPO_ROOT / "docs" / "OVERLAY_API.md", overlay_dir / "OVERLAY_API.md")
    xui_en_dst = overlay_dir / "indra" / "newview" / "skins" / "default" / "xui" / "en"
    xui_en_dst.mkdir(parents=True, exist_ok=True)
    for xui_name in ("floater_external_overlay.xml", "floater_object_brush.xml", "floater_fs_ao.xml", "floater_sl_viewer_import.xml"):
        shutil.copy2(
            REPO_ROOT / "indra" / "newview" / "skins" / "default" / "xui" / "en" / xui_name,
            xui_en_dst / xui_name,
        )
    audit_stage(overlay_dir)


def build_nsis_installer(stage_dir: Path, out_exe: Path, version: str) -> None:
    makensis = find_or_fetch_makensis()
    lists_dir = Path(tempfile.mkdtemp(prefix="slipstream-nsis-lists-"))
    try:
        inst_lines: list[str] = []
        uninst_lines: list[str] = []
        for entry in sorted(stage_dir.iterdir(), key=lambda p: p.name.lower()):
            if entry.is_dir():
                inst_lines.append(f'File /r "{entry}"')
                uninst_lines.append(f"D {entry.name}")
            else:
                inst_lines.append(f'File "{entry}"')
                uninst_lines.append(f"F {entry.name}")

        (lists_dir / "install_list.nsh").write_text("\n".join(inst_lines) + "\n", encoding="utf-8")
        (lists_dir / "uninstall_list.txt").write_text("\r\n".join(uninst_lines) + "\r\n", encoding="utf-8")

        icon_file = REPO_ROOT / "docs" / "assets" / "dog_edition.ico"
        nsi_file = REPO_ROOT / "tools" / "dog_edition_installer.nsi"
        cmd = [
            str(makensis),
            "/V2",
            "/INPUTCHARSET",
            "UTF8",
            f"/DVERSION={version}",
            f"/DDISPLAY_VERSION={version} Dog Edition",
            f"/DSRCDIR={stage_dir}",
            f"/DOUTFILE={out_exe}",
            f"/DICON_FILE={icon_file}",
            f"/DLISTS={lists_dir}",
            str(nsi_file),
        ]
        print("Building NSIS installer ...")
        subprocess.run(cmd, check=True)
    finally:
        shutil.rmtree(lists_dir, ignore_errors=True)


def get_github_token() -> str:
    res = subprocess.run(
        ["git", "credential-manager-core", "get"],
        input="protocol=https\nhost=github.com\n\n",
        text=True,
        capture_output=True,
        check=True,
    )
    for line in res.stdout.splitlines():
        if line.startswith("password="):
            return line.split("=", 1)[1].strip()
    raise RuntimeError("No GitHub token returned by git credential-manager-core")


def github_api(method: str, url: str, token: str, payload: dict | None = None) -> dict:
    data = json.dumps(payload).encode("utf-8") if payload is not None else None
    req = urllib.request.Request(
        url,
        data=data,
        method=method,
        headers={
            "Authorization": f"Bearer {token}",
            "Accept": "application/vnd.github+json",
            "User-Agent": "Slipstream-Dog-Edition-Publisher",
            "Content-Type": "application/json",
        },
    )
    with urllib.request.urlopen(req, timeout=60) as resp:
        body = resp.read().decode("utf-8").strip()
        return json.loads(body) if body else {}


def release_notes_md(tag: str, version: str) -> str:
    raw_banner = f"https://raw.githubusercontent.com/{GITHUB_REPO}/main/docs/assets/dog-edition-banner.png"
    return f"""![Slipstream - Dog Edition]({raw_banner})

Built on upstream **Slipstream Jetstream `{version}`** (`0b0de59be6`). Everything below is pre-patched, compiled, and verified against the `1.7.0.34` binary.

### Pick a download

- **`Slipstream_Dog-Edition_{version}_Setup.exe`** *(recommended for Windows)* — installs cleanly to `%LOCALAPPDATA%\\Programs\\Slipstream` with your custom XUI/settings, patched `llwebrtc.dll`, pinned `slipstream_ngx.dll`, Start Menu shortcuts, `Install-DLSS.bat`, and the offline Inventory Sorter.
- **`Slipstream_Dog-Edition_{version}_win64.zip`** — portable unzip-and-run Windows x64 archive (keep `slipstream_ngx.dll` beside `SlipstreamViewer.exe` or inside `%APPDATA%\\SlipstreamViewer\\dlss`).
- **`Slipstream_Dog-Edition_{version}_Overlay.zip`** — tiny drop-in patch kit (`slipstream_ngx.dll`, XUI/Bluetooth patchers, `Install-DLSS.bat`, Inventory Sorter) if you already have stock `Slipstream {version}` installed.
- **`SHA256SUMS`** — SHA-256 checksums for all three archives.

---

### Enabling NVIDIA DLSS & Frame Generation (user-side setup)

NVIDIA's RTX SDK license does not allow redistributing `nvngx_dlss*.dll` files directly inside third-party open-source releases, so those three vendor files are left out of the zip/installer. Your **Dog Edition shim (`slipstream_ngx.dll`) IS already installed**, so all non-DLSS features work on first launch — and turning DLSS on takes about 15 seconds:

1. Download the official **NVIDIA DLSS SDK** ZIP (`Source code (zip)`) from **[github.com/NVIDIA/DLSS/releases](https://github.com/NVIDIA/DLSS/releases)**.
2. Run **`Install-DLSS.bat`** (included inside the install folder, Start Menu under *Slipstream - Dog Edition -> Install NVIDIA DLSS DLLs*, or drag the downloaded `.zip` straight onto `Install-DLSS.bat`).
   - It automatically skips watermarked `dev/` DLLs and copies the clean `rel/` `nvngx_dlss.dll`, `nvngx_dlssd.dll`, and `nvngx_dlssg.dll` files right into `%APPDATA%\\SlipstreamViewer\\dlss\\`.
3. Restart Slipstream and pick DLSS under **Preferences -> Graphics -> Advanced** (or click the **Max DLSS** preset checkbox).

---

### What's Changed in `{tag}`

- **Object Brush Mode (`Build -> Object Brush...` or the dockable Object Brush toolbar button):** Lets you paint copyable objects or whole inventory folders directly into the world like a foliage/scatter brush instead of dragging and placing things one by one — great for forests, grass, rocks, clutter, or landscaping. Drag any copyable objects or folders into the Brush Palette, turn Brush Mode on, and click or drag across the ground to scatter them inside a live preview circle (resize on the fly with `[` / `]` or `Shift+Scroll`, hold `Alt` to move the camera). Includes per-item spawn weights, placement order (weighted random, balanced shuffle, or sequential), objects-per-click density, minimum spacing so trunks don't stack on top of each other, random rotation, scale jitter, ground sink, optional slope alignment, a toggle for terrain-only vs. painting onto mesh/prims too, a parcel Land Impact safety reserve so you don't accidentally max out your land, and one-click **Undo Last Stroke** (`Ctrl+Z`) / **Stop Queue**.
- **External API Overlay fonts:** Added 5 built-in font size presets (`small`, `medium`, `large`, `xlarge`, `huge`) plus support for picking custom sizes and installed OS system fonts via the localhost API (see `docs/OVERLAY_API.md`).
- **Chat / IM Translator expanded to 137 languages:** Expanded the alphabetical language list to 137 languages, including Mohawk.
- **Graphics & GPU fixes:** Reverted the experimental shader edits back to clean upstream `1.7.0.34` to get rid of bright-surface ghosting trails and blocky shadows when zooming out, and fixed GPU VRAM rounding so 16 GB cards properly detect as top-tier instead of falling just short.

**Full Changelog:** https://github.com/{GITHUB_REPO}/compare/v1.7.0.34-dog.6...{tag}
"""


def publish_to_github(tag: str, version: str, artifacts: list[Path]) -> str:
    token = get_github_token()
    base_api = f"https://api.github.com/repos/{GITHUB_REPO}/releases"
    notes = release_notes_md(tag, version)

    rel = None
    try:
        rel = github_api("GET", f"{base_api}/tags/{tag}", token)
        print(f"Found existing GitHub release {tag} (id={rel['id']}); updating notes and assets ...")
        rel = github_api(
            "PATCH",
            f"{base_api}/{rel['id']}",
            token,
            {"name": f"Slipstream - Dog Edition {version} ({tag})", "body": notes, "prerelease": False},
        )
    except urllib.error.HTTPError as e:
        if e.code != 404:
            raise
        rel = github_api(
            "POST",
            base_api,
            token,
            {
                "tag_name": tag,
                "target_commitish": "main",
                "name": f"Slipstream - Dog Edition {version} ({tag})",
                "body": notes,
                "draft": False,
                "prerelease": False,
            },
        )
        print(f"Created GitHub release {tag} (id={rel['id']})")

    existing_assets = {a["name"]: a["id"] for a in (rel.get("assets") or [])}
    hdr_fd, hdr_path = tempfile.mkstemp(prefix="gh-auth-hdr-", text=True)
    os.close(hdr_fd)
    try:
        Path(hdr_path).write_text(f"Authorization: Bearer {token}\n", encoding="utf-8")
        for art in artifacts:
            if art.name in existing_assets:
                github_api("DELETE", f"{base_api}/assets/{existing_assets[art.name]}", token)
            upload_url = f"https://uploads.github.com/repos/{GITHUB_REPO}/releases/{rel['id']}/assets?name={art.name}"
            print(f"Uploading {art.name} ({art.stat().st_size / (1024 * 1024):.2f} MB) ...")
            subprocess.run(
                [
                    "curl.exe",
                    "--fail",
                    "--retry",
                    "2",
                    "-sS",
                    "-H",
                    f"@{hdr_path}",
                    "-H",
                    "Accept: application/vnd.github+json",
                    "-H",
                    "Content-Type: application/octet-stream",
                    "--data-binary",
                    f"@{art}",
                    upload_url,
                ],
                check=True,
                stdout=subprocess.DEVNULL,
            )
    finally:
        try:
            Path(hdr_path).unlink()
        except OSError:
            pass
    return rel["html_url"]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", default="v1.7.0.34-dog.7", help="Release tag name (e.g. v1.7.0.34-dog.7)")
    parser.add_argument("--version", default="", help="Override viewer version (default: read from build_data.json)")
    parser.add_argument("--install-dir", type=Path, default=DEFAULT_INSTALL_DIR)
    parser.add_argument("--appdata-dir", type=Path, default=DEFAULT_APPDATA_DIR)
    parser.add_argument("--out-dir", type=Path, default=None, help="Output directory for built packages")
    parser.add_argument("--build-only", action="store_true", help="Build packages locally without uploading to GitHub")
    parser.add_argument("--keep-temp", action="store_true", help="Keep staged temp build directories after completion")
    args = parser.parse_args()

    version = args.version or get_version(args.install_dir)
    shim_dll = args.appdata_dir / "dlss" / "slipstream_ngx.dll"
    if not shim_dll.exists():
        raise FileNotFoundError(f"Missing compiled shim at {shim_dll}. Build contrib/ngxshim first.")

    feed_build = update_feed_json(args.tag, version)

    work_dir = Path(tempfile.mkdtemp(prefix="slipstream-dog-release-"))
    out_dir = args.out_dir or (work_dir / "dist")
    out_dir.mkdir(parents=True, exist_ok=True)
    seven_z = find_7z()

    viewer_stage = work_dir / "Slipstream-Dog-Edition_win64"
    overlay_stage = work_dir / f"Slipstream_Dog-Edition_{version}_Overlay"

    try:
        stage_viewer(viewer_stage, args.install_dir, shim_dll, version, args.tag, feed_build)
        stage_overlay(overlay_stage, shim_dll, version)

        setup_exe = out_dir / f"Slipstream_Dog-Edition_{version}_Setup.exe"
        win64_zip = out_dir / f"Slipstream_Dog-Edition_{version}_win64.zip"
        overlay_zip = out_dir / f"Slipstream_Dog-Edition_{version}_Overlay.zip"
        sums_file = out_dir / "SHA256SUMS"

        build_nsis_installer(viewer_stage, setup_exe, version)

        print(f"Packing {win64_zip.name} ...")
        subprocess.run(
            [str(seven_z), "a", "-tzip", "-mx=7", str(win64_zip), str(viewer_stage)],
            check=True,
            stdout=subprocess.DEVNULL,
        )

        print(f"Packing {overlay_zip.name} ...")
        subprocess.run(
            [str(seven_z), "a", "-tzip", "-mx=9", str(overlay_zip), str(overlay_stage)],
            check=True,
            stdout=subprocess.DEVNULL,
        )

        artifacts = [setup_exe, win64_zip, overlay_zip]
        lines = [f"{sha256_file(p)}  {p.name}" for p in artifacts]
        sums_file.write_text("\n".join(lines) + "\n", encoding="utf-8")
        artifacts.append(sums_file)

        print("\nBuilt artifacts:")
        for p in artifacts:
            print(f"  {p.name:44s} {p.stat().st_size / (1024 * 1024):7.2f} MB")

        if not args.build_only:
            rel_url = publish_to_github(args.tag, version, artifacts)
            print(f"\n[OK] Published GitHub Release: {rel_url}")
    finally:
        if not args.keep_temp and args.out_dir is None and not args.build_only:
            shutil.rmtree(work_dir, ignore_errors=True)
        elif args.out_dir is not None and not args.keep_temp:
            shutil.rmtree(work_dir, ignore_errors=True)

    return 0


if __name__ == "__main__":
    sys.exit(main())
