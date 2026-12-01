// Main-thread, read-only numeric producers. No renderer work or setting writes.
#pragma once
#include "llnewuimetricsmodel.h"
#include "llnewuisettingsmodel.h"
#include "llnewuiprefsfeatures.h"
#include <map>
#include <string>
#include <vector>
class LLNewUIMetrics
{
public:
    static LLNewUIMetrics& instance();
    // Each visible Settings explorer / pinned monitor renews demand independently.
    slprefs::GpuCostSnapshot existingGpuCosts(bool enableExistingTimers = false);
    void request(const std::string& signal, double now);
    void requestFamilies(double now,const std::string& family="");
    std::vector<slsettings::ActivePass> activePasses();
    const std::vector<slmetrics::Definition>& definitions() const { return mDefinitions; }
    const slmetrics::Definition* definition(const std::string& id) const;
    const slmetrics::Series& history(const std::string& id) const;
    slmetrics::Reading reading(const std::string& id) const;
    // Memory breakdown inputs, refreshed at 1 Hz while the Memory family is on screen,
    // from figures the renderer / governor / caches already keep (no queries, no walks).
    const slsettings::VramInput& vram() const { return mVram; }
    const slsettings::RamInput& ram() const { return mRam; }
private:
    LLNewUIMetrics();
    void poll(double now);
    std::vector<slmetrics::Definition> mDefinitions;
    std::map<std::string, slmetrics::Series> mHistory;
    std::map<std::string, slmetrics::Reading> mReadings;
    slmetrics::Demand mDemand;
    slsettings::VramInput mVram;
    slsettings::RamInput mRam;
    double mNextPoll = 0, mNextSlow = 0, mLastWallAt = 0;
};
