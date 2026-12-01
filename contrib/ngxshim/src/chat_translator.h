#pragma once

namespace chat_xl8 {

using LogFn = void(*)(int level, const char* msg);

// Initialize hooks for Gemini Live IM & Chat Translation and Settings UI
void initChatTranslator(LogFn logFn);

// Clean shutdown of worker and UI threads when viewer exits
void shutdownChatTranslator();

} // namespace chat_xl8
