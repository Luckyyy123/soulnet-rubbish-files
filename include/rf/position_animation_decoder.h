#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>



namespace rf::wire {

enum class DecodeStatus { Complete, Malformed };

struct PositionValue {
    std::array<std::uint32_t, 3> xyz_bits{};
    std::uint16_t state_a{1};
    std::uint16_t state_b{};
};
struct PositionPacket {
    PositionValue value{};
    std::uint32_t extended_scalar_bits{};
    std::uint8_t vector_count{};
    std::uint8_t selector{};
};
struct AnimationPacket {
    std::array<std::uint32_t, 255> values{};
    std::uint8_t count{};
};

namespace detail {
inline std::uint16_t Le16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[0]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8));
}
inline std::uint32_t Le32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
        (static_cast<std::uint32_t>(p[1]) << 8) |
        (static_cast<std::uint32_t>(p[2]) << 16) |
        (static_cast<std::uint32_t>(p[3]) << 24);
}
class Cursor {
public:
    Cursor(const std::uint8_t* data, std::size_t size) noexcept
        : data_(data), remaining_(size) {}
    bool Take(std::size_t size, const std::uint8_t*& out) noexcept {
        if (size > remaining_ || (size != 0 && data_ == nullptr)) return false;
        out = data_;
        if (size != 0) data_ += size;
        remaining_ -= size;
        return true;
    }
    bool Skip(std::size_t size) noexcept {
        const std::uint8_t* ignored{};
        return Take(size, ignored);
    }
    bool Byte(std::uint8_t& value) noexcept {
        const std::uint8_t* p{};
        if (!Take(1, p)) return false;
        value = *p;
        return true;
    }
    std::size_t Remaining() const noexcept { return remaining_; }
private:
    const std::uint8_t* data_;
    std::size_t remaining_;
};



inline bool VariableTables(Cursor& cursor) noexcept {
    std::uint8_t mask{};
    if (!cursor.Byte(mask)) return false;
    constexpr std::array<std::size_t, 5> entry_bytes{{3, 4, 6, 6, 18}};
    for (std::size_t i = 0; i < entry_bytes.size(); ++i) {
        if ((mask & (1u << i)) == 0) continue;
        std::uint8_t count{};
        if (!cursor.Byte(count) ||
            !cursor.Skip(static_cast<std::size_t>(count) * entry_bytes[i])) return false;
    }
    return true;
}

inline bool PositionBranch(Cursor& cursor, std::size_t first_bytes,
                           PositionValue& value) noexcept {
    std::uint8_t mask{};
    const std::uint8_t* p{};
    if (!cursor.Byte(mask)) return false;
    if ((mask & 1u) != 0) {
        if (!cursor.Take(first_bytes, p)) return false;
        for (std::size_t i = 0; i < value.xyz_bits.size(); ++i)
            value.xyz_bits[i] = Le32(p + i * 4);
    }
    if ((mask & 2u) != 0) {
        if (!cursor.Take(20, p)) return false;
        value.state_a = Le16(p + 8);
        value.state_b = Le16(p + 10);
    }
    return true;
}
inline bool OtherPositionFields(Cursor& cursor,PositionPacket& packet) noexcept {
    std::uint8_t mask{};
    if (!cursor.Byte(mask)) return false;
    if ((mask & 1u) != 0) {
        const std::uint8_t* block{};
        if (!cursor.Take(16,block)) return false;
        
        
        packet.extended_scalar_bits=Le32(block+4);
    }
    return (mask & 2u) == 0 || cursor.Skip(4);
}
inline bool ValidInput(const std::uint8_t* data, std::size_t length) noexcept {
    return (data != nullptr || length == 0) &&
           length <= static_cast<std::size_t>((std::numeric_limits<int>::max)());
}
} 

inline DecodeStatus DecodePosition(const std::uint8_t* data, std::size_t length,
                                   PositionPacket& output) noexcept {
    if (!detail::ValidInput(data, length)) return DecodeStatus::Malformed;
    detail::Cursor cursor(data, length);
    const std::uint8_t* p{};
    if (!cursor.Take(2, p)) return DecodeStatus::Malformed;
    const std::uint16_t mask = detail::Le16(p);
    PositionPacket candidate{};
    std::array<PositionValue, 2> branches{};
    if ((mask & 1u) != 0) {
        if (!cursor.Byte(candidate.vector_count) ||
            !cursor.Skip(static_cast<std::size_t>(candidate.vector_count) * 4))
            return DecodeStatus::Malformed;
    }
    if ((mask & 2u) != 0 && !detail::VariableTables(cursor)) return DecodeStatus::Malformed;
    if ((mask & 4u) != 0 && !detail::PositionBranch(cursor, 16, branches[0]))
        return DecodeStatus::Malformed;
    if ((mask & 8u) != 0 && !detail::PositionBranch(cursor, 28, branches[1]))
        return DecodeStatus::Malformed;
    if ((mask & 16u) != 0 && !detail::OtherPositionFields(cursor,candidate)) return DecodeStatus::Malformed;
    if ((mask & 32u) != 0 && !cursor.Skip(1)) return DecodeStatus::Malformed;
    if ((mask & 64u) != 0 && !cursor.Byte(candidate.selector)) return DecodeStatus::Malformed;
    if ((mask & 128u) != 0 && !cursor.Skip(1)) return DecodeStatus::Malformed;
    if ((mask & 256u) != 0 && !cursor.Skip(1)) return DecodeStatus::Malformed;
    if ((mask & 512u) != 0 && !cursor.Skip(4)) return DecodeStatus::Malformed;
    
    if (cursor.Remaining() != 8) return DecodeStatus::Malformed;
    candidate.value = branches[candidate.selector == 0 ? 0u : 1u];
    output = candidate;
    return DecodeStatus::Complete;
}

inline DecodeStatus DecodeAnimation(const std::uint8_t* data, std::size_t length,
                                    AnimationPacket& output) noexcept {
    if (!detail::ValidInput(data, length)) return DecodeStatus::Malformed;
    detail::Cursor cursor(data, length);
    std::uint8_t mask{};
    AnimationPacket candidate{};
    if (!cursor.Byte(mask)) return DecodeStatus::Malformed;
    if ((mask & 1u) != 0) {
        const std::uint8_t* p{};
        if (!cursor.Byte(candidate.count) ||
            !cursor.Take(static_cast<std::size_t>(candidate.count) * 4, p))
            return DecodeStatus::Malformed;
        for (std::size_t i = 0; i < candidate.count; ++i)
            candidate.values[i] = detail::Le32(p + i * 4);
    }
    if ((mask & 2u) != 0 && !detail::VariableTables(cursor)) return DecodeStatus::Malformed;
    if ((mask & 4u) != 0 && !cursor.Skip(1)) return DecodeStatus::Malformed;
    if ((mask & 8u) != 0 && !cursor.Skip(1)) return DecodeStatus::Malformed;
    if ((mask & 16u) != 0 && !cursor.Skip(4)) return DecodeStatus::Malformed;
    if (cursor.Remaining() != 0) return DecodeStatus::Malformed;
    output = candidate;
    return DecodeStatus::Complete;
}




inline bool ValidSpatialBits(std::uint32_t bits) noexcept {return (bits&0x7fffffffu)<0x7f400000u;}
inline bool PositionAllowed(const PositionPacket& packet) noexcept {
    
    
    for(auto bits:packet.value.xyz_bits)if(!ValidSpatialBits(bits))return false;
    if((packet.extended_scalar_bits & 0x7f800000u)==0x7f800000u)return false;
    return packet.vector_count == 0;
}
inline bool AnimationAllowed(const AnimationPacket& packet) noexcept {
    return packet.count != 0;
}
} 
