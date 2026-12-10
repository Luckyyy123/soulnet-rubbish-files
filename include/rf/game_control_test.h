#pragma once
#if !defined(BS_GAME_TESTING) || !defined(BS_GAME_CONTROL_TESTING)
#error Synthetic control seam must never be available in the runtime DLL.
#endif
#include "game.h"
#include "local_patch.h"

namespace rf {


struct GameControlTestBackend {
    void* context;
    bool (*pending_recovery)(void*) noexcept;
    PatchResult (*recover)(void*) noexcept;
    bool (*verify)(void*, bool installed, u32* failed_rva, u32* system_error) noexcept;
    bool (*prepare)(void*, bool* retained_resources, u32* system_error) noexcept;
    PatchOperationOutcome (*apply)(void*, bool installed, u64 operation_id) noexcept;
};
struct GameControlTestSnapshot {
    bool installed, prepared, ownership_known, restart_required;
    u32 state, failed_rva, system_error;
    u64 operation_id;
};


bool SetGameControlTestBackend(GameControlTestBackend*, FixedExperimental*) noexcept;
bool GetGameControlTestSnapshot(GameControlTestSnapshot*) noexcept;
bool TryAcquireGameControlTestLock() noexcept;
void ReleaseGameControlTestLock() noexcept;
unsigned GameControlTestLockAttempts() noexcept;
}
