#include "llviewerprecompiledheaders.h"
#include "llnewuimetricsexplorer.h"
#include "llnewuimetrics.h"
#include "llnewuimetricscatalog.h"
#include "llnewuimetricsview.h"
#include "llnewuiprefsview.h"
#include "llnewuiwindow.h"
#include "llnewuiwindowkinds.h"
#include "llnewuiwindowdocs.h"
#include "llnewuisettingspanels.h"
#include "llnewuisettingsview.h"
#include "lltimer.h"
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Context.h>
#include <set>

bool LLNewUIMetricExplorer::bind(Rml::DataModelConstructor& model, LLNewUIWindow* window, std::function<void()> refresh)
{
    mWindow = window; mRefresh = std::move(refresh);
    model.Bind("signalQuery", &mQuery);
    model.BindEventCallback("metricPage", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a) {
        if (a.empty()) return;
        const int index = a[0].Get<int>(); if (index < 0 || index >= int(std::size(slmetrics::kPages))) return;
        page = slmetrics::kPages[index]; mQuery.clear(); mChoiceFirst = 0; mWindow->dirty("signalQuery");
        if (page == "GPU passes") signal = "gpu";
        else if (page == "CPU") signal = "cpu";
        else if (page == "Memory & VRAM") signal = "vram";
        else if (page == "Network") signal = "tex:inflight";
        else if (page == "Streaming / loading") signal = "tex:queued";
        else if (page == "Simulator") { for (const auto& d : LLNewUIMetrics::instance().definitions()) if (d.page == page) { signal = d.id; break; } }
        else signal = "frame";
        mRefresh();
    });
    model.BindEventCallback("metricSelect", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&) {
        const std::string selected = e.GetParameter<Rml::String>("value", "");
        if (LLNewUIMetrics::instance().definition(selected))
        { signal = selected; mPaused = false; mCursor = -1; if (auto* target = e.GetTargetElement()) target->Blur(); mRefresh(); }
    });
    model.BindEventCallback("metricChoices", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a) {
        if (!a.empty()) { if (a[0].Get<int>() < 0) mChoiceFirst = mChoiceFirst >= 64 ? mChoiceFirst - 64 : 0; else mChoiceFirst += 64; mRefresh(); }
    });
    model.BindEventCallback("metricRange", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a) {
        if (a.empty()) return;
        const int range = a[0].Get<int>(); if (range == 10 || range == 60 || range == 300) { mRange = range; mRefresh(); }
    });
    model.BindEventCallback("metricPause", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        mPaused = !mPaused; mHeldAt = double(LLTimer::getTotalSeconds());
        if (mPaused)
        {
            auto& service = LLNewUIMetrics::instance(); mHeldHistory = service.history(signal); mHeldReading = service.reading(signal);
            mHeldGpu.clear();
            for (const auto& gpu : slmetrics::kGpuDefinitions)
                for (const auto* queue : {"gpu:g:", "gpu:a:"}) { const std::string id = std::string(queue) + gpu.id; mHeldGpu[id] = service.reading(id); }
        }
        mRefresh();
    });
    model.BindEventCallback("metricPop", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a) {
        const bool tree = !a.empty() && a[0].Get<bool>();
        LLNewUIWindows::instance().open("settings_monitor", tree ? "tree:" : signal, true);
    });
    model.BindEventCallback("gpuGroup", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a) {
        if (a.empty()) return;
        const int index = a[0].Get<int>();
        if (index < 0 || index >= int(std::size(slmetrics::kGpuDefinitions))) return;
        const std::string group = slmetrics::kGpuDefinitions[index].group; mTreeGroup = mTreeGroup == group ? "" : group; mTreeFirst = 0; mRefresh();
    });
    model.BindEventCallback("gpuPage", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a) {
        if (a.empty()) return;
        if (a[0].Get<int>() < 0) mTreeFirst = mTreeFirst >= 64 ? mTreeFirst - 64 : 0; else mTreeFirst += 64; mRefresh();
    });
    model.BindEventCallback("gpuSignal", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& a) {
        if (a.size() < 2) return;
        const int index = a[0].Get<int>();
        if (index < 0 || index >= int(std::size(slmetrics::kGpuDefinitions))) return;
        signal = std::string(a[1].Get<bool>() ? "gpu:a:" : "gpu:g:") + slmetrics::kGpuDefinitions[index].id; mRefresh();
    });
    model.BindEventCallback("metricHover", [this](Rml::DataModelHandle, Rml::Event& e, const Rml::VariantList&) {
        float x = 0, y = 0, width = 0, height = 0;
        if (mWindow->pointerIn(e, "metricPlot", x, y, width, height) && width > 0) { mCursor = std::clamp(int(x / width * 160), 0, 159); mRefresh(); }
    });
    return true;
}
void LLNewUIMetricExplorer::search(const std::string& query)
{
    mQuery = query; mChoiceFirst = mTreeFirst = 0;
    if (mWindow) mWindow->dirty("signalQuery");
}
bool LLNewUIMetricExplorer::onKey(KEY key)
{
    if (key != KEY_LEFT && key != KEY_RIGHT && key != KEY_HOME && key != KEY_END) return false;
    mCursor = key == KEY_HOME ? 0 : key == KEY_END ? 159 : std::clamp(mCursor + (key == KEY_RIGHT ? 1 : -1), 0, 159);
    mRefresh(); return true;
}
std::string LLNewUIMetricExplorer::navigation(const std::string& collection) const
{
    std::string out = "<div class=\"caption\">PERFORMANCE + STATISTICS</div>";
    for (size_t i = 0; i < std::size(slmetrics::kPages); ++i)
    {
        const std::string candidate=slmetrics::kPages[i];
        const bool control=i>=8;
        if(collection=="Capture" ? candidate!="Capture" : collection=="Controls" ? (!control||candidate=="Capture") : control)continue;
        out += slprefs::button(slmetrics::kPages[i], "metricPage(" + std::to_string(i) + ")", true, page == slmetrics::kPages[i] ? "on" : "");
    }
    return out;
}
void LLNewUIMetricExplorer::selectPlacement(const std::string& owner, const std::string& name)
{
    for (const auto& d : slmetrics::kTraceDefinitions)
        if (owner == d.owner && name == d.name) { signal = std::string("trace:") + d.owner + ":" + d.name; page = slmetrics::tracePage(d.group, d.stat); return; }
    page = "Overview";
}
std::string LLNewUIMetricExplorer::render(double now)
{
    using namespace slmetrics; using slprefs::escape; using slprefs::button;
    if (mLastQuery != mQuery) { mChoiceFirst = mTreeFirst = 0; mLastQuery = mQuery; }
    auto& service = LLNewUIMetrics::instance(); service.request(signal, now);
    const bool controlPage = page == "Graphics quick settings" || page == "Auto tuning" || page == "Nearby avatars" || page == "Avatar complexity" || page == "HUDs" || page == "Capture" || page == "Lag diagnostics";
    if (controlPage && !treeMonitor) return "<div class=\"caption\">Graphics changes apply immediately. Tuning and report actions keep their own undo or confirmation.</div>";
    std::string out = treeMonitor ? button(mPaused ? "Resume" : "Pause display", "metricPause()") : toolbar(mRange, mPaused, compact);
    std::vector<const Definition*> choices;
    for (const auto& d : service.definitions())
    {
        if (mQuery.empty() && page != "Overview" && d.page != page) continue;
        if (!mQuery.empty() && slprefs::fold(d.id + " " + d.label + " " + d.unit + " " + d.page + " " + d.description).find(slprefs::fold(mQuery)) == std::string::npos) continue;
        choices.push_back(&d);
    }
    if (mChoiceFirst >= choices.size()) mChoiceFirst = 0;
    if (!compact) out += picker(choices, mChoiceFirst, signal);
    const auto* d = service.definition(signal);
    const auto reading = mPaused ? mHeldReading : service.reading(signal); const auto& history = mPaused ? mHeldHistory : service.history(signal);
    const double end = mPaused ? mHeldAt : now;
    if (!treeMonitor) out += card(d, signal, reading, history, end, mRange, mCursor);
    if (page == "GPU passes" || treeMonitor)
        out += gpuTree([&](const std::string& id) { return mPaused ? mHeldGpu[id] : service.reading(id); }, mTreeGroup, mQuery, mTreeFirst);
    return out;
}

namespace {
class MetricMonitor final : public LLNewUIWindow
{
public:
    const char* rml() const override {static const std::string source=slsettings::document(LLNewUIWindowDocs::kMetricMonitorRml);return source.c_str();}
    const char* model() const override {return "metricMonitor";}
    bool bind(Rml::DataModelConstructor& model) override {
        std::string family="frame";
        for(const auto& f:slsettings::families)if(arg==f.id||arg==f.first||arg==f.second)family=f.id;
        if(arg=="tree:"||arg.compare(0,4,"gpu:")==0)family="gpu";
        // Retain the old document's search binding for theme reload compatibility.
        model.Bind("signalQuery",&mUnusedSearch);
        return mPanels.bind(model,this,nullptr,[this]{changed=true;},family);
    }
    bool sync(F64 now) override {if(!doc||now<mNext)return false;mNext=now+.1;return mPanels.sync("Performance",now);}
private:
    LLNewUISettingsPanels mPanels;double mNext=0;std::string mUnusedSearch;
};
}
void slNewUIRegisterMetricMonitors(LLNewUIWindows& windows)
{
    LLNewUIWindows::Kind k; k.kind = "settings_monitor"; k.title = "Live monitor · pinned";
    k.multi = true; k.restore = false; k.place = {760, 80, 540, 450}; k.minW = 420; k.minH = 300;
    k.make = [](const std::string&) -> std::unique_ptr<LLNewUIWindow> { return std::make_unique<MetricMonitor>(); };
    windows.registerKind(k);
}
