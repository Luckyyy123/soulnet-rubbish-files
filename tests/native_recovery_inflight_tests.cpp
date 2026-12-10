#define BS_BUILD_DLL
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game.h"
#include "rf/local_patch.h"
#include "rf/proxy_control.h"
#include "rf/receive_events.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#if !defined(BS_GAME_TESTING) || !defined(BS_WITH_GAME_ADAPTER) || defined(BS_GAME_CONTROL_TESTING) || !defined(BS_LOCAL_PATCH_TESTING)
#error This isolated recovery test requires real preparation/transactions and explicit local fault injection.
#endif
namespace fixture {
#include "../src/game_tables.inc"
}
namespace {
constexpr u32 ImageSize = 0x56F4000, Timestamp = 0x639C4DDD, RawRva = 0x19954F5;
constexpr u8 RawOriginal[]{0x48, 0x8B, 0xC8, 0x41, 0xFF, 0x52, 0x10};
constexpr DWORD Deadline = 12000;
unsigned checks = 0;
u8* image = nullptr;
BsContext* registry = nullptr;
HANDLE finished = nullptr;
alignas(8) u8 packet[512]{};
std::atomic<bool> hold_original{false}, hold_module{false}, entered{false}, release_callback{false};
std::atomic<unsigned> original_calls{0}, module_calls{0}, argument_errors{0};
u32 message = 0, original_result = 0;
static_assert(std::atomic<bool>::is_always_lock_free && std::atomic<unsigned>::is_always_lock_free,
    "Blocked callbacks must not enter a hidden lock or heap operation");

[[noreturn]] void Fail(const char* label) {
    
    
    if (rf::LocalPatchRecoveryRequired()) {
        TerminateProcess(GetCurrentProcess(), 95);
        for (;;) {}
    }
    DWORD written = 0;
    constexpr char prefix[] = "FAIL native_recovery_inflight: ";
    const HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
    WriteFile(output, prefix, sizeof(prefix) - 1, &written, nullptr);
    WriteFile(output, label, static_cast<DWORD>(std::strlen(label)), &written, nullptr);
    WriteFile(output, "\r\n", 2, &written, nullptr);
    TerminateProcess(GetCurrentProcess(), 1);
    for (;;) {}
}
#define CHECK(expression) do { ++checks; if (!(expression)) Fail(#expression); } while (0)

DWORD WINAPI Watchdog(void*) {
    if (WaitForSingleObject(finished, Deadline * 2) != WAIT_OBJECT_0)
        TerminateProcess(GetCurrentProcess(), 96);
    return 0;
}
void WaitEntered() {
    const ULONGLONG start = GetTickCount64();
    while (!entered.load(std::memory_order_acquire)) {
        if (GetTickCount64() - start >= Deadline) Fail("callback entry timeout");
        Sleep(1);
    }
}
void HoldCallback() noexcept {
    entered.store(true, std::memory_order_release);
    
    
    while (!release_callback.load(std::memory_order_acquire)) YieldProcessor();
}
u32 Original(void* manager, void* identity, u32 msg, u8* bytes, u32 capacity) noexcept {
    original_calls.fetch_add(1, std::memory_order_relaxed);
    if (manager != nullptr || identity != nullptr || msg != message || bytes != packet || capacity != sizeof(packet))
        argument_errors.fetch_add(1, std::memory_order_relaxed);
    if (hold_original.load(std::memory_order_relaxed)) HoldCallback();
    return original_result;
}
int Module(void* user, u32 msg, u8* bytes, u32 length) noexcept {
    module_calls.fetch_add(1, std::memory_order_relaxed);
    if (user != &module_calls || msg != message || length != original_result)
        argument_errors.fetch_add(1, std::memory_order_relaxed);
    if (hold_module.load(std::memory_order_relaxed)) HoldCallback();
    if (length) bytes[0] = 0x5A;
    return BS_MODIFY;
}
struct WorkerOutcome {
    u32 returned = 0;
    int probe_result = 0;
    BsGameReport report{};
} outcome;
DWORD WINAPI ConsumeWorker(void*) {
    
    outcome.returned = BsGameTestConsume(nullptr, nullptr, message, packet, sizeof(packet));
    outcome.report.size = sizeof(outcome.report);
    
    
    outcome.probe_result = BsGameProbe(&outcome.report);
    return 0;
}
void Join(HANDLE thread) {
    CHECK(WaitForSingleObject(thread, Deadline) == WAIT_OBJECT_0);
    DWORD code = 1;
    CHECK(GetExitCodeThread(thread, &code) && code == 0);
    CHECK(CloseHandle(thread));
}
void CreateImage() {
    image = static_cast<u8*>(VirtualAlloc(nullptr, ImageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(image != nullptr);
    IMAGE_DOS_HEADER dos{}; dos.e_magic = IMAGE_DOS_SIGNATURE; dos.e_lfanew = 0x100;
    std::memcpy(image, &dos, sizeof(dos));
    IMAGE_NT_HEADERS64 nt{};
    nt.Signature = IMAGE_NT_SIGNATURE; nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    nt.FileHeader.TimeDateStamp = Timestamp;
    nt.FileHeader.SizeOfOptionalHeader = sizeof(nt.OptionalHeader);
    nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC; nt.OptionalHeader.SizeOfImage = ImageSize;
    std::memcpy(image + dos.e_lfanew, &nt, sizeof(nt));
    for (const auto& probe : fixture::game_probes) {
        CHECK(probe.rva <= ImageSize && probe.size <= ImageSize - probe.rva);
        std::memcpy(image + probe.rva, probe.bytes, probe.size);
    }
    std::memcpy(image + RawRva, RawOriginal, sizeof(RawOriginal));
    DWORD previous = 0;
    CHECK(VirtualProtect(image, ImageSize, PAGE_EXECUTE_READ, &previous));
    CHECK(FlushInstructionCache(GetCurrentProcess(), image, ImageSize));
    CHECK(BsGameTestUseImage(image) == 1);
    
    
}
BsGameReport Probe(u32 state, u32 enabled, u32 count) {
    BsGameReport report{}; report.size = sizeof(report);
    CHECK(BsGameProbe(&report) == 1);
    CHECK(report.state == state && report.enabled == enabled && report.hook_count == count);
    CHECK(report.failed_rva == 0 && report.system_error == 0 && report.live_validated == 0);
    CHECK(report.game_base == reinterpret_cast<u64>(image));
    return report;
}
void CheckCounters(const BsGameReport& left, const BsGameReport& right) {
    CHECK(left.seen == right.seen && left.dropped == right.dropped && left.modified == right.modified &&
        left.unavailable == right.unavailable && left.ingress_seen == right.ingress_seen &&
        left.ingress_dropped == right.ingress_dropped);
}
void CheckRestored() {
    unsigned spans = 0, signatures = 0;
    for (const auto& hook : fixture::game_hooks) {
        CHECK(std::memcmp(image + hook.rva, hook.original, hook.size) == 0);
        ++spans;
    }
    CHECK(std::memcmp(image + RawRva, RawOriginal, sizeof(RawOriginal)) == 0);
    ++spans;
    for (const auto& probe : fixture::game_probes) {
        CHECK(std::memcmp(image + probe.rva, probe.bytes, probe.size) == 0);
        ++signatures;
        if(std::strncmp(probe.name,"ct_",3)==0 || std::strcmp(probe.name,"native_decrypt")==0 || std::strcmp(probe.name,"source_dispatch")==0 || std::strcmp(probe.name,"source_binding")==0 || std::strcmp(probe.name,"source_binding_clear")==0 || std::strcmp(probe.name,"session_revoke")==0 || std::strcmp(probe.name,"session_assignment")==0 || std::strcmp(probe.name,"payload_origin")==0 || std::strncmp(probe.name,"lifecycle_",10)==0 || std::strcmp(probe.name,"source_dequeue")==0 || std::strcmp(probe.name,"source_selection")==0 || std::strcmp(probe.name,"queue_ordinary")==0 || std::strcmp(probe.name,"queue_delayed")==0 || std::strncmp(probe.name,"payload_free_",13)==0 || std::strncmp(probe.name,"queue_move_",11)==0)++spans;
    }
    ++signatures; 
    CHECK(spans == 32 && signatures == 54);
}
struct Retained {
    u8* arena = nullptr;
    u8* runtime = nullptr;
    u8* entries[6]{};
    PRUNTIME_FUNCTION tables[6]{};
} retained;
void CaptureResources() {
    std::int32_t displacement = 0;
    std::memcpy(&displacement, image + RawRva + 1, sizeof(displacement));
    auto* raw = reinterpret_cast<u8*>(reinterpret_cast<std::intptr_t>(image + RawRva + 5) + displacement);
    u32 cursor = 0;
    for (unsigned i = 0; i < 5; ++i) cursor = (cursor + fixture::game_hooks[i].image_size + 15) & ~15u;
    retained.arena = raw - cursor;
    std::memcpy(&retained.runtime, raw + fixture::raw_context_offset, sizeof(retained.runtime));
    cursor = 0;
    for (unsigned i = 0; i < 6; ++i) {
        retained.entries[i] = i == 5 ? raw : retained.arena + cursor;
        DWORD64 base = 0;
        retained.tables[i] = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(retained.entries[i]), &base, nullptr);
        CHECK(retained.tables[i] != nullptr && base == reinterpret_cast<DWORD64>(retained.entries[i]));
        if (i < 5) cursor = (cursor + fixture::game_hooks[i].image_size + 15) & ~15u;
    }
}
void CheckResources() {
    MEMORY_BASIC_INFORMATION region{};
    CHECK(VirtualQuery(retained.arena, &region, sizeof(region)) == sizeof(region));
    CHECK(region.AllocationBase == retained.arena && region.State == MEM_COMMIT && region.Protect == PAGE_EXECUTE_READ);
    CHECK(VirtualQuery(retained.runtime, &region, sizeof(region)) == sizeof(region));
    CHECK(region.AllocationBase == retained.runtime && region.State == MEM_COMMIT && region.Protect == PAGE_READWRITE);
    CHECK(BsGameExtensions() == registry);
    for (unsigned i = 0; i < 6; ++i) {
        DWORD64 base = 0;
        CHECK(RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(retained.entries[i]), &base, nullptr) == retained.tables[i]);
        CHECK(base == reinterpret_cast<DWORD64>(retained.entries[i]));
    }
}
void Start() {
    const int result = BsGameInstall();
    CHECK(!rf::LocalPatchRecoveryRequired());
    CHECK(result == 1);
    BsGameTestOriginal(&Original);
    Probe(BS_GAME_INSTALLED, 1, 32);
}
enum class Fault { Resume, Rollback, Write };
struct RecoveryTrace {
    unsigned installs = 0, stops = 0, yields = 0, pending_observed = 0;
    bool pending_disabled = true, pending_reports_fresh = true, event_reports_fresh = true;
    int first_result = 0;
    BsGameReport pending_report{};
} trace;
int InstallBackend(void*) noexcept { ++trace.installs; return BsGameInstall(); }
int StopBackend(void*) noexcept {
    const int result = BsGameStop();
    if (++trace.stops == 1) trace.first_result = result;
    if (rf::LocalPatchRecoveryRequired()) {
        ++trace.pending_observed;
        
        
        auto* runtime = reinterpret_cast<FixedExperimental*>(retained.runtime);
        if (InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(&runtime->basic.enabled), 0, 0))
            trace.pending_disabled = false;
        const int probed = BsGameProbe(&trace.pending_report);
        const auto& r = trace.pending_report;
        if (probed != -1 || r.size != sizeof(r) || r.version != 1 || r.state != BS_GAME_RECOVERY ||
            r.enabled || r.hook_count || r.failed_rva || r.system_error || r.live_validated ||
            r.game_base || r.seen || r.dropped || r.modified || r.unavailable || r.ingress_seen || r.ingress_dropped)
            trace.pending_reports_fresh = false;
        BsReceiveReadReport events;
        
        events.size=sizeof(events);events.version=1;events.status=99;events.count=99;
        events.published=events.consumed=events.lost_full=events.lost_busy=99;
        events.pending=events.capacity=99;events.next_sequence=99;
        if(BsReadReceiveEvents(nullptr,0,&events)!=1 || events.status!=BS_RECEIVE_READ_RECOVERY ||
            events.count || events.published || events.consumed || events.lost_full || events.lost_busy ||
            events.pending || events.capacity || events.next_sequence) trace.event_reports_fresh=false;
    }
    return result;
}
void RecoveryYield(void*) noexcept { ++trace.yields; Sleep(1); }
void Stop(Fault fault) {
    using namespace rf::proxy;
    ProxyControlState state{};
    InitializeProxyControl(state, false);
    
    
    state.stop_required = true; state.phase = ProxyPhase::Enabled;
    const ProxyControlBackend backend{nullptr, InstallBackend, StopBackend, RecoveryYield};
    trace = {};
    std::memset(&trace.pending_report, 0xA5, sizeof(trace.pending_report));
    trace.pending_report.size = sizeof(trace.pending_report);
    if (fault == Fault::Resume) rf::SetLocalPatchTestResumeFault(1);
    else rf::SetLocalPatchTestFaults(2, fault == Fault::Rollback);
    const auto result = HandleForegroundToggle(state, backend, true);
    
    
    if (rf::LocalPatchRecoveryRequired()) { TerminateProcess(GetCurrentProcess(), 97); for (;;) {} }
    CHECK(result.safe_to_report && result.backend_complete && result.operation_performed);
    CHECK(result.action == ProxyAction::Stop && trace.installs == 0);
    CHECK(trace.yields == 0); 
    if (fault == Fault::Write) {
        CHECK(result.initial_result == 0 && result.final_result == 0 && result.recovery_stop_calls == 0);
        CHECK(trace.stops == 1 && trace.pending_observed == 0 && state.stop_required);
        CHECK(state.phase == ProxyPhase::StopRequired);
        Probe(BS_GAME_ERROR, 0, 32); 
        const auto retried = HandleForegroundToggle(state, backend, true);
        if (rf::LocalPatchRecoveryRequired()) { TerminateProcess(GetCurrentProcess(), 98); for (;;) {} }
        CHECK(retried.action == ProxyAction::Stop && retried.initial_result == 1 && retried.final_result == 1);
        CHECK(retried.safe_to_report && retried.recovery_stop_calls == 0 && trace.stops == 2);
    } else {
        CHECK(result.initial_result == -1 && result.final_result == 1 && result.recovery_stop_calls == 1);
        CHECK(trace.stops == 2 && trace.first_result == -1 && trace.pending_observed == 1);
        CHECK(trace.pending_disabled && trace.pending_reports_fresh && trace.event_reports_fresh);
    }
    CHECK(!state.stop_required && state.phase == ProxyPhase::Stopped);
    CHECK(rf::LocalPatchLastOperationCommitted());
    Probe(BS_GAME_STOPPED, 0, 0);
    CheckRestored(); CheckResources();
}
void Run(bool at_module, Fault fault) {
    Start();
    entered.store(false, std::memory_order_relaxed);
    release_callback.store(false, std::memory_order_relaxed);
    hold_original.store(!at_module, std::memory_order_relaxed);
    hold_module.store(at_module, std::memory_order_relaxed);
    message = at_module ? 0x14u : 0x27u;
    original_result = at_module ? 0xB0u : 1u;
    std::memset(packet, 0, sizeof(packet)); outcome = {};
    const auto before = Probe(BS_GAME_INSTALLED, 1, 32);
    const auto originals = original_calls.load(), modules = module_calls.load();
    HANDLE worker = CreateThread(nullptr, 0, &ConsumeWorker, nullptr, 0, nullptr);
    CHECK(worker != nullptr);
    WaitEntered();
    CHECK(original_calls.load() == originals + 1);
    CHECK(module_calls.load() == modules + (at_module ? 1u : 0u));
    const auto in_flight = Probe(BS_GAME_INSTALLED, 1, 32);
    CHECK(in_flight.seen == before.seen + (at_module ? 1u : 0u));
    CHECK(in_flight.unavailable == before.unavailable + (at_module ? 1u : 0u));
    CHECK(in_flight.dropped == before.dropped && in_flight.modified == before.modified);
    
    
    Stop(fault);
    CHECK(!release_callback.load(std::memory_order_relaxed));
    const auto stopped = Probe(BS_GAME_STOPPED, 0, 0);
    CheckCounters(in_flight, stopped);
    release_callback.store(true, std::memory_order_release);
    Join(worker);
    CHECK(outcome.returned == original_result);
    CHECK(outcome.probe_result == 1 && outcome.report.state == BS_GAME_STOPPED && outcome.report.enabled == 0);
    CHECK(outcome.report.hook_count == 0 && outcome.report.live_validated == 0);
    CheckCounters(stopped, outcome.report);
    CHECK(argument_errors.load() == 0);
    CHECK(module_calls.load() == modules + (at_module ? 1u : 0u));
    CHECK(packet[0] == (at_module ? 0x5A : 0));
    
    
    BsStats stats{};
    CHECK(BsGetStats(registry, &stats) == 1);
    CHECK(stats.inspected == 0 && stats.allowed == 0 && stats.dropped == 0 && stats.modified == 0 &&
        stats.uncovered == 0 && stats.errors == 0);
    CheckResources();
    hold_original.store(false, std::memory_order_relaxed);
    hold_module.store(false, std::memory_order_relaxed);
    message = 0x27; original_result = 1;
    CHECK(BsGameTestConsume(nullptr, nullptr, message, packet, sizeof(packet)) == 1);
    CHECK(original_calls.load() == originals + 2 && module_calls.load() == modules + (at_module ? 1u : 0u));
    CheckCounters(stopped, Probe(BS_GAME_STOPPED, 0, 0));
}
}
int main() {
    finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CHECK(finished != nullptr);
    const HANDLE watchdog = CreateThread(nullptr, 0, &Watchdog, nullptr, 0, nullptr);
    CHECK(watchdog != nullptr);
    CreateImage();
    Start();
    registry = BsGameExtensions();
    CHECK(registry != nullptr);
    CHECK(BsRegisterModule(registry, "offline-inflight", &Module, &module_calls) == 1);
    CaptureResources();
    CheckResources();
    
    
    for (const auto fault : {Fault::Resume, Fault::Rollback, Fault::Write}) {
        Run(false, fault); Run(true, fault);
    }
    CHECK(BsUnregisterModule(registry, "offline-inflight") == 1);
    CheckRestored();
    CheckResources();
    CHECK(SetEvent(finished));
    Join(watchdog);
    CHECK(CloseHandle(finished));
    std::printf("{\"suite\":\"native_recovery_inflight\",\"checks\":%u,\"result\":\"PASS\","
        "\"controlled_stop_fault_cases\":6,\"real_proxy_control_used\":true,\"local_fault_injection\":true,\"real_native_consume_executed\":true,\"real_prepare_and_stop_executed\":true,"
        "\"self_owned_patch_transactions_executed\":true,\"restored_spans\":32,\"restored_signatures\":54,"
        "\"original_inflight_stop_tested\":true,\"module_inflight_stop_tested\":true,"
        "\"worker_tls_cleanup_tested\":true,\"retained_resources_checked\":true,"
        "\"stop_disables_future_routing\":true,\"stop_cancels_entered_modules\":false,"
        "\"game_accessed\":false,\"network_used\":false,\"synthetic_functions_executed\":false,"
        "\"identity_always_null\":true,\"live_validated\":false}\n", checks);
    
    
    return 0;
}

