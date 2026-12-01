"""The new interface's Chat panel to boards 7a-7c (#703, decision 6; the maintainer's conversations window).

Compiles scripts/check/test_newui_chatpanel.cpp with the host C++ compiler, with and without -ffast-math, and
runs it: the column collapsed / expanded by its handle (a click, a drag past 120 dp, the width kept), its marks
and tooltip captions, the picture's stand-in, the log's selected lines as copied text, the emoji search,
Contacts' order (friends online, groups with "Show N more", friends offline folded, "Search all residents…").

Source rules:
  WIRE     llnewuichat.cpp decides through llnewuichatpanel.h (afterHandle, contactRows, emojiSearch, copyText),
           opens a friend's person menu from Contacts (LLNewUIPerson, slperson::List::Contacts), reads the classic
           emoji dictionary and its recently used list, copies to the clipboard, says "Message nearby", and puts the
           conversation's actions in the panel's where-it-lives menu (whereRows).
  DOC      the chat document has the column's handle, the rows' tooltip, Contacts, the emoji picker and the bound
           placeholder; no ">>" toggle, no Send button, no "New conversation" picker, no header buttons.
  KIT      a placeholder is muted (input.bare:placeholder-shown).
  FRAME    the window framework puts a panel's whereRows above its where-it-lives rows.
  NOTICES  a group notice stays a card while the new interface's cards run (not a request in the chat log).
  REQUEST  an object's or a script's request is a card while the cards run (slchat::requestInChat), a person's
           stays in the chat; a request's answers never clip; a disabled one does nothing.
  SETTINGS UINewChatColumnWidth is a per-account F32.
"""
import os
import re
import shutil
import subprocess
import tempfile

NAME = "newui-chatpanel"
STAGE = "source"
DESCRIPTION = "Chat panel (boards 7a-7c): column, marks, selection copy, emoji search, Contacts order tested; document and wiring"
GUARDS = "A chat column unlike the boards, Contacts missing, a log that cannot be copied, group notices doubled into the chat."

HEADER = "indra/newview/llnewuichatpanel.h"
TEST = "scripts/check/test_newui_chatpanel.cpp"
CHAT = "indra/newview/llnewuichat.cpp"
DOCS = "indra/newview/llnewuiwindowdocs.h"
KIT = "indra/newview/llnewuikitstyle.cpp"
FRAME = "indra/newview/llnewuiwindow.cpp"
SETTINGS = "indra/newview/app_settings/settings_per_account.xml"


def _read(ctx, rel):
    try:
        with open(ctx.path(rel), encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def source_rules(ctx):
    bad = []
    chat = _read(ctx, CHAT)
    for needle in ("slchat::afterHandle(", "slchat::contactRows(", "slchat::emojiSearch(", "slchat::copyText(",
                   "openMenu(id, event, slperson::List::Contacts)", "LLFloaterEmojiPicker::getRecentlyUsed()",
                   "LLFloaterEmojiPicker::onEmojiUsed(", "LLClipboard::instance().copyToClipboard(", "whereRows() override",
                   '"Message nearby"', 'getName()=="GroupNotice" && LLNewUINotices::instance().active()'):
        if needle not in chat:
            bad.append("WIRE: %s lacks %s" % (CHAT, needle))
    docs = _read(ctx, DOCS)
    # A request's answers keep their words (in-game: "Y N B" for Yes / No / Block): no clipping on
    # the flex item, which RmlUi then sizes to nothing; and a disabled answer does nothing.
    rb = re.search(r"\.rbtn \{(.*?)\}", docs, flags=re.S)
    if not rb or "overflow" in rb.group(1) or "text-overflow" in rb.group(1) or "max-width" in rb.group(1):
        bad.append("REQUEST: .rbtn must not clip (no overflow / text-overflow / max-width): its words shrink to nothing")
    # The open conversation has a second cue besides its background (rule 6.1; in-game: "very bad at
    # highlighting what IM I have open"): an accent ring round its picture or icon, on every row kind
    # (Contacts, Nearby, a conversation's picture).
    if ".crow.sel .selring" not in docs or docs.count('<span class="selring"></span>') < 3:
        bad.append("COLUMN: the open conversation needs its accent ring (.crow.sel .selring) on Contacts, Nearby and every conversation's picture")
    # Collapsed, Nearby's unread count has a corner of its own (it has an icon, not a picture), and a
    # one-to-one IM shows that they are typing where its status dot sits.
    if not re.search(r'<div class="cic" data-if="t.nearby">.*?<span class="pb"', docs):
        bad.append("COLUMN: Nearby needs its unread count on its icon's corner while the column is collapsed")
    if 'class="tyb" data-if="t.typing"' not in docs or "!t.typing" not in docs:
        bad.append("COLUMN: a conversation's picture needs the typing bubble in place of its status dot")
    # The classic ordering preferences: the conversations' Sort by and the contacts' name order.
    for needle in ("slchat::sessionBefore(", '"ConversationSortOrder"', '"ConversationsNearbyChatAtTop"', '"FSFriendListSortOrder"'):
        if needle not in chat:
            bad.append("ORDER: %s must follow the classic ordering (%s)" % (CHAT, needle))
    # A message keeps its own line breaks on screen (in-game: multi-line messages ran together).
    if not re.search(r"\.msg \.text \{[^}]*white-space: pre-line", docs):
        bad.append("TEXT: .msg .text must keep a message's line breaks (white-space: pre-line)")
    # A request from an object or a script is a card while the cards run (the owner's ruling), never a
    # line in the chat: the panel asks the cards (LLNewUINotices::takesRequest) through slchat::requestInChat.
    conv = chat.split("bool isConversationRequest(")[1].split("\n    }\n")[0] if "bool isConversationRequest(" in chat else ""
    if "slchat::requestInChat(" not in conv or "LLNewUINotices::instance().takesRequest(" not in conv:
        bad.append("REQUEST: isConversationRequest must leave the cards' requests to them (slchat::requestInChat, takesRequest)")
    # The time on pointing only where the line does not show it already (in-game: shown twice).
    if 'class="hover-time caption" data-if="!stamps || grouped"' not in docs:
        bad.append("TIME: the hover time must show only when the line's own time does not (data-if \"!stamps || grouped\")")
    # Emoji shortcodes as the classic field: suggestions on ":xx", the glyph on the closing ':'.
    for needle in ("slchat::emojiToken(", "slchat::replaceShortcode(", "mSuggestInsert"):
        if needle not in chat:
            bad.append("EMOJI: %s must handle typed shortcodes (%s)" % (CHAT, needle))
    # "X is typing..." under a one-to-one IM, as the classic IM window (in-game: never shown).
    if '"IM_typing_start_string"' not in chat or 'dirty("typing")' not in chat:
        bad.append("TYPING: %s must fill the typing line from the other side's typing (IM_typing_start_string)" % CHAT)
    # A row's count stays inside its own row (in-game: it read as the row above's): the 28 dp picture
    # sits 2 dp into a 32 dp row, so the badge may rise at most 2 dp above the picture.
    pb = re.search(r"^\.pb \{[^}]*?top: (-?[\d.]+)dp", docs, flags=re.M)
    if not pb or float(pb.group(1)) < -2.0:
        bad.append("COUNT: .pb must stay inside its row (top no higher than -2dp)")
    # Picking a conversation (a click on its row, Alt+Left / Right) puts the keyboard in its field, as the
    # classic conversations window (in-game: "switching tab doesn't auto focus the input").
    if "select(size_t(a[0].Get<int>())); focusCompose(true);" not in chat or "% n); focusCompose(true);" not in chat:
        bad.append("FOCUS: picking a conversation must focus its field (focusCompose(true) after a user's select)")
    # ...also picked while Contacts shows: its line is hidden until the next layout, so the focus waits for it.
    fc = chat.split("void focusCompose(")[1].split("\n    }\n")[0] if "void focusCompose(" in chat else ""
    if "mFieldNeedsFocus = true" not in fc:
        bad.append("FOCUS: focusCompose must wait for a line not shown yet (from Contacts) rather than drop the focus")
    # The spell check's underlined copy stays inside the field (in-game: a misspelled word scrolled off the
    # field's left was drawn beside it): RmlUi clips only content past the right or bottom edge unless the
    # box clips always, and the kit's .bad colour must not paint the copy's words.
    sp = re.search(r"^#spell \{([^}]*)\}", docs, flags=re.M)
    if not sp or "clip: always" not in sp.group(1):
        bad.append("SPELL: #spell must clip its copy always (clip: always): text scrolled off the left is not overflow to RmlUi")
    st = re.search(r"^#spellText \{([^}]*)\}", docs, flags=re.M)
    if not st or not re.search(r"(?<![-\w])width: \d{5,}dp", st.group(1)):
        bad.append("SPELL: #spellText must be one line wider than any chat line (RmlUi wraps between spans even in pre)")
    sb = re.search(r"^#spellText span\.bad \{([^}]*)\}", docs, flags=re.M)
    if not sb or "color: transparent" not in sb.group(1):
        bad.append("SPELL: #spellText span.bad must stay transparent (the kit's .bad colours text)")
    # A row's tooltip says the row's count now, also while it stays open (in-game: "6 new messages" after the
    # conversation was read): updateTip refreshes the open tip from the tabs.
    tip = chat.split("void updateTip(")[1].split("\n    }\n")[0] if "void updateTip(" in chat else ""
    if "tipNow(" not in tip or "if (mTipOn)" not in tip:
        bad.append("TIP: updateTip must refresh an open tooltip from the row's tab (tipNow) while it shows")
    if "if (button.disabled) return;" not in chat:
        bad.append("REQUEST: requestReply must ignore a disabled answer (if (button.disabled) return;)")
    a = docs.find("kChatRml")
    doc = docs[a:docs.find(')rml"', a)]
    for needle in ('id="colHandle"', 'id="coltip"', 'id="contactsView"', 'id="contactFilter"', 'id="emojiPicker"',
                   'data-attr-placeholder="hint"', 'data-class-sel="m.sel"', 'data-attr-line-index="it_index"'):
        if needle not in doc:
            bad.append("DOC: the chat document lacks %s" % needle)
    for gone in ("&gt;&gt;", 'id="railToggle"', 'data-event-click="send()"', 'id="conversationPicker"', 'data-for="a : acts"'):
        if gone in doc:
            bad.append("DOC: the chat document still has %s (boards 7a-7c)" % gone)
    if re.search(r"\d+px\b", doc):
        bad.append("DOC: a pixel size in the chat document (dp follows the UI scale)")
    if "input.bare:placeholder-shown { color: $muted; }" not in _read(ctx, KIT):
        bad.append("KIT: placeholders must be muted (input.bare:placeholder-shown)")
    if "w->whereRows()" not in _read(ctx, FRAME):
        bad.append("FRAME: %s must put a panel's whereRows in its where-it-lives menu" % FRAME)
    if not re.search(r"<key>UINewChatColumnWidth</key>\s*<map>.*?<string>F32</string>", _read(ctx, SETTINGS), re.S):
        bad.append("SETTINGS: UINewChatColumnWidth (F32, per account) is missing")
    return bad


def run(ctx, result):
    if not os.path.exists(ctx.path(HEADER)):
        result.fail("%s is missing" % HEADER)
        return
    cxx = os.environ.get("CXX") or shutil.which("c++") or shutil.which("clang++")
    tested = False
    if not cxx:
        result.warn("no C++ compiler: the chat panel's rule tests not run")
    else:
        with tempfile.TemporaryDirectory() as tmp:
            for extra in ([], ["-ffast-math"]):
                exe = os.path.join(tmp, "test_newui_chatpanel")
                c = subprocess.run([cxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", *extra, "-I" + ctx.path("indra/newview"),
                                    ctx.path(TEST), "-o", exe], capture_output=True, text=True)
                if c.returncode:
                    result.fail("compile failed %s:\n%s%s" % (" ".join(extra), c.stdout, c.stderr))
                    return
                r = subprocess.run([exe], capture_output=True, text=True)
                if r.returncode:
                    result.fail(" ".join(extra) + "\n" + r.stdout + r.stderr)
                    return
            tested = True
    bad = source_rules(ctx)
    for b in bad:
        result.fail(b)
    if not bad:
        result.summary = ("rule tests pass (fast-math too); " if tested else "") + "document, wiring, kit, frame, notices and setting"
