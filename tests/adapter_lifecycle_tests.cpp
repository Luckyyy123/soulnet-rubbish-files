#include "rf/adapter_lifecycle.h"
#include <iostream>
#include <stdexcept>

namespace {
using Result = rf::AdapterLifecycleResult;
using State = rf::AdapterLifecycleState;
unsigned checks = 0;
void Check(bool value, const char* text) {
    ++checks;
    if (!value) throw std::runtime_error(text);
}

struct Mock {
    bool pending = false, enabled = false;
    rf::AdapterRecoveryOutcome recovery{ Result::Ok, false };
    rf::AdapterVerifyOutcome verification{ Result::Ok, 0, 0 };
    rf::AdapterPrepareOutcome preparation{ Result::Ok, false, 0, 0 };
    rf::AdapterApplyOutcome application{ 0, Result::Ok, true, false, 0, 0 };
    bool stale_id = false;
    bool override_pending_after_apply = false, pending_after_apply = false;
    unsigned pending_calls = 0, recovery_calls = 0, verify_calls = 0, prepare_calls = 0;
    unsigned apply_calls = 0, enable_calls = 0, disable_calls = 0, events_used = 0;
    unsigned events[256]{};
    bool expected[32]{}, desired[32]{};
    std::uint64_t ids[32]{};
    void Event(unsigned n) noexcept { if (events_used < 256) events[events_used++] = n; }
};
bool Pending(void* p) noexcept {
    auto& m = *static_cast<Mock*>(p); ++m.pending_calls; m.Event(2); return m.pending;
}
rf::AdapterRecoveryOutcome Recover(void* p) noexcept {
    auto& m = *static_cast<Mock*>(p); ++m.recovery_calls; m.Event(3);
    m.pending = m.recovery.recovery_pending; return m.recovery;
}
rf::AdapterVerifyOutcome Verify(void* p, bool expected) noexcept {
    auto& m = *static_cast<Mock*>(p); m.Event(4);
    if (m.verify_calls < 32) m.expected[m.verify_calls] = expected;
    ++m.verify_calls; return m.verification;
}
rf::AdapterPrepareOutcome Prepare(void* p) noexcept {
    auto& m = *static_cast<Mock*>(p); ++m.prepare_calls; m.Event(5); return m.preparation;
}
rf::AdapterApplyOutcome Apply(void* p, bool desired, std::uint64_t id) noexcept {
    auto& m = *static_cast<Mock*>(p); m.Event(6);
    if (m.apply_calls < 32) { m.desired[m.apply_calls] = desired; m.ids[m.apply_calls] = id; }
    ++m.apply_calls;
    auto outcome = m.application;
    outcome.operation_id = m.stale_id ? id - 1 : id;
    m.pending = m.override_pending_after_apply ? m.pending_after_apply : outcome.recovery_pending;
    return outcome;
}
void Enable(void* p, bool enabled) noexcept {
    auto& m = *static_cast<Mock*>(p); m.enabled = enabled;
    if (enabled) { ++m.enable_calls; m.Event(7); }
    else { ++m.disable_calls; m.Event(1); }
}
rf::AdapterLifecycleBackend Backend(Mock& m) noexcept {
    return { &m, Pending, Recover, Verify, Prepare, Apply, Enable };
}
struct Fixture {
    Mock mock;
    rf::AdapterLifecycleController controller;
    Fixture() noexcept : controller(Backend(mock)) {}
};
void Disabled(const Fixture& f, State state) {
    const auto s = f.controller.GetSnapshot();
    Check(!s.enabled && !f.mock.enabled, "failure/stopped snapshot and backend disabled");
    Check(s.state == state, "failure/stopped state");
}
void RecoveryIsClean(const Fixture& f) {
    Disabled(f, State::Recovery);
    const auto s = f.controller.GetSnapshot();
    Check(s.failed_rva == 0 && s.system_error == 0, "recovery has fresh zero diagnostics");
}
}

int main() {
    try {
        {
            Fixture f;
            auto s = f.controller.GetSnapshot();
            Check(s.state == State::Cold && !s.prepared && !s.installed && !s.enabled &&
                s.ownership_known && !s.restart_required && !s.failed_rva && !s.system_error,
                "initial complete snapshot");
            Check(f.controller.Start() == 1, "first start");
            s = f.controller.GetSnapshot();
            Check(s.prepared && s.installed && s.enabled && s.state == State::Installed, "started ownership");
            Check(f.mock.events_used == 6 && f.mock.events[0] == 1 && f.mock.events[1] == 2 &&
                f.mock.events[2] == 4 && f.mock.events[3] == 5 && f.mock.events[4] == 6 &&
                f.mock.events[5] == 7, "disable/recovery preflight/verify/prepare/apply/enable ordering");
            Check(f.controller.Start() == 1, "repeat start");
            Check(f.mock.verify_calls == 2 && !f.mock.expected[0] && f.mock.expected[1] &&
                f.mock.prepare_calls == 1 && f.mock.apply_calls == 1, "repeat start verifies installed only");
            Check(f.controller.Stop() == 1, "first stop");
            Disabled(f, State::Stopped);
            s = f.controller.GetSnapshot();
            Check(s.prepared && !s.installed, "stop retains preparation only");
            Check(f.mock.apply_calls == 2 && f.mock.desired[0] && !f.mock.desired[1] &&
                f.mock.ids[0] == 1 && f.mock.ids[1] == 2, "monotonic operation identity and target");
            Check(f.controller.Stop() == 1 && f.mock.apply_calls == 2, "repeat stop skips apply");
            Check(f.controller.Start() == 1 && f.mock.prepare_calls == 1 && f.mock.ids[2] == 3,
                "restart reuses retained preparation with new operation id");
        }
        {
            Fixture f;
            f.mock.verification = { Result::Conflict, 0x1234, 17 };
            Check(f.controller.Start() == 0, "signature conflict refuses start");
            Disabled(f, State::Conflict);
            Check(f.mock.prepare_calls == 0 && f.mock.apply_calls == 0 && f.mock.enable_calls == 0,
                "signature conflict cannot prepare/apply/enable");
            Check(f.controller.GetSnapshot().failed_rva == 0x1234, "new verification diagnostics");
            f.mock.pending = true; f.mock.recovery = { Result::Failed, true };
            Check(f.controller.Start() == -1, "recovery failure after signature conflict");
            RecoveryIsClean(f);
            Check(f.mock.verify_calls == 1, "failed recovery avoids verification");
            Check(f.controller.Stop() == -1, "repeat failed recovery on stop");
            RecoveryIsClean(f);
            Check(f.mock.verify_calls == 1 && f.mock.prepare_calls == 0 && f.mock.apply_calls == 0,
                "repeated failed recovery suppresses normal callbacks");
        }
        {
            Fixture f;
            f.mock.preparation = { Result::Failed, true, 0x77, 33 };
            Check(f.controller.Start() == 0, "retained preparation failure");
            Disabled(f, State::Error);
            auto s = f.controller.GetSnapshot();
            Check(s.restart_required && !s.prepared && !s.installed && s.system_error == 33,
                "restart-required preparation explicit");
            f.mock.preparation = { Result::Ok, false, 0, 0 };
            Check(f.controller.Start() == 0 && f.mock.prepare_calls == 1 && f.mock.verify_calls == 1 &&
                f.mock.apply_calls == 0, "restart latch blocks automatic retry");
            s = f.controller.GetSnapshot();
            Check(s.restart_required && !s.failed_rva && !s.system_error, "latched refusal clears old diagnostics");
            Check(f.controller.Stop() == 1 && f.controller.GetSnapshot().restart_required,
                "stop remains available without clearing restart requirement");
            f.mock.pending = true; f.mock.recovery = { Result::Failed, true };
            Check(f.controller.Start() == -1 && f.mock.recovery_calls == 1,
                "restart latch never skips recovery preflight");
            RecoveryIsClean(f);
        }
        {
            Fixture f;
            f.mock.preparation = { Result::Failed, false, 0x88, 19 };
            Check(f.controller.Start() == 0 && !f.controller.GetSnapshot().restart_required,
                "retryable preparation failure");
            f.mock.preparation = { Result::Ok, false, 0, 0 };
            Check(f.controller.Start() == 1 && f.mock.prepare_calls == 2, "retry permitted without retained-resource latch");
            Check(!f.controller.GetSnapshot().failed_rva && !f.controller.GetSnapshot().system_error,
                "successful retry clears diagnostics");
            f.mock.verification = { Result::Conflict, 0x99, 20 };
            Check(f.controller.Start() == 0, "installed signature conflict");
            Disabled(f, State::Conflict);
            Check(f.controller.GetSnapshot().installed, "conflict retains installed ownership");
            f.mock.verification = { Result::Ok, 0, 0 };
            Check(f.controller.Start() == 1 && f.controller.GetSnapshot().state == State::Installed,
                "installed re-enable resets stale conflict state");
            Check(f.mock.apply_calls == 1 && f.mock.prepare_calls == 2, "re-enable does not repeat installation");
        }
        for (const bool uninstall : { false, true }) {
            for (const bool committed : { false, true }) {
                Fixture f;
                if (uninstall) Check(f.controller.Start() == 1, "setup installed owner");
                f.mock.application = { 0, Result::Failed, committed, true, 0xFFFF, 99 };
                const int result = uninstall ? f.controller.Stop() : f.controller.Start();
                Check(result == -1, "apply recovery pending");
                RecoveryIsClean(f);
                Check(f.controller.GetSnapshot().installed == (committed ? !uninstall : uninstall),
                    "commit owns requested state independently of returned failure");
                Check(f.controller.GetSnapshot().ownership_known,
                    "valid apply outcome retains known ownership during recovery");
                const auto verifies = f.mock.verify_calls, preparations = f.mock.prepare_calls;
                const auto applies = f.mock.apply_calls;
                f.mock.recovery = { Result::Failed, true };
                const auto event_start = f.mock.events_used;
                Check((uninstall ? f.controller.Stop() : f.controller.Start()) == -1,
                    "pending transaction recovery failure");
                Check(f.mock.events[event_start] == 1 && f.mock.events[event_start + 1] == 2 &&
                    f.mock.events[event_start + 2] == 3,
                    "disable precedes pending check and recovery, including stop");
                RecoveryIsClean(f);
                Check(f.mock.verify_calls == verifies && f.mock.prepare_calls == preparations &&
                    f.mock.apply_calls == applies, "recovery failure avoids normal callbacks");
                Check(f.controller.GetSnapshot().installed == (committed ? !uninstall : uninstall),
                    "recovery failure retains saved committed state");
                f.mock.recovery = { Result::Ok, false };
                f.mock.application = { 0, Result::Ok, true, false, 0, 0 };
                Check((uninstall ? f.controller.Stop() : f.controller.Start()) == 1,
                    "recovery success followed by requested operation");
                Check(f.controller.GetSnapshot().installed == !uninstall,
                    "recovery retry converges to desired ownership");
                Check(f.mock.apply_calls == applies + (committed ? 0u : 1u),
                    "committed transaction is not reapplied after recovery");
                Check(f.mock.prepare_calls == preparations, "recovery retry retains preparation");
            }
        }
        for (const bool uninstall : { false, true }) {
            Fixture f;
            if (uninstall) Check(f.controller.Start() == 1, "setup normal failure owner");
            f.mock.application = { 0, Result::Failed, false, false, 0x55, 13 };
            Check((uninstall ? f.controller.Stop() : f.controller.Start()) == 0, "normal apply failure");
            Disabled(f, State::Error);
            Check(f.controller.GetSnapshot().installed == uninstall, "uncommitted failure retains ownership");
            Check(f.controller.GetSnapshot().failed_rva == 0x55 &&
                f.controller.GetSnapshot().system_error == 13, "normal apply diagnostics preserved");
            f.mock.application = { 0, Result::Conflict, false, false, 0x66, 23 };
            Check((uninstall ? f.controller.Stop() : f.controller.Start()) == 0, "apply conflict refuses operation");
            Disabled(f, State::Conflict);
            Check(f.controller.GetSnapshot().installed == uninstall, "apply conflict retains ownership");
            f.mock.stale_id = true; f.mock.application.committed = true;
            Check((uninstall ? f.controller.Stop() : f.controller.Start()) == 0, "stale operation response rejected");
            Disabled(f, State::Error);
            Check(f.controller.GetSnapshot().installed == uninstall && !f.controller.GetSnapshot().failed_rva &&
                !f.controller.GetSnapshot().system_error, "stale response contributes no ownership or diagnostics");
            Check(!f.controller.GetSnapshot().ownership_known && f.controller.GetSnapshot().restart_required,
                "stale operation permanently latches unknown ownership and restart");
        }
        for (const bool uninstall : { false, true }) {
            for (const bool invalid_enum : { false, true }) {
                for (const bool pending : { false, true }) {
                    Fixture f;
                    if (uninstall) Check(f.controller.Start() == 1, "setup unknown-ownership uninstall");
                    f.mock.stale_id = !invalid_enum;
                    f.mock.application = { 0, invalid_enum ? static_cast<Result>(999) : Result::Ok,
                        true, !pending, 0xDEAD, 0xBEEF };
                    
                    
                    f.mock.override_pending_after_apply = true;
                    f.mock.pending_after_apply = pending;
                    const auto pending_calls = f.mock.pending_calls;
                    const auto enabled_calls = f.mock.enable_calls;
                    Check((uninstall ? f.controller.Stop() : f.controller.Start()) == (pending ? -1 : 0),
                        "untrusted response return reflects fresh recovery flag");
                    Disabled(f, pending ? State::Recovery : State::Error);
                    auto s = f.controller.GetSnapshot();
                    Check(!s.ownership_known && s.restart_required && s.installed == uninstall,
                        "untrusted commit never changes last known flag or claims ownership");
                    Check(s.failed_rva == 0 && s.system_error == 0, "untrusted response diagnostics discarded");
                    Check(f.mock.pending_calls == pending_calls + 2,
                        "untrusted response triggers second fresh pending-recovery query");
                    const auto verifies = f.mock.verify_calls, preparations = f.mock.prepare_calls;
                    const auto applies = f.mock.apply_calls;
                    f.mock.stale_id = false;
                    f.mock.application = { 0, Result::Ok, true, false, 0, 0 };
                    f.mock.recovery = { Result::Ok, false };
                    Check(f.controller.Start() == 0, "recovered unknown owner still refuses start");
                    Disabled(f, State::Error);
                    Check(f.mock.recovery_calls == (pending ? 1u : 0u),
                        "recovery precedes unknown-ownership refusal");
                    Check(f.controller.Stop() == 0, "unknown owner cannot claim clean stop");
                    Disabled(f, State::Error);
                    s = f.controller.GetSnapshot();
                    Check(!s.ownership_known && s.restart_required && s.installed == uninstall,
                        "unknown ownership and restart persist across both operations");
                    Check(f.mock.verify_calls == verifies && f.mock.prepare_calls == preparations &&
                        f.mock.apply_calls == applies && f.mock.enable_calls == enabled_calls,
                        "unknown ownership blocks verify/prepare/apply and enable true");
                    f.mock.pending = true; f.mock.recovery = { Result::Failed, true };
                    Check(f.controller.Stop() == -1, "unknown owner must still attempt pending recovery");
                    RecoveryIsClean(f);
                    f.mock.recovery = { Result::Ok, false };
                    Check(f.controller.Stop() == 0, "recovery cannot make unknown ownership cleanly stopped");
                    Disabled(f, State::Error);
                }
            }
        }
        {
            Fixture f;
            f.mock.application = { 0, Result::Ok, false, false, 0, 0 };
            Check(f.controller.Start() == 0, "Ok without committed rejected");
            Disabled(f, State::Error);
            Check(!f.controller.GetSnapshot().installed, "inconsistent success cannot gain ownership");
            f.mock.application = { 0, Result::Ok, true, false, 0, 0 }; f.mock.stale_id = true;
            Check(f.controller.Start() == 0 && !f.controller.GetSnapshot().installed,
                "stale committed success cannot gain ownership");
        }
        {
            Fixture f;
            f.mock.pending = true; f.mock.recovery = { Result::Ok, true };
            Check(f.controller.Start() == -1 && f.mock.verify_calls == 0,
                "Ok recovery with pending journal is still blocked");
            RecoveryIsClean(f);
        }
        
        
        for (unsigned missing = 0; missing < 6; ++missing) {
            Mock m; auto backend = Backend(m);
            switch (missing) {
            case 0: backend.pending_recovery = nullptr; break;
            case 1: backend.recover = nullptr; break;
            case 2: backend.verify = nullptr; break;
            case 3: backend.prepare = nullptr; break;
            case 4: backend.apply = nullptr; break;
            case 5: backend.set_enabled = nullptr; break;
            }
            rf::AdapterLifecycleController controller(backend);
            Check(controller.Start() == 0 && controller.Stop() == 0, "incomplete backend rejects both operations");
            const auto s = controller.GetSnapshot();
            Check(s.state == State::Error && !s.installed && !s.enabled && !s.failed_rva && !s.system_error,
                "missing backend outputs complete disabled snapshot");
            Check(m.events_used == 0, "missing backend executes no callbacks");
        }
        std::cout << "{\"suite\":\"adapter_lifecycle\",\"result\":\"PASS\",\"checks\":"
            << checks << ",\"game_accessed\":false,\"native_backend_executed\":false}\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "{\"suite\":\"adapter_lifecycle\",\"result\":\"FAIL\",\"checks\":"
            << checks << "}: " << e.what() << '\n';
        return 1;
    }
}
