#pragma once
#include "native_member_identity.hpp"
#include <array>

namespace rf {
using RawMatchmakingAccessor=void* (*)();
using RawLocalUserAccessor=bool (*)(u64&);

struct CurrentRawSessionValues {
    struct Member {u64 identity=0;bool owner=false;};
    u64 lobby=0,host=0,local_identity=0;
    u32 source_serial=0,count=0;
    bool npc_gate_available=false,npc_gate_nonzero=false;
    std::array<Member,DEFENSE_PEERS> members{};
};

// Session+0x388 is the member lock. Cipher+0x388 is a separate field.








inline bool CopyCurrentRawSession(const NativeMemberIdentityMethods& m,RawMatchmakingAccessor matchmaking,void* session,
        void* selected,u64 sender,CurrentRawSessionValues& out,RawLocalUserAccessor local_user=nullptr) {
    out={};
    constexpr u64 VectorBegin=0x68,VectorEnd=0x70,Serial=0x328,Lock=0x388,Lobby=0x3f8;
    // Session+0x68 is an array of member slots, not a host index.
    
    
    
    constexpr u64 MemberWrapper=0x68,MemberIdentity=0xc8,OwnerSlot=0x118;
    constexpr u64 Limit=0x00007fffffffffffULL;
    if(!session || !selected || !sender || !matchmaking || !m.read || !m.enter || !m.leave)return false;
    const auto base=reinterpret_cast<u64>(session);
    if(base<0x10000 || base>Limit-Lobby-8)return false;
    auto read=[&](u64 address,void* to,u32 bytes) {
        return address>=0x10000 && address<=Limit-bytes && m.read(nullptr,address,to,bytes)!=0;
    };
    if(!CheckNativeIdentityLock(m,reinterpret_cast<void*>(base+Lock)))return false;
    
    bool entered=false,ok=false;
    __try {
        m.enter(reinterpret_cast<void*>(base+Lock),0xffffffffu);entered=true;
        CurrentRawSessionValues candidate{};
        std::array<u64,DEFENSE_PEERS> pointers{};
        u64 begin=0,end=0;
        if(read(base+VectorBegin,&begin,8) && read(base+VectorEnd,&end,8) &&
           read(base+Lobby,&candidate.lobby,8) && candidate.lobby &&
           read(base+Serial,&candidate.source_serial,4) && end>=begin &&
           (end-begin)%8==0 && (end-begin)/8>0 && (end-begin)/8<=DEFENSE_PEERS) {
            candidate.count=static_cast<u32>((end-begin)/8);
            
            
            auto* service=matchmaking();u64 owner_method=0,owner=0,borrowed_table=0;
            if(!ReadNativeVirtualTarget(m.read,m.steam_check,service,OwnerSlot,owner_method,&borrowed_table))return false;
            const auto get_owner=reinterpret_cast<u64*(*)(void*,u64*,u64)>(owner_method);
            get_owner(service,&owner,candidate.lobby);
            if(!owner)return false;
            bool found=false,owner_found=false,complete=true;
            for(u32 i=0;i<candidate.count && complete;++i) {
                u64 member=0,reported=0,value=0;
                if(!read(begin+static_cast<u64>(i)*8,&member,8) || member<0x10000 ||
                   member>Limit-MemberIdentity-8 ||
                   !CopyRetainedNativeMemberIdentity(m,reinterpret_cast<void*>(member+MemberWrapper),value) ||
                   !read(member+MemberIdentity,&reported,8) || value!=reported) {complete=false;break;}
                for(u32 j=0;j<i;++j)if(pointers[j]==member || candidate.members[j].identity==value)complete=false;
                pointers[i]=member;candidate.members[i]={value,value==owner};
                if(value==owner)owner_found=true;
                if(member==reinterpret_cast<u64>(selected))found=value==sender;
            }
            
            
            u64 local=0;
            if(local_user && local_user(local))candidate.local_identity=local;
            
            
            
            const bool owner_resolved=owner_found || (candidate.local_identity && candidate.local_identity==owner);
            u64 check_begin=0,check_end=0,check_lobby=0,check_owner=0;u32 check_serial=0;
            u64 check_method=0;
            if(!ReadNativeVirtualTarget(m.read,m.steam_check,service,OwnerSlot,check_method,&borrowed_table) ||
               check_method!=owner_method)return false;
            get_owner(service,&check_owner,candidate.lobby);
            
            if(complete && found && owner_resolved && check_owner==owner && read(base+VectorBegin,&check_begin,8) && check_begin==begin &&
               read(base+VectorEnd,&check_end,8) && check_end==end && read(base+Lobby,&check_lobby,8) &&
               check_lobby==candidate.lobby && read(base+Serial,&check_serial,4) && check_serial==candidate.source_serial) {
                
                
                
                for(u32 i=0;i<candidate.count && complete;++i) {
                    u64 member=0,reported=0,value=0;
                    if(!read(begin+static_cast<u64>(i)*8,&member,8) || member!=pointers[i] ||
                       !read(member+MemberIdentity,&reported,8) || reported!=candidate.members[i].identity ||
                       !CopyRetainedNativeMemberIdentity(m,reinterpret_cast<void*>(member+MemberWrapper),value) ||
                       value!=candidate.members[i].identity)complete=false;
                }
                
                
                if(complete && read(base+VectorBegin,&check_begin,8) && check_begin==begin &&
                   read(base+VectorEnd,&check_end,8) && check_end==end && read(base+Lobby,&check_lobby,8) &&
                   check_lobby==candidate.lobby && read(base+Serial,&check_serial,4) && check_serial==candidate.source_serial) {
                    candidate.host=owner;out=candidate;ok=true;
                }
            }
        }
    } __finally {if(entered)m.leave(reinterpret_cast<void*>(base+Lock));}
    return ok;
}
}
