#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace rf {
enum class GameLanguage : std::uint32_t {
    English, SimplifiedChinese, TraditionalChinese, Japanese, Korean,
    French, German, Italian, Spanish, LatinAmericanSpanish, Polish,
    PortugueseBrazil, Portuguese, Russian, Count
};
inline constexpr std::size_t GameLanguageCount=static_cast<std::size_t>(GameLanguage::Count);
const char* GameLanguageCode(GameLanguage language) noexcept;
bool TryResolveGameLanguageToken(std::string_view token,GameLanguage& result) noexcept;
GameLanguage ResolveGameLanguageToken(std::string_view token) noexcept;

struct GameLanguageObservation {
    GameLanguage language=GameLanguage::English;
    bool detected=false;
    const char* source="unavailable";
};


struct GameLanguageProbeBackend {
    void* context=nullptr;
    const char* (*current_token)(void*) noexcept=nullptr;
    bool (*read_byte)(void*,const char*,std::size_t,char&) noexcept=nullptr;
};
GameLanguageObservation ProbeGameLanguage(const GameLanguageProbeBackend&) noexcept;


GameLanguageObservation ReadGameLanguage() noexcept;
}
