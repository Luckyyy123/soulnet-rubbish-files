#pragma once
#include "rf/member_observations.hpp"
#include "rf/native_local_user.hpp"
#include <array>

namespace rf {
// Manual kicks target CHEATING flags. Failed attempts can be retried.
inline constexpr u32 FlaggedKickMask=0x100000u,KickAcceptedFlag=0x1000u,KickFailedFlag=0x2000u;
inline constexpr u32 KickManagerCellRva=0x4796260u,KickLeaveRva=0xdf8730u;
inline constexpr std::array<u8,11> OriginalHostKickPacket{{3,0x4e,0x58,0x52,0x56,5,0x84,0x2e,0,0,0}};
inline bool FlaggedKickEligible(u32 flags) noexcept {
    return (flags&1u) && (flags&FlaggedKickMask) && !(flags&KickAcceptedFlag);
}
class KickPressLatch final {
public:
    bool Poll(bool down,bool focused) noexcept {
        if(!focused){baseline_=true;previous_=false;return false;}
        if(baseline_){baseline_=false;previous_=down;return false;}
        const bool pressed=down && !previous_;previous_=down;return pressed;
    }
private:
    bool baseline_=true,previous_=false;
};
struct FlaggedKickTarget {
    u64 identity=0;
    MemberObservations::Ticket raw{},consume{};
};
struct FlaggedKickTargets {
    std::array<FlaggedKickTarget,DEFENSE_PEERS*2> values{};
    u32 count=0;
};

inline FlaggedKickTargets CollectFlaggedKickTargets(const MemberObservations& raw,const MemberObservations& consume) noexcept {
    FlaggedKickTargets out{};
    const auto append=[&](const MemberObservations& source,bool raw_source) {
        source.VisitJoined([&](u32,const MemberObservations::Row& row) noexcept {
            if(!row.active || !row.policy.active || !FlaggedKickEligible(row.policy.profile.flags))return;
            u32 index=0;for(;index<out.count;++index)if(out.values[index].identity==row.identity)break;
            if(index==out.count){if(out.count==out.values.size())return;out.values[out.count++].identity=row.identity;}
            auto ticket=source.Begin(row.identity);ticket.retained_source=true;
            if(!source.BindRetainedRow(ticket))return;
            (raw_source?out.values[index].raw:out.values[index].consume)=ticket;
        });
    };
    append(raw,true);append(consume,false);return out;
}
inline bool KickTargetCurrent(MemberObservations& raw,MemberObservations& consume,const FlaggedKickTarget& target) noexcept {
    const auto valid=[](MemberObservations& source,const MemberObservations::Ticket& ticket) {
        const auto* state=source.PolicyState(ticket);
        return state && FlaggedKickEligible(state->profile.flags);
    };
    return valid(raw,target.raw) || valid(consume,target.consume);
}
inline void MarkFlaggedKickResult(MemberObservations& raw,MemberObservations& consume,
                                  const FlaggedKickTarget& target,bool accepted) noexcept {
    const auto mark=[&](MemberObservations& source,const MemberObservations::Ticket& ticket) {
        if(auto* state=source.PolicyState(ticket))state->profile.flags|=accepted?KickAcceptedFlag:KickFailedFlag;
    };
    mark(raw,target.raw);mark(consume,target.consume);
}
struct KickLobbyValues {
    u64 lobby=0,local=0,host=0;
    u32 count=0;
    std::array<u64,DEFENSE_PEERS> members{};
    bool Contains(u64 identity) const noexcept {
        for(u32 i=0;i<count;++i)if(members[i]==identity)return true;
        return false;
    }
};
inline bool KickMethod(const NativeLocalUserMethods& m,void* object,u64 slot,u64& function,u64* borrowed_table=nullptr) {
    return ReadNativeVirtualTarget(m.read,m.check,object,slot,function,borrowed_table);
}
inline void* KickSteamInterface(const NativeLocalUserMethods& m,const char* version,int& user,int& pipe) {
    if(!m.user || !m.pipe || !m.factory || !m.read)return nullptr;
    user=m.user();pipe=m.pipe();if(!user || !pipe)return nullptr;
    void* client=m.factory("SteamClient020",nullptr);u64 get=0;
    if(!KickMethod(m,client,0x60,get))return nullptr;
    return reinterpret_cast<void*(*)(void*,int,int,const char*)>(get)(client,user,pipe,version);
}

inline bool ReadKickLobby(const NativeLocalUserMethods& m,u64 lobby,KickLobbyValues& out) {
    out={};if(!lobby)return false;
    KickLobbyValues value{};value.lobby=lobby;
    if(!CopyNativeLocalUser(m,value.local))return false;
    int user=0,pipe=0;void* service=KickSteamInterface(m,"SteamMatchMaking009",user,pipe);
    u64 owner=0,count=0,member=0,borrowed_table=0;
    if(!KickMethod(m,service,0x118,owner,&borrowed_table))return false;
    const auto get_owner=reinterpret_cast<u64*(*)(void*,u64*,u64)>(owner);
    get_owner(service,&value.host,lobby);if(!value.host)return false;
    if(!KickMethod(m,service,0x88,count,&borrowed_table))return false;
    const int members=reinterpret_cast<int(*)(void*,u64)>(count)(service,lobby);
    if(members<1 || members>DEFENSE_PEERS)return false;
    bool local_present=false;
    for(int i=0;i<members;++i) {
        u64 current_member=0;
        if(!KickMethod(m,service,0x90,current_member,&borrowed_table) ||
           (member && member!=current_member))return false;
        member=current_member;
        const auto get_member=reinterpret_cast<u64*(*)(void*,u64*,u64,int)>(member);
        u64 id=0;get_member(service,&id,lobby,i);if(!id)return false;
        for(u32 j=0;j<value.count;++j)if(value.members[j]==id)return false;
        value.members[value.count++]=id;local_present|=id==value.local;
    }
    u64 check=0,check_method=0;
    if(!KickMethod(m,service,0x118,check_method,&borrowed_table) || check_method!=owner)return false;
    get_owner(service,&check,lobby);
    if(!local_present || !value.Contains(value.host) || check!=value.host || m.user()!=user || m.pipe()!=pipe)return false;
    out=value;return true;
}
enum class HostKickResult {Unavailable,CalledFalse,CalledTrue};
inline HostKickResult SendOriginalHostKick(const NativeLocalUserMethods& m,u64 identity) {
    if(!identity)return HostKickResult::Unavailable;
    int user=0,pipe=0;void* service=KickSteamInterface(m,"SteamNetworking005",user,pipe);u64 send=0;
    if(!KickMethod(m,service,0,send) || m.user()!=user || m.pipe()!=pipe)return HostKickResult::Unavailable;
    
    const bool result=reinterpret_cast<bool(*)(void*,u64,const void*,u32,int,int)>(send)
        (service,identity,OriginalHostKickPacket.data(),static_cast<u32>(OriginalHostKickPacket.size()),2,0);
    return result?HostKickResult::CalledTrue:HostKickResult::CalledFalse;
}
}
