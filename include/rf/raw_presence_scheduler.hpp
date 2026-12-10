#pragma once
#include "rf/core.h"
#include <mutex>
namespace rf {

inline constexpr u64 SupplementWorldRva=0x477fdb8;
inline constexpr u32 SupplementPollMs=500, SupplementFreshMs=1000;
enum class PresenceState { Unavailable, Absent, Present };
class RawPresenceScheduler final {
public:
    PresenceState Poll(u64 now_ms,GuardedRead,void* context,u64 image_base) noexcept;
    bool Active(u64 now_ms) const noexcept;
    void Reset() noexcept;
private:
    mutable std::mutex mutex_;
    PresenceState state_=PresenceState::Unavailable;
    u64 base_=0,sampled_at_=0;
    bool sampled_=false;
};

void PollRawSupplement(GuardedRead,void* context,u64 image_base) noexcept;
bool RawSupplementActive() noexcept;
void ResetRawSupplement() noexcept;
}
