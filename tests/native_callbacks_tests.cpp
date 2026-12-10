#define BS_BUILD_DLL
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game_callback_test.h"
#include "rf/notification.h"
#include "rf/ui_snapshot.h"
#include "rf/cheat_reasons.h"
#include "rf/steam_persona.hpp"
#include "rf/notification_sound.hpp"
#include "rf/native_local_user.hpp"
#include "rf/native_npc04_targets.hpp"
#include "rf/native_local_actor_values.hpp"
#include "rf/native_grab_values.hpp"
#include "rf/native_weapon_values.hpp"
#include "rf/receive_events.h"
#include "rf/diagnostic_sampling.hpp"
#include "rf/native_trace.h"
#include "rf/raw_receive_chain.hpp"
#include "rf/raw_presence_scheduler.hpp"
#include "rf/raw_plain_frame.hpp"
#include "rf/raw_value_crypto.hpp"
#include "rf/raw_admission_policy.hpp"
#include "rf/global_block_identity_values.hpp"
#include "parser_fixtures.h"
#include <vector>
#include <array>
#include <cstdio>
#include <cstring>
#include <utility>
namespace rf {bool ReadMemberDiagnosticsBusyTest();}
namespace event_source_tables {
#include "../src/static_tables.inc"
}

#ifndef BS_GAME_TESTING
#error This executable requires a private synthetic image.
#endif
#ifndef BS_GAME_CALLBACK_TESTING
#error This executable requires the compiled callback seam.
#endif
#if defined(BS_GAME_CONTROL_TESTING) || defined(BS_LOCAL_PATCH_TESTING)
#error Use real preparation and unfaulted patch transactions.
#endif

namespace fixture {

#include "../src/game_tables.inc"
}
namespace {
constexpr u32 ImageSize = 0x56F4000, Timestamp = 0x639C4DDD, RawRva = 0x19954F5;
constexpr u8 RawBytes[]{0x48, 0x8B, 0xC8, 0x41, 0xFF, 0x52, 0x10};
unsigned checks = 0, reentryChecks = 0;
u8* image = nullptr;
FixedExperimental* runtime = nullptr;

[[noreturn]] void Fail(const char* expression,unsigned line) {
    constexpr char prefix[] = "FAIL native_callbacks: ";
    DWORD written = 0;
    const HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
    WriteFile(output, prefix, static_cast<DWORD>(sizeof(prefix) - 1), &written, nullptr);
    char location[32]{};const auto count=sprintf_s(location,"line %u: ",line);
    if(count>0)WriteFile(output,location,static_cast<DWORD>(count),&written,nullptr);
    WriteFile(output, expression, static_cast<DWORD>(std::strlen(expression)), &written, nullptr);
    WriteFile(output, "\r\n", 2, &written, nullptr);
    TerminateProcess(GetCurrentProcess(), 1);
    for (;;) {}
}
#define CHECK(expression) do { ++checks; if (!(expression)) Fail(#expression,__LINE__); } while (0)




bool ReadCallbackReceive(const BsDiagnosticSamplingValues& before,u32 decision,BsReceiveEvent& event) {
    BsReceiveReadReport report{};report.size=sizeof(report);report.version=1;
    CHECK(BsReadReceiveEvents(&event,1,&report)==1 && report.status==BS_RECEIVE_READ_OK && report.count<=1 && !report.pending);
    const auto after=rf::ReadReceiveSampling();
    CHECK(after.observed==before.observed+1 && !after.reserved);
    CHECK(after.sampler_busy==before.sampler_busy && after.journal_failed==before.journal_failed);
    const bool priority=decision==BS_DROP || decision==BS_MODIFY || decision==BS_ERROR;
    if(priority) {
        CHECK(report.count==1 && after.priority_seen==before.priority_seen+1 &&
            after.priority_published==before.priority_published+1);
        CHECK(after.normal_published==before.normal_published && after.omitted==before.omitted);
    } else {
        CHECK(after.priority_seen==before.priority_seen && after.priority_published==before.priority_published);
        if(report.count)CHECK(after.normal_published==before.normal_published+1 && after.omitted==before.omitted);
        else CHECK(after.normal_published==before.normal_published && after.omitted==before.omitted+1);
    }
    return report.count==1;
}

void CreateImage() {
    image = static_cast<u8*>(VirtualAlloc(nullptr, ImageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(image != nullptr);
    IMAGE_DOS_HEADER dos{};
    dos.e_magic = IMAGE_DOS_SIGNATURE;
    dos.e_lfanew = 0x100;
    std::memcpy(image, &dos, sizeof(dos));
    IMAGE_NT_HEADERS64 nt{};
    nt.Signature = IMAGE_NT_SIGNATURE;
    nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    nt.FileHeader.TimeDateStamp = Timestamp;
    nt.FileHeader.SizeOfOptionalHeader = sizeof(nt.OptionalHeader);
    nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    nt.OptionalHeader.SizeOfImage = ImageSize;
    std::memcpy(image + dos.e_lfanew, &nt, sizeof(nt));
    for (const auto& probe : fixture::game_probes) {
        CHECK(probe.rva <= ImageSize && probe.size <= ImageSize - probe.rva);
        std::memcpy(image + probe.rva, probe.bytes, probe.size);
    }
    std::memcpy(image + RawRva, RawBytes, sizeof(RawBytes));
    DWORD previous = 0;
    CHECK(VirtualProtect(image, ImageSize, PAGE_EXECUTE_READ, &previous));
    CHECK(previous == PAGE_READWRITE);
    CHECK(FlushInstructionCache(GetCurrentProcess(), image, ImageSize));
    CHECK(BsGameTestUseImage(image) == 1);
}

void OriginalSignatures() {
    unsigned count = 0;
    for (const auto& probe : fixture::game_probes) {
        CHECK(std::memcmp(image + probe.rva, probe.bytes, probe.size) == 0);
        ++count;
    }
    CHECK(std::memcmp(image + RawRva, RawBytes, sizeof(RawBytes)) == 0);
    CHECK(count + 1 == 54);
}

void CheckReport(u32 state, u32 enabled) {
    BsGameReport report{};
    report.size = sizeof(report);
    CHECK(BsGameProbe(&report) == 1);
    CHECK(report.state == state && report.enabled == enabled);
    CHECK(report.live_validated == 0 && report.game_base == reinterpret_cast<u64>(image));
}



void InsideOriginal() {
    CHECK(runtime == rf::GameCallbackTestRuntime());
    const u32 enabled = runtime->basic.enabled;
    auto* gate = reinterpret_cast<PSRWLOCK>(&runtime->gate);
    CHECK(TryAcquireSRWLockExclusive(gate) != FALSE);
    ReleaseSRWLockExclusive(gate);
    CHECK(BsGameInstall() == 0);
    CHECK(BsGameStop() == 0);
    CHECK(runtime->basic.enabled == enabled);
    BsReceiveReadReport event_report;
    std::memset(&event_report,0xA5,sizeof(event_report));
    event_report.size=sizeof(event_report);event_report.version=1;
    CHECK(BsReadReceiveEvents(nullptr,0,&event_report)==1);
    CHECK(event_report.status==BS_RECEIVE_READ_CALLBACK && !event_report.count && !event_report.published &&
        !event_report.consumed && !event_report.lost_full && !event_report.lost_busy &&
        !event_report.pending && !event_report.capacity && !event_report.next_sequence);
    ++reentryChecks;
}

struct LifecycleCapture { unsigned calls; void* manager; void* identity; } lifecycle[3]{};
void CreateOriginal(void* manager, void* identity) {
    InsideOriginal();
    lifecycle[0].calls++;
    lifecycle[0].manager = manager;
    lifecycle[0].identity = identity;
}
void RemoveOriginal(void* manager, void* identity) {
    InsideOriginal();
    lifecycle[1].calls++;
    lifecycle[1].manager = manager;
    lifecycle[1].identity = identity;
}
void ClearOriginal(void* manager) {
    InsideOriginal();
    lifecycle[2].calls++;
    lifecycle[2].manager = manager;
}

struct IngressCapture {
    unsigned calls = 0;
    void* manager = nullptr;
    void* identity = nullptr;
    u32 channel = 0;
    const u8* frame = nullptr;
    u32 length = 0;
} ingress;
void IngressOriginal(void* manager, void* identity, u32 channel, const u8* frame, u32 length) {
    InsideOriginal();
    ++ingress.calls;
    ingress.manager = manager;
    ingress.identity = identity;
    ingress.channel = channel;
    ingress.frame = frame;
    ingress.length = length;
}

struct IngressCounts { u64 seen, dropped, stream, forwarded; };
IngressCounts Counts() {
    return {runtime->ingress_seen, runtime->ingress_dropped,
        runtime->ingress_stream, runtime->ingress_forwarded};
}
void IngressCase(u32 channel, const u8* frame, u32 length, bool forwards, bool stream) {
    const auto before = Counts();
    const auto receive_before=rf::ReadReceiveSampling();
    const unsigned calls = ingress.calls;
    const bool enabled = runtime->basic.enabled != 0;
    rf::CallGameCallbackTestIngress(nullptr, nullptr, channel, frame, length);
    CHECK(ingress.calls == calls + (forwards ? 1u : 0u));
    if (forwards) {
        CHECK(ingress.manager == nullptr && ingress.identity == nullptr);
        CHECK(ingress.channel == channel && ingress.frame == frame && ingress.length == length);
    }
    const auto after = Counts();
    CHECK(after.seen == before.seen + (enabled ? 1u : 0u));
    CHECK(after.dropped == before.dropped + (enabled && !forwards ? 1u : 0u));
    CHECK(after.stream == before.stream + (enabled && stream ? 1u : 0u));
    CHECK(after.forwarded == before.forwarded + (enabled && forwards ? 1u : 0u));
    BsReceiveEvent event{};
    const u32 decision=forwards?BS_RECEIVE_CONTINUE:BS_DROP;
    if(ReadCallbackReceive(receive_before,decision,event)) {
        CHECK(event.stage==BS_RECEIVE_NATIVE_INGRESS && event.decision==decision);
        CHECK(event.channel==channel && event.input_bytes==length && event.output_bytes==(forwards?length:0));
        CHECK(event.flags==(BS_RECEIVE_INPUT_KNOWN|BS_RECEIVE_OUTPUT_KNOWN) && !event.session_epoch);
    }
}

struct RawObject { u64* vtable; };
struct RawCapture {
    unsigned calls = 0;
    void* object = nullptr;
    u8* wire = nullptr;
    u32 capacity = 0;
    u32* received = nullptr;
    u64* sender = nullptr;
    u32 channel = 0;
    u8 result = 0;
    bool writeLength = false;
    u32 outputLength = 0;
    u64 outputSender = 0;
    bool writeWire = false;
    u8 outputByte = 0;
} raw;
u8 RawOriginal(void* object, u8* wire, u32 capacity, u32* received, u64* sender, u32 channel) {
    InsideOriginal();
    ++raw.calls;
    raw.object = object;
    raw.wire = wire;
    raw.capacity = capacity;
    raw.received = received;
    raw.sender = sender;
    raw.channel = channel;
    if (raw.writeWire && wire && capacity) wire[0] = raw.outputByte;
    if (raw.writeLength && received) *received = raw.outputLength;
    if (sender) *sender = raw.outputSender;
    return raw.result;
}
unsigned alternateRawCalls = 0;
u8 AlternateRawOriginal(void* object, u8* wire, u32 capacity, u32* received, u64* sender, u32 channel) {
    ++alternateRawCalls;
    return RawOriginal(object, wire, capacity, received, sender, channel);
}
u32 RawCase(RawObject& object, u8* wire, u32 capacity, u32* received, u64* sender, u32 channel,int policy=-1,bool invokes_original=true,u64 caller_session_tag=0) {
    const unsigned calls = raw.calls;
    const auto receive_before=rf::ReadReceiveSampling();
    const auto result = rf::CallGameCallbackTestRaw(&object, wire, capacity, received, sender, channel,caller_session_tag);
    CHECK(raw.calls == calls + (invokes_original?1:0));
    if(invokes_original) {
        CHECK(raw.object == &object && raw.wire == wire && raw.capacity == capacity);
        CHECK(raw.received == received && raw.sender == sender && raw.channel == channel);
        if (sender) CHECK(*sender == raw.outputSender);
    }
    BsReceiveEvent event{};
    const u32 decision=policy>=0?static_cast<u32>(policy):static_cast<u32>(result?BS_RECEIVE_CONTINUE:BS_RECEIVE_NO_DELIVERY);
    if(ReadCallbackReceive(receive_before,decision,event)) {
        CHECK(event.stage==BS_RECEIVE_NATIVE_RAW && event.decision==decision);
        CHECK(event.channel==channel && event.buffer_capacity==capacity && event.return_value==result);
        CHECK(event.flags==(policy>=0?static_cast<u32>(BS_RECEIVE_POLICY_RESULT):0u) && !event.input_bytes && !event.output_bytes && !event.session_epoch);
    }
    return result;
}

void CheckEmptySession() {
    CHECK(runtime->session == 0);
    CHECK(runtime->table.lobby == 0 && runtime->table.host == 0);
    CHECK(runtime->table.last_generation == 0);
    for (const auto& peer : runtime->table.peers) CHECK(peer.active == 0);
}

void LifecycleCases() {
    CHECK(!rf::CallGameCallbackTestLifecycle(3, nullptr, nullptr));
    const u64 firstRevision = runtime->revision;
    const u64 initialEpoch = runtime->table.epoch;
    CHECK(rf::CallGameCallbackTestLifecycle(0, nullptr, nullptr));
    CHECK(runtime->revision == firstRevision + 1 && runtime->table.epoch == initialEpoch);
    CHECK(lifecycle[0].calls == 1 && lifecycle[1].calls == 0 && lifecycle[2].calls == 0);
    CHECK(lifecycle[0].manager == nullptr && lifecycle[0].identity == nullptr);
    
    
    CHECK(rf::CallGameCallbackTestLifecycle(1, nullptr, nullptr));
    CHECK(runtime->revision == firstRevision + 2 && runtime->table.epoch == runtime->revision);
    CHECK(lifecycle[0].calls == 1 && lifecycle[1].calls == 1 && lifecycle[2].calls == 0);
    CHECK(lifecycle[1].manager == nullptr && lifecycle[1].identity == nullptr);
    CheckEmptySession();
    CHECK(rf::CallGameCallbackTestLifecycle(2, nullptr, nullptr));
    CHECK(runtime->revision == firstRevision + 3 && runtime->table.epoch == runtime->revision);
    CHECK(lifecycle[0].calls == 1 && lifecycle[1].calls == 1 && lifecycle[2].calls == 1);

    CHECK(lifecycle[2].manager == nullptr);
    CheckEmptySession();
    
    
}

void IngressCases() {
    const std::array<u8, 3> fragment{0xFF, 0x40, 0xFE};
    const std::array<u32, 4> frames{0x27, 0, 3, 0};
    const std::array<u32, 2> appEnvelope{0x27, 0};
    const std::array<u32, 2> badLength{1, 1};
    const auto savedFragment = fragment;
    const auto savedFrames = frames;
    IngressCase(2, fragment.data(), static_cast<u32>(fragment.size()), true, true);
    IngressCase(2, reinterpret_cast<const u8*>(frames.data()), sizeof(frames), true, true);
    IngressCase(2, nullptr, 0, true, true);
    
    
    IngressCase(0, reinterpret_cast<const u8*>(appEnvelope.data()), sizeof(appEnvelope), true, false);
    IngressCase(0, reinterpret_cast<const u8*>(badLength.data()), sizeof(badLength), false, false);
    IngressCase(0, nullptr, 1, false, false);
    IngressCase(8, fragment.data(), static_cast<u32>(fragment.size()), false, false);
    IngressCase(2, fragment.data(), 0x80000000u, false, false);
    CHECK(fragment == savedFragment && frames == savedFrames);
    const auto counts = Counts();
    CHECK(counts.seen == 8 && counts.dropped == 4 && counts.stream == 3 && counts.forwarded == 4);
}

void RawCases(RawObject& object) {
    std::array<u8, 16> wire{};
    u64 sender = 0;
    raw.outputSender = 0x1122334455667788ull;
    auto* inaccessibleLength = static_cast<u32*>(VirtualAlloc(nullptr, 0x1000,
        MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS));
    CHECK(inaccessibleLength != nullptr);
    raw.result = 0;
    raw.writeLength = false;
    CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), inaccessibleLength, &sender, 7) == 0);
    CHECK(RawCase(object, nullptr, 0, nullptr, nullptr, 0) == 0);
    
    
    raw.result = 0xA5;
    raw.writeLength = true;
    raw.outputLength = 1;
    u32 received = 0xCCCCCCCC;
    for (u8 kind = 0; kind <= 3; ++kind) {
        wire.fill(0);
        wire[0] = kind;
        const auto saved = wire;
        CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), &received, &sender, 3) == 0);
        CHECK(received == 0 && wire == saved);
    }
    wire[0] = 0x40;
    raw.outputLength = 7;
    CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), &received, &sender, 2) == 0xA5);
    CHECK(received == 7);
    
    
    wire[0] = 4;
    raw.outputLength = 1;
    CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), &received, &sender, 0) == 0);
    CHECK(received == 0 && wire[0] == 4);
    wire[0] = 0x42;
    raw.outputLength = 7;
    CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), &received, &sender, 0) == 0);
    CHECK(received == 0);
    wire[0] = 0x40;
    raw.outputLength = 6;
    CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), &received, &sender, 0) == 0);
    CHECK(received == 0);
    wire[0] = 0;
    raw.outputLength = 0;
    CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), &received, &sender, 0) == 0);
    CHECK(received == 0);
    raw.outputLength = static_cast<u32>(wire.size()) + 1;
    CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), &received, &sender, 0) == 0);
    CHECK(received == 0);
    raw.outputLength = 0x80000000u;
    CHECK(RawCase(object, wire.data(), 0xFFFFFFFFu, &received, &sender, 0) == 0);
    CHECK(received == 0);
    raw.outputLength = 1;
    CHECK(RawCase(object, nullptr, 1, &received, &sender, 0) == 0);
    CHECK(received == 0);
    CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), nullptr, &sender, 0) == 0);
    
}

void StoppedCases(RawObject& object) {
    const auto before = Counts();
    IngressCase(8, nullptr, 1, true, false);
    const auto after = Counts();
    CHECK(before.seen == after.seen && before.dropped == after.dropped &&
        before.stream == after.stream && before.forwarded == after.forwarded);
    std::array<u8, 1> wire{7};
    u32 received = 0;
    u64 sender = 0;
    raw.result = 0xE7;
    raw.writeLength = true;
    raw.outputLength = 9;
    CHECK(RawCase(object, wire.data(), static_cast<u32>(wire.size()), &received, &sender, 0xAABBCCDD) == 0xE7);
    CHECK(received == 9 && wire[0] == 7);
}
void InactiveMirrorCases(RawObject& object) {
    const auto before=Counts();const auto calls=ingress.calls;
    CHECK(runtime->basic.enabled==0);
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&runtime->basic.enabled),1);
    const auto receive_before=rf::ReadReceiveSampling();
    rf::CallGameCallbackTestIngress(nullptr,nullptr,8,nullptr,1);
    CHECK(ingress.calls==calls+1 && ingress.channel==8 && ingress.frame==nullptr && ingress.length==1);
    BsReceiveEvent event{};
    if(ReadCallbackReceive(receive_before,BS_RECEIVE_CONTINUE,event))
        CHECK(event.stage==BS_RECEIVE_NATIVE_INGRESS && event.decision==BS_RECEIVE_CONTINUE);
    std::array<u8,1> wire{7};u32 received=0;u64 sender=0;
    CHECK(RawCase(object,wire.data(),1,&received,&sender,7)==0xE7);
    CHECK(received==9 && wire[0]==7);
    const auto after=Counts();
    CHECK(after.seen==before.seen && after.dropped==before.dropped &&
        after.stream==before.stream && after.forwarded==before.forwarded);
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&runtime->basic.enabled),0);
}
void RawBindingAndReturnOrder(RawObject& first) {
    std::array<u8,2> wire{4,0};
    u32 received=0;
    u64 sender=0;
    raw.result=0xA5;raw.writeLength=true;raw.outputLength=2;
    raw.writeWire=true;raw.outputByte=2;
    
    
    CHECK(RawCase(first,wire.data(),2,&received,&sender,2)==0xA5);
    CHECK(wire[0]==2 && received==2);
    raw.outputByte=4;
    CHECK(RawCase(first,wire.data(),2,&received,&sender,2)==0);
    CHECK(wire[0]==4 && received==0);
    raw.outputByte=2;
    std::array<u64,3> alternateTable{0,0,reinterpret_cast<u64>(&AlternateRawOriginal)};
    RawObject second{alternateTable.data()};
    const auto alternateBefore=alternateRawCalls;
    CHECK(RawCase(second,wire.data(),2,&received,&sender,2)==0xA5);
    CHECK(alternateRawCalls==alternateBefore+1);
    CHECK(RawCase(first,wire.data(),2,&received,&sender,2)==0xA5);
    CHECK(alternateRawCalls==alternateBefore+1);
    
    
    const auto saved=first.vtable[2];
    first.vtable[2]=reinterpret_cast<u64>(&AlternateRawOriginal);
    CHECK(RawCase(first,wire.data(),2,&received,&sender,2)==0xA5);
    CHECK(alternateRawCalls==alternateBefore+2);
    first.vtable[2]=saved;
    CHECK(RawCase(first,wire.data(),2,&received,&sender,2)==0xA5);
    CHECK(alternateRawCalls==alternateBefore+2);
    raw.writeWire=false;
}
}

namespace {
struct OwnedFixtureCodec final:rf::RawWireCodec {
    unsigned decodes=0,encodes=0;
    u64 observed_tag=0;
    bool Decode(const rf::RawCodecContext& context,const u8* wire,u32 length,u32,rf::RawDecoded& out) noexcept override {
        observed_tag=context.caller_session_tag;
        ++decodes;if(length!=9)return false;
        out.message=0x3d;out.payload.assign(wire+1,wire+length);return true;
    }
    bool Encode(const rf::RawCodecContext& context,const u8*,u32,const rf::RawDecoded&,const std::vector<u8>& payload,std::vector<u8>& wire) noexcept override {
        CHECK(context.caller_session_tag==observed_tag);
        ++encodes;wire.assign(1,0x40);wire.insert(wire.end(),payload.begin(),payload.end());return true;
    }
};
bool ownedRaise=false;
u8 OwnedRawOriginal(void* object,u8* wire,u32 capacity,u32* received,u64* sender,u32 channel) {
    const u8 result=RawOriginal(object,wire,capacity,received,sender,channel);
    if(ownedRaise)RaiseException(0xE0425302,0,0,nullptr);
    return result;
}
DWORD OwnedRaisingCall(RawObject* object,u8* wire,u32* length,u64* sender) {
    __try {rf::CallGameCallbackTestRaw(object,wire,16,length,sender,0);}
    __except(EXCEPTION_EXECUTE_HANDLER){return GetExceptionCode();}
    return 0;
}
unsigned ct_reads=0,ct_logs=0,ct_depth=0;
u8* outer_sink=nullptr;
u8 CtReadFixture(void* session,u8* sink,u32 cap) {
    CHECK(session==reinterpret_cast<void*>(0x1234) && sink && cap==rf::CtStrictRawWireLimit);
    ++ct_reads;
    if(!ct_depth) {
        outer_sink=sink;++ct_depth;
        CHECK(rf::CallCtDrainTest(session,0x20000)==reinterpret_cast<u64>(image+0x1997541));
        --ct_depth;
    } else CHECK(sink!=outer_sink);
    std::memset(sink,0x5a,cap);return 1;
}
void CtLogFixture(const char* format,u32 size) {
    CHECK(format==reinterpret_cast<const char*>(image+0x19974ec+7+0x20cad5d) && size==0x20000);
    ++ct_logs;
}
void CtSupplementCases() {
    BsGameExecutionReport before{};before.size=sizeof(before);before.version=1;
    CHECK(BsGameReadExecution(nullptr)==0);
    CHECK(BsGameReadExecution(&before)==1);
    BsGameExecutionReport invalid{};invalid.size=sizeof(invalid);invalid.version=9;
    CHECK(BsGameReadExecution(&invalid)==0 && invalid.version==9);
    CHECK(BsGameInstall()==1);
    rf::BindCtSupplementTestSources(&CtReadFixture,&CtLogFixture);
    std::array<u64,16> world{};std::array<u64,42> slots{};
    std::array<u8,0x1fb0> actor{};std::array<u32,8> data{};
    const u64 table=reinterpret_cast<u64>(slots.data()),a=reinterpret_cast<u64>(actor.data()),d=reinterpret_cast<u64>(data.data());
    world[8]=table;slots[0]=1;slots[7]=a;std::memcpy(actor.data()+0x1fa0,&d,8);
    DWORD old=0;CHECK(VirtualProtect(image+rf::SupplementWorldRva,8,PAGE_READWRITE,&old));
    const u64 w=reinterpret_cast<u64>(world.data());std::memcpy(image+rf::SupplementWorldRva,&w,8);
    DWORD ignored=0;CHECK(VirtualProtect(image+rf::SupplementWorldRva,8,old,&ignored));
    rf::ResetRawSupplement();BsGamePollSupplement();CHECK(rf::RawSupplementActive());
    CHECK(rf::CallCtDrainTest(reinterpret_cast<void*>(0x1234),0x20000)==reinterpret_cast<u64>(image+0x1997541));
    CHECK(ct_reads==2 && ct_logs==0);
    for(unsigned i=0;i<8;++i)CHECK(rf::CallCtYieldTest(1)==reinterpret_cast<u64>(image+((i%4==3)?0x1997561:0x19974d2)));
    CHECK(rf::CallCtYieldTest(0)==reinterpret_cast<u64>(image+0x1997561));
    const auto skip=rf::CallCtCopyTest(nullptr,actor.data(),8);
    const auto forward=rf::CallCtCopyTest(actor.data(),data.data(),8);
    CHECK(skip!=forward);
    const u8 skip_bytes[]{0x48,0x89,0xc8,0xc3};
    CHECK(std::memcmp(reinterpret_cast<void*>(skip),skip_bytes,sizeof(skip_bytes))==0);
    CHECK(std::memcmp(reinterpret_cast<void*>(forward),fixture::ct_copy_original,sizeof(fixture::ct_copy_original))==0);
    slots[7]=0;rf::ResetRawSupplement();BsGamePollSupplement();CHECK(!rf::RawSupplementActive());
    CHECK(rf::CallCtDrainTest(reinterpret_cast<void*>(0x1234),0x20000)==reinterpret_cast<u64>(image+0x1997541));
    CHECK(ct_reads==2 && ct_logs==1);
    CHECK(rf::CallCtCopyTest(nullptr,nullptr,0)==forward);
    for(unsigned i=0;i<5;++i)CHECK(rf::CallCtYieldTest(1)==reinterpret_cast<u64>(image+0x19974d2));
    BsGameExecutionReport after{};after.size=sizeof(after);after.version=1;
    CHECK(BsGameReadExecution(&after)==1);
    CHECK(after.hook_count==32 && after.enabled==1 && after.supplement_active==0);
    CHECK(!after.native_crypto_bound && !after.native_members_bound && !after.native_facts_bound);
    CHECK(after.drain_entries-before.drain_entries==3 && after.drain_reads-before.drain_reads==2);
    CHECK(after.yield_entries-before.yield_entries==14 && after.yield_budget_exits-before.yield_budget_exits==2);
    CHECK(after.copy_active-before.copy_active==2 && after.copy_skipped-before.copy_skipped==1);
    CHECK(after.raw_entries>0 && after.ingress_entries>0 && after.owned_policy_calls>0);
    CHECK(BsGameStop()==1);
    CHECK(BsGameReadExecution(&after)==1 && after.enabled==0 && after.hook_count==0 && after.supplement_active==0);
    CHECK(VirtualProtect(image+rf::SupplementWorldRva,8,PAGE_READWRITE,&old));
    const u64 zero=0;std::memcpy(image+rf::SupplementWorldRva,&zero,8);
    CHECK(VirtualProtect(image+rf::SupplementWorldRva,8,old,&ignored));
}
std::vector<u8> crypto_plain;
unsigned cipher_calls=0;std::int32_t cipher_result=7;bool cipher_stop=false,cipher_restart=false;
DWORD WINAPI RestartCipherFixture(void*) {
    CHECK(BsGameStop()==1);CHECK(BsGameInstall()==1);return 0;
}
std::int32_t CipherFixture(void* object,u8* output,u32 capacity,const u8* input,u64 length,const u8* nonce,u64 nonce_length) {
    CHECK(object==&cipher_calls && input==crypto_plain.data() && nonce==crypto_plain.data());
    CHECK(length==crypto_plain.size() && capacity>=length && nonce_length==16);
    ++cipher_calls;
    
    if(cipher_stop)CHECK(BsGameStop()==0);
    if(cipher_restart) {
        const HANDLE worker=CreateThread(nullptr,0,&RestartCipherFixture,nullptr,0,nullptr);CHECK(worker);
        CHECK(WaitForSingleObject(worker,10000)==WAIT_OBJECT_0);CHECK(CloseHandle(worker));
    }
    if(cipher_result>=0)std::memcpy(output,crypto_plain.data(),crypto_plain.size());
    return cipher_result;
}
void CryptoFrame(u32 message,u32 size) {
    crypto_plain.assign(12+size,0);
    std::memcpy(crypto_plain.data()+4,&message,4);std::memcpy(crypto_plain.data()+8,&size,4);
    if(message==0x18 && size>=6){crypto_plain[12]=1;crypto_plain[13]=1;}
    u32 crc=0xffffffffu;
    
    for(size_t i=4;i<crypto_plain.size();++i){crc^=crypto_plain[i];for(unsigned bit=0;bit<8;++bit)crc=(crc>>1)^((crc&1)?0xedb88320u:0u);}
    crc=~crc;std::memcpy(crypto_plain.data(),&crc,4);
}
void NativeCryptoCases() {
    CHECK(BsGameInstall()==1);
    BsGameCryptoReport before{};before.size=sizeof(before);before.version=1;
    CHECK(BsGameReadCrypto(nullptr)==0 && BsGameReadCrypto(&before)==1 && before.installed && before.enabled);
    auto run=[](u32 header=0x40) {
        std::vector<u8> output(crypto_plain.size(),0xa5);
        auto result=rf::CallNativeDecryptTest(&cipher_calls,output.data(),static_cast<u32>(output.size()),
            crypto_plain.data(),crypto_plain.size(),crypto_plain.data(),16,&CipherFixture,header);
        return std::make_pair(result,output);
    };
    CryptoFrame(0x14,0xb0);cipher_stop=true;
    auto result=run();CHECK(result.first==7 && result.second==crypto_plain);cipher_stop=false;
    CryptoFrame(0x27,4);result=run();CHECK(result.first<0);
    CryptoFrame(0x3d,8);u32 id=0xc12;std::memcpy(crypto_plain.data()+16,&id,4);
    u32 crc=0xffffffffu;for(size_t i=4;i<crypto_plain.size();++i){crc^=crypto_plain[i];for(unsigned b=0;b<8;++b)crc=(crc>>1)^((crc&1)?0xedb88320u:0u);}crc=~crc;std::memcpy(crypto_plain.data(),&crc,4);
    result=run();CHECK(result.first==7);
    std::memcpy(&id,result.second.data()+16,4);CHECK(id==0xffffffffu);
    crc=0xffffffffu;for(size_t i=4;i<result.second.size();++i){crc^=result.second[i];for(unsigned b=0;b<8;++b)crc=(crc>>1)^((crc&1)?0xedb88320u:0u);}crc=~crc;
    u32 stored=0;std::memcpy(&stored,result.second.data(),4);CHECK(stored==crc);
    
    crypto_plain[0]^=1;result=run();CHECK(result.first<0);
    CryptoFrame(0x14,0xb0);crypto_plain[8]^=1;result=run();CHECK(result.first<0);
    CryptoFrame(0x18,4);result=run();CHECK(result.first<0); 
    CryptoFrame(0x18,6);result=run();CHECK(result.first==7 && result.second==crypto_plain); 
    CryptoFrame(0x27,4);result=run(0x41);CHECK(result.first==7 && result.second==crypto_plain); 
    cipher_result=-3;result=run();CHECK(result.first==-3);cipher_result=7;
    const auto previous=cipher_calls;
    std::array<u8,24> scratch{};
    CHECK(rf::CallNativeDecryptTest(&cipher_calls,scratch.data(),1,crypto_plain.data(),crypto_plain.size(),crypto_plain.data(),16,&CipherFixture,0x40)<0);
    CHECK(cipher_calls==previous);
    BsGameCryptoReport after{};after.size=sizeof(after);after.version=1;
    CHECK(BsGameReadCrypto(&after)==1);
    CHECK(after.entries-before.entries==10 && after.original_calls-before.original_calls==9);
    CHECK(after.native_failures-before.native_failures==1 && after.checked-before.checked==5);
    CHECK(after.dropped-before.dropped==5 && after.modified-before.modified==1 && after.uncovered-before.uncovered==2);
    
    cipher_restart=true;result=run();cipher_restart=false;
    CHECK(result.first==7 && result.second==crypto_plain);
    CHECK(BsGameReadCrypto(&after)==1 && after.stale>before.stale);
    
    const auto before_oversize=cipher_calls;
    crypto_plain.assign(1024*1024+1,0);result=run(0x41);CHECK(result.first<0 && cipher_calls==before_oversize);
    
    
    CryptoFrame(0x31,32);fixture::Put<u16>(crypto_plain,14,1);
    fixture::Put<u32>(crypto_plain,16,8);fixture::Put<u32>(crypto_plain,20,0x00d121ac);
    u32 event_crc=0xffffffffu;
    for(size_t at=4;at<crypto_plain.size();++at){event_crc^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)event_crc=(event_crc>>1)^((event_crc&1)?0xedb88320u:0u);}
    fixture::Put(crypto_plain,0,~event_crc);
    const auto before_event_cipher=cipher_calls;
    result=run();CHECK(result.first<0 && result.second==crypto_plain && cipher_calls==before_event_cipher+1);
    CryptoFrame(0x27,4);
    CHECK(BsGameStop()==1);
    result=run();CHECK(result.first==7 && result.second==crypto_plain); 
    CHECK(BsGameReadCrypto(&after)==1 && !after.installed && !after.enabled && after.stale>before.stale);
}
std::array<u8,16> raw_fixture_key{},raw_fixture_nonce{};
unsigned raw_fixture_original_calls=0;
std::int32_t raw_fixture_return=9;
void* raw_fixture_rejoin_identity=nullptr;
std::int32_t RawCipherFixture(void*,u8* out,u32 capacity,const u8* input,u64 size,const u8*,u64 nonce_size) {
    ++raw_fixture_original_calls;CHECK(capacity>=size && nonce_size==16);
    std::vector<u8> plain;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,input,static_cast<u32>(size),plain));
    std::memcpy(out,plain.data(),plain.size());
    if(raw_fixture_rejoin_identity) {
        auto* identity=raw_fixture_rejoin_identity;raw_fixture_rejoin_identity=nullptr;
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,identity));
        CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,identity));
    }
    return raw_fixture_return;
}
void IndependentRawCases() {
    CHECK(BsGameInstall()==1);
    const u64 base=reinterpret_cast<u64>(image);
    std::array<u64,3> key{base+0x3a28240,reinterpret_cast<u64>(raw_fixture_key.data()),16};
    std::array<u64,1> mode{base+0x3a85fe8};
    std::array<u64,3> algorithm{base+0x3a861c0,reinterpret_cast<u64>(key.data()),reinterpret_cast<u64>(mode.data())};
    std::array<u64,2> wrapper{base+0x3a85c78,reinterpret_cast<u64>(algorithm.data())};
    BsGameRawCryptoReport before{};before.size=sizeof(before);before.version=1;
    CHECK(BsGameReadRawCrypto(&before)==1 && before.configured && before.installed);
    auto run=[&](u32 message,u32 payload) {
        CryptoFrame(message,payload);
        if(message==0x3d){const u32 id=0xc12;std::memcpy(crypto_plain.data()+16,&id,4);u32 crc=0xffffffffu;for(size_t i=4;i<crypto_plain.size();++i){crc^=crypto_plain[i];for(unsigned b=0;b<8;++b)crc=(crc>>1)^((crc&1)?0xedb88320u:0u);}crc=~crc;std::memcpy(crypto_plain.data(),&crc,4);}
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        const auto original=wire;std::vector<u8> out(wire.size());
        const auto result=rf::CallNativeDecryptTest(wrapper.data(),out.data(),static_cast<u32>(out.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40);
        if(message==0x27){CHECK(result<0 && wire==original);}
        else if(message==0x3d){u32 id=0;std::memcpy(&id,out.data()+16,4);CHECK(result==9 && id==0xffffffffu && wire!=original);}
        else CHECK(result==9 && wire==original && out==crypto_plain);
    };
    run(0x3d,8);run(0x27,4);run(0x14,0xb0);run(0x18,6);
    BsGameRawCryptoReport after{};after.size=sizeof(after);after.version=1;CHECK(BsGameReadRawCrypto(&after)==1);
    CHECK(after.attempts-before.attempts==4 && after.decoded-before.decoded==4);
    CHECK(after.reencoded-before.reencoded==1 && after.dropped-before.dropped==1 && after.uncovered-before.uncovered==1);
    CHECK(raw_fixture_original_calls==3);CHECK(BsGameStop()==1);
}
bool member_remove_during_original=false;
u32 member_returned=0xb0,member_source_fault=0,member_lock_depth=0,member_reference_count=1;
std::array<u64,2> member_type_node{};
std::array<u64,2> member_other_type_node{};
bool member_bad_type=false;
u64 member_expected_type=reinterpret_cast<u64>(member_type_node.data());
u64 MemberBackingType(void*) {return member_bad_type?reinterpret_cast<u64>(member_other_type_node.data()):member_expected_type;}
int MemberFixtureRead(void*,u64 address,void* out,u32 bytes) {
    SIZE_T count=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),out,bytes,&count) && count==bytes;
}
struct NpcMutationFixture {u64 address=0;u32 reads=0;};
struct NpcWorldMixFixture {u64 cell=0,first=0,second=0;u32 reads=0;};
int NpcWorldMixRead(void* context,u64 address,void* out,u32 bytes) {
    auto& source=*static_cast<NpcWorldMixFixture*>(context);
    if(address==source.cell && bytes==8) {
        ++source.reads;const u64 world=(source.reads==2 || source.reads==4)?source.second:source.first;
        std::memcpy(out,&world,8);return 1;
    }
    return MemberFixtureRead(nullptr,address,out,bytes);
}
int NpcChangingFixtureRead(void* context,u64 address,void* out,u32 bytes) {
    auto& mutation=*static_cast<NpcMutationFixture*>(context);
    const int result=MemberFixtureRead(nullptr,address,out,bytes);
    if(result && address==mutation.address && bytes==4 && mutation.reads++==0)
        ++*reinterpret_cast<u32*>(address); 
    return result;
}
int LocalAreaChangingRead(void* context,u64 address,void* out,u32 bytes) {
    auto& mutation=*static_cast<NpcMutationFixture*>(context);
    const int result=MemberFixtureRead(nullptr,address,out,bytes);
    if(result && address==mutation.address && bytes==1 && mutation.reads++==0)++*reinterpret_cast<u8*>(address);
    return result;
}
int GrabChangingRead(void* context,u64 address,void* out,u32 bytes) {
    auto& mutation=*static_cast<NpcMutationFixture*>(context);
    const int result=MemberFixtureRead(nullptr,address,out,bytes);
    if(result && address==mutation.address && bytes==12 && mutation.reads++==0)
        *reinterpret_cast<float*>(address)+=1.0f; 
    return result;
}
void* session_fixture_lock=nullptr;int session_fixture_depth=0;
void MemberEnter(void* lock,u32 timeout){CHECK(timeout==0xffffffffu);if(lock==session_fixture_lock)++session_fixture_depth;else ++member_lock_depth;}
void MemberLeave(void* lock){if(lock==session_fixture_lock){CHECK(session_fixture_depth>0);--session_fixture_depth;}else{CHECK(member_lock_depth>0);--member_lock_depth;}}
u64 current_fixture_owner=123;u32 current_owner_queries=0;bool change_fixture_owner=false,raise_fixture_owner=false;
void* current_owner_reentry_first=nullptr;
void* current_owner_reentry_second=nullptr;
u64 current_owner_reentry_value=0;
std::array<u64,36> matchmaking_fixture_table{};
u64 matchmaking_fixture_service=0;
u64* CurrentOwnerFixture(void* service,u64* out,u64 lobby) {
    CHECK(service==&matchmaking_fixture_service && lobby==42 && session_fixture_depth==1);
    if(raise_fixture_owner)RaiseException(0xe0421001,0,0,nullptr);
    if(current_owner_queries==1 && current_owner_reentry_first) {
        std::memcpy(current_owner_reentry_first,&current_owner_reentry_value,8);
        if(current_owner_reentry_second)std::memcpy(current_owner_reentry_second,&current_owner_reentry_value,8);
    }
    *out=change_fixture_owner && (current_owner_queries&1)?456:current_fixture_owner;
    ++current_owner_queries;return out;
}
void* CurrentMatchmakingFixture(){return &matchmaking_fixture_service;}
void* lobby_fixture_remove_identity=nullptr;
bool lobby_fixture_fault=false;
u64 lobby_fixture_expected=42;
u64* LobbyOwnerFixture(void* service,u64* out,u64 lobby) {
    CHECK(service==&matchmaking_fixture_service && lobby==lobby_fixture_expected && session_fixture_depth==0);
    *out=current_fixture_owner;return out;
}
int LobbyCountFixture(void* service,u64 lobby) {
    CHECK(service==&matchmaking_fixture_service && lobby==lobby_fixture_expected && session_fixture_depth==0);
    if(lobby_fixture_fault)RaiseException(0xe0421001,0,0,nullptr);
    if(lobby_fixture_remove_identity) {
        auto* identity=lobby_fixture_remove_identity;lobby_fixture_remove_identity=nullptr;
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,identity));
    }
    return 2;
}
u64* LobbyMemberFixture(void* service,u64* out,u64 lobby,int index) {
    CHECK(service==&matchmaking_fixture_service && lobby==lobby_fixture_expected && index>=0 && index<2);
    *out=index==0?456u:123u;return out;
}
std::array<u64,13> local_client_table{};
std::array<u64,3> local_user_table{};
std::vector<u64> global_block_fixture_values;
bool global_block_fixture_available=false;
u32 global_block_fixture_queries=0;
void* global_block_fixture_identity=nullptr;
bool global_block_fixture_rejoin=false;
bool GlobalBlockLookupFixture(u64 identity,bool& matched) {
    ++global_block_fixture_queries;matched=false;
    if(global_block_fixture_rejoin) {
        global_block_fixture_rejoin=false;
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,global_block_fixture_identity));
        CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,global_block_fixture_identity));
    }
    if(!global_block_fixture_available)return false;
    matched=rf::MatchGlobalBlockIdentityValues(global_block_fixture_values,identity);return true;
}
std::array<u64,6> friend_relationship_table{};u64 friend_relationship_object=0;
int friend_relationship_value=0,friend_relationship_queries=0;
u64 friend_relationship_expected=123;
u64 local_client_object=0,local_user_object=0,local_fixture_identity=456;
int local_fixture_user=5,local_fixture_pipe=6,local_fixture_mode=0,local_user_reads=0,local_identity_reads=0;
int LocalUserHandleFixture(){return local_fixture_mode==3 && local_user_reads++?7:local_fixture_user;}
int LocalPipeHandleFixture(){return local_fixture_pipe;}
void* LocalFactoryFixture(const char* version,int* result) {
    CHECK(std::strcmp(version,"SteamClient020")==0 && !result);
    return local_fixture_mode==1?nullptr:&local_client_object;
}
void* LocalGenericFixture(void* client,int user,int pipe,const char* version) {
    CHECK(client==&local_client_object && user==5 && pipe==6);
    if(std::strcmp(version,"SteamFriends017")==0)return local_fixture_mode==2?nullptr:&friend_relationship_object;
    CHECK(std::strcmp(version,"SteamUser021")==0);
    return local_fixture_mode==2?nullptr:&local_user_object;
}
int FriendRelationshipFixture(void* service,u64 identity) {
    CHECK(service==&friend_relationship_object && identity==friend_relationship_expected);++friend_relationship_queries;return friend_relationship_value;
}
u64* LocalIdentityFixture(void* user,u64* out) {
    CHECK(user==&local_user_object);++local_identity_reads;*out=local_fixture_identity;return out;
}
bool LocalValueFixture(u64& out) {
    const rf::NativeLocalUserMethods methods{&LocalUserHandleFixture,&LocalPipeHandleFixture,&LocalFactoryFixture,&MemberFixtureRead};
    return rf::CopyNativeLocalUser(methods,out);
}
bool SessionFaultInvoke(const rf::NativeMemberIdentityMethods* source,void* session,void* member,rf::CurrentRawSessionValues* out) {
    __try {return rf::CopyCurrentRawSession(*source,&CurrentMatchmakingFixture,session,member,123,*out);}
    __except(GetExceptionCode()==0xe0421001?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH){return false;}
}
void* MemberAcquire(void* wrapper,void** out) {
    CHECK(member_lock_depth==1);const auto backing=*static_cast<u64*>(wrapper);
    *out=*reinterpret_cast<void**>(backing+0x18);++member_reference_count;
    if(member_source_fault==1)RaiseException(0xe0421001,0,0,nullptr);
    return out;
}
void MemberRelease(void** value){CHECK(*value && member_reference_count>=2);--member_reference_count;*value=nullptr;}
u64 MemberScalar(void* identity){
    CHECK(member_lock_depth==0 && member_reference_count>=2); 
    if(member_source_fault==2)RaiseException(0xe0421001,0,0,nullptr);
    return *static_cast<u64*>(identity);
}
u32 MemberSourceFaultInvoke(void* wrapper,u8* bytes,u32 length) {
    __try {BsGameTestConsume(nullptr,wrapper,0x14,bytes,length);return 0;}
    __except(GetExceptionCode()==0xe0421001?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH){return GetExceptionCode();}
}
void* member_rebuild_manager_during_original=nullptr;
u32 MemberObservationOriginal(void*,void* identity,u32,u8*,u32) {
    if(member_remove_during_original)CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,identity));
    if(member_rebuild_manager_during_original) {
        auto* manager=member_rebuild_manager_during_original;member_rebuild_manager_during_original=nullptr;
        CHECK(rf::CallGameCallbackTestLifecycle(0,manager,identity));
    }
    return member_returned;
}
BsGameMemberObservationReport MemberReport() {
    BsGameMemberObservationReport r{};r.size=sizeof(r);r.version=1;
    CHECK(BsGameReadMemberObservations(&r)==1 && r.policy_bound);return r;
}
void MemberObservationCases() {
    CHECK(BsGameInstall()==1);
    const auto saved=runtime->basic.original;BsGameTestOriginal(&MemberObservationOriginal);
    u64 identity=123;
    std::array<u64,3> type_vtable{0,0,reinterpret_cast<u64>(&MemberBackingType)};
    std::array<u64,4> backing{};backing[0]=reinterpret_cast<u64>(type_vtable.data());backing[3]=reinterpret_cast<u64>(&identity);
    std::array<u64,5> lock_vtable{0,0,reinterpret_cast<u64>(&MemberEnter),0,reinterpret_cast<u64>(&MemberLeave)};
    struct Wrapper {u64 backing,lock;};
    Wrapper wrapper{reinterpret_cast<u64>(backing.data()),reinterpret_cast<u64>(lock_vtable.data())};
    rf::NativeMemberIdentityMethods source{};
    source.acquire=&MemberAcquire;source.release=&MemberRelease;source.scalar=&MemberScalar;
    source.enter=&MemberEnter;source.leave=&MemberLeave;source.read=&MemberFixtureRead;
    source.lock_vtable=wrapper.lock;source.expected_type_slot=reinterpret_cast<u64>(&member_expected_type);
    source.image_base=1;source.image_size=~u64{1};
    {
        
        
        
        u64 same_sid_other_identity=identity;
        auto other_backing=backing;
        other_backing[3]=reinterpret_cast<u64>(&same_sid_other_identity);
        Wrapper other_wrapper{reinterpret_cast<u64>(other_backing.data()),wrapper.lock};
        u64 first_sid=0,second_sid=0;rf::NativeMemberIdentityLease retained{};
        CHECK(rf::CopyRetainedNativeMemberIdentity(source,&wrapper,first_sid,&retained));
        CHECK(rf::CopyRetainedNativeMemberIdentity(source,&other_wrapper,second_sid));
        CHECK(first_sid==second_sid && backing[3]!=other_backing[3] &&
            !rf::MatchesNativeMemberIdentityLease(source,&other_wrapper,retained) &&
            rf::MatchesNativeMemberIdentityLease(source,&wrapper,retained));
        rf::ReleaseNativeMemberIdentityLease(retained);
        CHECK(member_lock_depth==0 && member_reference_count==1 && !retained.reference);
    }
    CHECK(rf::BindNativeMemberIdentityTestMethods(&source));
    std::array<u8,0xb0> bytes{};
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    auto r=MemberReport();const auto epoch=r.epoch;
    CHECK(r.active==0 && r.pending==1);
    CHECK(BsGameTestConsume(nullptr,&wrapper,0x14,bytes.data(),static_cast<u32>(bytes.size()))==bytes.size());
    r=MemberReport();CHECK(r.active==1 && r.pending==0 && r.matched>0);
    const auto matched_before_duplicate=r.matched;
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    r=MemberReport();
    CHECK(r.active==1 && r.pending==0 && r.matched==matched_before_duplicate && r.epoch==epoch);
    member_remove_during_original=true;
    
    CHECK(BsGameTestConsume(nullptr,&wrapper,0x14,bytes.data(),static_cast<u32>(bytes.size()))==0);
    member_remove_during_original=false;
    r=MemberReport();CHECK(r.active==0 && r.epoch==epoch && r.stale>0);
    const auto matched=r.matched;
    CHECK(BsGameTestConsume(nullptr,&wrapper,0x14,bytes.data(),static_cast<u32>(bytes.size()))==0);
    CHECK(MemberReport().matched==matched);
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    CHECK(BsGameTestConsume(nullptr,&wrapper,0x14,bytes.data(),static_cast<u32>(bytes.size()))==bytes.size());
    CHECK(MemberReport().active==1 && MemberReport().epoch==epoch);
    CHECK(rf::CallGameCallbackTestLifecycle(2,nullptr,nullptr));
    r=MemberReport();CHECK(r.active==0 && r.pending==0 && r.epoch>epoch);
    
    {
        
        CHECK(rf::CallGameCallbackTestLifecycle(2,nullptr,nullptr));member_returned=4;u32 observed_role=0;
        CHECK(BsGameTestConsume(nullptr,&wrapper,0xb,reinterpret_cast<u8*>(&observed_role),4)==4);
        ConnectionState observed_policy{};CHECK(rf::CopyMemberPolicyTest(false,123,&observed_policy));
        const auto stable_epoch=MemberReport().epoch;
        CHECK(rf::ReadMemberDiagnosticsBusyTest());
        CHECK(MemberReport().epoch==stable_epoch && rf::CopyMemberPolicyTest(false,123,&observed_policy));
        observed_role=9;CHECK(BsGameTestConsume(nullptr,&wrapper,0xb,reinterpret_cast<u8*>(&observed_role),4)==0);
        
        
        CHECK(rf::CopyMemberPolicyTest(false,123,&observed_policy) && (observed_policy.profile.flags&0x100000u));
        BsCheatReasonSnapshot consume_reason{};consume_reason.size=sizeof(consume_reason);consume_reason.version=1;
        CHECK(BsGameReadCheatReasons(&consume_reason)==1 && consume_reason.reason_count==1 && !consume_reason.players.ui.count);
        CHECK(consume_reason.players.size==sizeof(consume_reason.players) && consume_reason.players.version==1 &&
              consume_reason.players.ui.size==sizeof(consume_reason.players.ui) && consume_reason.players.ui.version==1);
        CHECK(consume_reason.reasons[0].source==BS_CHEAT_SOURCE_CONSUME && consume_reason.reasons[0].identity==123 &&
              consume_reason.reasons[0].generation==observed_policy.generation &&
              consume_reason.reasons[0].flags==observed_policy.profile.flags &&
              consume_reason.reasons[0].reasons==(u64{1}<<BS_CHEAT_ROLE_CHANGE));
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
        CHECK(BsGameTestConsume(nullptr,&wrapper,0xb,reinterpret_cast<u8*>(&observed_role),4)==0);
        CHECK(!rf::CopyMemberPolicyTest(false,123,&observed_policy));
        CHECK(BsGameReadCheatReasons(&consume_reason)==1 && !consume_reason.reason_count && !consume_reason.players.ui.count);
    }
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));member_returned=4;
    u32 role=0;
    CHECK(BsGameTestConsume(nullptr,&wrapper,0xb,reinterpret_cast<u8*>(&role),4)==4);
    
    std::array<u8,0xd0> selected{};
    std::memcpy(selected.data()+0x68,&wrapper,sizeof(wrapper));
    std::memcpy(selected.data()+0xc8,&identity,8);
    const u64 base=reinterpret_cast<u64>(image);
    std::array<u64,3> raw_key{base+0x3a28240,reinterpret_cast<u64>(raw_fixture_key.data()),16};
    std::array<u64,1> raw_mode{base+0x3a85fe8};
    std::array<u64,3> raw_algorithm{base+0x3a861c0,reinterpret_cast<u64>(raw_key.data()),reinterpret_cast<u64>(raw_mode.data())};
    std::array<u64,2> raw_cipher{base+0x3a85c78,reinterpret_cast<u64>(raw_algorithm.data())};
    auto raw_role=[&](u32 value,u64 sender=123,bool corrupt=false) {
        CryptoFrame(0xb,4);std::memcpy(crypto_plain.data()+12,&value,4);
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned b=0;b<8;++b)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;if(corrupt)checksum^=1u;std::memcpy(crypto_plain.data(),&checksum,4);
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        const auto before=wire;const auto calls=raw_fixture_original_calls;std::vector<u8> output(wire.size());
        const auto status=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),sender,&wrapper);
        CHECK(wire==before && member_lock_depth==0 && member_reference_count==1);
        if(status<0 && !corrupt)CHECK(raw_fixture_original_calls==calls);
        else CHECK(raw_fixture_original_calls==calls+1 && output==crypto_plain);
        return status;
    };
    CHECK(raw_role(9)==9); 
    CHECK(raw_role(0)<0);
    CHECK(raw_role(0,124)<0); 
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(raw_role(0)<0);
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
    BsGameMemberObservationReport raw_report{};raw_report.size=sizeof(raw_report);raw_report.version=1;
    CHECK(BsGameReadSelectedRawMembers(&raw_report)==1 && raw_report.policy_bound && raw_report.active==1 && raw_report.matched>=3 && raw_report.stale>0);
    
    CryptoFrame(8,0x1a4);
    std::vector<u8> profile_wire;
    CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),profile_wire));
    const auto original_profile_wire=profile_wire;std::vector<u8> profile_out(profile_wire.size());
    CHECK(rf::CallNativeDecryptTest(raw_cipher.data(),profile_out.data(),static_cast<u32>(profile_out.size()),profile_wire.data(),profile_wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,&wrapper)==9);
    CHECK(profile_wire!=original_profile_wire && member_lock_depth==0 && member_reference_count==1);
    const char expected_identity[]="000000000000007b";
    for(u32 at=0;at<16;++at) {
        u16 ch=0;std::memcpy(&ch,profile_out.data()+12+0x7e+at*2,2);
        CHECK(ch==static_cast<u16>(expected_identity[at]));
    }
    const auto original_profile_calls=raw_fixture_original_calls;
    profile_wire=original_profile_wire;
    CHECK(rf::CallNativeDecryptTest(raw_cipher.data(),profile_out.data(),static_cast<u32>(profile_out.size()),profile_wire.data(),profile_wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,&wrapper)<0);
    CHECK(raw_fixture_original_calls==original_profile_calls && profile_wire==original_profile_wire);
    
    CHECK(rf::CallGameCallbackTestLifecycle(2,nullptr,nullptr));CHECK(raw_role(0)==9);
    CHECK(BsGameReadSelectedRawMembers(&raw_report)==1 && raw_report.active==1 && raw_report.matched>0);
    ConnectionState observed_raw{};CHECK(rf::CopyMemberPolicyTest(true,123,&observed_raw));
    CHECK(observed_raw.profile.steam_id==123 && !(observed_raw.profile.flags&0xe));
    BsUiSnapshot active_ui{};active_ui.size=sizeof(active_ui);active_ui.version=1;
    CHECK(BsGameReadUiSnapshot(&active_ui)==1 && active_ui.count==1 &&
          (active_ui.players[0].known&8) && !(active_ui.players[0].known&1));
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    role=0;CHECK(BsGameTestConsume(nullptr,&wrapper,0xb,reinterpret_cast<u8*>(&role),4)==4);
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));role=9;
    CHECK(BsGameTestConsume(nullptr,&wrapper,0xb,reinterpret_cast<u8*>(&role),4)==0);
    {
        
        
        ConnectionState consume_policy{},raw_policy{};
        CHECK(rf::CopyMemberPolicyTest(false,123,&consume_policy) && rf::CopyMemberPolicyTest(true,123,&raw_policy));
        BsCheatReasonSnapshot reasons{};reasons.size=sizeof(reasons);reasons.version=1;
        CHECK(BsGameReadCheatReasons(&reasons)==1 && reasons.reason_count==2 && reasons.players.ui.count==1);
        CHECK(reasons.players.ui.players[0].identity==123 && reasons.players.ui.players[0].generation==raw_policy.generation &&
              !(reasons.players.ui.players[0].flags&0x100000u));
        bool saw_consume=false,saw_raw=false;
        for(u32 i=0;i<reasons.reason_count;++i) {
            const auto& row=reasons.reasons[i];CHECK(row.identity==123);
            if(row.source==BS_CHEAT_SOURCE_CONSUME) {
                CHECK(!saw_consume && row.generation==consume_policy.generation && row.flags==consume_policy.profile.flags &&
                      (row.flags&0x100000u) && row.reasons==(u64{1}<<BS_CHEAT_ROLE_CHANGE));saw_consume=true;
            } else {
                CHECK(!saw_raw && row.source==BS_CHEAT_SOURCE_RAW && row.generation==raw_policy.generation &&
                      row.flags==raw_policy.profile.flags && !(row.flags&0x100000u) && !row.reasons);saw_raw=true;
            }
        }
        CHECK(saw_consume && saw_raw);
    }
    {
        std::array<BsReceiveEvent,256> events{};BsReceiveReadReport report{};report.size=sizeof(report);report.version=1;
        CHECK(BsReadReceiveEvents(events.data(),static_cast<u32>(events.size()),&report)==1);
        bool saw_member_drop=false;
        for(u32 i=0;i<report.count;++i)if(events[i].stage==BS_RECEIVE_NATIVE_CONSUME &&
            events[i].message==0xb && events[i].decision==BS_DROP && !events[i].output_bytes)saw_member_drop=true;
        CHECK(saw_member_drop);
    }
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    CHECK(BsGameTestConsume(nullptr,&wrapper,0xb,reinterpret_cast<u8*>(&role),4)==4);
    CHECK(member_lock_depth==0 && member_reference_count==1);
    
    for(u32 setting:{0u,1u}) {
        rf::BindAnimationFactTestSetting(setting);BsDefenseFacts facts{};
        CHECK(rf::CopyAnimationFactsTest(0x18,&facts) && facts.available==BS_FACT_EQUIPMENT);
        CHECK(facts.equipment.detect_glitches==setting && facts.equipment.now_ms>1700000000000ULL);
        CHECK(!(facts.available&BS_FACT_CLOCK));
        CHECK(!rf::CopyAnimationFactsTest(0xc,&facts) && facts.available==0 && facts.size==0);
        member_returned=6;std::array<u8,6> animation{1,1,0x31,8,0,0};
        CHECK(BsGameTestConsume(nullptr,&wrapper,0x18,animation.data(),6)==6);
        ConnectionState app_state{};CHECK(rf::CopyMemberPolicyTest(false,123,&app_state) && app_state.animation.count==setting+1);
        BsGameRawCryptoReport before_raw{};before_raw.size=sizeof(before_raw);before_raw.version=1;
        CHECK(BsGameReadRawCrypto(&before_raw)==1);
        CryptoFrame(0x18,6);std::vector<u8> animation_wire;
        CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),animation_wire));
        std::vector<u8> animation_out(animation_wire.size());
        CHECK(rf::CallNativeDecryptTest(raw_cipher.data(),animation_out.data(),static_cast<u32>(animation_out.size()),animation_wire.data(),animation_wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,&wrapper)==9);
        ConnectionState raw_state{};CHECK(rf::CopyMemberPolicyTest(true,123,&raw_state) && raw_state.animation.count==setting+1);
        BsGameRawCryptoReport after_raw{};after_raw.size=sizeof(after_raw);after_raw.version=1;
        CHECK(BsGameReadRawCrypto(&after_raw)==1 && after_raw.uncovered==before_raw.uncovered && after_raw.decoded==before_raw.decoded+1);
    }
    rf::BindAnimationFactTestSetting(2);BsDefenseFacts unavailable_facts{};
    CHECK(!rf::CopyAnimationFactsTest(0x18,&unavailable_facts) && unavailable_facts.available==0);
    
    u64 other_identity=456;
    auto other_backing=backing;other_backing[3]=reinterpret_cast<u64>(&other_identity);
    Wrapper other_wrapper{reinterpret_cast<u64>(other_backing.data()),wrapper.lock};
    std::array<u8,0xd0> other_member{};
    std::memcpy(other_member.data()+0x68,&other_wrapper,sizeof(other_wrapper));
    std::memcpy(other_member.data()+0xc8,&other_identity,8);other_member[0xad]=1;
    std::array<u64,2> roster{reinterpret_cast<u64>(selected.data()),reinterpret_cast<u64>(other_member.data())};
    std::array<u8,0x400> native_session{};const u64 begin=reinterpret_cast<u64>(roster.data()),end=begin+16,lobby=42;
    const u32 serial=7;
    std::memcpy(native_session.data()+0x68,&begin,8);std::memcpy(native_session.data()+0x70,&end,8);
    std::memcpy(native_session.data()+0x328,&serial,4);std::memcpy(native_session.data()+0x388,&wrapper.lock,8);
    std::memcpy(native_session.data()+0x3f8,&lobby,8);session_fixture_lock=native_session.data()+0x388;
    matchmaking_fixture_table[0x118/8]=reinterpret_cast<u64>(&CurrentOwnerFixture);
    matchmaking_fixture_service=reinterpret_cast<u64>(matchmaking_fixture_table.data());
    rf::CurrentRawSessionValues current{};
    current_owner_queries=0;current_fixture_owner=123;
    CHECK(rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current));
    CHECK(current.host==123 && current.lobby==42 && current.source_serial==7 && current.count==2 && current.members[0].owner && !current.members[1].owner);
    CHECK(session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);
    
    local_client_table[0x60/8]=reinterpret_cast<u64>(&LocalGenericFixture);
    local_user_table[0x10/8]=reinterpret_cast<u64>(&LocalIdentityFixture);
    local_client_object=reinterpret_cast<u64>(local_client_table.data());
    local_user_object=reinterpret_cast<u64>(local_user_table.data());
    u64 local_value=999;
    CHECK(LocalValueFixture(local_value) && local_value==456);
    CHECK(rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current,&LocalValueFixture));
    CHECK(current.local_identity==456 && current.host==123);
    for(int mode:{1,2,3}) {
        local_fixture_mode=mode;local_user_reads=0;local_value=999;
        CHECK(!LocalValueFixture(local_value) && local_value==0);
    }
    local_fixture_mode=0;local_fixture_identity=0;
    CHECK(!LocalValueFixture(local_value) && local_value==0);
    CHECK(rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current,&LocalValueFixture));
    CHECK(current.local_identity==0 && current.host==123);
    local_fixture_identity=456;local_fixture_user=0;
    CHECK(!LocalValueFixture(local_value) && local_value==0);
    local_fixture_user=5;local_fixture_pipe=0;
    CHECK(!LocalValueFixture(local_value) && local_value==0);local_fixture_pipe=6;
    
    current_owner_queries=0;current_owner_reentry_first=&roster[1];current_owner_reentry_value=roster[0];
    CHECK(!rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current) && !current.host && !current.count);
    roster[1]=reinterpret_cast<u64>(other_member.data());
    current_owner_queries=0;current_owner_reentry_first=&other_identity;
    current_owner_reentry_second=other_member.data()+0xc8;current_owner_reentry_value=789;
    CHECK(!rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current) && !current.host && !current.count);
    other_identity=456;std::memcpy(other_member.data()+0xc8,&other_identity,8);
    current_owner_queries=0;current_owner_reentry_first=selected.data()+0xc8;
    current_owner_reentry_second=nullptr;current_owner_reentry_value=789;
    CHECK(!rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current) && !current.host && !current.count);
    std::memcpy(selected.data()+0xc8,&identity,8);
    current_owner_reentry_first=nullptr;
    CHECK(session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);
    CHECK(rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current));
    change_fixture_owner=true;current_owner_queries=0;
    CHECK(!rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current) && !current.host && !current.count);
    change_fixture_owner=false;current_fixture_owner=999;
    CHECK(!rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current) && !current.count);
    current_fixture_owner=123;raise_fixture_owner=true;
    CHECK(!SessionFaultInvoke(&source,native_session.data(),selected.data(),&current));raise_fixture_owner=false;
    CHECK(session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);
    std::memcpy(other_member.data()+0xc8,&identity,8);
    CHECK(!rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current) && !current.count);
    std::memcpy(other_member.data()+0xc8,&other_identity,8);
    roster[1]=roster[0];
    CHECK(!rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current) && !current.count);
    roster[1]=reinterpret_cast<u64>(other_member.data());
    const u64 too_many=begin+(DEFENSE_PEERS+1)*8;
    std::memcpy(native_session.data()+0x70,&too_many,8);
    CHECK(!rf::CopyCurrentRawSession(source,&CurrentMatchmakingFixture,native_session.data(),selected.data(),123,current) && !current.count);
    std::memcpy(native_session.data()+0x70,&end,8);
    for(int fault:{1,2}) {
        member_source_fault=fault;
        CHECK(!SessionFaultInvoke(&source,native_session.data(),selected.data(),&current));
        member_source_fault=0;CHECK(session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);
    }
    rf::BindCurrentRawSessionTestAccessor(&CurrentMatchmakingFixture,&LocalValueFixture);
    const int local_reads_before_raw=local_identity_reads;
    const EventRule* host_rule=nullptr;
    for(const auto& rule:event_source_tables::rf_events)
        if((rule.flags&0x20) && !(rule.flags&3) && rule.kind!=6 && rule.kind<58){host_rule=&rule;break;}
    CHECK(host_rule);
    auto raw_host_event=[&](u64 owner,bool* was_uncovered=nullptr) {
        current_fixture_owner=owner;CryptoFrame(0xe,20);
        const std::array<u32,5> event{host_rule->kind,host_rule->a,host_rule->b,host_rule->c,0};
        std::memcpy(crypto_plain.data()+12,event.data(),20);u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        const auto before=wire;const auto calls=raw_fixture_original_calls;std::vector<u8> output(wire.size());
        BsGameRawCryptoReport first_event{};first_event.size=sizeof(first_event);first_event.version=1;CHECK(BsGameReadRawCrypto(&first_event)==1);
        const auto status=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,native_session.data());
        BsGameRawCryptoReport after_event{};after_event.size=sizeof(after_event);after_event.version=1;CHECK(BsGameReadRawCrypto(&after_event)==1);
        if(was_uncovered)*was_uncovered=after_event.uncovered==first_event.uncovered+1;
        CHECK(wire==before && session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);
        CHECK(raw_fixture_original_calls==calls+(status>=0?1u:0u));return status;
    };
    CHECK(raw_host_event(456)<0);CHECK(raw_host_event(123)==9);CHECK(raw_host_event(456)<0);
    
    CHECK(raw_host_event(999)==9);
    CHECK(local_identity_reads>=local_reads_before_raw+4);
    
    
    current_owner_queries=0;current_owner_reentry_first=&roster[1];current_owner_reentry_value=roster[0];
    bool reentry_uncovered=false;
    CHECK(raw_host_event(456,&reentry_uncovered)==9 && reentry_uncovered);
    current_owner_reentry_first=nullptr;roster[1]=reinterpret_cast<u64>(other_member.data());
    
    auto raw_npc_role=[&](u64 local,u32 payload,bool permitted=true,bool native_gate=false,u16 target_sid=0,int observed=0) {
        current_fixture_owner=123;local_fixture_identity=local;CryptoFrame(4,payload);
        if(payload>=2)std::memcpy(crypto_plain.data()+12,&target_sid,2);
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        const auto original=wire;std::vector<u8> output(wire.size());
        BsGameRawCryptoReport before_role{};before_role.size=sizeof(before_role);before_role.version=1;
        CHECK(BsGameReadRawCrypto(&before_role)==1);
        const auto calls=raw_fixture_original_calls;
        const auto status=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,native_session.data());
        BsGameRawCryptoReport after_role{};after_role.size=sizeof(after_role);after_role.version=1;
        CHECK(BsGameReadRawCrypto(&after_role)==1 && wire==original);
        CHECK(raw_fixture_original_calls==calls+(status>=0?1u:0u));
        CHECK(session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);
        if(payload>0xe0 || observed==2)CHECK(status<0 && after_role.dropped==before_role.dropped+1);
        else {
            CHECK(status==9);
            CHECK(after_role.uncovered==before_role.uncovered+((!local || (local==123 && permitted && !native_gate && !observed))?1u:0u));
        }
    };
    raw_npc_role(456,0x1c);raw_npc_role(123,0x1c);raw_npc_role(0,0x1c);raw_npc_role(456,0xe1);
    
    u64 gate_fixture=0;
    u64 native_gate_word=reinterpret_cast<u64>(&gate_fixture);
    rf::BindNativeNpcGateTestCell(reinterpret_cast<u64>(&native_gate_word));
    raw_npc_role(123,0x1c,true,true);raw_npc_role(0,0x1c,true,true);
    raw_npc_role(123,0xe1,true,true);
    native_gate_word=0;raw_npc_role(123,0x1c);
    rf::BindNativeNpcGateTestCell(1);raw_npc_role(123,0x1c);
    rf::BindNativeNpcGateTestCell(0);
    
    std::array<u8,0x620> npc_world{};std::array<u8,0x20> npc_descriptor{},npc_actor{};
    std::array<u64,2> npc_group{};std::array<u8,0x70> npc_entries{};
    u64 world_pointer=reinterpret_cast<u64>(npc_world.data());
    const u64 descriptor=reinterpret_cast<u64>(npc_descriptor.data()),group=reinterpret_cast<u64>(npc_group.data());
    const u64 actor=reinterpret_cast<u64>(npc_actor.data());u32 player_group=26,npc_id=268697698;
    std::memcpy(npc_world.data()+8,&descriptor,8);std::memcpy(npc_descriptor.data()+0x18,&player_group,4);
    std::memcpy(npc_world.data()+0x520,&group,8);npc_group[0]=2;npc_group[1]=reinterpret_cast<u64>(npc_entries.data());
    std::memcpy(npc_entries.data()+0x38,&actor,8);std::memcpy(npc_actor.data()+8,&npc_id,4);
    native_gate_word=0;rf::BindNativeNpcGateTestCell(reinterpret_cast<u64>(&native_gate_word));
    rf::BindNativeNpcWorldTestCell(reinterpret_cast<u64>(&world_pointer));
    raw_npc_role(123,0x1c,true,false,0x801,2);
    npc_id=999;std::memcpy(npc_actor.data()+8,&npc_id,4);raw_npc_role(123,0x1c,true,false,0x801,1);
    const u64 zero=0;std::memcpy(npc_entries.data()+0x38,&zero,8);raw_npc_role(123,0x1c,true,false,0x801,1);
    std::memcpy(npc_entries.data()+0x38,&actor,8);npc_group[1]=1;raw_npc_role(123,0x1c,true,false,0x801,0);
    npc_group[1]=reinterpret_cast<u64>(npc_entries.data());
    world_pointer=0;raw_npc_role(123,0x1c,true,false,0x801,1);world_pointer=reinterpret_cast<u64>(npc_world.data());
    rf::BindNativeNpcWorldTestCell(1);raw_npc_role(123,0x1c,true,false,0x801,0);
    
    std::array<u8,0x1ff0> player_actor{};std::array<u8,0x20> player_data{};std::array<u64,42> player_slots{};
    const u64 player_object=reinterpret_cast<u64>(player_actor.data()),player_info=reinterpret_cast<u64>(player_data.data());
    const u64 slots=reinterpret_cast<u64>(player_slots.data());u32 online=1;player_group=1;
    
    const u32 player_count=1;std::memcpy(npc_world.data()+0x38,&player_count,4);
    std::memcpy(npc_descriptor.data()+0x18,&player_group,4);std::memcpy(npc_world.data()+0x40,&slots,8);
    player_slots[0]=player_object;std::memcpy(player_actor.data()+0x1fa0,&player_info,8);std::memcpy(player_data.data()+0x10,&online,4);
    rf::BindNativeNpcWorldTestCell(reinterpret_cast<u64>(&world_pointer));raw_npc_role(123,0x1c,true,false,0x801,1);
    std::array<u8,0x38> duplicate_targets{};const u16 repeated_sid=0x801;
    std::memcpy(duplicate_targets.data(),&repeated_sid,2);std::memcpy(duplicate_targets.data()+0x1c,&repeated_sid,2);
    BsDefenseFacts observed_targets{};const u32 protected_id=268697698;
    CHECK(rf::CopyNativeNpc04Targets(&MemberFixtureRead,nullptr,reinterpret_cast<u64>(&world_pointer),duplicate_targets.data(),0x38,&protected_id,1,observed_targets));
    CHECK(observed_targets.target_count==1 && observed_targets.targets[0].state.is_player==1);
    player_group=26;std::memcpy(npc_descriptor.data()+0x18,&player_group,4);
    NpcMutationFixture mutation{reinterpret_cast<u64>(npc_actor.data()+8),0};
    observed_targets.target_count=63;
    CHECK(!rf::CopyNativeNpc04Targets(&NpcChangingFixtureRead,&mutation,reinterpret_cast<u64>(&world_pointer),duplicate_targets.data(),0x38,&protected_id,1,observed_targets));
    CHECK(observed_targets.target_count==63); 
    auto other_world=npc_world;const u16 mixed_sids[]{0x801,0x800};
    NpcWorldMixFixture mixed{reinterpret_cast<u64>(&world_pointer),world_pointer,reinterpret_cast<u64>(other_world.data()),0};
    CHECK(!rf::CopyNativeNpcTargetValues(&NpcWorldMixRead,&mixed,mixed.cell,mixed_sids,2,&protected_id,1,observed_targets));
    CHECK(observed_targets.target_count==63 && mixed.reads==6);
    
    npc_id=268697698;std::memcpy(npc_actor.data()+8,&npc_id,4);
    std::array<u8,0x1c30> coop_object{};
    native_gate_word=reinterpret_cast<u64>(coop_object.data());
    auto raw_npc_message=[&](u32 message,u64 local,bool reject,bool uncovered=false,bool malformed=false) {
        current_fixture_owner=123;local_fixture_identity=local;
        CryptoFrame(message,message==0x15?0xc0:32);
        const u16 sid=0x801;
        if(message==0x15)std::memcpy(crypto_plain.data()+12,&sid,2);
        else {
            const u32 count=malformed?65u:1u,target=0x801;
            std::memcpy(crypto_plain.data()+12,&count,4);std::memcpy(crypto_plain.data()+16,&target,4);
        }
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        const auto saved_wire=wire;const auto calls=raw_fixture_original_calls;std::vector<u8> output(wire.size());
        BsGameRawCryptoReport before_npc{};before_npc.size=sizeof(before_npc);before_npc.version=1;CHECK(BsGameReadRawCrypto(&before_npc)==1);
        const auto status=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,native_session.data());
        BsGameRawCryptoReport after_npc{};after_npc.size=sizeof(after_npc);after_npc.version=1;CHECK(BsGameReadRawCrypto(&after_npc)==1);
        CHECK((status<0)==reject && wire==saved_wire && raw_fixture_original_calls==calls+(reject?0u:1u));
        CHECK(after_npc.uncovered==before_npc.uncovered+(uncovered?1u:0u));
        CHECK(session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);
    };
    raw_npc_message(0x15,123,true);raw_npc_message(0x46,123,true);
    std::memcpy(coop_object.data()+0x1afc,&npc_id,4);
    raw_npc_message(0x15,123,false);raw_npc_message(0x46,123,false);
    raw_npc_message(0x46,123,true,false,true);
    raw_npc_message(0x46,456,true,false,true); 
    native_gate_word=1;raw_npc_message(0x15,123,false,true);raw_npc_message(0x46,123,false,true);
    native_gate_word=0;raw_npc_message(0x15,123,true);raw_npc_message(0x46,123,true);
    player_group=1;std::memcpy(npc_descriptor.data()+0x18,&player_group,4);
    raw_npc_message(0x15,123,true);raw_npc_message(0x46,123,false);
    world_pointer=0;raw_npc_message(0x15,123,true);raw_npc_message(0x46,123,false);
    world_pointer=reinterpret_cast<u64>(npc_world.data());player_group=26;
    std::memcpy(npc_descriptor.data()+0x18,&player_group,4);
    
    std::memcpy(npc_world.data()+0x80,&player_object,8);
    const u16 local_sid=0xd001;std::memcpy(player_actor.data()+0x78,&local_sid,2);
    player_actor[0x1fe3]=static_cast<u8>(event_source_tables::rf_map_events[0].area);
    auto raw_local_rule=[&](u32 message,u64 local,bool reject,bool rewrite=false,bool uncovered=false,bool bad_map=false,u16 target=0xd002) {
        current_fixture_owner=123;local_fixture_identity=local;CryptoFrame(message,message==0x1c?0x78:(message==0x1f?12:32));
        if(message==0x1c) {
            const u32 control=rewrite?3u:1u;
            std::memcpy(crypto_plain.data()+12+4,&target,2);std::memcpy(crypto_plain.data()+12+0x10,&control,4);
        } else if(message==0x1f) {
            std::memcpy(crypto_plain.data()+12+8,&target,2);
        } else {
            const u32 mode=1u<<16,n=8,id=bad_map?0xffffffffu:event_source_tables::rf_map_events[0].id;
            std::memcpy(crypto_plain.data()+12,&mode,4);std::memcpy(crypto_plain.data()+16,&n,4);std::memcpy(crypto_plain.data()+20,&id,4);
        }
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        const auto saved_wire=wire;const auto calls=raw_fixture_original_calls;std::vector<u8> output(wire.size());
        BsGameRawCryptoReport before_local{};before_local.size=sizeof(before_local);before_local.version=1;CHECK(BsGameReadRawCrypto(&before_local)==1);
        const auto result=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,native_session.data());
        BsGameRawCryptoReport after_local{};after_local.size=sizeof(after_local);after_local.version=1;CHECK(BsGameReadRawCrypto(&after_local)==1);
        CHECK((result<0)==reject && raw_fixture_original_calls==calls+(reject?0u:1u));
        CHECK(after_local.uncovered==before_local.uncovered+(uncovered?1u:0u));
        CHECK((wire!=saved_wire)==rewrite);
        if(rewrite){u32 clamped=0;std::memcpy(&clamped,output.data()+12+0x10,4);CHECK(clamped==1 && after_local.reencoded==before_local.reencoded+1);}
    };
    raw_local_rule(0x1c,123,false);raw_local_rule(0x1c,123,false,true);
    std::array<u8,0x20> online_manager{},online_data{};
    u64 online_root=reinterpret_cast<u64>(online_manager.data()),online_data_pointer=reinterpret_cast<u64>(online_data.data());
    std::memcpy(online_manager.data()+0x10,&online_data_pointer,8);
    const u32 online_id=0;std::memcpy(online_data.data()+0x10,&online_id,4);
    rf::BindNativeGameDataTestCell(reinterpret_cast<u64>(&online_root));
    raw_local_rule(0x1f,123,true,false,false,false,0); 
    raw_local_rule(0x1f,123,false,false,false,false,1);
    online_root=0;raw_local_rule(0x1f,123,true);
    rf::BindNativeGameDataTestCell(1);raw_local_rule(0x1f,123,false,false,true);
    
    auto raw_equipment_identity=[&](int id,bool corrupt=false) {
        CryptoFrame(0xc,0x90);std::memcpy(crypto_plain.data()+12,&id,4);crypto_plain[16]=7;
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);
        if(corrupt)crypto_plain[0]^=1;
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        const auto before=wire;std::vector<u8> output(wire.size());
        BsGameRawCryptoReport first{};first.size=sizeof(first);first.version=1;CHECK(BsGameReadRawCrypto(&first)==1);
        const auto equipment_result=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,native_session.data());
        CHECK(equipment_result==(corrupt?-1:9));
        BsGameRawCryptoReport after{};after.size=sizeof(after);after.version=1;CHECK(BsGameReadRawCrypto(&after)==1);
        CHECK(wire==before && session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);
        CHECK(after.uncovered==first.uncovered+(corrupt?0u:1u));
    };
    ConnectionState equipment_state{};CHECK(rf::CopyMemberPolicyTest(true,123,&equipment_state));
    CHECK(equipment_state.profile.online_id<0 && !(equipment_state.profile.flags&0x20));
    raw_equipment_identity(44,true);CHECK(rf::CopyMemberPolicyTest(true,123,&equipment_state));
    CHECK(equipment_state.profile.online_id<0 && !(equipment_state.profile.flags&0x20));
    raw_equipment_identity(44);CHECK(rf::CopyMemberPolicyTest(true,123,&equipment_state));
    CHECK(equipment_state.profile.online_id==44 && equipment_state.profile.team==7 && (equipment_state.profile.flags&0x20));
    raw_equipment_identity(99);CHECK(rf::CopyMemberPolicyTest(true,123,&equipment_state) && equipment_state.profile.online_id==44);
    

    std::array<u8,0x100> event_data{};
    online_root=reinterpret_cast<u64>(online_manager.data());
    online_data_pointer=reinterpret_cast<u64>(event_data.data());
    std::memcpy(online_manager.data()+0x10,&online_data_pointer,8);
    for(const auto& rule:event_source_tables::rf_events)
        if((rule.flags&0x80) && !(rule.flags&(2|0x20|0x40)) && rule.kind!=6 && rule.kind<58){host_rule=&rule;break;}
    CHECK(host_rule && (host_rule->flags&0x80));
    rf::BindNativeGameDataTestCell(reinterpret_cast<u64>(&online_root));
    event_data[0xfc]=12;
    u32 copied_type=99;
    CHECK(rf::CopyEventSessionType(&MemberFixtureRead,nullptr,reinterpret_cast<u64>(&online_root),copied_type) && copied_type==12);
    event_data[0xfc]=0;CHECK(raw_host_event(123)==9);CHECK(raw_host_event(123)<0);
    event_data[0xfc]=12;CHECK(raw_host_event(123)==9);CHECK(raw_host_event(123)==9);
    CHECK(rf::CopyMemberPolicyTest(true,123,&equipment_state) && (equipment_state.profile.flags&0x800));
    NpcMutationFixture changing_type{reinterpret_cast<u64>(event_data.data()+0xfc),0};
    CHECK(!rf::CopyEventSessionType(&LocalAreaChangingRead,&changing_type,reinterpret_cast<u64>(&online_root),copied_type) && copied_type==0);
    event_data[0xfc]=12;
    event_data[0xfc]=0;CHECK(raw_host_event(123)<0);
    rf::BindNativeGameDataTestCell(1);CHECK(raw_host_event(123)==9);
    CHECK(!rf::CopyEventSessionType(&MemberFixtureRead,nullptr,1,copied_type)); 
    rf::BindNativeGameDataTestCell(reinterpret_cast<u64>(&online_root));
    online_root=0;CHECK(raw_host_event(123)<0);
    CHECK(rf::CopyEventSessionType(&MemberFixtureRead,nullptr,reinterpret_cast<u64>(&online_root),copied_type) && copied_type==0); 
    rf::BindNativeGameDataTestCell(0);
    
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
    CHECK(rf::CopyMemberPolicyTest(true,123,&equipment_state));
    CHECK(equipment_state.profile.online_id<0 && !(equipment_state.profile.flags&0x20));
    raw_equipment_identity(-3);CHECK(rf::CopyMemberPolicyTest(true,123,&equipment_state));
    CHECK(equipment_state.profile.online_id==-1 && (equipment_state.profile.flags&0x100000));
    online_root=reinterpret_cast<u64>(online_manager.data());event_data[0xfc]=12;
    rf::BindNativeGameDataTestCell(reinterpret_cast<u64>(&online_root));CHECK(raw_host_event(123)<0);
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
    raw_equipment_identity(0);CHECK(rf::CopyMemberPolicyTest(true,123,&equipment_state));
    CHECK(equipment_state.profile.online_id==0 && !(equipment_state.profile.flags&0x100000));
    CHECK(raw_host_event(123)==9);rf::BindNativeGameDataTestCell(0);
    
    for(const auto& rule:event_source_tables::rf_events)
        if((rule.flags&0x40) && !(rule.flags&(2|0x20)) && rule.kind!=6 && rule.kind<58){host_rule=&rule;break;}
    CHECK(host_rule && (host_rule->flags&0x40));
    const auto saved_area=player_actor[0x1fe3];bool event_uncovered=false;
    player_actor[0x1fe3]=43;CHECK(raw_host_event(456,&event_uncovered)==9 && !event_uncovered);
    player_actor[0x1fe3]=0;CHECK(raw_host_event(456,&event_uncovered)<0 && !event_uncovered);
    CHECK(raw_host_event(123,&event_uncovered)==9 && !event_uncovered);
    world_pointer=0;CHECK(raw_host_event(456,&event_uncovered)<0 && !event_uncovered);
    CHECK(raw_host_event(123,&event_uncovered)==9 && !event_uncovered);
    world_pointer=reinterpret_cast<u64>(npc_world.data());
    rf::BindNativeNpcWorldTestCell(1);CHECK(raw_host_event(456,&event_uncovered)==9 && event_uncovered);
    rf::BindNativeNpcWorldTestCell(reinterpret_cast<u64>(&world_pointer));player_actor[0x1fe3]=saved_area;
    
    std::array<u8,0x70> grab_module{};std::array<u8,0x90> grab_transform{};
    u64 grab_module_pointer=reinterpret_cast<u64>(grab_module.data()),grab_transform_pointer=reinterpret_cast<u64>(grab_transform.data());
    std::memcpy(player_actor.data()+0x1f90,&grab_module_pointer,8);std::memcpy(grab_module.data()+0x68,&grab_transform_pointer,8);
    const std::array<float,3> local_xyz{10,20,30},peer_xyz{11,21,31};
    std::memcpy(grab_transform.data()+0x80,local_xyz.data(),12);
    {
        const auto previous_returned=member_returned;
        auto deliver=[&](u32 message,fixture::Bytes payload) {
            const auto original=payload;
            member_returned=static_cast<u32>(payload.size());
            CHECK(BsGameTestConsume(nullptr,&wrapper,message,payload.data(),member_returned)==member_returned);
            CHECK(payload==original);
        };
        constexpr u16 peer_sid=0xd000;
        auto normal_throw=[&](bool local_attacks,u32 action) {
            fixture::Bytes payload(0x30);
            const auto& attacker_pos=local_attacks?local_xyz:peer_xyz;
            const auto& victim_pos=local_attacks?peer_xyz:local_xyz;
            std::memcpy(payload.data(),attacker_pos.data(),12);
            std::memcpy(payload.data()+16,victim_pos.data(),12);
            fixture::Put(payload,32,local_attacks?peer_sid:local_sid);
            fixture::Put(payload,34,local_attacks?local_sid:peer_sid);
            fixture::Put(payload,36,action);
            deliver(0x12,payload);
        };
        
        normal_throw(true,100);
        ConnectionState consume_peer{};
        CHECK(rf::CopyMemberPolicyTest(false,123,&consume_peer) && !(consume_peer.profile.flags&0x20));
        deliver(0xc,fixture::Bytes(0x90,0));
        CHECK(rf::CopyMemberPolicyTest(false,123,&consume_peer) &&
              (consume_peer.profile.flags&0x20) && consume_peer.profile.online_id==0);
        fixture::Bytes position(27);
        position[0]=4;position[2]=1;
        std::memcpy(position.data()+3,peer_xyz.data(),12);
        deliver(1,position);
        for(const auto action:{100u,101u}){
            normal_throw(false,action);
            normal_throw(true,action);
        }
        member_returned=previous_returned;
    }
    auto raw_grab_or_position=[&](bool position,bool reverse=false,float delta=0,u16 other_sid=0xd001,bool uncovered=false,bool reject=false) {
        CryptoFrame(position?1:0x12,position?27:0x30);
        if(position) {
            crypto_plain[12]=4;crypto_plain[14]=1;std::memcpy(crypto_plain.data()+15,peer_xyz.data(),12);
        } else {
            const u16 sender_sid=0xd000; 
            const u16 first=reverse?other_sid:sender_sid,second=reverse?sender_sid:other_sid;
            std::memcpy(crypto_plain.data()+12+(reverse?16:0),peer_xyz.data(),12);
            std::memcpy(crypto_plain.data()+12+(reverse?0:16),local_xyz.data(),12);
            float changed=peer_xyz[0]+delta;std::memcpy(crypto_plain.data()+12+(reverse?16:0),&changed,4);
            std::memcpy(crypto_plain.data()+12+0x20,&first,2);std::memcpy(crypto_plain.data()+12+0x22,&second,2);
        }
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        const auto before=wire;std::vector<u8> output(wire.size());
        BsGameRawCryptoReport first_report{};first_report.size=sizeof(first_report);first_report.version=1;CHECK(BsGameReadRawCrypto(&first_report)==1);
        const auto result=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,native_session.data());
        BsGameRawCryptoReport after{};after.size=sizeof(after);after.version=1;CHECK(BsGameReadRawCrypto(&after)==1);
        CHECK((result<0)==reject && wire==before && after.uncovered==first_report.uncovered+(uncovered?1u:0u));
        CHECK(session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);
    };
    
    raw_grab_or_position(false,false,0,local_sid,true);
    raw_grab_or_position(true);
    CHECK(rf::CopyMemberPolicyTest(true,123,&equipment_state) && !std::memcmp(equipment_state.position.xyz,peer_xyz.data(),12));
    raw_grab_or_position(false);raw_grab_or_position(false,true);
    raw_grab_or_position(false,true,4,local_sid,false,true);
    for(u32 bits:{0x7fc00001u,0x7f800000u,0xff800000u}) {
        float invalid_coordinate=0;std::memcpy(&invalid_coordinate,&bits,4);
        raw_grab_or_position(false,false,invalid_coordinate,local_sid,false,true);
    }
    raw_grab_or_position(false,false,100,0xd002); 
    world_pointer=0;raw_grab_or_position(false,false,0,local_sid,false,true);world_pointer=reinterpret_cast<u64>(npc_world.data());
    rf::BindNativeNpcWorldTestCell(1);raw_grab_or_position(false,false,0,local_sid,true);
    rf::BindNativeNpcWorldTestCell(reinterpret_cast<u64>(&world_pointer));
    rf::LocalGrabValues copied_grab{};
    NpcMutationFixture moving_local{reinterpret_cast<u64>(grab_transform.data()+0x80),0};
    CHECK(!rf::CopyLocalGrabValues(&GrabChangingRead,&moving_local,reinterpret_cast<u64>(&world_pointer),copied_grab));
    std::memcpy(grab_transform.data()+0x80,local_xyz.data(),12);
    raw_local_rule(0x1c,123,true,false,false,false,local_sid);
    raw_local_rule(0x31,123,false);raw_local_rule(0x31,123,true,false,false,true);
    world_pointer=0;raw_local_rule(0x31,123,true);raw_local_rule(0x1c,123,true);world_pointer=reinterpret_cast<u64>(npc_world.data());
    rf::BindNativeNpcWorldTestCell(1);raw_local_rule(0x31,123,false,false,true);raw_local_rule(0x1c,123,false,false,true);
    raw_local_rule(0x31,456,false,false,false,true); 
    rf::BindNativeNpcWorldTestCell(reinterpret_cast<u64>(&world_pointer));
    
    
    {
        const auto saved_owner=current_fixture_owner;const auto saved_queries=current_owner_queries;
        const auto saved_returned=member_returned;
        for(u64 owner:{u64(123),u64(456)})for(bool unavailable_world:{false,true}) {
            current_fixture_owner=owner;current_owner_queries=0;
            rf::BindNativeNpcWorldTestCell(unavailable_world?1:reinterpret_cast<u64>(&world_pointer));
            fixture::Bytes event(32,0);fixture::Put<u16>(event,2,1);
            fixture::Put<u32>(event,4,8);fixture::Put<u32>(event,8,0x00d121ac);
            const auto event_before=event;
            member_returned=static_cast<u32>(event.size());
            CHECK(BsGameTestConsume(nullptr,&wrapper,0x31,event.data(),member_returned)==0 && event==event_before);
            ConnectionState before_event{};CHECK(rf::CopyMemberPolicyTest(true,123,&before_event));
            CryptoFrame(0x31,static_cast<u32>(event.size()));
            std::memcpy(crypto_plain.data()+12,event.data(),event.size());
            u32 checksum=0xffffffffu;
            for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
            fixture::Put(crypto_plain,0,~checksum);
            std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
            const auto input_before=wire;std::vector<u8> output(wire.size());
            const auto original_calls=raw_fixture_original_calls;
            CHECK(rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,native_session.data())<0);
            CHECK(wire==input_before && raw_fixture_original_calls==original_calls);
            ConnectionState after_event{};CHECK(rf::CopyMemberPolicyTest(true,123,&after_event));
            CHECK(after_event.profile.flags==before_event.profile.flags);
            CHECK(member_lock_depth==0 && member_reference_count==1 && session_fixture_depth==0);
        }
        current_fixture_owner=saved_owner;current_owner_queries=saved_queries;member_returned=saved_returned;
        rf::BindNativeNpcWorldTestCell(reinterpret_cast<u64>(&world_pointer));
    }
    rf::LocalActorValues local_values{};
    NpcMutationFixture changing_area{reinterpret_cast<u64>(player_actor.data()+0x1fe3),0};
    CHECK(!rf::CopyLocalActorValues(&LocalAreaChangingRead,&changing_area,reinterpret_cast<u64>(&world_pointer),false,true,local_values));
    CHECK(!local_values.valid);
    rf::BindNativeNpcWorldTestCell(0);rf::BindNativeNpcGateTestCell(0);
    
    for(u8 profile_role:{u8{2},u8{1},u8{255}}) {
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
        CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
        CryptoFrame(8,0x1a4);crypto_plain[12+0x58]=profile_role;
        
        const u32 stat=10,level=1;const u16 name='X';
        for(u32 at=0x2c;at<=0x50;at+=4)std::memcpy(crypto_plain.data()+12+at,&stat,4);
        std::memcpy(crypto_plain.data()+12+0x54,&level,4);std::memcpy(crypto_plain.data()+12+0x5c,&name,2);
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        std::vector<u8> output(wire.size());
        CHECK(rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,native_session.data())==9);
        ConnectionState copied{};CHECK(rf::CopyMemberPolicyTest(true,123,&copied));
        CHECK(copied.profile.role==profile_role && copied.character_type==0 && !(copied.profile.flags&0x100000));
        raw_npc_role(123,0x1c,profile_role==1);
        raw_npc_role(0,0x1c,profile_role==1);
        native_gate_word=reinterpret_cast<u64>(coop_object.data());
        rf::BindNativeNpcGateTestCell(reinterpret_cast<u64>(&native_gate_word));
        rf::BindNativeNpcWorldTestCell(reinterpret_cast<u64>(&world_pointer));
        raw_npc_message(0x15,123,profile_role!=1);
        CHECK(rf::CopyMemberPolicyTest(true,123,&copied));
        CHECK(bool(copied.profile.flags&0x100000)==(profile_role!=1));
        raw_npc_message(0x46,123,profile_role!=1);
        if(profile_role==1) {
            player_group=1;std::memcpy(npc_descriptor.data()+0x18,&player_group,4);
            raw_npc_message(0x15,456,true); 
            CHECK(rf::CopyMemberPolicyTest(true,123,&copied) && (copied.profile.flags&0x100000));
            player_group=26;std::memcpy(npc_descriptor.data()+0x18,&player_group,4);
        }
        rf::BindNativeNpcGateTestCell(0);rf::BindNativeNpcWorldTestCell(0);
    }
    
    std::array<u8,0x1a0> param_manager{};
    std::array<std::array<u8,0x70>,2> param_objects{},param_owners{};
    std::array<std::array<u8,0x320>,2> param_tables{};
    u64 param_root=reinterpret_cast<u64>(param_manager.data());
    for(u32 k=0;k<2;++k) {
        const u32 kind=k?4:0,one=1,size=0x300,key=k?5:1000,index=0;
        const u64 object=reinterpret_cast<u64>(param_objects[k].data()),owner=reinterpret_cast<u64>(param_owners[k].data()),table=reinterpret_cast<u64>(param_tables[k].data()+16),offset=0x80;
        std::memcpy(param_manager.data()+0x68+kind*0x48,&one,4);std::memcpy(param_manager.data()+0x70+kind*0x48,&object,8);
        std::memcpy(param_objects[k].data()+0x68,&owner,8);std::memcpy(param_owners[k].data()+0x68,&table,8);
        std::memcpy(param_tables[k].data(),&size,4);std::memcpy(param_tables[k].data()+16+0xa,&one,2);
        param_tables[k][16+0x2d]=0x85;param_tables[k][16+0x2e]=2;
        std::memcpy(param_tables[k].data()+16+0x48,&offset,8);
        std::memcpy(param_tables[k].data()+16+0x300,&key,4);std::memcpy(param_tables[k].data()+16+0x304,&index,4);
    }
    const std::int16_t reinforce_base=3;std::memcpy(param_tables[0].data()+16+0x80+0xd6,&reinforce_base,2);
    rf::BindAnimationFactTestSetting(1);rf::BindNativeWeaponParamTestCell(reinterpret_cast<u64>(&param_root));
    auto send_equipment_frame=[&](bool corrupt=false) {
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);if(corrupt)crypto_plain[0]^=1;
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        std::vector<u8> output(wire.size());
        const auto equipment_result=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,native_session.data());
        CHECK(equipment_result==(corrupt?-1:9));
        CHECK(session_fixture_depth==0 && member_lock_depth==0 && member_reference_count==1);return output;
    };
    auto weapon_frame=[&](int id,u8 team) {
        CryptoFrame(0xc,0x90);const int online=19,empty=-1;std::memcpy(crypto_plain.data()+12,&online,4);crypto_plain[16]=team;
        for(u32 i=0;i<6;++i)std::memcpy(crypto_plain.data()+24+i*4,i?&empty:&id,4);
    };
    for(u32 scenario:{0u,1u,2u,3u}) {
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
        CryptoFrame(8,0x1a4);const u32 stat=10,level=1;const u16 name='X';
        for(u32 at=0x2c;at<=0x50;at+=4)std::memcpy(crypto_plain.data()+12+at,&stat,4);
        std::memcpy(crypto_plain.data()+12+0x54,&level,4);std::memcpy(crypto_plain.data()+12+0x5c,&name,2);crypto_plain[12+0x194]=2;
        send_equipment_frame();
        BsUiSnapshot profile_ui{};profile_ui.size=sizeof(profile_ui);profile_ui.version=1;
        CHECK(BsGameReadUiSnapshot(&profile_ui)==1 && profile_ui.count==1);
        CHECK((profile_ui.players[0].known&9)==9 && profile_ui.players[0].level==1 && profile_ui.players[0].weapon==2);
        CHECK(rf::ReadMemberDiagnosticsBusyTest());
        BsUiSnapshot after_busy{};after_busy.size=sizeof(after_busy);after_busy.version=1;
        CHECK(BsGameReadUiSnapshot(&after_busy)==1 && after_busy.count==1 &&
              after_busy.epoch==profile_ui.epoch && after_busy.players[0].level==1 && (after_busy.players[0].known&9)==9);
        CHECK(profile_ui.players[0].character_name[0]=='X' && profile_ui.players[0].character_name[1]==0);
        param_tables[1][16+0x80+0x57]=scenario==1?3:2;
        rf::BindNativeWeaponParamTestCell(scenario==3?1:reinterpret_cast<u64>(&param_root));
        weapon_frame(scenario==2?1100:1002,7);
        BsGameRawCryptoReport first{};first.size=sizeof(first);first.version=1;CHECK(BsGameReadRawCrypto(&first)==1);
        send_equipment_frame();
        BsGameRawCryptoReport after{};after.size=sizeof(after);after.version=1;CHECK(BsGameReadRawCrypto(&after)==1);
        CHECK(after.uncovered==first.uncovered+(scenario==3?1u:0u));
        ConnectionState copied{};CHECK(rf::CopyMemberPolicyTest(true,123,&copied));
        CHECK(((copied.profile.flags&0x100000)!=0)==(scenario==1));
        if(scenario==0) {
            CHECK(copied.profile.weapons[0]==1002);
            weapon_frame(1002,9);const auto output=send_equipment_frame();CHECK(output[16]==7);
        }
    }
    rf::BindNativeWeaponParamTestCell(reinterpret_cast<u64>(&param_root));weapon_frame(1002,7);
    EquipmentEnvironment observed{};observed.now_ms=42;observed.weapon_upgrade[0]=99;
    NpcMutationFixture changing_upgrade{reinterpret_cast<u64>(param_tables[1].data()+16+0x80+0x57),0};
    CHECK(!rf::CopyWeaponUpgradeValues(&LocalAreaChangingRead,&changing_upgrade,reinterpret_cast<u64>(&param_root),crypto_plain.data()+12,0x90,observed));
    CHECK(observed.now_ms==42 && observed.weapon_upgrade[0]==99);
    for(u8 format:{u8{2},u8{3},u8{4},u8{5},u8{0x85}}) {
        for(u32 k=0;k<2;++k) {
            param_tables[k][16+0x2d]=format;const u32 offset=0x80;
            const u32 row_descriptor_offset=format==2?0x34:((format==4 || format==0x85)?0x48:0x44);
            std::memcpy(param_tables[k].data()+16+row_descriptor_offset,&offset,4);
        }
        CHECK(rf::CopyWeaponUpgradeValues(&MemberFixtureRead,nullptr,reinterpret_cast<u64>(&param_root),crypto_plain.data()+12,0x90,observed));
        CHECK(observed.weapon_valid[0]==1 && observed.weapon_upgrade[0]==param_tables[1][16+0x80+0x57]);
    }
    param_tables[0][16+0x2d]=1;
    CHECK(!rf::CopyWeaponUpgradeValues(&MemberFixtureRead,nullptr,reinterpret_cast<u64>(&param_root),crypto_plain.data()+12,0x90,observed));
    auto read_notifications=[]() {
        std::array<BsGameNotification,32> events{};BsGameNotificationReport report{};report.size=sizeof(report);report.version=1;
        CHECK(BsGameReadNotifications(events.data(),32,&report)==1);return std::make_pair(events,report);
    };
    BsGameNotificationReport invalid_notifications{};invalid_notifications.size=sizeof(invalid_notifications);invalid_notifications.version=2;
    CHECK(!BsGameReadNotifications(nullptr,0,&invalid_notifications));invalid_notifications.version=1;
    CHECK(!BsGameReadNotifications(nullptr,1,&invalid_notifications));CHECK(!BsGameReadNotifications(nullptr,33,&invalid_notifications));
    (void)read_notifications(); 
    
    CHECK(!BsGameReadEquipment(nullptr));BsGameEquipmentReport invalid_equipment{};invalid_equipment.size=sizeof(invalid_equipment);invalid_equipment.version=2;CHECK(!BsGameReadEquipment(&invalid_equipment));
    auto equipment_report=[](){BsGameEquipmentReport r{};r.size=sizeof(r);r.version=1;CHECK(BsGameReadEquipment(&r)==1);return r;};
    for(u32 detect:{0u,1u}) {
        rf::BindAnimationFactTestSetting(detect);
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
        const auto before_rings=equipment_report();
        auto ring_step=[&](u64 now,u32 ring) {
            rf::BindEquipmentTestClock(now);weapon_frame(-1,7);std::memcpy(crypto_plain.data()+12+0x50,&ring,4);send_equipment_frame();
        };
        ring_step(100000,100);ring_step(100100,0xa0004e3e);
        ring_step(101000,0x4e3f);ring_step(102000,0x4e40);ring_step(103000,0x4e41);
        ConnectionState ring_state{};CHECK(rf::CopyMemberPolicyTest(true,123,&ring_state));
        CHECK(ring_state.profile.ring_changes==3 && ((ring_state.profile.flags&0x80000)!=0)==(detect!=0));
        CHECK(ring_state.profile.glitch_time_seconds==(detect?103u:0u));
        BsUiSnapshot ring_ui{};ring_ui.size=sizeof(ring_ui);ring_ui.version=1;
        CHECK(BsGameReadUiSnapshot(&ring_ui)==1 && ring_ui.count==1);
        CHECK(((ring_ui.players[0].flags&0x80000)!=0)==(detect!=0));
        ring_step(104000,0x4e3e);ring_step(104100,0xb0004e3e);ring_step(107000,0x4e3f);
        CHECK(rf::CopyMemberPolicyTest(true,123,&ring_state));
        CHECK(ring_state.profile.ring_changes==0 && ring_state.profile.last_ring_change_ms==107000);
        const auto after_rings=equipment_report();
        CHECK(after_rings.checks==before_rings.checks+8 && after_rings.glitch_marks==before_rings.glitch_marks+detect);
        CHECK(after_rings.timestamp_updates==before_rings.timestamp_updates+(detect?2u:0u));
        CHECK(after_rings.anomaly_marks==before_rings.anomaly_marks);
        const auto notices=read_notifications();CHECK(notices.second.count==detect);
        if(detect)CHECK(notices.first[0].tag==9 && notices.first[0].message==0xc && notices.first[0].flags==0x80000);
    }
    rf::BindAnimationFactTestSetting(1);
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
    const auto before_effects=equipment_report();
    const std::array<u32,4> dragon_armour{900000,0xdbf88,0xdc370,0xdc758};
    weapon_frame(-1,7);std::memcpy(crypto_plain.data()+12+0x3c,dragon_armour.data(),16);send_equipment_frame();
    CryptoFrame(0x24,12);const u32 dragon_effect=3610;std::memcpy(crypto_plain.data()+12+8,&dragon_effect,4);send_equipment_frame();
    ConnectionState dragon_state{};CHECK(rf::CopyMemberPolicyTest(true,123,&dragon_state));
    CHECK((dragon_state.profile.flags&0x300)==0x300 && !(dragon_state.profile.flags&0x100000));
    weapon_frame(-1,9);const auto corrected_team=send_equipment_frame();CHECK(corrected_team[16]==7);
    CHECK(rf::CopyMemberPolicyTest(true,123,&dragon_state) && (dragon_state.profile.flags&0x100000));
    weapon_frame(-1,7);send_equipment_frame();
    const auto after_effects=equipment_report();
    CHECK(after_effects.anomaly_marks==before_effects.anomaly_marks+1 && after_effects.team_rewrites==before_effects.team_rewrites+1);
    CHECK(after_effects.checks==before_effects.checks+3);
    const auto anomaly_notices=read_notifications();CHECK(anomaly_notices.second.count==1 && anomaly_notices.first[0].tag==8);
    CHECK(read_notifications().second.count==0); 

    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
    const auto before_invalid_online=equipment_report();weapon_frame(-1,7);const int invalid_online=-4;
    std::memcpy(crypto_plain.data()+12,&invalid_online,4);send_equipment_frame();
    CHECK(rf::CopyMemberPolicyTest(true,123,&dragon_state) && dragon_state.profile.online_id==-1 && (dragon_state.profile.flags&0x100000));
    weapon_frame(-1,7);send_equipment_frame();
    CHECK(rf::CopyMemberPolicyTest(true,123,&dragon_state) && dragon_state.profile.online_id==-1);
    const auto after_invalid_online=equipment_report();CHECK(after_invalid_online.anomaly_marks==before_invalid_online.anomaly_marks+1);
    weapon_frame(-1,7);send_equipment_frame(true);const auto after_bad_crc=equipment_report();
    CHECK(after_bad_crc.checks==after_invalid_online.checks && after_bad_crc.anomaly_marks==after_invalid_online.anomaly_marks);
    
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    const auto retired_notices=read_notifications();CHECK(retired_notices.second.count==0 && retired_notices.second.stale==anomaly_notices.second.stale+1);
    rf::BindAnimationFactTestSetting(2); 
    weapon_frame(-1,7);std::memcpy(crypto_plain.data()+12,&invalid_online,4);send_equipment_frame();
    const auto partial_notice=read_notifications();CHECK(partial_notice.second.count==1 && partial_notice.first[0].tag==8);
    rf::BindAnimationFactTestSetting(1);
    
    const auto before_full=partial_notice.second;
    for(u32 i=0;i<33;++i) {
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
        weapon_frame(-1,7);std::memcpy(crypto_plain.data()+12,&invalid_online,4);send_equipment_frame();
    }
    BsGameNotificationReport peek{};peek.size=sizeof(peek);peek.version=1;CHECK(BsGameReadNotifications(nullptr,0,&peek)==1 && peek.pending==32 && peek.count==0);
    const auto full_notices=read_notifications();CHECK(full_notices.second.full==before_full.full+1 && full_notices.second.stale==before_full.stale+32);
    CHECK(full_notices.second.count==0 && !full_notices.second.pending);
    rf::NotificationSoundSettings sounds;rf::NotificationSoundBackend sound_backend;
    BsUiSnapshot ui{};ui.size=sizeof(ui);ui.version=1;
    CHECK(!BsGameReadUiSnapshot(nullptr));
    BsUiSnapshot bad_ui{};CHECK(!BsGameReadUiSnapshot(&bad_ui));
    CHECK(BsGameReadUiSnapshot(&ui)==1 && ui.count==1 && ui.enabled);
    CHECK(ui.players[0].identity==123 && ui.players[0].generation && !(ui.players[0].known&2));
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
    CHECK(BsGameReadUiSnapshot(&ui)==1 && ui.count==0);
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    CHECK(BsGameReadUiSnapshot(&ui)==1 && ui.count==1 && !(ui.players[0].known&1));
    CHECK(ui.players[0].flags==0 && ui.players[0].level==0);
    struct PersonaFixture {const char* text="Owned UTF8 name";bool fail=false;u32 queries=0;} persona;
    rf::PersonaMethods persona_methods{};persona_methods.context=&persona;
    persona_methods.friends_interface=[](void* c)->void*{return c;};
    persona_methods.name=[](void* c,u64 sid)->const char*{CHECK(sid==123);auto& f=*static_cast<PersonaFixture*>(c);++f.queries;return f.text;};
    persona_methods.read=[](void* c,u64 address,void* out,u32 bytes)->int {
        auto& f=*static_cast<PersonaFixture*>(c);if(f.fail)return 0;std::memcpy(out,reinterpret_cast<void*>(address),bytes);return 1;
    };
    char persona_text[512]{};CHECK(rf::CopyPersonaUtf8(persona_methods,123,persona_text));
    CHECK(!std::strcmp(persona_text,"Owned UTF8 name") && persona.queries==1);
    persona.fail=true;CHECK(!rf::CopyPersonaUtf8(persona_methods,123,persona_text) && !persona_text[0]);persona.fail=false;
    std::array<char,512> unterminated{};unterminated.fill('a');persona.text=unterminated.data();
    CHECK(!rf::CopyPersonaUtf8(persona_methods,123,persona_text) && !persona_text[0]);
    
    friend_relationship_table[0x28/8]=reinterpret_cast<u64>(&FriendRelationshipFixture);
    friend_relationship_object=reinterpret_cast<u64>(friend_relationship_table.data());
    local_fixture_mode=0;local_fixture_user=5;local_fixture_pipe=6;
    const rf::NativeLocalUserMethods friend_methods{&LocalUserHandleFixture,&LocalPipeHandleFixture,&LocalFactoryFixture,&MemberFixtureRead};
    rf::BindNativeRelationshipTestMethods(&friend_methods);
    for(int relation:{0,3,5,6}) {
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
        friend_relationship_value=relation;const auto queries=friend_relationship_queries;
        const bool blocked=relation==5 || relation==6;
        CHECK(raw_role(0)==(blocked?-1:9));
        ConnectionState state{};CHECK(rf::CopyMemberPolicyTest(true,123,&state));
        CHECK(((state.profile.flags&0x4000)!=0)==blocked);
        CHECK(!(state.profile.flags&0x180000)); 
        CHECK(friend_relationship_queries==queries+1);
        friend_relationship_value=blocked?0:5;
        CHECK(raw_role(0)==(blocked?-1:9));CHECK(friend_relationship_queries==queries+1);
    }
    
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    local_fixture_mode=2;CHECK(raw_role(0)==9);
    local_fixture_mode=0;friend_relationship_value=5;CHECK(raw_role(0)==-1);
    
    friend_relationship_value=0;
    for(u32 bits=0;bits<8;++bits)for(u32 settings=0;settings<4;++settings) {
        const u32 flags=((bits&1)?0x4000u:0u)|((bits&2)?0x8000u:0u)|((bits&4)?0x10000u:0u)|0x1a0040u;
        const bool expected=(bits&1) || ((bits&2)&&(settings&1)) || ((bits&4)&&(settings&2));
        CHECK(rf::wire::EvaluateRawAdmission(flags,true,(settings&1)!=0,(settings&2)!=0)==
            (expected?rf::wire::RawAdmission::Drop:rf::wire::RawAdmission::Allow));
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
        rf::BindRawAdmissionTestSettings(true,(settings&1)!=0,(settings&2)!=0);
        CHECK(raw_role(0)==9);CHECK(rf::SetRawAdmissionTestFlags(123,flags));
        CHECK(raw_role(0)==(expected?-1:9));
        ConnectionState state{};CHECK(rf::CopyMemberPolicyTest(true,123,&state));
        CHECK(state.profile.flags==flags); 
    }
    CHECK(rf::wire::EvaluateRawAdmission(0x4000,true,false,false)==rf::wire::RawAdmission::Drop);
    CHECK(rf::wire::EvaluateRawAdmission(0x4000,false,false,false)==rf::wire::RawAdmission::Drop);
    CHECK(rf::wire::EvaluateRawAdmission(0x8000,false,true,true)==rf::wire::RawAdmission::Unavailable);
    CHECK(rf::wire::EvaluateRawAdmission(0x10000,false,false,false)==rf::wire::RawAdmission::Unavailable);
    CHECK(rf::wire::EvaluateRawAdmission(0x1a0000,false,true,true)==rf::wire::RawAdmission::Allow);
    
    for(u32 flag:{0x8000u,0x10000u}) {
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
        rf::BindRawAdmissionTestSettings(true,false,false);CHECK(raw_role(0)==9);
        CHECK(rf::SetRawAdmissionTestFlags(123,flag|0x40u));rf::BindRawAdmissionTestSettings(false,false,false);
        BsGameRawCryptoReport before{};before.size=sizeof(before);before.version=1;CHECK(BsGameReadRawCrypto(&before)==1);
        CHECK(raw_role(0)==9);
        BsGameRawCryptoReport after{};after.size=sizeof(after);after.version=1;CHECK(BsGameReadRawCrypto(&after)==1);
        CHECK(after.decode_unavailable==before.decode_unavailable+1);
        ConnectionState state{};CHECK(rf::CopyMemberPolicyTest(true,123,&state));CHECK(state.profile.flags==(flag|0x40u));
        CHECK(rf::SetRawAdmissionTestFlags(123,0x4040u));CHECK(raw_role(0)==-1);
    }
    for(u32 bit=0;bit<32;++bit) {
        const u32 flag=u32{1}<<bit;
        if(flag&(0x4000u|0x8000u|0x10000u))continue;
        CHECK(rf::wire::EvaluateRawAdmission(flag,false,true,true)==rf::wire::RawAdmission::Allow);
    }
    rf::BindRawAdmissionTestSettings(false,false,false);
    
    rf::BindGlobalBlockTestLookup(&GlobalBlockLookupFixture);
    CHECK(rf::ParseGlobalBlockIdentityValues("7b\n",global_block_fixture_values));
    global_block_fixture_available=true;
    for(int relation:{0,5,6})for(u32 block: {0u,1u}) {
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
        friend_relationship_value=relation;rf::BindRawAdmissionTestSettings(true,false,block!=0);
        CHECK(raw_role(0)==((relation==0 && !block)?9:-1));
        ConnectionState state{};CHECK(rf::CopyMemberPolicyTest(true,123,&state));
        CHECK(((state.profile.flags&0x10000u)!=0)==(relation==0));
        CHECK(((state.profile.flags&0x4000u)!=0)==(relation!=0));
        CHECK(!(state.profile.flags&0x180000u));
    }
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    friend_relationship_value=0;rf::BindRawAdmissionTestSettings(true,false,true);
    global_block_fixture_available=false;CHECK(raw_role(0)==9);
    global_block_fixture_available=true;CHECK(raw_role(0)==-1); 
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    CHECK(rf::ParseGlobalBlockIdentityValues("7c\n",global_block_fixture_values));CHECK(raw_role(0)==9);
    const auto global_queries=global_block_fixture_queries;
    CHECK(rf::ParseGlobalBlockIdentityValues("7b\n",global_block_fixture_values));CHECK(raw_role(0)==9);
    CHECK(global_block_fixture_queries==global_queries); 
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==-1);
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    const auto before_bad_global=global_block_fixture_queries;(void)raw_role(0,123,true);
    CHECK(global_block_fixture_queries==before_bad_global);
    ConnectionState bad_global{};CHECK(!rf::CopyMemberPolicyTest(true,123,&bad_global));
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    
    global_block_fixture_identity=&wrapper;global_block_fixture_rejoin=true;
    CHECK(raw_role(0)==-1);CHECK(!rf::CopyMemberPolicyTest(true,123,&bad_global));
    CHECK(raw_role(0)==-1);CHECK(rf::CopyMemberPolicyTest(true,123,&bad_global) && (bad_global.profile.flags&0x10000));
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    local_fixture_mode=2;const auto no_relation_queries=global_block_fixture_queries;CHECK(raw_role(0)==9);
    CHECK(global_block_fixture_queries==no_relation_queries); 
    local_fixture_mode=0;CHECK(raw_role(0)==-1);
    rf::BindGlobalBlockTestLookup(nullptr);global_block_fixture_available=false;
    rf::BindRawAdmissionTestSettings(false,false,false);
    
    BsGameGlobalBlockListReport gs{};gs.size=sizeof(gs);gs.version=1;
    CHECK(BsGameReadGlobalBlockList(&gs)==1 && gs.state==0 && gs.entries==0 && gs.revision==0);
    gs.version=2;CHECK(!BsGameReadGlobalBlockList(&gs));
    
    CHECK(rf::CallGameCallbackTestLifecycle(2,nullptr,nullptr));
    BsGameMemberObservationReport before_lobby{};before_lobby.size=sizeof(before_lobby);before_lobby.version=1;
    CHECK(BsGameReadSelectedRawMembers(&before_lobby)==1);
    local_fixture_mode=0;local_fixture_identity=456;
    matchmaking_fixture_table[0x88/8]=reinterpret_cast<u64>(&LobbyCountFixture);
    matchmaking_fixture_table[0x90/8]=reinterpret_cast<u64>(&LobbyMemberFixture);
    matchmaking_fixture_table[0x118/8]=reinterpret_cast<u64>(&LobbyOwnerFixture);
    ConnectionState lobby_state{};
    BsGameSessionReport before_session{sizeof(before_session),1,0,0,0};
    CHECK(BsGameReadSession(&before_session)==1);
    rf::CallLobbyEnterTest(42,2);CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state));
    BsGameSessionReport after_failed{sizeof(after_failed),1,0,0,0};
    CHECK(BsGameReadSession(&after_failed)==1 && after_failed.entered==before_session.entered);
    local_fixture_identity=0;rf::CallLobbyEnterTest(42,1);CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state));
    local_fixture_identity=456;lobby_fixture_fault=true;rf::CallLobbyEnterTest(42,1);
    CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state));lobby_fixture_fault=false;
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    lobby_fixture_remove_identity=&wrapper;rf::CallLobbyEnterTest(42,1);
    CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state)); 
    rf::CallLobbyEnterTest(42,1);
    CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==3);
    BsGameSessionReport joined_session{sizeof(joined_session),1,0,0,0};
    CHECK(BsGameReadSession(&joined_session)==1 && joined_session.active && joined_session.entered>before_session.entered);
    rf::CallLobbyEnterTest(42,1);
    BsGameSessionReport repeated_session{sizeof(repeated_session),1,0,0,0};
    CHECK(BsGameReadSession(&repeated_session)==1 && repeated_session.entered==joined_session.entered);
    CHECK(rf::CopyMemberPolicyTest(false,123,&lobby_state) && lobby_state.profile.flags==3);
    CHECK(!rf::CopyMemberPolicyTest(true,456,&lobby_state)); 
    BsGameMemberObservationReport lobby_members{};lobby_members.size=sizeof(lobby_members);lobby_members.version=1;
    CHECK(BsGameReadSelectedRawMembers(&lobby_members)==1 && lobby_members.matched==before_lobby.matched);
    friend_relationship_expected=456;friend_relationship_value=5;
    rf::BindRawAdmissionTestSettings(true,true,true);rf::CallAuthResponseTest({123,0,456});
    CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==0x8007);
    friend_relationship_expected=123;friend_relationship_value=0; 
    CHECK(raw_role(0)==-1); 
    rf::CallLobbyEnterTest(42,1);
    CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==0x8007);
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
    CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state));
    rf::CallLobbyEnterTest(42,1);
    CHECK(rf::ParseGlobalBlockIdentityValues("1c8\n",global_block_fixture_values));global_block_fixture_available=true;
    rf::BindGlobalBlockTestLookup(&GlobalBlockLookupFixture);
    friend_relationship_expected=456;rf::CallAuthResponseTest({123,0,456});
    CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==0x10007);
    BsPlayerLogSnapshot family_log{};family_log.size=sizeof(family_log);family_log.version=1;
    CHECK(BsGameReadPlayerLogSnapshot(&family_log)==1 && family_log.ui.count==1 &&
          family_log.ui.players[0].identity==123 && family_log.auth_owners[0]==456 && family_log.auth_log_reasons[0]==2);
    family_log.version=2;CHECK(BsGameReadPlayerLogSnapshot(&family_log)==0);
    friend_relationship_expected=123;CHECK(raw_role(0)==-1);
    rf::BindGlobalBlockTestLookup(nullptr);global_block_fixture_available=false;
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
    BsGameLobbyReport lr{};lr.size=sizeof(lr);lr.version=1;
    CHECK(BsGameReadLobby(&lr)==1 && lr.state==0 && lr.callbacks==0 && lr.seeded>=2 && lr.ignored>=4);
    lr.version=2;CHECK(!BsGameReadLobby(&lr));friend_relationship_expected=123;friend_relationship_value=0;
    
    CHECK(rf::CallGameCallbackTestLifecycle(2,nullptr,nullptr));
    rf::CallLobbyChangeTest(42,123,456,1);CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state));
    rf::CallLobbyEnterTest(42,1);
    rf::CallLobbyChangeTest(42,123,456,2);CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state));
    rf::CallLobbyChangeTest(42,123,999,1);
    CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==1);
    CHECK(rf::CopyMemberPolicyTest(false,123,&lobby_state) && lobby_state.profile.flags==1);
    friend_relationship_expected=456;friend_relationship_value=5;
    rf::CallAuthResponseTest({123,0,456});
    CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==0x8005);
    friend_relationship_expected=123;friend_relationship_value=0;CHECK(raw_role(0)==-1);
    for(u32 terminal:{2u,4u,8u,16u}) {
        CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state));const auto old_generation=lobby_state.generation;
        rf::CallLobbyChangeTest(42,123,456,terminal); 
        CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state) && !rf::CopyMemberPolicyTest(false,123,&lobby_state));
        BsUiSnapshot gone{};gone.size=sizeof(gone);gone.version=1;
        CHECK(BsGameReadUiSnapshot(&gone)==1 && !gone.count);
        const auto queries_before=friend_relationship_queries;
        rf::CallAuthResponseTest({123,0,456});CHECK(friend_relationship_queries==queries_before);
        rf::CallLobbyChangeTest(42,123,456,1);
        CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==1 && lobby_state.generation!=old_generation);
    }
    rf::CallAuthResponseTest({123,0,123});
    CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==5);
    family_log={};family_log.size=sizeof(family_log);family_log.version=1;
    CHECK(BsGameReadPlayerLogSnapshot(&family_log)==1 && family_log.ui.count==1 && family_log.auth_owners[0]==123);
    const auto unchanged_generation=lobby_state.generation;
    for(u32 ignored:{0u,3u,5u,6u,7u,9u,10u,12u,15u,17u,24u,32u,0xffffffffu}) {
        rf::CallLobbyChangeTest(42,123,456,ignored);
        CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==5 && lobby_state.generation==unchanged_generation);
    }
    rf::CallLobbyChangeTest(999,123,456,2);rf::CallLobbyChangeTest(42,456,123,2);
    rf::CallLobbyChangeTest(42,0,456,1);rf::CallLobbyChangeTest(42,999,456,2);
    CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state) && lobby_state.profile.flags==5);
    CHECK(!rf::CopyMemberPolicyTest(true,999,&lobby_state));
    lobby_fixture_expected=43;rf::CallLobbyEnterTest(43,1);
    rf::CallLobbyChangeTest(42,123,456,2);CHECK(rf::CopyMemberPolicyTest(true,123,&lobby_state));
    rf::CallLobbyChangeTest(43,123,456,2);CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state));
    CHECK(rf::CallGameCallbackTestLifecycle(2,nullptr,nullptr));
    rf::CallLobbyChangeTest(43,123,456,1);CHECK(!rf::CopyMemberPolicyTest(true,123,&lobby_state));
    lobby_fixture_expected=42;
    matchmaking_fixture_table[0x118/8]=reinterpret_cast<u64>(&CurrentOwnerFixture);
    BsGameLobbyChangesReport changes{};changes.size=sizeof(changes);changes.version=1;
    CHECK(BsGameReadLobbyChanges(&changes)==1 && changes.state==0 && changes.callbacks==0 && changes.joined>=5 && changes.removed>=5 && changes.ignored>=18);
    changes.version=2;CHECK(!BsGameReadLobbyChanges(&changes));
    {
        
        const auto saved_raw=raw;
        const auto saved_owner=current_fixture_owner;
        matchmaking_fixture_table[0x118/8]=reinterpret_cast<u64>(&LobbyOwnerFixture);
        std::array<u64,3> vtable{0,0,reinterpret_cast<u64>(&RawOriginal)};
        RawObject object{vtable.data()};
        raw.result=1;raw.outputSender=123;raw.writeWire=false;
        raw.writeLength=true;raw.outputLength=8;
        const auto check_control=[&](u8 code,bool blocked) {
            std::array<u8,8> wire{3};wire[7]=code;
            u32 received=0;u64 sender=0;
            CHECK(rf::CallGameCallbackTestRaw(&object,wire.data(),static_cast<u32>(wire.size()),
                &received,&sender,0)==(blocked?0u:1u));
            CHECK(received==(blocked?0u:8u) && sender==123);
        };
        current_fixture_owner=456;rf::CallLobbyEnterTest(42,1);
        check_control(0x2e,true); 
        check_control(0x32,false);
        current_fixture_owner=123;rf::CallLobbyEnterTest(42,1);
        check_control(0x2e,false); 
        current_fixture_owner=0;rf::CallLobbyEnterTest(42,1);
        check_control(0x2e,false); 
        CHECK(rf::CallGameCallbackTestLifecycle(2,nullptr,nullptr));
        friend_relationship_value=5;current_fixture_owner=123;rf::CallLobbyEnterTest(42,1);
        check_control(0x2e,true); 
        check_control(0x32,true);
        check_control(0x30,false);
        CHECK(rf::CallGameCallbackTestLifecycle(2,nullptr,nullptr));
        friend_relationship_value=0;
        current_fixture_owner=saved_owner;raw=saved_raw;
        matchmaking_fixture_table[0x118/8]=reinterpret_cast<u64>(&CurrentOwnerFixture);
    }
    
    rf::BindRawAdmissionTestSettings(true,true,true);
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    const auto before_pending_auth=friend_relationship_queries;
    rf::CallAuthResponseTest({123,0,456}); 
    ConnectionState auth_state{};CHECK(!rf::CopyMemberPolicyTest(true,123,&auth_state));
    CHECK(friend_relationship_queries==before_pending_auth);
    local_fixture_mode=0;friend_relationship_value=0;CHECK(raw_role(0)==9);
    
    CHECK(rf::CopyMemberPolicyTest(true,123,&auth_state) && auth_state.profile.flags==0x41);
    friend_relationship_expected=456;friend_relationship_value=5;
    rf::CallAuthResponseTest({123,0,456});
    CHECK(rf::CopyMemberPolicyTest(true,123,&auth_state) && (auth_state.profile.flags&0x8004)==0x8004);
    CHECK(!(auth_state.profile.flags&0x180000)); 
    CHECK(raw_role(0)==-1);
    const auto before_ignored_auth=friend_relationship_queries;
    
    auto control_kind1=[&](u64 sender=123,u32 header=0x41) {
        const std::array<u8,4> control{0xff,0xee,0xdd,0xcc};std::vector<u8> wire;
        CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,control.data(),4,wire));
        const auto saved=wire;std::array<u8,4> output{};const auto calls=raw_fixture_original_calls;
        const auto result=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),4,wire.data(),4,
            raw_fixture_nonce.data(),16,&RawCipherFixture,header,selected.data(),sender,&wrapper);
        if(sender!=123)CHECK(raw_fixture_original_calls==calls && wire==saved);
        else CHECK(raw_fixture_original_calls==calls+1 && wire==saved && output==control);
        return result;
    };
    CHECK(control_kind1()==-1); 
    rf::BindRawAdmissionTestSettings(true,false,false);CHECK(control_kind1()==9);
    for(u32 flags:{0u,4u,8u,0x4000u,0x8000u,0x10000u,0x180000u})for(u32 settings=0;settings<4;++settings) {
        CHECK(rf::SetRawAdmissionTestFlags(123,flags));
        rf::BindRawAdmissionTestSettings(true,(settings&1)!=0,(settings&2)!=0);
        const bool blocked=(flags&0x4000u) || ((settings&1) && (flags&0x8000u)) || ((settings&2) && (flags&0x10000u));
        CHECK(control_kind1()==(blocked?-1:9));
        ConnectionState unchanged{};CHECK(rf::CopyMemberPolicyTest(true,123,&unchanged) && unchanged.profile.flags==flags);
    }
    CHECK(rf::SetRawAdmissionTestFlags(123,0x800cu));
    rf::BindRawAdmissionTestSettings(false,true,true);CHECK(control_kind1()==9);
    rf::BindRawAdmissionTestSettings(true,true,true);
    raw_fixture_return=-37;CHECK(control_kind1()==-37);raw_fixture_return=9;
    CHECK(control_kind1(999)==-1); 
    CHECK(control_kind1(123,0x42)==9); 
    CHECK(friend_relationship_queries==before_ignored_auth); 
    rf::CallAuthResponseTest({123,6,999});rf::CallAuthResponseTest({999,0,456});
    CHECK(friend_relationship_queries==before_ignored_auth);
    rf::CallAuthResponseTest({123,1,999});rf::CallAuthResponseTest({123,0,123});
    CHECK(rf::CopyMemberPolicyTest(true,123,&auth_state) && (auth_state.profile.flags&0x800c)==0x800c);
    CHECK(friend_relationship_queries==before_ignored_auth);
    
    friend_relationship_expected=123;friend_relationship_value=0;
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    CHECK(raw_role(0)==9);
    CHECK(rf::CopyMemberPolicyTest(true,123,&auth_state) && !(auth_state.profile.flags&0x1800c));
    CHECK(rf::ParseGlobalBlockIdentityValues("1c8\n",global_block_fixture_values));global_block_fixture_available=true;
    rf::BindGlobalBlockTestLookup(&GlobalBlockLookupFixture);
    friend_relationship_expected=456;rf::CallAuthResponseTest({123,0,456});
    CHECK(rf::CopyMemberPolicyTest(true,123,&auth_state) && (auth_state.profile.flags&0x10004)==0x10004 && !(auth_state.profile.flags&0x8000));
    CHECK(raw_role(0)==-1);
    CHECK(control_kind1()==-1); 
    rf::BindRawAdmissionTestSettings(true,true,false);CHECK(raw_role(0)==9);
    CHECK(control_kind1()==9);
    rf::BindRawAdmissionTestSettings(true,true,true);
    raw_fixture_rejoin_identity=&wrapper;CHECK(control_kind1()==9);
    friend_relationship_expected=123;friend_relationship_value=5;
    CHECK(control_kind1()==-1); 
    CHECK(!rf::CopyMemberPolicyTest(true,123,&auth_state));
    
    friend_relationship_expected=123;friend_relationship_value=0;global_block_fixture_available=false;
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));CHECK(raw_role(0)==9);
    global_block_fixture_available=true;global_block_fixture_identity=&wrapper;global_block_fixture_rejoin=true;
    friend_relationship_expected=456;rf::CallAuthResponseTest({123,0,456});
    CHECK(!rf::CopyMemberPolicyTest(true,123,&auth_state));
    
    {
        constexpr u64 steam_self=0x011000010000007bULL,steam_owner=0x01100001000001c8ULL;
        const auto saved_identity=identity,saved_relationship_identity=friend_relationship_expected;
        const auto saved_relationship=friend_relationship_value;
        const auto saved_global_values=global_block_fixture_values;
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
        identity=steam_self;std::memcpy(selected.data()+0xc8,&identity,8);
        friend_relationship_expected=steam_self;friend_relationship_value=0;
        auto restart_steam_member=[&]() {
            CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
            CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
        };
        ConnectionState steam_state{};
        CHECK(rf::ParseGlobalBlockIdentityValues("021000010000007b,\n",global_block_fixture_values));
        restart_steam_member();const auto self_queries=global_block_fixture_queries;
        CHECK(raw_role(0,steam_self)==9 && global_block_fixture_queries>self_queries);
        CHECK(rf::CopyMemberPolicyTest(true,steam_self,&steam_state) &&
              steam_state.profile.steam_id==steam_self && !(steam_state.profile.flags&0x10000u));
        CHECK(rf::ParseGlobalBlockIdentityValues("011000010000007b,\n",global_block_fixture_values));
        restart_steam_member();CHECK(raw_role(0,steam_self)==-1);
        CHECK(rf::CopyMemberPolicyTest(true,steam_self,&steam_state) &&
              steam_state.profile.steam_id==steam_self && (steam_state.profile.flags&0x10000u));

        
        CHECK(rf::ParseGlobalBlockIdentityValues("02100001000001c8,\n",global_block_fixture_values));
        restart_steam_member();CHECK(raw_role(0,steam_self)==9);
        friend_relationship_expected=steam_owner;const auto owner_queries=global_block_fixture_queries;
        rf::CallAuthResponseTest({steam_self,0,steam_owner});
        CHECK(global_block_fixture_queries>owner_queries);
        CHECK(rf::CopyMemberPolicyTest(true,steam_self,&steam_state) &&
              (steam_state.profile.flags&0x10004u)==4u && !(steam_state.profile.flags&0x8000u));
        friend_relationship_expected=steam_self;CHECK(raw_role(0,steam_self)==9);
        CHECK(rf::ParseGlobalBlockIdentityValues("01100001000001c8,\n",global_block_fixture_values));
        restart_steam_member();CHECK(raw_role(0,steam_self)==9);
        friend_relationship_expected=steam_owner;rf::CallAuthResponseTest({steam_self,0,steam_owner});
        CHECK(rf::CopyMemberPolicyTest(true,steam_self,&steam_state) &&
              (steam_state.profile.flags&0x10004u)==0x10004u && !(steam_state.profile.flags&0x8000u));
        friend_relationship_expected=steam_self;CHECK(raw_role(0,steam_self)==-1);
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
        CHECK(!rf::CopyMemberPolicyTest(true,steam_self,&steam_state));
        identity=saved_identity;std::memcpy(selected.data()+0xc8,&identity,8);
        friend_relationship_expected=saved_relationship_identity;friend_relationship_value=saved_relationship;
        global_block_fixture_values=saved_global_values;
        CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
        CHECK(!rf::CopyMemberPolicyTest(true,saved_identity,&steam_state));
        CHECK(member_lock_depth==0 && member_reference_count==1);
    }
    rf::BindGlobalBlockTestLookup(nullptr);global_block_fixture_available=false;
    friend_relationship_expected=123;rf::BindRawAdmissionTestSettings(false,false,false);
    BsGameAuthReport ar{};ar.size=sizeof(ar);ar.version=1;
    CHECK(BsGameReadAuth(&ar)==1 && ar.state==0 && ar.callbacks==0 && ar.applied>=4 && ar.ignored>=3);
    ar.version=2;CHECK(!BsGameReadAuth(&ar));
    rf::BindNativeRelationshipTestMethods(nullptr);
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    
    auto marked_raw=[&](u32 message,bool corrupt=false) {
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
        (void)read_notifications();
        const EventRule* denied_event=nullptr;
        if(message==0xe) {
            for(const auto& rule:event_source_tables::rf_events)if((rule.flags&2) && rule.kind!=6 && rule.kind<58){denied_event=&rule;break;}
            CHECK(denied_event);CryptoFrame(0xe,20);
            const u32 words[]{denied_event->kind,denied_event->a,denied_event->b,denied_event->c,0};std::memcpy(crypto_plain.data()+12,words,20);
        } else {
            const u32 stride=message==0x3f?0xd0u:0x100u;CryptoFrame(message,stride+1);crypto_plain[12]=1;
            const auto denied=event_source_tables::rf_denied_bullets[0];std::memcpy(crypto_plain.data()+12+0xa9,&denied,4);
        }
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);if(corrupt)crypto_plain[0]^=1;
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        const auto input_before=wire;std::vector<u8> output(wire.size());
        for(u32 repeat=0;repeat<(corrupt?1u:2u);++repeat) {
            const auto result=rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,&wrapper);
            CHECK(result<0 && wire==input_before);
            ConnectionState state{};const bool committed=rf::CopyMemberPolicyTest(true,123,&state);
            CHECK(committed==!corrupt);if(committed)CHECK(state.profile.flags&0x100000);
            BsUiSnapshot actual_ui{};actual_ui.size=sizeof(actual_ui);actual_ui.version=1;
            CHECK(BsGameReadUiSnapshot(&actual_ui)==1 && actual_ui.count==1);CHECK(bool(actual_ui.players[0].flags&0x100000)==!corrupt);
            BsCheatReasonSnapshot reasons{};reasons.size=sizeof(reasons);reasons.version=1;
            CHECK(BsGameReadCheatReasons(&reasons)==1 && reasons.reason_count<=32 && reasons.players.ui.count==1);
            CHECK(reasons.players.ui.players[0].identity==actual_ui.players[0].identity &&
                  reasons.players.ui.players[0].generation==actual_ui.players[0].generation);
            bool found_reason=false;
            for(u32 ri=0;ri<reasons.reason_count;++ri)if(reasons.reasons[ri].source==BS_CHEAT_SOURCE_RAW && reasons.reasons[ri].identity==123){
                found_reason=true;CHECK(!corrupt && reasons.reasons[ri].generation==actual_ui.players[0].generation);
                CHECK(reasons.reasons[ri].reasons==(u64{1}<<(message==0xe?BS_CHEAT_FORBIDDEN_EVENT:BS_CHEAT_FORBIDDEN_BULLET)));
            }
            CHECK(found_reason==!corrupt);
            const auto notice=read_notifications();CHECK(notice.second.count==(!corrupt && !repeat?1u:0u));
            if(notice.second.count)CHECK(notice.first[0].tag==8 && notice.first[0].message==message && notice.first[0].flags==0x100000);
        }
    };
    for(auto message:{0xeu,0x3fu,0x40u}){marked_raw(message);marked_raw(message,true);}
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    
    (void)read_notifications();CHECK(raw_role(99)==9);
    const auto role_notice=read_notifications();CHECK(role_notice.second.count==1 && role_notice.first[0].tag==8 && role_notice.first[0].message==0xb);
    CHECK(raw_role(99)==9 && read_notifications().second.count==0);
    
    {
        CryptoFrame(0x3f,0xd1);crypto_plain[12]=1;
        const auto denied=event_source_tables::rf_denied_bullets[0];
        std::memcpy(crypto_plain.data()+12+0xa9,&denied,4);
        u32 checksum=0xffffffffu;
        for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
        checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);
        std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
        std::vector<u8> output(wire.size());
        CHECK(rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,&wrapper)<0);
        BsCheatReasonSnapshot reasons{};reasons.size=sizeof(reasons);reasons.version=1;
        CHECK(BsGameReadCheatReasons(&reasons)==1);
        bool found=false;
        for(u32 ri=0;ri<reasons.reason_count;++ri)if(reasons.reasons[ri].source==BS_CHEAT_SOURCE_RAW && reasons.reasons[ri].identity==123){
            found=true;CHECK(reasons.reasons[ri].reasons==((u64{1}<<BS_CHEAT_ILLEGAL_ROLE)|(u64{1}<<BS_CHEAT_FORBIDDEN_BULLET)));
        }
        CHECK(found && read_notifications().second.count==0);
        const auto before=reasons;reasons.version=2;
        CHECK(BsGameReadCheatReasons(&reasons)==0 && reasons.version==2 && reasons.reason_count==before.reason_count);
    }
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    struct SoundFixture {u32 files=0,beeps=0,kind=0,flags=0;bool success=true;} sound_fixture;
    sound_backend.context=&sound_fixture;
    sound_backend.file=[](void* ctx,const wchar_t* path,std::uint32_t flags){auto& f=*static_cast<SoundFixture*>(ctx);CHECK(std::wstring(path)==L"owned.wav");++f.files;f.flags=flags;return f.success?1:0;};
    sound_backend.beep=[](void* ctx,std::uint32_t kind){auto& f=*static_cast<SoundFixture*>(ctx);++f.beeps;f.kind=kind;return f.success?1:0;};
    CHECK(rf::DispatchNotificationSound(8,sounds,sound_backend)==rf::NotificationSoundResult::Muted);
    sounds.enabled_mask=1u<<8;
    CHECK(rf::DispatchNotificationSound(8,sounds,sound_backend)==rf::NotificationSoundResult::BeepRequested && sound_fixture.kind==0x10);
    sounds.files[2]=L"owned.wav";
    CHECK(rf::DispatchNotificationSound(8,sounds,sound_backend)==rf::NotificationSoundResult::FileRequested && sound_fixture.flags==0x20001);
    sound_fixture.success=false;const auto beep_count=sound_fixture.beeps;
    CHECK(rf::DispatchNotificationSound(8,sounds,sound_backend)==rf::NotificationSoundResult::Failed && sound_fixture.beeps==beep_count);
    CHECK(rf::DispatchNotificationSound(9,sounds,sound_backend)==rf::NotificationSoundResult::Muted);
    
    rf::BindAnimationFactTestSetting(2);
    for(bool use_raw_domain:{false,true}) {
        CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
        CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
        auto deliver=[&](u32 message,fixture::Bytes payload) {
            const auto before=payload;
            if(!use_raw_domain) {
                member_returned=static_cast<u32>(payload.size());
                CHECK(BsGameTestConsume(nullptr,&wrapper,message,payload.data(),member_returned)==member_returned);
                CHECK(payload==before);return;
            }
            CryptoFrame(message,static_cast<u32>(payload.size()));
            std::memcpy(crypto_plain.data()+12,payload.data(),payload.size());
            u32 checksum=0xffffffffu;
            for(size_t at=4;at<crypto_plain.size();++at){checksum^=crypto_plain[at];for(unsigned bit=0;bit<8;++bit)checksum=(checksum>>1)^((checksum&1)?0xedb88320u:0u);}
            checksum=~checksum;std::memcpy(crypto_plain.data(),&checksum,4);
            std::vector<u8> wire;CHECK(rf::wire::TransformCtrnwValues(raw_fixture_key,raw_fixture_nonce,crypto_plain.data(),static_cast<u32>(crypto_plain.size()),wire));
            const auto input=wire;std::vector<u8> output(wire.size());
            CHECK(rf::CallNativeDecryptTest(raw_cipher.data(),output.data(),static_cast<u32>(output.size()),wire.data(),wire.size(),raw_fixture_nonce.data(),16,&RawCipherFixture,0x40,selected.data(),123,&wrapper)==9);
            CHECK(wire==input && output==crypto_plain);
        };
        deliver(0xc,fixture::Bytes(0x90,0));
        ConnectionState before{};CHECK(rf::CopyMemberPolicyTest(use_raw_domain,123,&before) && (before.profile.flags&0x20));
        (void)read_notifications();
        deliver(0x18,fixture::Animation({0x831}));deliver(0x18,fixture::Animation({0x831}));
        deliver(0x18,fixture::Animation({1,2,3,4,5,6,7,8,0xffff0787}));
        ConnectionState after{};CHECK(rf::CopyMemberPolicyTest(use_raw_domain,123,&after));
        CHECK(after.animation.count==3 && (after.profile.flags&0x80000) &&
              after.profile.glitch_time_seconds==before.profile.glitch_time_seconds);
        CHECK(rf::wire::EvaluateRawAdmission(before.profile.flags,true,true,true)==
              rf::wire::EvaluateRawAdmission(after.profile.flags,true,true,true));
        CHECK(read_notifications().second.count==0);
        CHECK(member_lock_depth==0 && member_reference_count==1);
    }
    CHECK(rf::CallGameCallbackTestLifecycle(1,nullptr,&wrapper));
    CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    rf::BindEquipmentTestClock(0);
    rf::BindNativeWeaponParamTestCell(0);rf::BindAnimationFactTestSetting(2);
    rf::BindCurrentRawSessionTestAccessor(nullptr);session_fixture_lock=nullptr;
    {
        
        int first_manager=0,second_manager=0;member_returned=4;u32 manager_role=0;
        CHECK(rf::CallGameCallbackTestLifecycle(0,&first_manager,&wrapper));
        CHECK(BsGameTestConsume(&first_manager,&wrapper,0xb,reinterpret_cast<u8*>(&manager_role),4)==4);
        manager_role=9;CHECK(BsGameTestConsume(&first_manager,&wrapper,0xb,reinterpret_cast<u8*>(&manager_role),4)==0);
        BsCheatReasonSnapshot manager_reasons{};manager_reasons.size=sizeof(manager_reasons);manager_reasons.version=1;
        CHECK(BsGameReadCheatReasons(&manager_reasons)==1 && manager_reasons.reason_count==1);
        CHECK(manager_reasons.reasons[0].source==BS_CHEAT_SOURCE_CONSUME && manager_reasons.reasons[0].identity==123 &&
              manager_reasons.reasons[0].reasons==(u64{1}<<BS_CHEAT_ROLE_CHANGE) && (manager_reasons.reasons[0].flags&0x100000u));
        const auto previous_generation=manager_reasons.reasons[0].generation;
        CHECK(rf::CallGameCallbackTestLifecycle(0,&second_manager,&wrapper));
        CHECK(BsGameTestConsume(&second_manager,&wrapper,0xb,reinterpret_cast<u8*>(&manager_role),4)==4);
        CHECK(BsGameReadCheatReasons(&manager_reasons)==1 && manager_reasons.reason_count==1);
        CHECK(manager_reasons.reasons[0].source==BS_CHEAT_SOURCE_CONSUME && manager_reasons.reasons[0].identity==123 &&
              manager_reasons.reasons[0].generation!=previous_generation && !manager_reasons.reasons[0].reasons &&
              !(manager_reasons.reasons[0].flags&0x100000u));
        const auto manager_epoch=MemberReport().epoch;
        CHECK(rf::CallGameCallbackTestLifecycle(1,&first_manager,&wrapper));
        CHECK(rf::CallGameCallbackTestLifecycle(2,&first_manager,nullptr));
        CHECK(MemberReport().epoch==manager_epoch);
        ConnectionState manager_policy{};CHECK(rf::CopyMemberPolicyTest(false,123,&manager_policy) && manager_policy.character_type==9);
        manager_role=0;CHECK(BsGameTestConsume(&first_manager,&wrapper,0xb,reinterpret_cast<u8*>(&manager_role),4)==0);
        CHECK(rf::CopyMemberPolicyTest(false,123,&manager_policy) && manager_policy.character_type==9);
        CHECK(BsGameReadCheatReasons(&manager_reasons)==1 && manager_reasons.reason_count==1 &&
              manager_reasons.reasons[0].generation==manager_policy.generation && !manager_reasons.reasons[0].reasons &&
              !(manager_reasons.reasons[0].flags&0x100000u));
        
        member_rebuild_manager_during_original=&first_manager;
        CHECK(BsGameTestConsume(&second_manager,&wrapper,0xb,reinterpret_cast<u8*>(&manager_role),4)==0);
        CHECK(!rf::CopyMemberPolicyTest(false,123,&manager_policy));
        CHECK(BsGameTestConsume(&first_manager,&wrapper,0xb,reinterpret_cast<u8*>(&manager_role),4)==4);
        CHECK(rf::CallGameCallbackTestLifecycle(0,nullptr,&wrapper));
    }
    member_returned=4;
    member_source_fault=1;
    CHECK(MemberSourceFaultInvoke(&wrapper,bytes.data(),static_cast<u32>(bytes.size()))==0xe0421001);
    member_source_fault=0;CHECK(member_lock_depth==0 && member_reference_count==1);
    member_source_fault=2;
    CHECK(MemberSourceFaultInvoke(&wrapper,bytes.data(),static_cast<u32>(bytes.size()))==0xe0421001);
    member_source_fault=0;CHECK(member_lock_depth==0 && member_reference_count==1);
    member_bad_type=true;member_other_type_node[1]=reinterpret_cast<u64>(member_other_type_node.data());
    u64 rejected_value=999;
    CHECK(!rf::CopyRetainedNativeMemberIdentity(source,&wrapper,rejected_value) && rejected_value==0);
    CHECK(member_lock_depth==0 && member_reference_count==1);member_bad_type=false;
    
    auto concrete_source=source;concrete_source.backing_vtable=backing[0];concrete_source.expected_type_slot=0;
    CHECK(rf::CopyRetainedNativeMemberIdentity(concrete_source,&wrapper,rejected_value) && rejected_value==123);
    CHECK(member_lock_depth==0 && member_reference_count==1);
    CHECK(MemberReport().policy_bound==1); 
    member_returned=0xb0;CHECK(rf::BindNativeMemberIdentityTestMethods(nullptr));
    BsGameTestOriginal(saved);CHECK(BsGameStop()==1);
}
void OwnedRawCases(RawObject& object) {
    CHECK(BsGameInstall()==1);
    auto codec=std::make_shared<OwnedFixtureCodec>();
    auto owner=std::make_shared<int>(1);
    auto chain=std::make_shared<rf::RawReceiveChain>(rf::RawBinding{&object,&OwnedRawOriginal,1,owner,codec});
    const rf::handoff::PeerIdentity peer{77,9};
    CHECK(chain->ReplaceSession({1,2,3,4},&peer,1)==rf::handoff::Status::Ok);
    CHECK(rf::PublishRawChain(chain));
    
    object.vtable[2]=reinterpret_cast<u64>(&AlternateRawOriginal);
    raw={};raw.result=0xA5;raw.writeLength=true;raw.outputLength=9;raw.outputSender=77;
    raw.writeWire=true;raw.outputByte=0x40;
    std::array<u8,16> wire{};u32 value=0xc12;std::memcpy(wire.data()+5,&value,4);
    u32 length=0;u64 sender=0;
    CHECK(RawCase(object,wire.data(),16,&length,&sender,0,BS_MODIFY,true,0x1122334455667788ull)==0xA5);
    CHECK(codec->observed_tag==0x1122334455667788ull);
    std::memcpy(&value,wire.data()+5,4);CHECK(value==0xffffffffu && codec->decodes==1 && codec->encodes==1);
    
    
    bool required=false;auto* outer=rf::AcquireRawCall(&object,&required);
    CHECK(required && outer);
    const auto calls_before=raw.calls,alternate_before=alternateRawCalls;
    CHECK(RawCase(object,wire.data(),16,&length,&sender,0,BS_DROP,false)==0);
    CHECK(length==0 && raw.calls==calls_before && alternateRawCalls==alternate_before);
    rf::ReleaseRawCall(outer);
    ownedRaise=true;
    CHECK(OwnedRaisingCall(&object,wire.data(),&length,&sender)==0xE0425302);
    ownedRaise=false;
    CHECK(rf::StopPublishedRawChain(0)); 
    object.vtable[2]=reinterpret_cast<u64>(&RawOriginal);
    CHECK(BsGameStop()==1);
}
}
int main() {
    BsGameKickReport kick{};kick.size=sizeof(kick);kick.version=1;
    CHECK(BsGameKickFlagged(&kick)==0 && kick.attempted==0);
    kick.version=2;CHECK(BsGameKickFlagged(&kick)==0);kick.version=1;
    CHECK(rf::GameCallbackTestRuntime() == nullptr);
    CHECK(!rf::BindGameCallbackTestOriginal(0, reinterpret_cast<void*>(&CreateOriginal)));
    CreateImage();
    OriginalSignatures();
    CHECK(BsGameInstall() == 1);
    runtime = rf::GameCallbackTestRuntime();
    CHECK(runtime != nullptr && runtime->basic.enabled == 1);
    CheckReport(BS_GAME_INSTALLED, 1);
    CHECK(BsGameKickFlagged(&kick)==1 && kick.selected==0 && kick.attempted==0);
    CHECK(rf::BindGameCallbackTestOriginal(0, reinterpret_cast<void*>(&CreateOriginal)));
    CHECK(rf::BindGameCallbackTestOriginal(1, reinterpret_cast<void*>(&RemoveOriginal)));
    CHECK(rf::BindGameCallbackTestOriginal(2, reinterpret_cast<void*>(&ClearOriginal)));
    CHECK(rf::BindGameCallbackTestOriginal(3, reinterpret_cast<void*>(&IngressOriginal)));
    CHECK(!rf::BindGameCallbackTestOriginal(4, reinterpret_cast<void*>(&IngressOriginal)));
    CHECK(!rf::BindGameCallbackTestOriginal(0, nullptr));
    std::array<u64, 3> vtable{0, 0, reinterpret_cast<u64>(&RawOriginal)};
    RawObject object{vtable.data()};
    LifecycleCases();
    IngressCases();
    RawCases(object);
    RawBindingAndReturnOrder(object);
    CHECK(runtime->seen == 0 && runtime->dropped == 0 && runtime->modified == 0 && runtime->unavailable == 0);
    CHECK(BsGameStop() == 1);
    CheckReport(BS_GAME_STOPPED, 0);
    OriginalSignatures();
    StoppedCases(object);
    InactiveMirrorCases(object);
    CHECK(runtime->basic.enabled == 0);
    CHECK(runtime->seen == 0 && runtime->dropped == 0 && runtime->modified == 0 && runtime->unavailable == 0);
    CHECK(reentryChecks == lifecycle[0].calls + lifecycle[1].calls + lifecycle[2].calls + ingress.calls + raw.calls);
    CHECK(lifecycle[0].calls == 1 && lifecycle[1].calls == 1 && lifecycle[2].calls == 1);

    CHECK(ingress.calls == 6 && raw.calls == 23 && alternateRawCalls == 2);
    OriginalSignatures();
    
    
    {
        std::array<BsNativeTrace,128> trace{};BsNativeTraceReport report{};
        CHECK(rf::ReadNativeTrace(trace.data(),static_cast<u32>(trace.size()),report));
        CHECK(report.count==7 && report.lost==0 && report.pending==0);
        CHECK(trace[6].kind==6 && trace[6].call_id==3 && !trace[6].manager && !trace[6].identity);
        for(u32 i=0;i<3;++i){
            const auto& begin=trace[i*2];const auto& end=trace[i*2+1];
            CHECK(begin.kind==i+2 && end.kind==i+2);
            CHECK(begin.phase==1 && end.phase==2 && begin.call_id==end.call_id);
            CHECK(begin.manager==end.manager && begin.identity==end.identity);
            CHECK(begin.thread_id==GetCurrentThreadId() && end.thread_id==begin.thread_id);
            CHECK(begin.mutation==i+1 && end.mutation==begin.mutation);
        }
    }
    OwnedRawCases(object);CtSupplementCases();NativeCryptoCases();IndependentRawCases();MemberObservationCases();
    std::printf("{\"suite\":\"native_callbacks\",\"result\":\"PASS\",\"checks\":%u,"
        "\"original_callback_calls\":%u,\"synthetic_current_process_only\":true,"
        "\"real_prepare_install_stop\":true,\"private_gate_released_in_originals\":true,"
        "\"callback_start_stop_refused\":true,\"raw_false_length_not_read\":true,"
        "\"raw_post_original_bytes_checked\":true,\"raw_live_slot_binding_checked\":true,"
        "\"inactive_routing_overrides_enabled_mirror\":true,"
        "\"empty_table_reset_only\":true,\"transport_crypto_validated\":false,"
        "\"probe_trampoline_gateway_or_game_helper_executed\":false,"
        "\"resources_retained_until_exit\":true,\"game_accessed\":false,\"live_validated\":false}\n",
        checks, reentryChecks);
    return 0;
}
