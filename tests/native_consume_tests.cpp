#define BS_BUILD_DLL
#include "rf/native_trace.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game.h"
#include "rf/local_patch.h"
#include "rf/receive_events.h"
#include "rf/diagnostic_sampling.hpp"
#include "rf/item_pickup_request.hpp"
#include "rf/native_virtual_call.hpp"
#include <cstring>
#include <iostream>
#include <stdexcept>

#if !defined(BS_GAME_TESTING) || defined(BS_GAME_CONTROL_TESTING)
#error This isolated test uses the real adapter with BS_GAME_TESTING only.
#endif
namespace fixture_data {
#include "../src/game_tables.inc"
}
bool BsGameTestCopyThrow(const u8* packet,u16& victim,u16& attacker,bool& scope_restored);
bool BsGameTestObserveStagingBudget();
bool BsGameTestReadNativeRoot(u64 address,u64& target);
bool BsGameTestCheckImageSlot(u64 slot,u64 target);
rf::items::RequestMatch BsGameTestObservePickup(const u8* packet,u32 received,u32 capacity);
namespace {
constexpr u32 image_size = 0x56F4000, timestamp = 0x639C4DDD, raw_rva = 0x19954F5;
constexpr u32 original_test_exception = 0xE04B5301;
constexpr u8 raw_original[]{ 0x48, 0x8B, 0xC8, 0x41, 0xFF, 0x52, 0x10 };
unsigned checks = 0;
void Check(bool condition, const char* label) {
    ++checks;
    if (!condition) throw std::runtime_error(label);
}
void CheckNativeAddressGuards() {
    static u64 root=0;
    static const void* const image_slot=&root;
    u64 value=1;
    Check(BsGameTestReadNativeRoot(reinterpret_cast<u64>(&root),value) && !value,
        "valid image root accepts an empty value");
    root=reinterpret_cast<u64>(&value);
    Check(BsGameTestReadNativeRoot(reinterpret_cast<u64>(&root),value) && value==root,
        "image root accepts readable live data");
    root=1;
    Check(!BsGameTestReadNativeRoot(reinterpret_cast<u64>(&root),value) && !value,
        "image root rejects malformed target");
    Check(BsGameTestCheckImageSlot(reinterpret_cast<u64>(&image_slot),
        reinterpret_cast<u64>(&CheckNativeAddressGuards)), "read-only image slot and executable target");
    Check(!BsGameTestCheckImageSlot(reinterpret_cast<u64>(&root),reinterpret_cast<u64>(&CheckNativeAddressGuards)) &&
        !BsGameTestCheckImageSlot(reinterpret_cast<u64>(&image_slot),reinterpret_cast<u64>(&root)),
        "reject writable slots and non-executable targets");
}
void CheckSteamVirtualSentinel() {
    struct Fixture {
        u64 table=0x20000,method=0x30000;
        unsigned slot_reads=0;
        bool change_slot=false;
    };
    static Fixture fixture{};
    const auto read=[](void*,u64 address,void* out,u32 size)->int {
        if(size!=8)return 0;
        u64 value=0;
        if(address==0x10000)value=fixture.table;
        else if(address==fixture.table)
            value=fixture.method+(fixture.change_slot && fixture.slot_reads++!=0?8:0);
        else return 0;
        std::memcpy(out,&value,8);
        return 1;
    };
    const auto check=[](u64 table,u64 slot,u64 target) noexcept {
        return (table==0x20000 || table==0x21000) && table==slot && target==0x30000;
    };
    const auto* object=reinterpret_cast<const void*>(0x10000);
    u64 table=0,target=0;
    Check(rf::ReadNativeVirtualTarget(read,check,object,0,target,&table) &&
        table==0x20000 && target==0x30000,"stable interface binds its table for this borrow");
    fixture.table=0x21000;
    Check(!rf::ReadNativeVirtualTarget(read,check,object,0,target,&table) && target==0 && table==0x20000,
        "different valid table is rejected during the same borrow");
    fixture.change_slot=true;
    Check(!rf::ReadNativeVirtualTarget(read,check,object,0,target) && target==0,
        "target changing during validation is never published");
}
void CheckThrowReadIsolation() {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    auto* pages=static_cast<u8*>(VirtualAlloc(nullptr,2*info.dwPageSize,
        MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    Check(pages!=nullptr,"allocate test pages for the final throw read");
    DWORD old_protection=0;
    const bool protected_page=VirtualProtect(pages+info.dwPageSize,info.dwPageSize,
        PAGE_NOACCESS,&old_protection)!=0;
    u16 victim=0,attacker=0;
    bool scope_restored=false;
    const bool rejected=protected_page && !BsGameTestCopyThrow(
        pages+info.dwPageSize-34,victim,attacker,scope_restored);
    const bool fault_clean=scope_restored && victim==0 && attacker==0;
    const auto pickup_fault=protected_page?BsGameTestObservePickup(
        pages+info.dwPageSize-4,8,8):rf::items::RequestMatch::Matched;
    VirtualFree(pages,0,MEM_RELEASE);
    Check(protected_page && rejected && fault_clean,"partial read rejects and restores TLS");
    using rf::items::RequestMatch;
    Check(pickup_fault==RequestMatch::Unavailable,"incomplete pickup snapshot is rejected");
    const u8 pickup[]{1,0,6,0,0,0,0,0};
    Check(BsGameTestObservePickup(pickup,8,4)==RequestMatch::Malformed &&
        BsGameTestObservePickup(pickup,4,8)==RequestMatch::Malformed,
        "pickup checks both buffer capacity and response length");
    const u8 ground_sync[]{1,0,4,0};
    Check(BsGameTestObservePickup(ground_sync,4,4)==RequestMatch::NotResponse,
        "ground synchronization retains its existing classification");

    u8 packet[48]{};
    packet[32]=0x34;
    packet[33]=0x12;
    packet[34]=0x78;
    packet[35]=0x56;
    Check(BsGameTestCopyThrow(packet,victim,attacker,scope_restored) &&
        scope_restored && victim==0x1234 && attacker==0x5678,
        "valid throw fields remain readable after the fault");
}
void RecoverBeforeReporting() noexcept {
    if (!rf::LocalPatchRecoveryRequired()) return;
    const auto result = rf::RecoverLocalPatchTransaction();
    
    if (result != rf::PatchResult::Ok || rf::LocalPatchRecoveryRequired())
        TerminateProcess(GetCurrentProcess(), 95);
}
u8* BuildSyntheticImage() {
    auto* base = static_cast<u8*>(VirtualAlloc(nullptr, image_size,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Check(base != nullptr, "allocate self-owned synthetic image");
    IMAGE_DOS_HEADER dos{}; dos.e_magic = IMAGE_DOS_SIGNATURE; dos.e_lfanew = 0x100;
    std::memcpy(base, &dos, sizeof(dos));
    IMAGE_NT_HEADERS64 nt{};
    nt.Signature = IMAGE_NT_SIGNATURE;
    nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    nt.FileHeader.TimeDateStamp = timestamp;
    nt.FileHeader.SizeOfOptionalHeader = sizeof(nt.OptionalHeader);
    nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    nt.OptionalHeader.SizeOfImage = image_size;
    std::memcpy(base + dos.e_lfanew, &nt, sizeof(nt));
    for (const auto& probe : fixture_data::game_probes) {
        Check(probe.rva <= image_size && probe.size <= image_size - probe.rva,
            "probe remains within owned allocation");
        std::memcpy(base + probe.rva, probe.bytes, probe.size);
    }
    std::memcpy(base + raw_rva, raw_original, sizeof(raw_original));
    DWORD old = 0;
    Check(VirtualProtect(base, image_size, PAGE_EXECUTE_READ, &old) != FALSE,
        "synthetic sites satisfy real transaction preconditions");
    
    
    
    return base;
}
BsGameReport Report() {
    BsGameReport report{}; report.size = sizeof(report);
    Check(BsGameProbe(&report) == 1, "real native probe remains compatible");
    Check(report.version == 1 && report.live_validated == 0,
        "synthetic execution never claims live validation");
    return report;
}
alignas(8) u8 packet_storage[512]{};
struct OriginalScript {
    u32 received = 0, expected_message = 0, expected_capacity = 0;
    u8* expected_packet = nullptr;
    unsigned calls = 0, argument_errors = 0, reentry_errors = 0;
    bool raise_before_gate = false;
} original;
u32 Original(void* manager, void* identity, u32 message, u8* packet, u32 capacity) noexcept {
    ++original.calls;
    if (manager != nullptr || identity != nullptr || message != original.expected_message ||
        packet != original.expected_packet || capacity != original.expected_capacity) ++original.argument_errors;
    if (original.raise_before_gate) {
        original.raise_before_gate = false;
        
        
        RaiseException(original_test_exception, 0, 0, nullptr);
    }
    
    
    if (BsGameInstall() != 0 || BsGameStop() != 0) ++original.reentry_errors;
    return original.received;
}


u32 CaptureOriginalException(u32 message, u8* packet, u32 capacity, u32* returned) {
    u32 exception = 0;
    __try {
        *returned = BsGameTestConsume(nullptr, nullptr, message, packet, capacity);
    } __except (GetExceptionCode() == original_test_exception ?
        EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        exception = GetExceptionCode();
    }
    return exception;
}
struct ExtensionScript {
    int decision = BS_ALLOW;
    unsigned calls = 0, reentry_errors = 0;
    u32 message = 0, length = 0;
} extension;
int Extension(void* user, u32 message, u8* packet, u32 length) noexcept {
    auto& script = *static_cast<ExtensionScript*>(user);
    ++script.calls; script.message = message; script.length = length;
    if (BsGameInstall() != 0 || BsGameStop() != 0) ++script.reentry_errors;
    if ((script.decision == BS_MODIFY || script.decision == BS_DROP) && length) packet[0] = 0x5A;
    return script.decision;
}
struct Expected {
    u32 returned;
    u64 seen, dropped, modified, unavailable;
    unsigned extensions;
};
void Run(u32 message, u32 received, u32 capacity, Expected expected,
    u8* packet = packet_storage) {
    const auto before = Report();
    const auto sampling_before=rf::ReadReceiveSampling();
    const auto calls = original.calls, module_calls = extension.calls;
    std::memset(packet_storage, 0, sizeof(packet_storage));
    original.received = received; original.expected_message = message;
    original.expected_packet = packet; original.expected_capacity = capacity;
    
    
    const u32 result = BsGameTestConsume(nullptr, nullptr, message, packet, capacity);
    Check(result == expected.returned, "consume wrapper return decision");
    Check(original.calls == calls + 1 && original.argument_errors == 0,
        "original executes exactly once with all five arguments preserved");
    Check(original.reentry_errors == 0, "original cannot reenter native start/stop");
    Check(extension.calls == module_calls + expected.extensions && extension.reentry_errors == 0,
        "registry executes only after a native forward result and cannot reenter control");
    if (expected.extensions)
        Check(extension.message == message && extension.length == received,
            "registry receives application message and actual original byte count");
    const auto after = Report();
    Check(after.seen == before.seen + expected.seen &&
        after.dropped == before.dropped + expected.dropped &&
        after.modified == before.modified + expected.modified &&
        after.unavailable == before.unavailable + expected.unavailable,
        "native counters remain separate from extension decisions");
    Check(after.ingress_seen == before.ingress_seen && after.ingress_dropped == before.ingress_dropped,
        "consume wrapper does not pretend to exercise raw/ingress paths");
    BsReceiveEvent events[2]{};
    BsReceiveReadReport report{};report.size=sizeof(report);report.version=1;
    Check(BsReadReceiveEvents(events,2,&report)==1 && report.status==BS_RECEIVE_READ_OK &&
        report.count<=1+expected.extensions && !report.pending,"read retained native and extension records");
    const auto sampling_after=rf::ReadReceiveSampling();
    Check(sampling_after.observed==sampling_before.observed+1+expected.extensions && !sampling_after.reserved,
        "each actual native and extension result is observed before diagnostic sampling");
    Check(sampling_after.journal_failed==sampling_before.journal_failed &&
        sampling_after.sampler_busy==sampling_before.sampler_busy,
        "single-thread fixture never accepts unexplained journal or sampler loss");
    
    
    const bool refused_bounds=before.enabled && received && (!packet || received>capacity);
    const bool native_priority=expected.dropped!=0 || expected.modified!=0 || refused_bounds;
    const bool extension_priority=expected.extensions && (extension.decision==BS_DROP ||
        extension.decision==BS_MODIFY || extension.decision==BS_ERROR);
    const u64 priority_count=(native_priority?1u:0u)+(extension_priority?1u:0u);
    if(sampling_after.priority_seen!=sampling_before.priority_seen+priority_count ||
        sampling_after.priority_published!=sampling_before.priority_published+priority_count)
        std::cerr << "native sampling case: message=" << message << " received=" << received <<
            " capacity=" << capacity << " enabled=" << before.enabled << " expected_core_drop=" << expected.dropped <<
            " expected_core_modify=" << expected.modified << " extensions=" << expected.extensions <<
            " extension_decision=" << extension.decision << " priority_expected=" << priority_count <<
            " priority_seen_delta=" << sampling_after.priority_seen-sampling_before.priority_seen <<
            " priority_published_delta=" << sampling_after.priority_published-sampling_before.priority_published << '\n';
    Check(sampling_after.priority_seen==sampling_before.priority_seen+priority_count &&
        sampling_after.priority_published==sampling_before.priority_published+priority_count,
        "every expected critical result bypasses routine sampling");
    const BsReceiveEvent* native=nullptr;const BsReceiveEvent* extended=nullptr;
    u64 normal_retained=0,priority_retained=0;
    for(u32 index=0;index<report.count;++index) {
        const auto& record=events[index];
        if(record.stage==BS_RECEIVE_NATIVE_CONSUME && !native)native=&record;
        else if(record.stage==BS_RECEIVE_EXTENSIONS && !extended)extended=&record;
        else Check(false,"retained records have unique native/extension stages from this call");
        if(record.decision==BS_DROP || record.decision==BS_MODIFY || record.decision==BS_ERROR)++priority_retained;
        else ++normal_retained;
    }
    Check((!native_priority || native) && (!extension_priority || extended) &&
        priority_retained==priority_count,"critical native and extension records are actually readable");
    Check(sampling_after.normal_published==sampling_before.normal_published+normal_retained &&
        sampling_after.omitted==sampling_before.omitted+(1+expected.extensions-report.count),
        "every omitted routine detail has a matching intentional-sampling count");
    const u32 core_result=expected.extensions?received:result;
    if(native) {
        Check(native->stage==BS_RECEIVE_NATIVE_CONSUME && native->buffer_capacity==capacity &&
            native->input_bytes==received && native->output_bytes==core_result && native->return_value==core_result && native->message==message,
            "rewritten core records its result before downstream extensions");
        Check((native->flags&(BS_RECEIVE_INPUT_KNOWN|BS_RECEIVE_OUTPUT_KNOWN))==
            (BS_RECEIVE_INPUT_KNOWN|BS_RECEIVE_OUTPUT_KNOWN),"original length and core return are known independently");
        if(before.enabled && received) Check((native->flags&BS_RECEIVE_POLICY_RESULT)!=0,"new core publishes explicit policy result");
        else Check((native->flags&BS_RECEIVE_POLICY_RESULT)==0,"empty or stopped original is not classified as a policy check");
    }
    if(extended) Check(expected.extensions && extended->decision==static_cast<u32>(extension.decision),
        "extension retains its exact independent decision");
    if(native && extended)Check(native->sequence<extended->sequence,"native detail precedes downstream extension detail");
}
}

int main() {
    try {
        CheckThrowReadIsolation();
        CheckNativeAddressGuards();
        CheckSteamVirtualSentinel();
        Check(BsGameTestObserveStagingBudget(),"staging budget records excess and releases charges");
        u8* const image = BuildSyntheticImage();
        Check(BsGameTestUseImage(image) == 1, "select owned synthetic image");
        const int installed = BsGameInstall();
        RecoverBeforeReporting();
        Check(installed == 1, "real prepare and installation into owned allocation");
        
        
        BsGameTestOriginal(&Original);
        const auto started = Report();
        Check(started.state == BS_GAME_INSTALLED && started.enabled == 1 && started.hook_count == 32,
            "real synthetic adapter starts enabled");
        BsContext* const registry = BsGameExtensions();
        Check(registry != nullptr, "borrow real extension registry without destroying it");
        Check(BsRegisterModule(registry, "offline-consume", &Extension, &extension) == 1,
            "register compiled trusted test module");

        
        Run(0x14, 0xB0, sizeof(packet_storage), { 0xB0, 1, 0, 0, 1, 1 });
        Run(0x14, 0xAF, sizeof(packet_storage), { 0, 1, 1, 0, 1, 0 });
        Run(0x24, 12, sizeof(packet_storage), { 12, 1, 0, 0, 1, 1 });
        Run(0x24, 11, sizeof(packet_storage), { 0, 1, 1, 0, 1, 0 });
        Run(0x27, 1, sizeof(packet_storage), { 0, 1, 1, 0, 1, 0 });
        Run(0x3D, 8, sizeof(packet_storage), { 8, 1, 0, 0, 1, 1 });
        Run(0x3D, 7, sizeof(packet_storage), { 0, 1, 1, 0, 1, 0 });
        
        Run(0x3F, 1, sizeof(packet_storage), { 1, 1, 0, 0, 1, 1 });
        Run(0x3F, 0xD1, sizeof(packet_storage), { 0, 1, 1, 0, 1, 0 });
        Run(0x40, 1, sizeof(packet_storage), { 1, 1, 0, 0, 1, 1 });
        Run(0x40, 0x101, sizeof(packet_storage), { 0, 1, 1, 0, 1, 0 });
        
        
        Run(0x05, 1, sizeof(packet_storage), { 1, 1, 0, 0, 1, 1 });

        extension.decision = BS_MODIFY;
        Run(0x14, 0xB0, sizeof(packet_storage), { 0xB0, 1, 0, 0, 1, 1 });
        Check(packet_storage[0] == 0x5A, "extension rewrite is published after native allow");
        extension.decision = BS_DROP;
        Run(0x14, 0xB0, sizeof(packet_storage), { 0, 1, 0, 0, 1, 1 });
        Check(packet_storage[0] == 0, "rejected extension rewrite is not published");
        extension.decision = BS_ALLOW;
        Run(0x14, 0, sizeof(packet_storage), { 0, 0, 0, 0, 0, 0 });
        Run(0x14, 2, 1, { 0, 0, 0, 0, 0, 0 });
        Run(0x14, 1, sizeof(packet_storage), { 0, 0, 0, 0, 0, 0 }, nullptr);

        const auto before_exception = Report();
        const auto original_calls_before_exception = original.calls;
        const auto module_calls_before_exception = extension.calls;
        original.received = 0xB0; original.expected_message = 0x14;
        original.expected_packet = packet_storage; original.expected_capacity = sizeof(packet_storage);
        original.raise_before_gate = true;
        u32 exception_return = 0xBADBABE;
        Check(CaptureOriginalException(0x14, packet_storage, sizeof(packet_storage), &exception_return) ==
            original_test_exception, "capture only the original stub's private pre-gate exception");
        Check(exception_return == 0xBADBABE && !original.raise_before_gate,
            "exception unwinds without publishing a normal consume result");
        Check(original.calls == original_calls_before_exception + 1 && original.argument_errors == 0,
            "faulting original still receives five arguments exactly once");
        Check(extension.calls == module_calls_before_exception, "pre-gate exception never enters registry");
        
        rf::NativeTraceActivityEnter(3);rf::NativeTraceActivityLeave(3);
        BsNativeTrace activity_records[128]{};BsNativeTraceReport activity_report{};
        Check(rf::ReadNativeTrace(activity_records,128,activity_report),"read trace after unwind");
        bool activity_found=false;
        for(u32 i=0;i<activity_report.count;++i)if(activity_records[i].kind==6){
            activity_found=true;
            Check(activity_records[i].call_id==1 && activity_records[i].identity==0,
                "SEH finally leaves no active receive scope");
        }
        Check(activity_found,"post-SEH lifecycle activity recorded");
        const auto after_exception = Report(); 
        Check(after_exception.state == BS_GAME_INSTALLED && after_exception.enabled == 1,
            "finally clears callback TLS so normal native probe remains callable");
        Check(after_exception.seen == before_exception.seen && after_exception.dropped == before_exception.dropped &&
            after_exception.modified == before_exception.modified && after_exception.unavailable == before_exception.unavailable,
            "pre-gate exception cannot increment native counters");
        Run(0x14, 0xB0, sizeof(packet_storage), { 0xB0, 1, 0, 0, 1, 1 });
        
        

        const auto before_stop = Report();
        const int stopped = BsGameStop();
        RecoverBeforeReporting();
        Check(stopped == 1, "real stop restores synthetic sites after callback guard unwinds");
        const auto stopped_report = Report();
        Check(stopped_report.state == BS_GAME_STOPPED && stopped_report.enabled == 0 && stopped_report.hook_count == 0,
            "stopped adapter is disabled and has no installed synthetic hooks");
        Check(stopped_report.seen == before_stop.seen && stopped_report.unavailable == before_stop.unavailable,
            "stop preserves historical counters without implying current protection");
        
        Run(0x27, 1, sizeof(packet_storage), { 1, 0, 0, 0, 0, 0 });
        Run(0x14, 1, sizeof(packet_storage), { 1, 0, 0, 0, 0, 0 });
        Check(BsUnregisterModule(registry, "offline-consume") == 1, "unregister module from borrowed registry");
        std::cout << "{\"suite\":\"native_consume\",\"checks\":" << checks << ",\"result\":\"PASS\","
            << "\"game_accessed\":false,\"identity_always_null\":true,\"synthetic_functions_executed\":false,"
            << "\"native_consume_wrapper_executed\":true,\"real_prepare_executed\":true,"
            << "\"self_owned_patch_transactions_executed\":true,\"original_pre_gate_seh_tested\":true,"
            << "\"registry_seh_recovery_tested\":false,\"live_validated\":false}\n";
        
        return 0;
    } catch (const std::exception& e) {
        RecoverBeforeReporting();
        std::cerr << "{\"suite\":\"native_consume\",\"checks\":" << checks << ",\"result\":\"FAIL\"}: "
            << e.what() << '\n';
        return 1;
    }
}
