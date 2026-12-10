#pragma once

#include <array>
#include <cstdint>

namespace rf::rf {



constexpr bool RejectSpellBullet(std::int32_t bullet_id, bool has_bullet_row,
    bool has_attack_row, const std::array<std::int32_t, 4>* magic_refs) noexcept {
    if (!has_bullet_row) return false;
    if (!has_attack_row) return true;
    if (!magic_refs) return bullet_id >= 11200000 && bullet_id <= 13750000;
    for (auto ref : *magic_refs) {
        if (ref == bullet_id) return false;
    }
    return true;
}
}