// Native Preferences row markup. Shared with the small CPU/visual fixtures.
#pragma once
#include "llnewuiprefsmodel.h"
#include "llnewuiprefslayoutdata.h"
#include "llnewuiprefscontrols.h"
#include <sstream>
#include <iomanip>
#include <cmath>
namespace slprefs
{
inline std::string button(const std::string& label, const std::string& callback, bool enabled = true, const std::string& classes = "")
{
    return "<button class=\"btn " + classes + "\"" + (enabled ? "" : " disabled=\"disabled\"") +
           " data-event-click=\"" + escape(callback) + "\"><span>" + escape(label) + "</span></button>";
}
// A setting's switch: the kit's .toggle (a 30 x 16 pill and its knob), not the words On / Off on a
// button. It stays a <button class="pref-toggle"> so focus, Enter and the click path are unchanged.
inline std::string toggleSwitch(bool on, const std::string& callback, bool enabled = true)
{
    return std::string("<button class=\"btn pref-toggle toggle") + (on ? " on" : "") + "\" role=\"switch\" aria-checked=\"" + (on ? "true" : "false") +
           "\" title=\"" + (on ? "On" : "Off") + "\"" + (enabled ? "" : " disabled=\"disabled\"") + " data-event-click=\"" + escape(callback) +
           "\"><span class=\"knob\"></span></button>";
}
inline std::string debugScopePicker()
{
    return "<select class=\"field pref-choice\" data-value=\"debugScope\" data-event-change=\"debugScopeChanged()\"><option value=\"all\">All debug settings</option><option value=\"base\">Global debug settings</option><option value=\"account\">Account debug settings</option><option value=\"skin\">Skin debug settings</option></select>";
}
// A row's second line says, in words, what is special about it (decision 8: "A row kept for this account
// only says so on its second line"); the memory hold-back first, in the warning colour.
inline std::string accountIcon(const Placement& p)
{
    return std::string_view(p.scope)=="account"?"<span class=\"sloc\" title=\"Saved for this account, not for every account on this computer\">This account only</span>":"";
}
// A row's label: the live control's when it has one, else the catalog's. A classic grid's checkbox
// has a blank label (" ") -- its name is in the grid's headings -- and must never blank the row.
inline std::string rowLabel(const Placement& p, const State& state)
{
    if (std::string_view(p.binding) == "RenderQualityPerformance") return "Quality and speed";
    return state.label.find_first_not_of(" \t\r\n") == std::string::npos ? std::string(p.label) : state.label;
}
// The tip card a row shows on a rest (r4, the kit's .tipcard as camera mode's): the row's name, what it
// does, a low-to-high scale, a muted cost line. Settings' own text (tipOwn) before the classic control's
// live tooltip, which the classic panel keeps; an empty title is no card.
struct TipCard { std::string title, what, low, high, cost; };
inline TipCard tipCard(const Placement& p, const State& state, const std::string& title)
{
    TipCard card;
    card.what = p.tipOwn || state.tooltip.empty() ? std::string(p.tooltip) : state.tooltip;
    if (card.what.find_first_not_of(" \t\r\n") == std::string::npos) return TipCard();
    card.title = title.empty() ? rowLabel(p, state) : title;
    card.low = p.tipLow; card.high = p.tipHigh; card.cost = p.tipCost;
    return card;
}
// The row a hovered element's id names: "pref-12" (a row, a switch-led feature's head) and
// "feature-head-7" (a list-led feature's head) -> its placement; anything else -1.
inline int tipRow(std::string_view id)
{
    for (std::string_view prefix : {std::string_view("pref-"), std::string_view("feature-head-")})
        if (id.size() > prefix.size() && id.compare(0, prefix.size(), prefix) == 0)
        {
            int index = 0;
            for (char c : id.substr(prefix.size()))
            {
                if (c < '0' || c > '9' || index > 1000000) return -1;
                index = index * 10 + (c - '0');
            }
            return index;
        }
    return -1;
}
// Where the tip card stands, in dp in its offset parent's box: under the row (4 dp gap), or over it
// when the box ends first (else on the roomier side), its left edge with the row's label, inside the
// box by 8 dp; never over the row, so never over the control pointed at.
struct TipPlace { float left = 0.f, top = 0.f, width = 0.f; };
inline TipPlace tipPlace(float rowLeft, float rowTop, float rowWidth, float rowHeight, float boxWidth, float boxHeight, float cardHeight, float maxWidth = 300.f)
{
    TipPlace t;
    t.width = std::max(160.f, std::min(maxWidth, boxWidth - 16.f));
    const float right = std::min(rowLeft + rowWidth, boxWidth);
    t.left = std::clamp(rowLeft + 12.f, 8.f, std::max(8.f, right - t.width - 8.f));
    const float below = rowTop + rowHeight + 4.f, above = rowTop - 4.f - cardHeight;
    const bool belowFits = below + cardHeight <= boxHeight - 8.f, aboveFits = above >= 8.f;
    t.top = belowFits || (!aboveFits && boxHeight - below >= rowTop) ? below : above;
    return t;
}
// "Spell checking..." -> "Spell checking": an action row's name, before its button.
inline std::string bareLabel(std::string label)
{
    while (!label.empty() && (label.back() == '.' || label.back() == ' ')) label.pop_back();
    if (label.size() >= 3 && label.compare(label.size() - 3, 3, "\xe2\x80\xa6") == 0) label.resize(label.size() - 3);
    return label;
}
// An action's button says what it does, with an ellipsis when it opens a window or asks first (rule
// 8.4): "Spell checking..." -> "Spell checking…". A label too long for a button (one made from a
// classic tooltip) keeps its verb.
inline std::string actionText(const std::string& label)
{
    const std::string bare = bareLabel(label);
    const bool more = bare.size() != label.size() && label.find("..") != std::string::npos;
    const bool ellipsis = more || (label.size() >= 3 && label.compare(label.size() - 3, 3, "\xe2\x80\xa6") == 0);
    std::string text = bare;
    if (bare.size() > 28)
    {
        const std::string verb = bare.substr(0, bare.find(' '));
        static const char* verbs[] = {"Reset", "Clear", "Delete", "Remove", "Import", "Export", "Add", "Apply", "Choose", "Browse", "Check", "Test", "Block", "Unblock", "Open", "Restore"};
        text = "Change";
        for (const char* v : verbs) if (verb == v) text = verb;
        return text + (ellipsis || text == "Change" ? "\xe2\x80\xa6" : "");
    }
    return text + (ellipsis ? "\xe2\x80\xa6" : "");
}
// An action row's name, before its button ("Translation" | "Translation…"); the clear card's row
// names what its two buttons clear (board 10: "Saved conversations | Delete transcripts… | Clear log…").
inline std::string actionName(const Placement& p, const State& state)
{
    if (std::string_view(p.name) == "delete_transcripts") return "Saved conversations";
    return bareLabel(rowLabel(p, state));
}
// An action that destroys something the person made or kept (rules 6.5, 8.4): its label is in the
// bad colour. The classic action itself asks first where it destroys.
inline bool destructive(const Placement& p)
{
    static const char* names[] = {"clear_log", "delete_transcripts", "clear_cache", "reset_all", "restore_defaults", "reset_group", "Defaults", "defaults_btn",
                                  "remove_skin", "preset_delete", "PrefDeleteButton", "restore_actions_defaults", "ping_unblock_btn",
                                  "clear_autoresponse_item", "clear_new_prim_item", "clear_default_script_item"};
    if (*p.binding || std::string_view(p.kind) != "button") return false;
    for (const char* name : names) if (std::string_view(p.name) == name) return true;
    return false;
}
// A choice of two to four short words is a segmented control; a longer one a dropdown (decision 8;
// the rule is llnewuiprefscontrols.h's controlKind).
inline bool segmented(const Placement& p, const State& state)
{
    return listKind(p) && controlKind(p, presentChoices(p, state), state.choiceCount) == ControlKind::Segmented;
}
// A numeric value in its unit (settings_layout.py UNITS): "512 m", "75%", "1.25×", "No limit".
inline std::string unitCaption(const Placement& p,const State& state,double value)
{
    const std::string id=presentationId(p);
    for(const auto& unit:kUnits)
    {
        if(id!=unit.setting)continue;
        const std::string_view format=unit.format;std::string suffix=unit.suffix;
        const double step=state.increment>0?state.increment:1;
        const int decimals=step>=1?0:std::fabs(step*10-std::round(step*10))<1e-6?1:2;   // as many as the step needs
        const auto fixed=[](double v,int places){std::ostringstream out;out<<std::fixed<<std::setprecision(places)<<v;return out.str();};
        if(format=="pct")return fixed(value*100.,0)+"%";
        if(format=="x")return fixed(value,std::max(decimals,1))+"×";
        if(format=="deg")return fixed(value*180./3.14159265358979323846,0)+"°";
        // Seconds in the largest whole unit: "30 s", "5 min", "2 h"; 0 is "Off".
        if(format=="dur")
        {
            const long s=std::lround(value);
            if(s==0)return "Off";
            if(s%3600==0)return std::to_string(s/3600)+" h";
            if(s%60==0)return std::to_string(s/60)+" min";
            return std::to_string(s)+" s";
        }
        // A sideways offset kept signed (negative is right): "0.50 m left", "0.50 m right", "Centre".
        if(format=="side")
        {
            if(std::fabs(value)<1e-6)return "Centre";
            return fixed(std::fabs(value),std::max(decimals,1))+(value<0?" m right":" m left");
        }
        if(format=="zero")
        {
            const auto bar=suffix.find('|');
            if(std::lround(value)==0)return bar==std::string::npos?"Off":suffix.substr(bar+1);
            return fixed(value,decimals)+suffix.substr(0,bar);
        }
        if(format=="max")return state.maximum>state.minimum&&value>=state.maximum-1e-6?"No limit":fixed(value,decimals)+suffix;
        if(format=="arc")
        {
            // LLAvatarComplexityControls: index 1..100 on a log scale from 20,000 to 350,000; 101 = off.
            if(value>=101-1e-6)return "No limit";
            const double arc=std::exp(std::log(20000.)+(value-1.)*(std::log(350000.)-std::log(20000.))/99.);
            const long rounded=std::lround(arc/1000.)*1000;std::string digits=std::to_string(rounded);
            for(int at=int(digits.size())-3;at>0;at-=3)digits.insert(size_t(at),",");
            return digits;
        }
        return fixed(value,decimals)+suffix;
    }
    // No unit: the value with as many decimals as its step needs ("0.4", not "0.40000000596").
    try
    {
        size_t used=0;const double parsed=std::stod(state.value,&used);(void)parsed;
        if(used==state.value.size()&&state.value.find_first_of(".eE")!=std::string::npos)
        {
            const double step=state.increment>0?state.increment:0.01;
            const int decimals=step>=1?0:step>=0.1?1:step>=0.01?2:3;
            std::ostringstream out;out<<std::fixed<<std::setprecision(decimals)<<value;return out.str();
        }
    }
    catch(...){}
    return state.value;
}
inline std::string numericCaption(const Placement& p,const State& state)
{
    double value=0;try{value=std::stod(state.value);}catch(...){}
    std::string caption=unitCaption(p,state,value);
    if(listKind(p))
    {
        // The selected choice in the words the row shows it (llnewuiprefscontrols.h); "Off" when it is a
        // feature's level row with the feature off (its Off is the head's switch).
        const auto shown=presentChoices(p,state);
        bool any=false;
        for(size_t i=0;i<shown.size();++i)if(shown[i].selected){value=double(i);caption=shown[i].label;any=true;break;}
        if(!any&&!shown.empty())caption="Off";
    }
    if(std::string_view(p.binding)=="RenderQualityPerformance")
    {
        const char* names[]={"Low","Low–Medium","Medium","Medium–High","High","High–Ultra","Ultra"};
        caption=names[std::clamp(int(std::round(value)),0,6)]+std::string(" (")+std::to_string(int(std::round(value)))+")";
    }
    return caption;
}
// What the reset arrow puts back (board 10: "Reset to Medium"): the default's choice, its value in
// its unit, On or Off; "the default" when that cannot be said.
inline std::string defaultCaption(const Placement& p, const State& state)
{
    const std::string_view kind(p.kind);
    if (state.defaultValue.empty()) return "the default";
    if (kind == "check_box" || (kind == "button" && *p.binding)) return state.defaultValue == "true" || state.defaultValue == "1" ? "On" : "Off";
    for (const auto& c : state.choices) if (!c.value.empty() && fold(c.value) == fold(state.defaultValue)) return shownChoice(p, c.label);
    if (kind == "slider" || kind == "slider_bar" || kind == "spinner")
    {
        try { return unitCaption(p, state, std::stod(state.defaultValue)); } catch (...) {}
    }
    if (std::string_view(p.binding).compare(0, 5, "UISnd") == 0) return "the default sound";
    return "the default";
}
// The changed mark (decision 8, rule 6.1): a dot before the label; with the pointer or focus on the
// row it is the reset arrow, whose tooltip names the default.
inline std::string resetMark(size_t index, const Placement& p, const State& state, bool enabled = true)
{
    if (!state.resettable || !state.modified) return "";
    return "<span class=\"chg\"></span><button class=\"btn rst\" title=\"Reset to " + escape(defaultCaption(p, state)) + "\" data-event-click=\"reset(" +
           std::to_string(index) + ")\"" + (enabled ? "" : " disabled=\"disabled\"") + "><span>\xe2\x86\xba</span></button>";
}
// A row's second line: what is special about it, in words (a hold-back first, in the warning colour).
inline std::string rowNotes(const Placement& p, const State& state)
{
    std::vector<std::string> notes;
    if (!state.held.empty()) notes.push_back("<span class=\"held-mark\">" + escape(state.held) + "</span>");
    if (std::string_view(p.scope) == "account") notes.push_back("This account only");
    if (p.password) notes.push_back("Kept securely");
    const std::string restart = state.restart.empty() ? p.restart : state.restart;
    if (state.pendingRestart) notes.push_back("Takes effect after a restart");
    else if (!restart.empty()) notes.push_back(escape(restart));
    if (!state.available) notes.push_back("Not on this computer");
    else if (state.readOnly) notes.push_back("Read only");
    else if (!state.enabled) notes.push_back(state.disabledWhy.empty() ? std::string("Not available with the settings above") : escape(state.disabledWhy));
    std::string out;
    for (size_t n = 0; n < notes.size(); ++n) out += (n ? " \xc2\xb7 " : "") + notes[n];
    return out;
}
// A colour setting's value as its swatch draws it ("#e2a6ff"); anything else draws no colour.
inline std::string swatchColour(const std::string& value)
{
    if (value.size() == 7 && value[0] == '#' && value.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos) return value;
    return "";
}
// One row (decision 8): one line, the name on the left and the control on the right; every control
// ends on one right edge. `actions` are the row's own buttons (an action the setting owns).
// `labelMarkup` replaces the escaped label (a search result's highlighted words), `place` adds the
// row's place as its second line (a search result, board 10c).
inline std::string row(size_t index, const Placement& p, const State& state, bool highlight, const std::string& actions = "",
                       const std::string& labelMarkup = "", const std::string& place = "", const std::string& extraClasses = "")
{
    const std::string id = std::to_string(index);
    const std::string_view kind(p.kind);
    if (state.available && !state.visible && (kind == "text" || std::string_view(p.owner) == "settings_debug"))
        return "<div id=\"pref-" + id + "\" style=\"display: none;\"></div>";
    // An output text its window left empty (the report's status line before a send) is no line: the
    // catalog label it fell back to ("Status text") names the control, it is nothing to read.
    if (state.available && state.value.empty() && kind == "text")
        return "<div id=\"pref-" + id + "\" style=\"display: none;\"></div>";
    if (kind == "text")
        return "<div id=\"pref-" + id + "\" class=\"snote\">" + escape(state.value.empty() ? p.label : state.value) + "</div>";
    const bool usable = state.enabled && state.available;
    const std::string disabled = usable ? "" : " disabled=\"disabled\"";
    // The control by the rule (llnewuiprefscontrols.h): a list's choices as they stand, relabelled and ordered.
    const std::vector<Choice> shown = presentChoices(p, state);
    const ControlKind controlKindHere = controlKind(p, shown, state.choiceCount);
    const bool numeric = controlKindHere == ControlKind::Slider;
    const bool stepper = controlKindHere == ControlKind::Stepper;
    const bool wide = kind == "text_editor" || kind.find("drop_target") != std::string_view::npos ||
                      kind == "scroll_list" || kind == "name_list";
    const bool action = kind == "button" && !*p.binding;
    std::string label = labelMarkup.empty() ? escape(action ? actionName(p, state) : rowLabel(p, state)) : labelMarkup;
    std::string notes = place.empty() ? rowNotes(p, state) : escape(place);
    if (!place.empty() && !rowNotes(p, state).empty() && !state.held.empty()) notes = rowNotes(p, state);
    std::string result = "<div id=\"pref-" + id + "\" class=\"srow" + std::string(notes.empty() ? "" : " two") + (wide ? " wide" : "") +
                         (highlight ? " match" : "") + (state.held.empty() ? "" : " held") + (usable ? "" : " off") +
                         (extraClasses.empty() ? "" : " " + extraClasses) + "\">";   // its tip: the card (tipCard), not a title
    result += resetMark(index, p, state, usable);
    result += "<div class=\"slab\"><span class=\"sname\">" + label + "</span>";
    if (!notes.empty()) result += "<span class=\"sloc" + std::string(state.held.empty() ? "" : " warn") + "\">" + notes + "</span>";
    result += "</div>";
    if (!state.cost.empty()) result += "<span id=\"cost-" + id + "\" class=\"pref-cost cost-" + escape(state.costColor) + "\" title=\"" + escape(state.costTooltip) + "\">" + escape(state.cost) + "</span>";
    std::string control;
    if (action)
    {
        // A key to press (Combat's ping keys): the button records the next key.
        const std::string_view name(p.name);
        const bool key = name.size() > 4 && name.compare(name.size() - 4, 4, "_key") == 0;
        control = button(key ? std::string("Set key\xe2\x80\xa6") : actionText(rowLabel(p, state)), "action(" + id + ")", usable, std::string("tb") + (destructive(p) ? " bad" : ""));
    }
    else if (kind == "panel")   // a classic section bound to a setting: its name only, its rows below
        control = "";
    else if (const auto* two = switchChoice(p))
    {
        // Two states that are not on and off: each part is one state; the other part's click flips it.
        control = "<div class=\"segmented sseg\">";
        for (int part = 0; part < 2; ++part)
        {
            const bool on = (part == 1) == state.checked;
            control += "<button class=\"btn seg" + std::string(on ? " on" : "") + "\"" + (usable ? "" : " disabled=\"disabled\"") +
                       (on ? std::string() : " data-event-click=\"toggle(" + id + ")\"") + "><span>" + escape(part ? two->on : two->off) + "</span></button>";
        }
        control += "</div>";
    }
    else if (kind == "check_box")
        control = toggleSwitch(state.checked, "toggle(" + id + ")", usable);
    else if (kind == "button")   // a button bound to a setting is a switch (Mute)
        control = toggleSwitch(state.checked, "action(" + id + ")", usable);
    else if (kind == "color_swatch")
    {
        const std::string colour = swatchColour(state.value);
        control = "<button class=\"btn swatchbtn\" title=\"Choose a colour\" data-event-click=\"action(" + id + ")\"" + disabled + "><span class=\"swatch\"" +
                  (colour.empty() ? std::string() : " style=\"background-color: " + colour + ";\"") + "></span></button>";
    }
    else if (zeroOff(p))
    {
        // 0 is "No limit" / "Never": a switch, and the slider (from one step up) only while it is on.
        double value = 0; try { value = std::stod(state.value); } catch (...) {}
        const bool on = std::lround(value) != 0;
        const double step = state.increment > 0 ? state.increment : 1;
        if (on)
        {
            std::ostringstream bounds; bounds << " min=\"" << std::max(double(state.minimum), step) << "\" max=\"" << state.maximum << "\" step=\"" << step << "\" value=\"" << value << "\"";
            control = "<span class=\"pref-number\" id=\"number-" + id + "\">" + escape(numericCaption(p, state)) + "</span><input type=\"range\" class=\"range pref-slider\" id=\"value-" + id + "\"" +
                      bounds.str() + disabled + " data-event-change=\"edit(" + id + ", ev.value)\"/>";
        }
        control += toggleSwitch(on, "zeroToggle(" + id + ")", usable);
    }
    else if (numeric)
    {
        double low = state.minimum, high = state.maximum, step = state.increment, value = 0;
        try { value = std::stod(state.value); } catch (...) {}
        std::string callback = "edit(" + id + ", ev.value)";
        if (listKind(p) && !shown.empty())
        {
            // A list on a slider: one stop per choice as it stands; the stop gives the original control
            // its own index back (the tokens), whatever order the stops stand in.
            low = 0; high = double(shown.size() - 1); step = 1; value = 0;
            std::string tokens;
            for (size_t i = 0; i < shown.size(); ++i) { if (shown[i].selected) value = double(i); tokens += (i ? "," : "") + std::to_string(shown[i].token); }
            callback = "stop(" + id + ", ev.value, '" + tokens + "')";
        }
        std::ostringstream bounds; bounds << " min=\"" << low << "\" max=\"" << high << "\" step=\"" << (step > 0 ? step : 1) << "\" value=\"" << value << "\"";
        control = "<span class=\"pref-number\" id=\"number-" + id + "\">" + escape(numericCaption(p, state)) + "</span><input type=\"range\" class=\"range pref-slider\" id=\"value-" + id + "\"" +
                  bounds.str() + disabled + " data-event-change=\"" + callback + "\"/>";
    }
    else if (stepper)
    {
        double value = 0; try { value = std::stod(state.value); } catch (...) {}
        control = "<div class=\"stepper\">" + button("\xe2\x88\x92", "step(" + id + ", -1)", usable && value > state.minimum, "stepbtn") + "<span class=\"stepval\" id=\"number-" + id + "\">" +
                  escape(unitCaption(p, state, value)) + "</span>" + button("+", "step(" + id + ", 1)", usable && value < state.maximum, "stepbtn") + "</div>";
    }
    else if (controlKindHere == ControlKind::Segmented)
    {
        control = "<div class=\"segmented sseg\">";
        for (size_t i = 0; i < shown.size(); ++i)
        {
            const auto& choice = shown[i];
            control += "<button class=\"btn seg" + std::string(choice.selected ? " on" : "") + "\"" + (usable && choice.enabled ? "" : " disabled=\"disabled\"") +
                       " data-event-click=\"choose(" + id + ", " + std::to_string(choice.token < 0 ? int(i) : choice.token) + ")\"><span>" + escape(choice.label) + "</span></button>";
        }
        control += "</div>";
    }
    else if (kind == "combo_box" || kind == "radio_group" || kind == "scroll_list" || kind == "name_list")
    {
        control = "<select class=\"field pref-choice\"" + disabled + " data-event-change=\"edit(" + id + ", ev.value)\">";
        if (shown.empty()) control += "<option value=\"-1\">No choices available</option>";
        // A feature's level row while the feature is off (its Off is the head's switch): the list says Off.
        else if (std::none_of(shown.begin(), shown.end(), [](const Choice& c) { return c.selected; }) && extraClasses.find("level") != std::string::npos)
            control += "<option value=\"-1\" selected=\"selected\" disabled=\"disabled\">Off</option>";
        for (size_t i = 0; i < shown.size(); ++i)
        {
            const auto& choice = shown[i];
            control += "<option value=\"" + std::to_string(choice.token < 0 ? int(i) : choice.token) + "\"" + (choice.selected ? " selected=\"selected\"" : "") +
                       (choice.enabled ? "" : " disabled=\"disabled\"") + ">" + escape(choice.label) + "</option>";
        }
        control += "</select>";
        if (state.choiceCount > state.choices.size())
        {
            control += button("Earlier", "listPage(" + id + ", -1)", state.choiceFirst > 0, "tb");
            control += button("Later", "listPage(" + id + ", 1)", state.choiceFirst + state.choices.size() < state.choiceCount, "tb");
        }
        if (kind == "name_list")
        {
            if (std::string_view(p.name) == "nearby_list")
                for (const auto* verb : {"Always", "Never", "Default"}) control += button(verb, "avatarAction(" + id + ", '" + fold(verb) + "')", usable, "tb");
            else control += button("Detach", "avatarAction(" + id + ", 'detach')", usable, "tb");
        }
        if (state.refreshable) control += button("Refresh", "prepare(" + id + ")", usable, "tb");
        if (std::string_view(p.name) == "action_mappings_axes") control += button("Invert", "invert(" + id + ")", usable, "tb");
        // Binding columns use the existing table callback, including conflict dialogs.
        if (std::string_view(p.name) == "controls_list" || std::string_view(p.name) == "action_mappings_axes" || std::string_view(p.name) == "action_mappings_buttons")
            for (int column = 1; column <= (std::string_view(p.name) == "controls_list" ? 3 : 2); ++column)
                control += button("Binding " + std::to_string(column), "binding(" + id + ", " + std::to_string(column) + ")", usable, "tb");
    }
    else if (kind == "stat_bar" || kind == "stat_view")
        control = button("Explore signal", "metricPlacement(" + id + ")", true, "tb");
    else if (kind == "icon")
        control = button("Open", "action(" + id + ")", usable, "tb");
    else if (kind == "texture_picker")
        control = button("Choose texture\xe2\x80\xa6", "action(" + id + ")", usable, "tb");
    else if (kind == "sl_inventory_item_drop_target" || kind == "fs_copytrans_inventory_drop_target")
        control = "<div class=\"pref-drop field\"><span>" + escape(state.value.empty() ? "Drop an item from your inventory here" : state.value) + "</span></div>";
    else if (kind == "text_editor" && state.readOnly)
        control = "<div class=\"field pref-text\">" + escape(state.value) + "</div>";
    else if (kind == "text_editor")
        control = "<textarea class=\"field pref-text\" id=\"value-" + id + "\"" + disabled + " value=\"" + escape(state.value) + "\" data-event-change=\"edit(" + id + ", ev.value)\"></textarea>";
    else
    {
        // A field takes precise values and keyboard editing through the original control's validation.
        control = "<div class=\"field pref-value\"><input class=\"bare\" type=\"" + std::string(p.password ? "password" : "text") + "\" id=\"value-" + id +
                  "\" value=\"" + escape(p.password ? "" : state.value) + "\"" + disabled + " data-event-change=\"edit(" + id + ", ev.value)\"/></div>";
    }
    // An action the setting owns stands before its control, so the switches of a card stay in one column
    // (a wide row's field and an action row's own button come first, the actions it owns after them).
    result += "<div class=\"sctl\">" + (wide || action ? control + actions : actions + control) + "</div>";
    return result + "</div>";
}
inline std::string body(const Placement* placements, const std::vector<State>& states, const Filter& filter,
                        size_t pageStart, size_t pageSize, int highlighted = -1)
{
    auto selected = select(placements, states, filter);
    std::string result, group, area;
    size_t end = std::min(selected.size(), pageStart + pageSize);
    for (size_t position = pageStart; position < end; ++position)
    {
        const size_t i = selected[position]; const auto& p = placements[i];
        if (isChrome(p)) continue; // represented by this document's search and transaction footer
        if (group != p.group || area != p.area)
        {
            group = p.group; area = p.area;
            result += "<h2 class=\"pref-group" + std::string(int(i) == highlighted || !filter.query.empty() ? " match" : "") + "\" id=\"group-" + std::to_string(i) + "\">";
            if (!filter.query.empty() || filter.changedOnly) result += escape(area) + " / ";
            result += escape(group) + "</h2>";
        }
        result += row(i, p, states[i], int(i) == highlighted || !filter.query.empty());
    }
    if (result.empty()) result = "<div class=\"pref-empty\"><div class=\"title\">No matching settings</div><div class=\"caption\">Try another search or scope.</div></div>";
    return result;
}
} // namespace slprefs
