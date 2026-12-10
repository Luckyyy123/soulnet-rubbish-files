#pragma once
#include "current_raw_session.hpp"
#include "steam_lobby_source.hpp"
namespace rf {
struct SteamLobbyMembers {
    u64 lobby=0,local_identity=0,host=0;
    u32 count=0;
    std::array<u64,DEFENSE_PEERS> identities{};
};
// Cache the Steam lobby owner for context+0x38.


inline bool CopySteamLobbyOwner(void* service,u64 lobby,GuardedRead read,u64& out,
        NativeVirtualCheck check=nullptr,u64* borrowed_table=nullptr) noexcept {
    out=0;
    if(!service || !lobby || !read)return false;
    u64 method=0,value=0;
    __try {
        if(!ReadNativeVirtualTarget(read,check,service,0x118,method,borrowed_table))return false;
        reinterpret_cast<u64*(*)(void*,u64*,u64)>(method)(service,&value,lobby);
        if(!value)return false;
        out=value;return true;
    } __except(1) {out=0;return false;}
}
// Matchmaking vtable slots +0x88 and +0x90 enumerate lobby members.

inline bool CopySteamLobbyMembers(const SteamLobbyEnter& event,RawMatchmakingAccessor accessor,
        RawLocalUserAccessor local_user,GuardedRead read,SteamLobbyMembers& out,NativeVirtualCheck check=nullptr) {
    out={};
    if(event.response!=1 || !event.lobby || !accessor || !local_user || !read)return false;
    u64 local=0;if(!local_user(local) || !local)return false;
    auto* service=accessor();
    u64 count_method=0,borrowed_table=0;
    if(!ReadNativeVirtualTarget(read,check,service,0x88,count_method,&borrowed_table))return false;
    const auto count=reinterpret_cast<int(*)(void*,u64)>(count_method)(service,event.lobby);
    if(count<0 || count>DEFENSE_PEERS)return false;
    SteamLobbyMembers candidate{};candidate.lobby=event.lobby;candidate.local_identity=local;
    
    (void)CopySteamLobbyOwner(service,event.lobby,read,candidate.host,check,&borrowed_table);
    u64 member_method=0;
    for(int i=0;i<count;++i) {
        u64 identity=0,method=0;
        if(!ReadNativeVirtualTarget(read,check,service,0x90,method,&borrowed_table) ||
           (member_method && member_method!=method))return false;
        member_method=method;
        reinterpret_cast<u64*(*)(void*,u64*,u64,int)>(method)(service,&identity,event.lobby,i);
        
        if(identity && identity!=local)candidate.identities[candidate.count++]=identity;
    }
    out=candidate;return true;
}
}
