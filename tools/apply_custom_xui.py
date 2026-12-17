"""Apply Slipstream - Dog Edition XUI, settings, and icon edits onto an installed Slipstream Viewer."""

import argparse
import json
import os
import re
import shutil
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

DEFAULT_INSTALL_DIR = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "Slipstream"
REPO_ROOT = Path(__file__).resolve().parent.parent
DOG_GITHUB_REPO = "TheOmnom/Slipstream-Dog-Edition"
DOG_FEED_URL = f"https://raw.githubusercontent.com/{DOG_GITHUB_REPO}/main/docs/update-feed.json"
DOG_RELEASES_URL = f"https://github.com/{DOG_GITHUB_REPO}/releases"
DEFAULT_DOG_TAG = "v1.7.0.34-dog.6"


def compute_feed_build(viewer_version: str, dog_tag: str) -> str:
    parts = [int(x) for x in re.findall(r"\d+", viewer_version)[:4]]
    while len(parts) < 4:
        parts.append(0)
    m_dog = re.search(r"-dog\.(\d+)", dog_tag)
    dog_rev = int(m_dog.group(1)) if m_dog else 1
    feed_build_num = parts[3] * 100 + dog_rev
    return f"{parts[0]}.{parts[1]}.{parts[2]}.{feed_build_num}"


def set_setting_value(text: str, key: str, val_tag: str, new_val: str) -> str:
    pat = re.compile(
        rf"(<key>{re.escape(key)}</key>\s*<map>.*?<key>Value</key>\s*)(?:<{val_tag}>([^<]*)</{val_tag}>|<{val_tag}\s*/>)(\s*</map>)",
        flags=re.DOTALL,
    )
    m = pat.search(text)
    if not m:
        raise RuntimeError(f"Setting '{key}' (<{val_tag}>) not found in app_settings/settings.xml")
    old_val = m.group(2) if m.group(2) is not None else ""
    if old_val != new_val:
        print(f"    settings.xml: {key}: {old_val!r} -> {new_val!r}")
    return text[: m.start()] + f"{m.group(1)}<{val_tag}>{new_val}</{val_tag}>{m.group(3)}" + text[m.end() :]


def set_xml_string_entry(txt: str, name: str, new_val: str) -> tuple[str, bool]:
    pat = re.compile(rf'(<string\b[^>]*\bname="{re.escape(name)}"[^>]*>)(.*?)(</string>)', flags=re.DOTALL)
    m = pat.search(txt)
    if not m:
        raise RuntimeError(f'String entry "{name}" not found')
    if m.group(2) == new_val:
        return txt, False
    return txt[: m.start(2)] + new_val + txt[m.end(2) :], True


def apply_xui(install_dir: Path, backup_dir: Path | None = None, dog_tag: str = DEFAULT_DOG_TAG) -> int:
    if not (install_dir / "SlipstreamViewer.exe").exists():
        print(f"ERROR: SlipstreamViewer.exe not found in {install_dir}")
        return 1

    rels = [
        r"skins\default\textures\phosphor\fish.svg",
        r"skins\default\textures\slipstream\slipstream_128.png",
        r"res-sdl\ll_icon.BMP",
        r"app_settings\commands.xml",
        r"app_settings\settings.xml",
        r"skins\default\textures\textures.xml",
        r"skins\slipstream\textures\textures.xml",
        r"skins\default\xui\en\strings.xml",
        r"skins\default\xui\en\notifications.xml",
        r"skins\default\xui\en\floater_quick_prefs.xml",
        r"skins\default\xui\en\floater_preferences_graphics_advanced.xml",
        r"skins\default\xui\en\menu_viewer.xml",
        r"skins\default\xui\en\menu_login.xml",
        r"skins\default\xui\en\menu_inventory.xml",
        r"skins\default\xui\en\floater_im_session.xml",
        r"skins\default\xui\en\panel_preferences_sound_general.xml",
        r"skins\default\xui\en\floater_preferences.xml",
        r"skins\default\xui\en\panel_preferences_extras.xml",
        r"skins\default\xui\en\floater_fs_ao.xml",
        r"skins\default\xui\en\floater_sl_viewer_import.xml",
        r"skins\default\xui\en\floater_external_overlay.xml",
        r"skins\default\xui\en\floater_object_brush.xml",
        r"skins\default\xui\en\floater_graphics_advisor.xml",
        r"skins\default\xui\en\floater_snapshot.xml",
        r"skins\default\xui\en\panel_preferences_graphics1.xml",
        r"app_settings\settings_per_account.xml",
    ]

    if backup_dir is not None:
        backup_dir.mkdir(parents=True, exist_ok=True)
        for rel in rels:
            src = install_dir / rel
            dst = backup_dir / rel
            if src.exists() and not dst.exists():
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, dst)

    # 1. fish.svg (copy from fork repo if missing or different)
    repo_fish = REPO_ROOT / "indra" / "newview" / "skins" / "default" / "textures" / "phosphor" / "fish.svg"
    inst_fish = install_dir / r"skins\default\textures\phosphor\fish.svg"
    if repo_fish.exists() and (not inst_fish.exists() or inst_fish.read_bytes() != repo_fish.read_bytes()):
        inst_fish.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(repo_fish, inst_fish)
        print("[1] Installed phosphor/fish.svg")
    else:
        print("[1] phosphor/fish.svg already up to date")

    # 1b. Branding assets (dog_edition.ico, ll_icon.BMP, slipstream_128.png) & metadata
    repo_ico = REPO_ROOT / "docs" / "assets" / "dog_edition.ico"
    inst_ico = install_dir / "dog_edition.ico"
    if repo_ico.exists() and (not inst_ico.exists() or inst_ico.read_bytes() != repo_ico.read_bytes()):
        shutil.copy2(repo_ico, inst_ico)
        print("[1b] Installed dog_edition.ico")

    repo_bmp = REPO_ROOT / "indra" / "newview" / "res-sdl" / "ll_icon.BMP"
    inst_bmp = install_dir / r"res-sdl\ll_icon.BMP"
    if repo_bmp.exists() and (not inst_bmp.exists() or inst_bmp.read_bytes() != repo_bmp.read_bytes()):
        inst_bmp.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(repo_bmp, inst_bmp)
        print("[1c] Installed Dog Edition ll_icon.BMP")

    repo_128 = REPO_ROOT / "indra" / "newview" / "skins" / "default" / "textures" / "slipstream" / "slipstream_128.png"
    inst_128 = install_dir / r"skins\default\textures\slipstream\slipstream_128.png"
    if repo_128.exists() and (not inst_128.exists() or inst_128.read_bytes() != repo_128.read_bytes()):
        inst_128.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(repo_128, inst_128)
        print("[1d] Installed Dog Edition slipstream_128.png")

    for xui_name in (
        "floater_preferences.xml",
        "panel_preferences_extras.xml",
        "floater_fs_ao.xml",
        "floater_sl_viewer_import.xml",
        "floater_external_overlay.xml",
        "floater_object_brush.xml",
        "floater_graphics_advisor.xml",
        "floater_snapshot.xml",
    ):
        src_xui = REPO_ROOT / "indra" / "newview" / "skins" / "default" / "xui" / "en" / xui_name
        dst_xui = install_dir / "skins" / "default" / "xui" / "en" / xui_name
        if src_xui.exists() and (not dst_xui.exists() or dst_xui.read_bytes() != src_xui.read_bytes()):
            dst_xui.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_xui, dst_xui)
            print(f"[1f] Synced {xui_name}")

    viewer_version = "1.7.0.34"
    bd_path = install_dir / "build_data.json"
    if bd_path.exists():
        bd = json.loads(bd_path.read_text(encoding="utf-8"))
        viewer_version = bd.get("Version", viewer_version)
        if bd.get("AppName") != "Slipstream - Dog Edition":
            bd["AppName"] = "Slipstream - Dog Edition"
            bd_path.write_text(json.dumps(bd), encoding="utf-8")
            print("[1e] Updated build_data.json AppName -> Slipstream - Dog Edition")

    feed_build = compute_feed_build(viewer_version, dog_tag)
    dog_meta = {
        "name": "Slipstream - Dog Edition",
        "tag": dog_tag,
        "version": viewer_version,
        "feed_build": feed_build,
    }
    (install_dir / "dog_edition.json").write_text(json.dumps(dog_meta, indent=2) + "\n", encoding="utf-8")

    # 2. app_settings\commands.xml
    p = install_dir / r"app_settings\commands.xml"
    txt = p.read_text(encoding="utf-8")
    cmd_changed = False
    if 'name="fishing_spy"' not in txt:
        block = (
            '  <command name="fishing_spy"\n'
            '           available_in_toybox="true"\n'
            '           icon="Command_FishingSpy_Icon"\n'
            '           label_ref="Command_FishingSpy_Label"\n'
            '           tooltip_ref="Command_FishingSpy_Tooltip"\n'
            '           execute_function="ToggleControl"\n'
            '           execute_parameters="FishingSpyEnabled"\n'
            '           is_running_function="CheckControl"\n'
            '           is_running_parameters="FishingSpyEnabled"\n'
            '           />\n'
        )
        if "</commands>" not in txt:
            raise RuntimeError("Missing </commands> in commands.xml")
        txt = txt.replace("</commands>", block + "</commands>", 1)
        cmd_changed = True
    if 'name="external_overlay"' not in txt:
        block = (
            '  <command name="external_overlay"\n'
            '           available_in_toybox="true"\n'
            '           icon="Command_ExternalOverlay_Icon"\n'
            '           label_ref="Command_ExternalOverlay_Label"\n'
            '           tooltip_ref="Command_ExternalOverlay_Tooltip"\n'
            '           execute_function="Floater.ToggleOrBringToFront"\n'
            '           execute_parameters="external_overlay"\n'
            '           is_running_function="Floater.IsOpen"\n'
            '           is_running_parameters="external_overlay"\n'
            '           />\n'
        )
        if "</commands>" not in txt:
            raise RuntimeError("Missing </commands> in commands.xml")
        txt = txt.replace("</commands>", block + "</commands>", 1)
        cmd_changed = True
    if 'name="object_brush"' not in txt:
        block = (
            '  <command name="object_brush"\n'
            '           available_in_toybox="true"\n'
            '           icon="Command_ObjectBrush_Icon"\n'
            '           label_ref="Command_ObjectBrush_Label"\n'
            '           tooltip_ref="Command_ObjectBrush_Tooltip"\n'
            '           execute_function="Floater.ToggleOrBringToFront"\n'
            '           execute_parameters="object_brush"\n'
            '           is_running_function="Floater.IsOpen"\n'
            '           is_running_parameters="object_brush"\n'
            '           />\n'
        )
        if "</commands>" not in txt:
            raise RuntimeError("Missing </commands> in commands.xml")
        txt = txt.replace("</commands>", block + "</commands>", 1)
        cmd_changed = True
    if cmd_changed:
        p.write_text(txt, encoding="utf-8")
        print("[2] Updated app_settings/commands.xml")

    # 3 & 4. textures.xml
    for idx, rel in [(3, r"skins\default\textures\textures.xml"), (4, r"skins\slipstream\textures\textures.xml")]:
        p = install_dir / rel
        txt = p.read_text(encoding="utf-8")
        tex_changed = False
        if 'name="Command_FishingSpy_Icon"' not in txt:
            line_ins = '  <texture name="Command_FishingSpy_Icon"   file_name="toolbar_icons/script.png"       preload="true" vector_file="phosphor/fish.svg" vector_color="IconColor" vector_box="0.056,0.056,0.944,0.944" />\n'
            m = re.search(r'(  <texture name="Command_Webbrowser_Icon"[^\n]*\n)', txt)
            if not m:
                raise RuntimeError(f"Command_Webbrowser_Icon anchor not found in {rel}")
            txt = txt[: m.end()] + line_ins + txt[m.end() :]
            tex_changed = True
        if 'name="Command_ExternalOverlay_Icon"' not in txt:
            line_ins = '  <texture name="Command_ExternalOverlay_Icon" file_name="toolbar_icons/script.png"    preload="true" vector_file="phosphor/stack.svg" vector_color="IconColor" vector_box="0.056,0.056,0.944,0.944" />\n'
            m = re.search(r'(  <texture name="Command_FishingSpy_Icon"[^\n]*\n)', txt)
            if not m:
                raise RuntimeError(f"Command_FishingSpy_Icon anchor not found in {rel}")
            txt = txt[: m.end()] + line_ins + txt[m.end() :]
            tex_changed = True
        if 'name="Command_ObjectBrush_Icon"' not in txt:
            line_ins = '  <texture name="Command_ObjectBrush_Icon"     file_name="toolbar_icons/script.png"    preload="true" vector_file="phosphor/paint-brush.svg" vector_color="IconColor" vector_box="0.056,0.056,0.944,0.944" />\n'
            m = re.search(r'(  <texture name="Command_ExternalOverlay_Icon"[^\n]*\n)', txt)
            if not m:
                raise RuntimeError(f"Command_ExternalOverlay_Icon anchor not found in {rel}")
            txt = txt[: m.end()] + line_ins + txt[m.end() :]
            tex_changed = True
        if tex_changed:
            p.write_text(txt, encoding="utf-8")
            print(f"[{idx}] Updated {rel}")

    # 5. strings.xml
    p = install_dir / r"skins\default\xui\en\strings.xml"
    txt = p.read_text(encoding="utf-8")
    str_changed = False
    if 'name="Command_FishingSpy_Label"' not in txt:
        ins = (
            '  <string name="Command_FishingSpy_Label">Auto-Fish</string>\n'
            '  <string name="Command_FishingSpy_Tooltip">Toggle [N-O] Fishing Spy (auto-triggers Ctrl+N on Cast and Ctrl+X on Reel)</string>\n'
        )
        anchor = '  <string name="Command_Webbrowser_Label">Web Browser</string>\n'
        if anchor not in txt:
            raise RuntimeError("Command_Webbrowser_Label anchor not found in strings.xml")
        txt = txt.replace(anchor, anchor + ins, 1)
        str_changed = True
    if 'name="Command_ExternalOverlay_Label"' not in txt:
        ins = (
            '  <string name="Command_ExternalOverlay_Label">Overlay</string>\n'
            '  <string name="Command_ExternalOverlay_Tooltip">Open or close the External API Overlay window</string>\n'
        )
        anchor = '  <string name="Command_FishingSpy_Tooltip">Toggle [N-O] Fishing Spy (auto-triggers Ctrl+N on Cast and Ctrl+X on Reel)</string>\n'
        if anchor not in txt:
            raise RuntimeError("Command_FishingSpy_Tooltip anchor not found in strings.xml")
        txt = txt.replace(anchor, anchor + ins, 1)
        str_changed = True
    if 'name="Command_ObjectBrush_Label"' not in txt:
        ins = (
            '  <string name="Command_ObjectBrush_Label">Object Brush</string>\n'
            '  <string name="Command_ObjectBrush_Tooltip">Toggle Object / Foliage Brush Mode and open brush settings</string>\n'
        )
        anchor = '  <string name="Command_ExternalOverlay_Tooltip">Open or close the External API Overlay window</string>\n'
        if anchor not in txt:
            raise RuntimeError("Command_ExternalOverlay_Tooltip anchor not found in strings.xml")
        txt = txt.replace(anchor, anchor + ins, 1)
        str_changed = True
    if 'name="CameraModeLayerSelectedAvatars"' not in txt:
        anchor = '  <string name="CameraModeLayerAvatars">Avatars only (transparent background)</string>\n'
        ins = '  <string name="CameraModeLayerSelectedAvatars">Selected avatars with transparency</string>\n'
        if anchor in txt:
            txt = txt.replace(anchor, anchor + ins, 1)
            str_changed = True
    if 'name="CameraModeLayerSelectedAvatarsShort"' not in txt:
        anchor = '  <string name="CameraModeLayerAvatarsShort">Avatars only</string>\n'
        ins = '  <string name="CameraModeLayerSelectedAvatarsShort">Selected (alpha)</string>\n'
        if anchor in txt:
            txt = txt.replace(anchor, anchor + ins, 1)
            str_changed = True
    if 'name="CameraModeAvatarsTransparent"' not in txt:
        anchor = '  <string name="CameraModeAvatarsNoteSelf">Only you are in the shot.</string>\n'
        ins = '  <string name="CameraModeAvatarsTransparent">Transparent background (no world)</string>\n'
        if anchor in txt:
            txt = txt.replace(anchor, anchor + ins, 1)
            str_changed = True
    if 'name="CameraModeTipRailTransparentBgTitle"' not in txt:
        anchor = '  <string name="CameraModeTipRailAvatarsInShotWhat">Which avatars are in the saved picture: only you, the selected ones, or everyone.</string>\n'
        ins = (
            '  <string name="CameraModeTipRailTransparentBgTitle">Transparent background</string>\n'
            '  <string name="CameraModeTipRailTransparentBgWhat">Captures only the avatars with a completely transparent background (no scene or world), saved as PNG to disk.</string>\n'
            '  <string name="CameraModeTipRailSelectedAvatarsTransparentTitle">Selected avatars with transparency</string>\n'
            '  <string name="CameraModeTipRailSelectedAvatarsTransparentWhat">Switches to Selected avatars with a transparent PNG background (no scene or world) and opens the avatar checklist.</string>\n'
        )
        if anchor in txt:
            txt = txt.replace(anchor, anchor + ins, 1)
            str_changed = True
    about_header = (
        "\nSlipstream - Dog Edition (community fork built on Slipstream by Sky Line / Bluefast Studios).\n\n"
        "[CHANNEL] &#x2014; Dog Edition [VIEWER_VERSION_0].[VIEWER_VERSION_1].[VIEWER_VERSION_2].[VIEWER_VERSION_3] ([ADDRESS_SIZE]bit) ([ARCHITECTURE])\n"
        "[[VIEWER_RELEASE_NOTES_URL] [ReleaseNotes]]\n"
        f"Dog Edition GitHub: https://github.com/{DOG_GITHUB_REPO}\n"
        "Upstream Slipstream: https://git.slipstreamviewer.org/sky_line/Slipstream\n\n"
        "This software is not provided or supported by Linden Lab, the makers of Second Life.\n\t"
    )
    for k, v in (
        ("APP_NAME", "Slipstream - Dog Edition"),
        ("CAPITALIZED_APP_NAME", "SLIPSTREAM - DOG EDITION"),
        ("AboutHeader", about_header),
        ("ViewerDownloadURL", DOG_RELEASES_URL),
        ("RELEASE_NOTES_BASE_URL", f"{DOG_RELEASES_URL}/tag/"),
    ):
        txt, ch = set_xml_string_entry(txt, k, v)
        str_changed = str_changed or ch
    if str_changed:
        p.write_text(txt, encoding="utf-8")
        print("[5] Updated strings.xml")

    # 5b. notifications.xml
    p = install_dir / r"skins\default\xui\en\notifications.xml"
    txt = p.read_text(encoding="utf-8")
    orig_notif = txt
    txt = re.sub(
        r'(<notification\b[^>]*\bname="UpdateAvailable(?:Modal)?"[^>]*>\s*)\[APP_NAME\] \[VERSION\] is available\. You have \[CURRENT\]\.',
        r"\1[APP_NAME] [VERSION] is available on GitHub.",
        txt,
        flags=re.DOTALL,
    )
    txt = re.sub(
        r'(<notification\b[^>]*\bname="UpdateCheckUpToDate"[^>]*>\s*)You\'re up to date \(\[CURRENT\]\)\.',
        r"\1[APP_NAME] is up to date.",
        txt,
        flags=re.DOTALL,
    )
    txt = re.sub(
        r'(<notification\b[^>]*\bname="UpdateCheckFailed"[^>]*>\s*)Couldn\'t check for updates\. Please try again later, or see https://slipstreamviewer\.org/ for the newest version\.',
        rf"\1Couldn't check for updates. Please try again later, or visit {DOG_RELEASES_URL} for the newest Dog Edition release.",
        txt,
        flags=re.DOTALL,
    )
    if 'name="SlipstreamGraphicsAdvisorOffer"' not in txt:
        anchor = '   name="ViewerImportRestart"\n   type="alertmodal">\n[WHAT]\nRestart [APP_NAME] when convenient.\n    <tag>confirm</tag>\n  </notification>'
        ins = (
            '\n\n  <notification\n'
            '   name="SlipstreamGraphicsAdvisorOffer"\n'
            '   type="notify">\n'
            'Graphics Setup ([GPU], [VRAM]): [DETAIL]\n'
            '    <tag>confirm</tag>\n'
            '    <form name="form">\n'
            '      <button\n'
            '       index="0"\n'
            '       name="OpenGraphicsSetup"\n'
            '       text="Open Graphics Setup"/>\n'
            '      <button\n'
            '       index="1"\n'
            '       name="NotNow"\n'
            '       text="Not Now"/>\n'
            '    </form>\n'
            '  </notification>'
        )
        if anchor in txt:
            txt = txt.replace(anchor, anchor + ins, 1)
    if txt != orig_notif:
        p.write_text(txt, encoding="utf-8")
        print("[5b] Updated notifications.xml")

    # 6. menu_viewer.xml & 6b. menu_login.xml
    p = install_dir / r"skins\default\xui\en\menu_viewer.xml"
    txt = p.read_text(encoding="utf-8")
    orig_mv = txt
    if 'name="AutoFishSpy"' not in txt:
        m = re.search(
            r'(        <menu_item_check\s+label="Freeze World".*?parameter="SlipstreamWorldFrozen"\s*/>\s*</menu_item_check>\n)',
            txt,
            flags=re.DOTALL,
        )
        if not m:
            raise RuntimeError("Freeze World anchor not found in menu_viewer.xml")
        ins = (
            '        <menu_item_check\n'
            '         label="Auto-Fish ([N-O] Fishing Spy)"\n'
            '         name="AutoFishSpy">\n'
            '            <menu_item_check.on_check\n'
            '             function="CheckControl"\n'
            '             parameter="FishingSpyEnabled" />\n'
            '            <menu_item_check.on_click\n'
            '             function="ToggleControl"\n'
            '             parameter="FishingSpyEnabled" />\n'
            '        </menu_item_check>\n'
        )
        txt = txt[: m.end()] + ins + txt[m.end() :]
    if 'name="External Overlay"' not in txt:
        txt = re.sub(
            r'(<menu_item_check\b[^>]*\bname="SL AO Control">.*?</menu_item_check>\n)',
            r'\1'
            '      <menu_item_check\n'
            '       label="External Overlay..."\n'
            '       name="External Overlay">\n'
            '        <menu_item_check.on_check\n'
            '         function="Floater.IsOpen"\n'
            '         parameter="external_overlay" />\n'
            '        <menu_item_check.on_click\n'
            '         function="Floater.ToggleOrBringToFront"\n'
            '         parameter="external_overlay" />\n'
            '      </menu_item_check>\n',
            txt,
            flags=re.DOTALL,
        )
    if 'name="Object Brush"' not in txt:
        txt = re.sub(
            r'(<menu_item_check\b[^>]*\bname="Show Build Tools"[^>]*>.*?</menu_item_check>\n)',
            r'\1'
            '       <menu_item_check\n'
            '         label="Object Brush..."\n'
            '         name="Object Brush">\n'
            '            <menu_item_check.on_check\n'
            '             function="Floater.IsOpen"\n'
            '             parameter="object_brush" />\n'
            '            <menu_item_check.on_click\n'
            '             function="Floater.ToggleOrBringToFront"\n'
            '             parameter="object_brush" />\n'
            '       </menu_item_check>\n',
            txt,
            flags=re.DOTALL,
        )
    for menu_path, idx_tag in [(install_dir / r"skins\default\xui\en\menu_viewer.xml", "[6]"), (install_dir / r"skins\default\xui\en\menu_login.xml", "[6b]")]:
        cur_txt = txt if idx_tag == "[6]" else menu_path.read_text(encoding="utf-8")
        new_txt = re.sub(
            r'(<menu_item_call\b[^>]*\blabel=")Slipstream website("\s+name="Slipstream Website">\s*<menu_item_call\.on_click\s+function="Help\.OpenExternalURL"\s+parameter=")https://slipstreamviewer\.org/(")',
            rf"\1Dog Edition GitHub &amp; Releases\2{DOG_RELEASES_URL}\3",
            cur_txt,
        )
        new_txt = re.sub(
            r'(<menu_item_call\b[^>]*\blabel=")Check for updates("\s+name="Check For Updates")',
            r"\1Check for Dog Edition updates\2",
            new_txt,
        )
        if new_txt != cur_txt or (idx_tag == "[6]" and new_txt != orig_mv):
            menu_path.write_text(new_txt, encoding="utf-8")
            print(f"{idx_tag} Updated {menu_path.name}")

    # 7. floater_quick_prefs.xml
    p = install_dir / r"skins\default\xui\en\floater_quick_prefs.xml"
    txt = p.read_text(encoding="utf-8")
    added_h = 0
    if 'name="qp_max_dlss"' not in txt:
        m = re.search(r'(<combo_box\b[^>]*\bname="qp_upscale".*?</combo_box>\n)', txt, flags=re.DOTALL)
        if not m:
            raise RuntimeError("qp_upscale anchor not found in floater_quick_prefs.xml")
        ins = (
            '  <check_box\n'
            '     control_name="SlipstreamMaxDLSS"\n'
            '     follows="left|top"\n'
            '     height="16"\n'
            '     initial_value="false"\n'
            '     label="Max DLSS"\n'
            '     layout="topleft"\n'
            '     left="100"\n'
            '     name="qp_max_dlss"\n'
            '     tool_tip="One-click Max DLSS + Ray Tracing preset: enables RT GI (ReSTIR), RT Reflections, Full-Res RTAO, RT Mirrors, Full-Res DLSS Signals, Ray Reconstruction Auto, High-Quality BC7 textures, and sharper mip bias (-0.75). Uncheck to revert all settings back to their previous values."\n'
            '     top_pad="4"\n'
            '     width="180" />\n'
        )
        txt = txt[: m.end()] + ins + txt[m.end() :]
        added_h += 22
    if 'name="qp_fishing_spy"' not in txt:
        ins = (
            '  <check_box\n'
            '     control_name="FishingSpyEnabled"\n'
            '     height="16"\n'
            '     label="Auto-Fish ([N-O] Fishing Spy)"\n'
            '     layout="topleft"\n'
            '     left="10"\n'
            '     name="qp_fishing_spy"\n'
            '     tool_tip="Automatically trigger Ctrl+N (Cast) and Ctrl+X (Reel) gestures on [N-O] Fishing rod chat messages"\n'
            '     top_pad="8"\n'
            '     width="300"/>\n'
        )
        if "</floater>" not in txt:
            raise RuntimeError("Closing </floater> not found in floater_quick_prefs.xml")
        txt = txt.replace("</floater>", ins + "</floater>", 1)
        added_h += 24
    if added_h > 0:
        m_h = re.search(r'(\n height=")(\d+)("\n)', txt)
        if not m_h:
            raise RuntimeError("Floater height not found in floater_quick_prefs.xml")
        new_h = int(m_h.group(2)) + added_h
        txt = txt[: m_h.start(2)] + str(new_h) + txt[m_h.end(2) :]
        p.write_text(txt, encoding="utf-8")
        print(f"[7] Updated floater_quick_prefs.xml (height -> {new_h})")

    # 8. floater_preferences_graphics_advanced.xml
    p = install_dir / r"skins\default\xui\en\floater_preferences_graphics_advanced.xml"
    txt = p.read_text(encoding="utf-8")
    if 'name="MaxDlssToggle"' not in txt:
        m = re.search(r'(<combo_box\b[^>]*\bname="DlssRayReconstruction".*?</combo_box>\n)', txt, flags=re.DOTALL)
        if not m:
            raise RuntimeError("DlssRayReconstruction anchor not found in floater_preferences_graphics_advanced.xml")
        ins = (
            '          <check_box\n'
            '            control_name="SlipstreamMaxDLSS"\n'
            '            follows="left|top"\n'
            '            height="16"\n'
            '            initial_value="false"\n'
            '            label="Max DLSS"\n'
            '            layout="topleft"\n'
            '            name="MaxDlssToggle"\n'
            '            tool_tip="One-click Max DLSS + Ray Tracing preset: enables RT GI (ReSTIR), RT Reflections, Full-Res RTAO, RT Mirrors, Full-Res DLSS Signals, Ray Reconstruction Auto, High-Quality BC7 textures, and sharper mip bias (-0.75). Uncheck to revert all settings back to their previous values."\n'
            '            width="110"\n'
            '            left="580"\n'
            '            top="86" />\n'
        )
        txt = txt[: m.end()] + ins + txt[m.end() :]
        p.write_text(txt, encoding="utf-8")
        print("[8] Updated floater_preferences_graphics_advanced.xml")

    # 8b. panel_preferences_graphics1.xml
    p = install_dir / r"skins\default\xui\en\panel_preferences_graphics1.xml"
    txt = p.read_text(encoding="utf-8")
    if 'name="graphics_advisor_btn"' not in txt:
        ins = (
            '\n  <button\n'
            '    follows="top|left"\n'
            '    height="24"\n'
            '    label="Graphics Setup / Firestorm Import..."\n'
            '    layout="topleft"\n'
            '    left="10"\n'
            '    name="graphics_advisor_btn"\n'
            '    tool_tip="Import Firestorm video settings cleanly and apply recommended GPU/VRAM limits (with preview &amp; Undo)"\n'
            '    top="406"\n'
            '    width="285">\n'
            '    <button.commit_callback\n'
            '      function="Floater.ToggleOrBringToFront"\n'
            '      parameter="graphics_advisor" />\n'
            '  </button>\n'
        )
        if "</panel>" not in txt:
            raise RuntimeError("Closing </panel> not found in panel_preferences_graphics1.xml")
        txt = txt.replace("</panel>", ins + "\n</panel>", 1)
        p.write_text(txt, encoding="utf-8")
        print("[8b] Updated panel_preferences_graphics1.xml")

    # 9. menu_inventory.xml
    p = install_dir / r"skins\default\xui\en\menu_inventory.xml"
    txt = p.read_text(encoding="utf-8")
    anchor = (
        '    <menu_item_separator\n'
        '     layout="topleft"\n'
        '     name="Open Folder Separator" />'
    )
    if anchor not in txt:
        raise RuntimeError("Open Folder Separator anchor not found in menu_inventory.xml")
    ins = ""
    if 'parameter="organize_folder"' not in txt:
        ins += (
            '    <menu_item_call\n'
            '     label="Organize..."\n'
            '     layout="topleft"\n'
            '     name="Organize Folder">\n'
            '        <menu_item_call.on_click\n'
            '         function="Inventory.DoToSelected"\n'
            '         parameter="organize_folder" />\n'
            '    </menu_item_call>\n'
        )
    if 'parameter="export_folder"' not in txt:
        ins += (
            '    <menu_item_call\n'
            '     label="Export Folder to Disk..."\n'
            '     layout="topleft"\n'
            '     name="Export Folder">\n'
            '        <menu_item_call.on_click\n'
            '         function="Inventory.DoToSelected"\n'
            '         parameter="export_folder" />\n'
            '    </menu_item_call>\n'
        )
    if ins:
        txt = txt.replace(anchor, ins + anchor, 1)
        p.write_text(txt, encoding="utf-8")
        print("[9] Updated menu_inventory.xml")

    # 10. floater_im_session.xml
    p = install_dir / r"skins\default\xui\en\floater_im_session.xml"
    txt = p.read_text(encoding="utf-8")
    if 'name="translate_toggle_btn"' not in txt:
        txt = txt.replace('\n width="394"\n', '\n width="468"\n', 1)
        m = re.search(r'(                <button\b[^>]*\bname="chat_search_btn"[^>]*/>[ \t]*\n)', txt)
        if not m:
            raise RuntimeError("chat_search_btn anchor not found in floater_im_session.xml")
        ins = (
            '                <button\n'
            '                 follows="top|left"\n'
            '                 height="25"\n'
            '                 image_hover_unselected="Toolbar_Middle_Over"\n'
            '                 image_selected="Toolbar_Middle_Selected"\n'
            '                 image_unselected="Toolbar_Middle_Off"\n'
            '                 is_toggle="true"\n'
            '                 label="Translate: Off"\n'
            '                 label_selected="Translate: On"\n'
            '                 font="SansSerifSmall"\n'
            '                 layout="topleft"\n'
            '                 top="1"\n'
            '                 left_pad="4"\n'
            '                 name="translate_toggle_btn"\n'
            '                 tool_tip="Toggle AI Live Translation On/Off for this conversation"\n'
            '                 width="82">\n'
            '                    <button.commit_callback\n'
            '                     function="IMSession.Menu.Action"\n'
            '                     parameter="xl8_toggle" />\n'
            '                </button>\n'
            '                <button\n'
            '                 follows="top|left"\n'
            '                 height="25"\n'
            '                 image_hover_unselected="Toolbar_Middle_Over"\n'
            '                 image_selected="Toolbar_Middle_Selected"\n'
            '                 image_unselected="Toolbar_Middle_Off"\n'
            '                 is_toggle="true"\n'
            '                 label="Lang Match: Off"\n'
            '                 label_selected="Lang Match: On"\n'
            '                 font="SansSerifSmall"\n'
            '                 layout="topleft"\n'
            '                 top="1"\n'
            '                 left_pad="2"\n'
            '                 name="translate_match_btn"\n'
            '                 tool_tip="Language Match: when Translate is On, reply in the same language detected incoming in this IM"\n'
            '                 width="94">\n'
            '                    <button.commit_callback\n'
            '                     function="IMSession.Menu.Action"\n'
            '                     parameter="xl8_match" />\n'
            '                </button>\n'
            '                <button\n'
            '                 follows="top|left"\n'
            '                 height="25"\n'
            '                 image_hover_unselected="Toolbar_Middle_Over"\n'
            '                 image_overlay="OptionsMenu_Off"\n'
            '                 image_selected="Toolbar_Middle_Selected"\n'
            '                 image_unselected="Toolbar_Middle_Off"\n'
            '                 layout="topleft"\n'
            '                 top="1"\n'
            '                 left_pad="2"\n'
            '                 name="translate_settings_btn"\n'
            '                 tool_tip="AI Translation Settings (Provider, CLI/API Key &amp; Languages)"\n'
            '                 width="27">\n'
            '                    <button.commit_callback\n'
            '                     function="IMSession.Menu.Action"\n'
            '                     parameter="xl8_config" />\n'
            '                </button>\n'
        )
        txt = txt[: m.end()] + ins + txt[m.end() :]
        p.write_text(txt, encoding="utf-8")
        print("[10] Updated floater_im_session.xml")
    else:
        updated_txt = txt.replace(
            'tool_tip="Toggle Gemini Live Translation On/Off for this conversation"',
            'tool_tip="Toggle AI Live Translation On/Off for this conversation"',
        ).replace(
            'tool_tip="Gemini Translation Settings (API Key &amp; Outgoing Language)"',
            'tool_tip="AI Translation Settings (Provider, CLI/API Key &amp; Languages)"',
        )
        if updated_txt != txt:
            p.write_text(updated_txt, encoding="utf-8")
            print("[10] Updated translator tooltips in floater_im_session.xml")

    # 11. panel_preferences_sound_general.xml
    p = install_dir / r"skins\default\xui\en\panel_preferences_sound_general.xml"
    txt = p.read_text(encoding="utf-8")
    if 'name="autoplay_music_stream_check"' not in txt:
        m_h = re.search(r'(height=")(\d+)("\s+name="sound_scroll_panel")', txt)
        if not m_h:
            raise RuntimeError("sound_scroll_panel height not found in panel_preferences_sound_general.xml")
        new_h = int(m_h.group(2)) + 30
        txt = txt[: m_h.start(2)] + str(new_h) + txt[m_h.end(2) :]
        m = re.search(r'(<check_box\b[^>]*\bname="media_huds_autoplay"[^>]*/>\n)', txt, flags=re.DOTALL)
        if not m:
            raise RuntimeError("media_huds_autoplay anchor not found in panel_preferences_sound_general.xml")
        ins = (
            '  <check_box\n'
            '    name="autoplay_music_stream_check"\n'
            '    control_name="SlipstreamAutoPlayMusic"\n'
            '    enabled_control="AudioStreamingMusic"\n'
            '    value="true"\n'
            '    follows="left|top"\n'
            '    layout="topleft"\n'
            '    tool_tip="Automatically play parcel music streams when entering a parcel, even when Auto-play media is set to Never"\n'
            '    label="Auto-play parcel music stream"\n'
            '    left="23"\n'
            '    top_delta="22"\n'
            '    width="225"\n'
            '    height="15"/>\n'
            '  <check_box\n'
            '    name="autoplay_prim_media_check"\n'
            '    control_name="SlipstreamAutoPlayPrimMedia"\n'
            '    enabled_control="AudioStreamingMedia"\n'
            '    value="false"\n'
            '    follows="left|top"\n'
            '    layout="topleft"\n'
            '    tool_tip="Uncheck to require manually clicking each Media on a Prim (MOAP) object before it activates"\n'
            '    label="Auto-play media on prims (MOAP)"\n'
            '    left="260"\n'
            '    top_pad="-15"\n'
            '    width="225"\n'
            '    height="15"/>\n'
        )
        txt = txt[: m.end()] + ins + txt[m.end() :]
        p.write_text(txt, encoding="utf-8")
        print(f"[11] Updated panel_preferences_sound_general.xml (scroll -> {new_h})")

    # 12. app_settings\settings.xml
    p = install_dir / r"app_settings\settings.xml"
    txt = p.read_text(encoding="utf-8")
    txt = set_setting_value(txt, "BackgroundFPSLimit", "integer", "60")
    txt = set_setting_value(txt, "PluginInstancesCPULimit", "real", "0.0")
    txt = set_setting_value(txt, "PluginInstancesLow", "integer", "8")
    txt = set_setting_value(txt, "PluginInstancesNormal", "integer", "8")
    txt = set_setting_value(txt, "RenderVKProjStochasticAdaptiveHistory", "integer", "0")
    txt = set_setting_value(txt, "PluginInstancesTotal", "integer", "16")
    txt = set_setting_value(txt, "UpdateCheckURLRelease", "string", DOG_FEED_URL)
    txt = set_setting_value(txt, "UpdateCheckURLBeta", "string", DOG_FEED_URL)
    txt = set_setting_value(txt, "UpdateCheckURLJetstream", "string", DOG_FEED_URL)
    txt = set_setting_value(txt, "UpdateCheckFakeVersion", "string", feed_build)

    custom_defs = [
        ("FishingSpyEnabled", "Automatically trigger Ctrl+N (Cast) and Ctrl+X (Reel) gestures on [N-O] Fishing rod chat messages.", "Boolean", "integer", "0"),
        ("GeminiTranslateEnabled", "Toggle live Gemini translation for incoming and outgoing IMs and chat.", "Boolean", "integer", "0"),
        ("SlipstreamMaxDLSS", "One-click Max DLSS + Ray Tracing quality preset toggle (reverts previous values when unchecked).", "Boolean", "integer", "0"),
        ("SlipstreamAutoPlayMusic", "Automatically play parcel music streams even when parcel media auto-play is disabled.", "Boolean", "integer", "1"),
        ("SlipstreamAutoPlayPrimMedia", "Automatically play Media on a Prim (MOAP) objects; when disabled, click each prim face to activate it.", "Boolean", "integer", "0"),
        ("SlipstreamFirestormAOController", "Use the compact/expandable Firestorm-style Animation Overrider controller window instead of the default AO control bar.", "Boolean", "integer", "0"),
        ("SlipstreamEnhancedStars", "Boost night-sky star size and contrast so stars stay clearly visible through moonlight and FSR/DLSS upscaling.", "Boolean", "integer", "1"),
        ("SlipstreamStarDensity", "Live multiplier (0.0 to 3.0) for night-sky star density and faint-star visibility in both Physical Night and classic Second Life skies.", "F32", "real", "1.0"),
        ("SlipstreamExternalOverlayApiEnabled", "Enable the localhost (127.0.0.1) HTTP/JSON API for pushing external text to the External Overlay window.", "Boolean", "integer", "1"),
        ("SlipstreamExternalOverlayPort", "TCP port on 127.0.0.1 for the External Overlay HTTP API.", "U32", "integer", "47621"),
        ("SlipstreamExternalOverlayOpacity", "Background opacity (0.0 to 1.0) of the External Overlay window.", "F32", "real", "0.75"),
        ("SlipstreamExternalOverlayClickThrough", "Pass clicks and scroll through the External Overlay window (the Click-through checkbox stays interactive).", "Boolean", "integer", "0"),
        ("SlipstreamExternalOverlayMaxLines", "Maximum buffered entries retained in the External Overlay window.", "U32", "integer", "200"),
        ("SlipstreamExternalOverlayRect", "Saved fallback window rectangle (left, top, right, bottom) for the External Overlay window.", "Rect", "array", "\n        <integer>0</integer>\n        <integer>0</integer>\n        <integer>0</integer>\n        <integer>0</integer>\n      "),
        ("SlipstreamObjectBrushRadius", "Radius in meters of the Object / Foliage Brush placement circle.", "F32", "real", "6.0"),
        ("SlipstreamObjectBrushDensity", "Objects scattered per click or drag step in Object Brush Mode.", "S32", "integer", "3"),
        ("SlipstreamObjectBrushMinSpacing", "Minimum horizontal distance in meters between brush-placed objects.", "F32", "real", "2.0"),
        ("SlipstreamObjectBrushOrderMode", "Palette selection order (0=Weighted Random, 1=Balanced Shuffle, 2=Sequential).", "S32", "integer", "1"),
        ("SlipstreamObjectBrushRandomYaw", "Randomize Z rotation (0-360 deg) of newly placed brush objects.", "Boolean", "integer", "1"),
        ("SlipstreamObjectBrushScaleJitter", "Random uniform scale variation (+/-%) applied to brush-placed objects.", "F32", "real", "15.0"),
        ("SlipstreamObjectBrushSinkZ", "Vertical sink offset in meters applied after rezzing to ground trunks on slopes.", "F32", "real", "0.05"),
        ("SlipstreamObjectBrushPaintOnObjects", "Raycast onto mesh/prim surfaces instead of terrain only when painting objects.", "Boolean", "integer", "1"),
        ("SlipstreamObjectBrushAlignToSlope", "Align placed object upright axis to ground or surface normal.", "Boolean", "integer", "0"),
        ("SlipstreamObjectBrushReserveLI", "Safety Land Impact buffer; brush painting stops when parcel free LI drops to or below this value.", "S32", "integer", "10"),
        ("SlipstreamGraphicsAdvisorOffered", "Tracks whether the one-time Graphics Setup &amp; Firestorm Migration offer prompt has been shown.", "Boolean", "integer", "0"),
    ]
    to_add = []
    for key, comment, typ, vtag, val in custom_defs:
        if f"<key>{key}</key>" not in txt:
            to_add.append(
                f"\n    <key>{key}</key>\n"
                f"    <map>\n"
                f"      <key>Comment</key>\n"
                f"      <string>{comment}</string>\n"
                f"      <key>Persist</key>\n"
                f"      <integer>1</integer>\n"
                f"      <key>Type</key>\n"
                f"      <string>{typ}</string>\n"
                f"      <key>Value</key>\n"
                f"      <{vtag}>{val}</{vtag}>\n"
                f"    </map>"
            )
    if to_add:
        tail_m = re.search(r"(\s*</map>\s*</llsd>\s*)$", txt)
        if not tail_m:
            raise RuntimeError("Closing </map></llsd> not found in settings.xml")
        txt = txt[: tail_m.start()] + "".join(to_add) + txt[tail_m.start() :]
        print(f"[12] Inserted {len(to_add)} custom settings into app_settings/settings.xml")

    txt_updated = re.sub(
        r"(<key>SlipstreamObjectBrushPaintOnObjects</key>\s*<map>.*?<key>Value</key>\s*<integer>)0(</integer>\s*</map>)",
        r"\g<1>1\g<2>",
        txt,
        count=1,
        flags=re.DOTALL,
    )
    if txt_updated != txt:
        txt = txt_updated
        print("[12] Updated SlipstreamObjectBrushPaintOnObjects default to 1 in app_settings/settings.xml")
    p.write_text(txt, encoding="utf-8")

    # 12b. app_settings\settings_per_account.xml
    p_pa = install_dir / r"app_settings\settings_per_account.xml"
    if p_pa.exists():
        txt_pa = p_pa.read_text(encoding="utf-8")
        if "<key>SlipstreamObjectBrushPalette</key>" not in txt_pa:
            pa_block = (
                "\n  <key>SlipstreamObjectBrushPalette</key>\n"
                "  <map>\n"
                "      <key>Comment</key>\n"
                "      <string>Saved per-account Object Brush palette entries (item_uuid:weight comma list).</string>\n"
                "      <key>HideFromEditor</key>\n"
                "      <integer>1</integer>\n"
                "      <key>Persist</key>\n"
                "      <integer>1</integer>\n"
                "      <key>Type</key>\n"
                "      <string>String</string>\n"
                "      <key>Value</key>\n"
                "      <string />\n"
                "  </map>"
            )
            tail_m = re.search(r"(\s*</map>\s*</llsd>\s*)$", txt_pa)
            if not tail_m:
                raise RuntimeError("Closing </map></llsd> not found in settings_per_account.xml")
            txt_pa = txt_pa[: tail_m.start()] + pa_block + txt_pa[tail_m.start() :]
            p_pa.write_text(txt_pa, encoding="utf-8")
            print("[12b] Added SlipstreamObjectBrushPalette to settings_per_account.xml")

    # Validate XML well-formedness across every touched XML file
    for rel in rels:
        if rel.endswith(".xml"):
            ET.parse(install_dir / rel)
    print(f"[OK] All XUI/settings changes applied and XML-validated in {install_dir}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install-dir", type=Path, default=DEFAULT_INSTALL_DIR,
                        help="Installed Slipstream Viewer directory (default: %%LOCALAPPDATA%%\\Programs\\Slipstream)")
    parser.add_argument("--backup-dir", type=Path, default=None,
                        help="Optional directory to save untouched originals before patching")
    parser.add_argument("--dog-tag", default=DEFAULT_DOG_TAG,
                        help="Dog Edition release tag (e.g. v1.7.0.34-dog.2)")
    args = parser.parse_args()
    return apply_xui(args.install_dir, args.backup_dir, args.dog_tag)


if __name__ == "__main__":
    sys.exit(main())
