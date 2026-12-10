#pragma once
#include <cstdint>

namespace rf {




enum class AdapterLifecycleState { Cold, Prepared, Installed, Stopped, Conflict, Recovery, Error };
enum class AdapterLifecycleResult { Ok, Conflict, Failed };
struct AdapterLifecycleSnapshot {
    bool prepared = false, installed = false, enabled = false;
    
    
    
    bool ownership_known = true;
    AdapterLifecycleState state = AdapterLifecycleState::Cold;
    std::uint32_t failed_rva = 0, system_error = 0;
    bool restart_required = false;
};
struct AdapterVerifyOutcome {
    AdapterLifecycleResult result = AdapterLifecycleResult::Failed;
    std::uint32_t failed_rva = 0, system_error = 0;
};
struct AdapterPrepareOutcome {
    AdapterLifecycleResult result = AdapterLifecycleResult::Failed;
    bool restart_required = false;
    std::uint32_t failed_rva = 0, system_error = 0;
};
struct AdapterApplyOutcome {
    std::uint64_t operation_id = 0;
    AdapterLifecycleResult result = AdapterLifecycleResult::Failed;
    bool committed = false, recovery_pending = false;
    std::uint32_t failed_rva = 0, system_error = 0;
};
struct AdapterRecoveryOutcome {
    AdapterLifecycleResult result = AdapterLifecycleResult::Failed;
    bool recovery_pending = true;
};
struct AdapterLifecycleBackend {
    void* context = nullptr;
    bool (*pending_recovery)(void*) noexcept = nullptr;
    AdapterRecoveryOutcome (*recover)(void*) noexcept = nullptr;
    AdapterVerifyOutcome (*verify)(void*, bool expect_installed) noexcept = nullptr;
    AdapterPrepareOutcome (*prepare)(void*) noexcept = nullptr;
    
    
    AdapterApplyOutcome (*apply)(void*, bool desired_installed, std::uint64_t operation_id) noexcept = nullptr;
    void (*set_enabled)(void*, bool) noexcept = nullptr;
};
class AdapterLifecycleController {
public:
    explicit AdapterLifecycleController(AdapterLifecycleBackend backend) noexcept;
    int Start() noexcept;
    int Stop() noexcept;
    AdapterLifecycleSnapshot GetSnapshot() const noexcept;
private:
    bool Complete() const noexcept;
    void BeginOperation() noexcept;
    bool RecoverFirst() noexcept;
    int Apply(bool desired_installed) noexcept;
    AdapterLifecycleBackend backend_;
    AdapterLifecycleSnapshot snapshot_{};
    std::uint64_t operation_id_ = 0;
};
}
