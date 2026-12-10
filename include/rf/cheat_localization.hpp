#pragma once
#include "rf/cheat_reasons.h"
#include "rf/game_language.hpp"
#include <string>

namespace rf {
const char* CheatReasonCode(u32 reason) noexcept;
const wchar_t* CheatReasonLabel(u32 reason,GameLanguage language) noexcept;
const wchar_t* CheatReasonOverflowLabel(GameLanguage language) noexcept;


std::wstring FormatCheatReasons(u64 reasons,GameLanguage language);
}
