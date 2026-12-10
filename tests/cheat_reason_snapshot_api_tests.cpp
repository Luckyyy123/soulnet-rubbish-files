#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/cheat_reasons.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
template<class T>T Resolve(HMODULE module,const char* name){
    const auto symbol=GetProcAddress(module,name);CHECK(symbol);
    T function{};static_assert(sizeof(function)==sizeof(symbol));
    std::memcpy(&function,&symbol,sizeof(function));return function;
}
}
int wmain(int argc,wchar_t** argv){
    CHECK(argc==2 && argv[1][0] && argv[1][1]==L':');
    const auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(module);
    const auto read=Resolve<decltype(&BsGameReadCheatReasons)>(module,"BsGameReadCheatReasons");
    CHECK(GetProcAddress(module,"BsGameReadUiSnapshot") && GetProcAddress(module,"BsGameReadPlayerLogSnapshot"));
    CHECK(read(nullptr)==0);
    BsCheatReasonSnapshot invalid{};invalid.size=sizeof(invalid);invalid.version=2;
    const auto before=invalid;CHECK(read(&invalid)==0 && !std::memcmp(&before,&invalid,sizeof(invalid)));
    invalid.version=1;invalid.size=sizeof(invalid)-1;const auto wrong_size=invalid;
    CHECK(read(&invalid)==0 && !std::memcmp(&wrong_size,&invalid,sizeof(invalid)));
    struct Guarded{u64 before=0x0123456789abcdefULL;BsCheatReasonSnapshot value{};u64 after=0xfedcba9876543210ULL;} guarded;
    guarded.value.size=sizeof(guarded.value);guarded.value.version=1;
    CHECK(read(&guarded.value)==1);
    CHECK(guarded.before==0x0123456789abcdefULL && guarded.after==0xfedcba9876543210ULL);
    CHECK(guarded.value.size==sizeof(guarded.value) && guarded.value.version==1 && guarded.value.reserved==0);
    CHECK(guarded.value.players.size==sizeof(BsPlayerLogSnapshot) && guarded.value.players.version==1);
    CHECK(guarded.value.players.ui.size==sizeof(BsUiSnapshot) && guarded.value.players.ui.version==1);
    CHECK(guarded.value.players.ui.enabled==0 && guarded.value.players.ui.count==0 && guarded.value.reason_count==0);
    FreeLibrary(module);
    std::printf("cheat reason additive production ABI: %u checks PASS (non-game host)\n",checks);
    return 0;
}
