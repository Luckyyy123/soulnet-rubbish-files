#include "rf/message_contracts.hpp"
#include "rf/cheat_reasons.hpp"
#include "rf/item_packet_guard.hpp"
#include "rf/npc_batch_parser.h"
#include "rf/rf_live_params.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include "static_tables.inc"

namespace rf {
namespace {
constexpr u32 BlockedRemoteAnriEvent=13705644;
constexpr BsMessageContract Legacy(u32 message) noexcept {
    return {sizeof(BsMessageContract),1,message,BS_CONTRACT_REVISION,
        BS_CONTRACT_LEGACY_ONLY,BS_CONTRACT_OTHER,BS_CONTRACT_LEGACY_FORMAT,BS_CONTRACT_SCOPE_UNSPECIFIED,
        0,BS_CONTRACT_MAX_PAYLOAD,0,BS_CONTRACT_KEEP_LEGACY,BS_CONTRACT_STATE_EFFECT_UNSPECIFIED,{0,0,0}};
}
constexpr BsMessageContract Pilot(u32 message,u32 family,u32 format,u32 scope,
    u32 minimum,u32 maximum,u32 potential,u32 effects=BS_CONTRACT_NO_STATE_EFFECT,
    u32 missing_policy=BS_CONTRACT_REPORT_UNCOVERED) noexcept {
    return {sizeof(BsMessageContract),1,message,BS_CONTRACT_REVISION,
        BS_CONTRACT_EXPLAINED,family,format,scope,minimum,maximum,potential,
        missing_policy,effects,{0,0,0}};
}
constexpr std::array<BsMessageContract,23> Contracts{{
    Legacy(1),Legacy(4),Legacy(8),Legacy(0xb),Legacy(0xc),Legacy(0xe),Legacy(0x12),Legacy(0x13),
    Legacy(0x14),Legacy(0x15),Legacy(0x18),Legacy(0x1c),Legacy(0x1f),Legacy(0x24),Legacy(0x27),
    Legacy(items::Message),
    Pilot(0x31,BS_CONTRACT_EVENT_ROUTE,BS_CONTRACT_SELF_SIZED,BS_CONTRACT_WORLD_EVENT,
        0x19,BS_CONTRACT_MAX_PAYLOAD,BS_FACT_MAP),
    Legacy(0x3d),
    Pilot(0x3f,BS_CONTRACT_BULLET_LIST,BS_CONTRACT_COUNTED_FIXED,BS_CONTRACT_PROJECTILES,
        1,1+127*0xd0,0,BS_CONTRACT_MAY_MARK_DENIED_BULLET,BS_CONTRACT_NO_FACTS_REQUIRED),
    Pilot(0x40,BS_CONTRACT_BULLET_LIST,BS_CONTRACT_COUNTED_FIXED,BS_CONTRACT_PROJECTILES,
        1,1+127*0x100,0,BS_CONTRACT_MAY_MARK_DENIED_BULLET,BS_CONTRACT_NO_FACTS_REQUIRED),
    
    
    Pilot(0x46,BS_CONTRACT_NPC_LIST,BS_CONTRACT_NPC_VARIABLE,BS_CONTRACT_NPC_TARGETS,
        5,BS_CONTRACT_MAX_PAYLOAD,BS_FACT_NPC|BS_FACT_NPC_HOST_ROLE),
    Legacy(0x48),Legacy(0x49)
}};
template<class T>T Load(const u8* bytes,u32 offset) noexcept {
    T value{};std::memcpy(&value,bytes+offset,sizeof(value));return value;
}
void Visit(BsContractDecision& trace,u32 check,bool passed) noexcept {
    trace.checks|=check;if(passed)trace.passed|=check;
}
void Finish(BsContractDecision& trace,int decision,u32 reason) noexcept {
    trace.decision=static_cast<u32>(decision);trace.reason=reason;
}

void EventContract(const u8* bytes,u32 length,const BsDefenseFacts* facts,BsContractDecision& trace) noexcept {
    Visit(trace,BS_CONTRACT_CHECK_LENGTH,length>=0x19);
    if(length<0x19){Finish(trace,BS_DROP,BS_CONTRACT_BAD_LENGTH);return;}
    Visit(trace,BS_CONTRACT_CHECK_FORMAT,false);
    if(Load<u16>(bytes,0)){Finish(trace,BS_DROP,BS_CONTRACT_BAD_MARKER);return;}
    
    if(Load<u32>(bytes,4)!=length-0x18){Finish(trace,BS_DROP,BS_CONTRACT_BAD_DECLARED_LENGTH);return;}
    trace.passed|=BS_CONTRACT_CHECK_FORMAT;
    Visit(trace,BS_CONTRACT_CHECK_VALUES,false);
    const auto id=Load<u32>(bytes,8);
    if(id==BlockedRemoteAnriEvent){Finish(trace,BS_DROP,BS_CONTRACT_BLOCKED_EVENT);return;}
    trace.passed|=BS_CONTRACT_CHECK_VALUES;
    Visit(trace,BS_CONTRACT_CHECK_FACTS,false);
    
    if(!facts || !(facts->available&BS_FACT_MAP)) {
        trace.missing_facts=BS_FACT_MAP;Finish(trace,BS_UNCOVERED,BS_CONTRACT_MISSING_MAP);return;
    }
    trace.passed|=BS_CONTRACT_CHECK_FACTS;
    Visit(trace,BS_CONTRACT_CHECK_ROLE_BRANCH,true);
    if(!facts->map.is_host){Finish(trace,BS_ALLOW,BS_CONTRACT_NON_HOST);return;}
    Visit(trace,BS_CONTRACT_CHECK_TARGETS,false);
    if(!facts->map.valid){Finish(trace,BS_DROP,BS_CONTRACT_INVALID_MAP);return;}
    for(const auto& rule:rf_map_events)if(rule.area==facts->map.area && rule.id==id) {
        const auto mode=Load<u16>(bytes,2);const auto n=Load<u32>(bytes,4);
        if((mode==1 && n==8)||(mode==2 && n==12)) {
            trace.passed|=BS_CONTRACT_CHECK_TARGETS;Finish(trace,BS_ALLOW,BS_CONTRACT_ALLOWED);
        }else Finish(trace,BS_DROP,BS_CONTRACT_MAP_MODE_MISMATCH);
        return;
    }
    Finish(trace,BS_DROP,BS_CONTRACT_MAP_ROUTE_UNKNOWN);
}

void BulletContract(ConnectionState* peer,const u8* bytes,u32 length,u32 stride, std::uintptr_t repository_slot,
    BsContractDecision& trace) noexcept {
    
    
    Visit(trace,BS_CONTRACT_CHECK_LENGTH,length>=1 && length<=stride*128+1);
    if(length<1 || length>stride*128+1){Finish(trace,BS_DROP,BS_CONTRACT_BAD_LENGTH);return;}
    Visit(trace,BS_CONTRACT_CHECK_FORMAT,false);
    const u32 count=Load<u8>(bytes,0);
    if(count>=128 || length!=1+count*stride) {
        Finish(trace,BS_DROP,BS_CONTRACT_BULLET_COUNT_MISMATCH);return;
    }
    trace.passed|=BS_CONTRACT_CHECK_FORMAT;
    Visit(trace,BS_CONTRACT_CHECK_VALUES,false);
    for(u32 i=0;i<count;++i) {
        const auto id=Load<u32>(bytes,i*stride+0xa9);
        for(const auto denied:rf_denied_bullets)if(id==denied) {
            
            if(peer && peer->active) {
                const auto before=peer->profile.flags;MarkCheating(peer->profile,BS_CHEAT_FORBIDDEN_BULLET);
                if(before!=peer->profile.flags)trace.flags|=BS_CONTRACT_PEER_FLAG_CHANGED;
            }
            Finish(trace,BS_DROP,BS_CONTRACT_DENIED_BULLET);return;
        }
        
        
    }
    if(stride==0xd0)for(u32 i=0;i<count;++i) {
        const auto* record=bytes+1+i*stride;
        const int bullet_id=Load<int>(record,0xa8);
        const int spell_id=Load<int>(record,0xa0);
        
        if(rf::LoadedMismatch(repository_slot,bullet_id,spell_id) &&
           rf::LoadedMismatch(repository_slot,bullet_id,spell_id)){
            Finish(trace,BS_DROP,BS_CONTRACT_RF_SPELL_BULLET);return;
        }
    }
    trace.passed|=BS_CONTRACT_CHECK_VALUES;Finish(trace,BS_ALLOW,BS_CONTRACT_ALLOWED);
}
void NpcContract(const u8* bytes,u32 length,const BsDefenseFacts* facts,BsContractDecision& trace) noexcept {
    Visit(trace,BS_CONTRACT_CHECK_LENGTH,length>4);
    Visit(trace,BS_CONTRACT_CHECK_FORMAT,false);
    npc::NpcBatch batch{};const auto parsed=npc::DecodeNpcBatch(bytes,length,batch);
    trace.format_status=static_cast<u32>(parsed.status);
    if(parsed.status!=npc::ParseStatus::Ok){Finish(trace,BS_DROP,BS_CONTRACT_NPC_STRUCTURE_INVALID);return;}
    trace.passed|=BS_CONTRACT_CHECK_FORMAT;
    if(parsed.trailing)trace.flags|=BS_CONTRACT_TRAILING_BYTES;
    
    
    (void)npc::InspectNpcBatchValuesDetailed(bytes,length,facts,&trace);
}
}

const BsMessageContract* FindMessageContract(u32 message) noexcept {
    for(const auto& contract:Contracts)if(contract.message==message)return &contract;
    return nullptr;
}
std::size_t MessageContractCount() noexcept {return Contracts.size();}
const BsMessageContract* MessageContractAt(std::size_t index) noexcept {
    return index<Contracts.size()?&Contracts[index]:nullptr;
}
const char* ContractReasonName(u32 reason) noexcept {
    constexpr const char* Names[]{"none","allowed","invalid_buffer","invalid_facts","bad_length",
        "bad_marker","bad_declared_length","blocked_event","missing_map","non_host","invalid_map",
        "map_route_unknown","map_mode_mismatch","bullet_count_mismatch","denied_bullet",
        "npc_structure_invalid","missing_npc_role","missing_npc_targets","protected_npc","rf_spell_bullet"};
    static_assert(sizeof(Names)/sizeof(Names[0])==BS_CONTRACT_REASON_COUNT);
    return reason<BS_CONTRACT_REASON_COUNT?Names[reason]:"unknown";
}

bool TryInspectMessageContract(ConnectionState* peer,u32 message,u8* bytes,u32 length,
    const BsDefenseFacts* facts,BsContractDecision& output,std::uintptr_t repository_slot) noexcept {
    const auto* contract=FindMessageContract(message);
    if(!contract || contract->coverage!=BS_CONTRACT_EXPLAINED)return false;
    BsContractDecision trace{};trace.size=sizeof(trace);trace.version=1;
    trace.contract_revision=BS_CONTRACT_REVISION;trace.flags=BS_CONTRACT_EXISTING_POLICY;
    trace.available_facts=facts?facts->available:0;
    Visit(trace,BS_CONTRACT_CHECK_INPUT,false);
    
    if(!DefenseFactsValid(facts))Finish(trace,BS_ERROR,BS_CONTRACT_INVALID_FACTS);
    else if(length && !bytes)Finish(trace,BS_DROP,BS_CONTRACT_INVALID_BUFFER);
    else if(length>BS_CONTRACT_MAX_PAYLOAD)Finish(trace,BS_DROP,BS_CONTRACT_BAD_LENGTH);
    else {
        trace.passed|=BS_CONTRACT_CHECK_INPUT;
        switch(contract->family) {
        case BS_CONTRACT_EVENT_ROUTE:EventContract(bytes,length,facts,trace);break;
        case BS_CONTRACT_BULLET_LIST:BulletContract(peer,bytes,length,message==0x3f?0xd0:0x100,repository_slot?repository_slot:rf::CurrentRepositorySlot(),trace);break;
        case BS_CONTRACT_NPC_LIST:NpcContract(bytes,length,facts,trace);break;
        default:return false;
        }
    }
    output=trace;return true;
}
}
