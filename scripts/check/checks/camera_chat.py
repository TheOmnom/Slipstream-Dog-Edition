"""Camera mode's chat line (#703, decision 9.2, boards 11 / 11b).

Compiles scripts/check/test_camera_chat.cpp with the host C++ compiler and runs it: the stream's count, fade,
pause and expiry, which log lines are new, the key routing (T opens, Enter sends and closes, Esc closes, every
key types while open, a held key is one press) and the field's state.

Source rules:
  KEY    T is a rebindable camera command (camera_chat) named on the F1 card; Enter and Esc of the open field
         are handled by the overlay before the shutter or the exit; the line sends through the chat bar's own
         path (LLFloaterIMNearbyChat::sendChatText, which honours RLVa), never a send of its own.
  VIEW   the stream and the field live in camera mode's document and read nearby chat only through the log.
  FADE   a fading line drops its backdrop blur (the blur ignores opacity: a solid blurred box otherwise).
  COLOUR LLNewUIKit::chatColor, taken from llnewuikitstyle.cpp and run (test_camera_chat_colour.cpp): 4.5:1 on
         the kit's surfaces in both themes, hue kept.
"""
import os
import re
import shutil
import subprocess
import tempfile

NAME = "camera-chat"
STAGE = "source"
DESCRIPTION = "camera mode's chat line: stream fade/count, T / Enter / Esc / H routing, field state (tests)"
GUARDS = "Enter that shoots while typing, a sent line that skips RLVa, keys that walk the avatar while the line is open."

HEADER = "indra/newview/slcamerachat.h"
TEST = "scripts/check/test_camera_chat.cpp"
COLOUR_TEST = "scripts/check/test_camera_chat_colour.cpp"
KIT = "indra/newview/llnewuikitstyle.cpp"
VIEW = "indra/newview/slcameraview.cpp"
MODE = "indra/newview/slcameramode.cpp"
KEYS = "indra/newview/skins/default/xui/en/key_commands.xml"
STRINGS = "indra/newview/skins/default/xui/en/strings.xml"


def _read(ctx, rel):
    try:
        with open(ctx.path(rel), encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def source_rules(ctx):
    bad = []
    view, mode, keys, strings = _read(ctx, VIEW), _read(ctx, MODE), _read(ctx, KEYS), _read(ctx, STRINGS)
    if 'name="camera_chat"' not in keys:
        bad.append("KEY: camera_chat is not declared in key_commands.xml (T, rebindable)")
    if '"camera_chat"' not in view:
        bad.append("KEY: the F1 card does not list camera_chat")
    if '"camera_chat"' not in mode:
        bad.append("KEY: camera mode does not route camera_chat")
    if "slcamchat::route" not in view or "slcamerachat.h" not in view:
        bad.append("VIEW: key routing must go through slcamchat::route (the tested code)")
    if "LLFloaterIMNearbyChat::sendChatText" not in view:
        bad.append("KEY: the line must send through LLFloaterIMNearbyChat::sendChatText (RLVa, channels, auto split)")
    if re.search(r"send_chat_from_viewer\s*\(", view):
        bad.append("KEY: no send path of its own (send_chat_from_viewer skips the chat bar's rules)")
    if "LLNearbyChatLog" not in view:
        bad.append("VIEW: the stream reads nearby chat through LLNearbyChatLog")
    # FADE (final review D-I4)
    m = re.search(r'kCameraRml = R"rml\((.*?)\)rml"', view, flags=re.S)
    rml = m.group(1) if m else ""
    if 'data-class-fade="l.fading"' not in rml or not re.search(r"\.glass \.cln\.fade \{\s*backdrop-filter: none;", rml):
        bad.append("FADE: a fading chat line drops its backdrop blur (.glass .cln.fade), as #bar.away does")
    if 'RegisterMember("fading", &ChatLine::fading)' not in view or not re.search(r"c\.fading\s*=\s*step < 20", view):
        bad.append("FADE: a line is fading while its alpha is under 1")
    for s in ("CameraModeKeyChat", "CameraModeChatPlaceholder", "CameraModeChatSend", "CameraModeChatBack"):
        if 'name="%s"' % s not in strings:
            bad.append("STRINGS: %s is missing" % s)
    return bad


def run(ctx, result):
    if not os.path.exists(ctx.path(HEADER)):
        result.fail("%s is missing" % HEADER)
        result.summary = "header missing"
        return
    cxx = os.environ.get("CXX") or shutil.which("c++") or shutil.which("clang++")
    if not cxx:
        result.warn("no C++ compiler: chat line tests not run")
        result.summary = "not run"
        return
    with tempfile.TemporaryDirectory() as tmp:
        for flags, tag in (([], "plain"), (["-ffast-math"], "fast-math")):
            exe = os.path.join(tmp, "test_camera_chat_" + tag)
            c = subprocess.run([cxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-I" + ctx.path("indra/newview")]
                               + flags + [ctx.path(TEST), "-o", exe], capture_output=True, text=True)
            if c.returncode:
                result.fail("compile failed (%s):\n%s%s" % (tag, c.stdout, c.stderr))
                return
            r = subprocess.run([exe], capture_output=True, text=True)
            if r.returncode:
                result.fail("%s: %s%s" % (tag, r.stdout, r.stderr))
                return
        # COLOUR: the kit's chatColor, as shipped
        kit = _read(ctx, KIT)
        m = re.search(r"\nstd::string LLNewUIKit::chatColor\(.*?\n\}\n", kit, flags=re.S)
        if not m:
            result.fail("COLOUR: LLNewUIKit::chatColor not found in %s" % KIT)
            return
        with open(os.path.join(tmp, "chatcolour.inc"), "w", encoding="utf-8") as f:
            f.write(m.group(0))
        for flags, tag in (([], "plain"), (["-ffast-math"], "fast-math")):
            exe = os.path.join(tmp, "test_camera_chat_colour_" + tag)
            c = subprocess.run([cxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-I" + tmp]
                               + flags + [ctx.path(COLOUR_TEST), "-o", exe], capture_output=True, text=True)
            if c.returncode:
                result.fail("COLOUR: compile failed (%s):\n%s%s" % (tag, c.stdout, c.stderr))
                return
            r = subprocess.run([exe], capture_output=True, text=True)
            if r.returncode:
                result.fail("COLOUR %s: %s%s" % (tag, r.stdout, r.stderr))
                return
    bad = source_rules(ctx)
    for b in bad:
        result.fail(b)
    if not bad:
        result.summary = "tests pass (plain and fast-math); T / Enter / Esc / H follow decision 9.2"
