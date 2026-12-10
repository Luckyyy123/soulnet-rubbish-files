#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/player_health_ui.hpp"
#include "rf/local_patch.h"
#include <atomic>
#include <cstring>
#include <cwchar>
#include <limits>

extern "C" {
void BsNativeNickname();
void BsHealthCaptionOne();
void BsHealthCaptionTwo();
void* BsHealthCaptionOriginalOne=nullptr;
void* BsHealthCaptionOriginalTwo=nullptr;
}
namespace {
using U=std::uintptr_t;
constexpr U WorldRva=0x477fdb8,ActorTable=0x40,ActorCount=0x38,Stride=0x38;
constexpr U DataOffset=0x1fa0,HpOffset=0x18,MaxHpOffset=0x1c,NameOffset=0x88,CovenantOffset=0xf7;
std::atomic<bool> enabled{false},supported{false},streamer_mode{false};
rf::health_ui::Report status{};
U base=0;
bool Read(U at,void* out,std::size_t bytes) noexcept {
    constexpr U Limit=0x00007fffffffffffULL;
    if(at<0x10000 || bytes>Limit || at>Limit-bytes)return false;
    SIZE_T copied=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),out,bytes,&copied) && copied==bytes;
}
template<class T> bool Read(U at,T& value) noexcept {return Read(at,&value,sizeof(value));}
bool Root(U& world,U& table,std::uint32_t& count) noexcept {
    return supported.load(std::memory_order_acquire) &&
        Read(base+WorldRva,world) && world && Read(world+ActorTable,table) && table &&
        Read(world+ActorCount,count) && count>0 && count<=6;
}
bool SupportedImage(U image) noexcept {
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS64 nt{};
    if(!Read(image,dos) || dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<64 || dos.e_lfanew>4096 ||
       !Read(image+static_cast<U>(dos.e_lfanew),nt) || nt.Signature!=IMAGE_NT_SIGNATURE ||
       nt.FileHeader.TimeDateStamp!=0x639c4ddd || nt.OptionalHeader.SizeOfImage!=0x56f4000)return false;
    return true;
}
unsigned char* NearPage(U image) noexcept {
    unsigned char* arena=nullptr;
    
    for(U at=(image+0x56f4000+0xffff)&~U(0xffff);at<image+0x70000000;){
        MEMORY_BASIC_INFORMATION region{};if(!VirtualQuery(reinterpret_cast<void*>(at),&region,sizeof(region)))break;
        if(region.State==MEM_FREE)arena=static_cast<unsigned char*>(VirtualAlloc(reinterpret_cast<void*>(at),4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        if(arena)break;const U next=reinterpret_cast<U>(region.BaseAddress)+region.RegionSize;if(next<=at)break;at=(next+0xffff)&~U(0xffff);
    }
    return arena;
}
constexpr wchar_t aliases[][4]={L"玩家",L"玩家1",L"玩家2",L"玩家3",L"玩家4",L"玩家5"};
bool Actor(U actor,rf::health_ui::Player& p) noexcept {
    U data=0,after=0;
    if(!actor || !Read(actor+DataOffset,data) || !data || !Read(data+HpOffset,p.hp) ||
       !Read(data+MaxHpOffset,p.max_hp) || p.hp<0 || p.max_hp<=0)return false;
    if(!Read(data+NameOffset,p.name.data(),16*sizeof(wchar_t)))return false;
    p.name[16]=0;
    for(auto& ch:p.name)if(ch && ch<32)ch=L' ';
    std::uint8_t covenant=0;
    p.covenant_known=Read(data+CovenantOffset,covenant);
    p.covenant=covenant;
    Read(data+0x70,p.level);
    return Read(actor+DataOffset,after) && data==after;
}
int ActorSlot(U actor) noexcept {
    U world=0,table=0;std::uint32_t count=0;
    if(!actor || !Root(world,table,count))return -1;
    for(std::uint32_t i=0;i<count;++i){U candidate=0;if(Read(table+i*Stride,candidate) && candidate==actor)return static_cast<int>(i);}
    return -1;
}
}
namespace rf::health_ui {
void SetStreamerMode(bool value) noexcept {streamer_mode.store(value,std::memory_order_release);}
void Enable(bool value) noexcept {enabled.store(value,std::memory_order_release);}
Report InitializeNickname() noexcept {
    static Report nickname{};
    if(nickname.installed || nickname.error)return nickname;
    const U image=reinterpret_cast<U>(GetModuleHandleW(nullptr));
    if(!SupportedImage(image))return nickname={0,ERROR_BAD_EXE_FORMAT};
    auto* site=reinterpret_cast<unsigned char*>(image+0xa646cc);
    const unsigned char original[]={0x48,0x8d,0x4c,0x24,0x60};
    constexpr unsigned char context[]={0x48,0x8d,0x4c,0x24,0x60,0xe8,0x8a,0x99,0x61,0xff};
    unsigned char observed[sizeof(context)]{};
    if(!Read(reinterpret_cast<U>(site),observed,sizeof(observed)) || std::memcmp(context,observed,sizeof(context)))
        return nickname={0,ERROR_REVISION_MISMATCH};
    auto* relay=NearPage(image);
    if(!relay)return nickname={0,ERROR_NOT_ENOUGH_MEMORY};
    const U worker=reinterpret_cast<U>(&BsNativeNickname);
    relay[0]=0xff;relay[1]=0x25; 
    std::memcpy(relay+6,&worker,sizeof(worker));
    auto* resume=relay+16;
    std::memcpy(resume,original,sizeof(original));
    resume[5]=0xe9;
    const auto back=static_cast<std::int32_t>(reinterpret_cast<U>(site+5)-reinterpret_cast<U>(resume+10));
    std::memcpy(resume+6,&back,sizeof(back));
    DWORD old=0;
    if(!VirtualProtect(relay,4096,PAGE_EXECUTE_READ,&old) || !FlushInstructionCache(GetCurrentProcess(),relay,4096)) {
        const auto error=GetLastError();VirtualFree(relay,0,MEM_RELEASE);return nickname={0,error};
    }
    unsigned char replacement[5]={0xe8};
    const auto delta=static_cast<std::int32_t>(reinterpret_cast<U>(relay)-reinterpret_cast<U>(site+5));
    std::memcpy(replacement+1,&delta,sizeof(delta));
    const unsigned char boundary[]={0};
    CodePatch patch{site,original,replacement,5,resume,boundary,1,false};
    const auto outcome=ApplyLocalPatchesOutcome(&patch,1,true,0x4e414d45);
    while(LocalPatchRecoveryRequired()){RecoverLocalPatchTransaction();Sleep(1);}
    return nickname=outcome.committed?Report{1,0}:Report{0,ERROR_WRITE_FAULT};
}
Report ReadReport() noexcept {return status;}

Snapshot Sample() noexcept {
    Snapshot result{};U world=0,table=0;std::uint32_t count=0;
    if(!enabled.load(std::memory_order_acquire) || !Root(world,table,count))return result;
    
    for(std::uint32_t i=1;i<count;++i){
        U actor=0,after=0;Player p{};p.slot=i;
        if(!Read(table+i*Stride,actor) || !Actor(actor,p) || !Read(table+i*Stride,after) || after!=actor)continue;
        result.players[result.count++]=p;
    }
    U w=0,t=0;std::uint32_t n=0;
    if(!Root(w,t,n) || w!=world || t!=table || n!=count)return {};
    return result;
}
Report InitializeCaptions() noexcept {
    if(status.installed || status.error)return status;
    base=reinterpret_cast<U>(GetModuleHandleW(nullptr));
    if(!SupportedImage(base)){status.error=ERROR_BAD_EXE_FORMAT;return status;}
    constexpr U Sites[]{0xbff80f,0x6c6784},Targets[]{0x3c40,0x23c0};
    const unsigned char originals[2][5]={{0xe8,0x2c,0x44,0x40,0xff},{0xe8,0x37,0xbc,0x93,0xff}};
    for(unsigned i=0;i<2;++i){unsigned char bytes[5]{};
        if(!Read(base+Sites[i],bytes,sizeof(bytes)) || std::memcmp(bytes,originals[i],5)){status.error=ERROR_REVISION_MISMATCH;return status;}}
    
    const unsigned char world_probe[]={0x41,0x88,0x46,0x1d,0x48,0x8b,0x05,0x7a,0x59,0xf3,0x03};
    unsigned char bytes[sizeof(world_probe)]{};
    if(!Read(base+0x84a433,bytes,sizeof(bytes)) || std::memcmp(bytes,world_probe,sizeof(bytes))){status.error=ERROR_REVISION_MISMATCH;return status;}
    supported.store(true,std::memory_order_release);
    auto* arena=NearPage(base);
    if(!arena){status.error=ERROR_NOT_ENOUGH_MEMORY;return status;}
    BsHealthCaptionOriginalOne=reinterpret_cast<void*>(base+Targets[0]);BsHealthCaptionOriginalTwo=reinterpret_cast<void*>(base+Targets[1]);
    void (*workers[2])()={BsHealthCaptionOne,BsHealthCaptionTwo};
    unsigned char replacement[2][5]{};CodePatch patches[2]{};static const unsigned char boundary[]={0};
    for(unsigned i=0;i<2;++i){auto* relay=arena+i*64;relay[0]=0xff;relay[1]=0x25;std::memset(relay+2,0,4);
        const U worker=reinterpret_cast<U>(workers[i]);std::memcpy(relay+6,&worker,8);
        
        auto* resume=relay+16;std::memcpy(resume,replacement[i],5);resume[0]=0xe9;
        const auto back=static_cast<std::int32_t>(static_cast<std::intptr_t>(base+Sites[i])-reinterpret_cast<std::intptr_t>(resume+5));std::memcpy(resume+1,&back,4);
        replacement[i][0]=0xe8;const auto delta=static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(relay)-static_cast<std::intptr_t>(base+Sites[i]+5));std::memcpy(replacement[i]+1,&delta,4);
        patches[i]={reinterpret_cast<unsigned char*>(base+Sites[i]),originals[i],replacement[i],5,resume,boundary,1,false};
    }
    DWORD old=0;if(!VirtualProtect(arena,4096,PAGE_EXECUTE_READ,&old)){status.error=GetLastError();return status;}
    FlushInstructionCache(GetCurrentProcess(),arena,4096);
    const auto outcome=ApplyLocalPatchesOutcome(patches,2,true,0x48505549);
    
    while(LocalPatchRecoveryRequired()){RecoverLocalPatchTransaction();Sleep(1);}
    status.installed=outcome.committed?1u:0u;
    if(!status.installed)status.error=ERROR_WRITE_FAULT;
    return status;
}
}

extern "C" const wchar_t* BsDisplayNickname(U actor,const wchar_t* original) noexcept {
    if(!streamer_mode.load(std::memory_order_acquire))return original;
    const DWORD saved=GetLastError();
    const U image=reinterpret_cast<U>(GetModuleHandleW(nullptr));
    U world=0,table=0;
    const wchar_t* result=aliases[0];
    if(actor && Read(image+WorldRva,world) && world && Read(world+ActorTable,table) && table) {
        for(unsigned slot=0;slot<6;++slot) {
            U entry=0;
            if(Read(table+slot*Stride,entry) && entry==actor) {
                result=slot?aliases[slot]:original;
                break;
            }
        }
    }
    SetLastError(saved);
    return result;
}
extern "C" void BsHealthCaptionText(void* actor,const wchar_t* text,std::size_t length,void* output) noexcept {
    struct Result {const wchar_t* text;std::size_t length;};
    auto& result=*static_cast<Result*>(output);result={text,length};
    const bool anonymous=streamer_mode.load(std::memory_order_acquire);
    const bool health=enabled.load(std::memory_order_acquire);
    if(!anonymous && !health)return;
    const int slot=ActorSlot(reinterpret_cast<U>(actor));
    if(slot<0)return;
    if(anonymous && slot>0) {
        text=aliases[slot];length=3;result={text,length};
    }
    if(!health || length>96 || (!text && length))return;
    rf::health_ui::Player p{};if(!Actor(reinterpret_cast<U>(actor),p))return;
    
    thread_local wchar_t buffers[16][192]{};thread_local unsigned cursor=0;
    auto& buffer=buffers[cursor++%16];
    if(length && !Read(reinterpret_cast<U>(text),buffer,length*sizeof(wchar_t)))return;
    buffer[length]=0;
    const int written=swprintf_s(buffer+length,std::size(buffer)-length,L" | HP %d/%d | %s",p.hp,p.max_hp,
        p.covenant_known?rf::health_ui::CovenantName(p.covenant):L"誓约未知");
    if(written<0)return;result={buffer,length+static_cast<std::size_t>(written)};
}
