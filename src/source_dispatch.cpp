#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <atomic>
#include <limits>
#include "rf/source_dispatch.hpp"
#include "rf/source_selection.hpp"
#include "rf/source_queue_move.hpp"
#include "rf/source_fragment.hpp"
#include "rf/stream_diagnostics.hpp"
#include "source_dequeue_gateway.inc"
#include "source_selection_gateway.inc"
#include "source_dispatch_gateway.inc"
#include "source_binding_gateway.inc"
#include "payload_origin_gateway.inc"
#include <array>
#include <cstring>
static_assert(rf::source_dequeue_gateway::CallBytes==sizeof(rf::SourceDequeueCall));
static_assert(rf::source_selection_gateway::CallBytes==sizeof(rf::SourceSelectionCall));
static_assert(rf::source_gateway::CallAbi==rf::SourceDispatchCallAbi);
static_assert(rf::source_gateway::CallBytes==sizeof(rf::SourceDispatchCall));
static_assert(rf::payload_origin_gateway::CallAbi==rf::SourcePayloadCopyCallAbi);
static_assert(rf::payload_origin_gateway::CallBytes==sizeof(rf::SourcePayloadCopyCall));
namespace rf {
namespace {
thread_local const SourceDispatchFrame* current=nullptr;


struct QueueCharge {
    std::uint64_t address=0, serial=0, session=0;
    std::uint32_t bytes=0, kind=0;
};
struct QueueCharges {
    std::atomic_flag gate{};
    std::array<QueueCharge,32> rows{};
    std::uint64_t release_sites=0;
};
std::array<QueueCharges,64> queue_charges{};
std::atomic<std::uint64_t> queue_session{1}, queue_missed_events{0};

void ObserveQueueCharge(std::uint64_t address,QueueCharge charge,bool release_site=false) noexcept {
    if(!address)return;
    auto& bucket=queue_charges[((address>>4)^(address>>12)) % queue_charges.size()];
    if(bucket.gate.test_and_set(std::memory_order_acquire)) {
        queue_missed_events.fetch_add(1,std::memory_order_relaxed);
        return;
    }
    QueueCharge* empty=nullptr;
    bool found=false;
    for(auto& row:bucket.rows) {
        if(row.address==address) {
            found=true;
            if(row.serial!=charge.serial) {
                if(release_site)++bucket.release_sites;
                else queue_missed_events.fetch_add(1,std::memory_order_relaxed);
                row=charge;
            }
            break;
        }
        if(!row.address && !empty)empty=&row;
    }
    if(!found && charge.address) {
        if(empty)*empty=charge;
        else queue_missed_events.fetch_add(1,std::memory_order_relaxed);
    }
    bucket.gate.clear(std::memory_order_release);
}

std::atomic<std::uint64_t> observation_epoch{2};
std::atomic<std::uint64_t> unwind_failures{0};
std::atomic_flag binding_gate=ATOMIC_FLAG_INIT;
SourceBindingObservation last_binding{};
std::uint64_t binding_sequence=0;
std::atomic<std::uint64_t> binding_revision{1};
std::atomic<std::uint64_t> session_revision{1};
std::atomic_flag assignment_gate=ATOMIC_FLAG_INIT;
SourceSessionAssignmentObservation last_assignment{};
std::uint64_t assignment_sequence=0;
std::atomic_flag payload_gate=ATOMIC_FLAG_INIT;
SourcePayloadObservation last_payload{};
std::atomic_flag queue_gate=ATOMIC_FLAG_INIT;
SourceQueueObservation last_queue{};
std::uint64_t queue_sequence=0;
std::atomic<std::uint64_t> next_payload_serial{1};
std::uint64_t ReservePayloadSerial() noexcept {
    auto value=next_payload_serial.load(std::memory_order_relaxed);
    while(value) {
        const auto next=value==(std::numeric_limits<std::uint64_t>::max)()?0:value+1;
        if(next_payload_serial.compare_exchange_weak(value,next,std::memory_order_relaxed))return value;
    }
    return 0;
}

struct DequeueFrame {
    SourceDequeueCall* call;
    DequeueFrame* previous;
    std::uint64_t epoch,session_revision,binding_revision;
    std::uint32_t selections;
    bool usable;
    SourceSelectionObservation selected;
};
thread_local DequeueFrame* dequeue_current=nullptr;
std::atomic_flag selection_gate=ATOMIC_FLAG_INIT;
SourceSelectionObservation last_selection{};
std::uint64_t selection_sequence=0;
bool DequeueCurrent(const DequeueFrame* frame) noexcept {
    return frame && frame==dequeue_current && frame->call && (frame->epoch&1) &&
        frame->session_revision && frame->binding_revision &&
        frame->epoch==observation_epoch.load(std::memory_order_acquire) &&
        frame->session_revision==session_revision.load(std::memory_order_acquire) &&
        frame->binding_revision==binding_revision.load(std::memory_order_acquire);
}

inline constexpr std::size_t ActivePayloadCapacity=256;
struct ActivePayloadRow {
    std::uint64_t address=0,birth=0,revision=0,epoch=0,session=0,binding=0;
    SourcePayloadObservation value{};
};
std::array<ActivePayloadRow,ActivePayloadCapacity> active_payloads{};
std::atomic_flag active_payload_gate=ATOMIC_FLAG_INIT;
std::atomic<std::uint64_t> active_payload_revision{1};
void InvalidateActivePayloads() noexcept {
    auto value=active_payload_revision.load(std::memory_order_acquire);
    while(value) {
        const auto next=value==(std::numeric_limits<std::uint64_t>::max)()?0:value+1;
        if(active_payload_revision.compare_exchange_weak(value,next,std::memory_order_acq_rel))return;
    }
}
bool ActiveStampCurrent(const ActivePayloadRow& row) noexcept {
    return row.birth && row.revision && (row.epoch&1) && row.session && row.binding &&
        row.revision==active_payload_revision.load(std::memory_order_acquire) &&
        row.epoch==observation_epoch.load(std::memory_order_acquire) &&
        row.session==session_revision.load(std::memory_order_acquire) &&
        row.binding==binding_revision.load(std::memory_order_acquire);
}
std::uint64_t BeginPayloadBirth(std::uint64_t address,std::uint64_t birth) noexcept {
    
    const auto revision=active_payload_revision.load(std::memory_order_acquire);
    const auto epoch=observation_epoch.load(std::memory_order_acquire);
    const auto session=session_revision.load(std::memory_order_acquire),binding=binding_revision.load(std::memory_order_acquire);
    if(!address)return 0;
    
    if(active_payload_gate.test_and_set(std::memory_order_acquire)){InvalidateActivePayloads();return 0;}
    
    for(auto& row:active_payloads)if(row.address==address)row={};
    std::uint64_t opened=0;
    if(birth && revision && (epoch&1) && session && binding &&
       revision==active_payload_revision.load(std::memory_order_acquire) &&
       epoch==observation_epoch.load(std::memory_order_acquire) &&
       session==session_revision.load(std::memory_order_acquire) &&
       binding==binding_revision.load(std::memory_order_acquire)) {
        for(auto& row:active_payloads)if(!ActiveStampCurrent(row)) {
            row={address,birth,revision,epoch,session,binding,{}};opened=revision;break;
        }
    }
    active_payload_gate.clear(std::memory_order_release);return opened;
}
void FinishPayloadBirth(std::uint64_t address,std::uint64_t birth,std::uint64_t revision,
                        const SourcePayloadObservation* value) noexcept {
    if(!revision)return;
    
    if(active_payload_gate.test_and_set(std::memory_order_acquire)){InvalidateActivePayloads();return;}
    for(auto& row:active_payloads)if(row.address==address && row.birth==birth && row.revision==revision) {
        
        if(value && value->allocation_serial==birth && ActiveStampCurrent(row) &&
           value->observation_epoch==row.epoch && value->session_revision==row.session &&
           value->binding_revision==row.binding)row.value=*value;
        else row={};
        break;
    }
    active_payload_gate.clear(std::memory_order_release);
}
struct DescriptorFields {std::uint32_t key=0,type=0;std::uint64_t callback=0,context=0;};
bool ReadValue(std::uint64_t address,void* out,SIZE_T bytes) noexcept {
    SIZE_T read=0;
    return address && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),out,bytes,&read) && read==bytes;
}
bool ReadDescriptor(std::uint64_t address,DescriptorFields* out) noexcept {
    std::array<unsigned char,0x50> value{};
    if(!ReadValue(address,value.data(),value.size()))return false;
    std::memcpy(&out->key,value.data(),4);std::memcpy(&out->type,value.data()+0x30,4);
    std::memcpy(&out->callback,value.data()+0x40,8);std::memcpy(&out->context,value.data()+0x48,8);
    return true;
}
static_assert(decltype(observation_epoch)::is_always_lock_free);
struct QueueRecordFields {std::uint64_t payload=0;std::uint32_t channel=0,length=0,retry=0;};
bool ReadQueueRecord(std::uint64_t address,QueueRecordFields& out) noexcept {
    std::array<unsigned char,0x58> bytes{};
    if(!ReadValue(address,bytes.data(),bytes.size()))return false;
    std::memcpy(&out.channel,bytes.data()+0x40,4);std::memcpy(&out.payload,bytes.data()+0x48,8);
    std::memcpy(&out.length,bytes.data()+0x50,4);std::memcpy(&out.retry,bytes.data()+0x54,4);return true;
}
bool SameQueueRecord(const QueueRecordFields& a,const QueueRecordFields& b) noexcept {
    return a.payload==b.payload && a.channel==b.channel && a.length==b.length && a.retry==b.retry;
}
bool ReadQueueBounds(std::uint64_t vector,std::uint64_t stride,std::array<std::uint64_t,3>& value) noexcept {
    return ReadValue(vector,value.data(),sizeof(value)) && value[1]>=value[0] && value[2]>=value[1] &&
        (value[0] || (!value[1] && !value[2])) && (value[1]-value[0])%stride==0 &&
        (value[2]-value[0])%stride==0 && (value[1]-value[0])/stride<=4096;
}


inline constexpr std::size_t RecordLinkCapacity=128;
struct RecordLink {
    std::uint64_t revision=0,context=0,vector=0,record=0;
    std::uint32_t kind=0;
    QueueRecordFields fields{};
    
    std::array<unsigned char,0x40> header{};
    SourcePayloadObservation token{};
};
std::array<RecordLink,RecordLinkCapacity> record_links{};
std::atomic_flag record_link_gate=ATOMIC_FLAG_INIT;
std::atomic<std::uint64_t> record_link_revision{1};
void InvalidateRecordLinks() noexcept {
    auto value=record_link_revision.load(std::memory_order_acquire);
    while(value) {
        const auto next=value==(std::numeric_limits<std::uint64_t>::max)()?0:value+1;
        if(record_link_revision.compare_exchange_weak(value,next,std::memory_order_acq_rel))return;
    }
}
bool RecordLinkStamp(const RecordLink& row,std::uint64_t revision) noexcept {
    const auto& token=row.token;
    return revision && row.revision==revision && token.allocation_serial && (token.observation_epoch&1) &&
        token.observation_epoch==observation_epoch.load(std::memory_order_acquire) &&
        token.session_revision==session_revision.load(std::memory_order_acquire) &&
        token.binding_revision==binding_revision.load(std::memory_order_acquire);
}
void ForgetRecordVector(std::uint64_t vector) noexcept {
    if(record_link_gate.test_and_set(std::memory_order_acquire)){InvalidateRecordLinks();return;}
    for(auto& row:record_links)if(row.vector==vector)row={};
    record_link_gate.clear(std::memory_order_release);
}
bool ReadRecordLink(std::uint64_t context,std::uint64_t vector,std::uint64_t record,std::uint32_t kind,
                    const QueueRecordFields& fields,std::uint64_t revision,SourcePayloadObservation& out) noexcept {
    out={};
    std::array<unsigned char,0x40> header{};
    if(!ReadValue(record,header.data(),header.size()))return false;
    if(!revision || record_link_gate.test_and_set(std::memory_order_acquire))return false;
    SourcePayloadObservation token{};
    for(const auto& row:record_links)if(RecordLinkStamp(row,revision) && row.context==context &&
        row.vector==vector && row.record==record && row.kind==kind && row.header==header && SameQueueRecord(row.fields,fields)) {
        token=row.token;break;
    }
    record_link_gate.clear(std::memory_order_release);
    if(revision!=record_link_revision.load(std::memory_order_acquire) || !SourcePayloadActive(token))return false;
    out=token;return true;
}
void StoreRecordLink(std::uint64_t vector,std::uint64_t record,std::uint32_t kind,
                     const QueueRecordFields& fields,const SourcePayloadObservation& token,std::uint64_t revision) noexcept {
    std::array<unsigned char,0x40> header{};
    if(!ReadValue(record,header.data(),header.size()) || !revision ||
       revision!=record_link_revision.load(std::memory_order_acquire) || !SourcePayloadActive(token))return;
    if(record_link_gate.test_and_set(std::memory_order_acquire)){InvalidateRecordLinks();return;}
    if(revision==record_link_revision.load(std::memory_order_acquire)) {
        RecordLink* destination=nullptr;
        
        for(auto& row:record_links)if(row.vector==vector && row.record==record){destination=&row;break;}
        if(!destination)for(auto& row:record_links)if(!RecordLinkStamp(row,revision)){destination=&row;break;}
        if(destination)*destination={revision,token.context_tag,vector,record,kind,fields,header,token};
        
        else InvalidateRecordLinks();
    }
    record_link_gate.clear(std::memory_order_release);
}
struct QueueMoveFrame {
    SourceQueueMoveCall* call;
    QueueMoveFrame* previous;
    std::uint64_t epoch,session,binding,destination=0;
    std::uint64_t record_revision=0;
    std::uint32_t count=0,commits=0;
    bool usable=false;
    std::array<QueueRecordFields,QueueMoveCaptureCapacity> records{};
    std::array<SourcePayloadObservation,QueueMoveCaptureCapacity> tokens{};
    
    std::uint64_t prefix_begin=0,prefix_capacity=0;
    std::uint32_t prefix_count=0;
    bool prefix_captured=false;
    std::array<QueueRecordFields,QueueMoveCaptureCapacity> prefix_records{};
    std::array<std::array<unsigned char,0x40>,QueueMoveCaptureCapacity> prefix_headers{};
    std::array<SourcePayloadObservation,QueueMoveCaptureCapacity> prefix_tokens{};
};
thread_local QueueMoveFrame* move_current=nullptr;
bool MoveFrameCurrent(const QueueMoveFrame* frame) noexcept;
void CaptureOrdinaryPrefix(QueueMoveFrame& frame) noexcept {
    const auto& call=*frame.call;
    if((call.kind!=1 && call.kind!=2) || !call.context ||
       call.context>(std::numeric_limits<std::uint64_t>::max)()-0x2b0 || call.vector!=call.context+0x2b0)return;
    std::array<std::uint64_t,3> bounds{};
    if(!ReadQueueBounds(call.vector,0x58,bounds))return;
    const auto count=(bounds[1]-bounds[0])/0x58;
    if(count>QueueMoveCaptureCapacity)return;
    frame.prefix_begin=bounds[0];frame.prefix_capacity=bounds[2];frame.prefix_count=static_cast<std::uint32_t>(count);
    for(std::uint32_t i=0;i<frame.prefix_count;++i) {
        const auto record=bounds[0]+std::uint64_t{i}*0x58;
        if(!ReadQueueRecord(record,frame.prefix_records[i]) ||
           !ReadValue(record,frame.prefix_headers[i].data(),frame.prefix_headers[i].size()))return;
        auto& token=frame.prefix_tokens[i];
        if(ReadRecordLink(call.context,call.vector,record,1,frame.prefix_records[i],frame.record_revision,token) &&
           (token.observation_epoch!=frame.epoch || token.session_revision!=frame.session || token.binding_revision!=frame.binding))token={};
    }
    frame.prefix_captured=true;
}
void RestoreOrdinaryPrefix(const QueueMoveFrame& frame) noexcept {
    if(!frame.prefix_captured || !frame.usable || frame.commits!=1 || !MoveFrameCurrent(&frame) ||
       frame.record_revision!=record_link_revision.load(std::memory_order_acquire))return;
    std::array<std::uint64_t,3> bounds{};
    
    
    if(!ReadQueueBounds(frame.call->vector,0x58,bounds) ||
       (bounds[1]-bounds[0])/0x58!=std::uint64_t{frame.prefix_count}+1)return;
    for(std::uint32_t i=0;i<frame.prefix_count;++i) {
        const auto& token=frame.prefix_tokens[i];
        if(!token.allocation_serial)continue;
        const auto record=bounds[0]+std::uint64_t{i}*0x58;QueueRecordFields actual{};
        std::array<unsigned char,0x40> header{};
        if(!ReadQueueRecord(record,actual) || !SameQueueRecord(actual,frame.prefix_records[i]) ||
           !ReadValue(record,header.data(),header.size()) || header!=frame.prefix_headers[i] || !MoveFrameCurrent(&frame))continue;
        StoreRecordLink(frame.call->vector,record,1,actual,token,frame.record_revision);
    }
}

struct WorkerBatchFrame {
    SourceQueueMoveCall* call;
    WorkerBatchFrame* previous;
    std::uint64_t epoch,session,binding,revision,begin=0;
    std::uint32_t count=0;
    bool usable=false;
    std::array<QueueRecordFields,QueueMoveCaptureCapacity> records{};
    std::array<std::array<unsigned char,0x40>,QueueMoveCaptureCapacity> headers{};
    std::array<SourcePayloadObservation,QueueMoveCaptureCapacity> tokens{};
    SourceFragmentOrigin pending{};
    std::uint64_t pending_stack=0;
};
thread_local WorkerBatchFrame* batch_current=nullptr;
bool BatchCurrent(const WorkerBatchFrame* b) noexcept {
    return b && b==batch_current && b->call && (b->epoch&1) && b->session && b->binding && b->revision &&
        b->epoch==observation_epoch.load(std::memory_order_acquire) &&
        b->session==session_revision.load(std::memory_order_acquire) &&
        b->binding==binding_revision.load(std::memory_order_acquire) &&
        b->revision==record_link_revision.load(std::memory_order_acquire);
}
bool BatchChild(const WorkerBatchFrame* b,const SourceQueueMoveCall& call) noexcept {
    return BatchCurrent(b) && b->call->callee_stack>=0xd0 && call.context==b->call->vector &&
        call.native_stack==b->call->callee_stack-0xd0;
}


bool PeekLookupOrigin(WorkerBatchFrame* b,const SourceQueueMoveCall& call,SourceFragmentOrigin& out) noexcept {
    out={};
    if(!BatchCurrent(b) || !b->usable || b->call->callee_stack<0x100 ||
       call.native_stack!=b->call->callee_stack-0x100 || call.source<b->begin || (call.source-b->begin)%0x58)return false;
    const auto index=(call.source-b->begin)/0x58;
    if(index>=b->count)return false;
    const auto i=static_cast<std::size_t>(index);QueueRecordFields actual{};
    std::array<unsigned char,0x40> header{};
    const auto token=b->tokens[i];
    if(!ReadQueueRecord(call.source,actual) || !SameQueueRecord(actual,b->records[i]) ||
       !ReadValue(call.source,header.data(),header.size()) || header!=b->headers[i] || !SourcePayloadActive(token) || !BatchCurrent(b))return false;
    out.payload=token;out.manager=call.vector;out.identity_slot=call.source;out.input=actual.payload;
    out.record_revision=b->revision;out.length=actual.length;out.transport_kind=actual.channel==2?1u:0u;
    return true;
}
std::uint64_t SourceLookupWorker(SourceQueueMoveCall* call) {
    auto* b=batch_current;SourceFragmentOrigin candidate{};
    if(b){b->pending={};b->pending_stack=0;}
    const bool matched=PeekLookupOrigin(b,*call,candidate);
    std::uint64_t result=0;bool returned=false;
    __try {
        using Invoke=std::uint64_t(*)(SourceQueueMoveCall*);
        result=reinterpret_cast<Invoke>(call->thunk)(call);returned=true;
        SourceFragmentOrigin checked{};
        if(matched && result && PeekLookupOrigin(b,*call,checked) &&
           checked.payload.allocation_serial==candidate.payload.allocation_serial) {
            candidate.connection=result;b->pending=candidate;b->pending_stack=call->native_stack;
        }
    } __finally {if(!returned)CancelSourceDispatchObservation();}
    return result;
}
struct FragmentInputFrame {
    WorkerBatchFrame* batch;
    FragmentInputFrame* previous;
    SourceFragmentOrigin origin;
};
thread_local FragmentInputFrame* fragment_input_current=nullptr;
std::uint64_t SourceFragmentInputWorker(SourceQueueMoveCall* call) {
    auto* b=batch_current;SourceFragmentOrigin candidate{};
    u32 reason=BS_STREAM_NO_BATCH;
    if(b) {
        const auto pending=b->pending;const auto stack=b->pending_stack;
        
        b->pending={};b->pending_stack=0;
        
        if(!BatchCurrent(b) || !b->usable) reason=BS_STREAM_BATCH_UNAVAILABLE;
        else if(!pending.payload.allocation_serial) reason=BS_STREAM_NO_LOOKUP;
        else if(stack!=call->native_stack || b->call->callee_stack<0x100 ||
                stack!=b->call->callee_stack-0x100) reason=BS_STREAM_STACK_MISMATCH;
        else if(call->vector!=pending.connection || call->source!=pending.transport_kind ||
                call->range_begin!=pending.input || call->range_end!=pending.length) reason=BS_STREAM_ARGUMENT_MISMATCH;
        else if(pending.record_revision!=b->revision) reason=BS_STREAM_RECORD_CHANGED;
        else if(!SourcePayloadActive(pending.payload)) reason=BS_STREAM_PAYLOAD_UNAVAILABLE;
        else {
            
            auto lookup=*call;lookup.vector=pending.manager;lookup.source=pending.identity_slot;
            SourceFragmentOrigin checked{};
            if(!PeekLookupOrigin(b,lookup,checked)) reason=BS_STREAM_RECORD_UNAVAILABLE;
            else if(checked.payload.allocation_serial!=pending.payload.allocation_serial) reason=BS_STREAM_ALLOCATION_CHANGED;
            else {candidate=pending;reason=BS_STREAM_ORIGIN_AVAILABLE;}
        }
    }
    FragmentInputFrame frame{b,fragment_input_current,candidate};
    const auto saved_error=GetLastError();
    BsStreamEvent observation{};
    observation.timestamp_ms=GetTickCount64();
    observation.observation_epoch=b?b->epoch:observation_epoch.load(std::memory_order_acquire);
    observation.phase=BS_STREAM_ENTER;observation.origin_reason=reason;
    
    observation.input_bytes=static_cast<u32>(call->range_end);
    observation.transport_kind=static_cast<u32>(call->source);observation.thread_id=GetCurrentThreadId();
    observation.flags=(candidate.payload.allocation_serial?BS_STREAM_ORIGIN_CAPTURED:0u)|
        ((call->range_end>>32)?BS_STREAM_LENGTH_HIGH_BITS:0u);
    const auto diagnostic_id=SharedStreamDiagnostics().Begin(observation);
    SetLastError(saved_error);
    std::uint64_t result=0;bool returned=false;
    __try {
        
        fragment_input_current=&frame;
        using Invoke=std::uint64_t(*)(SourceQueueMoveCall*);
        result=reinterpret_cast<Invoke>(call->thunk)(call);returned=true;
    } __finally {
        const auto exit_error=GetLastError();
        SourceFragmentOrigin exit_origin{};
        const u32 exit_flags=returned && ReadCurrentSourceFragmentOrigin(&exit_origin)?BS_STREAM_ORIGIN_CURRENT_AT_EXIT:0u;
        if(!returned)CancelSourceDispatchObservation();
        fragment_input_current=frame.previous;
        SharedStreamDiagnostics().End(diagnostic_id,returned?BS_STREAM_RETURNED:BS_STREAM_UNWOUND,
            returned && (result&0xff)!=0,exit_flags,GetTickCount64());
        SetLastError(exit_error);
    }
    return result;
}
std::uint64_t SourceBatchWorker(SourceQueueMoveCall* call) {
    WorkerBatchFrame frame{call,batch_current,observation_epoch.load(std::memory_order_acquire),
        session_revision.load(std::memory_order_acquire),binding_revision.load(std::memory_order_acquire),
        record_link_revision.load(std::memory_order_acquire)};
    std::uint64_t result=0;bool returned=false;
    __try {
        batch_current=&frame;
        
        using Invoke=std::uint64_t(*)(SourceQueueMoveCall*);
        result=reinterpret_cast<Invoke>(call->thunk)(call);returned=true;
    } __finally {
        frame.usable=false;
        if(!returned)CancelSourceDispatchObservation();
        batch_current=frame.previous;
    }
    return result;
}
void TakeBatchRetry(const SourceQueueMoveCall& call,const QueueRecordFields& actual,
                    SourcePayloadObservation& token) noexcept {
    token={};auto* b=batch_current;
    if(!BatchChild(b,call) || !b->usable || call.source<b->begin || (call.source-b->begin)%0x58)return;
    const auto index=(call.source-b->begin)/0x58;
    if(index>=b->count)return;
    auto expected=b->records[static_cast<std::size_t>(index)];
    const auto candidate=b->tokens[static_cast<std::size_t>(index)];
    
    b->tokens[static_cast<std::size_t>(index)]={};
    if(!expected.retry || actual.retry!=expected.retry-1)return;
    expected.retry=actual.retry;
    std::array<unsigned char,0x40> header{};
    if(!SameQueueRecord(expected,actual) || !ReadValue(call.source,header.data(),header.size()) ||
       header!=b->headers[static_cast<std::size_t>(index)] || !BatchCurrent(b) || !SourcePayloadActive(candidate))return;
    token=candidate;
}
void CaptureLocalBatch(const QueueMoveFrame& move) noexcept {
    auto* b=batch_current;const auto& call=*move.call;
    if(!BatchChild(b,call) || call.vector!=b->call->callee_stack-0x60 || !move.usable ||
       move.record_revision!=b->revision || move.count>QueueMoveCaptureCapacity)return;
    b->begin=move.destination;b->count=move.count;b->usable=false;
    for(std::uint32_t i=0;i<b->count;++i) {
        const auto record=b->begin+std::uint64_t{i}*0x58;
        if(!ReadQueueRecord(record,b->records[i]) || !ReadValue(record,b->headers[i].data(),b->headers[i].size()))return;
        b->tokens[i]=move.tokens[i];
    }
    b->usable=BatchCurrent(b);
}
std::atomic_flag move_gate=ATOMIC_FLAG_INIT;
SourceQueueMoveObservation last_move{};
std::uint64_t move_sequence=0;
bool MoveFrameCurrent(const QueueMoveFrame* frame) noexcept {
    return frame && frame==move_current && frame->call && (frame->epoch&1) && frame->session && frame->binding &&
        frame->epoch==observation_epoch.load(std::memory_order_acquire) &&
        frame->session==session_revision.load(std::memory_order_acquire) &&
        frame->binding==binding_revision.load(std::memory_order_acquire);
}
void ObserveMoveCommit(std::uint64_t vector,std::uint64_t kind,std::uint64_t native_stack) noexcept {
    auto* frame=move_current;
    if(!frame || frame->call->kind==3)return;
    if(frame->commits!=(std::numeric_limits<std::uint32_t>::max)())++frame->commits;
    else frame->usable=false;
    const auto& call=*frame->call;
    if(!frame->usable || !MoveFrameCurrent(frame) || kind!=1 || frame->commits!=1 ||
       call.callee_stack<0x40 || native_stack!=call.callee_stack-0x40 || vector!=call.vector) {
        frame->usable=false;return;
    }
    std::array<std::uint64_t,3> bounds{};QueueRecordFields tail{};
    if(!ReadQueueBounds(vector,0x58,bounds) || bounds[1]-bounds[0]<0x58 ||
       !ReadQueueRecord(bounds[1]-0x58,tail) || !SameQueueRecord(tail,frame->records[0])) {
        frame->usable=false;return;
    }
    frame->destination=bounds[1]-0x58;
    
    if(frame->tokens[0].allocation_serial && !SourcePayloadActive(frame->tokens[0]))frame->tokens[0]={};
}
EXCEPTION_DISPOSITION SourceDispatchUnwind(EXCEPTION_RECORD* record,ULONG64 frame,
                                          CONTEXT*,DISPATCHER_CONTEXT*) noexcept {
    if(!record || !(record->ExceptionFlags&(EXCEPTION_UNWINDING|EXCEPTION_EXIT_UNWIND)))
        return ExceptionContinueSearch; 
    CancelSourceDispatchObservation();
    if((record->ExceptionFlags&EXCEPTION_STACK_INVALID) || frame<8 ||
       frame>(std::numeric_limits<std::uint64_t>::max)()-0x38) {
        unwind_failures.fetch_add(1,std::memory_order_relaxed);return ExceptionContinueSearch;
    }
    __try {
        
        auto* call=*reinterpret_cast<SourceDispatchCall**>(frame+0x30);
        if(!call || !current || current->call!=call) {
            unwind_failures.fetch_add(1,std::memory_order_relaxed);return ExceptionContinueSearch;
        }
        if(call->cleanup_status || !call->callback_stack)return ExceptionContinueSearch;
        if(call->callback_stack!=frame-8 || !call->caller_argument_slot) {
            unwind_failures.fetch_add(1,std::memory_order_relaxed);return ExceptionContinueSearch;
        }
        const auto value=*reinterpret_cast<const std::uint64_t*>(frame+0x20);
        *reinterpret_cast<std::uint64_t*>(call->caller_argument_slot)=value;
        call->cleanup_status=2; 
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        
        unwind_failures.fetch_add(1,std::memory_order_relaxed);
    }
    return ExceptionContinueSearch;
}
}
bool ReadCurrentSourceFragmentOrigin(SourceFragmentOrigin* out) noexcept {
    if(!out)return false;
    *out={};const auto* frame=fragment_input_current;
    if(!frame || !BatchCurrent(frame->batch) || !frame->batch->usable || !frame->origin.payload.allocation_serial ||
       frame->origin.record_revision!=record_link_revision.load(std::memory_order_acquire) ||
       !SourcePayloadActive(frame->origin.payload))return false;
    *out=frame->origin;return true;
}
void RotateSourceQueueAccountingSession() noexcept {
    queue_session.fetch_add(1,std::memory_order_acq_rel);
}

SourceQueueAccounting ReadSourceQueueAccounting() noexcept {
    SourceQueueAccounting result{};
    result.session=queue_session.load(std::memory_order_acquire);
    for(auto& bucket:queue_charges) {
        if(bucket.gate.test_and_set(std::memory_order_acquire)) {
            result.snapshot_partial=true;
            continue;
        }
        result.release_sites+=bucket.release_sites;
        for(const auto& row:bucket.rows) {
            if(!row.address)continue;
            if(row.session!=result.session) {
                ++result.prior_count;
                result.prior_bytes+=row.bytes;
            } else if(row.kind==1) {
                ++result.ordinary_count;
                result.ordinary_bytes+=row.bytes;
            } else {
                ++result.delayed_count;
                result.delayed_bytes+=row.bytes;
            }
        }
        bucket.gate.clear(std::memory_order_release);
    }
    result.snapshot_partial|=result.session!=queue_session.load(std::memory_order_acquire);
    result.missed_events=queue_missed_events.load(std::memory_order_relaxed);
    return result;
}

const SourceDispatchFrame* CurrentSourceDispatch() noexcept { return current; }
std::uint64_t SourceDispatchObservationEpoch() noexcept {
    return observation_epoch.load(std::memory_order_acquire);
}
bool StartSourceDispatchObservation(std::uint64_t expected_closed_epoch) noexcept {
    if(!expected_closed_epoch || (expected_closed_epoch&1))return false;
    
    return observation_epoch.compare_exchange_strong(expected_closed_epoch,expected_closed_epoch+1,
                                                      std::memory_order_acq_rel);
}
std::uint64_t CancelSourceDispatchObservation() noexcept {
    auto epoch=observation_epoch.load(std::memory_order_acquire);
    while(epoch) {
        
        const auto next=epoch>(std::numeric_limits<std::uint64_t>::max)()-2?0:(epoch&~std::uint64_t{1})+2;
        if(observation_epoch.compare_exchange_weak(epoch,next,std::memory_order_acq_rel))return next;
    }
    return 0;
}
bool SourceDispatchFrameCurrent(const SourceDispatchFrame* frame) noexcept {
    if(!frame || frame!=current || !frame->call || !(frame->observation_epoch&1))return false;
    return observation_epoch.load(std::memory_order_acquire)==frame->observation_epoch &&
        frame->session_revision && frame->binding_revision &&
        session_revision.load(std::memory_order_acquire)==frame->session_revision &&
        binding_revision.load(std::memory_order_acquire)==frame->binding_revision;
}
std::uintptr_t SourceDispatchUnwindAddress() noexcept {
    return reinterpret_cast<std::uintptr_t>(&SourceDispatchUnwind);
}
std::uint64_t SourceDispatchUnwindFailures() noexcept {
    return unwind_failures.load(std::memory_order_relaxed);
}
bool ReadSourceBindingObservation(SourceBindingObservation* out) noexcept {
    if(!out)return false;
    *out={};
    if(binding_gate.test_and_set(std::memory_order_acquire))return false;
    const auto value=last_binding;
    const auto epoch=observation_epoch.load(std::memory_order_acquire);
    binding_gate.clear(std::memory_order_release);
    if(!value.sequence || !(epoch&1) || value.observation_epoch!=epoch ||
       !value.session_revision || value.session_revision!=session_revision.load(std::memory_order_acquire) ||
       !value.binding_revision || value.binding_revision!=binding_revision.load(std::memory_order_acquire))return false;
    *out=value;return true; 
}
std::uint64_t InvalidateSourceBindingObservation() noexcept {
    auto revision=binding_revision.load(std::memory_order_acquire);
    while(revision) {
        
        const auto next=revision==(std::numeric_limits<std::uint64_t>::max)()?0:revision+1;
        if(binding_revision.compare_exchange_weak(revision,next,std::memory_order_acq_rel))return next;
    }
    return 0;
}
std::uint64_t InvalidateSourceSessionObservation() noexcept {
    auto revision=session_revision.load(std::memory_order_acquire);
    std::uint64_t closed=0;
    while(revision) {
        const auto next=revision==(std::numeric_limits<std::uint64_t>::max)()?0:revision+1;
        if(session_revision.compare_exchange_weak(revision,next,std::memory_order_acq_rel)){closed=next;break;}
    }
    
    InvalidateSourceBindingObservation();
    return closed;
}
bool ReadSourceSessionAssignmentObservation(SourceSessionAssignmentObservation* out) noexcept {
    if(!out)return false;
    *out={};
    if(assignment_gate.test_and_set(std::memory_order_acquire))return false;
    const auto value=last_assignment;
    assignment_gate.clear(std::memory_order_release);
    const auto epoch=observation_epoch.load(std::memory_order_acquire);
    if(!value.sequence || !(epoch&1) || value.observation_epoch!=epoch ||
       !value.session_revision || value.session_revision!=session_revision.load(std::memory_order_acquire))return false;
    *out=value;return true;
}
std::uint64_t SourceSessionAssignmentWorker(std::uint64_t cell,std::uint64_t serial,
                                          std::uint64_t session,std::uint64_t native_target) {
    const auto epoch=observation_epoch.load(std::memory_order_acquire);
    
    const auto revision=InvalidateSourceSessionObservation();
    const auto input=static_cast<std::uint32_t>(serial);
    using Exchange=std::uint32_t(*)(std::uint64_t,std::uint32_t);
    std::uint32_t previous=0;bool returned=false;
    __try {
        previous=reinterpret_cast<Exchange>(native_target)(cell,input);
        returned=true;
    } __finally {
        if(!returned)CancelSourceDispatchObservation();
    }
    
    std::uint32_t actual=0;
    if(!(epoch&1) || !revision || !session || session>(std::numeric_limits<std::uint64_t>::max)()-0x328 ||
       cell!=session+0x328 || !ReadValue(cell,&actual,sizeof(actual)) || actual!=input)return previous;
    if(assignment_gate.test_and_set(std::memory_order_acquire))return previous;
    if(epoch==observation_epoch.load(std::memory_order_acquire) &&
       revision==session_revision.load(std::memory_order_acquire) &&
       assignment_sequence!=(std::numeric_limits<std::uint64_t>::max)()) {
        last_assignment={++assignment_sequence,epoch,revision,session,input,previous};
    }
    assignment_gate.clear(std::memory_order_release);
    return previous;
}
bool ReadSourcePayloadObservation(SourcePayloadObservation* out) noexcept {
    if(!out)return false;
    *out={};
    if(payload_gate.test_and_set(std::memory_order_acquire))return false;
    const auto value=last_payload;
    payload_gate.clear(std::memory_order_release);
    const auto epoch=observation_epoch.load(std::memory_order_acquire);
    if(!value.allocation_serial || !(epoch&1) || value.observation_epoch!=epoch ||
       !value.session_revision || value.session_revision!=session_revision.load(std::memory_order_acquire) ||
       !value.binding_revision || value.binding_revision!=binding_revision.load(std::memory_order_acquire))return false;
    *out=value;return true;
}
std::uint64_t SourcePayloadCopyWorker(const SourcePayloadCopyCall* call) {
    const auto captured=*call;
    const auto birth=ReservePayloadSerial();
    ObserveQueueCharge(captured.destination,{});
    const auto birth_revision=BeginPayloadBirth(captured.destination,birth);
    auto* frame=const_cast<SourceDispatchFrame*>(CurrentSourceDispatch());
    
    if(frame){frame->payload={};frame->payload_stack=0;frame->payload_committed=false;}
    const auto revision=binding_revision.load(std::memory_order_acquire);
    SourcePayloadObservation candidate{};
    if(revision && SourceDispatchFrameCurrent(frame) && revision==frame->binding_revision && captured.native_target>=payload_origin_gateway::TargetRva) {
        const auto& entry=*frame->call;
        const auto base=captured.native_target-payload_origin_gateway::TargetRva;
        
        if(base<=(std::numeric_limits<std::uint64_t>::max)()-0xdf8870 &&
           entry.callback==base+0xdf8870 && entry.callback_stack>=0xb0 &&
           captured.native_stack==entry.callback_stack-0xb0 && captured.context==entry.context &&
           static_cast<std::uint32_t>(captured.channel)==static_cast<std::uint32_t>(entry.channel) &&
           captured.input==entry.payload && captured.length<=(std::numeric_limits<std::uint32_t>::max)() &&
           captured.length==static_cast<std::uint32_t>(entry.length) && captured.destination &&
           (!captured.length || captured.input) &&
           captured.input<=(std::numeric_limits<std::uint64_t>::max)()-captured.length &&
           captured.destination<=(std::numeric_limits<std::uint64_t>::max)()-captured.length) {
            candidate={birth,frame->observation_epoch,frame->session_revision,frame->binding_revision,entry.session,entry.context,
                entry.identity,entry.callback,captured.input,captured.destination,
                static_cast<std::uint32_t>(captured.length),static_cast<std::uint32_t>(captured.channel)};
        }
    }
    using Copy=std::uint64_t(*)(std::uint64_t,std::uint64_t,std::uint64_t);
    std::uint64_t result=0;bool returned=false;
    __try {
        
        result=reinterpret_cast<Copy>(captured.native_target)(captured.destination,captured.input,captured.length);
        returned=true;
    } __finally {
        if(!returned)CancelSourceDispatchObservation();
    }
    if(!candidate.allocation_serial || !SourceDispatchFrameCurrent(frame)){
        FinishPayloadBirth(captured.destination,birth,birth_revision,nullptr);return result;
    }
    FinishPayloadBirth(captured.destination,birth,birth_revision,&candidate);
    frame->payload=candidate;frame->payload_stack=captured.native_stack;
    if(payload_gate.test_and_set(std::memory_order_acquire))return result;
    if(SourceDispatchFrameCurrent(frame) && candidate.observation_epoch==frame->observation_epoch &&
       candidate.binding_revision==binding_revision.load(std::memory_order_acquire))last_payload=candidate;
    payload_gate.clear(std::memory_order_release);
    return result;
}
std::uint64_t SourceBindingWorker(std::uint64_t vector,std::uint64_t descriptor,
                                 std::uint64_t session,std::uint64_t native_target) {
    const auto epoch=observation_epoch.load(std::memory_order_acquire);
    const auto parent_revision=session_revision.load(std::memory_order_acquire);
    const auto revision=binding_revision.load(std::memory_order_acquire);
    DescriptorFields input{};
    const bool observed=parent_revision && revision && (epoch&1) && session && session<=(std::numeric_limits<std::uint64_t>::max)()-0x2a0 &&
        vector==session+0x2a0 && ReadDescriptor(descriptor,&input);
    
    using Insert=std::uint64_t(*)(std::uint64_t,std::uint64_t);
    std::uint64_t result=0;bool returned=false;
    __try {
        result=reinterpret_cast<Insert>(native_target)(vector,descriptor);
        returned=true;
    } __finally {
        if(!returned)CancelSourceDispatchObservation();
    }
    
    if(!observed || !(result&0xff) || native_target<binding_gateway::TargetRva)return result;
    const auto expected_callback=native_target-binding_gateway::TargetRva+0xdf8870;
    if(input.type!=2 || input.key>1 || !input.context || input.callback!=expected_callback)return result;
    std::array<std::uint64_t,2> bounds{};DescriptorFields tail{};
    if(!ReadValue(vector,bounds.data(),sizeof(bounds)) || !bounds[0] || bounds[1]<bounds[0] ||
       bounds[1]-bounds[0]<0xd8 || (bounds[1]-bounds[0])%0xd8 || (bounds[1]-bounds[0])/0xd8>4096 ||
       !ReadDescriptor(bounds[1]-0xd8,&tail) || tail.key!=input.key || tail.type!=input.type ||
       tail.callback!=input.callback || tail.context!=input.context)return result;
    if(binding_gate.test_and_set(std::memory_order_acquire))return result;
    if(epoch==observation_epoch.load(std::memory_order_acquire) &&
       parent_revision==session_revision.load(std::memory_order_acquire) &&
       revision==binding_revision.load(std::memory_order_acquire) &&
       binding_sequence!=(std::numeric_limits<std::uint64_t>::max)()) {
        last_binding={++binding_sequence,epoch,parent_revision,revision,session,input.context,input.callback,input.key,input.type};
    }
    binding_gate.clear(std::memory_order_release);
    return result;
}
std::uint64_t SourceDispatchWorker(SourceDispatchCall* call) {
    SourceDispatchFrame frame{call,current,observation_epoch.load(std::memory_order_acquire),
        session_revision.load(std::memory_order_acquire),binding_revision.load(std::memory_order_acquire),{},0,false,
        queue_session.load(std::memory_order_acquire)};
    std::uint64_t result=0;bool completed=false;
    __try {
        current=&frame;
        
        using Invoke=std::uint64_t(*)(SourceDispatchCall*);
        result=reinterpret_cast<Invoke>(call->thunk)(call);
        completed=true;
    } __finally {
        if(!completed)CancelSourceDispatchObservation();
        current=frame.previous;
    }
    return result;
}
bool ReadSourceSelectionObservation(SourceSelectionObservation* out) noexcept {
    if(!out)return false;
    *out={};
    if(selection_gate.test_and_set(std::memory_order_acquire))return false;
    const auto value=last_selection;
    selection_gate.clear(std::memory_order_release);
    if(!value.sequence || !(value.observation_epoch&1) || !value.session_revision || !value.binding_revision ||
       value.observation_epoch!=observation_epoch.load(std::memory_order_acquire) ||
       value.session_revision!=session_revision.load(std::memory_order_acquire) ||
       value.binding_revision!=binding_revision.load(std::memory_order_acquire))return false;
    *out=value;return true;
}
std::uint64_t SourceDequeueWorker(SourceDequeueCall* call) {
    DequeueFrame frame{call,dequeue_current,observation_epoch.load(std::memory_order_acquire),
        session_revision.load(std::memory_order_acquire),binding_revision.load(std::memory_order_acquire),0,true,{}};
    std::uint64_t result=0;bool completed=false;
    __try {
        
        dequeue_current=&frame;
        using Invoke=std::uint64_t(*)(SourceDequeueCall*);
        result=reinterpret_cast<Invoke>(call->thunk)(call);
        completed=true;
        
        if(DequeueCurrent(&frame) && frame.usable && frame.selections==1 &&
           static_cast<std::uint32_t>(result)==frame.selected.length &&
           !selection_gate.test_and_set(std::memory_order_acquire)) {
            if(DequeueCurrent(&frame) && selection_sequence!=(std::numeric_limits<std::uint64_t>::max)()) {
                frame.selected.sequence=++selection_sequence;last_selection=frame.selected;
            }
            selection_gate.clear(std::memory_order_release);
        }
    } __finally {
        if(!completed)CancelSourceDispatchObservation();
        dequeue_current=frame.previous;
    }
    return result;
}
std::uint64_t SourceSelectionWorker(const SourceSelectionCall* call) {
    const auto captured=*call;
    auto* frame=dequeue_current;
    SourceSelectionObservation candidate{};bool matched=false;
    if(frame) {
        if(frame->selections!=(std::numeric_limits<std::uint32_t>::max)())++frame->selections;
        else frame->usable=false;
        const auto& outer=*frame->call;
        const auto type=static_cast<std::uint32_t>(outer.type);
        const auto capacity=static_cast<std::uint32_t>(outer.capacity);
        
        if(DequeueCurrent(frame) && outer.callee_stack>=0x50 &&
           captured.native_stack==outer.callee_stack-0x50 && type<=0x4d && outer.connection &&
           outer.target>=source_dequeue_gateway::TargetRva &&
           captured.target==outer.target-source_dequeue_gateway::TargetRva+source_selection_gateway::TargetRva &&
           captured.output==outer.output && static_cast<std::uint32_t>(captured.capacity)==capacity &&
           captured.length<=(std::numeric_limits<std::int32_t>::max)() &&
           capacity<=static_cast<std::uint32_t>((std::numeric_limits<std::int32_t>::max)()) && captured.length<=capacity &&
           captured.message && captured.node && captured.queue &&
           (!captured.length || (captured.input && captured.output)) &&
           captured.input<=(std::numeric_limits<std::uint64_t>::max)()-captured.length &&
           captured.output<=(std::numeric_limits<std::uint64_t>::max)()-captured.length) {
            candidate={0,frame->epoch,frame->session_revision,frame->binding_revision,
                outer.connection,outer.manager,outer.identity,captured.message,captured.node,captured.queue,
                captured.input,captured.output,type,static_cast<std::uint32_t>(captured.length),capacity};
            matched=true;
        } else frame->usable=false;
    }
    using Copy=std::uint64_t(*)(std::uint64_t,std::uint64_t,std::uint64_t);
    std::uint64_t result=0;bool returned=false;
    __try {
        result=reinterpret_cast<Copy>(captured.target)(captured.output,captured.input,captured.length);
        returned=true;
    } __finally {
        if(!returned)CancelSourceDispatchObservation();
    }
    
    if(matched && DequeueCurrent(frame) && frame->usable && frame->selections==1)frame->selected=candidate;
    return result;
}

bool ReadSourceQueueObservation(SourceQueueObservation* out) noexcept {
    if(!out)return false;
    *out={};
    if(queue_gate.test_and_set(std::memory_order_acquire))return false;
    const auto value=last_queue;queue_gate.clear(std::memory_order_release);
    const auto& token=value.payload;
    if(!value.sequence || !token.allocation_serial || !(token.observation_epoch&1) ||
       !token.session_revision || !token.binding_revision ||
       token.observation_epoch!=observation_epoch.load(std::memory_order_acquire) ||
       token.session_revision!=session_revision.load(std::memory_order_acquire) ||
       token.binding_revision!=binding_revision.load(std::memory_order_acquire))return false;
    *out=value;return true;
}
void SourceQueueCommitWorker(std::uint64_t vector,std::uint64_t kind,std::uint64_t native_stack) noexcept {
    const auto link_revision=record_link_revision.load(std::memory_order_acquire);
    
    
    ForgetRecordVector(vector);
    
    if(move_current){ObserveMoveCommit(vector,kind,native_stack);return;}
    auto* frame=const_cast<SourceDispatchFrame*>(CurrentSourceDispatch());
    if(!SourceDispatchFrameCurrent(frame) || frame->payload_committed || (kind!=1 && kind!=2))return;
    const auto token=frame->payload;const auto& entry=*frame->call;
    const std::uint64_t delta=kind==1?0x130:0x240,offset=kind==1?0x2b0:0x308,stride=kind==1?0x58:0x68;
    if(!token.allocation_serial || token.observation_epoch!=frame->observation_epoch ||
       token.session_revision!=frame->session_revision || token.binding_revision!=frame->binding_revision ||
       entry.callback_stack<delta || native_stack!=entry.callback_stack-delta ||
       entry.callback_stack<0xb0 || frame->payload_stack!=entry.callback_stack-0xb0 ||
       entry.context>(std::numeric_limits<std::uint64_t>::max)()-offset || vector!=entry.context+offset ||
       token.context_tag!=entry.context || token.session_tag!=entry.session || token.identity_tag!=entry.identity)return;
    std::array<std::uint64_t,3> bounds{};
    if(!ReadValue(vector,bounds.data(),sizeof(bounds)) || !bounds[0] || bounds[1]<bounds[0] || bounds[2]<bounds[1] ||
       bounds[1]-bounds[0]<stride || (bounds[1]-bounds[0])%stride || (bounds[2]-bounds[0])%stride ||
       (bounds[1]-bounds[0])/stride>4096)return;
    const auto record=bounds[1]-stride;
    std::array<unsigned char,0x58> bytes{};
    if(!ReadValue(record,bytes.data(),bytes.size()))return;
    std::uint32_t channel=0,length=0;std::uint64_t payload=0;
    std::memcpy(&channel,bytes.data()+0x40,4);std::memcpy(&payload,bytes.data()+0x48,8);std::memcpy(&length,bytes.data()+0x50,4);
    
    if(channel!=token.channel || payload!=token.destination || length!=token.length || !SourceDispatchFrameCurrent(frame))return;
    frame->payload_committed=true;
    ObserveQueueCharge(payload,{payload,token.allocation_serial,frame->queue_session,length,
        static_cast<std::uint32_t>(kind)});
    QueueRecordFields fields{};
    
    if((kind==1 || bounds[1]-bounds[0]==stride) && ReadQueueRecord(record,fields))
        StoreRecordLink(vector,record,static_cast<std::uint32_t>(kind),fields,token,link_revision);
    if(queue_gate.test_and_set(std::memory_order_acquire))return;
    if(SourceDispatchFrameCurrent(frame) && queue_sequence!=(std::numeric_limits<std::uint64_t>::max)())
        last_queue={++queue_sequence,token,vector,record,static_cast<std::uint32_t>(kind)};
    queue_gate.clear(std::memory_order_release);
}


bool ReadSourceActivePayload(std::uint64_t payload,std::uint64_t context,std::uint32_t channel,
                             std::uint32_t length,SourcePayloadObservation* out) noexcept {
    if(!out)return false;
    *out={};
    if(!payload || active_payload_gate.test_and_set(std::memory_order_acquire))return false;
    SourcePayloadObservation value{};std::uint64_t revision=0;
    for(const auto& row:active_payloads)if(row.address==payload && row.value.allocation_serial && ActiveStampCurrent(row) &&
       row.value.context_tag==context && row.value.channel==channel && row.value.length==length) {
        value=row.value;revision=row.revision;break;
    }
    
    const bool valid=value.allocation_serial && revision==active_payload_revision.load(std::memory_order_acquire) &&
        value.observation_epoch==observation_epoch.load(std::memory_order_acquire) &&
        value.session_revision==session_revision.load(std::memory_order_acquire) &&
        value.binding_revision==binding_revision.load(std::memory_order_acquire);
    if(valid)*out=value;
    active_payload_gate.clear(std::memory_order_release);return valid;
}
bool SourcePayloadActive(const SourcePayloadObservation& value) noexcept {
    SourcePayloadObservation actual{};
    return value.allocation_serial && ReadSourceActivePayload(value.destination,value.context_tag,value.channel,value.length,&actual) &&
        actual.allocation_serial==value.allocation_serial && actual.observation_epoch==value.observation_epoch &&
        actual.session_revision==value.session_revision && actual.binding_revision==value.binding_revision &&
        actual.session_tag==value.session_tag && actual.identity_tag==value.identity_tag &&
        actual.callback_tag==value.callback_tag && actual.input==value.input;
}
void SourcePayloadReleaseWorker(std::uint64_t payload) noexcept {
    if(!payload)return;
    
    ObserveQueueCharge(payload,{},true);
    
    InvalidateRecordLinks();
    
    
    if(active_payload_gate.test_and_set(std::memory_order_acquire)){InvalidateActivePayloads();return;}
    for(auto& row:active_payloads)if(row.address==payload)row={};
    active_payload_gate.clear(std::memory_order_release);
}

std::uint64_t SourceQueueMoveWorker(SourceQueueMoveCall* call) {
    if(call->kind==4)return SourceBatchWorker(call);
    if(call->kind==5)return SourceLookupWorker(call);
    if(call->kind==6)return SourceFragmentInputWorker(call);
    QueueMoveFrame frame{call,move_current,observation_epoch.load(std::memory_order_acquire),
        session_revision.load(std::memory_order_acquire),binding_revision.load(std::memory_order_acquire)};
    const auto entry=*call;
    if(entry.kind==3 && batch_current){batch_current->usable=false;batch_current->pending={};batch_current->pending_stack=0;}
    frame.record_revision=record_link_revision.load(std::memory_order_acquire);
    const bool context_valid=entry.context && entry.context<=(std::numeric_limits<std::uint64_t>::max)()-0x320;
    std::array<std::uint64_t,3> source{},destination{};
    std::uint64_t begin=0;
    if(context_valid && (entry.kind==1 || entry.kind==2) && entry.vector==entry.context+0x2b0) {
        bool valid=entry.source!=0;
        if(entry.kind==1)valid=valid && ReadQueueBounds(entry.context+0x308,0x68,source) &&
            source[1]-source[0]>=0x68 && entry.source==source[0];
        if(valid){begin=entry.source;frame.count=1;frame.usable=true;}
    } else if(context_valid && entry.kind==3 && ReadQueueBounds(entry.context+0x2b0,0x58,source) &&
              source[0]==entry.range_begin && source[1]==entry.range_end &&
              ReadQueueBounds(entry.vector,0x58,destination) && destination[0]==destination[1] && entry.source==destination[0]) {
        const auto count=(source[1]-source[0])/0x58;
        if(count<=QueueMoveCaptureCapacity){begin=source[0];frame.count=static_cast<std::uint32_t>(count);frame.usable=true;}
    }
    if(frame.usable)for(std::uint32_t i=0;i<frame.count;++i) {
        if(!ReadQueueRecord(begin+std::uint64_t{i}*0x58,frame.records[i])){frame.usable=false;break;}
        const auto& record=frame.records[i];auto& token=frame.tokens[i];
        
        if(entry.kind==2)TakeBatchRetry(entry,record,token);
        const auto source_vector=entry.context+(entry.kind==1?0x308:0x2b0);
        const auto source_kind=entry.kind==1?2u:1u;
        if(entry.kind!=2 && ReadRecordLink(entry.context,source_vector,begin+std::uint64_t{i}*0x58,
                source_kind,record,frame.record_revision,token) &&
           (token.observation_epoch!=frame.epoch || token.session_revision!=frame.session || token.binding_revision!=frame.binding))token={};
    }
    CaptureOrdinaryPrefix(frame);
    
    if(context_valid && entry.kind==1)ForgetRecordVector(entry.context+0x308);
    if(context_valid && entry.kind==3)ForgetRecordVector(entry.context+0x2b0);
    if(entry.kind==3)ForgetRecordVector(entry.vector);
    std::uint64_t result=0;bool returned=false;
    __try {
        
        move_current=&frame;
        using Invoke=std::uint64_t(*)(SourceQueueMoveCall*);
        result=reinterpret_cast<Invoke>(entry.thunk)(call);returned=true;
        if(frame.usable && MoveFrameCurrent(&frame)) {
            if(entry.kind==3) {
                
                if(!ReadQueueBounds(entry.vector,0x58,destination) ||
                   (destination[1]-destination[0])/0x58!=frame.count)frame.usable=false;
                else frame.destination=destination[0];
            } else if(frame.commits!=1 || !frame.destination)frame.usable=false;
            for(std::uint32_t i=0;frame.usable && i<frame.count;++i) {
                QueueRecordFields actual{};
                if(!ReadQueueRecord(frame.destination+std::uint64_t{i}*0x58,actual) || !SameQueueRecord(actual,frame.records[i])) {
                    frame.usable=false;break;
                }
                if(frame.tokens[i].allocation_serial &&
                   (frame.record_revision!=record_link_revision.load(std::memory_order_acquire) || !SourcePayloadActive(frame.tokens[i])))frame.tokens[i]={};
            }
            if(frame.usable && MoveFrameCurrent(&frame) && entry.kind==3)CaptureLocalBatch(frame);
            if(frame.usable && MoveFrameCurrent(&frame) && entry.kind!=3)RestoreOrdinaryPrefix(frame);
            
            if(frame.usable && MoveFrameCurrent(&frame) && entry.kind!=3 && frame.count==1)
                StoreRecordLink(entry.vector,frame.destination,1,frame.records[0],frame.tokens[0],frame.record_revision);
            if(frame.usable && MoveFrameCurrent(&frame) && !move_gate.test_and_set(std::memory_order_acquire)) {
                if(MoveFrameCurrent(&frame) && move_sequence!=(std::numeric_limits<std::uint64_t>::max)()) {
                    SourceQueueMoveObservation value{};value.sequence=++move_sequence;value.epoch=frame.epoch;
                    value.session_revision=frame.session;value.binding_revision=frame.binding;value.context=entry.context;
                    value.kind=entry.kind;value.record_revision=frame.record_revision;value.source_begin=begin;value.destination_vector=entry.vector;
                    value.destination_begin=frame.destination;value.count=frame.count;value.candidates=frame.tokens;
                    for(std::uint32_t i=0;i<value.count;++i)if(value.candidates[i].allocation_serial)++value.active_matches;
                    last_move=value;
                }
                move_gate.clear(std::memory_order_release);
            }
        }
    } __finally {
        if(!returned)CancelSourceDispatchObservation();
        move_current=frame.previous;
    }
    return result;
}
bool ReadSourceQueueMoveObservation(SourceQueueMoveObservation* out) noexcept {
    if(!out)return false;
    *out={};
    if(move_gate.test_and_set(std::memory_order_acquire))return false;
    const auto value=last_move;move_gate.clear(std::memory_order_release);
    if(!value.sequence || !(value.epoch&1) || !value.session_revision || !value.binding_revision ||
       value.count>QueueMoveCaptureCapacity || value.epoch!=observation_epoch.load(std::memory_order_acquire) ||
       value.session_revision!=session_revision.load(std::memory_order_acquire) ||
       value.binding_revision!=binding_revision.load(std::memory_order_acquire))return false;
    *out=value;out->active_matches=0;
    for(std::uint32_t i=0;i<out->count;++i) {
        if(value.record_revision && value.record_revision==record_link_revision.load(std::memory_order_acquire) &&
           out->candidates[i].allocation_serial && SourcePayloadActive(out->candidates[i]))++out->active_matches;
        else out->candidates[i]={};
    }
    return true; 
}

}
