#pragma once

namespace max_dlss
{
using LogFn = void(*)(int level, const char* msg);

// Installs the LLControlVariable::setValue hook that powers the "Max DLSS"
// toggle in Preferences -> Graphics -> Advanced and Quick Preferences.
void initMaxDlssToggle(LogFn logFn);

// Marks shutdown so the hook stops reacting during viewer teardown.
void shutdownMaxDlssToggle();
} // namespace max_dlss
