#pragma once
#include <cstdint>

namespace rf { namespace proxy {




enum class ProxyPhase : std::uint32_t { AwaitingToggle, Enabled, StopRequired, Recovering, Stopped };
enum class ProxyAction : std::uint32_t { None, Install, Stop };
struct ProxyControlState {
    bool initial_enable_requested;
    bool requested_enabled;
    bool stop_required;
    ProxyPhase phase;
};
struct ProxyControlBackend {
    void* context;
    int (*install)(void*) noexcept;
    int (*stop)(void*) noexcept;
    
    
    void (*kernel_yield)(void*) noexcept;
};
struct ProxyToggleOutcome {
    ProxyAction action;
    int initial_result, final_result;
    std::uint64_t recovery_stop_calls;
    bool operation_performed, safe_to_report, backend_complete;
};

void InitializeProxyControl(ProxyControlState&, bool initial_enable) noexcept;








ProxyToggleOutcome HandleForegroundToggle(ProxyControlState&,
    const ProxyControlBackend&, bool foreground_toggle) noexcept;
}}
