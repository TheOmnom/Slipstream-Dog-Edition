"""Native Preferences retains the frozen design inventory and every current source addition."""
import os
import re
import subprocess
import tempfile

NAME = 'newui-prefs'
STAGE = 'source'
DESCRIPTION = 'Preferences catalog, universal navigation, scopes and CPU behavior'
GUARDS = 'Missing Preferences placements, silently lost additions, incorrect scope filters or search boundaries.'


def run(ctx, result):
    controller = open(ctx.path('indra/newview/llnewuiprefs.cpp')).read()
    adapter = open(ctx.path('indra/newview/llnewuiprefsadapter.cpp')).read()
    routing = open(ctx.path('indra/newview/llnewuisettingsroutes.h')).read()
    # LLControlGroup::getControl returns LLControlVariablePtr, unlike the raw
    # LLUICtrl::getControlVariable. auto* cannot deduce through LLPointer conversion.
    for filename, source in [('llnewuiprefs.cpp', controller), ('llnewuiprefsadapter.cpp', adapter)]:
        if re.search(r'\bauto\s*\*\s+\w+\s*=\s*[^;{}]*?(?:\.|->)\s*getControl\s*\(', source, re.S):
            result.fail(filename + ': auto* used with LLPointer-returning getControl')
    for callback in ('toggle', 'edit', 'action', 'reset', 'prepare', 'binding', 'invert', 'area', 'tab', 'result', 'expand', 'featureToggle', 'graphicsPreset', 'liveCosts', 'stop', 'zeroToggle'):
        if 'BindEventCallback("' + callback + '"' not in controller:
            result.fail('Native Preferences callback missing: ' + callback)
    # A select built by sync()'s markup fires a change for its FIRST option while it is parsed: Upscaling's
    # "Off (native)" turned upscaling off whenever the Graphics rows were rebuilt (owner report 2026-11-29).
    # Every select callback ignores changes while sync() builds markup.
    if 'building(mBuildingMarkup)' not in controller or controller.count('if (mBuildingMarkup) return;') < 4:
        result.fail('Select callbacks (edit, graphicsPreset, controllerInput, debugScopeChanged) must ignore changes while sync() rebuilds markup (mBuildingMarkup)')
    # The search results page (llnewuiprefssearch.h): its own page, the page's row builders, Esc,
    # debounce, the field bound to the window's own query (owner report 2026-11-28).
    for contract in ('m.Bind("search", &mSearch)', 'BindEventCallback("searchMore"', 'slprefs::searchBody(', 'slprefs::resultRows(',
                     'slprefs::kSearchDebounce', 'KEY_ESCAPE', 'leaveResultsByKey()', 'mRestoreScroll', '"setting:"', '"page:"'):
        if contract not in controller:
            result.fail('Settings search results page not wired: ' + contract)
    search = open(ctx.path('indra/newview/llnewuiprefssearch.h')).read()
    if 'slprefs::row(' not in search or 'ownedActions(' not in search:
        result.fail('Search results must draw each setting with the page builders (slprefs::row / ownedActions), not copies')
    docs = open(ctx.path('indra/newview/llnewuiwindowdocs.h')).read()
    prefs_doc = docs[docs.index('kPrefsRml'):docs.index('kMetricMonitorRml')]
    # #703 Apply is greyed while nothing waits to be applied: its disabled attribute follows the pending
    # count (edits since the last Apply, not the Changed count of differences from defaults), and a
    # plain <button> has no :disabled, so the style reads the attribute.
    if 'id="prefsApply"' not in prefs_doc or 'data-attrif-disabled="pending == 0"' not in prefs_doc.split('id="prefsApply"', 1)[1].split('>', 1)[0]:
        result.fail('Settings Apply must be disabled while nothing is pending (data-attrif-disabled="pending == 0")')
    if '.tb[disabled]' not in prefs_doc:
        result.fail('Settings: Apply greys by its disabled attribute (.tb[disabled]); a <button> never matches :disabled')
    # #703 a select is as wide as its value, its open list as its longest option (llnewuiselect.h), in every session
    host = open(ctx.path('indra/newview/llrmluihost.cpp')).read()
    if 'slnewui::registerFittedSelect()' not in host:
        result.fail('llrmluihost.cpp must register the kit select (slnewui::registerFittedSelect): lists cut their options off')
    if 'changedCount' in prefs_doc.split('id="prefsApply"', 1)[1].split('>', 1)[0]:
        result.fail('Settings Apply must follow pending edits, not the Changed count')
    if 'data-value="search"' not in prefs_doc or 'prefsMatches' in prefs_doc or 'prefsMatches' in controller:
        result.fail('Settings search field must bind "search"; the old match strip (prefsMatches) is retired')
    if re.search(r'searchChanged\s*&&[^;]*jump\(', controller):
        result.fail('Typing must not jump the page to the first match (the old search moved area/tab per keystroke)')
    for alias in ('preferences', 'prefs_graphics_advanced', 'prefs_view_advanced', 'prefs_proxy'):
        if 'name == "' + alias + '"' not in routing:
            result.fail('Preferences entry point bypasses the native route: ' + alias)
    if re.search(r'gSaved(?:PerAccount)?Settings\s*\.\s*(?:set|reset|declare)', adapter):
        result.fail('Preferences adapter writes a settings group directly instead of the original control/callback')
    for contract in ('commitCandidate', 'mPrevalidator.validate', 'mValidateSignal', 'onBtnOK', 'onBtnCancel', 'onGridSelect(list, false)', 'mMouseDownSignal', 'prearrangeList'):
        if contract not in adapter:
            result.fail('Original Preferences behavior no longer connected: ' + contract)
    catalog = subprocess.run(['nice', '-n', '19', 'python3', ctx.path('scripts/ui/prefs_catalog.py'), '--check'],
                             text=True, capture_output=True)
    if catalog.returncode:
        result.fail(catalog.stdout + catalog.stderr)
        return
    # r4: every visible Settings row has its tip card text, short enough for the card (settings_tips.py
    # lists any justified exception in EXEMPT).
    tips = subprocess.run(['python3', ctx.path('scripts/ui/settings_tips.py'), '--check'], text=True, capture_output=True)
    if tips.returncode:
        result.fail(tips.stdout + tips.stderr)
    # Small, serial, dependency-free CPU fixture; never a viewer object or configured build.
    scratch = os.path.expanduser('~/.cache/slipstream-build-tmp')
    os.makedirs(scratch, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='prefs-check-', dir=scratch) as directory:
        executable = os.path.join(directory, 'prefs-model')
        command = ['nice', '-n', '19', os.environ.get('CXX', 'c++'), '-std=c++17', '-O0',
                   '-I' + ctx.path('indra/newview'), ctx.path('scripts/check/test_newui_prefs.cpp'), '-o', executable]
        build = subprocess.run(command, text=True, capture_output=True)
        if build.returncode:
            result.fail(build.stdout + build.stderr)
            return
        fixture = subprocess.run(['nice', '-n', '19', executable], text=True, capture_output=True)
        if fixture.returncode:
            result.fail(fixture.stdout + fixture.stderr)
            return
        searcher = os.path.join(directory, 'prefs-search')
        build = subprocess.run(['nice', '-n', '19', os.environ.get('CXX', 'c++'), '-std=c++17', '-O0', '-Wall', '-Wextra',
                                '-I' + ctx.path('indra/newview'), ctx.path('scripts/check/test_newui_prefs_search.cpp'), '-o', searcher],
                               text=True, capture_output=True)
        if build.returncode:
            result.fail(build.stdout + build.stderr)
            return
        searched = subprocess.run(['nice', '-n', '19', searcher], text=True, capture_output=True)
        if searched.returncode:
            result.fail(searched.stdout + searched.stderr)
            return
    result.summary = catalog.stdout.strip() + '; ' + fixture.stdout.strip() + '; ' + searched.stdout.strip()
