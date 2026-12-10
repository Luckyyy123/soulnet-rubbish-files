#pragma once

#include <cstdint>




















namespace rf::wire {


inline constexpr std::uint32_t kRawFlagUnconditionalDrop = 0x4000u;
// Context+0x28 gates alternate-account blocks.
inline constexpr std::uint32_t kRawFlagAlt = 0x8000u;
// Context+0x29 gates public blocklist entries.
inline constexpr std::uint32_t kRawFlagGlobalBlocked = 0x10000u;

inline constexpr std::uint32_t kRawFlagSettingsDependent = kRawFlagAlt | kRawFlagGlobalBlocked;

enum class RawAdmission { Allow, Drop, Unavailable };




inline RawAdmission EvaluateRawAdmission(std::uint32_t flags, bool settings_available, bool block_alts, bool block_global) noexcept
{
    
    if ((flags & kRawFlagUnconditionalDrop) != 0u) {
        return RawAdmission::Drop;
    }

    
    if ((flags & kRawFlagSettingsDependent) == 0u) {
        return RawAdmission::Allow;
    }

    
    if (!settings_available) {
        return RawAdmission::Unavailable;
    }

    if (block_alts && (flags & kRawFlagAlt) != 0u) {
        return RawAdmission::Drop;
    }
    if (block_global && (flags & kRawFlagGlobalBlocked) != 0u) {
        return RawAdmission::Drop;
    }
    return RawAdmission::Allow;
}

} 
