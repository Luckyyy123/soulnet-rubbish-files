#include "rf/adapter_lifecycle.h"
#include <limits>

namespace rf {
namespace {
bool Valid(AdapterLifecycleResult result) noexcept {
    return result == AdapterLifecycleResult::Ok || result == AdapterLifecycleResult::Conflict ||
        result == AdapterLifecycleResult::Failed;
}
AdapterLifecycleState FailureState(AdapterLifecycleResult result) noexcept {
    return result == AdapterLifecycleResult::Conflict ? AdapterLifecycleState::Conflict :
        AdapterLifecycleState::Error;
}
}
AdapterLifecycleController::AdapterLifecycleController(AdapterLifecycleBackend backend) noexcept : backend_(backend) {}
bool AdapterLifecycleController::Complete() const noexcept {
    return backend_.pending_recovery && backend_.recover && backend_.verify &&
        backend_.prepare && backend_.apply && backend_.set_enabled;
}
void AdapterLifecycleController::BeginOperation() noexcept {
    
    AdapterLifecycleSnapshot fresh{};
    fresh.prepared = snapshot_.prepared;
    fresh.installed = snapshot_.installed;
    fresh.ownership_known = snapshot_.ownership_known;
    fresh.restart_required = snapshot_.restart_required;
    fresh.state = snapshot_.state;
    snapshot_ = fresh;
}

bool AdapterLifecycleController::RecoverFirst() noexcept {
    if (!backend_.pending_recovery(backend_.context)) return true;
    const auto outcome = backend_.recover(backend_.context);
    if (outcome.result == AdapterLifecycleResult::Ok && !outcome.recovery_pending) return true;
    snapshot_.state = AdapterLifecycleState::Recovery;
    
    return false;
}
int AdapterLifecycleController::Apply(bool desired_installed) noexcept {
    
    if (operation_id_ == std::numeric_limits<std::uint64_t>::max()) {
        snapshot_.state = AdapterLifecycleState::Error;
        return 0;
    }
    const auto id = ++operation_id_;
    const auto outcome = backend_.apply(backend_.context, desired_installed, id);
    
    if (outcome.operation_id != id || !Valid(outcome.result)) {
        
        
        snapshot_.ownership_known = false;
        snapshot_.restart_required = true;
        const bool pending = backend_.pending_recovery(backend_.context);
        snapshot_.state = pending ? AdapterLifecycleState::Recovery : AdapterLifecycleState::Error;
        return pending ? -1 : 0;
    }
    
    if (outcome.result == AdapterLifecycleResult::Ok && !outcome.committed) {
        snapshot_.state = outcome.recovery_pending ? AdapterLifecycleState::Recovery :
            AdapterLifecycleState::Error;
        return outcome.recovery_pending ? -1 : 0;
    }
    
    
    if (outcome.committed) snapshot_.installed = desired_installed;
    if (outcome.recovery_pending) {
        snapshot_.state = AdapterLifecycleState::Recovery;
        return -1;
    }
    if (outcome.result != AdapterLifecycleResult::Ok) {
        snapshot_.failed_rva = outcome.failed_rva;
        snapshot_.system_error = outcome.system_error;
        snapshot_.state = FailureState(outcome.result);
        return 0;
    }
    snapshot_.state = desired_installed ? AdapterLifecycleState::Installed : AdapterLifecycleState::Stopped;
    if (desired_installed) {
        backend_.set_enabled(backend_.context, true);
        snapshot_.enabled = true;
    }
    return 1;
}

int AdapterLifecycleController::Start() noexcept {
    BeginOperation();
    if (!Complete()) { snapshot_.state = AdapterLifecycleState::Error; return 0; }
    backend_.set_enabled(backend_.context, false);
    if (!RecoverFirst()) return -1;
    if (!snapshot_.ownership_known || snapshot_.restart_required) {
        snapshot_.state = AdapterLifecycleState::Error;
        return 0;
    }
    const auto verified = backend_.verify(backend_.context, snapshot_.installed);
    if (verified.result != AdapterLifecycleResult::Ok) {
        snapshot_.failed_rva = verified.failed_rva;
        snapshot_.system_error = verified.system_error;
        snapshot_.state = FailureState(verified.result);
        return 0;
    }
    if (snapshot_.installed) {
        backend_.set_enabled(backend_.context, true);
        snapshot_.enabled = true;
        snapshot_.state = AdapterLifecycleState::Installed;
        return 1;
    }
    if (!snapshot_.prepared) {
        const auto prepared = backend_.prepare(backend_.context);
        snapshot_.restart_required = prepared.restart_required;
        if (prepared.result != AdapterLifecycleResult::Ok || prepared.restart_required) {
            snapshot_.failed_rva = prepared.failed_rva;
            snapshot_.system_error = prepared.system_error;
            snapshot_.state = FailureState(prepared.result);
            return 0;
        }
        snapshot_.prepared = true;
        snapshot_.state = AdapterLifecycleState::Prepared;
    }
    return Apply(true);
}
int AdapterLifecycleController::Stop() noexcept {
    BeginOperation();
    if (!Complete()) { snapshot_.state = AdapterLifecycleState::Error; return 0; }
    backend_.set_enabled(backend_.context, false);
    if (!RecoverFirst()) return -1;
    if (!snapshot_.ownership_known) { snapshot_.state = AdapterLifecycleState::Error; return 0; }
    if (!snapshot_.installed) { snapshot_.state = AdapterLifecycleState::Stopped; return 1; }
    return Apply(false);
}
AdapterLifecycleSnapshot AdapterLifecycleController::GetSnapshot() const noexcept {
    return snapshot_;
}
}
