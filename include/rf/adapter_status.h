#pragma once
#include "rf/game.h"
#include <cstdint>

namespace rf {

enum class AdapterStatusKind {
    Unavailable, Incompatible, Stopped, Preparing, RecoveryRequired, Failed,
    RunningUnverified, RunningVerified
};
struct AdapterStatusSnapshot {
    AdapterStatusKind kind = AdapterStatusKind::Unavailable;
    bool requested_enabled = false, running = false, verified = false;
    std::uint64_t seen = 0, dropped = 0, modified = 0, uncovered = 0;
    std::uint32_t hook_count = 0;
};



AdapterStatusSnapshot SummarizeAdapter(bool requested_enabled, int probe_result,
    const BsGameReport* report, bool independently_live_validated = false) noexcept;
const wchar_t* StatusText(AdapterStatusKind kind) noexcept;
}
