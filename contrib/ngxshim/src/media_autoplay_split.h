#pragma once

namespace media_split
{
using LogFn = void(*)(int level, const char* msg);

void initMediaAutoPlaySplit(LogFn logFn);
void shutdownMediaAutoPlaySplit();
} // namespace media_split
