#include "rf/proxy_control.h"

namespace rf { namespace proxy {
void InitializeProxyControl(ProxyControlState& state, bool initial_enable) noexcept {
    state = {};
    state.initial_enable_requested = initial_enable;
    state.requested_enabled = initial_enable;
    state.phase = ProxyPhase::AwaitingToggle;
}
namespace {
bool Complete(const ProxyControlBackend& backend) noexcept {
    return backend.install && backend.stop && backend.kernel_yield;
}
bool FinalResult(int result) noexcept { return result == 0 || result == 1; }
void Increment(std::uint64_t& value) noexcept {
    if (value != UINT64_MAX) ++value;
}
}

ProxyToggleOutcome HandleForegroundToggle(ProxyControlState& state,
    const ProxyControlBackend& backend, bool foreground_toggle) noexcept {
    ProxyToggleOutcome out{};
    out.backend_complete = Complete(backend);
    if (!out.backend_complete) return out;
    
    if (!foreground_toggle) { out.safe_to_report = true; return out; }

    out.action = state.stop_required ? ProxyAction::Stop : ProxyAction::Install;
    out.operation_performed = true;
    state.requested_enabled = out.action == ProxyAction::Install;
    
    state.stop_required = true;
    state.phase = ProxyPhase::StopRequired;
    out.initial_result = out.action == ProxyAction::Install ?
        backend.install(backend.context) : backend.stop(backend.context);
    out.final_result = out.initial_result;
    if (!FinalResult(out.initial_result)) {
        state.phase = ProxyPhase::Recovering;
        
        for (;;) {
            Increment(out.recovery_stop_calls);
            out.final_result = backend.stop(backend.context);
            if (FinalResult(out.final_result)) break;
            
            
            backend.kernel_yield(backend.context);
        }
        if (out.final_result == 1) {
            state.stop_required = false;
            state.phase = ProxyPhase::Stopped;
        } else state.phase = ProxyPhase::StopRequired;
    } else if (out.initial_result == 1) {
        if (out.action == ProxyAction::Stop) {
            state.stop_required = false;
            state.phase = ProxyPhase::Stopped;
        } else state.phase = ProxyPhase::Enabled;
    }
    out.safe_to_report = true;
    return out;
}
}}
