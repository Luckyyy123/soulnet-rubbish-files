#pragma once
#include "rf/builtin_settings.hpp"
#include <cstdint>
namespace rf {
inline constexpr std::uint32_t DefaultPolicyFlags=(settings::BlockAlts?1u:0u)|
    (settings::BlockGlobalBlockedPlayers?2u:0u)|(settings::FlagGlitches?4u:0u);
struct PolicyControlSettings {std::uint32_t animation,raw;};


inline constexpr PolicyControlSettings SettingsForPolicy(std::uint32_t flags) noexcept {
    return {2u|((flags&4u)?1u:0u),4u|(flags&2u)};
}
}
