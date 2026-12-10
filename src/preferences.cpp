#include "rf/preferences.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <cerrno>
#include <cstdlib>
#include <locale.h>
#include <stdexcept>

namespace rf {
namespace {
std::string Utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const auto units = static_cast<int>(text.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), units,
        nullptr, 0, nullptr, nullptr);
    
    if (bytes <= 0) throw std::runtime_error("Invalid UTF-16 preference value");
    std::string result(static_cast<std::size_t>(bytes), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), units,
        result.data(), bytes, nullptr, nullptr)) throw std::runtime_error("Cannot encode preference value");
    return result;
}
void Count(PreferenceDiagnostics& diagnostics, ConfigValueStatus status) {
    ++diagnostics.read;
    switch (status) {
    case ConfigValueStatus::missing: ++diagnostics.missing; break;
    case ConfigValueStatus::invalid: ++diagnostics.invalid; break;
    case ConfigValueStatus::out_of_range: ++diagnostics.out_of_range; break;
    default: break;
    }
}
struct CLocale {
    _locale_t value = _create_locale(LC_ALL, "C");
    ~CLocale() { if (value) _free_locale(value); }
};
}

std::uint32_t Rgba::Packed() const noexcept {
    return static_cast<std::uint32_t>(red) | (static_cast<std::uint32_t>(green) << 8) |
        (static_cast<std::uint32_t>(blue) << 16) | (static_cast<std::uint32_t>(alpha) << 24);
}

ReferenceRealResult ParseReferenceReal(std::string_view value) {
    static const CLocale locale;
    if (!locale.value) throw std::runtime_error("Cannot create C locale");
    const std::string terminated(value);
    char* end = nullptr;
    const int previous_errno = errno;
    errno = 0;
    const double result = _strtod_l(terminated.c_str(), &end, locale.value);
    const bool range = errno == ERANGE;
    errno = previous_errno;
    const auto consumed = static_cast<std::size_t>(end - terminated.c_str());
    if (!consumed) return {12.0, 0, ConfigValueStatus::invalid};
    return {result, consumed, range ? ConfigValueStatus::out_of_range : ConfigValueStatus::present};
}


DecodedPreferences DecodePreferences(const ConfigDocument& document) {
    DecodedPreferences decoded;
    auto& preferences = decoded.values;
    auto& diagnostics = decoded.diagnostics;
    const auto integer = [&](const wchar_t* section, const wchar_t* key, std::int32_t fallback) {
        const auto parsed = document.GetReferenceInteger(section, key, fallback);
        Count(diagnostics, parsed.status);
        return parsed.value;
    };
    const auto byte = [&](const wchar_t* section, const wchar_t* key, std::int32_t fallback) {
        const auto value = integer(section, key, fallback);
        if (value < 0 || value > 255) ++diagnostics.narrowed;
        return static_cast<std::uint8_t>(static_cast<std::uint32_t>(value));
    };
    const auto boolean = [&](const wchar_t* section, const wchar_t* key, bool fallback) {
        const auto parsed = document.GetReferenceBoolean(section, key, fallback);
        Count(diagnostics, parsed.status);
        return parsed.value;
    };
    const auto string = [&](const wchar_t* section, const wchar_t* key) {
        const auto parsed = document.Get(section, key);
        Count(diagnostics, parsed ? ConfigValueStatus::present : ConfigValueStatus::missing);
        return parsed.value_or(L"");
    };
    const auto font_size = [&](const wchar_t* key) {
        const auto stored = document.Get(L"DISPLAY", key);
        if (!stored) { Count(diagnostics, ConfigValueStatus::missing); return 12.0f; }
        const auto parsed = ParseReferenceReal(Utf8(*stored));
        Count(diagnostics, parsed.status);
        return static_cast<float>(parsed.value); 
    };
    constexpr const wchar_t* sound_enabled[] = {L"StartUpBeep", L"NewSessionBeep", L"CheaterBeep"};
    constexpr const wchar_t* sound_file[] = {L"StartUpBeepSound", L"NewSessionBeepSound", L"CheaterBeepSound"};
    for (std::size_t i = 0; i < preferences.notifications.size(); ++i) {
        preferences.notifications[i].enabled = boolean(L"MOD", sound_enabled[i], true);
        preferences.notifications[i].sound = string(L"MOD", sound_file[i]);
    }
    constexpr const wchar_t* hotkeys[] = {L"Toggle_Banner_Hotkey", L"Toggle_PlayerDisplay_Hotkey",
        L"Toggle_EventLog_Hotkey", L"Toggle_NetStats_Hotkey", L"Kick_Flagged_Players_Hotkey"};
    for (std::size_t i = 0; i < preferences.hotkeys.size(); ++i)
        preferences.hotkeys[i] = byte(L"MOD", hotkeys[i], 112 + static_cast<std::int32_t>(i));
    constexpr const wchar_t* visibility[] = {L"DisplayBanner", L"DisplayPlayers", L"DisplayTime", L"DisplayPing"};
    preferences.display.flags = 0;
    for (std::size_t i = 0; i < 4; ++i)
        if (boolean(L"DISPLAY", visibility[i], true)) preferences.display.flags |= 1u << i;
    preferences.display.streamer_mode = boolean(L"DISPLAY", L"StreamerMode", false);
    preferences.display.health_enabled = boolean(L"DISPLAY", L"DisplayHealth", true);
    const auto corner=integer(L"DISPLAY",L"PlayerPanelCorner",2);
    preferences.display.panel_corner=corner>=1 && corner<=4?corner:2;
    const auto panel_width=integer(L"DISPLAY",L"PlayerPanelWidth",600);
    const auto panel_row_height=integer(L"DISPLAY",L"PlayerPanelRowHeight",36);
    preferences.display.panel_width=panel_width>=400 && panel_width<=900?panel_width:600;
    preferences.display.panel_row_height=panel_row_height>=28 && panel_row_height<=80?panel_row_height:36;
    preferences.display.panel_slot=boolean(L"DISPLAY",L"PlayerPanelShowSlot",true);
    preferences.display.panel_role=boolean(L"DISPLAY",L"PlayerPanelShowRole",true);
    preferences.display.panel_avatar=boolean(L"DISPLAY",L"PlayerPanelShowAvatar",true);
    preferences.display.panel_character=boolean(L"DISPLAY",L"PlayerPanelShowCharacter",true);
    preferences.display.panel_steam=boolean(L"DISPLAY",L"PlayerPanelShowSteamName",true);
    preferences.display.panel_level=boolean(L"DISPLAY",L"PlayerPanelShowLevel",true);
    preferences.display.panel_ping=boolean(L"DISPLAY",L"PlayerPanelShowPing",true);
    preferences.display.font = string(L"DISPLAY", L"BannerFont");
    preferences.display.banner_font_size = font_size(L"BannerFontSize");
    preferences.display.menu_font_size = font_size(L"MenuFontSize");
    preferences.display.port = integer(L"DISPLAY", L"DisplayPort", 0);
    const auto color = [&](const wchar_t* prefix, Rgba fallback) {
        const std::wstring name(prefix);
        return Rgba{byte(L"DISPLAY", (name + L"Red").c_str(), fallback.red),
            byte(L"DISPLAY", (name + L"Green").c_str(), fallback.green),
            byte(L"DISPLAY", (name + L"Blue").c_str(), fallback.blue),
            byte(L"DISPLAY", (name + L"Alpha").c_str(), fallback.alpha)};
    };
    preferences.display.banner = color(L"Banner", {});
    preferences.display.cheating = color(L"Cheater", {205, 0, 26, 255});
    preferences.display.glitch = color(L"Glitcher", {255, 255, 106, 255});
    preferences.display.latency = color(L"Latency", {});
    constexpr const wchar_t* volumes[] = {L"BootVolume_Music", L"BootVolume_Sound", L"BootVolume_Voice"};
    for (std::size_t i = 0; i < 3; ++i) preferences.game.boot_volume[i] = byte(L"GAME", volumes[i], 5);
    preferences.game.block_owner_flagged = boolean(L"GAME", L"Block_Alts", true);
    preferences.game.flag_glitches = boolean(L"GAME", L"Flag_Glitches", true);
    preferences.game.steam_name_as_ign = boolean(L"GAME", L"Steam_Name_As_IGN", false);
    preferences.game.latency_definition = integer(L"GAME", L"Latency_Definition", 99999);
    preferences.game.backup_saves = boolean(L"GAME", L"Backup_Saves", false);
    preferences.game.backup_count = integer(L"GAME", L"Backup_Count", 5);
    return decoded;
}
} 
