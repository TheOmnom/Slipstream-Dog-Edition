"""The native Inventory panel to board 6 (#703, task 19, decision 3.1).

Compiles scripts/check/test_newui_inventory.cpp with the host C++ compiler and runs it: the row menu's
actions per selection (Delete only for removable items), the "worn" word, the line-set icon for each
classic icon, the flat view's row label.

Source rules:
  FACE     the panel keeps its tabs, its search field and the "worn" word.
  LOGIN    (final review C-M4) the native windows restored at login are routed kinds only: the native
           Inventory never reopens at login while Inventory is classic by default (unrouted).
"""
import os
import re
import shutil
import subprocess
import tempfile

NAME = "newui-inventory"
STAGE = "source"
DESCRIPTION = "Inventory panel: row menu actions, worn word, line icons tested; tabs, search field and worn word present"
GUARDS = "The Inventory panel losing its tabs, search field or worn word; a wrong row-menu action, icon or worn word in the pure helpers."

HEADER = "indra/newview/llnewuiinventoryview.h"
TEST = "scripts/check/test_newui_inventory.cpp"
DOCS = "indra/newview/llnewuiwindowdocs.h"


def _read(ctx, rel):
    try:
        with open(ctx.path(rel), encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def source_rules(ctx):
    bad = []
    docs = _read(ctx, DOCS)
    a = docs.find("kInventoryRml = R\"rml(")
    b = docs.find(")rml\";", a)
    rml = docs[a:b] if a >= 0 and b > a else ""
    if not rml:
        return ["FACE: kInventoryRml not found"]
    for need in ('class="tabs"', 'id="filter"', 'placeholder="Search inventory"', 'class="worn"'):
        if need not in rml:
            bad.append("FACE: the Inventory panel lacks %s" % need)
    fw = re.sub(r"//[^\n]*|/\*.*?\*/", "", _read(ctx, "indra/newview/llnewuiwindow.cpp"), flags=re.S)
    at = fw.find("s->restored = true;")
    restore = fw[at:fw.find("setActive(s, nullptr);", at)] if at >= 0 else ""
    if not re.search(r"if \(k && k->restore && [^;{]*routes\(kind\b", restore):
        bad.append("LOGIN: the login restore opens routed kinds only (routes(kind)): no native Inventory at login while it is unrouted")
    return bad


def run(ctx, result):
    if not os.path.exists(ctx.path(HEADER)):
        result.fail("%s is missing" % HEADER)
        return
    cxx = os.environ.get("CXX") or shutil.which("c++") or shutil.which("clang++")
    tested = False
    if not cxx:
        result.warn("no C++ compiler: inventory tests not run")
    else:
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "test_newui_inventory")
            c = subprocess.run([cxx, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-I" + ctx.path("indra/newview"),
                                ctx.path(TEST), "-o", exe], capture_output=True, text=True)
            if c.returncode:
                result.fail("compile failed:\n" + c.stdout + c.stderr)
                return
            r = subprocess.run([exe], capture_output=True, text=True)
            if r.returncode:
                result.fail(r.stdout + r.stderr)
                return
            tested = True
    bad = source_rules(ctx)
    for x in bad:
        result.fail(x)
    if not bad:
        result.summary = ("menu / icon tests pass; " if tested else "") + "tabs, search field and worn word present"
