#define BS_BUILD_DLL
#include "rf/contract_journal.hpp"
#include "rf/message_contracts.hpp"
#include "rf/receive_event_journal.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>
namespace {u32 preflight=0;unsigned calls=0,checks=0;}
namespace rf {
u32 GameReceiveEventReadPreflight() noexcept {++calls;return preflight;}
struct ContractJournalTestAccess {
    static bool Hold(ContractJournal& journal) noexcept {return TryAcquireSRWLockExclusive(&journal.lock_)!=FALSE;}
    static void Release(ContractJournal& journal) noexcept {ReleaseSRWLockExclusive(&journal.lock_);}
};
}
#define CHECK(x) do {++checks;if(!(x)){std::printf("FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main() {
    BsMessageContract contract{};contract.size=sizeof(contract);contract.version=1;
    preflight=BS_RECEIVE_READ_RECOVERY;
    CHECK(BsGetMessageContract(0x31,&contract)==1 && contract.coverage==BS_CONTRACT_EXPLAINED && calls==0);
    for(std::size_t i=0;i<rf::MessageContractCount();++i) {
        const auto* expected=rf::MessageContractAt(i);CHECK(expected!=nullptr);
        CHECK(BsGetMessageContract(expected->message,&contract)==1 && !std::memcmp(expected,&contract,sizeof(contract)));
    }
    const auto previous=contract;CHECK(BsGetMessageContract(0xffffffff,&contract)==0 && !std::memcmp(&previous,&contract,sizeof(contract)));
    CHECK(BsGetMessageContract(0x31,nullptr)==0);contract.version=2;const auto invalid=contract;
    CHECK(BsGetMessageContract(0x31,&contract)==0 && !std::memcmp(&invalid,&contract,sizeof(contract)));
    BsContractReadReport report{};report.size=sizeof(report);report.version=1;const auto pristine=report;
    BsContractEvent buffer[2];std::memset(buffer,0xa5,sizeof(buffer));const auto untouched=buffer[0];
    CHECK(BsReadContractEvents(nullptr,1,&report)==0 && !std::memcmp(&report,&pristine,sizeof(report)));
    CHECK(BsReadContractEvents(buffer,257,&report)==0 && !std::memcmp(&buffer[0],&untouched,sizeof(untouched)));
    alignas(BsContractEvent) unsigned char overlap[128]{};auto* overlapping=reinterpret_cast<BsContractReadReport*>(overlap);*overlapping=pristine;
    CHECK(BsReadContractEvents(reinterpret_cast<BsContractEvent*>(overlap),1,overlapping)==0);
    BsContractEvent event{};event.message=0x31;event.input_bytes=25;event.decision=BS_UNCOVERED;
    event.reason=BS_CONTRACT_MISSING_MAP;event.flags=BS_CONTRACT_EXISTING_POLICY;
    event.missing_facts=BS_FACT_MAP;event.contract_revision=BS_CONTRACT_REVISION;
    CHECK(rf::SharedContractJournal().Publish(event));
    for(const u32 state:{u32{BS_RECEIVE_READ_CALLBACK},u32{BS_RECEIVE_READ_RECOVERY}}) {
        preflight=state;report=pristine;report.published=999;
        CHECK(BsReadContractEvents(buffer,2,&report)==1 && report.status==state && report.published==0 && report.pending==0 && report.count==0 && report.capacity==0);
        CHECK(!std::memcmp(&buffer[0],&untouched,sizeof(untouched)));
    }
    preflight=0;report=pristine;CHECK(rf::ContractJournalTestAccess::Hold(rf::SharedContractJournal()));
    CHECK(BsReadContractEvents(buffer,2,&report)==1 && report.status==BS_RECEIVE_READ_BUSY && report.count==0 && report.published==0);
    CHECK(!std::memcmp(&buffer[0],&untouched,sizeof(untouched)));
    rf::ContractJournalTestAccess::Release(rf::SharedContractJournal());
    CHECK(BsReadContractEvents(nullptr,0,&report)==1 && report.status==BS_RECEIVE_READ_OK && report.pending==1 && report.count==0);
    CHECK(BsReadContractEvents(buffer,2,&report)==1 && report.count==1 && report.pending==0 && buffer[0].message==0x31 && buffer[0].sequence==1);
    std::printf("contract API: %u checks PASS (offline)\n",checks);return 0;
}
