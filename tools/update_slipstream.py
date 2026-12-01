"""One-click updater for Slipstream - Dog Edition on Windows."""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
from pathlib import Path

DOG_RELEASES_API = "https://api.github.com/repos/TheOmnom/Slipstream-Dog-Edition/releases?per_page=10"
UPSTREAM_RELEASES_API = "https://git.slipstreamviewer.org/api/v1/repos/sky_line/Slipstream/releases?limit=10"
DEFAULT_INSTALL_DIR = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "Slipstream"
DEFAULT_APPDATA_DIR = Path(os.environ.get("APPDATA", "")) / "SlipstreamViewer"
REPO_ROOT = Path(__file__).resolve().parent.parent


def find_dlss_sdk(explicit: Path | None) -> Path | None:
    candidates: list[Path] = []
    if explicit:
        candidates.append(explicit)
    env_sdk = os.environ.get("DLSS_SDK_DIR")
    if env_sdk:
        candidates.append(Path(env_sdk))
    candidates.extend([
        REPO_ROOT.parent / "slipstream_dlss_build" / "DLSS",
        REPO_ROOT.parent / "DLSS",
        Path(r"C:\src\DLSS"),
    ])
    for c in candidates:
        if c.exists() and (c / "include" / "nvsdk_ngx_vk.h").exists():
            return c
    return None


def find_cmake_bin() -> str | None:
    if shutil.which("cmake"):
        return None
    pf86 = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    vswhere = Path(pf86) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.exists():
        return None
    try:
        vs_path = subprocess.check_output(
            [str(vswhere), "-latest", "-products", "*", "-property", "installationPath"],
            text=True,
        ).strip()
        cand = Path(vs_path) / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake" / "CMake" / "bin"
        if (cand / "cmake.exe").exists():
            return str(cand)
    except Exception:
        pass
    return None


def parse_dog_version_tuple(s: str) -> tuple[int, ...]:
    dog_rev = 0
    m_dog = re.search(r"-dog\.(\d+)", s)
    if m_dog:
        dog_rev = int(m_dog.group(1))
        s = s[: m_dog.start()]
    nums = [int(x) for x in re.findall(r"\d+", s)]
    while len(nums) < 4:
        nums.append(0)
    return tuple(nums[:4] + [dog_rev])


def fetch_latest_release(api_url: str) -> dict | None:
    req = urllib.request.Request(
        api_url,
        headers={"User-Agent": "Slipstream-Dog-Edition-Updater", "Accept": "application/json"},
    )
    with urllib.request.urlopen(req, timeout=20) as resp:
        releases = json.loads(resp.read().decode("utf-8"))
    for rel in releases:
        if rel.get("draft") or rel.get("prerelease"):
            continue
        assets = rel.get("assets") or []
        setup_asset = next((a for a in assets if a.get("name", "").endswith("_Setup.exe")), None)
        if setup_asset:
            return rel
    return None


def get_installed_version(install_dir: Path) -> str:
    bd = install_dir / "build_data.json"
    if bd.exists():
        try:
            return json.loads(bd.read_text(encoding="utf-8")).get("Version", "0.0.0.0")
        except Exception:
            pass
    return "0.0.0.0"


def get_installed_dog_tag(install_dir: Path) -> str:
    dj = install_dir / "dog_edition.json"
    if dj.exists():
        try:
            data = json.loads(dj.read_text(encoding="utf-8"))
            if data.get("tag"):
                return str(data["tag"])
            if data.get("version"):
                return f"v{data['version']}-dog.1"
        except Exception:
            pass
    ver = get_installed_version(install_dir)
    if ver != "0.0.0.0":
        return f"v{ver}-dog.1"
    return "v0.0.0.0-dog.0"


def download_and_install(rel: dict, install_dir: Path) -> int:
    assets = rel.get("assets") or []
    setup = next(a for a in assets if a.get("name", "").endswith("_Setup.exe"))
    sums_asset = next((a for a in assets if a.get("name") == "SHA256SUMS"), None)

    url = setup["browser_download_url"]
    name = setup["name"]
    tmp_dir = Path(tempfile.mkdtemp(prefix="slipstream-dog-update-"))
    installer = tmp_dir / name

    print(f"Downloading {name} ...")
    req = urllib.request.Request(url, headers={"User-Agent": "Slipstream-Dog-Edition-Updater"})
    with urllib.request.urlopen(req, timeout=180) as resp, open(installer, "wb") as out:
        shutil.copyfileobj(resp, out)

    if sums_asset:
        req_s = urllib.request.Request(sums_asset["browser_download_url"], headers={"User-Agent": "Slipstream-Dog-Edition-Updater"})
        sums_txt = urllib.request.urlopen(req_s, timeout=30).read().decode("utf-8", errors="replace")
        expected = None
        for line in sums_txt.splitlines():
            parts = line.strip().split()
            if len(parts) >= 2 and parts[-1].lstrip("*") == name:
                expected = parts[0].lower()
                break
        if expected:
            actual = hashlib.sha256(installer.read_bytes()).hexdigest().lower()
            if actual != expected:
                print(f"ERROR: SHA256 mismatch for {name}: got {actual}, expected {expected}")
                return 1
            print(f"[OK] Installer SHA256 verified ({actual[:16]}...)")

    print(f"Running installer {name} (install target: {install_dir}) ...")
    res = subprocess.run([str(installer)], check=False)
    try:
        shutil.rmtree(tmp_dir, ignore_errors=True)
    except Exception:
        pass
    return res.returncode


def run_step(cmd: list[str], env: dict[str, str] | None = None) -> int:
    print(f"\n==> {' '.join(cmd)}")
    return subprocess.run(cmd, env=env, check=False).returncode


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Check if a newer Dog Edition (or --upstream) build is available")
    parser.add_argument("--upstream", action="store_true", help="Maintainer mode: pull upstream Forgejo Jetstream installer and re-apply patches")
    parser.add_argument("--apply-only", action="store_true", help="Skip downloading Setup.exe; re-apply patches/XUI/DLL to current install")
    parser.add_argument("--rebuild-dll", action="store_true", help="Force rebuilding slipstream_ngx.dll even if already installed")
    parser.add_argument("--dlss-sdk-dir", type=Path, default=None, help="Path to NVIDIA DLSS SDK clone")
    parser.add_argument("--install-dir", type=Path, default=DEFAULT_INSTALL_DIR)
    parser.add_argument("--appdata-dir", type=Path, default=DEFAULT_APPDATA_DIR)
    args = parser.parse_args()

    installed_ver = get_installed_version(args.install_dir)
    installed_tag = get_installed_dog_tag(args.install_dir)

    if args.upstream:
        print(f"Installed Slipstream version: {installed_ver} ({installed_tag})")
        latest_rel = None
        latest_ver = installed_ver
        if not args.apply_only or args.check:
            try:
                latest_rel = fetch_latest_release(UPSTREAM_RELEASES_API)
                if latest_rel:
                    latest_tag = latest_rel.get("tag_name", "")
                    m = re.search(r"(\d+\.\d+\.\d+(?:\.\d+)?)", latest_tag)
                    latest_ver = m.group(1) if m else latest_tag
                    print(f"Latest upstream release:      {latest_tag} ({latest_ver})")
            except Exception as e:
                print(f"Warning: could not check upstream Forgejo releases ({e})")

        if args.check:
            if latest_rel and parse_dog_version_tuple(latest_ver) > parse_dog_version_tuple(installed_ver):
                print("Upstream update available! Run with --upstream to install and re-patch.")
                return 10
            print("Upstream matches your base Slipstream build.")
            return 0

        if not args.apply_only and latest_rel and parse_dog_version_tuple(latest_ver) > parse_dog_version_tuple(installed_ver):
            rc = download_and_install(latest_rel, args.install_dir)
            if rc != 0:
                print(f"ERROR: Installer exited with code {rc}")
                return rc
    elif not args.apply_only:
        print(f"Installed Dog Edition build: {installed_tag} ({installed_ver})")
        latest_rel = None
        latest_tag = installed_tag
        try:
            latest_rel = fetch_latest_release(DOG_RELEASES_API)
            if latest_rel:
                latest_tag = latest_rel.get("tag_name", installed_tag)
                print(f"Latest Dog Edition release:  {latest_tag}")
        except Exception as e:
            print(f"Warning: could not check Dog Edition GitHub releases ({e})")
            if args.check:
                return 1

        has_newer = bool(latest_rel and parse_dog_version_tuple(latest_tag) > parse_dog_version_tuple(installed_tag))
        if args.check:
            if has_newer:
                print(f"Dog Edition update available ({installed_tag} -> {latest_tag})! Run Update-Slipstream.bat to update.")
                return 10
            print(f"You are already on the latest Dog Edition build ({latest_tag}).")
            return 0

        if has_newer:
            rc = download_and_install(latest_rel, args.install_dir)
            if rc != 0:
                print(f"ERROR: Installer exited with code {rc}")
                return rc
            return run_step([sys.executable, str(REPO_ROOT / "tools" / "verify_install.py"), "--install-dir", str(args.install_dir), "--appdata-dir", str(args.appdata_dir)])
        print(f"You are already on the latest Dog Edition build ({latest_tag}).")
        return 0

    if not (args.install_dir / "SlipstreamViewer.exe").exists():
        print(f"ERROR: SlipstreamViewer.exe not found in {args.install_dir}")
        return 1

    # 1. Re-apply XUI, settings, and branding edits
    rc = run_step([sys.executable, str(REPO_ROOT / "tools" / "apply_custom_xui.py"), "--install-dir", str(args.install_dir)])
    if rc != 0:
        return rc

    # 2. Patch llwebrtc.dll Bluetooth HFP fix
    rc = run_step([sys.executable, str(REPO_ROOT / "tools" / "patch_llwebrtc_audio.py"), str(args.install_dir / "llwebrtc.dll")])
    if rc != 0:
        return rc

    # 3. Check viewer RVAs / symbol alignment
    sym_rc = run_step([sys.executable, str(REPO_ROOT / "tools" / "resolve_viewer_symbols.py"), "--exe", str(args.install_dir / "SlipstreamViewer.exe"), "--verify"])
    if sym_rc != 0:
        print("\nWARNING: Some SlipstreamViewer.exe RVAs shifted in this new build compared to viewer_rvas.h!")
        print("See the DRIFT lines above. Update contrib/ngxshim/src/viewer_rvas.h before rebuilding slipstream_ngx.dll,")
        print("and if syncing the fork too, run: python tools/sync_upstream.py")
        return sym_rc

    # 4. Build + install slipstream_ngx.dll if requested or missing
    shim_dst = args.appdata_dir / "dlss" / "slipstream_ngx.dll"
    if args.rebuild_dll or not shim_dst.exists():
        sdk_dir = find_dlss_sdk(args.dlss_sdk_dir)
        if not sdk_dir:
            print("\nWARNING: NVIDIA DLSS SDK folder not found; skipping slipstream_ngx.dll build.")
            print("Pass --dlss-sdk-dir <path> or set DLSS_SDK_DIR env var if you need to rebuild the DLL.")
        else:
            env = os.environ.copy()
            cmake_bin = find_cmake_bin()
            if cmake_bin:
                env["PATH"] = cmake_bin + os.pathsep + env.get("PATH", "")
            rc = run_step(
                ["powershell", "-ExecutionPolicy", "Bypass", "-File", str(REPO_ROOT / "contrib" / "ngxshim" / "build.ps1"), str(sdk_dir), str(args.appdata_dir / "dlss")],
                env=env,
            )
            if rc != 0:
                return rc

    # 5. Full verification
    return run_step([sys.executable, str(REPO_ROOT / "tools" / "verify_install.py"), "--install-dir", str(args.install_dir), "--appdata-dir", str(args.appdata_dir)])


if __name__ == "__main__":
    sys.exit(main())
