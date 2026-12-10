#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <limits>
#include "rf/diagnostic_sampling.h"
#include "rf/receive_events.h"

namespace rf::diagnostic {
using Count=std::uint64_t;
struct PreserveLastError final {
    DWORD value=GetLastError();
    ~PreserveLastError() noexcept {SetLastError(value);}
};
inline void Increment(std::atomic<Count>& value) noexcept {
    auto old=value.load(std::memory_order_relaxed);
    for(unsigned attempt=0;attempt<8;++attempt) {
        if(old==(std::numeric_limits<Count>::max)() || value.compare_exchange_weak(old,old+1,
            std::memory_order_relaxed,std::memory_order_relaxed))return;
    }
    
    
    value.store((std::numeric_limits<Count>::max)(),std::memory_order_relaxed);
}
static_assert(std::atomic<Count>::is_always_lock_free,"Diagnostic counters must not wait");
enum class FileFailure : unsigned { GateBusy, Open, SizeOrFormat, Capacity, Write, Exception, LimitTail, Count };
struct FailureCounter {std::atomic<Count> value{0};};
struct FileFailureSnapshot {
    std::array<Count,static_cast<unsigned>(FileFailure::Count)> counts{};
    DWORD last_error=0;
};
inline std::array<FailureCounter,static_cast<unsigned>(FileFailure::Count)> file_failures{};
inline std::atomic<DWORD> last_file_error{0};
inline void RecordFileFailure(FileFailure reason,DWORD error) noexcept {
    const auto index=static_cast<unsigned>(reason);
    if(index>=file_failures.size())return;
    Increment(file_failures[index].value);last_file_error.store(error,std::memory_order_relaxed);
}
inline FileFailureSnapshot ReadFileFailures() noexcept {
    FileFailureSnapshot result;
    for(unsigned i=0;i<result.counts.size();++i)result.counts[i]=file_failures[i].value.load(std::memory_order_relaxed);
    result.last_error=last_file_error.load(std::memory_order_relaxed);return result;
}



class TraceQueue final {
public:
    static constexpr unsigned Capacity=32,TextBytes=640;
    struct Record {Count sequence=0,timestamp_ms=0;char text[TextBytes]{};};
    struct Snapshot {Count seen=0,published=0,lost_full=0,lost_busy=0,truncated=0;unsigned pending=0;};
    bool Push(const wchar_t* message,Count now) noexcept {
        PreserveLastError error;Increment(seen_);
        Record record{};record.timestamp_ms=now;bool truncated=false;
        std::size_t used=0;
        if(message)for(std::size_t index=0;index<256;++index) {
            unsigned cp=static_cast<unsigned>(message[index]);
            if(!cp)break;
            if(cp>=0xd800 && cp<=0xdbff) {
                const unsigned next=index+1<256?static_cast<unsigned>(message[index+1]):0;
                if(next>=0xdc00 && next<=0xdfff){cp=0x10000+((cp-0xd800)<<10)+(next-0xdc00);++index;}
                else cp=0xfffd;
            }else if(cp>=0xdc00 && cp<=0xdfff)cp=0xfffd;
            if(cp<32 || cp==127)cp=' ';
            const unsigned length=cp<0x80?1u:cp<0x800?2u:cp<0x10000?3u:4u;
            if(length>=TextBytes-used){truncated=true;break;}
            if(length==1)record.text[used++]=static_cast<char>(cp);
            else {
                record.text[used++]=static_cast<char>((length==2?0xc0u:length==3?0xe0u:0xf0u)|(cp>>(6*(length-1))));
                for(unsigned shift=length-1;shift;--shift)record.text[used++]=static_cast<char>(0x80u|((cp>>(6*(shift-1)))&63u));
            }
            if(index==255)truncated=true;
        }
        record.text[used]=0;if(truncated)Increment(truncated_);
        if(!TryAcquireSRWLockExclusive(&lock_)){Increment(lost_busy_);return false;}
        bool accepted=false;
        if(count_==Capacity || sequence_==(std::numeric_limits<Count>::max)())Increment(lost_full_);
        else {
            record.sequence=++sequence_;records_[(head_+count_)%Capacity]=record;
            ++count_;pending_.store(count_,std::memory_order_relaxed);Increment(published_);accepted=true;
        }
        ReleaseSRWLockExclusive(&lock_);return accepted;
    }
    bool Peek(Record& output) noexcept {
        PreserveLastError error;
        if(!TryAcquireSRWLockExclusive(&lock_))return false;
        const bool available=count_!=0;if(available)output=records_[head_];
        ReleaseSRWLockExclusive(&lock_);return available;
    }
    bool Commit(Count sequence) noexcept {
        PreserveLastError error;
        if(!TryAcquireSRWLockExclusive(&lock_))return false;
        const bool matches=count_ && records_[head_].sequence==sequence;
        if(matches){head_=(head_+1)%Capacity;--count_;pending_.store(count_,std::memory_order_relaxed);}
        ReleaseSRWLockExclusive(&lock_);return matches;
    }
    Snapshot Read() const noexcept {
        return {seen_.load(std::memory_order_relaxed),published_.load(std::memory_order_relaxed),
            lost_full_.load(std::memory_order_relaxed),lost_busy_.load(std::memory_order_relaxed),
            truncated_.load(std::memory_order_relaxed),pending_.load(std::memory_order_relaxed)};
    }
private:
    SRWLOCK lock_=SRWLOCK_INIT;
    std::array<Record,Capacity> records_{};
    Count sequence_=0;unsigned head_=0,count_=0;
    std::atomic<Count> seen_{0},published_{0},lost_full_{0},lost_busy_{0},truncated_{0};
    std::atomic<unsigned> pending_{0};
};
inline TraceQueue early_trace;
inline void Trace(const wchar_t* message) noexcept {
    PreserveLastError error;(void)early_trace.Push(message,GetTickCount64());
}

inline bool FormatSamplingReport(char* output,std::size_t capacity,const BsDiagnosticSamplingReport& report) noexcept {
    if(!output || !capacity || report.size!=sizeof(report) || report.version!=1 ||
       report.reserved || (report.enabled_mask&~7u) || report.receive.reserved ||
       report.contract.reserved || report.stream.reserved)return false;
    int written=std::snprintf(output,capacity,"BS_DIAGNOSTIC_SAMPLING_V1 R %u",report.enabled_mask);
    if(written<=0 || static_cast<std::size_t>(written)>=capacity)return false;
    std::size_t used=static_cast<std::size_t>(written);
    for(const auto* channel:{&report.receive,&report.contract,&report.stream}) {
        const Count values[]={channel->observed,channel->omitted,channel->normal_published,channel->priority_published,
            channel->priority_seen,channel->sampler_busy,channel->journal_failed,channel->reserved};
        for(const auto value:values) {
            written=std::snprintf(output+used,capacity-used," %llu",static_cast<unsigned long long>(value));
            if(written<=0 || static_cast<std::size_t>(written)>=capacity-used)return false;
            used+=static_cast<std::size_t>(written);
        }
    }
    return true;
}



class TraceDrain final {
    Count next_attempt_=0,next_report_=0,written_sequence_=0;
public:
    template<class Sink> void Poll(TraceQueue& queue,Count now,Sink&& sink) noexcept {
        PreserveLastError error;if(now<next_attempt_)return;
        for(unsigned i=0;i<8;++i) {
            TraceQueue::Record record{};if(!queue.Peek(record))break;
            if(written_sequence_!=record.sequence) {
                char line[768]{};
                const int size=std::snprintf(line,sizeof(line),"BS_PROXY_TRACE_V1 sequence=%llu tick=%llu | %s",
                    static_cast<unsigned long long>(record.sequence),static_cast<unsigned long long>(record.timestamp_ms),record.text);
                if(size<=0 || static_cast<std::size_t>(size)>=sizeof(line) || !sink(line)) {
                    next_attempt_=now+1000;return;
                }
                written_sequence_=record.sequence;
            }
            if(!queue.Commit(record.sequence))return;
            written_sequence_=0;
        }
        if(now<next_report_)return;
        const auto stats=queue.Read();const auto failures=ReadFileFailures();char line[768]{};
        const int size=std::snprintf(line,sizeof(line),
            "BS_DIAGNOSTIC_FILE_V1 debugger_output=0 trace_seen=%llu trace_queued=%llu trace_full=%llu trace_busy=%llu trace_truncated=%llu pending=%u file_busy=%llu file_open=%llu file_size=%llu file_capacity=%llu file_write=%llu file_exception=%llu file_tail=%llu last_error=%lu",
            static_cast<unsigned long long>(stats.seen),static_cast<unsigned long long>(stats.published),
            static_cast<unsigned long long>(stats.lost_full),static_cast<unsigned long long>(stats.lost_busy),
            static_cast<unsigned long long>(stats.truncated),stats.pending,
            static_cast<unsigned long long>(failures.counts[0]),static_cast<unsigned long long>(failures.counts[1]),
            static_cast<unsigned long long>(failures.counts[2]),static_cast<unsigned long long>(failures.counts[3]),
            static_cast<unsigned long long>(failures.counts[4]),static_cast<unsigned long long>(failures.counts[5]),
            static_cast<unsigned long long>(failures.counts[6]),static_cast<unsigned long>(failures.last_error));
        if(size>0 && static_cast<std::size_t>(size)<sizeof(line) && sink(line))next_report_=now+30000;
        else next_attempt_=now+1000;
    }
};




class ReceiveFileSamples final {
public:
    static constexpr unsigned CriticalPerSecond=16,RoutinePerSecond=8,PendingCapacity=64;
    
    
    struct Snapshot {Count omitted=0,critical_lost=0,write_failed=0;unsigned pending=0;};
    template<class Sink> void Poll(const BsReceiveEvent* events,unsigned count,Count now,Sink&& sink) noexcept {
        PreserveLastError error;
        if(count>64 || (count && !events))return;
        if(!have_window_ || now-window_>=1000){window_=now;have_window_=true;critical_written_=0;routine_written_=0;}
        Flush(now,sink);
        for(unsigned i=0;i<count;++i)if(Priority(events[i].decision)) {
            if(pending_==PendingCapacity)Add(critical_lost_);
            else {pending_events_[(head_+pending_)%PendingCapacity]=events[i];++pending_;}
        }
        Flush(now,sink);
        for(unsigned i=0;i<count;++i)if(events[i].decision==BS_UNCOVERED) {
            if(routine_written_>=RoutinePerSecond || now<next_retry_){Add(omitted_);continue;}
            if(Write(events[i],sink))++routine_written_;
            else {Add(write_failed_);Add(omitted_);next_retry_=now+1000;}
        }
    }
    Snapshot Read() const noexcept {return {omitted_,critical_lost_,write_failed_,pending_};}
private:
    static void Add(Count& value) noexcept {if(value!=(std::numeric_limits<Count>::max)())++value;}
    static bool Priority(unsigned value) noexcept {return value==BS_DROP || value==BS_MODIFY || value==BS_ERROR;}
    template<class Sink> static bool Write(const BsReceiveEvent& event,Sink&& sink) noexcept {
        char line[384]{};
        const int size=std::snprintf(line,sizeof(line),u8"【收包判定】seq=%llu stage=%u result=%u msg=0x%X channel=%u in=%u out=%u flags=0x%X thread=%u（记录条目，不代表独立封包数量）。",
            static_cast<unsigned long long>(event.sequence),event.stage,event.decision,event.message,event.channel,
            event.input_bytes,event.output_bytes,event.flags,event.thread_id);
        return size>0 && static_cast<std::size_t>(size)<sizeof(line) && sink(line);
    }
    template<class Sink> void Flush(Count now,Sink&& sink) noexcept {
        if(now<next_retry_)return;
        for(unsigned i=0;i<CriticalPerSecond && pending_ && critical_written_<CriticalPerSecond;++i) {
            if(!Write(pending_events_[head_],sink)){Add(write_failed_);next_retry_=now+1000;return;}
            head_=(head_+1)%PendingCapacity;--pending_;++critical_written_;
        }
    }
    std::array<BsReceiveEvent,PendingCapacity> pending_events_{};
    Count window_=0,next_retry_=0,omitted_=0,critical_lost_=0,write_failed_=0;
    unsigned head_=0,pending_=0,critical_written_=0,routine_written_=0;
    bool have_window_=false;
};
}
