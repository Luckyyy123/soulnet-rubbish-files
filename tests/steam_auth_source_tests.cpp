#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/steam_auth_source.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <memory>
#include "rf/member_observations.hpp"
static unsigned checks=0,registrations=0,deliveries=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL auth source %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
static void* registered=nullptr;
static rf::SteamAuthResponse received{};
static HMODULE WINAPI OwnedModule(LPCWSTR name){CHECK(!std::wcscmp(name,L"steam_api64.dll"));return GetModuleHandleW(nullptr);}
static BOOL WINAPI OwnedPin(DWORD flags,LPCWSTR,HMODULE* out){CHECK(flags==(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN));*out=reinterpret_cast<HMODULE>(2);return TRUE;}
static void OwnedRegister(void* callback,int id){
    CHECK(id==143);auto* bytes=static_cast<unsigned char*>(callback);int previous=-1;
    std::memcpy(&previous,bytes+12,4);CHECK(previous==0 && bytes[8]==0);
    
    std::memcpy(bytes+12,&id,4);bytes[8]=1;++registrations;registered=callback;
}
static FARPROC WINAPI OwnedProc(HMODULE module,LPCSTR name){CHECK(module==GetModuleHandleW(nullptr) && !std::strcmp(name,"SteamAPI_RegisterCallback"));FARPROC out=nullptr;auto pointer=&OwnedRegister;static_assert(sizeof(out)==sizeof(pointer));std::memcpy(&out,&pointer,sizeof(out));return out;}
static void Sink(const rf::SteamAuthResponse& value) noexcept{received=value;++deliveries;}

#define GetModuleHandleW OwnedModule
#define GetModuleHandleExW OwnedPin
#define GetProcAddress OwnedProc
#include "../src/steam_auth_source.cpp"
int main(){
    CHECK(rf::ReadSteamAuthSourceStatus().state==0);
    rf::StartSteamAuthSource(&Sink);rf::StartSteamAuthSource(&Sink);
    CHECK(registrations==1 && registered && rf::ReadSteamAuthSourceStatus().state==1);
    auto* callback=static_cast<rf::Callback*>(registered);
    CHECK(callback->id==143 && callback->vtable->size(callback)==20);
    rf::SteamAuthResponse input{123,0,0x0110000100000456ULL};
    callback->vtable->run(callback,&input);
    CHECK(deliveries==1 && received.identity==123 && received.owner==input.owner && !received.response);
    input.response=6;callback->vtable->run_info(callback,&input,true,999);
    CHECK(deliveries==2 && received.response==6); 
    callback->vtable->run(callback,nullptr);
    CHECK(deliveries==2 && rf::ReadSteamAuthSourceStatus().callbacks==3);
    auto rows=std::make_unique<rf::MemberObservations>();
    rows->Lifecycle(1,123);
    CHECK(!rows->CurrentAuthGeneration(123) && !rows->ApplyAuthResponse(123,1,0,456,5,1));
    auto ticket=rows->Begin(123);ticket.retained_source=true;CHECK(rows->Complete(ticket,1));
    auto generation=rows->CurrentAuthGeneration(123);CHECK(generation!=0);
    CHECK(!rows->ApplyAuthResponse(123,generation,6,456,5,1));
    CHECK(rows->ApplyAuthResponse(123,generation,1,456,5,1));
    CHECK(rows->FindValue(123)->policy.profile.flags==9 && !rows->FindValue(123)->auth_owner);
    CHECK(rows->ApplyAuthResponse(123,generation,0,123,5,1));
    CHECK(rows->FindValue(123)->policy.profile.flags==13 && rows->FindValue(123)->auth_owner==123);
    CHECK(rows->ApplyAuthResponse(123,generation,0,456,5,1));
    CHECK(rows->FindValue(123)->policy.profile.flags==0x800d); 
    CHECK(rows->ApplyAuthResponse(123,generation,0,789,0,1));
    CHECK(rows->FindValue(123)->policy.profile.flags==0x1800d && rows->FindValue(123)->auth_owner==789);
    CHECK(rows->ApplyAuthResponse(123,generation,1,999,0,0));
    CHECK(rows->FindValue(123)->policy.profile.flags==0x1800d && rows->FindValue(123)->auth_owner==789);
    rows->Lifecycle(2,123);CHECK(!rows->ApplyAuthResponse(123,generation,0,456,5,1));
    rows->Lifecycle(1,123);ticket=rows->Begin(123);ticket.retained_source=true;CHECK(rows->Complete(ticket,1));
    CHECK(!rows->ApplyAuthResponse(123,generation,0,456,5,1));
    generation=rows->CurrentAuthGeneration(123);
    CHECK(rows->ApplyAuthResponse(123,generation,0,456,-1,1));
    CHECK(rows->FindValue(123)->policy.profile.flags==5); 
    for(int relation:{4,5,6,7}) {
        rows->Lifecycle(2,123);rows->Lifecycle(1,123);ticket=rows->Begin(123);ticket.retained_source=true;
        CHECK(rows->Complete(ticket,1));generation=rows->CurrentAuthGeneration(123);
        CHECK(rows->ApplyAuthResponse(123,generation,0,456,relation,1));
        CHECK(rows->FindValue(123)->policy.profile.flags==(relation==5 || relation==6?0x8005u:0x10005u));
    }
    std::printf("PASS: %u checks; Steam modules loaded=0; real registrations=0; game access=0\n",checks);
}
