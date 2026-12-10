#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/diagnostic_sampling.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
}
int wmain(int argc,wchar_t** argv) {
    CHECK(argc==2);
    const auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);CHECK(module);
    const auto address=GetProcAddress(module,"BsReadDiagnosticSampling");CHECK(address);
    decltype(&BsReadDiagnosticSampling) read=nullptr;static_assert(sizeof(read)==sizeof(address));std::memcpy(&read,&address,sizeof(read));
    CHECK(GetProcAddress(module,"BsReadReceiveEvents") && GetProcAddress(module,"BsGameReadCheatReasons"));
    CHECK(!read(nullptr));
    BsDiagnosticSamplingReport bad{};bad.size=sizeof(bad);bad.version=2;const auto before=bad;
    CHECK(!read(&bad) && !std::memcmp(&bad,&before,sizeof(bad)));
    bad.version=1;--bad.size;const auto wrong=bad;CHECK(!read(&bad) && !std::memcmp(&bad,&wrong,sizeof(bad)));
    struct Guarded {u64 first=0x123456789abcdef0ull;BsDiagnosticSamplingReport value{};u64 last=0xfedcba9876543210ull;} result;
    result.value.size=sizeof(result.value);result.value.version=1;
    SetLastError(0x9351);CHECK(read(&result.value)==1 && GetLastError()==0x9351);
    CHECK(result.first==0x123456789abcdef0ull && result.last==0xfedcba9876543210ull);
    CHECK(result.value.size==sizeof(result.value) && result.value.version==1 && result.value.enabled_mask==7 && !result.value.reserved);
    for(const auto* values:{&result.value.receive,&result.value.contract,&result.value.stream}) {
        CHECK(!values->observed && !values->omitted && !values->normal_published && !values->priority_published &&
            !values->priority_seen && !values->sampler_busy && !values->journal_failed && !values->reserved);
    }
    CHECK(FreeLibrary(module));
    std::printf("diagnostic sampling actual DLL ABI: %u checks PASS (non-game host)\n",checks);return 0;
}
