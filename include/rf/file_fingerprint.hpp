#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
namespace rf {
inline constexpr std::uint64_t FingerprintMaxFileBytes=128ull*1024*1024;
inline constexpr std::size_t FingerprintReadBlockBytes=64*1024;




bool FingerprintFileSha256(const std::filesystem::path&,std::array<char,65>& output) noexcept;
}
