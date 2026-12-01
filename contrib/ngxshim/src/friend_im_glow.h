#pragma once

namespace friend_glow {

using LogFn = void(*)(int level, const char* msg);

void initFriendIMGlow(LogFn logFn);
void shutdownFriendIMGlow();

} // namespace friend_glow
