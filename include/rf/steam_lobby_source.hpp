#pragma once
#include <cstdint>
#include <cstddef>
namespace rf {
// Callback 504 stores its result at +0x10 in a 24-byte payload.
struct SteamLobbyEnter {
    std::uint64_t lobby=0;
    std::uint32_t permissions=0;
    std::uint8_t locked=0,padding[3]{};
    std::uint32_t response=0,tail=0;
};
static_assert(sizeof(SteamLobbyEnter)==24 && offsetof(SteamLobbyEnter,response)==16);
using SteamLobbySink=void (*)(const SteamLobbyEnter&) noexcept;
struct SteamLobbySourceStatus {std::uint32_t state,error;std::uint64_t callbacks;};
void StartSteamLobbySource(SteamLobbySink) noexcept;
SteamLobbySourceStatus ReadSteamLobbySourceStatus() noexcept;
// Callback 506 stores member, actor, and state at +0x8, +0x10, and +0x18.
struct SteamLobbyChange {
    std::uint64_t lobby=0,member=0,actor=0;
    std::uint32_t state=0,padding=0;
};
static_assert(sizeof(SteamLobbyChange)==32 && offsetof(SteamLobbyChange,state)==24);
enum class SteamLobbyChangeAction { Ignore, Join, Leave };
inline constexpr SteamLobbyChangeAction ClassifySteamLobbyChange(std::uint32_t state) noexcept {
    
    switch(state) {
    case 1:return SteamLobbyChangeAction::Join;
    case 2:case 4:case 8:case 16:return SteamLobbyChangeAction::Leave;
    default:return SteamLobbyChangeAction::Ignore;
    }
}
using SteamLobbyChangeSink=void (*)(const SteamLobbyChange&) noexcept;
using SteamLobbyChangeSourceStatus=SteamLobbySourceStatus;
void StartSteamLobbyChangeSource(SteamLobbyChangeSink) noexcept;
SteamLobbyChangeSourceStatus ReadSteamLobbyChangeSourceStatus() noexcept;
}
