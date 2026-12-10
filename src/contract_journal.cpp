#include "rf/contract_journal.hpp"
#include "rf/defense_kernel.h"
#include "rf/contract_event_validation.hpp"
#include "rf/receive_events.h"
#include <cstddef>
#include <cstdint>
#include <limits>

static_assert(sizeof(BsMessageContract)==64,"Contract catalog ABI");
static_assert(sizeof(BsContractDecision)==48,"Contract decision ABI");
static_assert(sizeof(BsContractEvent)==64,"Contract event ABI");
static_assert(sizeof(BsContractReadReport)==64,"Contract read ABI");
static_assert(offsetof(BsContractEvent,message)==16 && offsetof(BsContractEvent,contract_revision)==56,"Contract event offsets");
static_assert(std::atomic<u64>::is_always_lock_free,"Diagnostic counter must not wait");

namespace rf {
namespace {
constexpr u64 Maximum=(std::numeric_limits<u64>::max)();
struct LastErrorGuard {
    DWORD value=GetLastError();
    ~LastErrorGuard() noexcept {SetLastError(value);}
};
struct Unlock {
    SRWLOCK* lock;
    ~Unlock() noexcept {ReleaseSRWLockExclusive(lock);}
};

void Increment(u64& value) noexcept {if(value!=Maximum)++value;}
void Increment(std::atomic<u64>& value) noexcept {
    auto previous=value.load(std::memory_order_relaxed);
    for(unsigned attempt=0;attempt<8;++attempt) {
        if(previous==Maximum || value.compare_exchange_weak(previous,previous+1,
            std::memory_order_relaxed,std::memory_order_relaxed))return;
    }
    
    
    value.store(Maximum,std::memory_order_relaxed);
}
bool Valid(const BsContractEvent& event) noexcept {
    return ValidateContractEventV1(event)==ContractEventIssue::None;
}
bool Overlap(const void* first,std::size_t bytes,const void* second,std::size_t other_bytes) noexcept {
    if(!bytes || !other_bytes)return false;
    const auto a=reinterpret_cast<std::uintptr_t>(first),b=reinterpret_cast<std::uintptr_t>(second);
    return a<=b?b-a<bytes:a-b<other_bytes;
}

ContractJournal shared_journal;
}

bool ContractJournal::Publish(const BsContractEvent& input) noexcept {
    LastErrorGuard error;
    if(!Valid(input))return false;
    if(TryAcquireSRWLockExclusive(&lock_)==FALSE) {Increment(lost_busy_);return false;}
    Unlock unlock{&lock_};
    if(count_==BS_CONTRACT_EVENT_CAPACITY || published_==Maximum) {Increment(lost_full_);return false;}
    auto event=input;event.sequence=++published_;
    events_[(head_+count_)%BS_CONTRACT_EVENT_CAPACITY]=event;++count_;
    return true;
}

bool ContractJournal::PublishSampled(const BsContractEvent& input) noexcept {
    LastErrorGuard error;
    if(!Valid(input))return false;
    const bool priority=input.decision==BS_DROP || input.decision==BS_MODIFY ||
        input.decision==BS_ERROR || (input.flags&BS_CONTRACT_PEER_FLAG_CHANGED)!=0;
    Increment(sample_observed_);if(priority)Increment(sample_priority_seen_);
    if(TryAcquireSRWLockExclusive(&lock_)==FALSE) {
        Increment(lost_busy_);Increment(sample_busy_);return false;
    }
    Unlock unlock{&lock_};
    if(!priority) {
        const u64 now=input.timestamp_ms;
        if(now>=sample_window_ && now-sample_window_>=SampleWindowMs) {
            sample_window_=now;ordinary_events_=0;
        }
        const u32 family=input.message==0x31?0u:input.message==0x3f?1u:input.message==0x40?2u:3u;
        const u32 key=family*BS_CONTRACT_REASON_COUNT+input.reason;
        if(ordinary_events_>=OrdinaryPerWindow || count_>=OrdinaryLimit ||
           (sample_seen_[key] && (now<sample_last_[key] || now-sample_last_[key]<SampleWindowMs))) {
            Increment(sample_omitted_);return false;
        }
        sample_seen_[key]=true;sample_last_[key]=now;++ordinary_events_;
    }
    if(count_==BS_CONTRACT_EVENT_CAPACITY || published_==Maximum) {
        Increment(lost_full_);Increment(sample_journal_failed_);return false;
    }
    auto event=input;event.sequence=++published_;
    events_[(head_+count_)%BS_CONTRACT_EVENT_CAPACITY]=event;++count_;
    Increment(priority?sample_priority_:sample_normal_);
    return true;
}

bool ContractJournal::Read(BsContractEvent* events,u32 capacity,BsContractReadReport& report) noexcept {
    LastErrorGuard error;
    if(report.size!=sizeof(report) || report.version!=1 || capacity>BS_CONTRACT_EVENT_CAPACITY ||
        (capacity && !events) || Overlap(events,static_cast<std::size_t>(capacity)*sizeof(*events),&report,sizeof(report)))return false;
    if(TryAcquireSRWLockExclusive(&lock_)==FALSE)return false;
    Unlock unlock{&lock_};
    const auto take=count_<capacity?count_:capacity;
    for(u32 i=0;i<take;++i)events[i]=events_[(head_+i)%BS_CONTRACT_EVENT_CAPACITY];
    head_=(head_+take)%BS_CONTRACT_EVENT_CAPACITY;count_-=take;
    
    consumed_+=take;
    BsContractReadReport result{};result.size=sizeof(result);result.version=1;
    result.status=BS_RECEIVE_READ_OK;result.count=take;
    result.published=published_;result.consumed=consumed_;
    result.lost_full=lost_full_;result.lost_busy=lost_busy_.load(std::memory_order_relaxed);
    result.pending=count_;result.capacity=BS_CONTRACT_EVENT_CAPACITY;
    result.next_sequence=published_==Maximum?0:published_+1;
    report=result;return true;
}
ContractJournal& SharedContractJournal() noexcept {return shared_journal;}
BsDiagnosticSamplingValues ContractJournal::Sampling() const noexcept {
    return {sample_observed_.load(std::memory_order_relaxed),sample_omitted_.load(std::memory_order_relaxed),
        sample_normal_.load(std::memory_order_relaxed),sample_priority_.load(std::memory_order_relaxed),
        sample_priority_seen_.load(std::memory_order_relaxed),sample_busy_.load(std::memory_order_relaxed),
        sample_journal_failed_.load(std::memory_order_relaxed),0};
}
BsDiagnosticSamplingValues ReadContractSampling() noexcept {return shared_journal.Sampling();}

void PublishContractDecision(u32 message,u32 bytes,const BsContractDecision& decision) noexcept {
    LastErrorGuard error;
    if(decision.size!=sizeof(decision) || decision.version!=1 || decision.reserved)return;
    BsContractEvent event{};event.timestamp_ms=GetTickCount64();
    event.message=message;event.input_bytes=bytes;event.decision=decision.decision;event.reason=decision.reason;
    event.checks=decision.checks;event.passed=decision.passed;event.missing_facts=decision.missing_facts;
    event.flags=decision.flags;event.available_facts=decision.available_facts;
    event.format_status=decision.format_status;event.contract_revision=decision.contract_revision;
    (void)SharedContractJournal().PublishSampled(event);
}
}
