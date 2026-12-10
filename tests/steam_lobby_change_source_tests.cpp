#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/steam_lobby_source.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
static unsigned checks=0,registrations=0,deliveries=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL lobby change %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
static void* registered=nullptr;static rf::SteamLobbyChange received{};
static HMODULE WINAPI OwnedModule(LPCWSTR name){CHECK(!std::wcscmp(name,L"steam_api64.dll"));return GetModuleHandleW(nullptr);}
static BOOL WINAPI OwnedPin(DWORD flags,LPCWSTR,HMODULE* out){CHECK(flags==(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN));*out=reinterpret_cast<HMODULE>(2);return TRUE;}
static void OwnedRegister(void* callback,int id){CHECK(id==506);auto* b=static_cast<unsigned char*>(callback);int old=-1;std::memcpy(&old,b+12,4);CHECK(!old && !b[8]);std::memcpy(b+12,&id,4);b[8]=1;registered=callback;++registrations;}
static FARPROC WINAPI OwnedProc(HMODULE module,LPCSTR name){CHECK(module==GetModuleHandleW(nullptr) && !std::strcmp(name,"SteamAPI_RegisterCallback"));FARPROC out=nullptr;auto p=&OwnedRegister;std::memcpy(&out,&p,sizeof(out));return out;}
static void Sink(const rf::SteamLobbyChange& value) noexcept{received=value;++deliveries;}
#define GetModuleHandleW OwnedModule
#define GetModuleHandleExW OwnedPin
#define GetProcAddress OwnedProc
#include "../src/steam_lobby_change_source.cpp"
int main(){
    CHECK(rf::ReadSteamLobbyChangeSourceStatus().state==0);
    rf::StartSteamLobbyChangeSource(&Sink);rf::StartSteamLobbyChangeSource(&Sink);
    CHECK(registrations==1 && registered && rf::ReadSteamLobbyChangeSourceStatus().state==1);
    auto* callback=static_cast<rf::Callback*>(registered);
    CHECK(callback->id==506 && callback->flags==1 && callback->vtable->size(callback)==32);
    std::array<unsigned char,32> bytes{};
    const std::uint64_t lobby=0x1234567887654321ULL,member=0x0110000100000456ULL,actor=0x0110000100000789ULL;
    const std::uint32_t state=16;
    std::memcpy(bytes.data(),&lobby,8);std::memcpy(bytes.data()+8,&member,8);
    std::memcpy(bytes.data()+16,&actor,8);std::memcpy(bytes.data()+24,&state,4);
    callback->vtable->run(callback,bytes.data());
    CHECK(deliveries==1 && received.lobby==lobby && received.member==member && received.actor==actor && received.state==16);
    callback->vtable->run_info(callback,bytes.data(),true,999);CHECK(deliveries==2 && received.member!=received.actor);
    callback->vtable->run(callback,nullptr);CHECK(deliveries==2 && rf::ReadSteamLobbyChangeSourceStatus().callbacks==3);
    for(std::uint32_t value=0;value<=32;++value) {
        const auto expected=value==1?rf::SteamLobbyChangeAction::Join:
            (value==2 || value==4 || value==8 || value==16)?rf::SteamLobbyChangeAction::Leave:rf::SteamLobbyChangeAction::Ignore;
        CHECK(rf::ClassifySteamLobbyChange(value)==expected);
    }
    CHECK(rf::ClassifySteamLobbyChange(0xffffffffu)==rf::SteamLobbyChangeAction::Ignore);
    std::printf("PASS lobby change: %u checks; Steam modules loaded=0; real registrations=0; game access=0\n",checks);
}
