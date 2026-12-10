
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/defense_kernel.h"
#include "rf/cheat_reasons.hpp"
#include "parser_fixtures.h"
#include "rf/ce_stat_detector.hpp"
#include <array>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <iterator>
#include <vector>
#include <limits>
#include <cmath>
namespace tables {
#include "../src/static_tables.inc"
}
namespace {
u64 checks=0,differential=0,guarded=0,legacy_missing=0;
[[noreturn]] void Fail(const char* what,u32 message=0,u32 length=0) {
    std::fprintf(stderr,"FAIL rewritten_kernel: %s (message=%x length=%u)\n",what,message,length);ExitProcess(1);
}
#define CHECK(x) do{++checks;if(!(x))Fail(#x);}while(0)
constexpr u32 Messages[]{1,4,8,0xb,0xc,0xe,0x12,0x13,0x14,0x15,0x18,0x1c,0x1f,0x24,0x27,0x31,0x3d,0x3f,0x40,0x46,0x48,0x49};
ConnectionState Peer() {
    ConnectionState peer{};peer.active=1;peer.profile.steam_id=0x123456789abcdef0;peer.profile.online_id=7;
    for(auto& ring:peer.profile.rings)ring=0xffffffff;
    return peer;
}
BsDefenseFacts Facts() {
    BsDefenseFacts f{};f.size=sizeof(f);f.version=1;f.available=1023;
    f.host_id=0x123456789abcdef0;f.local_map_area=30;f.session_type=12;
    f.local_valid=f.local_online_valid=1;f.local_sid=0xd002;f.local_online_id=2;
    f.grab.valid=1;f.grab.online_id=7;f.grab.local_sid=f.local_sid;
    f.map={1,1,30};f.damage={1,0,1,1,1,1,1};
    f.equipment.now_ms=123456;f.equipment.detect_glitches=1;
    f.npc_is_host=1;f.npc_role_allowed=1;
    return f;
}
void Resolve(void* context,u16 sid,TargetState* out) {
    *out={};const auto& facts=*static_cast<const BsDefenseFacts*>(context);
    for(u32 i=0;i<facts.target_count;++i)if(facts.targets[i].sid==sid)*out=facts.targets[i].state;
}
DispatchEnvironment Environment(BsDefenseFacts& f) {
    DispatchEnvironment e{};
    e.events=tables::rf_events;e.event_count=133;e.map_events=tables::rf_map_events;e.map_event_count=623;
    e.denied_bullets=tables::rf_denied_bullets;e.denied_bullet_count=13;
    e.invalid_roles=tables::rf_invalid_roles;e.safe_name=tables::rf_safe_name;
    e.event={f.host_id,f.local_map_area,f.session_type};e.grab=f.grab;e.map=f.map;e.damage=f.damage;e.equipment=f.equipment;
    e.local_valid=f.local_valid;e.local_sid=f.local_sid;e.local_online_valid=f.local_online_valid;e.local_online_id=f.local_online_id;
    e.block_flagged=f.block_flagged;e.block_cheaters=f.block_cheaters;
    e.npc.is_host=f.npc_is_host;e.npc.role_allowed=f.npc_role_allowed;e.npc.coop_exists=f.npc_coop_exists;e.npc.context=&f;e.npc.resolve=Resolve;
    return e;
}


bool OriginalEventMark(const u8* data,u32 length,const ConnectionState& peer,const BsDefenseFacts* facts) {
    if(length!=20 || !peer.active)return false;
    std::array<u32,5> w{};std::memcpy(w.data(),data,20);
    const auto kind=w[0];if(kind==6 || kind>=58)return false;
    auto b=w[2],c=w[3];
    if((0x40080300000000ULL>>kind)&1){b=0;c=0;}
    else if((0x200000000001000ULL>>kind)&1)c=0;
    auto has=[&](u32 mask){return facts && ((facts->available&BS_FACT_EVENT) || (facts->available&mask));};
    for(const auto& r:tables::rf_events)if(r.kind==kind && r.a==w[1] && r.b==b && r.c==c) {
        if(r.flags&2)return true;
        if(r.flags&0x20)return !(r.flags&1) && has(BS_FACT_EVENT_HOST) && peer.profile.steam_id!=facts->host_id;
        if(r.flags&0x40) {
            if(!has(BS_FACT_EVENT_MAP))return false;
            const auto area=facts->local_map_area;
            if(area==43 || area==47 || area==53 || area==54)return false;
            return has(BS_FACT_EVENT_HOST) && peer.profile.steam_id!=facts->host_id;
        }
        if(peer.profile.online_id<0)return false;
        if(r.flags&0x80)return has(BS_FACT_EVENT_SESSION_TYPE) && facts->session_type!=12 && (peer.profile.flags&0x800);
        return (r.flags&8) && w[3]!=static_cast<u32>(peer.profile.online_id);
    }
    return false;
}
bool OriginalBulletMark(const u8* data,u32 length,u32 stride) {
    if(length<1 || length>stride*128+1 || data[0]>=128 || data[0]!=(length-1)/stride)return false;
    for(u32 i=0;i<data[0];++i) {
        u32 id=0;std::memcpy(&id,data+i*stride+0xa9,4);
        for(auto denied:tables::rf_denied_bullets)if(id==denied)return true;
    }
    return false;
}
void Compare(u32 message,const u8* input,u32 length,BsDefenseFacts f,ConnectionState initial=Peer()) {
    std::vector<u8> old_bytes(length?length:1),new_bytes(length?length:1);
    if(length){std::memcpy(old_bytes.data(),input,length);std::memcpy(new_bytes.data(),input,length);}
    auto old_peer=initial,new_peer=initial;auto env=Environment(f);
    auto expected=application_dispatch(&old_peer,message,old_bytes.data(),length,&env);
    
    if(message==0x15 && length==0xc0 && f.damage.target_exists && (f.damage.target_is_player ||
       (f.damage.is_host && f.damage.target_protected && !f.damage.role_allowed)))old_peer.profile.flags|=0x100000;
    
    if(message==0x15 && length==0xc0 && input[0]==0xff && input[1]==0xff) {
        expected=BS_DROP;old_peer=initial;
    }
    if(message==0xe && OriginalEventMark(input,length,initial,&f))old_peer.profile.flags|=0x100000;
    if(message==0x3f || message==0x40) {
        const u32 stride=message==0x3f?0xd0:0x100;
        
        
        const bool complete=length>=1 && input[0]<128 && length==1+static_cast<u32>(input[0])*stride;
        if(!complete){expected=BS_DROP;old_peer=initial;}
        else if(initial.active && OriginalBulletMark(input,length,stride))old_peer.profile.flags|=0x100000;
    }
    const auto result=rf::InspectDefensePayload(&new_peer,message,new_bytes.data(),length,&f);
    ++differential;checks+=3;
    if(result!=expected)Fail("legacy C decision differs",message,length);
    if(old_bytes!=new_bytes)Fail("bounded output differs",message,length);
    if(std::memcmp(&old_peer,&new_peer,sizeof(old_peer)))Fail("owned peer state differs",message,length);
}
void Differential() {
    auto facts=Facts();std::array<u8,0x240> bytes{};
    u32 random=0x12345678;
    for(u32 mode=0;mode<4;++mode)for(u32 length=0;length<bytes.size();++length) {
        for(u32 i=0;i<length;++i) {
            random^=random<<13;random^=random>>17;random^=random<<5;
            bytes[i]=mode==0?0:mode==1?0xff:mode==2?static_cast<u8>(i):static_cast<u8>(random);
        }
        for(const auto message:Messages) {
            
            
            
            if(message==1 || message==0x18 || message==0x46) {
                auto peer=Peer();const auto before=peer;auto old_bytes=bytes;auto env=Environment(facts);
                CHECK(application_dispatch(&peer,message,old_bytes.data(),length,&env)==BS_UNCOVERED);
                CHECK(old_bytes==bytes && !std::memcmp(&peer,&before,sizeof(peer)));++legacy_missing;
            } else Compare(message,bytes.data(),length,facts);
        }
    }
    
    for(u32 stride:{0xd0u,0x100u})for(u32 count:{0u,1u,2u,127u,128u})for(u32 tail:{0u,1u,stride-1}) {
        const u32 length=1+count*stride+tail;std::vector<u8> bullets(length,0);bullets[0]=static_cast<u8>(count);
        Compare(stride==0xd0?0x3f:0x40,bullets.data(),length,facts);
    }
    for(const auto& rule:tables::rf_events) {
        std::array<u32,5> words{rule.kind,rule.a,rule.b,rule.c,0};
        Compare(0xe,reinterpret_cast<const u8*>(words.data()),sizeof(words),facts);
    }
    for(const auto& rule:tables::rf_map_events) {
        std::array<u32,9> words{};words[0]=1u<<16;words[1]=8;words[2]=rule.id;
        facts.map.area=rule.area;Compare(0x31,reinterpret_cast<const u8*>(words.data()),32,facts);
        words[0]=2u<<16;words[1]=12;Compare(0x31,reinterpret_cast<const u8*>(words.data()),36,facts);
    }
    auto peer=Peer();peer.profile.flags=0x40000;peer.protocol.sent_ms=123000;peer.protocol.min_ms=0xffff;
    std::array<u8,4> response{};Compare(0x49,response.data(),4,facts,peer);
    facts.target_count=1;facts.targets[0]={0xd001,{1,0,1,0}};
    std::array<u8,0x1c> npc{};const u16 sid=0xd001;std::memcpy(npc.data(),&sid,2);
    Compare(4,npc.data(),static_cast<u32>(npc.size()),facts);
}
void OriginalFlagSideEffects() {
    auto facts=Facts();facts.session_type=0;
    unsigned categories=0;
    for(u32 category:{2u,0x20u,0x40u,0x80u,8u}) {
        bool found=false;
        for(const auto& rule:tables::rf_events) {
            if(rule.kind==6 || rule.kind>=58 || !(rule.flags&category))continue;
            if(category!=2 && (rule.flags&2))continue;
            if(category==0x20 && (rule.flags&1))continue;
            if(category==0x40 && (rule.flags&0x20))continue;
            if(category==0x80 && (rule.flags&(0x20|0x40)))continue;
            if(category==8 && (rule.flags&(0x20|0x40|0x80)))continue;
            auto peer=Peer();facts.host_id=999;peer.profile.flags=category==0x80?0x800:0;
            if(category==8)peer.profile.online_id=static_cast<int>(rule.c)^1;
            std::array<u32,5> words{rule.kind,rule.a,rule.b,rule.c,0};const auto before=words;
            CHECK(rf::InspectDefensePayload(&peer,0xe,reinterpret_cast<u8*>(words.data()),20,&facts)==BS_DROP);
            CHECK(peer.profile.flags&0x100000);CHECK(words==before);
            if(category==0x20 || category==0x40 || category==0x80) {
                peer=Peer();peer.profile.flags=category==0x80?0x800:0;
                auto missing=facts;missing.available=0;
                CHECK(rf::InspectDefensePayload(&peer,0xe,reinterpret_cast<u8*>(words.data()),20,&missing)==BS_UNCOVERED);
                CHECK(!(peer.profile.flags&0x100000));
            }
            ++categories;found=true;break;
        }
        CHECK(found);
    }
    CHECK(categories==5);
    for(u32 stride:{0xd0u,0x100u}) {
        const auto message=stride==0xd0?0x3fu:0x40u;
        for(auto denied:tables::rf_denied_bullets) {
            std::vector<u8> bytes(stride+1);bytes[0]=1;std::memcpy(bytes.data()+0xa9,&denied,4);
            auto peer=Peer();CHECK(rf::InspectDefensePayload(&peer,message,bytes.data(),static_cast<u32>(bytes.size()),nullptr)==BS_DROP);
            CHECK(peer.profile.flags&0x100000);
            peer=Peer();CHECK(rf::InspectDefensePayload(&peer,message,bytes.data(),static_cast<u32>(bytes.size()-1),nullptr)==BS_DROP);
            CHECK(!(peer.profile.flags&0x100000)); 
        }
    }
    auto peer=Peer();std::array<u32,5> unknown{57,0xdeadbeef,0,0,0};
    CHECK(rf::InspectDefensePayload(&peer,0xe,reinterpret_cast<u8*>(unknown.data()),20,&facts)==BS_DROP);
    CHECK(!(peer.profile.flags&0x100000));
}
void GuardPages() {
    SYSTEM_INFO info{};GetSystemInfo(&info);const auto page=info.dwPageSize;
    auto* allocation=static_cast<u8*>(VirtualAlloc(nullptr,page*2,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));CHECK(allocation);
    DWORD old=0;CHECK(VirtualProtect(allocation+page,page,PAGE_NOACCESS,&old));
    const auto facts=Facts();
    for(u32 length=0;length<=0x220;++length)for(const auto message:Messages) {
        auto* data=allocation+page-length;if(length)std::memset(data,0,length);auto peer=Peer();
        const auto result=rf::InspectDefensePayload(&peer,message,data,length,&facts);
        CHECK(result>=BS_ALLOW && result<=BS_ERROR);++guarded;
    }
    CHECK(VirtualFree(allocation,0,MEM_RELEASE));
}
u32 original_calls=0,read_calls=0,enters=0,leaves=0,returned=0;bool revision_change=false,disable_on_enter=false;
FixedExperimental* active=nullptr;
SRWLOCK scheduled_gate=SRWLOCK_INIT;
HANDLE waiting_at_gate=nullptr;
u32 Original(void*,void*,u32,u8*,u32){++original_calls;if(revision_change)++active->revision;return returned;}
int ForbiddenRead(void*,u64,void*,u32){++read_calls;Fail("native object read attempted");}
void ForbiddenConstructor(void*){Fail("native constructor attempted");}
void Enter(void*){
    ++enters;
    if(disable_on_enter)active->basic.enabled=0;
    if(waiting_at_gate){if(!SetEvent(waiting_at_gate))Fail("SetEvent");AcquireSRWLockExclusive(&scheduled_gate);}
}
void Leave(void*){++leaves;if(waiting_at_gate)ReleaseSRWLockExclusive(&scheduled_gate);}
void JoinWithoutObjects() {
    FixedExperimental runtime{};active=&runtime;
    runtime.basic.original=Original;runtime.basic.enabled=1;runtime.read=ForbiddenRead;runtime.enter=Enter;runtime.leave=Leave;
    runtime.base=1;runtime.env.native_context=reinterpret_cast<void*>(1);
    runtime.env.position_constructor=ForbiddenConstructor;runtime.env.animation_constructor=ForbiddenConstructor;
    std::array<u8,0x240> bytes{};NativeConsumeCleanup cleanup{};rf::NativeDefenseResult result;
    for(const auto message:Messages) {
        returned=message==0x14?0xb0:message==0x24?12:message==0x3d?8:1;
        bytes.fill(0);const auto before=original_calls;
        rf::ConsumeRewrittenDefense(nullptr,reinterpret_cast<void*>(1),message,bytes.data(),static_cast<u32>(bytes.size()),&runtime,&cleanup,&result);
        CHECK(original_calls==before+1 && !read_calls && enters==leaves);
        CHECK(!cleanup.end && !cleanup.context && !cleanup.adapter && result.policy_ran);
        if(message==1)CHECK(result.decision==BS_DROP);
        if(message==8 || message==0xc)CHECK(result.decision==BS_DROP);
        if(message==0x18)CHECK(result.decision==BS_DROP);
        if(message==0x46)CHECK(result.decision==BS_DROP);
    }
    
    {
        
        auto npc=fixture::Npc();returned=static_cast<u32>(npc.size());
        fixture::Put<u32>(npc,8,0xffffffffu);const auto bad=npc;
        CHECK(rf::ConsumeRewrittenDefense(nullptr,nullptr,0x46,npc.data(),returned,
              &runtime,&cleanup,&result)==0);
        CHECK(result.decision==BS_DROP && npc==bad && !read_calls && enters==leaves);
        std::array<u8,0x78> world{};u32 count=0xffffffffu;std::memcpy(world.data()+0x10,&count,4);
        returned=static_cast<u32>(world.size());
        CHECK(rf::ConsumeRewrittenDefense(nullptr,nullptr,0x1c,world.data(),returned,
              &runtime,&cleanup,&result)==returned);
        std::memcpy(&count,world.data()+0x10,4);
        CHECK(count==1 && result.decision==BS_MODIFY && !read_calls && enters==leaves);
    }
    for(const auto message: {0xbu,0x13u,0x49u}) {
        const u32 expected=message==0x13?12u:4u;
        for(const u32 length: {0u,expected-1,expected,expected+1}) {
            returned=length;const auto before=original_calls;
            const auto value=rf::ConsumeRewrittenDefense(nullptr,nullptr,message,bytes.data(),
                static_cast<u32>(bytes.size()),&runtime,&cleanup,&result);
            CHECK(original_calls==before+1 && !read_calls && enters==leaves);
            if(!length)CHECK(value==0 && !result.policy_ran);
            else if(length==expected)CHECK(value==length && result.decision==BS_UNCOVERED);
            else CHECK(value==0 && result.decision==BS_DROP);
        }
    }
    {
        auto position=fixture::Position();const auto original=position;
        for(u32 length=1;length<position.size();++length) {
            returned=length;const auto before=original_calls;
            CHECK(rf::ConsumeRewrittenDefense(nullptr,nullptr,1,position.data(),
                static_cast<u32>(position.size()),&runtime,&cleanup,&result)==0);
            CHECK(result.decision==BS_DROP && original_calls==before+1 && !read_calls);
            CHECK(position==original && enters==leaves);
        }
        returned=static_cast<u32>(position.size());
        CHECK(rf::ConsumeRewrittenDefense(nullptr,nullptr,1,position.data(),returned,
            &runtime,&cleanup,&result)==returned);
        CHECK(result.decision==BS_UNCOVERED && position==original && !read_calls);
        auto inactive=Peer();inactive.active=0;const auto before=inactive;
        CHECK(rf::InspectDefensePayload(&inactive,1,position.data(),returned,nullptr)==BS_UNCOVERED);
        CHECK(std::memcmp(&inactive,&before,sizeof(inactive))==0);
    }
    returned=0xb0;revision_change=true;
    CHECK(rf::ConsumeRewrittenDefense(nullptr,reinterpret_cast<void*>(1),0x14,bytes.data(),static_cast<u32>(bytes.size()),&runtime,&cleanup,&result)==0);
    CHECK(result.decision==BS_DROP && !read_calls && enters==leaves);revision_change=false;
    runtime.basic.enabled=0;returned=1;
    CHECK(rf::ConsumeRewrittenDefense(nullptr,reinterpret_cast<void*>(1),0x27,bytes.data(),1,&runtime,&cleanup,&result)==1 && !result.policy_ran);
    
    
    runtime.basic.enabled=1;disable_on_enter=true;
    const auto seen=runtime.seen,dropped=runtime.dropped,unavailable=runtime.unavailable;
    const auto calls=original_calls,locks=enters;
    CHECK(rf::ConsumeRewrittenDefense(nullptr,reinterpret_cast<void*>(1),0x27,bytes.data(),1,&runtime,&cleanup,&result)==1);
    CHECK(original_calls==calls+1 && enters==locks+1 && enters==leaves);
    CHECK(!result.policy_ran && result.original_bytes==1 && result.returned_bytes==1);
    CHECK(runtime.seen==seen && runtime.dropped==dropped && runtime.unavailable==unavailable);
    CHECK(!cleanup.end && !cleanup.context && !cleanup.adapter && !read_calls);
    disable_on_enter=false;runtime.basic.enabled=1;
    CHECK(rf::ConsumeRewrittenDefense(nullptr,reinterpret_cast<void*>(1),0x27,bytes.data(),1,&runtime,&cleanup,&result)==0);
    CHECK(result.policy_ran && result.decision==BS_DROP && enters==leaves);
    
    returned=static_cast<u32>(bytes.size())+1;
    const auto bounds_locks=enters;
    CHECK(rf::ConsumeRewrittenDefense(nullptr,nullptr,0x27,bytes.data(),static_cast<u32>(bytes.size()),&runtime,&cleanup,&result)==0);
    CHECK(result.original_bytes==returned && result.returned_bytes==0 && result.decision==BS_DROP);
    CHECK(enters==bounds_locks && enters==leaves);
    returned=1;
    CHECK(rf::ConsumeRewrittenDefense(nullptr,nullptr,0x27,nullptr,1,&runtime,&cleanup,&result)==0);
    CHECK(enters==bounds_locks && !read_calls);
    returned=0;
    CHECK(rf::ConsumeRewrittenDefense(nullptr,nullptr,0x27,nullptr,0,&runtime,&cleanup,&result)==0);
    CHECK(!result.policy_ran && enters==bounds_locks && !cleanup.end);
    
    
    std::atomic<u64> inactive_generation{2};returned=1;
    CHECK(rf::ConsumeRewrittenDefense(nullptr,nullptr,0x27,bytes.data(),1,&runtime,&cleanup,&result,
        &inactive_generation,2)==1);
    CHECK(!result.policy_ran && enters==bounds_locks);
}
struct WaitingConsume {
    std::atomic<u64> generation{1};
    FixedExperimental runtime{};
    NativeConsumeCleanup cleanup{};
    rf::NativeDefenseResult observation{};
    u8 packet=0;
    u32 result=0;
};
DWORD WINAPI ConsumeWhileWaiting(void* value) {
    auto& f=*static_cast<WaitingConsume*>(value);
    f.result=rf::ConsumeRewrittenDefense(nullptr,nullptr,0x27,&f.packet,1,
        &f.runtime,&f.cleanup,&f.observation,&f.generation,1);
    return 0;
}
void StopBeforeGateAcquired(bool restart) {
    WaitingConsume f;active=&f.runtime;returned=1;
    f.runtime.basic.original=Original;f.runtime.basic.enabled=1;
    f.runtime.enter=Enter;f.runtime.leave=Leave;f.runtime.read=ForbiddenRead;
    waiting_at_gate=CreateEventW(nullptr,TRUE,FALSE,nullptr);CHECK(waiting_at_gate);
    const auto calls=original_calls,locks=enters;
    AcquireSRWLockExclusive(&scheduled_gate);
    HANDLE worker=CreateThread(nullptr,0,ConsumeWhileWaiting,&f,0,nullptr);CHECK(worker);
    CHECK(WaitForSingleObject(waiting_at_gate,5000)==WAIT_OBJECT_0);
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&f.runtime.basic.enabled),0);
    if(restart) {
        f.generation.store(2,std::memory_order_release);
        InterlockedExchange(reinterpret_cast<volatile LONG*>(&f.runtime.basic.enabled),1);
    }
    ReleaseSRWLockExclusive(&scheduled_gate);
    CHECK(WaitForSingleObject(worker,5000)==WAIT_OBJECT_0);
    CHECK(f.result==1 && f.packet==0 && !f.observation.policy_ran);
    CHECK(f.observation.original_bytes==1 && f.observation.returned_bytes==1);
    CHECK(original_calls==calls+1 && enters==locks+1 && enters==leaves);
    CHECK(!f.runtime.seen && !f.runtime.dropped && !f.runtime.unavailable);
    CHECK(!f.cleanup.end && !f.cleanup.context && !f.cleanup.adapter && !read_calls);
    CHECK(CloseHandle(worker));CHECK(CloseHandle(waiting_at_gate));waiting_at_gate=nullptr;
    active=nullptr;
}
void EquipmentRingState() {
    for(u32 detect:{0u,1u}) {
        auto peer=Peer();auto facts=Facts();facts.available=BS_FACT_EQUIPMENT;facts.equipment.detect_glitches=detect;
        std::array<u8,0x90> packet{};
        auto step=[&](u64 now,u32 ring) {
            facts.equipment.now_ms=now;std::memcpy(packet.data()+0x50,&ring,4);
            CHECK(rf::InspectDefensePayload(&peer,0xc,packet.data(),0x90,&facts)==BS_ALLOW);
            CHECK(peer.profile.rings[0]==(ring&0xfffffff));
        };
        step(100000,100);CHECK(!peer.profile.last_ring_change_ms && !peer.profile.ring_changes);
        step(100100,0xa0004e3e);CHECK(peer.profile.last_ring_change_ms==100100 && !peer.profile.ring_changes);
        step(101000,0x4e3f);step(102000,0x4e40);step(103000,0x4e41);
        CHECK(peer.profile.ring_changes==3 && ((peer.profile.flags&0x80000)!=0)==(detect!=0));
        CHECK(peer.profile.glitch_time_seconds==(detect?103u:0u));
        step(104000,0x4e3e);CHECK(peer.profile.glitch_time_seconds==(detect?104u:0u));
        step(104100,0xb0004e3e);CHECK(peer.profile.ring_changes==4 && peer.profile.last_ring_change_ms==104000);
        step(105000,100);CHECK(peer.profile.ring_changes==4 && peer.profile.last_ring_change_ms==104000);
        step(107000,0x4e3f);CHECK(!peer.profile.ring_changes && peer.profile.last_ring_change_ms==107000);
        CHECK(peer.profile.glitch_time_seconds==(detect?104u:0u));
        step(1000,0x4e40);CHECK(!peer.profile.ring_changes); 
    }
    auto peer=Peer();auto facts=Facts();facts.available=BS_FACT_EQUIPMENT;facts.equipment.now_ms=100000;
    std::array<u8,0x90> packet{};
    for(u32 i=0;i<4;++i)peer.profile.rings[i]=100;
    for(u32 i=0;i<4;++i){const u32 ring=0x4e3e+i;std::memcpy(packet.data()+0x50+i*4,&ring,4);}
    CHECK(rf::InspectDefensePayload(&peer,0xc,packet.data(),0x90,&facts)==BS_ALLOW);
    CHECK(peer.profile.ring_changes==3 && (peer.profile.flags&0x80000)); 
}
void EquipmentIdentityPrerequisite() {
    std::array<u8,0x90> packet{};auto peer=Peer();peer.profile.online_id=-1;
    const int id=23;std::memcpy(packet.data(),&id,4);packet[4]=7;
    const auto before=peer;
    CHECK(rf::InspectDefensePayload(&peer,0xc,packet.data(),0x8f,nullptr)==BS_DROP);
    CHECK(!std::memcmp(&peer,&before,sizeof(peer)));
    CHECK(rf::InspectDefensePayload(&peer,0xc,packet.data(),0x90,nullptr)==BS_UNCOVERED);
    CHECK(peer.profile.online_id==23 && peer.profile.team==7 && (peer.profile.flags&0x20));
    const auto saved=packet;const int replacement=99;std::memcpy(packet.data(),&replacement,4);packet[4]=8;
    auto changed=packet;changed[4]=7;
    
    
    CHECK(rf::InspectDefensePayload(&peer,0xc,packet.data(),0x90,nullptr)==BS_MODIFY);
    CHECK(peer.profile.online_id==23 && peer.profile.team==7 && packet==changed);
    for(int value:{0,-5}) {
        peer=Peer();peer.profile.online_id=-1;packet=saved;std::memcpy(packet.data(),&value,4);
        CHECK(rf::InspectDefensePayload(&peer,0xc,packet.data(),0x90,nullptr)==BS_UNCOVERED);
        CHECK(peer.profile.online_id==(value<0?-1:0));
        CHECK((peer.profile.flags&0x100000)==(value<0?0x100000u:0u));
    }
}
void FactsAndMissing() {
    auto facts=Facts();auto peer=Peer();std::array<u8,0x240> packet{};
    CHECK(rf::DefenseFactsValid(nullptr) && rf::DefenseFactsValid(&facts));
    facts.reserved=1;CHECK(!rf::DefenseFactsValid(&facts));facts.reserved=0;
    facts.target_count=65;CHECK(!rf::DefenseFactsValid(&facts));facts.target_count=2;
    facts.targets[0].sid=facts.targets[1].sid=7;CHECK(!rf::DefenseFactsValid(&facts));
    facts=Facts();
    facts.local_map_area=255;facts.session_type=255;CHECK(rf::DefenseFactsValid(&facts));
    facts.local_map_area=256;CHECK(!rf::DefenseFactsValid(&facts));
    facts.local_map_area=255;facts.session_type=256;CHECK(!rf::DefenseFactsValid(&facts));
    auto untouched=peer;const auto original=packet;
    CHECK(rf::InspectDefensePayload(&peer,0xe,packet.data(),20,&facts)==BS_ERROR);
    CHECK(packet==original && std::memcmp(&peer,&untouched,sizeof(peer))==0);
    facts.available=0;CHECK(rf::DefenseFactsValid(&facts));
    facts=Facts();
    for(auto message:{1u,0x18u,0x46u})CHECK(rf::InspectDefensePayload(&peer,message,packet.data(),4,&facts)==BS_DROP);
    for(auto message:{4u})
        CHECK(rf::InspectDefensePayload(&peer,message,packet.data(),4,nullptr)==BS_UNCOVERED);
    CHECK(rf::InspectDefensePayload(&peer,0x18,packet.data(),4,nullptr)==BS_DROP);
    CHECK(rf::InspectDefensePayload(&peer,0x46,packet.data(),4,nullptr)==BS_DROP);
    CHECK(rf::InspectDefensePayload(&peer,0xe,packet.data(),4,nullptr)==BS_DROP);
    CHECK(rf::InspectDefensePayload(&peer,0x48,packet.data(),4,nullptr)==BS_DROP);
    CHECK(rf::InspectDefensePayload(&peer,0x14,nullptr,0xb0,&facts)==BS_DROP);
    CHECK(rf::InspectDefensePayload(&peer,0x4e,packet.data(),1,&facts)==BS_DROP);
    CHECK(rf::InspectDefensePayload(&peer,0x14,packet.data(),0x100001,&facts)==BS_DROP);
    CHECK(rf::InspectDefensePayload(nullptr,0x14,packet.data(),0xb0,nullptr)==BS_ALLOW);
    CHECK(rf::InspectDefensePayload(nullptr,0x27,packet.data(),1,nullptr)==BS_DROP);
}
void EventFactScope() {
    auto facts=Facts();auto env=Environment(facts);
    unsigned independent=0,dependent=0;
    for(const auto& rule:tables::rf_events) {
        std::array<u32,5> words{rule.kind,rule.a,rule.b,rule.c,0};
        const auto original=words;
        const auto flags=rule.flags;
        const bool needs_facts=(flags&2)?false:(flags&0x20)?!(flags&1):
                               (flags&0x40)?true:(flags&0x80)!=0;
        auto expected_peer=Peer();
        const int expected=needs_facts?BS_UNCOVERED:application_dispatch(&expected_peer,0xe,
            reinterpret_cast<u8*>(words.data()),sizeof(words),&env);
        if(!needs_facts && OriginalEventMark(reinterpret_cast<u8*>(words.data()),20,Peer(),nullptr))expected_peer.profile.flags|=0x100000;
        if(needs_facts)++dependent;else ++independent;
        for(unsigned variant=0;variant<2;++variant) {
            auto absent=facts;absent.available=0;
            absent.host_id=~u64{0};absent.local_map_area=~u32{0};absent.session_type=~u32{0};
            auto peer=Peer();words=original;
            CHECK(rf::InspectDefensePayload(&peer,0xe,reinterpret_cast<u8*>(words.data()),
                sizeof(words),variant?&absent:nullptr)==expected);
            CHECK(words==original);
            CHECK(std::memcmp(&peer,&expected_peer,sizeof(peer))==0);
        }
    }
    CHECK(independent>0 && dependent>0);
    auto peer=Peer();std::array<u32,5> words{6,0,0,0,0};
    CHECK(rf::InspectDefensePayload(&peer,0xe,reinterpret_cast<u8*>(words.data()),20,nullptr)==BS_ALLOW);
    words[0]=58;
    CHECK(rf::InspectDefensePayload(&peer,0xe,reinterpret_cast<u8*>(words.data()),20,nullptr)==BS_DROP);
    unsigned host_only=0,still_missing=0;
    for(const auto& rule:tables::rf_events) {
        if((rule.flags&2) || rule.kind==6 || rule.kind>=58)continue;
        auto partial=Facts();partial.available=BS_FACT_EVENT_HOST;
        partial.local_map_area=partial.session_type=0xffffffffu;
        for(bool is_host:{false,true}) {
            auto selected=Peer();partial.host_id=is_host?selected.profile.steam_id:999;
            words={rule.kind,rule.a,rule.b,rule.c,0};const auto before=words;
            if((rule.flags&0x20) && !(rule.flags&1)) {
                CHECK(rf::InspectDefensePayload(&selected,0xe,reinterpret_cast<u8*>(words.data()),20,&partial)==(is_host?BS_ALLOW:BS_DROP));
                ++host_only;
            } else if(!(rule.flags&0x20) && (rule.flags&(0x40|0x80))) {
                
                const auto expected=(rule.flags&0x40) && is_host?BS_ALLOW:BS_UNCOVERED;
                CHECK(rf::InspectDefensePayload(&selected,0xe,reinterpret_cast<u8*>(words.data()),20,&partial)==expected);
                if(expected==BS_UNCOVERED)++still_missing;
            }
            CHECK(words==before);
        }
    }
    CHECK(host_only && still_missing);
    for(const auto& rule:tables::rf_events) {
        if(!(rule.flags&0x80) || (rule.flags&(2|0x20|0x40)) || rule.kind==6 || rule.kind>=58)continue;
        auto selected=Peer();auto partial=Facts();partial.available=BS_FACT_EVENT_SESSION_TYPE;
        partial.host_id=0;partial.local_map_area=0xffffffffu;partial.session_type=12;
        words={rule.kind,rule.a,rule.b,rule.c,0};
        CHECK(rf::InspectDefensePayload(&selected,0xe,reinterpret_cast<u8*>(words.data()),20,&partial)==BS_ALLOW);
        CHECK(selected.profile.flags&0x800);
        CHECK(rf::InspectDefensePayload(&selected,0xe,reinterpret_cast<u8*>(words.data()),20,&partial)==BS_ALLOW);
        partial.session_type=0;
        CHECK(rf::InspectDefensePayload(&selected,0xe,reinterpret_cast<u8*>(words.data()),20,&partial)==BS_DROP);
        partial.session_type=256;CHECK(!rf::DefenseFactsValid(&partial));
        partial.session_type=0;selected=Peer();
        CHECK(rf::InspectDefensePayload(&selected,0xe,reinterpret_cast<u8*>(words.data()),20,&partial)==BS_ALLOW);
        CHECK(rf::InspectDefensePayload(&selected,0xe,reinterpret_cast<u8*>(words.data()),20,&partial)==BS_DROP);
        break;
    }
    for(const auto& rule:tables::rf_events) {
        if(!(rule.flags&0x40) || (rule.flags&(2|0x20)) || rule.kind==6 || rule.kind>=58)continue;
        words={rule.kind,rule.a,rule.b,rule.c,0};
        for(u32 area:{0u,43u,47u,53u,54u,55u,255u})for(bool host:{false,true}) {
            auto selected=Peer();auto partial=Facts();partial.available=BS_FACT_EVENT_MAP|BS_FACT_EVENT_HOST;
            partial.local_map_area=area;partial.session_type=0xffffffffu;
            partial.host_id=host?selected.profile.steam_id:999;
            const bool exempt=area==43 || area==47 || area==53 || area==54;
            CHECK(rf::InspectDefensePayload(&selected,0xe,reinterpret_cast<u8*>(words.data()),20,&partial)==(exempt||host?BS_ALLOW:BS_DROP));
            partial.available=BS_FACT_EVENT_MAP;
            CHECK(rf::InspectDefensePayload(&selected,0xe,reinterpret_cast<u8*>(words.data()),20,&partial)==(exempt?BS_ALLOW:BS_UNCOVERED));
            partial.local_map_area=256;CHECK(!rf::DefenseFactsValid(&partial));
        }
        break;
    }
    facts.available=BS_FACT_EVENT_HOST;facts.host_id=0;CHECK(!rf::DefenseFactsValid(&facts));
}
void NpcHostRoleScope() {
    std::array<u8,0xe1> bytes{};const auto before=bytes;
    auto peer=Peer();const auto saved=peer;
    auto partial=Facts();partial.available=BS_FACT_NPC_HOST_ROLE;
    partial.npc_is_host=0;partial.target_count=0;
    
    partial.npc_role_allowed=partial.npc_coop_exists=0xffffffffu;
    CHECK(rf::InspectDefensePayload(&peer,4,bytes.data(),0x1c,&partial)==BS_ALLOW);
    CHECK(rf::InspectDefensePayload(&peer,4,bytes.data(),0xe1,&partial)==BS_DROP);
    CHECK(rf::InspectDefensePayload(nullptr,4,bytes.data(),0x1c,&partial)==BS_UNCOVERED);
    partial.npc_is_host=1;
    CHECK(rf::InspectDefensePayload(&peer,4,bytes.data(),0x1c,&partial)==BS_UNCOVERED);
    partial.available|=BS_FACT_NPC_ROLE_PERMISSION;partial.npc_role_allowed=0;
    CHECK(rf::InspectDefensePayload(&peer,4,bytes.data(),0x1c,&partial)==BS_ALLOW);
    partial.npc_role_allowed=1;
    CHECK(rf::InspectDefensePayload(&peer,4,bytes.data(),0x1c,&partial)==BS_UNCOVERED);
    partial.available|=BS_FACT_NPC_NATIVE_GATE;partial.npc_coop_exists=1;
    CHECK(rf::InspectDefensePayload(&peer,4,bytes.data(),0x1c,&partial)==BS_ALLOW);
    partial.npc_coop_exists=0;
    CHECK(rf::InspectDefensePayload(&peer,4,bytes.data(),0x1c,&partial)==BS_UNCOVERED);
    partial.npc_coop_exists=2;CHECK(!rf::DefenseFactsValid(&partial));partial.npc_coop_exists=0;
    partial.npc_role_allowed=2;CHECK(!rf::DefenseFactsValid(&partial));
    partial.npc_role_allowed=0;partial.available=BS_FACT_NPC_ROLE_PERMISSION;
    CHECK(rf::InspectDefensePayload(&peer,4,bytes.data(),0x1c,&partial)==BS_UNCOVERED);
    CHECK(rf::InspectDefensePayload(&peer,0x46,bytes.data(),8,&partial)==BS_UNCOVERED);
    partial.available=BS_FACT_EVENT_HOST;partial.npc_is_host=0;
    CHECK(rf::InspectDefensePayload(&peer,4,bytes.data(),0x1c,&partial)==BS_UNCOVERED);
    partial.available=BS_FACT_NPC_HOST_ROLE;
    CHECK(rf::InspectDefensePayload(&peer,0x46,bytes.data(),8,&partial)==BS_ALLOW);
    partial.npc_is_host=1;
    CHECK(rf::InspectDefensePayload(&peer,0x46,bytes.data(),8,&partial)==BS_UNCOVERED);
    partial.npc_is_host=0;
    CHECK(rf::InspectDefensePayload(&peer,0x15,bytes.data(),0xc0,&partial)==BS_UNCOVERED);
    partial.host_id=0;CHECK(!rf::DefenseFactsValid(&partial));
    partial.host_id=123;partial.npc_is_host=2;CHECK(!rf::DefenseFactsValid(&partial));
    CHECK(bytes==before && std::memcmp(&peer,&saved,sizeof(peer))==0);
}
void NpcDamageFlagScope() {
    std::array<u8,0xc0> bytes{};const auto saved=bytes;auto facts=Facts();facts.available=BS_FACT_DAMAGE;
    facts.damage={1,0,1,1,0,1,1};auto peer=Peer();peer.profile.flags=0;
    CHECK(rf::InspectDefensePayload(&peer,0x15,bytes.data(),static_cast<u32>(bytes.size()),&facts)==BS_DROP);
    CHECK(peer.profile.flags==0x100000);
    CHECK(rf::InspectDefensePayload(&peer,0x15,bytes.data(),static_cast<u32>(bytes.size()),&facts)==BS_DROP && peer.profile.flags==0x100000);
    for(u32 mode=0;mode<5;++mode) {
        auto selected=Peer();selected.profile.flags=0;facts.damage={1,0,1,1,0,1,1};
        if(mode==0)facts.damage.target_is_player=1;
        if(mode==1)facts.damage.target_exists=0;
        if(mode==2)facts.damage.is_host=0;
        if(mode==3)facts.damage.target_protected=0;
        if(mode==4){facts.damage.role_allowed=1;facts.damage.coop_state_exists=0;}
        (void)rf::InspectDefensePayload(&selected,0x15,bytes.data(),static_cast<u32>(bytes.size()),&facts);
        CHECK(selected.profile.flags==(mode==0?0x100000u:0u));
    }
    peer=Peer();peer.profile.flags=0;
    CHECK(rf::InspectDefensePayload(&peer,0x15,bytes.data(),static_cast<u32>(bytes.size()-1),&facts)==BS_DROP && !peer.profile.flags);
    CHECK(bytes==saved);
}
void WireAdmissionWithoutState() {
    struct Size {u32 message,bytes;};
    for(const auto item:{Size{8,0x1a4},Size{0xc,0x90},Size{0x12,0x30},Size{0x1c,0x78},
                         Size{0x1f,12},Size{0x15,0xc0},Size{0x48,12}}) {
        std::array<u8,0x240> bytes{};const auto before=bytes;
        for(unsigned mode=0;mode<3;++mode) {
            auto peer=Peer();peer.active=mode==2;const auto saved=peer;
            auto* selected=mode?&peer:nullptr;
            for(u32 length:{0u,item.bytes-1,item.bytes+1})
                CHECK(rf::InspectDefensePayload(selected,item.message,bytes.data(),length,nullptr)==BS_DROP);
            if(mode!=2)CHECK(rf::InspectDefensePayload(selected,item.message,bytes.data(),item.bytes,nullptr)==BS_UNCOVERED);
            CHECK(bytes==before && std::memcmp(&peer,&saved,sizeof(peer))==0);
        }
    }
    std::array<u8,0xe1> bytes{};
    CHECK(rf::InspectDefensePayload(nullptr,4,bytes.data(),0xe1,nullptr)==BS_DROP);
    CHECK(rf::InspectDefensePayload(nullptr,4,bytes.data(),0xe0,nullptr)==BS_UNCOVERED);
    CHECK(rf::InspectDefensePayload(nullptr,0x31,bytes.data(),0x18,nullptr)==BS_DROP);
    CHECK(rf::InspectDefensePayload(nullptr,0x31,bytes.data(),0x19,nullptr)==BS_DROP);
    bytes[4]=1;
    CHECK(rf::InspectDefensePayload(nullptr,0x31,bytes.data(),0x19,nullptr)==BS_UNCOVERED);
    bytes[0]=1;
    CHECK(rf::InspectDefensePayload(nullptr,0x31,bytes.data(),0x19,nullptr)==BS_DROP);
}
void EventWithoutPeer() {
    for(unsigned inactive=0;inactive<2;++inactive) {
        auto peer=Peer();peer.active=0;const auto before=peer;
        auto* selected=inactive?&peer:nullptr;
        std::array<u32,5> words{6,0,0,0,0};const auto original=words;
        CHECK(rf::InspectDefensePayload(selected,0xe,reinterpret_cast<u8*>(words.data()),20,nullptr)==BS_ALLOW);
        for(u32 length:{0u,1u,19u,21u})
            CHECK(rf::InspectDefensePayload(selected,0xe,reinterpret_cast<u8*>(words.data()),length,nullptr)==BS_DROP);
        CHECK(words==original);
        words[0]=58;
        CHECK(rf::InspectDefensePayload(selected,0xe,reinterpret_cast<u8*>(words.data()),20,nullptr)==BS_DROP);
        for(const auto& rule:tables::rf_events) {
            words={rule.kind,rule.a,rule.b,rule.c,0};const auto bytes=words;
            const bool denied=(rule.flags&2) || ((rule.flags&0x20) && (rule.flags&1));
            CHECK(rf::InspectDefensePayload(selected,0xe,reinterpret_cast<u8*>(words.data()),20,nullptr)==
                  (rule.kind==6?BS_ALLOW:rule.kind>=58?BS_DROP:denied?BS_DROP:BS_UNCOVERED));
            CHECK(words==bytes);
        }
        CHECK(std::memcmp(&peer,&before,sizeof(peer))==0);
    }
}
void ProtocolErrorAtomicity() {
    auto facts=Facts();std::array<u8,4> bytes{1,2,3,4};const auto original=bytes;
    for(u32 count:{65u,0xffffffffu}) {
        auto peer=Peer();peer.profile.flags|=0x40000;
        peer.protocol.history_count=count;peer.protocol.sent_ms=100;
        peer.protocol.last_ms=7;peer.protocol.min_ms=8;peer.protocol.max_ms=9;
        peer.protocol.samples=2;peer.protocol.total_ms=24;peer.protocol.average_ms=12;
        const auto before=peer;
        CHECK(rf::InspectDefensePayload(&peer,0x49,bytes.data(),4,&facts)==BS_ERROR);
        CHECK(std::memcmp(&peer,&before,sizeof(peer))==0);
        CHECK(bytes==original);
    }
    for(u32 count:{0u,63u,64u}) {
        auto peer=Peer();peer.profile.flags|=0x40000;peer.protocol.history_count=count;
        Compare(0x49,bytes.data(),4,facts,peer);
    }
}
void BlockSettingsFactScope() {
    for(u32 flags:{0u,0x8000u,0x10000u,0x18000u})for(u32 marker:{0u,0x584e4b59u}) {
        std::array<u32,3> words{marker,0,0};const auto original=words;
        auto initial=Peer();initial.profile.flags=flags;
        const bool needs_settings=marker!=0x584e4b59u && flags!=0;
        for(unsigned variant=0;variant<2;++variant) {
            auto peer=initial;auto absent=Facts();absent.available=0;
            absent.block_flagged=1;absent.block_cheaters=1;
            CHECK(rf::InspectDefensePayload(&peer,0x48,reinterpret_cast<u8*>(words.data()),
                sizeof(words),variant?&absent:nullptr)==(needs_settings?BS_UNCOVERED:BS_ALLOW));
            CHECK(words==original && std::memcmp(&peer,&initial,sizeof(peer))==0);
        }
        for(u32 settings=0;settings<4;++settings) {
            auto facts=Facts();facts.block_flagged=settings&1;facts.block_cheaters=(settings>>1)&1;
            
            auto peer=initial;
            const bool blocked=marker!=0x584e4b59u &&
                (((settings&1u)!=0 && (flags&0x8000u)!=0) ||
                 ((settings&2u)!=0 && (flags&0x10000u)!=0));
            CHECK(rf::InspectDefensePayload(&peer,0x48,reinterpret_cast<u8*>(words.data()),
                sizeof(words),&facts)==(blocked?BS_DROP:BS_ALLOW));
            CHECK(words==original && std::memcmp(&peer,&initial,sizeof(peer))==0);
            Compare(0x48,reinterpret_cast<const u8*>(words.data()),sizeof(words),facts,initial);
        }
    }
}
void GrabDerivedCounterexamples() {
    auto facts=Facts();auto peer=Peer();std::array<u8,0x30> packet{};
    const u16 remote=0xd007,local=static_cast<u16>(facts.local_sid);
    std::memcpy(packet.data()+0x20,&remote,2);std::memcpy(packet.data()+0x22,&local,2);
    const auto baseline=packet;const auto unchanged=peer;unsigned legacy_witnesses=0;
    CHECK(rf::InspectDefensePayload(&peer,0x12,packet.data(),static_cast<u32>(packet.size()),&facts)==BS_ALLOW);
    
    for(bool reverse:{false,true})for(u32 at:{0u,4u,8u,12u,16u,20u,24u,28u})
        for(u32 bits:{0x7fc00001u,0x7f800000u,0xff800000u}) {
            auto bad=baseline;
            if(reverse){std::memcpy(bad.data()+0x20,&local,2);std::memcpy(bad.data()+0x22,&remote,2);}
            std::memcpy(bad.data()+at,&bits,4);const auto before=bad;
            auto old=peer;auto old_bytes=bad;auto env=Environment(facts);
            if(application_dispatch(&old,0x12,old_bytes.data(),static_cast<u32>(old_bytes.size()),&env)==BS_ALLOW)++legacy_witnesses;
            CHECK(rf::InspectDefensePayload(&peer,0x12,bad.data(),static_cast<u32>(bad.size()),&facts)==BS_DROP);
            CHECK(rf::InspectDefensePayload(nullptr,0x12,bad.data(),static_cast<u32>(bad.size()),nullptr)==BS_DROP);
            CHECK(bad==before && !std::memcmp(&peer,&unchanged,sizeof(peer)));
        }
    CHECK(legacy_witnesses>0); 
    for(bool reverse:{false,true})for(float delta:{-3.0f,0.0f,3.0f,std::nextafter(3.0f,4.0f)}) {
        auto good=baseline;
        if(reverse){std::memcpy(good.data()+0x20,&local,2);std::memcpy(good.data()+0x22,&remote,2);}
        for(u32 at:{0u,4u,8u,16u,20u,24u})std::memcpy(good.data()+at,&delta,4);
        CHECK(rf::InspectDefensePayload(&peer,0x12,good.data(),static_cast<u32>(good.size()),&facts)==
              (3.0*delta*delta>9.0?BS_DROP:BS_ALLOW));
    }
    for(u32 axis=0;axis<3;++axis)for(bool local_fact:{false,true}) {
        auto unavailable=facts;
        (local_fact?unavailable.grab.local_position[axis]:unavailable.grab.peer_position[axis])=std::numeric_limits<float>::quiet_NaN();
        CHECK(rf::InspectDefensePayload(&peer,0x12,packet.data(),static_cast<u32>(packet.size()),&unavailable)==BS_UNCOVERED);
    }
    
    auto unrelated=baseline;const u16 other=0xd003;const u32 nan=0x7fc00001u;
    std::memcpy(unrelated.data()+0x22,&other,2);std::memcpy(unrelated.data(),&nan,4);
    CHECK(rf::InspectDefensePayload(&peer,0x12,unrelated.data(),static_cast<u32>(unrelated.size()),&facts)==BS_DROP);
    std::memset(unrelated.data(),0,sizeof(nan));
    CHECK(rf::InspectDefensePayload(&peer,0x12,unrelated.data(),static_cast<u32>(unrelated.size()),&facts)==BS_ALLOW);
    CHECK(rf::InspectDefensePayload(&peer,0x12,packet.data(),static_cast<u32>(packet.size()),nullptr)==BS_UNCOVERED);
    std::printf("derived_grab_cases=48, legacy_nan_allow_witnesses=%u\n",legacy_witnesses);
}
}
void CeStatPortCases() {
    using rf::stats::Verdict;
    std::array<u8,0x1a4> profile{};
    const auto put=[&](u32 at,u32 value){std::memcpy(profile.data()+at,&value,4);};
    for(const auto at:rf::stats::AttributeOffsets)put(static_cast<u32>(at),10);
    put(0x54,1);const u16 name='A';std::memcpy(profile.data()+0x5c,&name,2);
    for(u32 excluded:{0u,99u,100u,0xffffffffu}) {
        put(0x4c,excluded);const auto before=profile;
        CHECK(rf::stats::Inspect(profile.data(),profile.size()).verdict==Verdict::Consistent);
        auto peer=Peer();CHECK(rf::InspectDefensePayload(&peer,8,profile.data(),static_cast<u32>(profile.size()),nullptr)==BS_MODIFY);
        CHECK(!(peer.profile.flags&0x100000) && peer.profile.soul_level==1);profile=before;
    }
    for(const auto at:rf::stats::AttributeOffsets) {
        for(u32 invalid:{100u,0xffffffffu}) {
            const auto before=profile;put(static_cast<u32>(at),invalid);
            CHECK(rf::stats::Inspect(profile.data(),profile.size()).verdict==Verdict::AttributeOutOfRange);
            auto peer=Peer();CHECK(rf::InspectDefensePayload(&peer,8,profile.data(),static_cast<u32>(profile.size()),nullptr)==BS_MODIFY);
            CHECK(peer.profile.flags&0x100000);profile=before;
        }
    }
    for(u32 reported:{0u,2u,0x10001u,0xffffffffu}) {
        put(0x54,reported);CHECK(rf::stats::Inspect(profile.data(),profile.size()).verdict==Verdict::LevelMismatch);
    }
    for(const auto at:rf::stats::AttributeOffsets)put(static_cast<u32>(at),99);
    put(0x54,802);CHECK(rf::stats::Inspect(profile.data(),profile.size()).verdict==Verdict::Consistent);
    for(const auto at:rf::stats::AttributeOffsets)put(static_cast<u32>(at),0);
    put(0x54,0xffffffa7u);CHECK(rf::stats::Inspect(profile.data(),profile.size()).verdict==Verdict::LevelMismatch);
    for(u32 size=0;size<rf::stats::RequiredBytes;++size)
        CHECK(rf::stats::Inspect(profile.data(),size).verdict==Verdict::Unavailable);
    CHECK(rf::stats::Inspect(nullptr,profile.size()).verdict==Verdict::Unavailable);
}
void RemoteAnriEventPolicy() {
    constexpr u32 event_id=0x00d121ac; 
    for(u32 context=0;context<5;++context)for(u32 member=0;member<3;++member)
        for(u16 mode:{u16(1),u16(2)})for(u32 selector:{0u,0xffffffffu}) {
            auto facts=Facts();facts.available=context<2?0:BS_FACT_MAP;
            facts.map={context==3?0u:1u,context==4?0u:1u,30};
            const auto facts_before=facts;const auto* observed=context?&facts:nullptr;
            auto peer=Peer();peer.active=member==2;const auto peer_before=peer;
            auto* selected=member?&peer:nullptr;
            fixture::Bytes packet(mode==1?32:36,0xa5);
            fixture::Put<u16>(packet,0,0);fixture::Put(packet,2,mode);
            fixture::Put<u32>(packet,4,static_cast<u32>(packet.size())-0x18);
            fixture::Put(packet,8,event_id);fixture::Put(packet,0x10,selector);
            const auto original=packet;
            CHECK(rf::InspectDefensePayload(selected,0x31,packet.data(),static_cast<u32>(packet.size()),observed)==BS_DROP);
            CHECK(packet==original && !std::memcmp(&peer,&peer_before,sizeof(peer)) &&
                  !std::memcmp(&facts,&facts_before,sizeof(facts)));
        }
    
    for(u16 mode:{u16(0),u16(1),u16(2),u16(0xffff)})for(u32 body:{1u,7u,8u,12u,64u}) {
        fixture::Bytes packet(0x18+body,0);fixture::Put(packet,2,mode);
        fixture::Put(packet,4,body);fixture::Put(packet,8,event_id);
        CHECK(rf::InspectDefensePayload(nullptr,0x31,packet.data(),static_cast<u32>(packet.size()),nullptr)==BS_DROP);
    }
    
    for(const auto& rule:tables::rf_map_events)for(u16 mode:{u16(1),u16(2)}) {
        CHECK(rule.id!=event_id);
        auto facts=Facts();facts.available=BS_FACT_MAP;facts.map={1,1,rule.area};
        fixture::Bytes packet(mode==1?32:36,0);fixture::Put(packet,2,mode);
        fixture::Put<u32>(packet,4,static_cast<u32>(packet.size())-0x18);fixture::Put(packet,8,rule.id);
        const auto original=packet;
        CHECK(rf::InspectDefensePayload(nullptr,0x31,packet.data(),static_cast<u32>(packet.size()),&facts)==BS_ALLOW);
        facts.map.is_host=0;
        CHECK(rf::InspectDefensePayload(nullptr,0x31,packet.data(),static_cast<u32>(packet.size()),&facts)==BS_ALLOW);
        CHECK(rf::InspectDefensePayload(nullptr,0x31,packet.data(),static_cast<u32>(packet.size()),nullptr)==BS_UNCOVERED);
        CHECK(packet==original);
    }
    
    auto facts=Facts();facts.available=BS_FACT_MAP;facts.map.is_host=0;
    fixture::Bytes adjacent(32,0);fixture::Put<u16>(adjacent,2,1);fixture::Put<u32>(adjacent,4,8);
    fixture::Put<u32>(adjacent,8,event_id+1);
    CHECK(rf::InspectDefensePayload(nullptr,0x31,adjacent.data(),32,&facts)==BS_ALLOW);
    CHECK(rf::InspectDefensePayload(nullptr,0x31,adjacent.data(),32,nullptr)==BS_UNCOVERED);
    fixture::Bytes other(0xb0,0);fixture::Put(other,8,event_id);
    CHECK(rf::InspectDefensePayload(nullptr,0x14,other.data(),static_cast<u32>(other.size()),nullptr)==BS_ALLOW);
}
namespace {
using HitEffects = std::array<int,5>;
struct BulletTestRow {
    int id;
    std::array<u32,64> words;
};


constexpr BulletTestRow hit_rows[]{
#include "rf_bullet_hit_rows.inc"
};

void BulletHitEffectCases() {
    constexpr u32 count=static_cast<u32>(std::size(hit_rows));
    constexpr u32 first_row=0x40+24*count;
    constexpr u32 strings_at=first_row+count*256;
    constexpr u32 param_size=strings_at+16;
    constexpr u32 index_at=(param_size+15u)&~15u;
    constexpr u32 header=16;
    fixture::Bytes table(header+index_at+count*8),holder(0x70),file(0x70),repository(0x400);
    const auto address=[](const void* p){return reinterpret_cast<std::uintptr_t>(p);};
    const auto repo_address=address(repository.data());
    fixture::Put<u32>(repository,11*0x48+0x68,1);
    fixture::Put(repository,11*0x48+0x70,address(holder.data()));
    fixture::Put(holder,0x68,address(file.data()));
    fixture::Put(file,0x68,address(table.data()+header));
    fixture::Put(table,0,param_size);
    fixture::Put(table,header,strings_at);
    fixture::Put<u16>(table,header+8,3);
    fixture::Put<u16>(table,header+0xa,count);
    fixture::Put<u64>(table,header+0x10,strings_at);
    table[header+0x2d]=0x85;
    table[header+0x2e]=7;
    fixture::Put<u64>(table,header+0x30,first_row);
    std::memcpy(table.data()+header+strings_at,"BULLET_PARAM_ST",16);
    for(u32 i=0;i<count;++i) {
        const auto& row=hit_rows[i];
        const u32 position=first_row+i*256, entry=header+0x40+i*24;
        fixture::Put(table,entry,row.id);
        fixture::Put<u64>(table,entry+8,position);
        fixture::Put(table,header+position,row.words);
        fixture::Put(table,header+index_at+i*8,row.id);
        fixture::Put(table,header+index_at+i*8+4,i);
    }

    auto peer=Peer();
    const auto slot=address(&repo_address);
    const auto inspect=[&](int id,int behavior,int weapon,bool has_bullet,const HitEffects& effects,
                           int expected,std::uintptr_t row_source,
                           const std::array<int,3>& weapon_effects={-1,-1,-1}) {
        fixture::Bytes hit(0xb0);
        hit[0x3b]=has_bullet?2:0;
        fixture::Put(hit,0x40,behavior);
        fixture::Put(hit,0x44,id);
        fixture::Put(hit,0x4c,effects);
        fixture::Put(hit,0x60,weapon_effects);
        fixture::Put(hit,0x70,weapon);
        const auto original=hit;
        const auto flags=peer.profile.flags;
        rf::CheatReasonTrace trace{};
        rf::CheatReasonScope scope(&peer.profile,&trace);
        CHECK(rf::InspectReportedHit(&peer,hit.data(),static_cast<u32>(hit.size()),row_source)==expected);
        CHECK(hit==original && peer.profile.flags==flags);
        CHECK(trace.reasons==0 && !trace.suspect_light && trace.light_detail==0);
    };

    
    for(int level=0;level<5;++level) {
        const int id=13730000+100*level;
        inspect(id,id,13210000,false,{103730000+100*level},BS_ALLOW,slot);
    }
    
    inspect(850,101105300,14040000,true,{130004450},BS_ALLOW,slot);
    
    inspect(850,101105300,14040000,true,{130004450},BS_ALLOW,slot,{-1,130004451,-1});
    inspect(850,101105300,14040000,true,{130004451},BS_ALLOW,slot);
    inspect(851,101105300,14040000,true,{130004462},BS_ALLOW,slot);
    const HitEffects four_effects{103508000,103508100,103508200,103508300};
    inspect(13508000,-1,13210000,true,four_effects,BS_ALLOW,slot);
    
    for(std::size_t i=0;i<four_effects.size();++i) {
        auto changed=four_effects;
        changed[i]=four_effects[(i+1)%4];
        inspect(13508000,-1,13210000,true,changed,BS_DROP,slot);
    }
    inspect(850,101105300,14040000,true,{},BS_ALLOW,slot);
    inspect(850,101105300,14040000,true,{-1,-1,-1,-1,-1},BS_ALLOW,slot);
    
    inspect(100092300,103635700,9230000,true,{},BS_ALLOW,slot);
    inspect(100092301,103635700,9230000,true,{},BS_ALLOW,slot);
    inspect(100161500,102711702,16150000,true,{},BS_ALLOW,slot);
    
    inspect(855,101105405,14040000,true,{130004460},BS_ALLOW,slot);
    inspect(851,101105300,14040000,true,{130004450},BS_ALLOW,0);
    peer.active=false;
    inspect(851,101105300,14040000,true,{130004450},BS_ALLOW,slot);
    peer.active=true;
    
    inspect(851,101105300,14040000,true,{130004450},BS_DROP,slot);
    
    table[header+first_row+256+32]^=1;
    inspect(851,101105300,14040000,true,{130004450},BS_ALLOW,slot);
    table[header+first_row+256+32]^=1;
    
    fixture::Put<int>(table,header+first_row+256+0x6c,130004451);
    inspect(851,101105300,14040000,true,{130004450},BS_ALLOW,slot);
}
}
int main() {
    BulletHitEffectCases();
    RemoteAnriEventPolicy();
    CeStatPortCases();
    GrabDerivedCounterexamples();
    OriginalFlagSideEffects();EquipmentRingState();EquipmentIdentityPrerequisite();NpcHostRoleScope();NpcDamageFlagScope();WireAdmissionWithoutState();FactsAndMissing();EventFactScope();EventWithoutPeer();BlockSettingsFactScope();ProtocolErrorAtomicity();Differential();GuardPages();JoinWithoutObjects();StopBeforeGateAcquired(false);StopBeforeGateAcquired(true);
    std::printf("{\"suite\":\"rewritten_defense_kernel\",\"result\":\"PASS\",\"checks\":%llu,\"legacy_C_cases\":%llu,\"guard_page_cases\":%llu,\"legacy_missing_parser_cases\":%llu,"
        "\"nonnull_unreadable_identity_cases\":22,\"native_reads\":%u,\"game_accessed\":false,\"native_parsers_called\":false}\n",checks,differential,guarded,legacy_missing,read_calls);
}
