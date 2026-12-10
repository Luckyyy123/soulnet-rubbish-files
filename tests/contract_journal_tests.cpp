#include "rf/contract_journal.hpp"
#include "rf/defense_kernel.h"
#include "rf/receive_events.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>
#include <array>

namespace rf {
struct ContractJournalTestAccess {
    static bool Hold(ContractJournal& journal) noexcept {return TryAcquireSRWLockExclusive(&journal.lock_)!=FALSE;}
    static void Release(ContractJournal& journal) noexcept {ReleaseSRWLockExclusive(&journal.lock_);}
    static void Exhaust(ContractJournal& journal) noexcept {
        journal.published_=(std::numeric_limits<u64>::max)();journal.consumed_=journal.published_;
        journal.lost_full_=journal.published_-1;journal.lost_busy_.store(journal.published_);
    }
};
}
namespace {
unsigned checks=0;
void Check(bool condition,const char* label,int line) {
    ++checks;if(!condition){std::printf("FAIL line %d: %s\n",line,label);std::exit(1);}
}
#define CHECK(x) Check((x),#x,__LINE__)
constexpr DWORD Error=0x6182;
BsContractEvent Event() {
    BsContractEvent event{};event.message=0x31;event.input_bytes=25;
    event.decision=BS_UNCOVERED;event.reason=BS_CONTRACT_MISSING_MAP;
    event.checks=BS_CONTRACT_CHECK_INPUT|BS_CONTRACT_CHECK_LENGTH|BS_CONTRACT_CHECK_FORMAT|BS_CONTRACT_CHECK_FACTS;
    event.passed=BS_CONTRACT_CHECK_INPUT|BS_CONTRACT_CHECK_LENGTH|BS_CONTRACT_CHECK_FORMAT;
    event.missing_facts=BS_FACT_MAP;event.flags=BS_CONTRACT_EXISTING_POLICY;
    event.contract_revision=BS_CONTRACT_REVISION;event.timestamp_ms=27;return event;
}
BsContractReadReport Report() {BsContractReadReport report{};report.size=sizeof(report);report.version=1;return report;}
void Basic() {
    rf::ContractJournal journal;auto event=Event();event.sequence=999;
    SetLastError(Error);CHECK(journal.Publish(event));CHECK(GetLastError()==Error);
    auto report=Report();CHECK(journal.Read(nullptr,0,report));
    CHECK(report.status==BS_RECEIVE_READ_OK && report.count==0 && report.pending==1 && report.published==1 && report.consumed==0);
    BsContractEvent output{};SetLastError(Error);CHECK(journal.Read(&output,1,report));CHECK(GetLastError()==Error);
    event.sequence=1;CHECK(!std::memcmp(&event,&output,sizeof(event)));
    CHECK(report.count==1 && report.pending==0 && report.published==1 && report.consumed==1 && report.next_sequence==2);
    CHECK(report.capacity==BS_CONTRACT_EVENT_CAPACITY && report.lost_busy==0 && report.lost_full==0);
    event.input_bytes=BS_CONTRACT_MAX_PAYLOAD+1;event.decision=BS_DROP;event.reason=BS_CONTRACT_INVALID_BUFFER;event.missing_facts=0;
    CHECK(journal.Publish(event));CHECK(journal.Read(&output,1,report));CHECK(output.input_bytes==BS_CONTRACT_MAX_PAYLOAD+1);
    event.reason=BS_CONTRACT_INVALID_FACTS;event.decision=BS_ERROR;event.available_facts=0x80000000u;
    CHECK(journal.Publish(event));CHECK(journal.Read(&output,1,report));CHECK(output.available_facts==0x80000000u);
}
void InvalidAndBusy() {
    rf::ContractJournal journal;const auto good=Event();auto event=good;
    auto invalid=[&](const BsContractEvent& candidate) {
        SetLastError(Error);CHECK(!journal.Publish(candidate));CHECK(GetLastError()==Error);
    };
    event.message=0x18;invalid(event);event=good;event.decision=5;invalid(event);
    event=good;event.reason=BS_CONTRACT_REASON_NONE;invalid(event);event.reason=BS_CONTRACT_REASON_COUNT;invalid(event);
    event=good;event.checks=0x80000000u;invalid(event);event=good;event.passed=~event.checks;invalid(event);
    event=good;event.flags=0;invalid(event);event=good;event.flags|=0x80000000u;invalid(event);
    event=good;event.missing_facts=0;event.flags|=BS_CONTRACT_REQUIRE_ANY;invalid(event);
    event=good;event.missing_facts=0x80000000u;invalid(event);
    event=good;event.available_facts=0x80000000u;invalid(event);
    event=good;event.format_status=1;invalid(event);event.message=0x46;event.format_status=6;invalid(event);
    event=good;event.flags|=BS_CONTRACT_TRAILING_BYTES;invalid(event);
    event=good;event.contract_revision=2;invalid(event);event=good;event.reserved=1;invalid(event);
    auto report=Report();CHECK(journal.Read(nullptr,0,report));CHECK(report.published==0 && !report.lost_busy && !report.lost_full);
    const auto original=report;report.version=2;const auto bad=report;BsContractEvent output{};
    SetLastError(Error);CHECK(!journal.Read(&output,1,report));CHECK(!std::memcmp(&report,&bad,sizeof(report)) && GetLastError()==Error);
    report=original;CHECK(!journal.Read(nullptr,1,report));CHECK(!std::memcmp(&report,&original,sizeof(report)));
    CHECK(!journal.Read(&output,257,report));CHECK(!std::memcmp(&report,&original,sizeof(report)));
    alignas(BsContractEvent) unsigned char overlap[128]{};
    auto* overlapping=reinterpret_cast<BsContractReadReport*>(overlap);*overlapping=Report();
    CHECK(!journal.Read(reinterpret_cast<BsContractEvent*>(overlap),1,*overlapping));
    CHECK(rf::ContractJournalTestAccess::Hold(journal));
    SetLastError(Error);CHECK(!journal.Publish(good));CHECK(GetLastError()==Error);
    std::memset(&output,0xa5,sizeof(output));const auto prior_output=output;
    CHECK(!journal.Read(&output,1,report));CHECK(!std::memcmp(&report,&original,sizeof(report)));
    CHECK(!std::memcmp(&output,&prior_output,sizeof(output)) && GetLastError()==Error);
    rf::ContractJournalTestAccess::Release(journal);
    CHECK(journal.Read(nullptr,0,report));CHECK(report.lost_busy==1 && report.count==0 && report.pending==0);
}
void CapacityAndSaturation() {
    rf::ContractJournal journal;auto event=Event();
    for(u32 i=0;i<BS_CONTRACT_EVENT_CAPACITY;++i){event.timestamp_ms=i;CHECK(journal.Publish(event));}
    CHECK(!journal.Publish(event));auto report=Report();std::array<BsContractEvent,BS_CONTRACT_EVENT_CAPACITY> output{};
    CHECK(journal.Read(output.data(),16,report));CHECK(report.count==16 && report.pending==240 && report.lost_full==1);
    for(u32 i=0;i<16;++i)CHECK(output[i].sequence==i+1 && output[i].timestamp_ms==i);
    CHECK(journal.Read(output.data(),BS_CONTRACT_EVENT_CAPACITY,report));
    CHECK(report.count==240 && report.pending==0 && report.consumed==256 && report.next_sequence==257);
    for(u32 i=0;i<240;++i)CHECK(output[i].sequence==i+17 && output[i].timestamp_ms==i+16);
    CHECK(journal.Publish(event));CHECK(journal.Read(output.data(),1,report));CHECK(output[0].sequence==257);
    rf::ContractJournal exhausted;rf::ContractJournalTestAccess::Exhaust(exhausted);
    CHECK(!exhausted.Publish(event));CHECK(!exhausted.Publish(event));CHECK(exhausted.Read(nullptr,0,report));
    constexpr auto maximum=(std::numeric_limits<u64>::max)();
    CHECK(report.published==maximum && report.consumed==maximum && report.next_sequence==0 && report.pending==0 && report.lost_full==maximum);
    CHECK(rf::ContractJournalTestAccess::Hold(exhausted));CHECK(!exhausted.Publish(event));
    rf::ContractJournalTestAccess::Release(exhausted);CHECK(exhausted.Read(nullptr,0,report));CHECK(report.lost_busy==maximum);
}
void HelperAndConcurrency() {
    BsContractDecision decision{};decision.size=sizeof(decision);decision.version=1;
    const auto event=Event();decision.decision=event.decision;decision.reason=event.reason;
    decision.checks=event.checks;decision.passed=event.passed;decision.missing_facts=event.missing_facts;
    decision.flags=event.flags;decision.contract_revision=event.contract_revision;
    SetLastError(Error);rf::PublishContractDecision(0x31,27,decision);CHECK(GetLastError()==Error);
    BsContractEvent output{};auto report=Report();CHECK(rf::SharedContractJournal().Read(&output,1,report));
    CHECK(report.count==1 && output.input_bytes==27 && output.reason==decision.reason && output.timestamp_ms>0);
    decision.version=2;rf::PublishContractDecision(0x31,27,decision);CHECK(rf::SharedContractJournal().Read(&output,1,report));CHECK(report.count==0);
    rf::ContractJournal journal;constexpr unsigned Workers=8,Iterations=1000;std::array<std::thread,Workers> workers;
    std::atomic<unsigned> accepted{0},error_changes{0};
    for(auto& worker:workers)worker=std::thread([&]{for(unsigned i=0;i<Iterations;++i){SetLastError(Error);if(journal.Publish(event))accepted.fetch_add(1);if(GetLastError()!=Error)error_changes.fetch_add(1);}});
    for(auto& worker:workers)worker.join();
    CHECK(journal.Read(nullptr,0,report));CHECK(error_changes.load()==0);
    CHECK(report.published==accepted.load() && report.pending==accepted.load() && report.pending<=BS_CONTRACT_EVENT_CAPACITY);
    constexpr auto maximum=(std::numeric_limits<u64>::max)();
    CHECK(report.lost_busy==maximum || report.published+report.lost_busy+report.lost_full==u64{Workers}*Iterations);
}
}
int main() {
    Basic();InvalidAndBusy();CapacityAndSaturation();HelperAndConcurrency();
    std::printf("contract journal: %u checks PASS (offline)\n",checks);return 0;
}
