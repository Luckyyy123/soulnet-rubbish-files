#include "rf/flagged_kick.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
unsigned checks=0;
void Check(bool value,const char* text) {++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
void Active(rf::MemberObservations& source,u64 id,u32 flags) {
    source.Lifecycle(1,id);auto ticket=source.Begin(id);ticket.retained_source=true;
    Check(source.Complete(ticket,1),"activate fixture member");
    auto* state=source.PolicyState(ticket);Check(state!=nullptr,"fixture policy exists");state->profile.flags=flags;
}
struct Service {u64* table;};
std::array<u64,40> client_table{},user_table{},match_table{},network_table{};
Service client{client_table.data()},user{user_table.data()},match{match_table.data()},network{network_table.data()};
int handle=1,pipe=2,send_count=0;u64 sent_id=0,owner=111;bool accepted=true;bool malformed=false;
int GetUser(){return handle;}int GetPipe(){return pipe;}
void* Factory(const char* version,int*){return std::strcmp(version,"SteamClient020")==0?&client:nullptr;}
u64* UserId(void*,u64* out){*out=111;return out;}
void* Generic(void*,int,int,const char* version) {
    if(std::strcmp(version,"SteamUser021")==0)return &user;
    if(std::strcmp(version,"SteamMatchMaking009")==0)return &match;
    if(std::strcmp(version,"SteamNetworking005")==0)return &network;
    return nullptr;
}
u64* Owner(void*,u64* out,u64){*out=owner;return out;}
int Count(void*,u64){return malformed?17:3;}
u64* Member(void*,u64* out,u64,int index){*out=111+static_cast<u64>(index);return out;}
bool Send(void*,u64 identity,const void* bytes,u32 length,int mode,int channel) {
    ++send_count;sent_id=identity;
    const u8 original[]={3,0x4e,0x58,0x52,0x56,5,0x84,0x2e,0,0,0};
    Check(length==sizeof(original) && std::memcmp(bytes,original,sizeof(original))==0,"original raw host control bytes");
    Check(mode==2 && channel==0,"original Reliable and channel");return accepted;
}
int Read(void*,u64 at,void* out,u32 length) {std::memcpy(out,reinterpret_cast<const void*>(at),length);return 1;}
}
int main() {
    for(u32 flags:{0u,1u,0x4001u,0x8001u,0x10001u,0x101000u,0x100000u})
        Check(!rf::FlaggedKickEligible(flags),"not active flagged or previously accepted");
    Check(rf::FlaggedKickEligible(0x100001u),"CHEATING is eligible");
    Check(!rf::FlaggedKickEligible(0x80001u),"GLITCHING alone is never eligible");
    Check(rf::FlaggedKickEligible(0x180001u),"CHEATING with GLITCHING remains eligible");
    Check(rf::FlaggedKickEligible(0x102001u),"native false can retry on next press");
    rf::KickPressLatch latch;
    Check(!latch.Poll(true,true) && !latch.Poll(true,true),"held startup key does not trigger");
    Check(!latch.Poll(false,true) && latch.Poll(true,true) && !latch.Poll(true,true),"one action per press");
    Check(!latch.Poll(false,false) && !latch.Poll(true,true),"focus restoration takes baseline");
    Check(!latch.Poll(false,true) && latch.Poll(true,true),"new press after focus baseline");
    rf::MemberObservations raw,consume;
    Active(raw,112,0x100001);Active(consume,112,0x100001);Active(consume,113,0x100001);
    Active(raw,117,0x80001);Active(consume,118,0x80001);
    Active(raw,114,1);Active(raw,115,0x4001);Active(raw,116,0x101001);
    auto targets=rf::CollectFlaggedKickTargets(raw,consume);
    Check(targets.count==2 && targets.values[0].identity==112 && targets.values[1].identity==113,"raw/consume union deduplicates and excludes unflagged");
    Check(raw.FindValue(117)->policy.profile.flags==0x80001 && consume.FindValue(118)->policy.profile.flags==0x80001,"GLITCHING rows retain their flags after selection");
    Check(rf::KickTargetCurrent(raw,consume,targets.values[0]),"current candidate accepted");
    rf::MarkFlaggedKickResult(raw,consume,targets.values[0],false);
    Check(rf::KickTargetCurrent(raw,consume,targets.values[0]),"native false retains retry eligibility");
    raw.Lifecycle(2,112);consume.Lifecycle(2,112);
    Check(!rf::KickTargetCurrent(raw,consume,targets.values[0]),"leaving invalidates pending candidate");
    Active(raw,112,0x100001);Active(consume,112,0x100001);
    rf::MarkFlaggedKickResult(raw,consume,targets.values[0],true);
    Check((raw.FindValue(112)->policy.profile.flags&rf::KickAcceptedFlag)==0,"old generation cannot mark replacement");
    targets=rf::CollectFlaggedKickTargets(raw,consume);
    rf::MarkFlaggedKickResult(raw,consume,targets.values[0],true);
    Check(!rf::KickTargetCurrent(raw,consume,targets.values[0]),"native true suppresses repeated attempts");
    raw.Lifecycle(3,0);consume.Lifecycle(3,0);
    Check(!rf::KickTargetCurrent(raw,consume,targets.values[1]),"session clear invalidates candidate");
    client_table[0x60/8]=reinterpret_cast<u64>(&Generic);user_table[0x10/8]=reinterpret_cast<u64>(&UserId);
    match_table[0x118/8]=reinterpret_cast<u64>(&Owner);match_table[0x88/8]=reinterpret_cast<u64>(&Count);
    match_table[0x90/8]=reinterpret_cast<u64>(&Member);network_table[0]=reinterpret_cast<u64>(&Send);
    rf::NativeLocalUserMethods methods{&GetUser,&GetPipe,&Factory,&Read};
    rf::KickLobbyValues lobby{};
    Check(rf::ReadKickLobby(methods,999,lobby) && lobby.local==111 && lobby.host==111 && lobby.Contains(112),"fresh Steam lobby and local ownership");
    owner=112;Check(rf::ReadKickLobby(methods,999,lobby) && lobby.host!=lobby.local,"guest ownership stays distinct");
    malformed=true;Check(!rf::ReadKickLobby(methods,999,lobby) && !lobby.count,"oversized lobby fails closed");malformed=false;
    Check(rf::SendOriginalHostKick(methods,112)==rf::HostKickResult::CalledTrue && sent_id==112 && send_count==1,"host call accepted");
    accepted=false;Check(rf::SendOriginalHostKick(methods,113)==rf::HostKickResult::CalledFalse,"native false distinct from unavailable");
    handle=0;Check(rf::SendOriginalHostKick(methods,112)==rf::HostKickResult::Unavailable && send_count==2,"Steam unavailable never sends");
    Check(!rf::ReadKickLobby(methods,999,lobby),"missing local user never grants ownership");
    std::printf("flagged_kick: %u checks passed; fixture only, no game/network access\n",checks);
}
