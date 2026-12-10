#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/core.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <intrin.h>
namespace {
#include "../src/native_decrypt_gateway.inc"
unsigned checks=0,calls=0,worker_calls=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL native_decrypt_gateway: %s\n",#x);std::exit(1);}}while(0)
using Cipher=std::int32_t (*)(void*,u8*,u32,const u8*,u64,const u8*,u64);
struct Fixture {const u8* wire;const u64* table;void* gateway;u64 branch;void* member;u64 sender;void* session;};
std::array<u8,32> wire{},output{},nonce{};
std::int32_t result=0;
int object=0;
std::int32_t Original(void* o,u8* out,u32 cap,const u8* in,u64 length,const u8* iv,u64 iv_size) {
    ++calls;CHECK(o==&object && out==output.data() && cap==23 && in==wire.data()+3);
    CHECK(length==19 && iv==nonce.data() && iv_size==16);
    CHECK((reinterpret_cast<uintptr_t>(_AddressOfReturnAddress())&15u)==8);
    out[0]=0x5a;return result;
}
std::int32_t Worker(void* o,u8* out,u32 cap,const u8* in,u64 length,const u8* iv,u64 iv_size,Cipher original,u32 header,
        void* member,u64 sender,void* session) {
    ++worker_calls;CHECK(original==&Original && header==0x58);
    CHECK(member==&object && sender==0x123456789abcdef0ULL && session==nonce.data());
    CHECK((reinterpret_cast<uintptr_t>(_AddressOfReturnAddress())&15u)==8);
    return original(o,out,cap,in,length,iv,iv_size);
}
extern "C" std::int32_t NativeDecryptFixture(void*,u8*,u32,const u8*,u64,const u8*,u64,Fixture*);
void Unwind(u8* code,u32 offset) {
    alignas(16) std::array<u64,64> stack{};
    const u64 origin=reinterpret_cast<u64>(&stack[33]);
    *reinterpret_cast<u64*>(origin)=0x1234567812345678ull;
    CONTEXT context{};context.ContextFlags=CONTEXT_FULL;
    context.Rip=reinterpret_cast<DWORD64>(code)+offset;
    context.Rsp=origin-0x68;context.R14=0x1122334455667788ull;
    DWORD64 base=0,frame=0;void* data=nullptr;
    auto* function=RtlLookupFunctionEntry(context.Rip,&base,nullptr);CHECK(function && base==reinterpret_cast<DWORD64>(code));
    RtlVirtualUnwind(UNW_FLAG_NHANDLER,base,context.Rip,function,&context,&data,&frame,nullptr);
    CHECK(context.Rsp==origin+8 && context.Rip==0x1234567812345678ull && context.R14==0x1122334455667788ull);
}
}
int main() {
    auto* code=static_cast<u8*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));CHECK(code);
    std::memcpy(code,native_decrypt_gateway,sizeof(native_decrypt_gateway));
    const auto worker=reinterpret_cast<u64>(&Worker);std::memcpy(code+native_decrypt_worker_offset,&worker,8);
    DWORD previous=0;CHECK(VirtualProtect(code,4096,PAGE_EXECUTE_READ,&previous));
    CHECK(FlushInstructionCache(GetCurrentProcess(),code,4096));
    auto* table=reinterpret_cast<PRUNTIME_FUNCTION>(code+native_decrypt_table_offset);
    CHECK(RtlAddFunctionTable(table,1,reinterpret_cast<DWORD64>(code)));
    
    CHECK(code[0]==0x48 && code[1]==0x83 && code[2]==0xec && code[3]==0x68);
    Unwind(code,4);Unwind(code,native_decrypt_worker_offset+8);
    Unwind(code,table->EndAddress-5); 
    const u64 vtable[]{0,0,reinterpret_cast<u64>(&Original)};
    wire[0]=0x58;Fixture fixture{wire.data(),vtable,code,99,&object,0x123456789abcdef0ULL,nonce.data()};
    for(auto value:{std::int32_t{-7},std::int32_t{0},std::int32_t{7}}) {
        result=value;fixture.branch=99;output[0]=0;
        CHECK(NativeDecryptFixture(&object,output.data(),23,wire.data()+3,19,nonce.data(),16,&fixture)==value);
        CHECK(fixture.branch==(value<0?0u:1u) && output[0]==0x5a);
    }
    CHECK(calls==3 && worker_calls==3);
    CHECK(RtlDeleteFunctionTable(table));CHECK(VirtualFree(code,0,MEM_RELEASE));
    std::printf("{\"suite\":\"native_decrypt_gateway\",\"checks\":%u,\"result\":\"PASS\",\"seven_arguments_forwarded\":true,\"signed_branch_preserved\":true,\"unwind_checked\":true,\"owned_fixture_only\":true,\"game_accessed\":false,\"live_validated\":false}\n",checks);
}
