"""The native Profile panel (#703, board 9b, decision 7): indra/newview/llnewuiprofilepage.h.

Compiles scripts/check/test_newui_profile.cpp with the host C++ compiler (plain and -ffast-math) and runs
it: the five tabs (no counts) and the words that open one, the Copy menu's rows (what each copies and
shows, the SLurl and the web profile link, truncation that never cuts a letter), the birth date and age
line, the interests chips, the actions (theirs in the card's order less Profile, Show on map only for a
friend who lets you find them; yours Change picture and Preview as others; the more menu with harm last),
the page (read / edit / preview), the changed fields and the footer text, what Save sends, the unsaved-close
decision and the notes saved as you type.

Source rules:
  ROUTE    the classic profile floaters ("profile", "legacy_profile") are rows of the routing table and
           open the native panel, one per person (llnewuiprofile.cpp: slNewUIShowProfile); "Open classic
           profile" opens the classic one through the bypass; the classic paths that need the classic
           floater object (picks and classifieds created or edited there) open it through the bypass.
  DATA     the panel reads and saves through the classic paths: LLAvatarPropertiesProcessor (the
           AgentProfile capability: sendAvatarPropertiesRequest) and LLPanelProfileTab's save
           (saveAgentProfileField, the same PUT); interests through sendInterestsInfoUpdate; the picture
           through LLProfileImagePicker / the classic texture picker. No new capability or message.
  RLV      the native profile counts as an open profile for RLVa (LLAvatarActions::profileVisible), Show on
           map greys under @showworldmap, the actions are refused as the person card refuses them
           (LLNewUIPerson::allowed).
  CLOSE    the frame asks the panel before closing it (closeRequested); unsaved changes ask the classic
           question (ProfileUnsavedChanges).
  CARD     your own person card's filled first action is Edit profile.
  KIT      the document uses the kit's tokens, no colour literals; sizes in dp.
  STRINGS  every NewUIProfile* string the controller uses is in strings.xml.
"""
import os
import re
import shutil
import subprocess
import tempfile

NAME = "newui-profile"
STAGE = "source"
DESCRIPTION = "Profile panel: tabs, Copy rows, age, actions, edit / preview, footer, close, notes tested; routing and data paths"
GUARDS = ("A classic profile opening beside the native one, a profile saved through a new protocol path, unsaved changes lost "
          "on close, or an open native profile RLVa cannot see.")

HEADER = "indra/newview/llnewuiprofilepage.h"
TEST = "scripts/check/test_newui_profile.cpp"
CTRL = "indra/newview/llnewuiprofile.cpp"
DOCS = "indra/newview/llnewuiprofiledocs.h"
ROUTE = "indra/newview/llnewuiwindowroute.h"
WINDOW = "indra/newview/llnewuiwindow.cpp"
WINDOW_H = "indra/newview/llnewuiwindow.h"
ACTIONS = "indra/newview/llavataractions.cpp"
PANELAVATAR = "indra/newview/llpanelavatar.h"
CARD = "indra/newview/llnewuipersoncard.h"
STRINGS = "indra/newview/skins/default/xui/en/strings.xml"


def _read(ctx, rel):
    try:
        with open(ctx.path(rel), encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def _code(text):
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)


def source_rules(ctx):
    bad = []
    route = _code(_read(ctx, ROUTE))
    for need in ('{ "profile", "profile", "" }', '{ "legacy_profile", "profile", "" }', '"profile", Gate::Always, Gate::Always'):
        if need not in route:
            bad.append("ROUTE: %s lacks %s" % (ROUTE, need))
    window = _code(_read(ctx, WINDOW))
    if "slNewUIShowProfile(" not in window:
        bad.append("ROUTE: the open-request handler sends the classic profile to slNewUIShowProfile")
    if "closeRequested()" not in window:
        bad.append("CLOSE: the frame's close (the close button, Esc, a toggle) asks the panel first (closeRequested)")
    if "virtual bool closeRequested()" not in _read(ctx, WINDOW_H):
        bad.append("CLOSE: LLNewUIWindow::closeRequested is not declared")
    ctrl = _code(_read(ctx, CTRL))
    if not ctrl:
        return bad + ["%s is missing" % CTRL]
    for need in ("slprofile::copyRows(", "slprofile::face(", "slprofile::more(", "slprofile::changed(", "slprofile::footerText(",
                 "slprofile::onClose(", "slprofile::after(", "slprofile::capFields(", "slprofile::interestsUpdate(",
                 "slprofile::bornLine(", "slprofile::interestChips(", "slprofile::reveal(", "NotesSaver"):
        if need not in ctrl:
            bad.append("ROUTE: %s does not use %s" % (CTRL, need))
    for need in ("sendAvatarPropertiesRequest(", "sendAvatarLegacyPropertiesRequest(", "sendPickInfoRequest(",
                 "saveAgentProfileField(", "sendInterestsInfoUpdate(", "LLProfileImagePicker", "LLFloaterTexturePicker",
                 "addObserver(", "removeObserver("):
        if need not in ctrl:
            bad.append("DATA: %s lacks %s (the classic profile's path)" % (CTRL, need))
    if re.search(r'getRegionCapability\("(?!AgentProfile|UploadAgentProfileImage)', ctrl):
        bad.append("DATA: the panel asks for a capability the classic profile does not use")
    if "ProfileUnsavedChanges" not in ctrl:
        bad.append("CLOSE: unsaved changes ask the classic question (ProfileUnsavedChanges)")
    if "LLNewUIPerson::allowed(" not in ctrl or "LLNewUIPerson::run(" not in ctrl:
        bad.append("RLV: the actions run and grey as the person card's (LLNewUIPerson::run / allowed)")
    if "RLV_BHVR_SHOWWORLDMAP" not in ctrl:
        bad.append("RLV: Show on map greys under @showworldmap, as classic")
    acts = _code(_read(ctx, ACTIONS))
    if "slNewUIProfileOpen(" not in acts:
        bad.append("RLV: LLAvatarActions::profileVisible counts the native profile (RLVa's hasOpenProfile)")
    if acts.count("SLNewUIClassicProfile") < 4:
        bad.append("ROUTE: createPick / showClassified / createClassified / showClassifieds open the classic profile (SLNewUIClassicProfile)")
    if "static bool saveAgentProfileField(" not in _read(ctx, PANELAVATAR):
        bad.append("DATA: LLPanelProfileTab::saveAgentProfileField (the classic save, by id) is missing")
    card = _read(ctx, CARD)
    if "Act::EditProfile" not in card:
        bad.append("CARD: your own person card has Edit profile")
    docs = _read(ctx, DOCS)
    a = docs.find('kProfileRml = R"rml(')
    rml = docs[a:docs.find(')rml";', a)] if a >= 0 else ""
    if not rml:
        bad.append("KIT: kProfileRml not found")
    else:
        if re.search(r"#[0-9a-fA-F]{3,8}\b|rgba?\(", rml):
            bad.append("KIT: a colour literal in the Profile document (use the kit's tokens)")
        if re.search(r"\b\d+px\b", rml):
            bad.append("KIT: px in the Profile document (sizes in dp)")
        for need in ("<whead/>", "<wgrip/>", "data-model=\"profile\"", "NewUI_Friend_Icon", "popRows", "footText", "Only you can see these"):
            if need not in rml:
                bad.append("KIT: the Profile document lacks %s" % need)
    # review fixes
    if "mNotesSaver.loaded = true" not in ctrl or "tab == 4 &amp;&amp; !loading" not in rml:
        bad.append("NOTES: the notes field and the save as you type wait for the notes to load (classic disables them until loaded)")
    if "mNotesSaver.retry(" not in ctrl or "mNotesInFlight" not in ctrl:
        bad.append("NOTES: a notes save not sent is tried again; a reply while one is on its way keeps the notes")
    if "slprofile::incoming(" not in ctrl:
        bad.append("SAVE: a reply asked for before a save landed never puts the old text back (slprofile::incoming)")
    if "hideAgeOffered &amp;&amp; !loading" not in rml:
        bad.append("SAVE: Hide my age waits for the profile to load")
    if "if (mSelf && mEditsDirty)" not in ctrl:
        bad.append("FRAME: the footer is worked out when an edit changes, not every frame")
    if "!mNameAsk.connected()" not in ctrl:
        bad.append("FRAME: an unknown name is asked for once, not at 4 Hz")
    if "!RlvActions::canShowName(" not in ctrl:
        bad.append("RLV: the Copy menu greys the rows that tell who it is under @shownames")
    if "!windows.collapsed(p) && !windows.hiddenTab(p)" not in ctrl:
        bad.append("RLV: an open profile is a shown one (not minimised, folded or behind a tab), as classic isShown()")
    where = window[window.find('if (w->kind == "profile")'):][:400]
    if "slNewUIProfileWho(w)" not in where or "closeRequested()" not in where:
        bad.append("ROUTE: Open classic profile from the where menu asks first and takes the panel's person")
    picks = _code(_read(ctx, "indra/newview/llpanelprofilepicks.cpp"))
    edit = picks[picks.find('verb == "edit"'):][:300]
    if "SLNewUIClassicProfile" not in edit:
        bad.append("ROUTE: secondlife:///app/pick/<id>/edit edits the pick in the classic profile (the bypass)")
    if "slroute::opensNative(" not in ctrl:
        bad.append("ROUTE: the native profile leaves a request inside the bypass to the classic one")
    strings = _read(ctx, STRINGS)
    for name in sorted(set(re.findall(r'tr\("(NewUIProfile\w+)"\)', ctrl))):
        if 'name="%s"' % name not in strings:
            bad.append("STRINGS: %s is not in strings.xml" % name)
    return bad


def friendship_rules(ctx):
    """The maintainer, 2026-11-29: a friend's three permissions on their profile, through the shared toggle."""
    bad = []
    c = _code(_read(ctx, CTRL))
    for need, why in (("slprofile::friendship(", "who gets them"), ("LLNewUIPerson::togglePermission(", "the shared toggle (editing asks first)"),
                      ("LLNewUIPerson::allows(", "what they let you"), ("PermGuard", "one toggle per click")):
        if need not in c:
            bad.append("FRIENDSHIP: %s must use %s (%s)" % (CTRL, need, why))
    d = _read(ctx, "indra/newview/llnewuiprofiledocs.h")
    for need in ('data-for="p : permRows"', "pev('perm', it_index)", "pev('permDouble', it_index)", "{{allow}}"):
        if need not in d:
            bad.append("FRIENDSHIP: the profile document must have %s" % need)
    return bad


def run(ctx, result):
    if not os.path.exists(ctx.path(HEADER)):
        result.fail("%s is missing" % HEADER)
        return
    cxx = os.environ.get("CXX") or shutil.which("c++") or shutil.which("clang++")
    tested = False
    if not cxx:
        result.warn("no C++ compiler: profile tests not run")
    else:
        for tag, flags in (("plain", []), ("fast-math", ["-ffast-math"])):
            with tempfile.TemporaryDirectory() as tmp:
                exe = os.path.join(tmp, "test_newui_profile")
                c = subprocess.run([cxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror"] + flags +
                                   ["-I" + ctx.path("indra/newview"), ctx.path(TEST), "-o", exe],
                                   capture_output=True, text=True)
                if c.returncode:
                    result.fail("compile failed (%s):\n%s%s" % (tag, c.stdout, c.stderr))
                    return
                r = subprocess.run([exe], capture_output=True, text=True)
                if r.returncode:
                    result.fail("%s: %s%s" % (tag, r.stdout, r.stderr))
                    return
                tested = True
    bad = source_rules(ctx) + friendship_rules(ctx)
    for x in bad:
        result.fail(x)
    if not bad:
        result.summary = ("tabs / copy / age / actions / footer / close / notes tests pass; " if tested else "") + \
            "routing, data paths, RLVa and close wired"
