#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game_language.hpp"
#include "../native_image_guard.hpp"
#include <array>
#include <cstring>
#include <limits>

namespace rf {
namespace {
constexpr std::array<const char*,GameLanguageCount> Tokens{
    "english","schinese","tchinese","japanese","koreana","french","german",
    "italian","spanish","latam","polish","brazilian","portuguese","russian"
};
constexpr std::size_t MaximumTokenBytes=32;
bool EqualsToken(std::string_view value,const char* expected) noexcept {
    if(value.size()!=std::strlen(expected))return false;
    for(std::size_t i=0;i<value.size();++i){
        unsigned char current=static_cast<unsigned char>(value[i]);
        if(current>='A' && current<='Z')current=static_cast<unsigned char>(current+('a'-'A'));
        if(current!=static_cast<unsigned char>(expected[i]))return false;
    }
    return true;
}
struct LastErrorGuard {
    DWORD value=GetLastError();
    ~LastErrorGuard() noexcept {SetLastError(value);}
};
using SteamAppsAccessor=void*(*)();
void* AppsGuarded(SteamAppsAccessor accessor) noexcept {
    __try {return accessor?accessor():nullptr;}
    __except(EXCEPTION_EXECUTE_HANDLER){return nullptr;}
}
const char* CurrentToken(void* apps) noexcept {
    
    
    __try {
        using CurrentLanguage=const char*(*)(void*);
        const auto method=native_guard::steam_method<CurrentLanguage>(apps,4*sizeof(void*));
        return method?method(apps):nullptr;
    } __except(EXCEPTION_EXECUTE_HANDLER){return nullptr;}
}
bool CopyByte(void*,const char* input,std::size_t offset,char& output) noexcept {
    if(!input || offset>=MaximumTokenBytes)return false;
    const auto address=reinterpret_cast<std::uintptr_t>(input);
    if(address>(std::numeric_limits<std::uintptr_t>::max)()-offset)return false;
    SIZE_T copied=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address+offset),
        &output,1,&copied)!=FALSE && copied==1;
}
}
const char* GameLanguageCode(GameLanguage language) noexcept {
    const auto index=static_cast<std::size_t>(language);
    return index<Tokens.size()?Tokens[index]:Tokens[0];
}
bool TryResolveGameLanguageToken(std::string_view token,GameLanguage& result) noexcept {
    result=GameLanguage::English;
    if(token.empty() || token.size()>=MaximumTokenBytes)return false;
    for(std::size_t i=0;i<Tokens.size();++i)if(EqualsToken(token,Tokens[i])){
        result=static_cast<GameLanguage>(i);return true;
    }
    
    if(EqualsToken(token,"korean")){result=GameLanguage::Korean;return true;}
    return false;
}
GameLanguage ResolveGameLanguageToken(std::string_view token) noexcept {
    GameLanguage result=GameLanguage::English;
    (void)TryResolveGameLanguageToken(token,result);return result;
}
GameLanguageObservation ProbeGameLanguage(const GameLanguageProbeBackend& backend) noexcept {
    if(!backend.current_token || !backend.read_byte)return {};
    const char* borrowed=backend.current_token(backend.context);
    if(!borrowed)return {};
    std::array<char,MaximumTokenBytes> token{};
    for(std::size_t i=0;i<token.size();++i){
        if(!backend.read_byte(backend.context,borrowed,i,token[i]))return {};
        if(!token[i]){
            GameLanguage language=GameLanguage::English;
            if(!TryResolveGameLanguageToken(std::string_view(token.data(),i),language))
                return {GameLanguage::English,false,"steam_current_game_language_unsupported"};
            return {language,true,"steam_current_game_language"};
        }
    }
    return {};
}

GameLanguageObservation ReadGameLanguage() noexcept {
    LastErrorGuard last_error;
    HMODULE steam=nullptr,client=nullptr;
    
    
    if(!GetModuleHandleExW(0,L"steam_api64.dll",&steam))return {};
    if(!GetModuleHandleExW(0,L"steamclient64.dll",&client)){
        FreeLibrary(steam);return {};
    }
    const auto accessor=native_guard::steam_export<SteamAppsAccessor>(steam,"SteamApps");
    void* apps=AppsGuarded(accessor);
    const auto result=ProbeGameLanguage({apps,&CurrentToken,&CopyByte});
    FreeLibrary(client);
    FreeLibrary(steam);
    return result;
}
}
