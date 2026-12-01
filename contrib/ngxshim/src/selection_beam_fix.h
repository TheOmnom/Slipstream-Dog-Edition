#pragma once

namespace sel_beam
{
using LogFn = void(*)(int level, const char* msg);

void initSelectionBeamFix(LogFn logFn);
void shutdownSelectionBeamFix();
} // namespace sel_beam
