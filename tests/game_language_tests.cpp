#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game_language.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
struct Rig {
    std::string data;
    std::size_t fail_at=(std::numeric_limits<std::size_t>::max)();
    std::size_t reads=0,calls=0;
    bool terminated=true;
};
const char* Token(void* raw) noexcept {
    auto& rig=*static_cast<Rig*>(raw);++rig.calls;return rig.data.c_str();
}
bool Read(void* raw,const char* base,std::size_t offset,char& out) noexcept {
    auto& rig=*static_cast<Rig*>(raw);++rig.reads;
    if(base!=rig.data.c_str() || offset>=rig.fail_at || offset>rig.data.size() ||
       (offset==rig.data.size() && !rig.terminated))return false;
    out=rig.data[offset];return true;
}
rf::GameLanguageObservation Probe(Rig& rig){return rf::ProbeGameLanguage({&rig,&Token,&Read});}
}
int main(){
    for(std::size_t i=0;i<rf::GameLanguageCount;++i){
        const auto lang=static_cast<rf::GameLanguage>(i);
        const char* code=rf::GameLanguageCode(lang);
        rf::GameLanguage result=rf::GameLanguage::Japanese;
        CHECK(rf::TryResolveGameLanguageToken(code,result));CHECK(result==lang);
        Rig rig{code};const auto observation=Probe(rig);
        CHECK(observation.detected && observation.language==lang);
        CHECK(std::strcmp(observation.source,"steam_current_game_language")==0);
        CHECK(rig.calls==1 && rig.reads==std::strlen(code)+1 && rig.reads<=32);
    }
    CHECK(rf::ResolveGameLanguageToken("SCHINESE")==rf::GameLanguage::SimplifiedChinese);
    CHECK(rf::ResolveGameLanguageToken("korean")==rf::GameLanguage::Korean);
    CHECK(rf::ResolveGameLanguageToken("latam")==rf::GameLanguage::LatinAmericanSpanish);
    CHECK(rf::ResolveGameLanguageToken("brazilian")==rf::GameLanguage::PortugueseBrazil);
    for(const char* token:{"","unknown","en-US"," english","english ","schinese\n"}){
        rf::GameLanguage language=rf::GameLanguage::Japanese;
        CHECK(!rf::TryResolveGameLanguageToken(token,language));CHECK(language==rf::GameLanguage::English);
        Rig rig{token};const auto observation=Probe(rig);
        CHECK(!observation.detected && observation.language==rf::GameLanguage::English);
    }
    Rig unreadable{"schinese"};unreadable.fail_at=3;
    CHECK(!Probe(unreadable).detected);CHECK(unreadable.reads==4);
    Rig unterminated{std::string(40,'a')};unterminated.terminated=false;
    CHECK(!Probe(unterminated).detected);CHECK(unterminated.reads==32);
    Rig prefix{std::string("english\0russian",15)};
    CHECK(Probe(prefix).language==rf::GameLanguage::English);CHECK(prefix.reads==8);
    CHECK(!rf::ProbeGameLanguage({}).detected);
    CHECK(rf::ResolveGameLanguageToken(std::string_view("english\0russian",15))==rf::GameLanguage::English);
    CHECK(std::strcmp(rf::GameLanguageCode(static_cast<rf::GameLanguage>(1000)),"english")==0);
    
    
    CHECK(GetModuleHandleW(L"steam_api64.dll")==nullptr);
    SetLastError(0x61c7a24u);
    const auto native=rf::ReadGameLanguage();
    CHECK(!native.detected && native.language==rf::GameLanguage::English);
    CHECK(GetLastError()==0x61c7a24u);
    std::printf("game language: %u checks PASS; bounded current-game tokens, no OS-locale inference\n",checks);
    return 0;
}
