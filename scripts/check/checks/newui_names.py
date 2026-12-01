"""Native resident presentation has one display-name policy, not per-surface classic preferences."""
import re
import xml.etree.ElementTree as ET
from pathlib import Path
NAME = "newui-names"
STAGE = "source"
DESCRIPTION = "native UI formats resident names only through its shared display-name helper"
GUARDS = "Username-only chat headers, radar overrides and divergent native resident name formats."
def run(ctx, result):
    root=Path(ctx.path("."))
    bad=[]
    for path in (root/"indra/newview").glob("llnewui*.*"):
        if path.name=="llnewuiavatarnames.h": continue
        code=re.sub(r"//[^\n]*|/\*.*?\*/", "",path.read_text(),flags=re.S)
        if re.search(r"\.(?:getUserName|getAccountName|getDisplayName|getCompleteName|getLegacyName)\s*\(|\.mUsername\b",code):
            bad.append(path.name+": direct resident-name formatting; use newuiAvatarName/Search/SortName")
    chat=(root/"indra/newview/llnewuichat.cpp").read_text()
    people=(root/"indra/newview/llnewuipeople.cpp").read_text()
    if 'e.name = it->second["name"]' in people: bad.append("Nearby must not override display names with radar's classic labels")
    for file in ("llnewuichat.cpp","llnewuichatcards.cpp","llnewuipeople.cpp"):
        if "newuiAvatarName(" not in (root/"indra/newview"/file).read_text(): bad.append(file+": shared formatter not wired")
    if "UINewShowUsernames" not in chat or "newuiAvatarNameRevision" not in chat: bad.append("live name option/arrival refresh not wired")
    settings=ET.parse(root/"indra/newview/app_settings/settings.xml").getroot().find("map")
    children=list(settings)
    setting=None
    for i,node in enumerate(children[:-1]):
        if node.tag=="key" and node.text=="UINewShowUsernames": setting=children[i+1]
    values={} if setting is None else {list(setting)[i].text:list(setting)[i+1].text for i in range(0,len(setting)-1,2)}
    if values.get("Persist")!="1" or values.get("Value")!="0": bad.append("native username appendix must persist and default off")
    if "UINewShowUsernames" not in (root/"indra/newview/llnewuimenus.cpp").read_text(): bad.append("native settings menu needs the shared option")
    for message in bad: result.fail(message)
    if not bad: result.summary="shared display-name policy, live updates and no radar username override"
