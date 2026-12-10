#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/ct_supplement.h"
#include <array>
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <intrin.h>
namespace {
#include "../src/ct_gateway_templates.inc"
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL ct supplement line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
u64 continuation=0,skip_target=0;unsigned worker_calls=0;
u64 MockDrain(void* session,u32 available) {
    CHECK((reinterpret_cast<u64>(_AddressOfReturnAddress())&15)==8);
    CHECK(session==reinterpret_cast<void*>(0x1234) && available==0x20000);++worker_calls;return continuation;
}
u64 MockYield(u8 available) {
    CHECK((reinterpret_cast<u64>(_AddressOfReturnAddress())&15)==8);
    CHECK(available==0xa5);++worker_calls;return continuation;
}
u64 MockCopy(void* d,const void* s,u64 n) {
    CHECK((reinterpret_cast<u64>(_AddressOfReturnAddress())&15)==8);
    ++worker_calls;return rf::CtCopyAdmitted(true,d,s,n)?continuation:skip_target;
}
void ExecuteGate(unsigned kind,const u8* source,u32 size,u32 table,u32 worker) {
    
    
    auto* code=static_cast<u8*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));CHECK(code);
    std::memcpy(code,source,size);
    u64 callback=kind==0?reinterpret_cast<u64>(&MockDrain):kind==1?reinterpret_cast<u64>(&MockYield):reinterpret_cast<u64>(&MockCopy);
    std::memcpy(code+worker,&callback,8);
    const u32 at=0x200;u32 cursor=at;
    auto put=[&](std::initializer_list<u8> bytes){for(auto b:bytes)code[cursor++]=b;};
    auto qword=[&](u64 v){std::memcpy(code+cursor,&v,8);cursor+=8;};
    if(kind==0){put({0x57,0x48,0x83,0xec,0x20,0x48,0xbf});qword(0x1234);put({0x41,0xb8,0,0,2,0});}
    if(kind==1)put({0x48,0x83,0xec,0x28,0xb8,0xa5,0,0,0});
    if(kind==2){put({0x48,0xb8});qword(0x123456789abcdef0);}
    put({0xe8});const auto delta=-static_cast<int32_t>(cursor+4);std::memcpy(code+cursor,&delta,4);cursor+=4;
    continuation=reinterpret_cast<u64>(code+cursor);
    if(kind==0)put({0x48,0x83,0xc4,0x20,0x5f,0xc3});
    if(kind==1)put({0x48,0x83,0xc4,0x28,0xc3});
    if(kind==2)put({0xc3});
    skip_target=reinterpret_cast<u64>(code+0x300);const u8 skip[]{0x48,0x89,0xc8,0xc3};std::memcpy(code+0x300,skip,sizeof(skip));
    DWORD old=0;CHECK(VirtualProtect(code,4096,PAGE_EXECUTE_READ,&old));CHECK(FlushInstructionCache(GetCurrentProcess(),code,4096));
    auto* function=reinterpret_cast<PRUNTIME_FUNCTION>(code+table);CHECK(RtlAddFunctionTable(function,1,reinterpret_cast<DWORD64>(code)));
    const auto before=worker_calls;
    if(kind==0)reinterpret_cast<void(*)()>(code+at)();
    if(kind==1)CHECK(reinterpret_cast<u64(*)()>(code+at)()==0xa5);
    if(kind==2) {
        u8 bytes[8]{};using Copy=u64(*)(void*,const void*,u64);auto call=reinterpret_cast<Copy>(code+at);
        CHECK(call(bytes,bytes,8)==0x123456789abcdef0);
        CHECK(call(nullptr,bytes,8)==0);
        CHECK(call(bytes,bytes,0)==reinterpret_cast<u64>(bytes));
    }
    CHECK(worker_calls==before+(kind==2?3u:1u));
    CHECK(RtlDeleteFunctionTable(function));CHECK(VirtualFree(code,0,MEM_RELEASE));
}
void Unwind(const u8* source,u32 size,u32 table,u32 allocation,u32 code_end) {
    auto* code=static_cast<u8*>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));CHECK(code);
    std::memcpy(code,source,size);DWORD old=0;CHECK(VirtualProtect(code,size,PAGE_EXECUTE_READ,&old));
    auto* entry=reinterpret_cast<PRUNTIME_FUNCTION>(code+table);CHECK(RtlAddFunctionTable(entry,1,reinterpret_cast<DWORD64>(code)));
    for(u32 pc:{7u,code_end-8}) {
        alignas(16) std::array<u64,80> stack{};const u64 initial=reinterpret_cast<u64>(stack.data());
        *reinterpret_cast<u64*>(initial+allocation)=0x12345678;
        CONTEXT context{};context.ContextFlags=CONTEXT_FULL;context.Rsp=initial;context.Rip=reinterpret_cast<u64>(code+pc);
        void* data=nullptr;DWORD64 establisher=0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER,reinterpret_cast<DWORD64>(code),context.Rip,entry,&context,&data,&establisher,nullptr);
        CHECK(context.Rip==0x12345678 && context.Rsp==initial+allocation+8);
    }
    CHECK(RtlDeleteFunctionTable(entry));CHECK(VirtualFree(code,0,MEM_RELEASE));
}
}
int main() {
    auto* valid=reinterpret_cast<void*>(0x10000);
    CHECK(!rf::CtCopyAdmitted(true,nullptr,valid,1));CHECK(!rf::CtCopyAdmitted(true,valid,nullptr,1));
    CHECK(!rf::CtCopyAdmitted(true,valid,valid,0));CHECK(!rf::CtCopyAdmitted(true,reinterpret_cast<void*>(0xffff),valid,1));
    CHECK(rf::CtCopyAdmitted(true,valid,valid,1));CHECK(rf::CtCopyAdmitted(true,reinterpret_cast<void*>((u64{1}<<47)-1),valid,1));
    CHECK(!rf::CtCopyAdmitted(true,reinterpret_cast<void*>(u64{1}<<47),valid,1));
    CHECK(!rf::CtCopyAdmitted(true,valid,reinterpret_cast<void*>(u64{1}<<47),1));
    CHECK(rf::CtCopyAdmitted(false,nullptr,nullptr,0));
    rf::ResetCtLoop();CHECK(rf::CtLoopContinue(true,1));CHECK(!rf::CtLoopContinue(true,0));
    CHECK(rf::CtLoopContinue(true,1));CHECK(rf::CtLoopContinue(true,1));CHECK(!rf::CtLoopContinue(true,1));
    rf::ResetCtLoop();std::atomic<unsigned> more{0},out{0};std::vector<std::thread> threads;
    for(unsigned i=0;i<4;++i)threads.emplace_back([&]{for(unsigned n=0;n<1000;++n)(rf::CtLoopContinue(true,1)?more:out).fetch_add(1);});
    for(auto& t:threads)t.join();CHECK(more==3000 && out==1000);
    CHECK(rf::CtLoopContinue(false,1));CHECK(!rf::CtLoopContinue(false,0));
    ExecuteGate(0,ct_drain_gateway,sizeof(ct_drain_gateway),ct_drain_table_offset,ct_drain_worker_offset);
    ExecuteGate(1,ct_yield_gateway,sizeof(ct_yield_gateway),ct_yield_table_offset,ct_yield_worker_offset);
    ExecuteGate(2,ct_copy_gateway,sizeof(ct_copy_gateway),ct_copy_table_offset,ct_copy_worker_offset);
    Unwind(ct_drain_gateway,sizeof(ct_drain_gateway),ct_drain_table_offset,0xe8,217);
    Unwind(ct_yield_gateway,sizeof(ct_yield_gateway),ct_yield_table_offset,0xe8,216);
    Unwind(ct_copy_gateway,sizeof(ct_copy_gateway),ct_copy_table_offset,0xf0,211);
    std::printf("ct_supplement PASS checks=%u game_accessed=false generated_gateway_executed=true isolated_owned_harness=true\n",checks);
}
