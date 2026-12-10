#include "rf/stream_diagnostics.hpp"
#include "rf/contract_journal.hpp"
#include "rf/defense_kernel.h"
#include "rf/receive_events.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <thread>
#include <unordered_map>

namespace rf {
struct StreamDiagnosticsTestAccess {
    static bool Hold(StreamDiagnostics& d) noexcept {return TryAcquireSRWLockExclusive(&d.lock_)!=FALSE;}
    static void Release(StreamDiagnostics& d) noexcept {ReleaseSRWLockExclusive(&d.lock_);}
};
struct ContractJournalTestAccess {
    static bool Hold(ContractJournal& d) noexcept {return TryAcquireSRWLockExclusive(&d.lock_)!=FALSE;}
    static void Release(ContractJournal& d) noexcept {ReleaseSRWLockExclusive(&d.lock_);}
};
}
namespace {
unsigned checks=0;
constexpr DWORD Marker=0x12345678;
void Check(bool x,const char* label,int line) {++checks;if(!x){std::printf("FAIL line %d: %s\n",line,label);std::exit(1);}}
#define CHECK(x) Check((x),#x,__LINE__)
BsStreamEvent Entry(u64 now=1000,u32 bytes=64,u32 reason=BS_STREAM_NO_LOOKUP) {
    BsStreamEvent e{};e.timestamp_ms=now;e.phase=BS_STREAM_ENTER;e.origin_reason=reason;
    e.input_bytes=bytes;e.transport_kind=2;e.thread_id=17;
    if(reason==BS_STREAM_ORIGIN_AVAILABLE)e.flags=BS_STREAM_ORIGIN_CAPTURED;
    return e;
}
BsGameStreamReport Stats(rf::StreamDiagnostics& d) {
    BsGameStreamReport s{};s.size=sizeof(s);s.version=1;CHECK(d.Snapshot(s));return s;
}
BsStreamReadReport Read(rf::StreamDiagnostics& d,BsStreamEvent* events=nullptr,u32 count=0) {
    BsStreamReadReport r{};r.size=sizeof(r);r.version=1;CHECK(d.Read(events,count,r));return r;
}
void Done(rf::StreamDiagnostics& d,const BsStreamEvent& e,u32 phase=BS_STREAM_RETURNED) {
    SetLastError(Marker);const auto id=d.Begin(e);CHECK(id && GetLastError()==Marker);
    d.End(id,phase,true,0,e.timestamp_ms+1);CHECK(GetLastError()==Marker);
}
BsContractEvent Contract(u64 now=1000,bool priority=false) {
    BsContractEvent e{};e.message=0x31;e.input_bytes=32;e.timestamp_ms=now;
    e.decision=priority?BS_DROP:BS_UNCOVERED;
    e.reason=priority?BS_CONTRACT_BLOCKED_EVENT:BS_CONTRACT_MISSING_MAP;
    e.checks=BS_CONTRACT_CHECK_INPUT|BS_CONTRACT_CHECK_LENGTH|BS_CONTRACT_CHECK_FORMAT|BS_CONTRACT_CHECK_FACTS;
    e.passed=BS_CONTRACT_CHECK_INPUT|BS_CONTRACT_CHECK_LENGTH|BS_CONTRACT_CHECK_FORMAT;
    e.missing_facts=priority?0u:BS_FACT_MAP;e.flags=BS_CONTRACT_EXISTING_POLICY;
    e.contract_revision=BS_CONTRACT_REVISION;return e;
}
BsContractReadReport Read(rf::ContractJournal& d,BsContractEvent* e=nullptr,u32 count=0) {
    BsContractReadReport r{};r.size=sizeof(r);r.version=1;CHECK(d.Read(e,count,r));return r;
}
void ContractFlood() {
    rf::ContractJournal d;const auto e=Contract();
    for(unsigned i=0;i<1000000;++i){SetLastError(Marker);(void)d.PublishSampled(e);CHECK(GetLastError()==Marker);}
    auto s=d.Sampling();auto r=Read(d);
    CHECK(s.observed==1000000 && s.omitted==999999 && s.normal_published==1);
    CHECK(s.priority_seen==0 && s.priority_published==0 && !s.sampler_busy && !s.journal_failed && !s.reserved);
    CHECK(r.pending==1 && r.published==1 && !r.lost_full && !r.lost_busy);
    for(unsigned i=0;i<64;++i)CHECK(d.PublishSampled(Contract(1000,true)));
    s=d.Sampling();CHECK(s.priority_seen==64 && s.priority_published==64 && s.omitted==999999);
    std::array<BsContractEvent,256> records{};r=Read(d,records.data(),256);
    CHECK(r.count==65 && records[0].decision==BS_UNCOVERED);
    for(u32 i=1;i<r.count;++i)CHECK(records[i].decision==BS_DROP && records[i].sequence==i+1);
    
    CHECK(d.PublishSampled(Contract(2000)));CHECK(!d.PublishSampled(Contract(1999)));
}
void ContractReserveAndLoss() {
    rf::ContractJournal d;
    for(u32 i=0;i<192;++i)CHECK(d.PublishSampled(Contract(1000+u64{i}*1000)));
    CHECK(!d.PublishSampled(Contract(999999)));
    for(u32 i=0;i<64;++i)CHECK(d.PublishSampled(Contract(999999,true)));
    CHECK(!d.PublishSampled(Contract(999999,true)));
    const auto s=d.Sampling();const auto r=Read(d);
    CHECK(r.pending==256 && r.lost_full==1 && !r.lost_busy);
    CHECK(s.observed==258 && s.omitted==1 && s.normal_published==192 && s.priority_published==64);
    CHECK(s.priority_seen==65 && s.journal_failed==1 && !s.sampler_busy);
    rf::ContractJournal busy;CHECK(rf::ContractJournalTestAccess::Hold(busy));
    SetLastError(Marker);CHECK(!busy.PublishSampled(Contract()));CHECK(GetLastError()==Marker);
    rf::ContractJournalTestAccess::Release(busy);
    const auto busy_s=busy.Sampling();CHECK(busy_s.observed==1 && busy_s.sampler_busy==1 && !busy_s.omitted && !busy_s.journal_failed);
    CHECK(Read(busy).lost_busy==1);
}
void StreamFloodAndLateException() {
    rf::StreamDiagnostics d(true);const auto e=Entry();
    for(unsigned i=0;i<1000000;++i) {
        const auto id=d.Begin(e);if(!id)std::exit(2);
        d.End(id,BS_STREAM_RETURNED,(i&1)!=0,0,1001);
    }
    auto stats=Stats(d);auto sampling=d.Sampling();auto report=Read(d);
    CHECK(stats.entries==1000000 && stats.returned==1000000 && stats.active_calls==0);
    CHECK(stats.return_zero==500000 && stats.return_nonzero==500000 && stats.missed_entries==0);
    CHECK(sampling.observed==1000000 && sampling.omitted==999999 && sampling.normal_published==1);
    CHECK(!sampling.priority_seen && !sampling.priority_published && !sampling.journal_failed && !sampling.sampler_busy);
    CHECK(report.pending==2 && !report.lost_full && !report.lost_busy);
    Done(d,e,BS_STREAM_UNWOUND);stats=Stats(d);sampling=d.Sampling();
    CHECK(stats.unwound==1 && sampling.priority_seen==1 && sampling.priority_published==1 && sampling.omitted==999999);
    std::array<BsStreamEvent,256> events{};report=Read(d,events.data(),256);
    CHECK(report.count==4 && events[0].phase==BS_STREAM_ENTER && events[1].phase==BS_STREAM_RETURNED);
    CHECK(events[2].phase==BS_STREAM_ENTER && events[3].phase==BS_STREAM_UNWOUND && events[2].call_id==events[3].call_id);
}
void StreamReserveAndPairFailure() {
    rf::StreamDiagnostics d(true);
    for(u32 i=0;i<96;++i)Done(d,Entry(1000+u64{i}*1000));
    (void)Stats(d);CHECK(Read(d).pending==192);
    Done(d,Entry(200000),BS_STREAM_UNWOUND);(void)Stats(d);
    auto s=d.Sampling();CHECK(s.normal_published==96 && s.priority_published==1 && !s.journal_failed);
    CHECK(Read(d).pending==194 && Read(d).lost_full==0);
    rf::StreamDiagnostics critical(true);auto priority=Entry();priority.flags|=BS_STREAM_LENGTH_HIGH_BITS;
    for(u32 i=0;i<200;++i)Done(critical,priority);
    (void)Stats(critical);const auto r=Read(critical);s=critical.Sampling();
    CHECK(r.pending==256 && r.published==256 && r.lost_full==144);
    CHECK(s.observed==200 && s.priority_seen==200 && s.priority_published==128 && s.journal_failed==72 && !s.omitted);
    
    std::array<BsStreamEvent,256> events{};const auto all=Read(critical,events.data(),256);
    for(u32 i=0;i<all.count;i+=2)CHECK(events[i].phase==BS_STREAM_ENTER && events[i+1].phase==BS_STREAM_RETURNED && events[i].call_id==events[i+1].call_id);
    rf::StreamDiagnostics busy(true);CHECK(rf::StreamDiagnosticsTestAccess::Hold(busy));
    SetLastError(Marker);CHECK(!busy.Begin(Entry()) && GetLastError()==Marker);
    rf::StreamDiagnosticsTestAccess::Release(busy);s=busy.Sampling();
    CHECK(s.observed==1 && s.sampler_busy==1 && !s.omitted && !s.journal_failed);
    CHECK(Stats(busy).missed_entries==1 && Read(busy).lost_busy==1);
}
void StreamInFlightReservation() {
    rf::StreamDiagnostics d(true);const auto id=d.Begin(Entry());CHECK(id);
    CHECK(d.Sampling().normal_published==0 && Stats(d).active_calls==1);
    BsStreamEvent first{};CHECK(Read(d,&first,1).count==1 && first.phase==BS_STREAM_ENTER && first.call_id==id);
    auto priority=Entry();priority.flags|=BS_STREAM_LENGTH_HIGH_BITS;
    for(u32 i=0;i<127;++i)Done(d,priority);
    d.End(id,BS_STREAM_RETURNED,true,0,1001);(void)Stats(d);
    std::array<BsStreamEvent,256> events{};const auto r=Read(d,events.data(),256);bool found=false;
    for(u32 i=0;i<r.count;++i)if(events[i].call_id==id){CHECK(events[i].phase==BS_STREAM_RETURNED);found=true;}
    CHECK(found && d.Sampling().normal_published==1 && !r.lost_full && Stats(d).active_calls==0);
}
void ConcurrentPairs() {
    rf::StreamDiagnostics d(true);std::atomic<unsigned> running{4};std::atomic<unsigned> accepted{0};
    std::unordered_map<u64,unsigned> pairs;bool bad=false;
    std::thread reader([&]{
        std::array<BsStreamEvent,256> events{};
        for(;;) {
            BsStreamReadReport r{};r.size=sizeof(r);r.version=1;
            if(!d.Read(events.data(),256,r)){std::this_thread::yield();continue;}
            for(u32 i=0;i<r.count;++i){const auto& e=events[i];if(e.phase==BS_STREAM_ENTER)pairs[e.call_id]|=1;else if(e.phase==BS_STREAM_RETURNED)pairs[e.call_id]|=2;else bad=true;}
            if(!running.load(std::memory_order_acquire) && !r.pending)break;
        }
    });
    std::array<std::thread,4> workers;
    for(u32 worker=0;worker<workers.size();++worker)workers[worker]=std::thread([&,worker]{
        const auto e=Entry(1000,64,worker+1);
        for(u32 i=0;i<5000;++i){const auto id=d.Begin(e);if(id){++accepted;d.End(id,BS_STREAM_RETURNED,true,0,1001);}}
        running.fetch_sub(1,std::memory_order_release);
    });
    for(auto& worker:workers)worker.join();reader.join();
    const auto stats=Stats(d);CHECK(!bad && stats.entries==accepted.load() && stats.returned==stats.entries && !stats.active_calls);
    for(const auto& item:pairs)CHECK(item.second==3);
    CHECK(Read(d).lost_full==0);
    const auto s=d.Sampling();constexpr auto maximum=(std::numeric_limits<u64>::max)();
    CHECK(s.observed==20000 || s.observed==maximum);
}
}
int main() {
    ContractFlood();ContractReserveAndLoss();StreamFloodAndLateException();StreamReserveAndPairFailure();
    StreamInFlightReservation();ConcurrentPairs();
    std::printf("diagnostic stream/contract sampling: %u checks PASS; million-call floods, pair reservations, priority and actual loss verified\n",checks);
    return 0;
}
