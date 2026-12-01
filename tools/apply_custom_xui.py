"""Apply Slipstream - Dog Edition XUI, settings, and icon edits onto an installed Slipstream Viewer."""

import argparse
import os
import re
import shutil
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

DEFAULT_INSTALL_DIR = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "Slipstream"
REPO_ROOT = Path(__file__).resolve().parent.parent


def set_setting_value(text: str, key: str, val_tag: str, new_val: str) -> str:
    pat = re.compile(
        rf"(<key>{re.escape(key)}</key>\s*<map>.*?<key>Value</key>\s*<{val_tag}>)([^<]*)(</{val_tag}>\s*</map>)",
        flags=re.DOTALL,
    )
    m = pat.search(text)
    if not m:
        raise RuntimeError(f"Setting '{key}' (<{val_tag}>) not found in app_settings/settings.xml")
    old_val = m.group(2)
    if old_val != new_val:
        print(f"    settings.xml: {key}: {old_val} -> {new_val}")
    return text[: m.start(2)] + new_val + text[m.end(2) :]


def apply_xui(install_dir: Path, backup_dir: Path | None = None) -> int:
    if not (install_dir / "SlipstreamViewer.exe").exists():
        print(f"ERROR: SlipstreamViewer.exe not found in {install_dir}")
        return 1

    rels = [
        r"skins\default\textures\phosphor\fish.svg",
        r"app_settings\commands.xml",
        r"app_settings\settings.xml",
        r"skins\default\textures\textures.xml",
        r"skins\slipstream\textures\textures.xml",
        r"skins\default\xui\en\strings.xml",
        r"skins\default\xui\en\floater_quick_prefs.xml",
        r"skins\default\xui\en\floater_preferences_graphics_advanced.xml",
        r"skins\default\xui\en\menu_viewer.xml",
        r"skins\default\xui\en\menu_inventory.xml",
        r"skins\default\xui\en\floater_im_session.xml",
        r"skins\default\xui\en\panel_preferences_sound_general.xml",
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

    # 2. app_settings\commands.xml
    p = install_dir / r"app_settings\commands.xml"
    txt = p.read_text(encoding="utf-8")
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
        p.write_text(txt, encoding="utf-8")
        print("[2] Added fishing_spy to app_settings/commands.xml")

    # 3 & 4. textures.xml
    for idx, rel in [(3, r"skins\default\textures\textures.xml"), (4, r"skins\slipstream\textures\textures.xml")]:
        p = install_dir / rel
        txt = p.read_text(encoding="utf-8")
        if 'name="Command_FishingSpy_Icon"' not in txt:
            line_ins = '  <texture name="Command_FishingSpy_Icon"   file_name="toolbar_icons/script.png"       preload="true" vector_file="phosphor/fish.svg" vector_color="IconColor" vector_box="0.056,0.056,0.944,0.944" />\n'
            m = re.search(r'(  <texture name="Command_Webbrowser_Icon"[^\n]*\n)', txt)
            if not m:
                raise RuntimeError(f"Command_Webbrowser_Icon anchor not found in {rel}")
            txt = txt[: m.end()] + line_ins + txt[m.end() :]
            p.write_text(txt, encoding="utf-8")
            print(f"[{idx}] Updated {rel}")

    # 5. strings.xml
    p = install_dir / r"skins\default\xui\en\strings.xml"
    txt = p.read_text(encoding="utf-8")
    if 'name="Command_FishingSpy_Label"' not in txt:
        ins = (
            '  <string name="Command_FishingSpy_Label">Auto-Fish</string>\n'
            '  <string name="Command_FishingSpy_Tooltip">Toggle [N-O] Fishing Spy (auto-triggers Ctrl+N on Cast and Ctrl+X on Reel)</string>\n'
        )
        anchor = '  <string name="Command_Webbrowser_Label">Web Browser</string>\n'
        if anchor not in txt:
            raise RuntimeError("Command_Webbrowser_Label anchor not found in strings.xml")
        txt = txt.replace(anchor, anchor + ins, 1)
        p.write_text(txt, encoding="utf-8")
        print("[5] Updated strings.xml")

    # 6. menu_viewer.xml
    p = install_dir / r"skins\default\xui\en\menu_viewer.xml"
    txt = p.read_text(encoding="utf-8")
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
        p.write_text(txt, encoding="utf-8")
        print("[6] Updated menu_viewer.xml")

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
            '                 tool_tip="Toggle Gemini Live Translation On/Off for this conversation"\n'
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
            '                 tool_tip="Gemini Translation Settings (API Key &amp; Outgoing Language)"\n'
            '                 width="27">\n'
            '                    <button.commit_callback\n'
            '                     function="IMSession.Menu.Action"\n'
            '                     parameter="xl8_config" />\n'
            '                </button>\n'
        )
        txt = txt[: m.end()] + ins + txt[m.end() :]
        p.write_text(txt, encoding="utf-8")
        print("[10] Updated floater_im_session.xml")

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
    txt = set_setting_value(txt, "PluginInstancesTotal", "integer", "16")

    custom_defs = [
        ("FishingSpyEnabled", "Automatically trigger Ctrl+N (Cast) and Ctrl+X (Reel) gestures on [N-O] Fishing rod chat messages.", "Boolean", "integer", "0"),
        ("GeminiTranslateEnabled", "Toggle live Gemini translation for incoming and outgoing IMs and chat.", "Boolean", "integer", "0"),
        ("SlipstreamMaxDLSS", "One-click Max DLSS + Ray Tracing quality preset toggle (reverts previous values when unchecked).", "Boolean", "integer", "0"),
        ("SlipstreamAutoPlayMusic", "Automatically play parcel music streams even when parcel media auto-play is disabled.", "Boolean", "integer", "1"),
        ("SlipstreamAutoPlayPrimMedia", "Automatically play Media on a Prim (MOAP) objects; when disabled, click each prim face to activate it.", "Boolean", "integer", "0"),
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
    p.write_text(txt, encoding="utf-8")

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
    args = parser.parse_args()
    return apply_xui(args.install_dir, args.backup_dir)


if __name__ == "__main__":
    sys.exit(main())
