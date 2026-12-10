#pragma once
#include <cstddef>
#include <cstdint>

namespace rf::items {




inline constexpr std::uint32_t Message = 0x2c;
inline constexpr std::size_t HeaderBytes = 4, RecordBytes = 0xa0;
inline constexpr std::size_t CountOffset = 0x3c, ItemIdOffset = 0x40, QuantityOffset = 0x44;
inline constexpr std::uint32_t IdMask = 0x0fffffff, MaxPositiveQuantity = 0x7fffffff;
enum class Verdict { Reject, NeedsContext };
inline std::uint16_t Le16(const std::uint8_t* p) noexcept {
    return std::uint16_t(std::uint16_t(p[0]) | (std::uint16_t(p[1]) << 8));
}
inline std::uint32_t Le32(const std::uint8_t* p) noexcept {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) |
        (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}


inline bool KnownStructureValid(const std::uint8_t* bytes,std::size_t size) noexcept {
    if(!bytes || size<sizeof(std::uint16_t))return false;
    if(Le16(bytes)!=1)return true;
    if(size<HeaderBytes)return false;
    switch(Le16(bytes+2)) {
    case 0:return size==HeaderBytes;
    case 1:case 2:case 5:case 6:return size==8;
    case 3:case 4:return size==RecordBytes;
    default:return true;
    }
}
inline Verdict Inspect(const std::uint8_t* bytes, std::size_t size) noexcept {
    if (!bytes || size < HeaderBytes) return Verdict::Reject;
    
    if (Le16(bytes) != 1) return Verdict::NeedsContext;
    const auto command = Le16(bytes + 2);
    switch (command) {
    case 0:
        return size == HeaderBytes ? Verdict::NeedsContext : Verdict::Reject;
    case 1: case 2: case 5: case 6:
        
        return size == 8 ? Verdict::NeedsContext : Verdict::Reject;
    case 3: case 4:
        break;
    default:
        return Verdict::NeedsContext;
    }
    if (size != RecordBytes) return Verdict::Reject;
    // The single-item count is at payload+0x34.
    if (Le32(bytes + CountOffset) != 1) return Verdict::Reject;
    const auto id = Le32(bytes + ItemIdOffset);
    const auto category = id >> 28;
    
    if (category != 0 && category != 1 && category != 2 && category != 4)
        return Verdict::Reject;
    if ((id & IdMask) == IdMask) return Verdict::Reject;
    const auto quantity = Le32(bytes + QuantityOffset);
    
    if (quantity == 0 || quantity > MaxPositiveQuantity) return Verdict::Reject;
    
    return Verdict::NeedsContext;
}
}
