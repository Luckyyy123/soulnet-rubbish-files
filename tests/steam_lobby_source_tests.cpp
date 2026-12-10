#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/steam_lobby_values.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
static unsigned checks=0,registrations=0,deliveries=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL lobby source %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
static void* registered=nullptr;static rf::SteamLobbyEnter received{};
static HMODULE WINAPI OwnedModule(LPCWSTR name){CHECK(!std::wcscmp(name,L"steam_api64.dll"));return GetModuleHandleW(nullptr);}
static BOOL WINAPI OwnedPin(DWORD flags,LPCWSTR,HMODULE* out){CHECK(flags==(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN));*out=reinterpret_cast<HMODULE>(2);return TRUE;}
static void OwnedRegister(void* callback,int id){CHECK(id==504);registered=callback;++registrations;}
static FARPROC WINAPI OwnedProc(HMODULE module,LPCSTR name){CHECK(module==GetModuleHandleW(nullptr) && !std::strcmp(name,"SteamAPI_RegisterCallback"));FARPROC out=nullptr;auto p=&OwnedRegister;std::memcpy(&out,&p,sizeof(out));return out;}
static void Sink(const rf::SteamLobbyEnter& value) noexcept{received=value;++deliveries;}
#define GetModuleHandleW OwnedModule
#define GetModuleHandleExW OwnedPin
#define GetProcAddress OwnedProc
#include "../src/steam_lobby_source.cpp"
static std::array<u64,0x24> methods{}; 
static u64 table_pointer=0;
static int member_count=3;
static unsigned queries=0;
static void* Service(){return &table_pointer;}
static bool Local(u64& out){out=0x110000100000123ULL;return true;}
static int Count(void* p,u64 lobby){CHECK(p==Service() && lobby==777);return member_count;}
static u64* Member(void* p,u64* out,u64 lobby,int index){CHECK(p==Service() && lobby==777 && index>=0 && index<3);++queries;const u64 ids[]{0x110000100000123ULL,0x110000100000456ULL,0};*out=ids[index];return out;}
static int Read(void*,u64 at,void* out,u32 n){std::memcpy(out,reinterpret_cast<const void*>(at),n);return 1;}
int main(){
    CHECK(rf::ReadSteamLobbySourceStatus().state==0);
    rf::StartSteamLobbySource(&Sink);rf::StartSteamLobbySource(&Sink);
    CHECK(registrations==1 && registered && rf::ReadSteamLobbySourceStatus().state==1);
    auto* callback=static_cast<rf::Callback*>(registered);
    CHECK(callback->id==0 && callback->flags==0 && callback->vtable->size(callback)==24);
    rf::SteamLobbyEnter event{};event.lobby=777;event.locked=1;event.response=2;
    callback->vtable->run(callback,&event);CHECK(deliveries==1 && received.locked==1 && received.response==2 && received.lobby==777);
    event.response=1;callback->vtable->run_info(callback,&event,false,111);CHECK(deliveries==2 && received.response==1);
    callback->vtable->run(callback,nullptr);CHECK(deliveries==2 && rf::ReadSteamLobbySourceStatus().callbacks==3);
    
    std::array<u8,24> bytes{};const u64 lobby=777;const u32 success=1;
    std::memcpy(bytes.data(),&lobby,8);bytes[12]=1;std::memcpy(bytes.data()+16,&success,4);
    callback->vtable->run(callback,bytes.data());
    CHECK(deliveries==3 && received.lobby==777 && received.locked==1 && received.response==1);
    methods[0x88/8]=reinterpret_cast<u64>(&Count);methods[0x90/8]=reinterpret_cast<u64>(&Member);table_pointer=reinterpret_cast<u64>(methods.data());
    rf::SteamLobbyMembers values{};
    CHECK(rf::CopySteamLobbyMembers(event,&Service,&Local,&Read,values));
    CHECK(values.lobby==777 && values.local_identity==0x110000100000123ULL && values.count==1 && values.identities[0]==0x110000100000456ULL && queries==3);
    event.response=2;CHECK(!rf::CopySteamLobbyMembers(event,&Service,&Local,&Read,values) && !values.count && !values.lobby && queries==3);
    event.response=1;member_count=DEFENSE_PEERS+1;CHECK(!rf::CopySteamLobbyMembers(event,&Service,&Local,&Read,values) && !values.count);
    member_count=-1;CHECK(!rf::CopySteamLobbyMembers(event,&Service,&Local,&Read,values));
    member_count=0;CHECK(rf::CopySteamLobbyMembers(event,&Service,&Local,&Read,values) && !values.count);
    member_count=3;methods[0x90/8]=0;CHECK(!rf::CopySteamLobbyMembers(event,&Service,&Local,&Read,values) && !values.lobby);
    std::printf("PASS lobby: %u checks; Steam modules loaded=0; real registrations=0; game access=0\n",checks);
}
