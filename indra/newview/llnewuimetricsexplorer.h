#pragma once
#include "llnewuimetricsmodel.h"
#include "llkeyboard.h"
#include <RmlUi/Core/DataModelHandle.h>
#include <functional>
#include <map>
namespace Rml { class DataModelConstructor; class Event; }
class LLNewUIWindow;
// One explorer implementation serves Settings and independently live pinned monitors.
class LLNewUIMetricExplorer
{
public:
    bool bind(Rml::DataModelConstructor&, LLNewUIWindow*, std::function<void()> refresh);
    std::string render(double now);
    std::string navigation(const std::string& collection="Metrics") const;
    std::string page = "Overview", signal = "frame";
    bool treeMonitor = false, compact = false;
    void selectPlacement(const std::string& owner, const std::string& name);
    bool onKey(KEY key);
    void search(const std::string& query);
private:
    LLNewUIWindow* mWindow = nullptr;
    std::function<void()> mRefresh;
    std::string mQuery, mTreeGroup, mLastQuery;
    int mRange = 60, mCursor = -1;
    size_t mChoiceFirst = 0, mTreeFirst = 0;
    double mHeldAt = 0;
    bool mPaused = false;
    slmetrics::Series mHeldHistory;
    slmetrics::Reading mHeldReading;
    std::map<std::string, slmetrics::Reading> mHeldGpu;
};
