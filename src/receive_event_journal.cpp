
#include "rf/receive_event_journal.h"
#include <limits>

static_assert(sizeof(BsReceiveEvent) == 64 && sizeof(BsReceiveReadReport) == 64,
    "Receive event ABI 1 must remain stable");
static_assert(std::atomic<u64>::is_always_lock_free, "Producers must never wait for diagnostic losses");

namespace rf {
namespace {
ReceiveEventJournal shared_journal;
ReceiveDiagnosticSampler shared_sampler;
struct LastErrorGuard {
    DWORD value=GetLastError();
    ~LastErrorGuard() noexcept {SetLastError(value);}
};
}
bool ReceiveEventJournal::Publish(const BsReceiveEvent& input) noexcept {
    
    if (!TryAcquireSRWLockExclusive(&lock_)) {
        lost_busy_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    bool accepted = false;
    if (count_ == Capacity || published_ == std::numeric_limits<u64>::max()) ++lost_full_;
    else {
        auto& event = events_[(head_ + count_) % Capacity];
        event = input; event.sequence = ++published_;
        ++count_; accepted = true;
    }
    ReleaseSRWLockExclusive(&lock_);
    return accepted;
}

ReceiveEventJournal::DiagnosticAdmission ReceiveEventJournal::PublishDiagnostic(
    const BsReceiveEvent& input,bool priority) noexcept {
    if(!TryAcquireSRWLockExclusive(&lock_)) {
        lost_busy_.fetch_add(1,std::memory_order_relaxed);
        return DiagnosticAdmission::Lost;
    }
    DiagnosticAdmission result=DiagnosticAdmission::Lost;
    
    if(!priority && count_>=Capacity/2)result=DiagnosticAdmission::Omitted;
    else if(count_==Capacity || published_==(std::numeric_limits<u64>::max)())++lost_full_;
    else {
        auto& event=events_[(head_+count_)%Capacity];event=input;
        event.sequence=++published_;++count_;result=DiagnosticAdmission::Published;
    }
    ReleaseSRWLockExclusive(&lock_);return result;
}

ReceiveDiagnosticSampler::Selection ReceiveDiagnosticSampler::Select(const BsReceiveEvent& event) noexcept {
    const u32 message=event.message<Messages-1?event.message:Messages-1;
    const u32 channel=event.channel<Channels-1?event.channel:Channels-1;
    const auto index=(((event.stage-1)*Messages+message)*Decisions+event.decision)*Channels+channel;
    const u64 key_window=event.timestamp_ms/KeyWindowMilliseconds+1;
    auto previous=key_windows_[index].load(std::memory_order_relaxed);
    
    if(previous>=key_window)return Selection::Omitted;
    if(!key_windows_[index].compare_exchange_strong(previous,key_window,
        std::memory_order_relaxed,std::memory_order_relaxed))
        return previous>=key_window?Selection::Omitted:Selection::Busy;
    const u64 window=event.timestamp_ms/WindowMilliseconds+1;
    
    
    if(window>((std::numeric_limits<u64>::max)()>>8))return Selection::Omitted;
    auto budget=window_budget_.load(std::memory_order_relaxed);
    for(unsigned attempt=0;attempt<8;++attempt) {
        
        
        if((budget>>8)>window)return Selection::Omitted;
        const u64 used=(budget>>8)==window?(budget&255u):0;
        if(used>=SamplesPerWindow)return Selection::Omitted;
        const u64 next=(window<<8)|(used+1);
        if(window_budget_.compare_exchange_weak(budget,next,
            std::memory_order_relaxed,std::memory_order_relaxed))return Selection::Selected;
    }
    return Selection::Busy;
}
bool ReceiveDiagnosticSampler::Publish(ReceiveEventJournal& journal,const BsReceiveEvent& event) noexcept {
    LastErrorGuard error;
    counts_[0].fetch_add(1,std::memory_order_relaxed);
    const bool priority=event.decision==BS_DROP || event.decision==BS_MODIFY || event.decision==BS_ERROR ||
        event.decision>=Decisions || !event.stage || event.stage>Stages;
    if(priority)counts_[4].fetch_add(1,std::memory_order_relaxed);
    
    
    if(!priority) {
        if(event.decision==BS_RECEIVE_NO_DELIVERY && !event.input_bytes &&
            !event.output_bytes && !event.return_value) {
            counts_[1].fetch_add(1,std::memory_order_relaxed);return false;
        }
        const auto choice=Select(event);
        if(choice!=Selection::Selected) {
            counts_[choice==Selection::Omitted?1:5].fetch_add(1,std::memory_order_relaxed);return false;
        }
    }
    const auto result=journal.PublishDiagnostic(event,priority);
    if(result==ReceiveEventJournal::DiagnosticAdmission::Published) {
        counts_[priority?3:2].fetch_add(1,std::memory_order_relaxed);return true;
    }
    counts_[result==ReceiveEventJournal::DiagnosticAdmission::Omitted?1:6].fetch_add(1,std::memory_order_relaxed);
    return false;
}
BsDiagnosticSamplingValues ReceiveDiagnosticSampler::Snapshot() const noexcept {
    return {counts_[0].load(std::memory_order_relaxed),counts_[1].load(std::memory_order_relaxed),
        counts_[2].load(std::memory_order_relaxed),counts_[3].load(std::memory_order_relaxed),
        counts_[4].load(std::memory_order_relaxed),counts_[5].load(std::memory_order_relaxed),
        counts_[6].load(std::memory_order_relaxed),0};
}
BsDiagnosticSamplingValues ReadReceiveSampling() noexcept {return shared_sampler.Snapshot();}
bool ReceiveEventJournal::Read(BsReceiveEvent* output, u32 capacity, BsReceiveReadReport& report) noexcept {
    if (capacity > Capacity || (capacity && !output)) return false;
    
    if (!TryAcquireSRWLockExclusive(&lock_)) return false;
    const u32 count = capacity < count_ ? capacity : count_;
    for (u32 i = 0; i < count; ++i) output[i] = events_[(head_ + i) % Capacity];
    head_ = (head_ + count) % Capacity; count_ -= count; consumed_ += count;
    report.status = BS_RECEIVE_READ_OK; report.count = count;
    report.published = published_; report.consumed = consumed_;
    report.lost_full = lost_full_; report.lost_busy = lost_busy_.load(std::memory_order_relaxed);
    report.pending = count_; report.capacity = Capacity;
    report.next_sequence = published_ == std::numeric_limits<u64>::max() ? 0 : published_ + 1;
    ReleaseSRWLockExclusive(&lock_);
    return true;
}
ReceiveEventJournal& SharedReceiveEvents() noexcept { return shared_journal; }
void PublishReceiveEvent(u32 stage, u32 decision, u32 message, u32 channel,
    u32 capacity, u32 input, u32 output, u32 flags, u32 returned, u64 epoch) noexcept {
    const DWORD error = GetLastError();
    BsReceiveEvent event{};
    event.timestamp_ms = GetTickCount64(); event.session_epoch = epoch;
    event.stage = stage; event.decision = decision; event.message = message; event.channel = channel;
    event.buffer_capacity = capacity; event.input_bytes = input; event.output_bytes = output;
    event.flags = flags; event.thread_id = GetCurrentThreadId(); event.return_value = returned;
    shared_sampler.Publish(shared_journal,event);
    SetLastError(error);
}
const wchar_t* ReceiveEventStageName(u32 stage) noexcept {
    switch (stage) {
    case BS_RECEIVE_INSPECT: return L"inspect";
    case BS_RECEIVE_EXTENSIONS: return L"extensions";
    case BS_RECEIVE_NATIVE_CONSUME: return L"native-consume";
    case BS_RECEIVE_NATIVE_INGRESS: return L"native-ingress";
    case BS_RECEIVE_NATIVE_RAW: return L"native-raw";
    default: return L"unknown-stage";
    }
}
const wchar_t* ReceiveEventDecisionName(u32 decision) noexcept {
    switch (decision) {
    case BS_ALLOW: return L"allow";
    case BS_DROP: return L"drop";
    case BS_MODIFY: return L"modify";
    case BS_UNCOVERED: return L"uncovered";
    case BS_ERROR: return L"error";
    case BS_RECEIVE_CONTINUE: return L"continue";
    case BS_RECEIVE_NO_DELIVERY: return L"no-delivery";
    default: return L"unknown-decision";
    }
}
}

#include "rf/native_trace.h"
namespace rf {
namespace {
SRWLOCK trace_lock=SRWLOCK_INIT;
std::array<BsNativeTrace,1024> trace_events{};
u32 trace_head=0,trace_count=0;
u64 trace_sequence=0;
std::atomic<u64> trace_calls{0},trace_mutations{0},trace_losses{0},trace_empty{0};
std::atomic<u64> active_receives{0},active_lifecycle{0};
std::atomic<u64> lifecycle_entries{0},receive_entry_overlaps{0},lifecycle_entry_overlaps{0};
}


void NativeTraceActivityEnter(u32 kind) noexcept {
    if(kind==1){
        active_receives.fetch_add(1);
        if(active_lifecycle.load())receive_entry_overlaps.fetch_add(1,std::memory_order_relaxed);
    }else if(kind>=2 && kind<=4){
        active_lifecycle.fetch_add(1);
        lifecycle_entries.fetch_add(1,std::memory_order_relaxed);
        if(active_receives.load())lifecycle_entry_overlaps.fetch_add(1,std::memory_order_relaxed);
    }
}
void NativeTraceActivityLeave(u32 kind) noexcept {
    if(kind==1)active_receives.fetch_sub(1);
    else if(kind>=2 && kind<=4)active_lifecycle.fetch_sub(1);
}
u64 PublishNativeTrace(u32 kind,u32 phase,u64 call,void* manager,void* identity,
    u64 route,u32 message,u32 capacity,u32 result,u32 original) noexcept {
    const DWORD error=GetLastError();
    if(phase==1)call=trace_calls.fetch_add(1,std::memory_order_relaxed)+1;
    
    
    if(kind==1 && phase==1){SetLastError(error);return call;}
    if(kind==1 && phase==2 && result==0 && original==0){
        trace_empty.fetch_add(1,std::memory_order_relaxed);SetLastError(error);return call;
    }
    if(phase==1 && kind>=2 && kind<=4)trace_mutations.fetch_add(1,std::memory_order_relaxed);
    BsNativeTrace event{};
    event.timestamp_ms=GetTickCount64();event.call_id=call;
    event.manager=reinterpret_cast<u64>(manager);event.identity=reinterpret_cast<u64>(identity);
    event.route=route;event.mutation=trace_mutations.load(std::memory_order_relaxed);
    event.thread_id=GetCurrentThreadId();event.kind=kind;event.phase=phase;
    event.message=message;event.capacity=capacity;event.result=result;event.original_bytes=original;
    if(TryAcquireSRWLockExclusive(&trace_lock)) {
        if(trace_count==trace_events.size() || (kind==1 && trace_count>=896))trace_losses.fetch_add(1,std::memory_order_relaxed);
        else {event.sequence=++trace_sequence;trace_events[(trace_head+trace_count)%trace_events.size()]=event;++trace_count;}
        ReleaseSRWLockExclusive(&trace_lock);
    } else trace_losses.fetch_add(1,std::memory_order_relaxed);
    SetLastError(error);return call;
}
bool ReadNativeTrace(BsNativeTrace* output,u32 capacity,BsNativeTraceReport& report) noexcept {
    if(capacity>trace_events.size() || (capacity && !output))return false;
    if(!TryAcquireSRWLockExclusive(&trace_lock))return false;
    const u32 count=capacity<trace_count?capacity:trace_count;
    for(u32 i=0;i<count;++i)output[i]=trace_events[(trace_head+i)%trace_events.size()];
    trace_head=(trace_head+count)%static_cast<u32>(trace_events.size());trace_count-=count;
    u32 delivered=count;
    if(delivered<capacity){
        const u64 life=lifecycle_entries.exchange(0,std::memory_order_relaxed);
        const u64 receive_overlap=receive_entry_overlaps.exchange(0,std::memory_order_relaxed);
        const u64 life_overlap=lifecycle_entry_overlaps.exchange(0,std::memory_order_relaxed);
        if(life || receive_overlap || life_overlap){
            auto& activity=output[delivered++];activity={};activity.kind=6;activity.phase=4;
            activity.timestamp_ms=GetTickCount64();activity.call_id=life;
            activity.manager=receive_overlap;activity.identity=life_overlap;
        }
    }
    if(delivered<capacity){
        const u64 empty=trace_empty.exchange(0,std::memory_order_relaxed);
        if(empty){auto& summary=output[delivered++];summary={};
            summary.timestamp_ms=GetTickCount64();summary.kind=5;summary.phase=4;summary.call_id=empty;}
    }
    report.count=delivered;report.pending=trace_count;report.lost=trace_losses.load(std::memory_order_relaxed);
    report.status=BS_RECEIVE_READ_OK;ReleaseSRWLockExclusive(&trace_lock);return true;
}
}
