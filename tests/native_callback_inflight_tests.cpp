#define BS_BUILD_DLL
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game_callback_test.h"
#include "rf/local_patch.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#if !defined(BS_GAME_TESTING) || !defined(BS_GAME_CALLBACK_TESTING) || !defined(BS_WITH_GAME_ADAPTER) || defined(BS_GAME_CONTROL_TESTING) || defined(BS_LOCAL_PATCH_TESTING)
#error This isolated test requires actual preparation, callbacks and local transactions.
#endif
namespace fixture {

#include "../src/game_tables.inc"
}
namespace {
constexpr u32 ImageSize = 0x56F4000, Timestamp = 0x639C4DDD, RawRva = 0x19954F5;
constexpr u8 RawBytes[]{0x48, 0x8B, 0xC8, 0x41, 0xFF, 0x52, 0x10};
constexpr DWORD Deadline = 12000;
unsigned checks = 0;
u8* image = nullptr;
FixedExperimental* runtime = nullptr;
BsContext* registry = nullptr;
HANDLE finished = nullptr;
std::atomic<bool> entered{false}, release_callback{false}, hold{false};
std::array<std::atomic<unsigned>, 5> original_calls{};
std::atomic<unsigned> argument_errors{0};
u32 selected = 0;
bool stopped_arguments = false;
const std::array<u8, 3> stream_fragment{0xFF, 0x40, 0xFE};
std::array<u8, 1> wire{7};
u32 received = 0;
u64 sender = 0;
constexpr u64 Sender = 0x1122334455667788ull;
constexpr u8 RawResult = 0xD9;
struct RawObject { u64* vtable; };
RawObject raw_object{};
static_assert(std::atomic<bool>::is_always_lock_free && std::atomic<unsigned>::is_always_lock_free,
    "Blocked test originals must not enter hidden locks");

[[noreturn]] void Fail(const char* expression) {
    
    
    if (rf::LocalPatchRecoveryRequired()) {
        TerminateProcess(GetCurrentProcess(), 95);
        for (;;) {}
    }
    DWORD written = 0;
    constexpr char prefix[] = "FAIL native_callback_inflight: ";
    const HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
    WriteFile(output, prefix, sizeof(prefix) - 1, &written, nullptr);
    WriteFile(output, expression, static_cast<DWORD>(std::strlen(expression)), &written, nullptr);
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
void OriginalEntered(u32 kind) noexcept {
    original_calls[kind].fetch_add(1, std::memory_order_relaxed);
    if (kind != selected) argument_errors.fetch_add(1, std::memory_order_relaxed);
    if (hold.load(std::memory_order_relaxed)) {
        entered.store(true, std::memory_order_release);
        
        
        while (!release_callback.load(std::memory_order_acquire)) YieldProcessor();
    }
}
void CreateOriginal(void* manager, void* identity) noexcept {
    if (manager || identity) argument_errors.fetch_add(1, std::memory_order_relaxed);
    OriginalEntered(0);
}
void RemoveOriginal(void* manager, void* identity) noexcept {
    if (manager || identity) argument_errors.fetch_add(1, std::memory_order_relaxed);
    OriginalEntered(1);
}
void ClearOriginal(void* manager) noexcept {
    if (manager) argument_errors.fetch_add(1, std::memory_order_relaxed);
    OriginalEntered(2);
}
void IngressOriginal(void* manager, void* identity, u32 channel, const u8* frame, u32 length) noexcept {
    if (manager || identity ||
        (stopped_arguments ? (channel != 8 || frame || length != 1) :
            (channel != 2 || frame != stream_fragment.data() || length != stream_fragment.size())))
        argument_errors.fetch_add(1, std::memory_order_relaxed);
    OriginalEntered(3);
}
u8 RawOriginal(void* object, u8* bytes, u32 capacity, u32* length, u64* source, u32 channel) noexcept {
    if (object != &raw_object || bytes != wire.data() || capacity != wire.size() ||
        length != &received || source != &sender || channel != 7)
        argument_errors.fetch_add(1, std::memory_order_relaxed);
    OriginalEntered(4);
    
    
    *length = 9;
    *source = Sender;
    return RawResult;
}

struct WorkerOutcome {
    u32 returned = 0;
    int probe_result = 0;
    BsGameReport report{};
} outcome;
void Invoke() {
    if (selected < 3) outcome.returned = rf::CallGameCallbackTestLifecycle(selected, nullptr, nullptr) ? 1u : 0u;
    else if (selected == 3) {
        rf::CallGameCallbackTestIngress(nullptr, nullptr, stopped_arguments ? 8u : 2u,
            stopped_arguments ? nullptr : stream_fragment.data(), stopped_arguments ? 1u : static_cast<u32>(stream_fragment.size()));
        outcome.returned = 0;
    } else outcome.returned = rf::CallGameCallbackTestRaw(&raw_object, wire.data(),
        static_cast<u32>(wire.size()), &received, &sender, 7);
    outcome.report.size = sizeof(outcome.report);
    
    outcome.probe_result = BsGameProbe(&outcome.report);
}
DWORD WINAPI CallbackWorker(void*) { Invoke(); return 0; }
void Join(HANDLE thread) {
    CHECK(WaitForSingleObject(thread, Deadline) == WAIT_OBJECT_0);
    DWORD code = 1;
    CHECK(GetExitCodeThread(thread, &code) && code == 0);
    CHECK(CloseHandle(thread));
}
void WaitEntered() {
    const ULONGLONG start = GetTickCount64();
    while (!entered.load(std::memory_order_acquire)) {
        if (GetTickCount64() - start >= Deadline) Fail("original callback entry timeout");
        Sleep(1);
    }
}
void CreateImage() {
    image = static_cast<u8*>(VirtualAlloc(nullptr, ImageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(image != nullptr);
    IMAGE_DOS_HEADER dos{}; dos.e_magic = IMAGE_DOS_SIGNATURE; dos.e_lfanew = 0x100;
    std::memcpy(image, &dos, sizeof(dos));
    IMAGE_NT_HEADERS64 nt{};
    nt.Signature = IMAGE_NT_SIGNATURE; nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    nt.FileHeader.TimeDateStamp = Timestamp; nt.FileHeader.SizeOfOptionalHeader = sizeof(nt.OptionalHeader);
    nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC; nt.OptionalHeader.SizeOfImage = ImageSize;
    std::memcpy(image + dos.e_lfanew, &nt, sizeof(nt));
    for (const auto& probe : fixture::game_probes) {
        CHECK(probe.rva <= ImageSize && probe.size <= ImageSize - probe.rva);
        std::memcpy(image + probe.rva, probe.bytes, probe.size);
    }
    std::memcpy(image + RawRva, RawBytes, sizeof(RawBytes));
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
void SameCounters(const BsGameReport& a, const BsGameReport& b) {
    CHECK(a.seen == b.seen && a.dropped == b.dropped && a.modified == b.modified &&
        a.unavailable == b.unavailable && a.ingress_seen == b.ingress_seen && a.ingress_dropped == b.ingress_dropped);
}
void Restored() {
    unsigned spans = 0, signatures = 0;
    for (const auto& hook : fixture::game_hooks) {
        CHECK(std::memcmp(image + hook.rva, hook.original, hook.size) == 0); ++spans;
    }
    CHECK(std::memcmp(image + RawRva, RawBytes, sizeof(RawBytes)) == 0); ++spans; ++signatures;
    for (const auto& probe : fixture::game_probes) {
        CHECK(std::memcmp(image + probe.rva, probe.bytes, probe.size) == 0); ++signatures;
    }
    for(const auto& probe:fixture::game_probes)if(std::strncmp(probe.name,"ct_",3)==0 || std::strcmp(probe.name,"native_decrypt")==0 || std::strcmp(probe.name,"source_dispatch")==0 || std::strcmp(probe.name,"source_binding")==0 || std::strcmp(probe.name,"source_binding_clear")==0 || std::strcmp(probe.name,"session_revoke")==0 || std::strcmp(probe.name,"session_assignment")==0 || std::strcmp(probe.name,"payload_origin")==0 || std::strncmp(probe.name,"lifecycle_",10)==0 || std::strcmp(probe.name,"source_dequeue")==0 || std::strcmp(probe.name,"source_selection")==0 || std::strcmp(probe.name,"queue_ordinary")==0 || std::strcmp(probe.name,"queue_delayed")==0 || std::strncmp(probe.name,"payload_free_",13)==0 || std::strncmp(probe.name,"queue_move_",11)==0)++spans;
    CHECK(spans == 32 && signatures == 54);
}
struct Retained {
    u8* arena = nullptr;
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
    cursor = 0;
    for (unsigned i = 0; i < 6; ++i) {
        retained.entries[i] = i == 5 ? raw : retained.arena + cursor;
        DWORD64 base = 0;
        retained.tables[i] = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(retained.entries[i]), &base, nullptr);
        CHECK(retained.tables[i] != nullptr && base == reinterpret_cast<DWORD64>(retained.entries[i]));
        if (i < 5) cursor = (cursor + fixture::game_hooks[i].image_size + 15) & ~15u;
    }
}
void Resources() {
    MEMORY_BASIC_INFORMATION region{};
    CHECK(VirtualQuery(retained.arena, &region, sizeof(region)) == sizeof(region));
    CHECK(region.AllocationBase == retained.arena && region.State == MEM_COMMIT && region.Protect == PAGE_EXECUTE_READ);
    CHECK(VirtualQuery(runtime, &region, sizeof(region)) == sizeof(region));
    CHECK(region.AllocationBase == runtime && region.State == MEM_COMMIT && region.Protect == PAGE_READWRITE);
    CHECK(rf::GameCallbackTestRuntime() == runtime && BsGameExtensions() == registry);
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
    Probe(BS_GAME_INSTALLED, 1, 32);
}
void CheckOutcome(const BsGameReport& stopped) {
    CHECK(outcome.returned == (selected < 3 ? 1u : selected == 3 ? 0u : static_cast<u32>(RawResult)));
    CHECK(outcome.probe_result == 1 && outcome.report.state == BS_GAME_STOPPED && outcome.report.enabled == 0);
    CHECK(outcome.report.hook_count == 0 && outcome.report.live_validated == 0);
    SameCounters(stopped, outcome.report);
    if (selected == 4) CHECK(received == 9 && sender == Sender && wire[0] == 7);
    CHECK(argument_errors.load() == 0);
}
void Run(u32 kind) {
    selected = kind;
    Start();
    entered.store(false, std::memory_order_relaxed);
    release_callback.store(false, std::memory_order_relaxed);
    hold.store(true, std::memory_order_relaxed);
    stopped_arguments = false; received = 0; sender = 0; outcome = {};
    const auto before = Probe(BS_GAME_INSTALLED, 1, 32);
    const u64 revision = runtime->revision, epoch = runtime->table.epoch;
    const u64 stream = runtime->ingress_stream, forwarded = runtime->ingress_forwarded;
    const auto calls = original_calls[kind].load();
    const HANDLE worker = CreateThread(nullptr, 0, &CallbackWorker, nullptr, 0, nullptr);
    CHECK(worker != nullptr);
    WaitEntered();
    CHECK(original_calls[kind].load() == calls + 1);
    auto* gate = reinterpret_cast<PSRWLOCK>(&runtime->gate);
    CHECK(TryAcquireSRWLockExclusive(gate) != FALSE);
    ReleaseSRWLockExclusive(gate);
    const auto in_flight = Probe(BS_GAME_INSTALLED, 1, 32);
    CHECK(runtime->revision == revision + (kind < 3 ? 1u : 0u));
    CHECK(runtime->table.epoch == (kind == 1 || kind == 2 ? runtime->revision : epoch));
    CHECK(runtime->session == 0 && runtime->table.lobby == 0 && runtime->table.host == 0);
    CHECK(in_flight.ingress_seen == before.ingress_seen + (kind == 3 ? 1u : 0u));
    CHECK(in_flight.ingress_dropped == before.ingress_dropped);
    CHECK(runtime->ingress_stream == stream + (kind == 3 ? 1u : 0u));
    CHECK(runtime->ingress_forwarded == forwarded + (kind == 3 ? 1u : 0u));
    CHECK(received == 0 && sender == 0);
    const int stopped_result = BsGameStop();
    CHECK(!rf::LocalPatchRecoveryRequired());
    CHECK(stopped_result == 1 && rf::LocalPatchLastOperationCommitted());
    CHECK(!release_callback.load(std::memory_order_relaxed));
    const auto stopped = Probe(BS_GAME_STOPPED, 0, 0);
    SameCounters(in_flight, stopped);
    Restored();
    Resources();
    release_callback.store(true, std::memory_order_release);
    Join(worker);
    CheckOutcome(stopped);
    CHECK(original_calls[kind].load() == calls + 1);
    
    
    
    const u64 stoppedRevision = runtime->revision;
    hold.store(false, std::memory_order_relaxed);
    stopped_arguments = true; outcome = {};
    Invoke();
    CheckOutcome(stopped);
    CHECK(original_calls[kind].load() == calls + 2);
    CHECK(runtime->revision == stoppedRevision + (kind < 3 ? 1u : 0u));
    CHECK(runtime->table.epoch == (kind == 1 || kind == 2 ? runtime->revision : epoch));
    CHECK(runtime->basic.enabled == 0 && runtime->session == 0);
    CHECK(runtime->ingress_stream == stream + (kind == 3 ? 1u : 0u));
    CHECK(runtime->ingress_forwarded == forwarded + (kind == 3 ? 1u : 0u));
    Restored();
    Resources();
}
void RunRawRestart() {
    selected=4;Start();
    entered.store(false);release_callback.store(false);hold.store(true);
    stopped_arguments=false;received=0;sender=0;outcome={};
    const auto calls=original_calls[4].load();
    HANDLE worker=CreateThread(nullptr,0,&CallbackWorker,nullptr,0,nullptr);
    CHECK(worker!=nullptr);WaitEntered();
    CHECK(BsGameStop()==1 && !rf::LocalPatchRecoveryRequired());
    Restored();Start();CHECK(!release_callback.load());
    const auto restarted=Probe(BS_GAME_INSTALLED,1,32);
    release_callback.store(true,std::memory_order_release);Join(worker);
    CHECK(outcome.returned==RawResult);
    CHECK(received==9 && sender==Sender && wire[0]==7);
    CHECK(outcome.probe_result==1 && outcome.report.state==BS_GAME_INSTALLED && outcome.report.enabled==1);
    SameCounters(restarted,outcome.report);
    CHECK(original_calls[4].load()==calls+1 && argument_errors.load()==0);
    hold.store(false);CHECK(BsGameStop()==1 && !rf::LocalPatchRecoveryRequired());
    Restored();Resources();
}
}

int main() {
    finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CHECK(finished != nullptr);
    const HANDLE watchdog = CreateThread(nullptr, 0, &Watchdog, nullptr, 0, nullptr);
    CHECK(watchdog != nullptr);
    CreateImage();
    Start();
    runtime = rf::GameCallbackTestRuntime();
    registry = BsGameExtensions();
    CHECK(runtime != nullptr && registry != nullptr);
    CHECK(rf::BindGameCallbackTestOriginal(0, reinterpret_cast<void*>(&CreateOriginal)));
    CHECK(rf::BindGameCallbackTestOriginal(1, reinterpret_cast<void*>(&RemoveOriginal)));
    CHECK(rf::BindGameCallbackTestOriginal(2, reinterpret_cast<void*>(&ClearOriginal)));
    CHECK(rf::BindGameCallbackTestOriginal(3, reinterpret_cast<void*>(&IngressOriginal)));
    std::array<u64, 3> vtable{0, 0, reinterpret_cast<u64>(&RawOriginal)};
    raw_object.vtable = vtable.data();
    CaptureResources();
    Resources();
    for (u32 kind = 0; kind < 5; ++kind) Run(kind);
    RunRawRestart();
    for (u32 i=0;i<5;++i) CHECK(original_calls[i].load() == (i==4?3u:2u));
    CHECK(runtime->seen == 0 && runtime->dropped == 0 && runtime->modified == 0 && runtime->unavailable == 0);
    CHECK(SetEvent(finished));
    Join(watchdog);
    CHECK(CloseHandle(finished));
    std::printf("{\"suite\":\"native_callback_inflight\",\"result\":\"PASS\",\"checks\":%u,"
        "\"blocked_original_kinds\":5,\"original_calls\":11,\"restored_spans\":32,\"restored_signatures\":54,"
        "\"raw_completed_restart_passthrough_checked\":true,"
        "\"stop_completed_before_release\":true,\"same_thread_tls_cleanup\":true,"
        "\"stopped_passthrough_checked\":true,\"lifecycle_bookkeeping_continues_when_stopped\":true,"
        "\"real_prepare_install_stop\":true,\"retained_resources_checked\":true,"
        "\"empty_session_only\":true,\"stop_cancels_entered_originals\":false,"
        "\"synthetic_functions_executed\":false,\"game_accessed\":false,\"network_used\":false,\"live_validated\":false}\n", checks);
    
    return 0;
}
