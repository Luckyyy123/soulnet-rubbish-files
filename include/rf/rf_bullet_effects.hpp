#pragma once

#include "rf/rf_live_params.hpp"
#include <algorithm>
#include <array>
#include <bcrypt.h>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace rf::rf {

using BulletHitEffects = std::array<std::int32_t, 5>;

inline bool BulletEffectsMismatch(const BulletHitEffects& reported,
                                  const BulletHitEffects& expected) noexcept {
    for (std::size_t i = 0; i < reported.size(); ++i) {
        const auto value = reported[i];
        const auto base = expected[i];
        if (value <= 0 || value == base) continue;
        
        if (base > 129000000 && value / 10 * 10 == base) continue;
        return true;
    }
    return false;
}

namespace bullet_effects_detail {
using RowBytes = std::array<unsigned char, 256>;
using Digest = std::array<std::uint64_t, 4>;
struct StockRow {
    std::int32_t id;
    Digest sha256;
};
inline constexpr StockRow StockRows[]{
#include "rf/rf_bullet_fingerprints.inc"
};
inline constexpr unsigned EffectsOffset = 0x6c;
static_assert(EffectsOffset + sizeof(BulletHitEffects) <= sizeof(RowBytes));

inline bool ReadBulletSlice(Address slot, int id, Address& repository, ParamSlice& slice) noexcept {
    return Copy(slot, repository) && repository &&
        FindLoadedRow(repository, 11, id, slice, sizeof(RowBytes)) == Lookup::Found;
}

inline bool MatchesStockRow(RowBytes& bytes, const Digest& expected) noexcept {
    
    
    BCRYPT_HASH_HANDLE hash{};
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) < 0) return false;
    Digest digest{};
    const bool complete =
        BCryptHashData(hash, bytes.data(), static_cast<ULONG>(bytes.size()), 0) >= 0 &&
        BCryptFinishHash(hash, reinterpret_cast<PUCHAR>(digest.data()), sizeof(digest), 0) >= 0;
    BCryptDestroyHash(hash);
    return complete && digest == expected;
}
}



inline bool LoadedBulletEffectsMismatch(Address slot, int id, const BulletHitEffects& reported) noexcept {
    using namespace bullet_effects_detail;
    if (!slot || id < 0 || std::none_of(reported.begin(), reported.end(),
                                       [](auto value) { return value > 0; })) return false;
    Address repository{};
    ParamSlice slice{};
    BulletHitEffects expected{};
    if (!ReadBulletSlice(slot, id, repository, slice) || !Copy(slice.address + EffectsOffset, expected) ||
        !BulletEffectsMismatch(reported, expected)) return false;

    const auto end = std::end(StockRows);
    const auto known = std::lower_bound(std::begin(StockRows), end, id,
        [](const StockRow& row, int wanted) { return row.id < wanted; });
    if (known == end || known->id != id) return false;
    RowBytes first{};
    if (!Copy(slice.address, first) ||
        std::memcmp(expected.data(), first.data() + EffectsOffset, sizeof(expected)) != 0) return false;
    if (!MatchesStockRow(first, known->sha256)) return false;

    Address confirmed_repository{};
    ParamSlice confirmed{};
    RowBytes second{};
    return ReadBulletSlice(slot, id, confirmed_repository, confirmed) &&
        confirmed_repository == repository && confirmed.address == slice.address &&
        Copy(confirmed.address, second) && second == first;
}

} 
