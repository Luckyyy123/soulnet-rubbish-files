#pragma once
#include "rf/native_npc04_targets.hpp"
#include "rf/npc_batch_parser.h"

namespace rf {


struct NativeNpcPolicyValues {
    BsDefenseFacts targets{};
    NativeNpcProtectedTargetValues protected_targets{};
    std::array<u32,64> types{};
    std::array<u32,3> coop_types{};
    bool targets_complete=false,player_group=false,gate_known=false,gate_nonzero=false,coop_complete=false;
};
inline NativeNpcPolicyValues CopyNativeNpcPolicyValues(GuardedRead read,void* context,
        u64 world_cell,u64 gate_cell,const u32* protected_ids,u32 protected_count,
        u32 message,const u8* payload,u32 length,bool local_host) noexcept {
    NativeNpcPolicyValues out{};
    if(!read || !payload)return out;
    if(message!=0x15 && (!local_host || (message!=4 && message!=0x46)))return out;
    std::array<u16,64> requested{};u32 count=0;
    if(message==4) {
        if(length>0xe0)return out;
        for(u32 i=0;i<length/0x1c;++i)std::memcpy(&requested[count++],payload+i*0x1c,2);
    } else if(message==0x15) {
        if(length!=0xc0)return out;
        std::memcpy(&requested[count++],payload,2);
    } else {
        npc::NpcBatch batch{};
        if(npc::DecodeNpcBatch(payload,length,batch).status!=npc::ParseStatus::Ok)return out;
        for(u32 i=0;i<batch.count;++i)requested[count++]=static_cast<u16>(batch.records[i].target_id);
    }
    constexpr u64 Limit=0x00007fffffffffffULL,FirstType=0x1afc,Stride=0x98;
    auto at=[&](u64 base,u64 offset,void* value,u32 bytes) {
        return base>=0x10000 && offset<=Limit && base<=Limit-offset &&
            base+offset<=Limit-bytes && read(context,base+offset,value,bytes)!=0;
    };
    u64 gate=0,after=0;
    out.gate_known=at(gate_cell,0,&gate,8);
    out.targets_complete=CopyNativeNpcTargetValues(read,context,world_cell,requested.data(),count,
        protected_ids,protected_count,out.targets,&out.types,&out.protected_targets,
        message==0x15?&out.player_group:nullptr);
    if(out.gate_known) {
        out.gate_nonzero=gate!=0;
        out.coop_complete=!gate;
        if(gate && message!=4) {
            out.coop_complete=true;
            for(u32 i=0;i<out.coop_types.size();++i)
                if(!at(gate,FirstType+static_cast<u64>(i)*Stride,&out.coop_types[i],4))out.coop_complete=false;
            for(u32 i=0;i<out.coop_types.size();++i) {
                u32 check=0;
                if(!at(gate,FirstType+static_cast<u64>(i)*Stride,&check,4) || check!=out.coop_types[i])out.coop_complete=false;
            }
        }
        if(!at(gate_cell,0,&after,8) || after!=gate) {
            out.gate_known=false;out.coop_complete=false;
        }
    }
    if(out.targets_complete && out.coop_complete && out.gate_nonzero)
        for(u32 i=0;i<out.targets.target_count;++i)
            for(u32 type:out.coop_types)
                if(out.types[i]==type && out.targets.targets[i].state.exists && !out.targets.targets[i].state.is_player)
                    out.targets.targets[i].state.is_coop_npc=1;
    return out;
}



inline bool ApplyNativeNpcPolicyValues(const NativeNpcPolicyValues& value,u32 message,u64 host,u64 local,
        u32 role,const u8* permissions,u32 permission_count,BsDefenseFacts& facts) noexcept {
    if(!host || !local || !permissions)return false;
    const bool is_host=host==local,allowed=role<permission_count && permissions[role]!=0;
    facts.size=sizeof(facts);facts.version=1;facts.host_id=host;
    facts.available|=BS_FACT_NPC_HOST_ROLE|BS_FACT_NPC_ROLE_PERMISSION;
    facts.npc_is_host=is_host?1u:0u;facts.npc_role_allowed=allowed?1u:0u;
    if(value.gate_known) {
        facts.available|=BS_FACT_NPC_NATIVE_GATE;
        facts.npc_coop_exists=value.gate_nonzero?1u:0u;
    }
    bool protected_hit=false;
    for(u32 i=0;i<value.targets.target_count;++i) {
        const auto& t=value.targets.targets[i].state;
        if(t.exists && !t.is_player && t.is_protected)protected_hit=true;
    }
    if(message==4 && value.targets_complete && value.gate_known) {
        facts.available|=BS_FACT_NPC;facts.target_count=value.targets.target_count;
        std::memcpy(facts.targets,value.targets.targets,sizeof(facts.targets));
    }
    if(message==0x46 && value.targets_complete && (!protected_hit || !allowed || value.coop_complete)) {
        facts.available|=BS_FACT_NPC;facts.target_count=value.targets.target_count;
        std::memcpy(facts.targets,value.targets.targets,sizeof(facts.targets));
    }
    if(message==0x15 && value.targets_complete && value.targets.target_count==1) {
        const auto& t=value.targets.targets[0].state;
        if(!t.exists || t.is_player || !is_host || !t.is_protected || !allowed || value.coop_complete) {
            facts.available|=BS_FACT_DAMAGE;
            facts.damage={t.exists,t.is_player,is_host?1u:0u,t.is_protected,allowed?1u:0u,
                value.gate_nonzero?1u:0u,t.is_coop_npc};
        }
    }
    
    if(is_host && value.protected_targets.count) {
        if(message==4 && allowed && value.gate_known && !value.gate_nonzero)return true;
        if(message==0x46) {
            if(!allowed)return true;
            if(value.coop_complete)for(u32 i=0;i<value.protected_targets.count;++i) {
                bool match=false;
                if(value.gate_nonzero)for(u32 type:value.coop_types)
                    if(type==value.protected_targets.targets[i].type)match=true;
                if(!match)return true;
            }
        }
    }
    return false;
}
}
