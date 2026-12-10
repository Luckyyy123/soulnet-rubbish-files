#pragma once
#include "rf/defense_kernel.h"
#include <array>
#include <cstring>
namespace rf {

struct NativeNpcProtectedTargetValues {
    struct Target { u16 sid=0;u32 type=0; };
    std::array<Target,64> targets{};
    u32 count=0;
};


inline bool CopyNativeNpcTargetValues(GuardedRead read,void* context,u64 world_cell,
        const u16* requested,u32 requested_count,const u32* protected_ids,u32 protected_count,BsDefenseFacts& out,
        std::array<u32,64>* npc_types=nullptr,NativeNpcProtectedTargetValues* protected_targets=nullptr,
        bool* player_group_match=nullptr) noexcept {
    constexpr u64 Limit=0x00007fffffffffffULL;
    constexpr u32 MaxTargets=64;
    constexpr u32 MaxPlayerSlots=6; 
    if(protected_targets)*protected_targets={};
    
    if(player_group_match)*player_group_match=false;
    if(!read || !world_cell || !requested || requested_count>MaxTargets || !protected_ids || protected_count>64)return false;
    struct Observation {
        std::array<u64,8> addresses{}; 
        std::array<u32,5> values{};    
        bool world_observed=false,group_observed=false;
        bool operator==(const Observation& b)const{return addresses==b.addresses && values==b.values &&
            world_observed==b.world_observed && group_observed==b.group_observed;}
    };
    auto at=[&](u64 base,u64 offset,void* value,u32 bytes) {
        return base>=0x10000 && offset<=Limit && base<=Limit-offset &&
            base+offset<=Limit-bytes && read(context,base+offset,value,bytes)!=0;
    };
    auto observe=[&](u16 sid,Observation& o) {
        if(sid==0xffff)return true; 
        auto& a=o.addresses;auto& v=o.values;
        if(!at(world_cell,0,&a[0],8))return false;
        o.world_observed=true;
        if(!a[0])return true; 
        if(!at(a[0],8,&a[1],8) || !a[1] || !at(a[1],0x18,&v[3],4))return false;
        o.group_observed=true;
        const u32 kind=sid>>11,index=sid&0x7ff;
        if(kind==v[3]) {
            // World+0x38 holds the count. Target slots are 0x38 bytes each.
            
            if(!at(a[0],0x38,&v[4],4) || v[4]>MaxPlayerSlots)return false;
            if(!v[4])return true;
            if(!at(a[0],0x40,&a[2],8) || !a[2])return false;
            bool incomplete=false;
            for(u32 i=0;i<v[4];++i) {
                u64 actor=0,data=0;u32 online=0;
                if(!at(a[2],static_cast<u64>(i)*0x38,&actor,8)){incomplete=true;continue;}
                if(!actor)continue;
                
                
                if(!at(actor,0x1fa0,&data,8) || !data){incomplete=true;continue;}
                if(!at(data,0x10,&online,4)){incomplete=true;continue;}
                if(online==index){a[4]=actor;a[5]=data;v[0]=v[1]=1;break;}
            }
            
            if(!v[0] && incomplete)return false;
        } else {
            if(!at(a[0],0x518+static_cast<u64>(kind)*8,&a[2],8))return false;
            if(a[2]) {
                if(!at(a[2],0,&v[4],4))return false;
                if(index<v[4]) {
                    if(!at(a[2],8,&a[3],8) || !a[3] ||
                       !at(a[3],static_cast<u64>(index)*0x38,&a[4],8))return false;
                    if(a[4]) {
                        if(!at(a[4],8,&v[2],4))return false;
                        v[0]=1;
                    }
                }
            }
        }
        return true;
    };
    std::array<u16,MaxTargets> sids{};u32 count=0;
    for(u32 i=0;i<requested_count;++i) {
        const u16 sid=requested[i];bool duplicate=false;
        for(u32 j=0;j<count;++j)if(sids[j]==sid)duplicate=true;
        if(!duplicate)sids[count++]=sid;
    }
    std::array<Observation,MaxTargets> first{},second{};
    u64 initial_world=0,final_world=0;
    bool needs_world=false;for(u32 i=0;i<count;++i)if(sids[i]!=0xffff)needs_world=true;
    if(needs_world && !at(world_cell,0,&initial_world,8))return false;
    std::array<bool,MaxTargets> first_ok{},stable{};bool complete=true;
    for(u32 i=0;i<count;++i) {
        first_ok[i]=observe(sids[i],first[i]);
        if(!first_ok[i]){complete=false;if(!protected_targets && !player_group_match)return false;}
    }
    for(u32 i=0;i<count;++i) {
        const bool second_ok=observe(sids[i],second[i]);
        stable[i]=first_ok[i] && second_ok && first[i]==second[i];
        if(!stable[i]){complete=false;if(!protected_targets && !player_group_match)return false;}
    }
    if(needs_world) {
        if(!at(world_cell,0,&final_world,8) || final_world!=initial_world)return false;
        
        
        for(u32 i=0;i<count;++i)if(sids[i]!=0xffff &&
            ((first[i].world_observed && first[i].addresses[0]!=initial_world) ||
             (second[i].world_observed && second[i].addresses[0]!=initial_world)))return false;
    }
    if(player_group_match && requested_count==1 && count==1 && sids[0]!=0xffff) {
        const auto& a=first[0];const auto& b=second[0];
        
        
        *player_group_match=a.group_observed && b.group_observed &&
            a.addresses[1]==b.addresses[1] && a.values[3]==b.values[3] &&
            static_cast<u32>(sids[0]>>11)==a.values[3];
    }
    if(protected_targets) {
        NativeNpcProtectedTargetValues observed{};
        for(u32 i=0;i<count;++i) {
            const auto& v=first[i].values;
            if(!stable[i] || !v[0] || v[1])continue;
            for(u32 j=0;j<protected_count;++j)if(v[2]==protected_ids[j]) {
                observed.targets[observed.count++]={sids[i],v[2]};break;
            }
        }
        
        *protected_targets=observed;
    }
    if(!complete)return false;
    
    std::array<BsDefenseTarget,64> targets{};
    for(u32 i=0;i<count;++i) {
        auto& t=targets[i];const auto& v=first[i].values;
        t.sid=sids[i];t.state.exists=v[0];t.state.is_player=v[1];
        if(v[0] && !v[1])for(u32 j=0;j<protected_count;++j)
            if(v[2]==protected_ids[j]){t.state.is_protected=1;break;}
    }
    if(npc_types){*npc_types={};for(u32 i=0;i<count;++i)(*npc_types)[i]=first[i].values[2];}
    out.target_count=count;std::memcpy(out.targets,targets.data(),sizeof(out.targets));return true;
}
inline bool CopyNativeNpc04Targets(GuardedRead read,void* context,u64 world_cell,
        const u8* payload,u32 length,const u32* protected_ids,u32 protected_count,BsDefenseFacts& out) noexcept {
    if(!payload || length>0xe0)return false;
    std::array<u16,8> sids{};
    for(u32 i=0;i<length/0x1c;++i)std::memcpy(&sids[i],payload+i*0x1c,2);
    return CopyNativeNpcTargetValues(read,context,world_cell,sids.data(),length/0x1c,protected_ids,protected_count,out);
}
}
