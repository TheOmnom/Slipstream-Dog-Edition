"""Verify a Slipstream - Dog Edition Windows installation end-to-end."""

import argparse
import hashlib
import json
import os
import re
import struct
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

DEFAULT_INSTALL_DIR = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "Slipstream"
DEFAULT_APPDATA_DIR = Path(os.environ.get("APPDATA", "")) / "SlipstreamViewer"
REPO_ROOT = Path(__file__).resolve().parent.parent


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_install(install_dir: Path, appdata_dir: Path) -> int:
    if not (install_dir / "SlipstreamViewer.exe").exists():
        print(f"FAIL: SlipstreamViewer.exe not found in {install_dir}")
        return 1

    # 1. Version info
    bd_path = install_dir / "build_data.json"
    if bd_path.exists():
        bd = json.loads(bd_path.read_text(encoding="utf-8"))
        print(f"[OK] Viewer: {bd.get('Channel')} {bd.get('Version')} (Commit {bd.get('Commit', 'n/a')})")
    else:
        print("[WARN] build_data.json missing")

    # 2. DLSS + Dog Edition shim DLL
    dlss_dir = appdata_dir / "dlss"
    shim_dst = dlss_dir / "slipstream_ngx.dll"
    if not shim_dst.exists():
        print(f"FAIL: Missing {shim_dst}")
        return 1
    dll_bytes = shim_dst.read_bytes()
    print(f"[OK] slipstream_ngx.dll ({shim_dst.stat().st_size} bytes) SHA256={sha256(shim_dst)}")

    for extra in ("nvngx_dlss.dll", "nvngx_dlssd.dll", "nvngx_dlssg.dll"):
        ep = dlss_dir / extra
        print(f"     {extra}: exists={ep.exists()}" + (f" ({ep.stat().st_size} bytes)" if ep.exists() else ""))

    for exp in (
        b"slip_nr_abi_version",
        b"slip_nr_fg_device_extensions",
        b"slip_nr_fg_caps",
        b"slip_nr_fg_create",
        b"slip_nr_fg_evaluate",
        b"slip_nr_fg_release",
    ):
        if exp not in dll_bytes:
            print(f"FAIL: Missing export {exp.decode()} in {shim_dst}")
            return 1
    print("[OK] v1.4.1 DLSS + Frame Generation exports present")

    # 3. Bluetooth HFP llwebrtc.dll patch
    webrtc_path = install_dir / "llwebrtc.dll"
    if not webrtc_path.exists():
        print(f"FAIL: Missing {webrtc_path}")
        return 1
    webrtc = webrtc_path.read_bytes()
    pat_unp = re.compile(rb"\xc7\x44\x24.\x10\x00\x00\x00\xc7\x44\x24.\x03\x00\x00\x00\x48\x8b\x01\x48\x8b\x80\x80\x00\x00\x00", re.DOTALL)
    pat_pat = re.compile(rb"\xc7\x44\x24.\x10\x00\x00\x00\xc7\x44\x24.\x0b\x00\x00\x00\x48\x8b\x01\x48\x8b\x80\x80\x00\x00\x00", re.DOTALL)
    u_hits, p_hits = list(pat_unp.finditer(webrtc)), list(pat_pat.finditer(webrtc))
    if u_hits or not p_hits:
        print(f"FAIL: llwebrtc.dll Bluetooth HFP check failed (unpatched={len(u_hits)}, patched={len(p_hits)})")
        return 1
    print(f"[OK] llwebrtc.dll Bluetooth HFP patch active ({len(p_hits)} Media sites, 0 Communications sites)")

    # 4. Detour prologues against SlipstreamViewer.exe (parse RVA constants from viewer_rvas.h)
    rvas_txt = (REPO_ROOT / "contrib" / "ngxshim" / "src" / "viewer_rvas.h").read_text(encoding="utf-8")
    rva_map = {
        m.group(1): int(m.group(2), 16)
        for m in re.finditer(r"inline constexpr uintptr_t (RVA_[A-Z0-9_]+)\s*=\s*0x([0-9A-Fa-f]+);", rvas_txt)
    }

    exe = (install_dir / "SlipstreamViewer.exe").read_bytes()
    e_lfanew = struct.unpack_from("<I", exe, 0x3C)[0]
    num_sec = struct.unpack_from("<H", exe, e_lfanew + 6)[0]
    opt_sz = struct.unpack_from("<H", exe, e_lfanew + 20)[0]
    sec_off = e_lfanew + 24 + opt_sz
    sec_list = []
    for i in range(num_sec):
        off = sec_off + i * 40
        vsize, vaddr, rsize, rptr = struct.unpack_from("<IIII", exe, off + 8)
        sec_list.append((vaddr, vsize, rptr, rsize))

    def rva_to_off(rva: int) -> int:
        for va, vs, rp, rs in sec_list:
            if va <= rva < va + max(vs, rs):
                return rp + (rva - va)
        raise ValueError(f"RVA 0x{rva:X} out of range")

    expected_prologues = [
        ("RVA_CHAT_HISTORY_APPEND",           bytes([0x55,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0xB8,0x38,0x11,0x00,0x00])),
        ("RVA_ON_IM_MENU_ACTION",             bytes([0x55,0x41,0x56,0x56,0x57,0x53,0x48,0x81,0xEC,0xB0,0x00,0x00,0x00])),
        ("RVA_IM_SESSION_SEND_MSG",           bytes([0x55,0x56,0x57,0x53,0x48,0x83,0xEC,0x58,0x48,0x8D,0x6C,0x24,0x50])),
        ("RVA_NEARBY_CHAT_SEND",              bytes([0x55,0x41,0x57,0x41,0x56,0x56,0x57,0x53,0x48,0x81,0xEC,0xF8,0x01,0x00,0x00])),
        ("RVA_CONV_SESSION_DRAW",             bytes([0x55,0x56,0x57,0x53,0x48,0x83,0xEC,0x68,0x48,0x8D,0x6C,0x24,0x60])),
        ("RVA_LLBUTTON_DRAW",                 bytes([0x55,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0x48,0x81,0xEC,0x08,0x02,0x00,0x00])),
        ("RVA_MODEL_PREVIEW_LOAD",            bytes([0x55,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0x48,0x81,0xEC,0x48,0x06,0x00,0x00])),
        ("RVA_MODEL_PREVIEW_LOOKUP_LOD",      bytes([0x55,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0x48,0x81,0xEC,0x18,0x04,0x00,0x00])),
        ("RVA_CTRL_VAR_SET_VALUE",            bytes([0x55,0x41,0x56,0x56,0x57,0x53,0x48,0x83,0xEC,0x60,0x48,0x8D,0x6C,0x24,0x60])),
        ("RVA_MEDIA_IS_AUTO_PLAYABLE",        bytes([0x55,0x41,0x56,0x56,0x57,0x53,0x48,0x81,0xEC,0xA0,0x00,0x00,0x00,0x48,0x8D,0xAC,0x24,0x80,0x00,0x00,0x00])),
        ("RVA_PARCEL_OPTIONALLY_START_MUSIC", bytes([0x55,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0x48,0x81,0xEC,0x98,0x01,0x00,0x00])),
        ("RVA_INV_CREATE_NEW_CATEGORY",       bytes([0x55,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0x48,0x81,0xEC,0x08,0x04,0x00,0x00])),
        ("RVA_HUD_SEND_EFFECTS",              bytes([0x55,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0x48,0x81,0xEC,0x68,0x01,0x00,0x00])),
    ]
    for key, exp in expected_prologues:
        rva = rva_map[key]
        o = rva_to_off(rva)
        got = exe[o : o + len(exp)]
        if got != exp:
            print(f"FAIL: Prologue mismatch for {key} @ 0x{rva:X}: got {got.hex()} != exp {exp.hex()}")
            return 1
    print(f"[OK] All {len(expected_prologues)} detour/target prologues verified against SlipstreamViewer.exe")

    # 5. All XML files + icons + branding + bundled Inventory Sorter
    checks = [
        (r"app_settings\commands.xml", ["fishing_spy", "FishingSpyEnabled", "external_overlay", "object_brush"]),
        (r"app_settings\settings.xml", ["FishingSpyEnabled", "GeminiTranslateEnabled", "SlipstreamMaxDLSS", "SlipstreamAutoPlayMusic", "SlipstreamAutoPlayPrimMedia", "SlipstreamExternalOverlayApiEnabled", "SlipstreamObjectBrushRadius", "SlipstreamObjectBrushDensity", "SlipstreamGraphicsAdvisorOffered", "TheOmnom/Slipstream-Dog-Edition/main/docs/update-feed.json"]),
        (r"app_settings\settings_per_account.xml", ["SlipstreamObjectBrushPalette"]),
        (r"skins\default\textures\textures.xml", ["Command_FishingSpy_Icon", "Command_ExternalOverlay_Icon", "Command_ObjectBrush_Icon"]),
        (r"skins\slipstream\textures\textures.xml", ["Command_FishingSpy_Icon", "Command_ExternalOverlay_Icon", "Command_ObjectBrush_Icon"]),
        (r"skins\default\xui\en\strings.xml", ["Command_FishingSpy_Label", "Command_FishingSpy_Tooltip", "Command_ExternalOverlay_Label", "Command_ExternalOverlay_Tooltip", "Command_ObjectBrush_Label", "Command_ObjectBrush_Tooltip", "<string name=\"APP_NAME\">Slipstream - Dog Edition</string>"]),
        (r"skins\default\xui\en\notifications.xml", ["TheOmnom/Slipstream-Dog-Edition/releases", "SlipstreamGraphicsAdvisorOffer"]),
        (r"skins\default\xui\en\menu_viewer.xml", ["AutoFishSpy", "FishingSpyEnabled", "Check for Dog Edition updates", "External Overlay", "Object Brush"]),
        (r"skins\default\xui\en\menu_login.xml", ["Check for Dog Edition updates"]),
        (r"skins\default\xui\en\floater_quick_prefs.xml", ["qp_max_dlss", "qp_fishing_spy"]),
        (r"skins\default\xui\en\panel_preferences_graphics1.xml", ["graphics_advisor_btn", "graphics_advisor"]),
        (r"skins\default\xui\en\floater_preferences_graphics_advanced.xml", ["MaxDlssToggle", "SlipstreamMaxDLSS"]),
        (r"skins\default\xui\en\menu_inventory.xml", ["Organize Folder", "Export Folder", 'name="New Folder"', 'parameter="category"']),
        (r"skins\default\xui\en\floater_im_session.xml", ["translate_toggle_btn", "translate_match_btn", "translate_settings_btn", 'width="468"']),
        (r"skins\default\xui\en\panel_preferences_sound_general.xml", ["autoplay_music_stream_check", "autoplay_prim_media_check"]),
        (r"skins\default\xui\en\panel_preferences_extras.xml", ["SlipstreamExternalOverlayApiEnabled", "open_external_overlay_btn"]),
        (r"skins\default\xui\en\floater_external_overlay.xml", ["overlay_output", "opacity_slider", "click_through_cb"]),
        (r"skins\default\xui\en\floater_object_brush.xml", ["palette_list", "radius_slider", "density_slider", "undo_stroke_btn"]),
        (r"skins\default\xui\en\floater_graphics_advisor.xml", ["mode_radio", "preview_list", "apply_btn", "undo_btn"]),
    ]
    for rel, needles in checks:
        fp = install_dir / rel
        ET.parse(fp)
        txt = fp.read_text(encoding="utf-8")
        for n in needles:
            if n not in txt:
                print(f"FAIL: Missing '{n}' in {fp}")
                return 1

    if bd_path.exists() and bd.get("AppName") != "Slipstream - Dog Edition":
        print(f"FAIL: build_data.json AppName is {bd.get('AppName')!r}, expected 'Slipstream - Dog Edition'")
        return 1

    installed_settings_txt = (install_dir / r"app_settings\settings.xml").read_text(encoding="utf-8")
    if not re.search(
        r"<key>RenderVKProjStochasticAdaptiveHistory</key>\s*<map>.*?<key>Value</key>\s*<integer>0</integer>",
        installed_settings_txt,
        re.DOTALL,
    ):
        print("FAIL: RenderVKProjStochasticAdaptiveHistory is not set to 0 in installed app_settings/settings.xml")
        return 1

    for req_file in (
        install_dir / r"skins\default\textures\phosphor\fish.svg",
        install_dir / r"skins\default\textures\slipstream\slipstream_128.png",
        install_dir / r"res-sdl\ll_icon.BMP",
        install_dir / "dog_edition.ico",
    ):
        if not req_file.exists():
            print(f"FAIL: Missing {req_file}")
            return 1

    if not (REPO_ROOT / "tools" / "inventory-sorter" / "index.html").exists():
        print("FAIL: Missing bundled tools/inventory-sorter/index.html")
        return 1

    print(f"[OK] All {len(checks)} XML files valid, Dog Edition branding/icons intact, Inventory Sorter ready")
    print("\nALL DOG EDITION VERIFICATION CHECKS PASSED.")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install-dir", type=Path, default=DEFAULT_INSTALL_DIR)
    parser.add_argument("--appdata-dir", type=Path, default=DEFAULT_APPDATA_DIR)
    args = parser.parse_args()
    return verify_install(args.install_dir, args.appdata_dir)


if __name__ == "__main__":
    sys.exit(main())
