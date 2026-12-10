#include "rf/stream_diagnostics.hpp"
#include "rf/receive_events.h"
#include <limits>

static_assert(sizeof(BsStreamEvent) == 64, "Stream event ABI");
static_assert(sizeof(BsGameStreamReport) == 216, "Stream report ABI");
static_assert(sizeof(BsStreamReadReport) == 64, "Stream read ABI");
static_assert(std::atomic<u64>::is_always_lock_free, "End must not wait");

namespace rf {
namespace {
constexpr u64 Maximum = (std::numeric_limits<u64>::max)();
struct LastErrorGuard {
    DWORD value = GetLastError();
    ~LastErrorGuard() noexcept { SetLastError(value); }
};
struct ExclusiveGuard {
    SRWLOCK* lock;
    ~ExclusiveGuard() noexcept { ReleaseSRWLockExclusive(lock); }
};
void Add(u64& value, u64 amount = 1) noexcept {
    value = amount > Maximum - value ? Maximum : value + amount;
}
void Add(std::atomic<u64>& value) noexcept {
    u64 old = value.load(std::memory_order_relaxed);
    for (unsigned attempt = 0; attempt != 8; ++attempt) {
        if (old == Maximum || value.compare_exchange_weak(old, old + 1,
            std::memory_order_relaxed, std::memory_order_relaxed)) return;
    }
    
    
    value.store(Maximum, std::memory_order_relaxed);
}
bool ValidEntry(const BsStreamEvent& event) noexcept {
    constexpr u32 allowed = BS_STREAM_ORIGIN_CAPTURED | BS_STREAM_LENGTH_HIGH_BITS;
    return event.phase == BS_STREAM_ENTER && event.origin_reason < BS_STREAM_REASON_COUNT &&
        event.reserved == 0 && event.native_boolean == 0 && (event.flags & ~allowed) == 0 &&
        ((event.flags & BS_STREAM_ORIGIN_CAPTURED) != 0) ==
            (event.origin_reason == BS_STREAM_ORIGIN_AVAILABLE);
}
bool Overlaps(const void* first, size_t first_bytes, const void* second,
    size_t second_bytes) noexcept {
    const auto a = reinterpret_cast<uintptr_t>(first);
    const auto b = reinterpret_cast<uintptr_t>(second);
    
    return a <= b ? b - a < first_bytes : a - b < second_bytes;
}

StreamDiagnostics shared_diagnostics{true};
}

void StreamDiagnostics::Publish(BsStreamEvent event) noexcept {
    
    if (count_ == BS_STREAM_EVENT_CAPACITY || published_ == Maximum) {
        Add(lost_full_);
        return;
    }
    event.sequence = ++published_;
    events_[(head_ + count_) % BS_STREAM_EVENT_CAPACITY] = event;
    ++count_;
}

bool StreamDiagnostics::RoomForPair(u32 limit) const noexcept {
    return count_+reserved_exits_+2<=limit &&
        Maximum-published_>=u64{reserved_exits_}+2;
}
bool StreamDiagnostics::SelectOrdinary(const BsStreamEvent& entry) noexcept {
    const u64 now=entry.timestamp_ms;
    if(now>=sample_window_ && now-sample_window_>=SampleWindowMs) {
        sample_window_=now;ordinary_calls_=0;
    }
    u32 bucket=0;
    if(entry.input_bytes)bucket=entry.input_bytes<=32?1u:entry.input_bytes<=128?2u:
        entry.input_bytes<=1024?3u:entry.input_bytes<=8192?4u:entry.input_bytes<=65536?5u:6u;
    const u32 key=entry.origin_reason*LengthBuckets+bucket;
    if(ordinary_calls_>=OrdinaryCallsPerWindow ||
       (sample_seen_[key] && (now<sample_last_[key] || now-sample_last_[key]<SampleWindowMs)) ||
       !RoomForPair(OrdinaryLimit))return false;
    sample_seen_[key]=true;sample_last_[key]=now;++ordinary_calls_;
    return true;
}

void StreamDiagnostics::FlushFinished() noexcept {
    for (Slot& slot : slots_) {
        const u64 tag = slot.tag.load(std::memory_order_acquire);
        if ((tag & 3) != 3) continue;
        BsStreamEvent event = slot.entry;
        event.timestamp_ms = slot.exit_timestamp_ms;
        event.phase = slot.exit_phase;
        event.flags = slot.exit_flags;
        event.native_boolean = slot.exit_boolean;
        --stats_.active_calls;
        stats_.active_input_bytes -= event.input_bytes;
        if (event.phase == BS_STREAM_RETURNED) {
            Add(stats_.returned);
            if (event.native_boolean != 0) Add(stats_.return_nonzero);
            else Add(stats_.return_zero);
        } else Add(stats_.unwound);
        const bool priority=(slot.entry.flags&BS_STREAM_LENGTH_HIGH_BITS)!=0 || event.phase==BS_STREAM_UNWOUND;
        if(production_sampling_ && event.phase==BS_STREAM_UNWOUND &&
           (slot.entry.flags&BS_STREAM_LENGTH_HIGH_BITS)==0)Add(sample_priority_seen_);
        if(!production_sampling_)Publish(event);
        else if(slot.detail_entry) {
            
            
            --reserved_exits_;Publish(event);
            Add(priority?sample_priority_:sample_normal_);
        } else if(event.phase==BS_STREAM_UNWOUND && !slot.detail_failed) {
            
            
            if(RoomForPair(BS_STREAM_EVENT_CAPACITY)) {
                Publish(slot.entry);Publish(event);
                Add(sample_priority_);
            } else {
                Add(lost_full_);Add(lost_full_);
                if(!slot.detail_failed)Add(sample_journal_failed_);
            }
        } else if(!slot.detail_failed)Add(sample_omitted_);
        slot.tag.store(0, std::memory_order_release);
    }
}

u64 StreamDiagnostics::Begin(const BsStreamEvent& entry) noexcept {
    LastErrorGuard error;
    if (!ValidEntry(entry)) return 0;
    if(production_sampling_) {
        Add(sample_observed_);
        if(entry.flags&BS_STREAM_LENGTH_HIGH_BITS)Add(sample_priority_seen_);
    }
    if (TryAcquireSRWLockExclusive(&lock_) == FALSE) {
        Add(missed_entries_);
        Add(lost_busy_);
        if(production_sampling_)Add(sample_busy_);
        return 0;
    }
    ExclusiveGuard unlock{&lock_};
    FlushFinished();
    Slot* available = nullptr;
    for (Slot& slot : slots_) {
        if (slot.tag.load(std::memory_order_acquire) == 0) {
            available = &slot;
            break;
        }
    }
    if (available == nullptr || next_id_ == 0) {
        Add(missed_entries_);
        return 0;
    }
    const u64 id = next_id_;
    next_id_ = id == MaximumId ? 0 : id + 1;
    available->entry = entry;
    available->entry.sequence = 0;
    available->entry.call_id = id;
    available->tag.store((id << 2) | 1, std::memory_order_release);
    Add(stats_.entries);
    ++stats_.active_calls;
    stats_.active_input_bytes += entry.input_bytes;
    if (stats_.active_calls > stats_.peak_calls) stats_.peak_calls = stats_.active_calls;
    if (stats_.active_input_bytes > stats_.peak_input_bytes)
        stats_.peak_input_bytes = stats_.active_input_bytes;
    Add(stats_.total_input_bytes, entry.input_bytes);
    if (entry.input_bytes > stats_.max_input_bytes) stats_.max_input_bytes = entry.input_bytes;
    if (entry.origin_reason == BS_STREAM_ORIGIN_AVAILABLE) Add(stats_.origin_available);
    else Add(stats_.origin_unavailable);
    Add(stats_.reasons[entry.origin_reason]);
    available->detail_entry=false;available->detail_failed=false;
    if(!production_sampling_)Publish(available->entry);
    else {
        const bool priority=(entry.flags&BS_STREAM_LENGTH_HIGH_BITS)!=0;
        const bool selected=priority?RoomForPair(BS_STREAM_EVENT_CAPACITY):SelectOrdinary(entry);
        if(selected) {
            Publish(available->entry);++reserved_exits_;available->detail_entry=true;
        } else if(priority) {
            Add(lost_full_);Add(lost_full_);Add(sample_journal_failed_);
            available->detail_failed=true;
        }
    }
    return id;
}

void StreamDiagnostics::End(u64 id, u32 phase, bool native_boolean,
    u32 extra_flags, u64 timestamp_ms) noexcept {
    LastErrorGuard error;
    if (id == 0 || id > MaximumId ||
        (phase != BS_STREAM_RETURNED && phase != BS_STREAM_UNWOUND) ||
        (extra_flags & ~u32{BS_STREAM_ORIGIN_CURRENT_AT_EXIT}) != 0) return;
    const u64 active = (id << 2) | 1;
    for (Slot& slot : slots_) {
        u64 expected = active;
        if (!slot.tag.compare_exchange_strong(expected, (id << 2) | 2,
            std::memory_order_acquire, std::memory_order_relaxed)) continue;
        
        
        if ((extra_flags & BS_STREAM_ORIGIN_CURRENT_AT_EXIT) != 0 &&
            (slot.entry.flags & BS_STREAM_ORIGIN_CAPTURED) == 0) {
            slot.tag.store(active, std::memory_order_release);
            return;
        }
        slot.exit_timestamp_ms = timestamp_ms;
        slot.exit_phase = phase;
        slot.exit_flags = slot.entry.flags | extra_flags;
        slot.exit_boolean = 0;
        if (phase == BS_STREAM_RETURNED) {
            slot.exit_flags |= BS_STREAM_RETURN_KNOWN;
            slot.exit_boolean = native_boolean ? 1u : 0u;
        }
        slot.tag.store((id << 2) | 3, std::memory_order_release);
        return;
    }
    Add(unknown_exits_);
}


bool StreamDiagnostics::Snapshot(BsGameStreamReport& report) noexcept {
    LastErrorGuard error;
    if (report.size != sizeof(report) || report.version != 1) return false;
    if (TryAcquireSRWLockExclusive(&lock_) == FALSE) return false;
    ExclusiveGuard unlock{&lock_};
    FlushFinished();
    BsGameStreamReport result = stats_;
    result.size = sizeof(result);
    result.version = 1;
    result.status = BS_RECEIVE_READ_OK;
    result.capabilities = BS_STREAM_CALL_STAGES | BS_STREAM_INPUT_LENGTH;
    result.missed_entries = missed_entries_.load(std::memory_order_relaxed);
    result.unknown_exits = unknown_exits_.load(std::memory_order_relaxed);
    report = result;
    return true;
}

bool StreamDiagnostics::Read(BsStreamEvent* events, u32 capacity,
    BsStreamReadReport& report) noexcept {
    LastErrorGuard error;
    if (report.size != sizeof(report) || report.version != 1 ||
        capacity > BS_STREAM_EVENT_CAPACITY || (capacity != 0 && events == nullptr) ||
        (capacity != 0 && Overlaps(events, sizeof(*events) * capacity,
            &report, sizeof(report)))) return false;
    if (TryAcquireSRWLockExclusive(&lock_) == FALSE) return false;
    ExclusiveGuard unlock{&lock_};
    FlushFinished();
    const u32 take = count_ < capacity ? count_ : capacity;
    for (u32 index = 0; index < take; ++index)
        events[index] = events_[(head_ + index) % BS_STREAM_EVENT_CAPACITY];
    head_ = (head_ + take) % BS_STREAM_EVENT_CAPACITY;
    count_ -= take;
    Add(consumed_, take);
    BsStreamReadReport result{};
    result.size = sizeof(result);
    result.version = 1;
    result.status = BS_RECEIVE_READ_OK;
    result.count = take;
    result.published = published_;
    result.consumed = consumed_;
    result.lost_full = lost_full_;
    result.lost_busy = lost_busy_.load(std::memory_order_relaxed);
    result.pending = count_;
    result.capacity = BS_STREAM_EVENT_CAPACITY;
    result.next_sequence = published_ == Maximum ? 0 : published_ + 1;
    report = result;
    return true;
}

StreamDiagnostics& SharedStreamDiagnostics() noexcept {
    return shared_diagnostics;
}
BsDiagnosticSamplingValues StreamDiagnostics::Sampling() const noexcept {
    return {sample_observed_.load(std::memory_order_relaxed),sample_omitted_.load(std::memory_order_relaxed),
        sample_normal_.load(std::memory_order_relaxed),sample_priority_.load(std::memory_order_relaxed),
        sample_priority_seen_.load(std::memory_order_relaxed),sample_busy_.load(std::memory_order_relaxed),
        sample_journal_failed_.load(std::memory_order_relaxed),0};
}
BsDiagnosticSamplingValues ReadStreamSampling() noexcept {return shared_diagnostics.Sampling();}
}
