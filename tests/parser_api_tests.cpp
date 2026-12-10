#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/defense_kernel.h"
#include "parser_fixtures.h"
#include <cstdio>
#include <cstring>

namespace {
unsigned checks=0;
[[noreturn]] void Fail(const char* text) {std::fprintf(stderr,"FAIL parser_abi: %s\n",text);ExitProcess(1);}
#define CHECK(x) do{++checks;if(!(x))Fail(#x);}while(0)
template<class T>T Load(HMODULE dll,const char* name) {
    const auto address=GetProcAddress(dll,name);CHECK(address);
    T result{};static_assert(sizeof(result)==sizeof(address));std::memcpy(&result,&address,sizeof(result));return result;
}
}
int wmain(int argc,wchar_t** argv) {
    CHECK(argc==2 && argv[1][0] && argv[1][1]==L':');
    const auto dll=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);CHECK(dll);
    const auto create=Load<decltype(&BsCreate)>(dll,"BsCreate");
    const auto destroy=Load<decltype(&BsDestroy)>(dll,"BsDestroy");
    const auto begin=Load<decltype(&BsBeginSession)>(dll,"BsBeginSession");
    const auto open=Load<decltype(&BsOpenPeer)>(dll,"BsOpenPeer");
    const auto inspect=Load<decltype(&BsInspectDefense)>(dll,"BsInspectDefense");
    const auto copy=Load<decltype(&BsCopyPeer)>(dll,"BsCopyPeer");
    auto* context=create();CHECK(context);CHECK(begin(context,11,22,1)==1);
    BsPeerKey key{1,33,44,1};CHECK(open(context,&key)==1);
    const auto run=[&](u32 message,fixture::Bytes& bytes,const BsDefenseFacts* facts) {
        return inspect(context,&key,message,bytes.data(),static_cast<u32>(bytes.size()),facts);
    };
    auto facts=fixture::Facts();const auto facts_before=facts;
    auto position=fixture::Position();const auto position_before=position;
    CHECK(run(1,position,nullptr)==BS_ALLOW && position==position_before);
    ConnectionState peer{};CHECK(copy(context,&key,&peer)==1);
    CHECK(peer.position.xyz[0]==1.25f && peer.position.xyz[1]==-2.5f && peer.position.xyz[2]==3.75f);
    CHECK(peer.position.state_a==0x1234 && peer.position.state_b==0x5678);
    CHECK(peer.position_flags[0]==0 && peer.position_flags[1]==0);
    const auto accepted=peer;
    position.pop_back();const auto invalid_before=position;
    CHECK(run(1,position,nullptr)==BS_DROP && position==invalid_before);
    CHECK(copy(context,&key,&peer)==1 && !std::memcmp(&peer,&accepted,sizeof(peer)));

    auto animation=fixture::Animation({0xbeef0831});
    CHECK(run(0x18,animation,nullptr)==BS_UNCOVERED);
    CHECK(copy(context,&key,&peer)==1 && peer.animation.count==1);
    
    fixture::Bytes equipment(0x90,0);CHECK(run(0xc,equipment,&facts)==BS_ALLOW);
    CHECK(run(0x18,animation,&facts)==BS_ALLOW);
    CHECK(run(0x18,animation,&facts)==BS_ALLOW);
    animation=fixture::Animation({1,2,3,4,5,6,7,8,0xffff0787});const auto animation_before=animation;
    CHECK(run(0x18,animation,nullptr)==BS_UNCOVERED && animation==animation_before);
    CHECK(copy(context,&key,&peer)==1 && peer.animation.count==4);
    CHECK((peer.profile.flags&0x80000) && peer.profile.glitch_time_seconds==0);
    CHECK(peer.animation.rows[3][6]==7 && peer.animation.rows[3][7]==0);
    
    auto predecessor=fixture::Animation({0x831});
    CHECK(run(0x18,predecessor,nullptr)==BS_UNCOVERED);
    CHECK(run(0x18,predecessor,nullptr)==BS_UNCOVERED);
    CHECK(run(0x18,animation,&facts)==BS_ALLOW && animation==animation_before);
    CHECK(copy(context,&key,&peer)==1 && peer.animation.count==7);
    CHECK((peer.profile.flags&0x80000) && peer.profile.glitch_time_seconds==123);
    const auto with_animation=peer;
    auto empty=fixture::Animation({});CHECK(run(0x18,empty,&facts)==BS_DROP);
    CHECK(copy(context,&key,&peer)==1 && !std::memcmp(&peer,&with_animation,sizeof(peer)));

    auto npc=fixture::Npc();const auto npc_before=npc;
    CHECK(run(0x46,npc,nullptr)==BS_UNCOVERED);
    CHECK(run(0x46,npc,&facts)==BS_DROP && npc==npc_before);
    CHECK(!std::memcmp(&facts,&facts_before,sizeof(facts)));
    facts.npc_role_allowed=1;facts.npc_coop_exists=1;facts.targets[0].state.is_coop_npc=1;
    CHECK(run(0x46,npc,&facts)==BS_ALLOW && npc==npc_before);
    CHECK(copy(context,&key,&peer)==1 && !std::memcmp(&peer,&with_animation,sizeof(peer)));
    facts=facts_before;
    
    npc=fixture::Npc();fixture::Put<u8>(npc,8,0xff);const auto malformed_npc=npc;
    CHECK(run(0x46,npc,nullptr)==BS_DROP && npc==malformed_npc);
    fixture::Bytes world(0x78,0);fixture::Put<u32>(world,0x10,0xffffffffu);
    CHECK(run(0x1c,world,nullptr)==BS_MODIFY);
    u32 world_count=0;std::memcpy(&world_count,world.data()+0x10,4);CHECK(world_count==1);
    CHECK(run(0x1c,world,nullptr)==BS_UNCOVERED);
    
    
    CHECK(copy(context,&key,&peer)==1);const auto before_event=peer;
    fixture::Bytes remote_event(32,0);fixture::Put<u16>(remote_event,2,1);
    fixture::Put<u32>(remote_event,4,8);fixture::Put<u32>(remote_event,8,0x00d121ac);
    const auto event_before=remote_event;
    CHECK(run(0x31,remote_event,nullptr)==BS_DROP && remote_event==event_before);
    CHECK(copy(context,&key,&peer)==1 && !std::memcmp(&peer,&before_event,sizeof(peer)));
    auto client=fixture::Facts();client.available=BS_FACT_MAP;client.map={0,1,30};
    CHECK(run(0x31,remote_event,&client)==BS_DROP && remote_event==event_before);
    const auto old_key=key;CHECK(begin(context,12,22,2)==1);
    CHECK(inspect(context,&old_key,0x18,animation.data(),static_cast<u32>(animation.size()),&facts)==BS_UNCOVERED);
    key.epoch=2;CHECK(open(context,&key)==1 && copy(context,&key,&peer)==1);
    CHECK(peer.animation.count==0 && !(peer.profile.flags&0x80000));
    destroy(context);CHECK(FreeLibrary(dll));
    std::printf("{\"suite\":\"bounded_parser_production_abi\",\"result\":\"PASS\",\"checks\":%u,\"production_dll_loaded\":true,\"game_accessed\":false,\"live_validated\":false}\n",checks);
}
