#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/message_contracts.hpp"
#include "rf/contract_event_validation.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rf {int FrozenInspectDefensePayload(ConnectionState*,u32,u8*,u32,const BsDefenseFacts*) noexcept;}
namespace {
constexpr std::size_t MaximumInput=65536,MaximumSteps=8,StepHeader=10;
constexpr u32 Messages[]{0x31,0x3f,0x40,0x46};
[[noreturn]] void Fail(const char* why,u32 message) {
    std::fprintf(stderr,"owned policy fuzz invariant: %s (message=%u)\n",why,message);
    std::abort();
}
void Require(bool value,const char* why,u32 message){if(!value)Fail(why,message);}
u32 Le32(const u8* p) noexcept {return u32{p[0]}|(u32{p[1]}<<8)|(u32{p[2]}<<16)|(u32{p[3]}<<24);}
BsDefenseFacts Facts(const u8* header,bool& present) {
    BsDefenseFacts facts{};facts.size=sizeof(facts);facts.version=1;facts.host_id=1;
    present=true;
    switch(header[1]&7) {
    case 0:present=false;break;
    case 1:facts.available=BS_FACT_MAP;break;
    case 2:facts.available=BS_FACT_NPC_HOST_ROLE;break;
    case 3:facts.available=BS_FACT_NPC;break;
    case 4:facts.available=0x80000000u;break;
    case 5:break;
    case 6:facts.available=BS_FACT_MAP|BS_FACT_NPC;break;
    case 7:facts.available=BS_FACT_MAP|BS_FACT_NPC_HOST_ROLE;break;
    }
    facts.map.is_host=header[2]&1;facts.map.valid=(header[2]>>1)&1;facts.map.area=header[3];
    facts.npc_is_host=header[2]&1;facts.npc_role_allowed=(header[2]>>2)&1;facts.npc_coop_exists=(header[2]>>3)&1;
    if(header[2]&0x10)facts.version=2;
    if(header[2]&0x20)facts.size=sizeof(facts)-1;
    if(header[2]&0x40)facts.map.valid=2;
    if(header[2]&0x80)facts.npc_role_allowed=2;
    facts.target_count=(header[4]>>4)&3;
    for(u32 i=0;i<facts.target_count;++i) {
        auto& target=facts.targets[i];target.sid=(u32{header[5]}|(u32{header[6]}<<8))+i;
        target.state={static_cast<u32>(header[4]&1),static_cast<u32>((header[4]>>1)&1),
            static_cast<u32>((header[4]>>2)&1),static_cast<u32>((header[4]>>3)&1)};
    }
    if((header[4]&0x40) && facts.target_count>1)facts.targets[1].sid=facts.targets[0].sid;
    if(header[4]&0x80)facts.target_count=65; 
    return facts;
}
BsContractEvent Event(u32 message,u32 length,const BsContractDecision& d) {
    return {1,1,message,length,d.decision,d.reason,d.checks,d.passed,d.missing_facts,
        d.flags,d.available_facts,d.format_status,d.contract_revision,d.reserved};
}
}
extern "C" int LLVMFuzzerInitialize(int*,char***) {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);return 0;
}
extern "C" int LLVMFuzzerTestOneInput(const u8* data,std::size_t size) {
    if(size<9 || size>MaximumInput || std::memcmp(data,"BSF1",4))return 0;
    const std::size_t steps=1+(data[4]%(MaximumSteps));
    ConnectionState current{},frozen{};current.profile.flags=Le32(data+5);frozen=current;
    std::size_t cursor=9;
    for(std::size_t step=0;step<steps && size-cursor>=StepHeader;++step) {
        const auto* header=data+cursor;cursor+=StepHeader;
        const u32 message=Messages[header[0]&3];
        const auto requested=std::size_t{header[7]}|(std::size_t{header[8]}<<8);
        const auto length=(std::min)(requested,size-cursor);
        const auto* body=data+cursor;cursor+=length;
        std::vector<u8> original(body,body+length),new_bytes=original,old_bytes=original,detail_bytes=original,repeat_bytes=original;
        current.active=frozen.active=header[9]&1;
        const auto before=current;auto detail_peer=before,repeat_peer=before;
        bool present=false;auto facts=Facts(header,present);const auto before_facts=facts;
        const auto* fact_values=present?&facts:nullptr;
        const bool null_buffer=(header[9]&2)!=0;
        const bool null_peer=(header[9]&4)!=0;
        auto* new_peer=null_peer?nullptr:&current;auto* old_peer=null_peer?nullptr:&frozen;
        auto* explanation_peer=null_peer?nullptr:&detail_peer;auto* repeated_peer=null_peer?nullptr:&repeat_peer;
        auto buffer=[&](std::vector<u8>& bytes){return null_buffer?nullptr:bytes.data();};
        const auto bytes_count=static_cast<u32>(length);
        const auto legacy=rf::FrozenInspectDefensePayload(old_peer,message,buffer(old_bytes),bytes_count,fact_values);
        const auto actual=rf::InspectDefensePayload(new_peer,message,buffer(new_bytes),bytes_count,fact_values);
        BsContractDecision explanation{},repeated{};
        Require(rf::TryInspectMessageContract(explanation_peer,message,buffer(detail_bytes),bytes_count,fact_values,explanation),"pilot dispatch",message);
        Require(rf::TryInspectMessageContract(repeated_peer,message,buffer(repeat_bytes),bytes_count,fact_values,repeated),"repeat dispatch",message);
        Require(actual==legacy && explanation.decision==static_cast<u32>(legacy),"frozen return parity",message);
        Require(!std::memcmp(&current,&frozen,sizeof(current)) && !std::memcmp(&current,&detail_peer,sizeof(current)),"full owned state parity",message);
        Require(!std::memcmp(&explanation,&repeated,sizeof(explanation)) && !std::memcmp(&detail_peer,&repeat_peer,sizeof(detail_peer)),"determinism",message);
        Require(original==new_bytes && original==old_bytes && original==detail_bytes && original==repeat_bytes,"input immutability",message);
        Require(!std::memcmp(&facts,&before_facts,sizeof(facts)),"facts immutability",message);
        const auto changed=before.profile.flags^current.profile.flags;
        Require((changed&~u32{0x100000})==0,"bounded state effect",message);
        Require((explanation.flags&BS_CONTRACT_PEER_FLAG_CHANGED)!=0?changed!=0:changed==0,"effect explanation",message);
        Require(rf::ValidateContractEventV1(Event(message,bytes_count,explanation))==rf::ContractEventIssue::None,"writer-reader contract agreement",message);
    }
    return 0;
}
