#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/cheat_localization.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <set>
#include <string>

namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
}
int main(){
    std::set<std::string> codes;
    for(u32 reason=0;reason<BS_CHEAT_REASON_COUNT;++reason){
        const std::string code=rf::CheatReasonCode(reason);
        CHECK(!code.empty() && code.size()<64);CHECK(codes.insert(code).second);
        for(const auto ch:code)CHECK((ch>='A' && ch<='Z') || ch=='_');
    }
    CHECK(std::strcmp(rf::CheatReasonCode(BS_CHEAT_LEVEL_MISMATCH),"LEVEL_MISMATCH")==0);
    CHECK(std::strcmp(rf::CheatReasonCode(0xffffffffu),"UNKNOWN")==0);
    const u64 all=(u64{1}<<BS_CHEAT_REASON_COUNT)-1;
    for(std::size_t language=0;language<rf::GameLanguageCount;++language){
        const auto lang=static_cast<rf::GameLanguage>(language);
        bool translated=false;
        for(u32 reason=0;reason<BS_CHEAT_REASON_COUNT;++reason){
            const auto* label=rf::CheatReasonLabel(reason,lang);
            CHECK(label && *label && std::wcslen(label)<128);
            char utf8[1024]{};
            CHECK(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,label,-1,utf8,sizeof(utf8),nullptr,nullptr)>1);
            if(std::wcscmp(label,rf::CheatReasonLabel(reason,rf::GameLanguage::English)))translated=true;
        }
        CHECK(language==0 || translated);
        const auto combined=rf::FormatCheatReasons(all,lang);
        CHECK(combined.size()<2048);
        for(u32 reason=0;reason<BS_CHEAT_REASON_COUNT;++reason){
            const std::wstring label=rf::CheatReasonLabel(reason,lang);
            const auto at=combined.find(label);CHECK(at!=std::wstring::npos);
            CHECK(combined.find(label,at+label.size())==std::wstring::npos);
        }
        CHECK(rf::FormatCheatReasons(0,lang)==rf::CheatReasonLabel(BS_CHEAT_UNKNOWN,lang));
        CHECK(std::wcscmp(rf::CheatReasonLabel(1000,lang),rf::CheatReasonLabel(BS_CHEAT_UNKNOWN,lang))==0);
        const auto mixed=rf::FormatCheatReasons((u64{1}<<BS_CHEAT_LEVEL_MISMATCH)|(u64{1}<<63),lang);
        CHECK(mixed.find(rf::CheatReasonLabel(BS_CHEAT_LEVEL_MISMATCH,lang))!=std::wstring::npos);
        CHECK(mixed.find(rf::CheatReasonLabel(BS_CHEAT_UNKNOWN,lang))!=std::wstring::npos);
        CHECK(*rf::CheatReasonOverflowLabel(lang)!=0);
    }
    CHECK(rf::FormatCheatReasons(1,static_cast<rf::GameLanguage>(1000))==
        rf::CheatReasonLabel(BS_CHEAT_ATTRIBUTE_RANGE,rf::GameLanguage::English));
    CHECK(rf::FormatCheatReasons(1,rf::GameLanguage::SimplifiedChinese).find(L"属性")!=std::wstring::npos);
    CHECK(rf::FormatCheatReasons(1,rf::GameLanguage::Russian).find(L"Характеристика")!=std::wstring::npos);
    std::printf("cheat localization: %u checks PASS; %zu complete language rows\n",checks,rf::GameLanguageCount);
    return 0;
}
