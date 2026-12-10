#pragma once
#include <cstdint>
#include <cstddef>
namespace rf {
// Callback 143 is 20 bytes with the owner SteamID at +0xc.
#pragma pack(push,4)
struct SteamAuthResponse {std::uint64_t identity;std::int32_t response;std::uint64_t owner;};
#pragma pack(pop)
static_assert(sizeof(SteamAuthResponse)==20 && offsetof(SteamAuthResponse,owner)==12);
using SteamAuthSink=void (*)(const SteamAuthResponse&) noexcept;
struct SteamAuthSourceStatus {std::uint32_t state=0,error=0;std::uint64_t callbacks=0;};

void StartSteamAuthSource(SteamAuthSink) noexcept;
SteamAuthSourceStatus ReadSteamAuthSourceStatus() noexcept;
}
