#include "rf/defense_kernel.h"
#include "parser_fixtures.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
unsigned checks=0;
[[noreturn]] void Fail(const char* text) {std::fprintf(stderr,"FAIL parser_policy: %s\n",text);std::exit(1);}
#define CHECK(x) do{++checks;if(!(x))Fail(#x);}while(0)
ConnectionState Peer() {ConnectionState peer{};peer.active=1;return peer;}
int Inspect(ConnectionState& peer,u32 message,fixture::Bytes& bytes,const BsDefenseFacts* facts) {
    return rf::InspectDefensePayload(&peer,message,bytes.data(),static_cast<u32>(bytes.size()),facts);
}
void Position() {
    auto peer=Peer();auto bytes=fixture::Position();const auto original=bytes;
    peer.position_flags[0]=77;peer.position_flags[1]=88;
    CHECK(Inspect(peer,1,bytes,nullptr)==BS_ALLOW);
    CHECK(bytes==original && peer.position.xyz[0]==1.25f && peer.position.xyz[1]==-2.5f && peer.position.xyz[2]==3.75f);
    CHECK(peer.position.state_a==0x1234 && peer.position.state_b==0x5678);
    CHECK(peer.position_flags[0]==77 && peer.position_flags[1]==88);
    const auto accepted=peer;
    for(u32 length=0;length<bytes.size();++length) {
        CHECK(rf::InspectDefensePayload(&peer,1,bytes.data(),length,nullptr)==BS_DROP);
        CHECK(!std::memcmp(&peer,&accepted,sizeof(peer)) && bytes==original);
    }
    bytes.push_back(0);CHECK(Inspect(peer,1,bytes,nullptr)==BS_DROP);
    CHECK(!std::memcmp(&peer,&accepted,sizeof(peer)));
    
    fixture::Bytes vector(15,0);vector[0]=1;vector[2]=1;
    CHECK(Inspect(peer,1,vector,nullptr)==BS_DROP);
    CHECK(!std::memcmp(&peer,&accepted,sizeof(peer)));
    fixture::Bytes empty(10,0);
    CHECK(Inspect(peer,1,empty,nullptr)==BS_ALLOW);
    CHECK(peer.position.xyz[0]==0 && peer.position.xyz[1]==0 && peer.position.xyz[2]==0);
    CHECK(peer.position.state_a==1 && peer.position.state_b==0);
    CHECK(peer.position_flags[0]==77 && peer.position_flags[1]==88);
    peer.active=0;const auto inactive=peer;
    
    
    CHECK(Inspect(peer,1,bytes,nullptr)==BS_DROP);
    CHECK(!std::memcmp(&peer,&inactive,sizeof(peer)));
    bytes=original;CHECK(Inspect(peer,1,bytes,nullptr)==BS_UNCOVERED);
    CHECK(bytes==original && !std::memcmp(&peer,&inactive,sizeof(peer)));
}
void Animation() {
    
    
    for(unsigned state=0;state<3;++state)for(unsigned source=0;source<2;++source) {
        auto selected=Peer();if(state==1)selected.active=0;
        auto* target=state==0?nullptr:&selected;
        auto absent=fixture::Facts();absent.available=0;
        const auto* facts=source?&absent:nullptr;
        auto frame=fixture::Animation({0x123,0x456});const auto original=frame;
        const auto before=selected;
        for(u32 length=0;length<frame.size();++length)
            CHECK(rf::InspectDefensePayload(target,0x18,frame.data(),length,facts)==BS_DROP);
        CHECK(rf::InspectDefensePayload(target,0x18,frame.data(),static_cast<u32>(frame.size()),facts)==BS_UNCOVERED);
        auto empty=fixture::Animation({});
        CHECK(rf::InspectDefensePayload(target,0x18,empty.data(),static_cast<u32>(empty.size()),facts)==BS_DROP);
        frame.push_back(0);
        CHECK(rf::InspectDefensePayload(target,0x18,frame.data(),static_cast<u32>(frame.size()),facts)==BS_DROP);
        auto expected=before;
        
        if(state==2){expected.animation.count=1;expected.animation.rows[0][0]=0x123;expected.animation.rows[0][1]=0x456;}
        frame.pop_back();CHECK(frame==original && !std::memcmp(&selected,&expected,sizeof(expected)));
    }
    auto facts=fixture::Facts();auto peer=Peer();auto bytes=fixture::Animation({0xbeef0123,0xffff0456});
    CHECK(Inspect(peer,0x18,bytes,nullptr)==BS_UNCOVERED && peer.animation.count==1);
    CHECK(Inspect(peer,0x18,bytes,&facts)==BS_ALLOW);
    CHECK(peer.animation.count==2 && peer.animation.rows[0][0]==0x123 && peer.animation.rows[0][1]==0x456);
    for(u32 i=2;i<8;++i)CHECK(peer.animation.rows[0][i]==0);
    const auto accepted=peer;
    for(u32 length=0;length<bytes.size();++length) {
        CHECK(rf::InspectDefensePayload(&peer,0x18,bytes.data(),length,&facts)==BS_DROP);
        CHECK(!std::memcmp(&peer,&accepted,sizeof(peer)));
    }
    auto empty=fixture::Animation({});CHECK(Inspect(peer,0x18,empty,&facts)==BS_DROP);
    bytes.push_back(0);CHECK(Inspect(peer,0x18,bytes,&facts)==BS_DROP);
    CHECK(!std::memcmp(&peer,&accepted,sizeof(peer)));
    peer=Peer();
    for(u32 i=0;i<10;++i) {auto frame=fixture::Animation({0xa000+i});CHECK(Inspect(peer,0x18,frame,&facts)==BS_ALLOW);}
    CHECK(peer.animation.count==8);
    for(u32 i=0;i<8;++i)CHECK(peer.animation.rows[i][0]==0xa002+i && peer.animation.rows[i][7]==0);
    for(const u16 previous:{u16(0x831),u16(0x979),u16(0xab9)})
        for(u32 source:{0u,1u,2u})for(u32 detect:{0u,1u}) {
        peer=Peer();peer.profile.flags=0x20;peer.profile.glitch_time_seconds=77;
        peer.animation.count=2;peer.animation.rows[1][0]=previous;
        
        auto frame=fixture::Animation({1,2,3,4,5,6,7,8,0xbeef0787});
        facts.equipment.detect_glitches=detect;
        auto absent=facts;absent.available=0;
        const auto* observed=source==2?&facts:source==1?&absent:nullptr;
        const auto original=frame;
        CHECK(Inspect(peer,0x18,frame,observed)==(source==2?BS_ALLOW:BS_UNCOVERED));
        CHECK(frame==original);
        CHECK((peer.profile.flags&0x80000) && peer.profile.glitch_time_seconds==(source==2 && detect?123:77));
        CHECK(peer.animation.count==3 && peer.animation.rows[2][0]==1 && peer.animation.rows[2][6]==7 && peer.animation.rows[2][7]==0);
    }
    for(u32 source:{0u,1u,2u})for(u32 history_count:{0u,1u,2u})for(u32 equipped:{0u,1u}) {
        peer=Peer();peer.animation.count=history_count;peer.profile.flags=equipped?0x20:0;
        if(history_count)peer.animation.rows[history_count-1][0]=0x831;
        auto absent=facts;absent.available=0;
        const auto* observed=source==2?&facts:source==1?&absent:nullptr;
        auto frame=fixture::Animation({0x787});
        CHECK(Inspect(peer,0x18,frame,observed)==(source==2?BS_ALLOW:BS_UNCOVERED));
        CHECK(((peer.profile.flags&0x80000)!=0)==(history_count>1 && equipped));
    }
    for(u32 source:{0u,1u,2u})for(u16 previous:{u16(0x830),u16(0x978),u16(0xaba)}) {
        peer=Peer();peer.profile.flags=0x20;peer.profile.glitch_time_seconds=77;
        peer.animation.count=2;peer.animation.rows[1][0]=previous;
        auto absent=facts;absent.available=0;
        const auto* observed=source==2?&facts:source==1?&absent:nullptr;
        auto frame=fixture::Animation({0x787});
        CHECK(Inspect(peer,0x18,frame,observed)==(source==2?BS_ALLOW:BS_UNCOVERED));
        CHECK(!(peer.profile.flags&0x80000) && peer.profile.glitch_time_seconds==77);
    }
    peer=Peer();peer.animation.count=9;const auto corrupt=peer;bytes=fixture::Animation({1});
    CHECK(Inspect(peer,0x18,bytes,&facts)==BS_ERROR && !std::memcmp(&peer,&corrupt,sizeof(peer)));
}
void Npc() {
    auto facts=fixture::Facts();auto peer=Peer();auto bytes=fixture::Npc();const auto original=bytes;
    CHECK(Inspect(peer,0x46,bytes,nullptr)==BS_UNCOVERED);
    CHECK(Inspect(peer,0x46,bytes,&facts)==BS_DROP && bytes==original);
    facts.npc_role_allowed=1;facts.npc_coop_exists=1;facts.targets[0].state.is_coop_npc=1;
    CHECK(Inspect(peer,0x46,bytes,&facts)==BS_ALLOW && bytes==original);
    const auto accepted=peer;
    for(u32 length=0;length<bytes.size();++length) {
        CHECK(rf::InspectDefensePayload(&peer,0x46,bytes.data(),length,&facts)==BS_DROP);
        CHECK(!std::memcmp(&peer,&accepted,sizeof(peer)) && bytes==original);
    }
    bytes.insert(bytes.end(),17,0x77);CHECK(Inspect(peer,0x46,bytes,&facts)==BS_ALLOW);
    facts.npc_is_host=0;bytes.assign(5,0xff);CHECK(Inspect(peer,0x46,bytes,&facts)==BS_DROP);
    bytes.resize(4);CHECK(Inspect(peer,0x46,bytes,&facts)==BS_DROP);
    peer.active=0;CHECK(Inspect(peer,0x46,bytes,&facts)==BS_DROP);
    
    for(u32 length=0;length<=5;++length) {
        bytes.assign(length,0xff);const auto saved=bytes;
        CHECK(rf::InspectDefensePayload(nullptr,0x46,bytes.data(),length,nullptr)==BS_DROP);
        CHECK(bytes==saved);
    }
}
void PracticalAdmission() {
    auto facts=fixture::Facts();facts.npc_is_host=0;
    for(unsigned context=0;context<3;++context) {
        auto peer=Peer();peer.active=context==2;
        auto* selected=context?&peer:nullptr;const auto before=peer;
        auto bytes=fixture::Npc();const auto original=bytes;
        for(u32 length=0;length<bytes.size();++length) {
            CHECK(rf::InspectDefensePayload(selected,0x46,bytes.data(),length,nullptr)==BS_DROP);
            CHECK(rf::InspectDefensePayload(selected,0x46,bytes.data(),length,&facts)==BS_DROP);
            CHECK(bytes==original && !std::memcmp(&peer,&before,sizeof(peer)));
        }
        CHECK(rf::InspectDefensePayload(selected,0x46,bytes.data(),static_cast<u32>(bytes.size()),nullptr)==BS_UNCOVERED);
        CHECK(rf::InspectDefensePayload(selected,0x46,bytes.data(),static_cast<u32>(bytes.size()),&facts)==BS_ALLOW);
        
        for(auto at:{0u,8u,9u}) {
            auto bad=original;fixture::Put<u32>(bad,at,0xffffffffu);
            CHECK(rf::InspectDefensePayload(selected,0x46,bad.data(),static_cast<u32>(bad.size()),nullptr)==BS_DROP);
        }
        for(u32 count:{0u,1u,2u,0xffffffffu}) {
            fixture::Bytes world(0x78,0x55);fixture::Put<u32>(world,0x10,count);
            const auto saved=world;
            CHECK(rf::InspectDefensePayload(selected,0x1c,world.data(),static_cast<u32>(world.size()),nullptr)==
                  (count>=2?BS_MODIFY:BS_UNCOVERED));
            auto expected=saved;if(count>=2)fixture::Put<u32>(expected,0x10,1);
            CHECK(world==expected);
            CHECK(rf::InspectDefensePayload(selected,0x1c,world.data(),static_cast<u32>(world.size()),nullptr)==BS_UNCOVERED);
            CHECK(!std::memcmp(&peer,&before,sizeof(peer)));
        }
    }
    
    facts.available=BS_FACT_LOCAL_ACTOR;facts.local_valid=1;facts.local_sid=0x5555;
    fixture::Bytes world(0x78,0x55);fixture::Put<u32>(world,0x10,9);const auto saved=world;
    CHECK(rf::InspectDefensePayload(nullptr,0x1c,world.data(),static_cast<u32>(world.size()),&facts)==BS_DROP);
    CHECK(world==saved);
}
}
int main() {
    Position();Animation();Npc();PracticalAdmission();
    std::printf("{\"suite\":\"bounded_parser_policy\",\"result\":\"PASS\",\"checks\":%u,\"game_accessed\":false,\"native_callbacks\":false}\n",checks);
}
