#include "rf/adapter_lifecycle.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {
using Result = rf::AdapterLifecycleResult;
using State = rf::AdapterLifecycleState;
unsigned checks = 0;
void Check(bool condition, const char* label) {
    ++checks;
    if (!condition) throw std::runtime_error(label);
}
constexpr std::uint8_t Nibble(char c) noexcept {
    return static_cast<std::uint8_t>(c <= '9' ? c - '0' : c - 'a' + 10);
}
template<std::size_t N>
constexpr std::array<std::uint8_t, (N - 1) / 2> Bytes(const char (&hex)[N]) noexcept {
    static_assert(N % 2 == 1, "hex fixture must contain complete bytes");
    std::array<std::uint8_t, (N - 1) / 2> out{};
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<std::uint8_t>((Nibble(hex[i * 2]) << 4) | Nibble(hex[i * 2 + 1]));
    return out;
}





constexpr auto consume_expected = Bytes(
    "48895c240848896c2410488974241848897c242041564883ec20488bf1488b0d3c7b000433ff4d8bf14963d8488bea48");
constexpr auto consume_observed = Bytes(
    "e9fb1879ff48896c2410488974241848897c242041564883ec20488bf1488b0d3c7b000433ff4d8bf14963d8488bea48");
constexpr auto raw_expected = Bytes("488bc841ff5210");
constexpr auto raw_observed = Bytes("488bc8e903ab4f");
static_assert(consume_expected.size() == 48 && consume_observed.size() == 48, "consume sample extent");
static_assert(raw_expected.size() == 7 && raw_observed.size() == 7, "raw sample extent");
struct Range {
    std::uint32_t rva;
    const std::uint8_t* expected;
    const std::uint8_t* observed;
    std::size_t size;
};
constexpr Range ranges[] = {
    { 0x78E700, consume_expected.data(), consume_observed.data(), consume_expected.size() },
    { 0x19954F5, raw_expected.data(), raw_observed.data(), raw_expected.size() }
};
struct Mock {
    bool select_observed[2]{ true, true };
    bool pending = false, recovery_succeeds = false, enabled = false, last_expect_installed = false;
    unsigned verify_calls = 0, prepare_calls = 0, apply_calls = 0, enable_calls = 0;
    unsigned pending_calls = 0, recover_calls = 0, event_count = 0;
    unsigned events[128]{};
    std::size_t bytes_compared = 0, first_difference = 0;
    void Event(unsigned value) noexcept { if (event_count < 128) events[event_count++] = value; }
};
bool Pending(void* context) noexcept {
    auto& m = *static_cast<Mock*>(context); ++m.pending_calls; m.Event(2); return m.pending;
}
rf::AdapterRecoveryOutcome Recover(void* context) noexcept {
    auto& m = *static_cast<Mock*>(context); ++m.recover_calls; m.Event(3);
    if (!m.recovery_succeeds) return { Result::Failed, true };
    m.pending = false;
    return { Result::Ok, false };
}
rf::AdapterVerifyOutcome Verify(void* context, bool expect_installed) noexcept {
    auto& m = *static_cast<Mock*>(context); ++m.verify_calls; m.Event(4);
    m.last_expect_installed = expect_installed;
    m.bytes_compared = 0;
    
    
    
    for (std::size_t i = 0; i < 2; ++i) {
        const auto& range = ranges[i];
        const auto* selected = m.select_observed[i] ? range.observed : range.expected;
        for (std::size_t j = 0; j < range.size; ++j) {
            ++m.bytes_compared;
            if (selected[j] != range.expected[j]) {
                m.first_difference = j;
                return { Result::Conflict, range.rva, 0 };
            }
        }
    }
    return { Result::Ok, 0, 0 };
}
rf::AdapterPrepareOutcome Prepare(void* context) noexcept {
    auto& m = *static_cast<Mock*>(context); ++m.prepare_calls; m.Event(5);
    return { Result::Ok, false, 0, 0 };
}
rf::AdapterApplyOutcome Apply(void* context, bool, std::uint64_t operation_id) noexcept {
    auto& m = *static_cast<Mock*>(context); ++m.apply_calls; m.Event(6);
    
    return { operation_id, Result::Ok, true, false, 0, 0 };
}
void Enable(void* context, bool enabled) noexcept {
    auto& m = *static_cast<Mock*>(context); m.enabled = enabled; m.Event(enabled ? 7u : 1u);
    if (enabled) ++m.enable_calls;
}
void NoInstallation(const Mock& m) {
    Check(m.prepare_calls == 0 && m.apply_calls == 0 && m.enable_calls == 0,
        "conflict/recovery cannot prepare, apply or enable");
    Check(!m.enabled, "mock remains disabled");
}
void ClearDiagnostics(const rf::AdapterLifecycleSnapshot& s) {
    Check(s.failed_rva == 0 && s.system_error == 0, "old diagnostics fully cleared");
}
}

int main() {
    try {
        Mock mock;
        rf::AdapterLifecycleController controller({ &mock, Pending, Recover, Verify, Prepare, Apply, Enable });
        Check(controller.Start() == 0, "historical consume mismatch refuses start");
        auto s = controller.GetSnapshot();
        Check(s.state == State::Conflict && s.failed_rva == 0x78E700 && !s.enabled && !s.installed,
            "consume mismatch publishes exact RVA and disabled state");
        Check(mock.first_difference == 0 && mock.bytes_compared == 1,
            "consume mismatch computed from first unequal byte");
        NoInstallation(mock);
        Check(controller.Start() == 0 && mock.verify_calls == 2,
            "repeat start compares historical fixture again");
        NoInstallation(mock);

        
        mock.select_observed[0] = false;
        Check(controller.Start() == 0, "historical raw mismatch also refuses start");
        s = controller.GetSnapshot();
        Check(s.state == State::Conflict && s.failed_rva == 0x19954F5 && s.system_error == 0,
            "raw mismatch replaces prior consume diagnostic with exact RVA");
        Check(mock.first_difference == 3 && mock.bytes_compared == 52,
            "raw mismatch compares entire consume reference and first four raw bytes");
        NoInstallation(mock);

        mock.pending = true;
        const auto verifies_before_recovery = mock.verify_calls;
        const auto events_before_recovery = mock.event_count;
        Check(controller.Start() == -1, "recovery failure takes precedence over signature conflict");
        s = controller.GetSnapshot();
        Check(s.state == State::Recovery && !s.enabled, "recovery status is disabled");
        ClearDiagnostics(s);
        Check(mock.verify_calls == verifies_before_recovery, "failed recovery does not verify fixtures");
        Check(mock.events[events_before_recovery] == 1 && mock.events[events_before_recovery + 1] == 2 &&
            mock.events[events_before_recovery + 2] == 3, "disable and recovery precede verification");
        NoInstallation(mock);
        Check(controller.Stop() == -1 && mock.verify_calls == verifies_before_recovery,
            "stop recovery failure also suppresses verification and clean-stop claim");
        ClearDiagnostics(controller.GetSnapshot());
        NoInstallation(mock);

        mock.select_observed[1] = false;
        mock.recovery_succeeds = true;
        Check(controller.Start() == 1, "matching reference fixtures permit mock start after recovery");
        s = controller.GetSnapshot();
        Check(s.state == State::Installed && s.prepared && s.installed && s.enabled &&
            s.ownership_known && !s.restart_required, "mock started snapshot consistent");
        ClearDiagnostics(s);
        Check(mock.bytes_compared == 55 && !mock.last_expect_installed,
            "matching preflight compares both complete fixed ranges");
        Check(mock.prepare_calls == 1 && mock.apply_calls == 1 && mock.enable_calls == 1,
            "only matching fixture reaches each mock setup callback");
        Check(controller.Start() == 1 && mock.last_expect_installed,
            "repeat mock start verifies expected installed state");
        Check(mock.prepare_calls == 1 && mock.apply_calls == 1, "repeat start does not reinstall");
        Check(controller.Stop() == 1, "mock stop succeeds");
        s = controller.GetSnapshot();
        Check(s.state == State::Stopped && !s.enabled && !s.installed && s.prepared,
            "mock stopped snapshot retains preparation only");
        ClearDiagnostics(s);
        Check(controller.Stop() == 1 && mock.apply_calls == 2, "repeat mock stop does not apply again");
        Check(consume_observed[0] == 0xE9 && raw_observed[3] == 0xE9 &&
            consume_expected[0] == 0x48 && raw_expected[3] == 0x41,
            "historical and original fixtures remain immutable");

        std::cout << "{\"suite\":\"adapter_preflight\",\"result\":\"PASS\",\"checks\":" << checks
            << ",\"fixture_source\":\"evidence/game_signatures_memory_20261015.json\","
            << "\"historical_fixed_ranges\":2,\"whole_image_verified\":false,"
            << "\"game_accessed\":false,\"native_backend_executed\":false,\"live_validated\":false}\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "{\"suite\":\"adapter_preflight\",\"result\":\"FAIL\",\"checks\":" << checks
            << "}: " << e.what() << '\n';
        return 1;
    }
}
