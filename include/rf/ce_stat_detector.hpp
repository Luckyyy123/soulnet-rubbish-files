#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
namespace rf::stats {



inline constexpr std::array<std::size_t,9> AttributeOffsets{0x2c,0x30,0x34,0x38,0x3c,0x40,0x44,0x48,0x50};
inline constexpr std::size_t SoulLevelOffset=0x54,RequiredBytes=0x58;
inline constexpr std::int64_t LevelBias=89,MaxAttribute=99;
enum class Verdict {Unavailable,Consistent,LevelMismatch,AttributeOutOfRange};
struct Result {Verdict verdict=Verdict::Unavailable;std::int64_t expected_level=0;std::uint32_t reported_level=0;};
inline std::uint32_t Load(const std::uint8_t* p) noexcept {
    return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
}
inline Result Inspect(const std::uint8_t* bytes,std::size_t size) noexcept {
    if(!bytes || size<RequiredBytes)return {};
    Result out{};out.reported_level=Load(bytes+SoulLevelOffset);std::int64_t sum=0;
    for(const auto at:AttributeOffsets) {
        const auto value=Load(bytes+at);
        
        if(value>static_cast<std::uint32_t>(MaxAttribute)) {out.verdict=Verdict::AttributeOutOfRange;return out;}
        sum+=value;
    }
    out.expected_level=sum-LevelBias;
    out.verdict=out.expected_level>=0 && static_cast<std::uint64_t>(out.expected_level)==out.reported_level?
        Verdict::Consistent:Verdict::LevelMismatch;
    return out;
}
}
