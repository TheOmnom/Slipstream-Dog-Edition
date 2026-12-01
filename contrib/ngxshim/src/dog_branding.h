#pragma once

namespace dog_brand
{

using LogFn = void(*)(int level, const char* msg);

void initDogBranding(LogFn logFn);
void shutdownDogBranding();

} // namespace dog_brand
