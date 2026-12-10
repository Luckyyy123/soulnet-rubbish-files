#include "rf/cheat_reasons.hpp"
#include "rf/critical_damage.hpp"
#if defined(_MSC_VER) && defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#endif
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

namespace rules {
#include "../src/static_tables.inc"
}
namespace {
unsigned checks=0;
u64 covered=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL cheat reason line %d: %s\n",__LINE__,#x);std::abort();}}while(0)
ConnectionState Peer(u32 flags=0) {
    ConnectionState p{};p.active=1;p.generation=9;p.transport=17;
    p.profile.steam_id=0x123456789abcdef0;p.profile.online_id=7;p.profile.flags=flags;
    for(auto& ring:p.profile.rings)ring=0xffffffffu;
    return p;
}
BsDefenseFacts Facts(u32 available) {
    BsDefenseFacts f{};f.size=sizeof(f);f.version=1;f.available=available;f.host_id=2;return f;
}
template<class T>void Store(std::vector<u8>& bytes,std::size_t at,T value) {
    CHECK(at<=bytes.size() && sizeof(value)<=bytes.size()-at);
    std::memcpy(bytes.data()+at,&value,sizeof(value));
}
std::vector<u8> Words(std::initializer_list<u32> values) {
    std::vector<u8> bytes(values.size()*4);std::size_t at=0;
    for(const auto value:values){Store(bytes,at,value);at+=4;}return bytes;
}
std::vector<u8> Profile(u16 name='A',u32 attribute=10,u32 level=1) {
    std::vector<u8> bytes(0x1a4);
    constexpr std::array<std::size_t,9> Attributes{0x2c,0x30,0x34,0x38,0x3c,0x40,0x44,0x48,0x50};
    for(const auto offset:Attributes)Store(bytes,offset,u32{10});
    Store(bytes,0x2c,attribute);Store(bytes,0x54,level);Store(bytes,0x5c,name);return bytes;
}
struct Result {ConnectionState peer;std::vector<u8> bytes;int decision;u64 reasons;};
Result Parity(u32 message,const std::vector<u8>& input,const BsDefenseFacts* facts,
    const ConnectionState& initial,int expected,u64 expected_reasons) {
    auto ordinary=initial,explained=initial;auto old_bytes=input,new_bytes=input;
    const auto before_facts=facts?*facts:BsDefenseFacts{};
    const int old_decision=rf::InspectDefensePayload(&ordinary,message,old_bytes.data(),static_cast<u32>(old_bytes.size()),facts);
    rf::CheatReasonTrace trace{~u64{0}};
    const int new_decision=rf::InspectDefensePayloadExplained(&explained,message,new_bytes.data(),static_cast<u32>(new_bytes.size()),facts,&trace);
    CHECK(old_decision==expected && new_decision==old_decision);
    CHECK(old_bytes==new_bytes);
    CHECK(!std::memcmp(&ordinary,&explained,sizeof(ordinary)));
    CHECK(!facts || !std::memcmp(facts,&before_facts,sizeof(before_facts)));
    CHECK(trace.reasons==expected_reasons);
    CHECK(!(trace.reasons&~rf::CheatReasonMaskAll));
    if(trace.reasons)CHECK(explained.profile.flags&0x100000u);
    covered|=trace.reasons;
    return {explained,std::move(new_bytes),new_decision,trace.reasons};
}
const EventRule& EventRuleFor(u32 required,u32 excluded) {
    for(const auto& rule:rules::rf_events)
        if(rule.kind!=6 && rule.kind<58 && (rule.flags&required)==required && !(rule.flags&excluded))return rule;
    CHECK(false);return rules::rf_events[0];
}
std::vector<u8> Event(const EventRule& rule) {return Words({rule.kind,rule.a,rule.b,rule.c,0});}
void ProfileCases() {
    const auto ordinary=Peer();
    Parity(8,Profile('A',100),nullptr,ordinary,BS_MODIFY,rf::CheatReasonBit(BS_CHEAT_ATTRIBUTE_RANGE));
    Parity(8,Profile('A',10,2),nullptr,ordinary,BS_MODIFY,rf::CheatReasonBit(BS_CHEAT_LEVEL_MISMATCH));
    Parity(8,Profile(0),nullptr,ordinary,BS_MODIFY,rf::CheatReasonBit(BS_CHEAT_EMPTY_NAME));
    Parity(8,Profile('<'),nullptr,ordinary,BS_MODIFY,rf::CheatReasonBit(BS_CHEAT_UNSAFE_NAME));
    Parity(8,Profile('%',100),nullptr,ordinary,BS_MODIFY,
        rf::CheatReasonBit(BS_CHEAT_UNSAFE_NAME)|rf::CheatReasonBit(BS_CHEAT_ATTRIBUTE_RANGE));
    
    Parity(8,Profile(),nullptr,ordinary,BS_MODIFY,0);
    Parity(8,Profile('%'),nullptr,Peer(0x100010),BS_DROP,0);
}
void EquipmentCases() {
    auto equipment=std::vector<u8>(0x90);Store(equipment,0,u32{0x80000000});
    Parity(0xc,equipment,nullptr,Peer(),BS_UNCOVERED,rf::CheatReasonBit(BS_CHEAT_INVALID_ONLINE_ID));
    equipment.assign(0x90,0);Store(equipment,0,u32{7});
    Parity(0xc,equipment,nullptr,Peer(0x120),BS_UNCOVERED,rf::CheatReasonBit(BS_CHEAT_DRAGON_ARMOUR));
    auto weapon=Facts(BS_FACT_WEAPON_UPGRADES);weapon.equipment.weapon_valid[0]=1;weapon.equipment.weapon_upgrade[0]=10;
    auto peer=Peer(0x30);peer.profile.max_upgrade=5;
    Parity(0xc,equipment,&weapon,peer,BS_UNCOVERED,rf::CheatReasonBit(BS_CHEAT_WEAPON_UPGRADE));
    peer=Peer(0x110);peer.profile.max_upgrade=5;Store(equipment,0,u32{0x80000000});
    Parity(0xc,equipment,&weapon,peer,BS_UNCOVERED,
        rf::CheatReasonBit(BS_CHEAT_INVALID_ONLINE_ID)|rf::CheatReasonBit(BS_CHEAT_DRAGON_ARMOUR)|rf::CheatReasonBit(BS_CHEAT_WEAPON_UPGRADE));
    auto dragon=Words({0,0,3610});
    Parity(0x24,dragon,nullptr,Peer(0x20),BS_ALLOW,rf::CheatReasonBit(BS_CHEAT_DRAGON_ARMOUR));
}
void RoleCases() {
    Parity(0xb,Words({14}),nullptr,Peer(),BS_ALLOW,rf::CheatReasonBit(BS_CHEAT_ILLEGAL_ROLE));
    auto changed=Peer(0x40);changed.character_type=1;
    Parity(0xb,Words({2}),nullptr,changed,BS_DROP,rf::CheatReasonBit(BS_CHEAT_ROLE_CHANGE));
    changed=Peer(0x40);changed.character_type=0;
    Parity(0xb,Words({8}),nullptr,changed,BS_ALLOW,0);
    
    Parity(0xb,Words({14}),nullptr,Peer(0x100000),BS_ALLOW,rf::CheatReasonBit(BS_CHEAT_ILLEGAL_ROLE));
}
void EventCases() {
    auto peer=Peer();
    auto& forbidden=EventRuleFor(2,0);
    Parity(0xe,Event(forbidden),nullptr,peer,BS_DROP,rf::CheatReasonBit(BS_CHEAT_FORBIDDEN_EVENT));
    auto& host=EventRuleFor(0x20,3);
    auto host_facts=Facts(BS_FACT_EVENT_HOST);
    Parity(0xe,Event(host),&host_facts,peer,BS_DROP,rf::CheatReasonBit(BS_CHEAT_EVENT_HOST_ONLY));
    Parity(0xe,Event(host),nullptr,peer,BS_UNCOVERED,0);
    auto& permission=EventRuleFor(0x40,0x22);
    auto permission_facts=Facts(BS_FACT_EVENT_HOST|BS_FACT_EVENT_MAP);
    Parity(0xe,Event(permission),&permission_facts,peer,BS_DROP,rf::CheatReasonBit(BS_CHEAT_EVENT_PERMISSION));
    auto& death=EventRuleFor(0x80,0x62);
    auto death_facts=Facts(BS_FACT_EVENT_SESSION_TYPE);
    Parity(0xe,Event(death),&death_facts,Peer(0x800),BS_DROP,rf::CheatReasonBit(BS_CHEAT_DUPLICATE_DEATH));
    auto& network=EventRuleFor(8,0xe2);
    peer.profile.online_id=network.c==7?8:7;
    Parity(0xe,Event(network),nullptr,peer,BS_DROP,rf::CheatReasonBit(BS_CHEAT_EVENT_NETWORK_ID));
    Parity(0xe,Words({57,0xfefefefe,0,0,0}),nullptr,Peer(),BS_DROP,0);
    peer.active=0;
    Parity(0xe,Event(forbidden),nullptr,peer,BS_DROP,0);
}
void TargetAndBulletCases() {
    auto damage=Facts(BS_FACT_DAMAGE);damage.damage.target_exists=1;damage.damage.target_is_player=1;
    std::vector<u8> packet(0xc0);
    Parity(0x15,packet,&damage,Peer(),BS_DROP,rf::CheatReasonBit(BS_CHEAT_PLAYER_DAMAGE_CHANNEL));
    damage.damage.target_is_player=0;damage.damage.is_host=1;damage.damage.target_protected=1;
    Parity(0x15,packet,&damage,Peer(),BS_DROP,rf::CheatReasonBit(BS_CHEAT_PROTECTED_NPC));
    damage.damage.target_exists=0;
    Parity(0x15,packet,&damage,Peer(),BS_DROP,0);
    Store(packet,0,u16{0xffff});damage.damage.target_exists=1;damage.damage.target_is_player=1;
    Parity(0x15,packet,&damage,Peer(),BS_DROP,0);
    CHECK(std::size(rules::rf_denied_bullets)>0);
    for(const auto message:{0x3fu,0x40u}) {
        const u32 stride=message==0x3f?0xd0u:0x100u;
        packet.assign(1+stride,0);packet[0]=1;Store(packet,0xa9,rules::rf_denied_bullets[0]);
        Parity(message,packet,nullptr,Peer(),BS_DROP,rf::CheatReasonBit(BS_CHEAT_FORBIDDEN_BULLET));
        Parity(message,packet,nullptr,Peer(0x100000),BS_DROP,rf::CheatReasonBit(BS_CHEAT_FORBIDDEN_BULLET));
        packet[0]=2;Parity(message,packet,nullptr,Peer(),BS_DROP,0);
    }
    packet.assign(0x20,0);Store(packet,4,u32{8});Store(packet,8,u32{13705644});
    Parity(0x31,packet,nullptr,Peer(),BS_DROP,0);
    Parity(0x14,std::vector<u8>(0xb0),nullptr,Peer(),BS_ALLOW,0);
}
void TraceLifecycleCases() {
    auto peer=Peer();rf::CheatReasonTrace trace{~u64{0}};
    CHECK(rf::InspectDefensePayloadExplained(&peer,8,nullptr,0x1a4,nullptr,&trace)==BS_DROP);
    CHECK(trace.reasons==0 && !(peer.profile.flags&0x100000));
    auto facts=Facts(0);facts.version=2;auto bytes=Words({14});
    trace.reasons=~u64{0};
    CHECK(rf::InspectDefensePayloadExplained(&peer,0xb,bytes.data(),static_cast<u32>(bytes.size()),&facts,&trace)==BS_ERROR);
    CHECK(trace.reasons==0 && !(peer.profile.flags&0x100000));
    CHECK(rf::InspectDefensePayloadExplained(nullptr,0xb,bytes.data(),static_cast<u32>(bytes.size()),nullptr,&trace)==BS_UNCOVERED);
    CHECK(trace.reasons==0);
    auto a=Peer(),b=Peer();rf::CheatReasonTrace outer{},inner{};
    {
        rf::CheatReasonScope scope(&a.profile,&outer);
        rf::MarkCheating(a.profile,BS_CHEAT_EMPTY_NAME);
        rf::MarkCheating(b.profile,BS_CHEAT_UNSAFE_NAME);
        {
            rf::CheatReasonScope nested(&b.profile,&inner);
            rf::MarkCheating(a.profile,BS_CHEAT_ATTRIBUTE_RANGE);
            rf::MarkCheating(b.profile,BS_CHEAT_INVALID_ONLINE_ID);
        }
        rf::MarkCheating(a.profile,BS_CHEAT_ILLEGAL_ROLE);
        
        auto local=Words({14});rf::CheatReasonTrace call{};
        CHECK(rf::InspectDefensePayloadExplained(&a,0xb,local.data(),static_cast<u32>(local.size()),nullptr,&call)==BS_ALLOW);
        CHECK(call.reasons==rf::CheatReasonBit(BS_CHEAT_ILLEGAL_ROLE));
        rf::MarkCheating(a.profile,BS_CHEAT_WEAPON_UPGRADE);
    }
    CHECK(outer.reasons==(rf::CheatReasonBit(BS_CHEAT_EMPTY_NAME)|rf::CheatReasonBit(BS_CHEAT_ILLEGAL_ROLE)|rf::CheatReasonBit(BS_CHEAT_WEAPON_UPGRADE)));
    CHECK(inner.reasons==rf::CheatReasonBit(BS_CHEAT_INVALID_ONLINE_ID));
    const auto retained=outer.reasons;rf::MarkCheating(a.profile,BS_CHEAT_FORBIDDEN_EVENT);
    CHECK(outer.reasons==retained);
    CHECK(rf::CheatReasonBit(static_cast<BsCheatReason>(999))==0);
}
#if defined(_MSC_VER) && defined(_WIN32)


__declspec(noinline) DWORD FaultedExplanation(ConnectionState* peer,u8* bytes,rf::CheatReasonTrace* trace) {
    __try {
        (void)rf::InspectDefensePayloadExplained(peer,0xb,bytes,4,nullptr,trace);
        return 0;
    } __except(GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH) {
        return GetExceptionCode();
    }
}
void FaultedScopeRestoration() {
    auto* const noaccess=static_cast<u8*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_NOACCESS));
    CHECK(noaccess!=nullptr);
    auto peer=Peer();rf::CheatReasonTrace faulted{~u64{0}},next{};
    const auto role=Words({14});auto bytes=role;
    
    
    CHECK(FaultedExplanation(&peer,noaccess,&faulted)==EXCEPTION_ACCESS_VIOLATION);
    CHECK(!faulted.reasons && !peer.profile.flags);
    rf::MarkCheating(peer.profile,BS_CHEAT_EMPTY_NAME);
    CHECK(!faulted.reasons);
    CHECK(rf::InspectDefensePayloadExplained(&peer,0xb,bytes.data(),4,nullptr,&next)==BS_ALLOW);
    CHECK(next.reasons==rf::CheatReasonBit(BS_CHEAT_ILLEGAL_ROLE) && !faulted.reasons);
    rf::MarkCheating(peer.profile,BS_CHEAT_WEAPON_UPGRADE);
    CHECK(next.reasons==rf::CheatReasonBit(BS_CHEAT_ILLEGAL_ROLE) && !faulted.reasons);
    peer=Peer();rf::CheatReasonTrace outer{};faulted.reasons=~u64{0};next.reasons=0;
    {
        rf::CheatReasonScope scope(&peer.profile,&outer);
        rf::MarkCheating(peer.profile,BS_CHEAT_EMPTY_NAME);
        const auto before=peer.profile.flags;
        CHECK(FaultedExplanation(&peer,noaccess,&faulted)==EXCEPTION_ACCESS_VIOLATION);
        CHECK(!faulted.reasons && peer.profile.flags==before);
        rf::MarkCheating(peer.profile,BS_CHEAT_WEAPON_UPGRADE);
        CHECK(outer.reasons==(rf::CheatReasonBit(BS_CHEAT_EMPTY_NAME)|rf::CheatReasonBit(BS_CHEAT_WEAPON_UPGRADE)) && !faulted.reasons);
        CHECK(rf::InspectDefensePayloadExplained(&peer,0xb,bytes.data(),4,nullptr,&next)==BS_ALLOW);
        CHECK(next.reasons==rf::CheatReasonBit(BS_CHEAT_ILLEGAL_ROLE));
        rf::MarkCheating(peer.profile,BS_CHEAT_FORBIDDEN_EVENT);
        CHECK(outer.reasons==(rf::CheatReasonBit(BS_CHEAT_EMPTY_NAME)|rf::CheatReasonBit(BS_CHEAT_WEAPON_UPGRADE)|
              rf::CheatReasonBit(BS_CHEAT_FORBIDDEN_EVENT)) && !faulted.reasons &&
              next.reasons==rf::CheatReasonBit(BS_CHEAT_ILLEGAL_ROLE));
    }
    const auto retained=outer.reasons;rf::MarkCheating(peer.profile,BS_CHEAT_PROTECTED_NPC);
    CHECK(outer.reasons==retained && !faulted.reasons && next.reasons==rf::CheatReasonBit(BS_CHEAT_ILLEGAL_ROLE));
    CHECK(VirtualFree(noaccess,0,MEM_RELEASE)!=FALSE);
}
#endif
void ThreadIsolation() {
    auto a=Peer(),b=Peer();rf::CheatReasonTrace one{},two{};std::atomic<unsigned> phase{0};
    {
        rf::CheatReasonScope outer(&a.profile,&one);
        std::thread other([&](){
            rf::CheatReasonScope own(&b.profile,&two);phase.store(1,std::memory_order_release);
            while(phase.load(std::memory_order_acquire)!=2)std::this_thread::yield();
            rf::MarkCheating(b.profile,BS_CHEAT_LEVEL_MISMATCH);
        });
        while(phase.load(std::memory_order_acquire)!=1)std::this_thread::yield();
        rf::MarkCheating(a.profile,BS_CHEAT_FORBIDDEN_BULLET);
        phase.store(2,std::memory_order_release);other.join();
    }
    CHECK(one.reasons==rf::CheatReasonBit(BS_CHEAT_FORBIDDEN_BULLET));
    CHECK(two.reasons==rf::CheatReasonBit(BS_CHEAT_LEVEL_MISMATCH));
}
}
int main() {
    auto hit=[](int behavior,int attack,int weapon) {
        std::vector<u8> b(0xb0);Store(b,64,behavior);Store(b,68,attack);Store(b,112,weapon);return b;
    };
    Parity(0x14,hit(1,11200000,6040000),nullptr,Peer(),BS_DROP,rf::CheatReasonBit(BS_CHEAT_SPELL_WEAPON));
    Parity(0x14,hit(1,501,6040000),nullptr,Peer(),BS_DROP,rf::CheatReasonBit(BS_CHEAT_BOW_WEAPON));
    Parity(0x14,hit(1,100010820,6040000),nullptr,Peer(),BS_DROP,rf::CheatReasonBit(BS_CHEAT_SKILL_WEAPON));
    Parity(0x14,hit(102511715,100062610,6270000),nullptr,Peer(),BS_ALLOW,0);
    Parity(0x14,hit(102604725,100062610,6260000),nullptr,Peer(),BS_ALLOW,0);
    auto check_light=[&](int behavior,int attack,int weapon,bool expected) {
        auto b=hit(behavior,attack,weapon);auto peer=Peer();rf::CheatReasonTrace trace{};
        CHECK(rf::InspectDefensePayloadExplained(&peer,0x14,b.data(),0xb0,nullptr,&trace)==BS_ALLOW);
        CHECK(trace.suspect_light==expected && !trace.reasons && !(peer.profile.flags&0x100000u));
    };
    check_light(102000000,2000000,6040000,true);check_light(102000000,2000000,1020000,false);
    check_light(102000000,2000010,6040000,false);
    check_light(102000000,2000000,2000000,true);

    {
        rf::critical::Evidence proof{};
        auto peer=Peer(0x20);peer.profile.online_id=7;peer.position.xyz[0]=20;
        rf::LocalGrabValues me{true,0xd002,{}};
        std::vector<u8> grab(0x30);
        
        for(const u32 action : {100u,101u}){
            for(const bool local_attacks : {false,true}){
                const u16 victim=local_attacks?0xd007:0xd002;
                const u16 attacker=local_attacks?0xd002:0xd007;
                Store(grab,32,victim);Store(grab,34,attacker);Store(grab,36,action);
                const auto roles=rf::critical::ThrowParticipants::Read(grab.data());
                CHECK(roles.attacker==attacker && roles.victim==victim);
                CHECK(!roles.NeedsLocalVictimCheck(attacker));
                CHECK(!(roles.NeedsLocalVictimCheck(0xd007) && roles.victim==me.sid));
                peer.position.xyz[0]=1;
                proof.position_time=1000;
                proof.OnThrow(grab.data(),0x30,false,me,peer,1001);
                CHECK(!proof.Reject(me,peer,1002));
            }
        }
        
        peer.position.xyz[0]=20;
        proof.OnThrow(grab.data(),0x30,true,me,peer,1001);
        CHECK(!proof.Reject(me,peer,1002));
        Store<u16>(grab,32,0xd002);Store<u16>(grab,34,0xd007);Store<u32>(grab,36,100);
        CHECK(rf::critical::ThrowParticipants::Read(grab.data()).NeedsLocalVictimCheck(0));
        proof.position_time=1000;
        CHECK(!proof.Reject(me,peer,1000));
        proof.OnThrow(grab.data(),0x30,true,me,peer,1001);
        CHECK(proof.Reject(me,peer,1010) && proof.Reject(me,peer,1020));
        CHECK(!proof.Reject(me,peer,1400));
        auto crit=hit(102000510,2000510,1020000), normal=hit(102000000,2000000,1020000);
        CHECK(rf::critical::IsDamage(crit.data(),0xb0) && !rf::critical::IsDamage(normal.data(),0xb0));
        auto arrow=hit(1,501,14010000);
        CHECK(!rf::critical::IsOrdinaryMelee(crit.data(),0xb0));
        CHECK(!rf::critical::IsOrdinaryMelee(arrow.data(),0xb0));
        CHECK(rf::critical::IsOrdinaryMelee(normal.data(),0xb0));
        peer.position.xyz[0]=7;
        CHECK(!proof.RemoteMelee(me,peer,1011));
        peer.position.xyz[1]=1;
        CHECK(proof.RemoteMelee(me,peer,1011) && !proof.RemoteMelee(me,peer,1400));
        peer.position.xyz[1]=0;
        peer.position.xyz[0]=1;
        CHECK(!proof.Reject(me,peer,1011));
        peer.position.xyz[0]=20;
        proof.OnThrow(grab.data(),0x30,false,me,peer,1021);
        CHECK(!proof.Reject(me,peer,1022));
    }
    ProfileCases();EquipmentCases();RoleCases();EventCases();TargetAndBulletCases();TraceLifecycleCases();ThreadIsolation();
#if defined(_MSC_VER) && defined(_WIN32)
    FaultedScopeRestoration();
#endif
    CHECK(covered==(rf::CheatReasonMaskAll & ~rf::CheatReasonBit(BS_CHEAT_UNKNOWN)));
    std::printf("cheat reason policy: %u checks PASS; all 17 actual rule reasons, existing decisions/state/bytes preserved\n",checks);
    return 0;
}
