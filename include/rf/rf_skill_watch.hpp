#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rf::rf_watch {
struct Combination {
    std::int32_t projectile, behavior, weapon;
};


inline constexpr std::array<Combination, 4> watched{{
    {100063730, 102515730, 6370000}, {100063740, 102515740, 6370000},
    {100161600, 102615702, 16160000}, {100092500, 13612700, 9250000}
}};
using Totals = std::array<std::uint64_t, 2 * watched.size()>;
inline std::array<std::atomic<std::uint64_t>, 2 * watched.size()> counts{};
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

inline void Observe(const std::uint8_t* payload, std::size_t length) noexcept {
    if (!payload || length != 0xb0) return;
    auto read = [payload](std::size_t offset) {
        std::int32_t value;
        std::memcpy(&value, payload + offset, sizeof(value));
        return value;
    };
    const auto projectile = read(17 * 4);
    for (std::size_t i = 0; i < watched.size(); ++i) {
        const auto& rule = watched[i];
        if (projectile == rule.projectile) {
            const bool matches = read(16 * 4) == rule.behavior &&
                read(28 * 4) / 1000 * 1000 == rule.weapon;
            counts[matches ? i : i + watched.size()].fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
}

inline Totals Snapshot() noexcept {
    Totals result{};
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] = counts[i].load(std::memory_order_relaxed);
    return result;
}
}
