#pragma once
#include <cstdint>
namespace rf::settings {

inline constexpr bool ProtectionEnabled=true;
inline constexpr bool FlagGlitches=true;
inline constexpr bool BlockAlts=false;
inline constexpr bool BlockGlobalBlockedPlayers=true;
inline constexpr std::uint64_t BlockRelationshipRefreshMs=250; 
inline constexpr std::uint32_t NotificationMask=1u<<8; 
}
