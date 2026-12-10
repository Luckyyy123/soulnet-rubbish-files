#pragma once
#include <cstdint>
#include <string_view>
namespace rf {

inline constexpr unsigned DefaultBorderlessChord=0x100|'5';
inline unsigned ParseBorderlessChord(std::wstring_view input) noexcept {
    unsigned mods=0;
    for(;;) {
        const auto plus=input.find(L'+');
        auto token=input.substr(0,plus);
        while(!token.empty() && (token.front()==L' ' || token.front()==L'\t'))token.remove_prefix(1);
        while(!token.empty() && (token.back()==L' ' || token.back()==L'\t'))token.remove_suffix(1);
        auto equals=[&](std::wstring_view word){
            if(token.size()!=word.size())return false;
            for(size_t i=0;i<word.size();++i) {
                auto c=token[i];
                if(c>=L'a' && c<=L'z')c-=32;
                if(c!=word[i])return false;
            }
            return true;
        };
        if(plus==input.npos) {
            if(equals(L"OFF"))return 0;
            if(token.size()==1) {
                auto c=token.front();
                if(c>=L'a' && c<=L'z')c-=32;
                if((c>=L'A' && c<=L'Z') || (c>=L'0' && c<=L'9'))return mods|unsigned(c);
            }
            if(token.size()>=2 && token.size()<=3 && (token[0]==L'F'||token[0]==L'f')) {
                unsigned n=0;
                for(auto c:token.substr(1)){if(c<L'0'||c>L'9')return 0;n=n*10+(c-L'0');}
                if(n>=1 && n<=24)return mods|(0x70+n-1);
            }
            return 0;
        }
        const unsigned bit=equals(L"CTRL")?0x100:equals(L"ALT")?0x200:equals(L"SHIFT")?0x400:0;
        if(!bit || (mods&bit))return 0;
        mods|=bit;
        input.remove_prefix(plus+1);
    }
}
}
