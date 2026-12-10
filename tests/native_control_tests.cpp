#define BS_BUILD_DLL
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game_control_test.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>




namespace {
using rf::PatchResult;
unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL native_control %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
FixedExperimental runtime_fixture{}; 
HANDLE verify_entered=nullptr,release_verify=nullptr;
int concurrent_install_result=-2;
DWORD WINAPI ConcurrentInstall(void*) { concurrent_install_result=BsGameInstall();return 0; }
struct Mock {
    bool pending = false, recover_ok = true, recovery_keeps_pending = false;
    bool verify_ok = true, prepare_ok = true, retained = false;
    bool committed = true, apply_pending = false, stale_id = false, invalid_enum = false;
    bool last_expect_installed = false, last_desired_installed = false, last_verify_enabled = false;
    u32 verify_rva = 0x78E700, verify_error = ERROR_INVALID_DATA, prepare_error = ERROR_NOT_ENOUGH_MEMORY;
    PatchResult result = PatchResult::Ok;
    PatchResult recovery_failure = PatchResult::ThreadFailure;
    unsigned pending_calls = 0, recover_calls = 0, verify_calls = 0, prepare_calls = 0, apply_calls = 0;
    unsigned callbacks_saw_enabled = 0;
    void RequireDisabled() noexcept { if (runtime_fixture.basic.enabled) ++callbacks_saw_enabled; }
} mock;
bool Pending(void*) noexcept { ++mock.pending_calls; return mock.pending; }
PatchResult Recover(void*) noexcept {
    ++mock.recover_calls; mock.RequireDisabled();
    mock.pending = mock.recovery_keeps_pending;
    return mock.recover_ok ? PatchResult::Ok : mock.recovery_failure;
}
bool Verify(void*, bool installed, u32* rva, u32* error) noexcept {
    ++mock.verify_calls; mock.last_expect_installed = installed;
    mock.last_verify_enabled = runtime_fixture.basic.enabled != 0;
    if(verify_entered) {
        if(!SetEvent(verify_entered) || WaitForSingleObject(release_verify,5000)!=WAIT_OBJECT_0)
            TerminateProcess(GetCurrentProcess(),97);
    }
    
    
    if (!mock.verify_ok) { *rva = mock.verify_rva; *error = mock.verify_error; }
    
    return mock.verify_ok;
}
bool Prepare(void*, bool* retained, u32* error) noexcept {
    ++mock.prepare_calls; mock.RequireDisabled();
    *retained = mock.retained;
    *error = mock.prepare_ok ? 0 : mock.prepare_error;
    return mock.prepare_ok;
}
rf::PatchOperationOutcome Apply(void*, bool installed, u64 operation_id) noexcept {
    ++mock.apply_calls; mock.RequireDisabled(); mock.last_desired_installed = installed;
    mock.pending = mock.apply_pending;
    return { mock.invalid_enum ? static_cast<PatchResult>(999) : mock.result,
        mock.committed, mock.apply_pending, mock.stale_id ? operation_id - 1 : operation_id };
}
rf::GameControlTestBackend backend{ nullptr, Pending, Recover, Verify, Prepare, Apply };
void Reset() {
    mock = Mock{};
    std::memset(&runtime_fixture, 0, sizeof(runtime_fixture));
    CHECK(rf::SetGameControlTestBackend(&backend, &runtime_fixture));
}
rf::GameControlTestSnapshot Snapshot() {
    rf::GameControlTestSnapshot out{};
    CHECK(rf::GetGameControlTestSnapshot(&out));
    return out;
}
BsGameReport SentinelReport() {
    BsGameReport report;
    std::memset(&report, 0xA5, sizeof(report)); report.size = sizeof(report);
    return report;
}
void ZeroReport(const BsGameReport& report, u32 state, u32 error = 0) {
    BsGameReport expected{}; expected.size = sizeof(expected); expected.version = 1;
    expected.state = state; expected.system_error = error;
    CHECK(std::memcmp(&report, &expected, sizeof(report)) == 0);
}
struct HoldControl {
    bool control = false, gate = false;
    volatile LONG ready = 0, release = 0, acquired = 0;
};
DWORD WINAPI HoldLocks(void* context) {
    auto& hold = *static_cast<HoldControl*>(context);
    const bool acquired = !hold.control || rf::TryAcquireGameControlTestLock();
    if (acquired && hold.gate)
        AcquireSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&runtime_fixture.gate));
    InterlockedExchange(&hold.acquired, acquired ? 1 : 0);
    InterlockedExchange(&hold.ready, 1);
    while (!InterlockedCompareExchange(&hold.release, 0, 0)) YieldProcessor();
    if (acquired && hold.gate)
        ReleaseSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&runtime_fixture.gate));
    if (acquired && hold.control) rf::ReleaseGameControlTestLock();
    return 0;
}
HANDLE BeginHold(HoldControl& hold) {
    HANDLE thread = CreateThread(nullptr, 0, HoldLocks, &hold, 0, nullptr);
    CHECK(thread != nullptr);
    const auto deadline = GetTickCount64() + 5000;
    while (!InterlockedCompareExchange(&hold.ready, 0, 0) && GetTickCount64() < deadline) Sleep(0);
    const bool acquired = InterlockedCompareExchange(&hold.ready, 0, 0) &&
        InterlockedCompareExchange(&hold.acquired, 0, 0);
    if (!acquired) {
        InterlockedExchange(&hold.release, 1); WaitForSingleObject(thread, 5000); CloseHandle(thread);
        CHECK(acquired);
    }
    return thread;
}
void EndHold(HANDLE thread, HoldControl& hold) {
    InterlockedExchange(&hold.release, 1);
    CHECK(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0);
    CHECK(CloseHandle(thread));
}
}

int main() {
    Reset();
    CHECK(BsGameConfigurePolicy(8)==0);
    CHECK(BsGameConfigurePolicy(0)==1 && BsGameConfigurePolicy(7)==1);
    CHECK(BsGameInstall() == 1);
    CHECK(BsGameConfigurePolicy(0)==1); 
    auto state = Snapshot();
    CHECK(state.installed && state.prepared && state.ownership_known && !state.restart_required &&
        state.state == BS_GAME_INSTALLED && runtime_fixture.basic.enabled == 1);
    CHECK(mock.prepare_calls == 1 && mock.apply_calls == 1 && !mock.last_expect_installed);
    CHECK(BsGameInstall() == 1 && mock.last_expect_installed);
    CHECK(mock.prepare_calls == 1 && mock.apply_calls == 1);
    mock.verify_ok = false;
    CHECK(BsGameInstall() == 0);
    state = Snapshot();
    CHECK(state.installed && state.state == BS_GAME_CONFLICT && state.failed_rva == mock.verify_rva &&
        state.system_error == mock.verify_error && runtime_fixture.basic.enabled == 0 && !mock.last_verify_enabled);
    CHECK(mock.prepare_calls == 1 && mock.apply_calls == 1);
    mock.verify_ok = true;
    CHECK(BsGameInstall() == 1);
    state = Snapshot();
    CHECK(state.state == BS_GAME_INSTALLED && !state.failed_rva && !state.system_error &&
        runtime_fixture.basic.enabled == 1);
    CHECK(mock.prepare_calls == 1 && mock.apply_calls == 1);
    CHECK(BsGameStop() == 1 && mock.apply_calls == 2 && !mock.last_desired_installed);
    CHECK(BsGameConfigurePolicy(0)==0); 
    CHECK(BsGameStop() == 1 && mock.apply_calls == 2);
    state = Snapshot();
    CHECK(!state.installed && state.prepared && state.state == BS_GAME_STOPPED && runtime_fixture.basic.enabled == 0);
    CHECK(mock.callbacks_saw_enabled == 0);

    
    Reset(); CHECK(BsGameInstall() == 1);
    runtime_fixture.seen = 111; runtime_fixture.dropped = 222; runtime_fixture.modified = 333;
    runtime_fixture.unavailable = 444; runtime_fixture.ingress_seen = 555; runtime_fixture.ingress_dropped = 666;
    mock.verify_ok = false;
    CHECK(BsGameInstall() == 0); 
    mock.verify_ok = true;
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&runtime_fixture.basic.enabled), 1);
    mock.pending = true; mock.recover_ok = false; mock.recovery_keeps_pending = true;
    HoldControl both; both.control = true; both.gate = true;
    HANDLE holder = BeginHold(both);
    const auto lock_attempts = rf::GameControlTestLockAttempts();
    const auto verify_calls = mock.verify_calls, prepare_calls = mock.prepare_calls, apply_calls = mock.apply_calls;
    auto report = SentinelReport();
    const auto started = GetTickCount64();
    const int pending_probe = BsGameProbe(&report);
    const int pending_start = BsGameInstall();
    const int pending_stop = BsGameStop();
    const auto elapsed = GetTickCount64() - started;
    const auto after_attempts = rf::GameControlTestLockAttempts();
    EndHold(holder, both);
    CHECK(pending_probe == -1 && pending_start == -1 && pending_stop == -1 && elapsed < 2000);
    CHECK(after_attempts == lock_attempts);
    ZeroReport(report, BS_GAME_RECOVERY);
    CHECK(runtime_fixture.basic.enabled == 0 && mock.recover_calls == 2);
    CHECK(mock.verify_calls == verify_calls && mock.prepare_calls == prepare_calls && mock.apply_calls == apply_calls);
    CHECK(mock.callbacks_saw_enabled == 0);
    mock.recover_ok = true; mock.recovery_keeps_pending = false;
    CHECK(BsGameStop() == 1);

    
    Reset(); CHECK(BsGameInstall() == 1);
    HoldControl control_only; control_only.control = true;
    holder = BeginHold(control_only);
    const auto busy_verifies = mock.verify_calls, busy_applies = mock.apply_calls;
    report = SentinelReport();
    const auto busy_started = GetTickCount64();
    const int busy_start = BsGameInstall(), busy_stop = BsGameStop(), busy_probe = BsGameProbe(&report);
    const auto busy_elapsed = GetTickCount64() - busy_started;
    EndHold(holder, control_only);
    CHECK(busy_start == 0 && busy_stop == 0 && busy_probe == 0 && busy_elapsed < 2000);
    ZeroReport(report, BS_GAME_ERROR, ERROR_BUSY);
    CHECK(mock.verify_calls == busy_verifies && mock.apply_calls == busy_applies && runtime_fixture.basic.enabled == 0);
    CHECK(BsGameStop() == 1);

    
    Reset(); CHECK(BsGameInstall() == 1);
    HoldControl gate_only; gate_only.gate = true;
    holder = BeginHold(gate_only);
    report = SentinelReport();
    const auto gate_started = GetTickCount64();
    const int gate_probe = BsGameProbe(&report);
    const auto gate_elapsed = GetTickCount64() - gate_started;
    EndHold(holder, gate_only);
    CHECK(gate_probe == 0 && gate_elapsed < 2000 && report.state == BS_GAME_ERROR && report.system_error == ERROR_BUSY);
    CHECK(report.size == sizeof(report) && report.version == 1 && report.enabled == 0 && report.live_validated == 0 &&
        report.seen == 0 && report.dropped == 0 && report.modified == 0 && report.unavailable == 0 &&
        report.ingress_seen == 0 && report.ingress_dropped == 0);
    CHECK(BsGameStop() == 1);

    Reset(); mock.prepare_ok = false; mock.retained = true;
    CHECK(BsGameInstall() == 0);
    state = Snapshot();
    CHECK(!state.installed && !state.prepared && state.ownership_known && state.restart_required &&
        state.state == BS_GAME_ERROR && state.system_error == ERROR_NOT_ENOUGH_MEMORY);
    CHECK(mock.prepare_calls == 1 && mock.apply_calls == 0);
    mock.prepare_ok = true;
    CHECK(BsGameInstall() == 0 && mock.verify_calls == 1 && mock.prepare_calls == 1 && mock.apply_calls == 0);
    CHECK(BsGameStop() == 1);
    state = Snapshot();
    CHECK(state.state == BS_GAME_STOPPED && state.restart_required && state.ownership_known);
    CHECK(BsGameInstall() == 0 && mock.prepare_calls == 1 && mock.apply_calls == 0);

    
    for (const bool uninstall : { false, true }) {
        for (const bool invalid_enum : { false, true }) {
            for (const bool pending : { false, true }) {
                Reset();
                if (uninstall) CHECK(BsGameInstall() == 1);
                mock.stale_id = !invalid_enum; mock.invalid_enum = invalid_enum; mock.apply_pending = pending;
                CHECK((uninstall ? BsGameStop() : BsGameInstall()) == (pending ? -1 : 0));
                state = Snapshot();
                CHECK(!state.ownership_known && state.restart_required && state.installed == uninstall &&
                    state.state == static_cast<u32>(pending ? BS_GAME_RECOVERY : BS_GAME_ERROR) && runtime_fixture.basic.enabled == 0);
                const auto verifies = mock.verify_calls, preparations = mock.prepare_calls, applies = mock.apply_calls;
                mock.stale_id = false; mock.invalid_enum = false; mock.apply_pending = false;
                mock.recover_ok = true; mock.recovery_keeps_pending = false;
                CHECK(BsGameInstall() == 0 && BsGameStop() == 0);
                state = Snapshot();
                CHECK(!state.ownership_known && state.restart_required && state.state == BS_GAME_ERROR &&
                    runtime_fixture.basic.enabled == 0);
                CHECK(mock.verify_calls == verifies && mock.prepare_calls == preparations && mock.apply_calls == applies);
                CHECK(mock.callbacks_saw_enabled == 0);
            }
        }
    }
    
    for (const bool uninstall : { false, true }) {
        for (const bool committed : { false, true }) {
            Reset();
            if (uninstall) CHECK(BsGameInstall() == 1);
            mock.result = PatchResult::RollbackFailure; mock.committed = committed; mock.apply_pending = true;
            CHECK((uninstall ? BsGameStop() : BsGameInstall()) == -1);
            state = Snapshot();
            CHECK(state.ownership_known && state.installed == (committed ? !uninstall : uninstall) &&
                state.state == BS_GAME_RECOVERY && runtime_fixture.basic.enabled == 0);
            const auto attempts = rf::GameControlTestLockAttempts();
            const auto verifies = mock.verify_calls, preparations = mock.prepare_calls, applies = mock.apply_calls;
            mock.recover_ok = false; mock.recovery_keeps_pending = true;
            CHECK((uninstall ? BsGameStop() : BsGameInstall()) == -1);
            CHECK(rf::GameControlTestLockAttempts() == attempts);
            CHECK(mock.verify_calls == verifies && mock.prepare_calls == preparations && mock.apply_calls == applies);
            mock.recover_ok = true; mock.recovery_keeps_pending = false;
            mock.result = PatchResult::Ok; mock.committed = true; mock.apply_pending = false;
            CHECK((uninstall ? BsGameStop() : BsGameInstall()) == 1);
            state = Snapshot();
            CHECK(state.ownership_known && state.installed == !uninstall &&
                state.state == static_cast<u32>(uninstall ? BS_GAME_STOPPED : BS_GAME_INSTALLED));
            CHECK(mock.apply_calls == applies + (committed ? 0u : 1u) && mock.prepare_calls == preparations);
            CHECK(mock.callbacks_saw_enabled == 0);
        }
    }
    
    
    for (const bool stop_operation : { false, true }) {
        for (const auto recovery_failure : { PatchResult::ThreadFailure, PatchResult::WriteFailure }) {
            Reset(); CHECK(BsGameInstall() == 1);
            mock.verify_ok = false;
            CHECK(BsGameInstall() == 0); 
            mock.verify_ok = true;
            runtime_fixture.seen = 987; runtime_fixture.dropped = 654;
            InterlockedExchange(reinterpret_cast<volatile LONG*>(&runtime_fixture.basic.enabled), 1);
            mock.pending = true; mock.recover_ok = false; mock.recovery_keeps_pending = false;
            mock.recovery_failure = recovery_failure;
            HoldControl held; held.control = true; held.gate = true;
            holder = BeginHold(held);
            const auto attempts = rf::GameControlTestLockAttempts();
            const auto verifies = mock.verify_calls, preparations = mock.prepare_calls, applies = mock.apply_calls;
            const int refused = stop_operation ? BsGameStop() : BsGameInstall();
            report = SentinelReport();
            const int recovery_error_probe = BsGameProbe(&report);
            auto repeated_report = SentinelReport();
            const int repeated_probe = BsGameProbe(&repeated_report);
            const auto attempts_after = rf::GameControlTestLockAttempts();
            EndHold(holder, held);
            CHECK(refused == 0 && !mock.pending && mock.recover_calls == 1);
            CHECK(attempts_after == attempts);
            CHECK(mock.verify_calls == verifies && mock.prepare_calls == preparations && mock.apply_calls == applies);
            CHECK(recovery_error_probe == 0 && repeated_probe == 0 && runtime_fixture.basic.enabled == 0);
            const u32 expected_error = recovery_failure == PatchResult::ThreadFailure ? ERROR_BUSY : ERROR_INVALID_STATE;
            ZeroReport(report, BS_GAME_ERROR, expected_error);
            ZeroReport(repeated_report, BS_GAME_ERROR, expected_error);
            CHECK(mock.callbacks_saw_enabled == 0);
            mock.recover_ok = true;
            CHECK((stop_operation ? BsGameStop() : BsGameInstall()) == 1);
            report = SentinelReport();
            CHECK(BsGameProbe(&report) == 1);
            CHECK(report.state == static_cast<u32>(stop_operation ? BS_GAME_STOPPED : BS_GAME_INSTALLED) &&
                report.system_error == 0 && report.failed_rva == 0 && report.live_validated == 0);
            CHECK(runtime_fixture.basic.enabled == (stop_operation ? 0u : 1u));
        }
    }
    Reset();CHECK(BsGameInstall()==1);
    verify_entered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    release_verify=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    CHECK(verify_entered && release_verify);
    HANDLE installer=CreateThread(nullptr,0,ConcurrentInstall,nullptr,0,nullptr);
    CHECK(installer!=nullptr);
    CHECK(WaitForSingleObject(verify_entered,5000)==WAIT_OBJECT_0);
    
    
    CHECK(BsGameStop()==0 && runtime_fixture.basic.enabled==0);
    CHECK(SetEvent(release_verify));
    CHECK(WaitForSingleObject(installer,5000)==WAIT_OBJECT_0);
    CHECK(concurrent_install_result==0 && runtime_fixture.basic.enabled==0);
    CHECK(CloseHandle(installer));CHECK(CloseHandle(verify_entered));CHECK(CloseHandle(release_verify));
    verify_entered=release_verify=nullptr;
    CHECK(BsGameStop()==1);
    Reset();
    CHECK(BsGameProbe(nullptr) == 0);
    report = SentinelReport(); report.size = 0;
    CHECK(BsGameProbe(&report) == 0);
    std::printf("{\"suite\":\"native_control\",\"checks\":%u,\"result\":\"PASS\","
        "\"native_entrypoints_executed\":true,\"mock_backend_only\":true,"
        "\"game_accessed\":false,\"native_prepare_executed\":false,\"native_patch_transactions_executed\":false}\n", checks);
    return 0;
}
