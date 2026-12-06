#pragma once

#include <atomic>
#include <string>
#include <string_view>

enum class Language : int { english = 0, chinese = 1 };

// Current UI/CLI language. Defaults to English.
extern std::atomic<Language> uiLanguage;

// All source strings are keyed by their Chinese text. Returns the English
// translation unless Chinese is selected or no translation exists.
std::wstring tr(std::wstring_view zh);
