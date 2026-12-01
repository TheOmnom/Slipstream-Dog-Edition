"""The new interface's stream: nearby chat over the world (#703, decision 6.6, rules 2.6, 6.5, 7.9, 8.6,
8.8 and 9.6; boards 1, 2, 7a, 7b and 8).

Compiles scripts/check/test_newui_stream.cpp with the host C++ compiler (plain and -ffast-math) and runs
it: the lines (five, 15 s, the fade), bursts folded into "x N", the pause in place with its count of new
lines, pointing with its grace, the place beside the Chat panel (side edge, above, below, its place while
closed, 48 dp above the bottom edge by default), the moved place, its drag and its saved form, and the
online line's text.

Source rules:
  SHARED   camera mode's chat line and the stream share slchatstream.h (slcamerachat.h takes its Stream,
           fade and count from it, never a copy of its own).
  SOURCE   llnewuistream.cpp reads nearby chat only through LLNearbyChatLog, the camera's source, and
           decides through slstream (follow / at / Drag / Pointing / Stream::hold / presenceText).
  NAMES    RLVa: a hidden name stays hidden (LLViewerChat::hideSenderName), a filtered or @shownames name is
           LLNewUIPerson::anonym and no handle (slnewui::avatarPresentationAllowed); friends are not marked.
  HANDLES  a name opens the person card (LLNewUIPerson::openCard), a right press the person menu with Copy
           this line (openMenu with the line); a click on a line opens Nearby chat in the panel.
  OVERLAY  while the stream runs the classic nearby overlay is off (LLViewerChat::isNearbyChatOverlayVisible)
           and the online toast is a stream line (llnotificationtiphandler.cpp asks takePresence first).
  INPUT    llnewui.cpp keeps every press on the stream (toRml, keepsKeyboard, the right press, the grip's
           mouse capture and its end on capture lost); the document shows without focus; its body takes focus (a
           click runs) and stays under the windows by a negative z-index (a click never pulls it up).
  DOC      the document has the board's parts (.ln, .who, .oico for objects, .x for the count, the 24 x 3 dp
           grip, the pill) in dp, on the kit's tokens, and a fading line drops its backdrop blur.
  LAYOUT   "Reset the layout" clears UINewStreamPlace (per account), and the grip's menu offers Follow the
           Chat panel.
"""
import os
import re
import shutil
import subprocess
import tempfile

NAME = "newui-stream"
STAGE = "source"
DESCRIPTION = "the stream (nearby chat over the world): lines / fold / pause / place / drag rules tested; source, RLVa, input and overlay wired"
GUARDS = "Nearby chat shown twice or not at all in the new interface, a stream that steals presses or the keyboard, names that leak past RLVa."

HEADER = "indra/newview/slchatstream.h"
TEST = "scripts/check/test_newui_stream.cpp"
CAMERA = "indra/newview/slcamerachat.h"
STREAM = "indra/newview/llnewuistream.cpp"
STREAM_H = "indra/newview/llnewuistream.h"
DOCS = "indra/newview/llnewuistreamdocs.h"
NEWUI = "indra/newview/llnewui.cpp"
CHATCPP = "indra/newview/llviewerchat.cpp"
TIP = "indra/newview/llnotificationtiphandler.cpp"
MENUS = "indra/newview/llnewuimenus.cpp"
ACCOUNT = "indra/newview/app_settings/settings_per_account.xml"
STRINGS = "indra/newview/skins/default/xui/en/strings.xml"
CMAKE = "indra/newview/CMakeLists.txt"
HOST = "indra/newview/llrmluihost.cpp"


def _read(ctx, rel):
    try:
        with open(ctx.path(rel), encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def _body(text, start):
    i = text.find(start)
    if i < 0:
        return ""
    j = text.find("{", i)
    depth = 0
    for k in range(j, len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if depth == 0:
                return text[i:k + 1]
    return text[i:]


def source_rules(ctx):
    bad = []
    camera = _read(ctx, CAMERA)
    if '#include "slchatstream.h"' not in camera or "using slstream::Stream;" not in camera:
        bad.append("SHARED: slcamerachat.h takes its Stream from slchatstream.h")
    if re.search(r"\bclass Stream\b", camera):
        bad.append("SHARED: slcamerachat.h keeps a Stream of its own (a copy)")

    s = _read(ctx, STREAM)
    if not s:
        bad.append("SOURCE: %s is missing" % STREAM)
        return bad
    for needle in ("LLNearbyChatLog::instance()", "slstream::follow(", "slstream::at(", "slstream::Drag", "slstream::Pointing",
                   ".hold(", "slstream::presenceText(", "slstream::parseMoved(", "slstream::formatMoved("):
        if needle not in s:
            bad.append("SOURCE: %s lacks %s" % (STREAM, needle))
    for needle in ("LLViewerChat::hideSenderName(", "LLNewUIPerson::anonym(", "slnewui::avatarPresentationAllowed(",
                   "presentation.namesFiltered"):
        if needle not in s:
            bad.append("NAMES: %s lacks %s" % (STREAM, needle))
    if "friendFlag" in s or "$friend" in _read(ctx, DOCS):
        bad.append("NAMES: the stream does not mark friends (decision 7, rule 6.5)")
    for needle in ("LLNewUIPerson::instance().openCard(", "LLNewUIPerson::instance().openMenu(", "showConversation(LLUUID::null)"):
        if needle not in s:
            bad.append("HANDLES: %s lacks %s" % (STREAM, needle))
    if "Follow the Chat panel" not in s and "NewUIStreamFollow" not in s:
        bad.append("LAYOUT: the grip's menu offers Follow the Chat panel")
    if "Rml::FocusFlag::None" not in s or "FocusFlag::Auto" in s:
        bad.append("INPUT: the stream's document shows without focus")

    # review fixes of 31d1f59fb8
    take = _body(s, "bool LLNewUIStream::takePresence(")
    for needle in ('n->getPayload()["FROM_ID"]', "RlvActions::canShowName(RlvActions::SNC_DEFAULT", "LLNewUIPerson::anonym(",
                   "slnewui::newuiAvatarName(", "chat.mRlvNamesFiltered", "slstream::presenceShown(",
                   "LLScreenChannel::getStartUpToastShown()", "gAgent.isDoNotDisturb()"):
        if needle not in take:
            bad.append("NAMES: takePresence lacks %s (the online line's name by id, RLVa's anonym; held as the toast is)" % needle)
    if re.search(r'presenceText\(\s*subs\["NAME"\]', take):
        bad.append("NAMES: takePresence names the friend from the notification's raw NAME (RLVa @shownames leaks)")
    sync = _body(s, "bool LLNewUIStream::sync(")
    if "slstream::skipBacklog(" not in sync or re.search(r"dt\s*>\s*2", sync):
        bad.append("SOURCE: the backlog is skipped only when play was away (slstream::skipBacklog), never for a long frame")
    if "LLNewUIStream::instance().away()" not in _read(ctx, HOST):
        bad.append("SOURCE: the RmlUi host tells the stream when play goes away (camera mode, Video Studio)")
    if "std::move(" not in _body(s, "void publish("):
        bad.append("COPY: publish moves the kept entries (no copy each frame)")
    if "savedSnapshot()" in _body(s, "slstream::Spot followSpot("):
        bad.append("COPY: followSpot reads a cached saved rect (no savedSnapshot copy each frame)")
    for fn in ("bool LLNewUIStream::start(", "bool LLNewUIStream::reload("):
        if "PushToBack()" not in _body(s, fn):
            bad.append("INPUT: %s puts the stream under the windows (PushToBack)" % fn.split("::")[1].rstrip("("))

    chat = _read(ctx, CHATCPP)
    vis = _body(chat, "bool LLViewerChat::isNearbyChatOverlayVisible()")
    if "slNewUIStreamRuns()" not in vis:
        bad.append("OVERLAY: LLViewerChat::isNearbyChatOverlayVisible is off while the stream runs")
    tip = _read(ctx, TIP)
    proc = _body(tip, "bool LLTipHandler::processNotification(")
    if "LLNewUIStream::takePresence(" not in proc or proc.find("LLNewUIStream::takePresence(") > proc.find("logToNearbyChat"):
        bad.append("OVERLAY: the tip handler asks LLNewUIStream::takePresence before it logs or shows a toast")

    newui = _read(ctx, NEWUI)
    to_rml = _body(newui, "bool toRml(")
    if "LLNewUIStream::instance().ownsDocument(doc)" not in to_rml:
        bad.append("INPUT: toRml does not count the stream's document as ours")
    keeps = _body(newui, "bool keepsKeyboard(")
    if "LLNewUIStream::instance().ownsDocument(doc)" not in keeps:
        bad.append("INPUT: a press on the stream keeps the keyboard where it was (keepsKeyboard)")
    right = _body(newui, "bool handleRightMouseDown(")
    stream_right = _body(newui, "bool streamRightPress(")
    if "streamRightPress(x, y, mask)" not in right or "LLNewUIStream::instance().rightPress(" not in stream_right or \
            "rightOnBar = true" not in stream_right:
        bad.append("INPUT: a right press on the stream stays on it, its release too (streamRightPress -> LLNewUIStream::rightPress)")
    if right.find("streamRightPress(x, y, mask)") > right.find("personRightPress(x, y, mask)"):
        bad.append("INPUT: the stream takes its right press before the names' person menu (it passes the line)")
    if "LLNewUIStream::instance().gripHeld()" not in _body(newui, "bool press("):
        bad.append("INPUT: the grip's drag keeps the mouse (gripHeld)")
    if "LLNewUIStream::instance().endDrag()" not in _body(newui, "void onMouseCaptureLost()"):
        bad.append("INPUT: a lost capture ends the grip's drag")
    for needle in ("LLNewUIStream::instance().start(", "LLNewUIStream::instance().stop()", "LLNewUIStream::instance().reload(",
                   "LLNewUIStream::instance().sync(", '"newui-stream.rml"'):
        if needle not in newui:
            bad.append("INPUT: llnewui.cpp lacks %s" % needle)

    docs = _read(ctx, DOCS)
    # Its clicks run, and a click never pulls it over the windows: RmlUi pulls a document to the front
    # when its element takes focus only while its z-index is auto, and clicks nothing in a document whose
    # body takes no focus (in-game the lines, names and pill did nothing under 'focus: none').
    body = re.search(r"\nbody \{([^}]*)\}", docs)
    if not body or not re.search(r"z-index:\s*-\d+;", body.group(1)):
        bad.append("INPUT: the stream's body needs a negative z-index (a click never pulls it over the windows)")
    if body and "focus: none" in body.group(1):
        bad.append("INPUT: the stream's body must take focus (focus: none clicks nothing in it)")
    for needle in ('class="ln"', 'class="who"', 'class="oico"', 'class="x"', 'id="sgrip"', 'id="spill"', "data-model=\"stream\""):
        if needle not in docs:
            bad.append("DOC: the stream's document lacks %s" % needle)
    if re.search(r"\d+px\b", docs):
        bad.append("DOC: a size in px (dp follows the UI scale)")
    if not re.search(r"\.glass \.ln\.fade \{\s*backdrop-filter: none;", docs):
        bad.append("DOC: a fading line drops its backdrop blur (.glass .ln.fade)")
    if not re.search(r"#sgrip \.bar \{[^}]*width: 24dp;[^}]*height: 3dp;", docs):
        bad.append("DOC: the grip is the panels' 24 x 3 dp pill")
    if re.search(r"#[0-9a-fA-F]{6}", docs):
        bad.append("DOC: a colour literal (the kit's tokens only)")

    menus = _read(ctx, MENUS)
    if "UINewStreamPlace" not in _body(menus, "void resetLayout()"):
        bad.append("LAYOUT: Reset the layout clears UINewStreamPlace")
    if "<key>UINewStreamPlace</key>" not in _read(ctx, ACCOUNT):
        bad.append("LAYOUT: UINewStreamPlace is not a per-account setting")
    strings = _read(ctx, STRINGS)
    for name in ("NewUIStreamNew", "NewUIStreamNewOne", "NewUIStreamGripTip", "NewUIStreamFollow", "NewUIStreamYou"):
        if '<string name="%s">' % name not in strings:
            bad.append("STRINGS: strings.xml has no %s" % name)
    cmake = _read(ctx, CMAKE)
    if "llnewuistream.cpp" not in cmake:
        bad.append("BUILD: llnewuistream.cpp is not in indra/newview/CMakeLists.txt")
    return bad


def run(ctx, result):
    if not os.path.exists(ctx.path(HEADER)):
        result.fail("%s is missing" % HEADER)
        result.summary = "header missing"
        return
    cxx = os.environ.get("CXX") or shutil.which("c++") or shutil.which("clang++")
    tested = False
    if not cxx:
        result.warn("no C++ compiler: the stream's rule tests not run")
    else:
        with tempfile.TemporaryDirectory() as tmp:
            for flags, tag in (([], "plain"), (["-ffast-math"], "fast-math")):
                exe = os.path.join(tmp, "test_newui_stream_" + tag)
                c = subprocess.run([cxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-I" + ctx.path("indra/newview")]
                                   + flags + [ctx.path(TEST), "-o", exe], capture_output=True, text=True)
                if c.returncode:
                    result.fail("compile failed (%s):\n%s%s" % (tag, c.stdout, c.stderr))
                    return
                r = subprocess.run([exe], capture_output=True, text=True)
                if r.returncode:
                    result.fail("%s: %s%s" % (tag, r.stdout, r.stderr))
                    return
            tested = True
    bad = source_rules(ctx)
    for b in bad:
        result.fail(b)
    if not bad:
        result.summary = ("rule tests pass (plain and fast-math); " if tested else "") + "source, RLVa, input, overlay and layout wired"
