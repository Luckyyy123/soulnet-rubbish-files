#include "rf/contract_event_validation.hpp"
#include "rf/contract_journal.hpp"
#include "rf/contract_log.hpp"
#include "rf/contract_replay.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
BsContractEvent Event(u32 message,u32 reason) {
    BsContractEvent e{};e.sequence=1;e.timestamp_ms=100;e.message=message;e.input_bytes=25;
    e.reason=reason;e.contract_revision=1;e.flags=BS_CONTRACT_EXISTING_POLICY;
    e.checks=e.passed=BS_CONTRACT_CHECK_INPUT;
    if(reason==BS_CONTRACT_ALLOWED || reason==BS_CONTRACT_NON_HOST)e.decision=BS_ALLOW;
    else if(reason==BS_CONTRACT_INVALID_FACTS)e.decision=BS_ERROR;
    else if(reason==BS_CONTRACT_MISSING_MAP || reason==BS_CONTRACT_MISSING_NPC_ROLE || reason==BS_CONTRACT_MISSING_NPC_TARGETS){
        e.decision=BS_UNCOVERED;e.checks|=BS_CONTRACT_CHECK_FACTS;
        if(reason==BS_CONTRACT_MISSING_MAP)e.missing_facts=BS_FACT_MAP;
        else if(reason==BS_CONTRACT_MISSING_NPC_ROLE){e.missing_facts=BS_FACT_NPC|BS_FACT_NPC_HOST_ROLE;e.flags|=BS_CONTRACT_REQUIRE_ANY;}
        else e.missing_facts=BS_FACT_NPC;
    }else e.decision=BS_DROP;
    if(reason==BS_CONTRACT_NPC_STRUCTURE_INVALID)e.format_status=2;
    return e;
}
void Agree(const BsContractEvent& e) {
    const bool valid=rf::ValidateContractEventV1(e)==rf::ContractEventIssue::None;
    rf::ContractJournal journal;CHECK(journal.Publish(e)==valid);
    char line[512]{};std::string text;
    CHECK(rf::FormatContractStart(line,sizeof(line))!=0);text+=line;text+='\n';
    BsContractReadReport report{};report.published=report.consumed=1;report.count=1;
    report.capacity=BS_CONTRACT_EVENT_CAPACITY;report.next_sequence=2;
    CHECK(rf::FormatContractReport(line,sizeof(line),report)!=0);text+=line;text+='\n';
    CHECK(rf::FormatContractEvent(line,sizeof(line),e)!=0);text+=line;text+='\n';
    rf::ContractReplay replay;CHECK(replay.Feed(text));replay.Finish();
    CHECK((replay.Report().status==rf::ContractReplayStatus::Complete)==valid);
    CHECK(replay.Report().diagnostic_violations==(valid?0u:1u));
}
}
int main() {
    for(u32 message:{0x31u,0x3fu,0x40u,0x46u})for(u32 reason=1;reason<BS_CONTRACT_REASON_COUNT;++reason)Agree(Event(message,reason));
    auto missing=Event(0x46,BS_CONTRACT_MISSING_NPC_ROLE);
    CHECK(rf::ValidateContractEventV1(missing)==rf::ContractEventIssue::None);Agree(missing);
    missing.flags&=~u32{BS_CONTRACT_REQUIRE_ANY};CHECK(rf::ValidateContractEventV1(missing)==rf::ContractEventIssue::InvalidMissingRequirement);Agree(missing);
    missing=Event(0x46,BS_CONTRACT_MISSING_NPC_ROLE);missing.available_facts=BS_FACT_NPC;Agree(missing);
    auto effect=Event(0x31,BS_CONTRACT_ALLOWED);effect.flags|=BS_CONTRACT_PEER_FLAG_CHANGED;Agree(effect);
    effect=Event(0x3f,BS_CONTRACT_DENIED_BULLET);effect.flags|=BS_CONTRACT_PEER_FLAG_CHANGED;Agree(effect);
    auto wrong=Event(0x31,BS_CONTRACT_MISSING_MAP);wrong.decision=BS_ALLOW;Agree(wrong);
    wrong=Event(0x31,BS_CONTRACT_INVALID_FACTS);wrong.available_facts=0x80000000u;Agree(wrong);
    wrong.missing_facts=BS_FACT_MAP;Agree(wrong);
    wrong=Event(0x3f,BS_CONTRACT_DENIED_BULLET);wrong.reserved=1;Agree(wrong);
    wrong=Event(0x31,BS_CONTRACT_ALLOWED);wrong.contract_revision=2;Agree(wrong);
    u32 seed=0x7156c4a1;
    const auto random=[&seed](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    for(unsigned i=0;i<1024;++i){auto e=Event(0x31,BS_CONTRACT_MISSING_MAP);switch(random()%9){
        case 0:e.message=random();break;case 1:e.decision=random()%8;break;case 2:e.reason=random()%23;break;
        case 3:e.flags=random()%32;break;case 4:e.missing_facts=random()&BS_FACT_SUPPORTED_MASK;break;
        case 5:e.available_facts=random();break;case 6:e.passed=random()%256;break;
        case 7:e.format_status=random()%8;break;default:e.contract_revision=random()%4;break;}Agree(e);}
    std::printf("contract event schema: %u checks PASS; producer/replay agree; revision 1 retained\n",checks);return 0;
}
