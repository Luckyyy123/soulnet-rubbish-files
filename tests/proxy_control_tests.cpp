#include "rf/proxy_control.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <type_traits>

namespace {
using namespace rf::proxy;
static_assert(std::is_trivial<ProxyControlState>::value && std::is_standard_layout<ProxyControlState>::value,
    "controller state must remain fixed POD");
static_assert(std::is_trivial<ProxyToggleOutcome>::value && std::is_standard_layout<ProxyToggleOutcome>::value,
    "caller outcome must remain fixed POD");
static_assert(std::is_trivial<ProxyControlBackend>::value && std::is_standard_layout<ProxyControlBackend>::value,
    "callback table must remain fixed POD");
unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL proxy_control %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
struct Mock {
    ProxyControlState* state = nullptr;
    int installs[16]{}, stops[32]{};
    unsigned install_count = 0, stop_count = 0, install_used = 0, stop_used = 0;
    unsigned yield_calls = 0, unsafe_calls = 0, preset_underflows = 0, events_used = 0;
    bool pending = false;
    char events[256]{};
    void Record(char event) noexcept { if (events_used < 256) events[events_used++] = event; }
    void NeedStopRequired() noexcept { if (!state->stop_required) ++unsafe_calls; }
};
bool Final(int result) noexcept { return result == 0 || result == 1; }
int Install(void* context) noexcept {
    auto& mock = *static_cast<Mock*>(context); mock.Record('I'); mock.NeedStopRequired();
    if (mock.install_used >= mock.install_count) { ++mock.preset_underflows; return 0; }
    const int result = mock.installs[mock.install_used++]; mock.pending = !Final(result); return result;
}
int Stop(void* context) noexcept {
    auto& mock = *static_cast<Mock*>(context); mock.Record('S'); mock.NeedStopRequired();
    if (mock.stop_used >= mock.stop_count) { ++mock.preset_underflows; mock.pending = false; return 0; }
    const int result = mock.stops[mock.stop_used++]; mock.pending = !Final(result); return result;
}
void Yield(void* context) noexcept {
    auto& mock = *static_cast<Mock*>(context); mock.Record('Y'); ++mock.yield_calls;
    if (!mock.pending || !mock.state->stop_required || mock.state->phase != ProxyPhase::Recovering)
        ++mock.unsafe_calls;
}
void ReportAfterReturn(Mock& mock, const ProxyToggleOutcome& out) {
    CHECK(out.safe_to_report && !mock.pending);
    mock.Record('R');
}
void UiAfterReturn(Mock& mock) {
    CHECK(!mock.pending); mock.Record('U');
}
void Events(const Mock& mock, const char* expected) {
    CHECK(mock.events_used == std::strlen(expected));
    CHECK(std::memcmp(mock.events, expected, mock.events_used) == 0);
    CHECK(mock.unsafe_calls == 0 && mock.preset_underflows == 0);
}
struct Fixture {
    ProxyControlState state{};
    Mock mock;
    ProxyControlBackend backend;
    explicit Fixture(bool initially_enabled = false) : backend{ &mock, Install, Stop, Yield } {
        InitializeProxyControl(state, initially_enabled); mock.state = &state;
    }
};
}
int main() {
    for (const bool requested : { false, true }) {
        Fixture f(requested);
        CHECK(f.state.initial_enable_requested == requested && f.state.requested_enabled == requested);
        CHECK(!f.state.stop_required && f.state.phase == ProxyPhase::AwaitingToggle);
        CHECK(f.mock.events_used == 0 && f.mock.install_used == 0);
        auto out = HandleForegroundToggle(f.state, f.backend, false);
        CHECK(!out.operation_performed && out.action == ProxyAction::None && out.safe_to_report);
        CHECK(f.mock.events_used == 0); 
        f.mock.installs[0] = 1; f.mock.install_count = 1;
        out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Install && out.initial_result == 1 && out.final_result == 1);
        CHECK(f.state.phase == ProxyPhase::Enabled && f.state.stop_required && f.state.requested_enabled);
        CHECK(f.state.initial_enable_requested == requested && out.recovery_stop_calls == 0);
        ReportAfterReturn(f.mock, out);
        f.mock.stops[0] = 1; f.mock.stop_count = 1;
        out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Stop && out.final_result == 1);
        CHECK(f.state.phase == ProxyPhase::Stopped && !f.state.stop_required && !f.state.requested_enabled);
        ReportAfterReturn(f.mock, out);
        Events(f.mock, "IRSR");
    }
    {
        Fixture f(true);
        f.mock.installs[0] = -1; f.mock.install_count = 1;
        f.mock.stops[0] = 1; f.mock.stop_count = 1;
        const auto out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Install && out.initial_result == -1 && out.final_result == 1);
        CHECK(out.recovery_stop_calls == 1 && !f.state.stop_required && f.state.phase == ProxyPhase::Stopped);
        CHECK(f.state.requested_enabled); 
        ReportAfterReturn(f.mock, out); UiAfterReturn(f.mock);
        CHECK(f.mock.yield_calls == 0 && f.mock.install_used == 1);
        Events(f.mock, "ISRU"); 
    }
    {
        Fixture f;
        f.mock.installs[0] = -1; f.mock.install_count = 1;
        f.mock.stops[0] = 0; f.mock.stops[1] = 1; f.mock.stop_count = 2;
        auto out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.initial_result == -1 && out.final_result == 0 && out.recovery_stop_calls == 1);
        CHECK(f.state.stop_required && f.state.phase == ProxyPhase::StopRequired && f.state.requested_enabled);
        ReportAfterReturn(f.mock, out);
        out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Stop && out.final_result == 1 && !f.state.stop_required);
        CHECK(f.mock.install_used == 1 && f.mock.yield_calls == 0);
        ReportAfterReturn(f.mock, out);
        Events(f.mock, "ISRSR");
    }
    {
        Fixture f;
        f.mock.installs[0] = -1; f.mock.install_count = 1;
        f.mock.stops[0] = -1; f.mock.stops[1] = -1; f.mock.stops[2] = 1; f.mock.stop_count = 3;
        const auto out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.recovery_stop_calls == 3 && out.final_result == 1 && f.mock.yield_calls == 2);
        CHECK(f.state.phase == ProxyPhase::Stopped && !f.state.stop_required);
        ReportAfterReturn(f.mock, out); UiAfterReturn(f.mock);
        Events(f.mock, "ISYSYSRU");
    }
    {
        Fixture f;
        f.mock.installs[0] = 1; f.mock.install_count = 1;
        auto out = HandleForegroundToggle(f.state, f.backend, true);
        ReportAfterReturn(f.mock, out);
        f.mock.stops[0] = -1; f.mock.stops[1] = -1; f.mock.stops[2] = 0; f.mock.stops[3] = 1; f.mock.stop_count = 4;
        out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Stop && out.initial_result == -1 && out.final_result == 0);
        CHECK(out.recovery_stop_calls == 2 && f.mock.yield_calls == 1);
        CHECK(f.state.stop_required && f.state.phase == ProxyPhase::StopRequired);
        ReportAfterReturn(f.mock, out); UiAfterReturn(f.mock);
        out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Stop && out.final_result == 1 && !f.state.stop_required);
        ReportAfterReturn(f.mock, out);
        CHECK(f.mock.install_used == 1); 
        Events(f.mock, "IRSSYSRUSR");
    }
    {
        Fixture f;
        f.mock.installs[0] = 0; f.mock.installs[1] = 1; f.mock.install_count = 2;
        f.mock.stops[0] = 0; f.mock.stops[1] = 1; f.mock.stop_count = 2;
        auto out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Install && out.final_result == 0 && f.state.stop_required);
        CHECK(f.state.phase == ProxyPhase::StopRequired); ReportAfterReturn(f.mock, out);
        out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Stop && out.final_result == 0 && f.state.stop_required);
        ReportAfterReturn(f.mock, out);
        out = HandleForegroundToggle(f.state, f.backend, false);
        CHECK(!out.operation_performed && f.state.stop_required && f.mock.install_used == 1);
        out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Stop && out.final_result == 1 && !f.state.stop_required);
        ReportAfterReturn(f.mock, out);
        out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.action == ProxyAction::Install && out.final_result == 1 && f.state.stop_required);
        ReportAfterReturn(f.mock, out);
        Events(f.mock, "IRSRSRIR");
    }
    {
        Fixture f;
        f.mock.installs[0] = 99; f.mock.install_count = 1;
        f.mock.stops[0] = -7; f.mock.stops[1] = 1; f.mock.stop_count = 2;
        const auto out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(out.initial_result == 99 && out.final_result == 1 && out.recovery_stop_calls == 2);
        CHECK(f.state.phase == ProxyPhase::Stopped && !f.state.stop_required);
        ReportAfterReturn(f.mock, out);
        Events(f.mock, "ISYSR");
    }
    for (unsigned missing = 0; missing < 3; ++missing) {
        Fixture f;
        if (missing == 0) f.backend.install = nullptr;
        if (missing == 1) f.backend.stop = nullptr;
        if (missing == 2) f.backend.kernel_yield = nullptr;
        const auto out = HandleForegroundToggle(f.state, f.backend, true);
        CHECK(!out.backend_complete && !out.operation_performed && !out.safe_to_report);
        CHECK(f.mock.events_used == 0 && f.state.phase == ProxyPhase::AwaitingToggle);
    }
    std::printf("{\"suite\":\"proxy_control\",\"checks\":%u,\"result\":\"PASS\","
        "\"game_accessed\":false,\"native_runtime_executed\":false,\"native_proxy_executed\":false}\n", checks);
    return 0;
}
