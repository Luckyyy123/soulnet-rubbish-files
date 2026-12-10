#include "rf/ui_model.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
unsigned checks = 0;
void Check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
void Color(const rf::Rgba& color, unsigned red, unsigned green, unsigned blue, unsigned alpha) {
    Check(color.red == red && color.green == green && color.blue == blue && color.alpha == alpha, "named RGBA mapping");
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        rf::ConfigDocument empty;
        const auto defaults = rf::DecodePreferences(empty);
        Check(defaults.diagnostics.read == 56 && defaults.diagnostics.missing == 56, "original fallbacks and health extension counted");
        Check(defaults.values.display.health_enabled && defaults.values.display.panel_corner==2, "missing health setting defaults on");
        Check(!defaults.diagnostics.invalid && !defaults.diagnostics.out_of_range, "missing differs from invalid");
        const auto& fallback = defaults.values;
        Check(fallback.hotkeys == std::array<std::uint8_t, 5>{{112, 113, 114, 115, 116}}, "five default hotkeys");
        Check(fallback.display.flags == 15 && fallback.display.port == 0, "default display visibility/port");
        Check(fallback.display.banner_font_size == 12 && fallback.display.menu_font_size == 12, "shared DLL font fallback is 12 double narrowed to float");
        Check(fallback.game.boot_volume == std::array<std::uint8_t, 3>{{5, 5, 5}}, "all DLL volume fallbacks 5");
        Check(!fallback.game.backup_saves && fallback.game.backup_count == 5, "DLL backup fallbacks");
        Check(fallback.game.block_owner_flagged && !fallback.game.block_global_flagged && fallback.game.flag_glitches && !fallback.game.steam_name_as_ign, "default policy values retained without actions");
        Check(fallback.game.latency_definition == 99999, "default latency threshold");
        Color(fallback.display.banner, 255, 255, 255, 255);
        Color(fallback.display.cheating, 205, 0, 26, 255);
        Color(fallback.display.glitch, 255, 255, 106, 255);
        Color(fallback.display.latency, 255, 255, 255, 255);
        for (const auto& notice : fallback.notifications) Check(notice.enabled && notice.sound.empty(), "notification defaults");
        const auto shipped = rf::DecodePreferences(rf::MakeDefaultPreferences());
        Check(shipped.diagnostics.read == 56 && shipped.diagnostics.missing == 13, "historic distributed keys plus missing health extension");
        Check(shipped.values.display.health_enabled, "historic INI without health setting defaults on");
        Check(shipped.values.game.boot_volume == std::array<std::uint8_t, 3>{{7, 7, 7}}, "distributed volume separate from DLL fallbacks");
        Check(shipped.values.game.backup_saves && shipped.values.display.latency.alpha == 128, "distributed backup/latency overrides");

        rf::ConfigDocument document;
        Check(document.Parse(L"[MOD]\nStartUpBeep=OFF\nNewSessionBeep=YES\nCheaterBeep=0\n"
            L"StartUpBeepSound=start.wav\nNewSessionBeepSound=session.wav\nCheaterBeepSound=alert.wav\n"
            L"Toggle_Banner_Hotkey=0x141\nToggle_PlayerDisplay_Hotkey=0x142\nToggle_EventLog_Hotkey=0x143\n"
            L"Toggle_NetStats_Hotkey=0x144\nKick_Flagged_Players_Hotkey=116\n"
            L"[DISPLAY]\nDisplayBanner=off\nDisplayPlayers=on\nStreamerMode=1\nPlayerPanelCorner=4\nDisplayHealth=1\nDisplayTime=no\nDisplayPing=true\n"
            L"PlayerPanelWidth=720\nPlayerPanelRowHeight=48\nPlayerPanelShowSlot=0\nPlayerPanelShowRole=1\n"
            L"PlayerPanelShowAvatar=0\nPlayerPanelShowCharacter=1\nPlayerPanelShowSteamName=0\nPlayerPanelShowLevel=1\nPlayerPanelShowPing=0\n"
            L"BannerFont=custom.ttf\nBannerFontSize=12.5pt\nMenuFontSize=18.75tail\nDisplayPort=0x3\n"
            L"BannerRed=1\nBannerGreen=2\nBannerBlue=3\nBannerAlpha=4\n"
            L"CheaterRed=5\nCheaterGreen=6\nCheaterBlue=7\nCheaterAlpha=8\n"
            L"GlitcherRed=9\nGlitcherGreen=10\nGlitcherBlue=11\nGlitcherAlpha=12\n"
            L"LatencyRed=13\nLatencyGreen=14\nLatencyBlue=15\nLatencyAlpha=16\n"
            L"[GAME]\nBootVolume_Music=257\nBootVolume_Sound=-1\nBootVolume_Voice=0x103\n"
            L"Block_Alts=false\nBlock_Global_Blocked_Players=true\nFlag_Glitches=off\nSteam_Name_As_IGN=on\n"
            L"Latency_Definition=0777\nBackup_Saves=yes\nBackup_Count=12tail\n"), "complete 46-key fixture");
        const auto original_text = document.Serialize();
        auto decoded = rf::DecodePreferences(document);
        Check(document.Serialize() == original_text, "decoding has no document mutation");
        Check(decoded.diagnostics.read == 56 && !decoded.diagnostics.missing && !decoded.diagnostics.invalid && decoded.diagnostics.narrowed == 7, "per-key accounting and byte wrap reported");
        Check(decoded.values.display.panel_corner==4 && decoded.values.display.streamer_mode && decoded.values.display.health_enabled, "explicit health enable");
        const auto& panel=decoded.values.display;
        Check(panel.panel_width==720 && panel.panel_row_height==48 && !panel.panel_slot &&
            panel.panel_role && !panel.panel_avatar && panel.panel_character && !panel.panel_steam &&
            panel.panel_level && !panel.panel_ping,"panel dimensions and columns are independent");
        rf::ConfigDocument health_off,health_on,health_invalid;
        Check(health_off.Parse(L"[DISPLAY]\nDisplayHealth=0\nDisplayPlayers=1\n") &&
              !rf::DecodePreferences(health_off).values.display.health_enabled, "explicit health disable independent of player list");
        Check(health_on.Parse(L"[DISPLAY]\nDisplayHealth=1\nDisplayPlayers=0\n") &&
              rf::DecodePreferences(health_on).values.display.health_enabled &&
              !(rf::DecodePreferences(health_on).values.display.flags&2u), "health enabled with player list hidden");
        Check(health_invalid.Parse(L"[DISPLAY]\nDisplayHealth=invalid\n") &&
              rf::DecodePreferences(health_invalid).values.display.health_enabled, "invalid health setting falls back on");
        const auto& value = decoded.values;
        Check(!value.notifications[0].enabled && value.notifications[1].enabled && !value.notifications[2].enabled, "three independent sound toggles");
        Check(value.notifications[0].sound == L"start.wav" && value.notifications[1].sound == L"session.wav" && value.notifications[2].sound == L"alert.wav", "three independent raw sound names");
        Check(value.hotkeys == std::array<std::uint8_t, 5>{{65, 66, 67, 68, 116}}, "byte narrowing rather than clamp");
        Check(value.display.flags == 10 && value.display.port == 3, "four display flags independently mapped");
        Check(value.display.font == L"custom.ttf" && value.display.banner_font_size == 12.5f && value.display.menu_font_size == 18.75f, "font strings and distinct float fields");
        Color(value.display.banner, 1, 2, 3, 4); Color(value.display.cheating, 5, 6, 7, 8);
        Color(value.display.glitch, 9, 10, 11, 12); Color(value.display.latency, 13, 14, 15, 16);
        Check(value.display.banner.Packed() == 0x04030201u, "little-endian RGBA packing");
        Check(value.game.boot_volume == std::array<std::uint8_t, 3>{{1, 255, 3}}, "three volume bytes");
        Check(!value.game.block_owner_flagged && !value.game.block_global_flagged && !value.game.flag_glitches && value.game.steam_name_as_ign && value.game.backup_saves, "all five game booleans");
        Check(value.game.backup_count == 12 && value.game.latency_definition == 511, "base-zero game scalars");
        const auto real = rf::ParseReferenceReal("  -1.25e2tail");
        Check(real.value == -125 && real.consumed == 9 && real.status == rf::ConfigValueStatus::present, "float prefix and consumed length");
        for (const auto text : {"", " ", "bad", "+", "."}) {
            const auto invalid = rf::ParseReferenceReal(text);
            Check(invalid.value == 12 && invalid.consumed == 0 && invalid.status == rf::ConfigValueStatus::invalid, "float fixed fallback");
        }
        Check(std::isinf(rf::ParseReferenceReal("1e9999").value) && rf::ParseReferenceReal("1e9999").status == rf::ConfigValueStatus::out_of_range, "float range retained as original getter does");
        Check(std::isnan(rf::ParseReferenceReal("nan").value), "non-finite raw float retained");
        Check(rf::ParseReferenceReal("12,5").value == 12, "explicit C locale decimal separator");
        for (const auto font : {-1.0f, 0.0f, 1e9f, (std::numeric_limits<float>::infinity)(), (std::numeric_limits<float>::quiet_NaN)()})
            Check(rf::PreviewFontHeight(font) == 18, "invalid font rendering cannot overflow GDI dimensions");
        Check(rf::PreviewFontHeight(12.5f) == 19 && rf::PreviewFontHeight(48) == 72, "preview font policy");

        rf::UiModel model;
        std::wstring error;
        auto preferences = fallback;
        preferences.game.latency_definition = 50;
        preferences.display.latency = {21, 22, 23, 24};
        Check(model.Configure(preferences, &error) && error.empty(), "configure typed UI settings");
        rf::UiInput input;
        input.clock = L"18:40";
        input.players = {{1, 1, L"Normal", L"fixture", 120, 10, 50},
            {2, 1, L"Latency", L"fixture", 120, 10, 51},
            {3, 1 | rf::UiPlayerGlitch, L"Glitch", L"fixture", 120, 10, 51},
            {4, 1 | rf::UiPlayerGlitch | rf::UiPlayerCheating, L"Cheating", L"fixture", 120, 10, 51},
            {5, 0, L"Inactive", L"fixture", 0, 0, 999},
            {6, 1, L"No\nData", L"fixture", 1, 0, std::nullopt}};
        auto frame = model.BuildFrame(input);
        Check(frame.players.size() == 5 && frame.banner.find(input.clock) != std::wstring::npos, "active rows and display time");
        Check(frame.players[0].color.Packed() == preferences.display.banner.Packed(), "threshold equality not high latency");
        Check(frame.players[1].color.Packed() == preferences.display.latency.Packed(), "strictly higher latency color");
        Check(frame.players[2].color.Packed() == preferences.display.glitch.Packed(), "glitch overrides latency");
        Check(frame.players[3].color.Packed() == preferences.display.cheating.Packed(), "cheating overrides all lower priority colors");
        Check(frame.players[4].text.find(L"No Data") != std::wstring::npos && frame.players[4].text.find(L'\n') == std::wstring::npos, "missing ping and control text normalization");
        Check(frame.banner == L"[18:40] [rf 0.1 - By NoNo]", "reference timestamp precedes bracketed banner");
        Check(frame.players[1].text.find(L"[PING]") != std::wstring::npos, "reference ping marker");
        auto connecting = input;
        connecting.players[0].connecting = true;
        connecting.players[0].flags |= rf::UiPlayerCheating;
        const auto pending = model.BuildFrame(connecting).players[0];
        Check(pending.text == L"[1] Normal (connecting...) [CHEATING]", "pending profile omits unknown level but retains committed flag");
        Check(pending.color.Packed() == preferences.display.cheating.Packed(), "pending profile retains original flag highlight");
        Check(frame.events.empty() && !(frame.state.flags & rf::DisplayNetStats), "event/net panels initially hidden");
        rf::UiInput bounded;
        bounded.players.resize(40);
        bounded.players.push_back(input.players[0]);
        Check(model.BuildFrame(bounded).players.empty(), "UI limit bounds inspected rows, including inactive rows");
        bounded.players.assign(40, input.players[0]);
        Check(model.BuildFrame(bounded).players.size() == 32, "bounded row presentation");
        for (unsigned i = 0; i < 20; ++i) input.events.push_back(L"Event " + std::to_wstring(i));
        Check(model.OnKey(114, false), "event toggle wired");
        frame = model.BuildFrame(input);
        Check(frame.events.size() == 8 && frame.events.front() == L"Event 12", "event presentation retains bounded latest records");
        Check(model.OnKey(115, false) && (model.BuildFrame(input).state.flags & rf::DisplayNetStats), "network state panel toggle");
        Check(!model.OnKey(116, false), "F5 has no remote action in local UI");
        auto conflict = preferences; conflict.hotkeys[1] = conflict.hotkeys[0];
        const auto state_before = model.State();
        Check(!model.Configure(conflict, &error) && !error.empty() && model.State().flags == state_before.flags, "conflicting reconfiguration is transactional");
        conflict.hotkeys[1] = 0x31;
        Check(!model.Configure(conflict), "numeric-key binding conflict explicit");
        preferences.game.latency_definition = -1;
        Check(model.Configure(preferences), "negative latency setting retained");
        Check(model.BuildFrame(input).players[1].color.Packed() == preferences.display.banner.Packed(), "unsigned threshold conversion matches saved consumer");
        preferences.display.flags &= ~rf::DisplayPing;
        Check(model.Configure(preferences), "ping visibility disabled");
        frame = model.BuildFrame(input);
        Check(frame.players[1].text.find(L"ms]") == std::wstring::npos, "ping hidden in row text");
        Check(frame.players[1].color.Packed() == preferences.display.banner.Packed(), "ping visibility gates latency coloring");
        preferences.display.flags &= ~rf::DisplayTime;
        Check(model.Configure(preferences) && model.BuildFrame(input).banner.find(input.clock) == std::wstring::npos, "time visibility separate from banner");
        preferences.display.flags &= ~rf::DisplayBanner;
        Check(model.Configure(preferences) && model.BuildFrame(input).banner.empty(), "banner visibility");

        
        rf::LocalHotkeys keys;
        Check(keys.Configure({}), "latch fixture configured");
        Check(keys.OnKey(113, false), "hide player list");
        Check(!keys.OnKey(0x35, false), "hidden number press does not select");
        keys.OnKey(113, true);
        Check(keys.OnKey(113, false), "show player list while number held");
        Check(!keys.OnKey(0x35, false) && keys.State().selected_tab == 0, "repeat after hidden press remains latched");
        keys.OnKey(0x35, true);
        Check(keys.OnKey(0x35, false) && keys.State().selected_tab == 4, "release enables subsequent selection");
        Check(!keys.OnKey(0x31, false) && keys.State().selected_tab == 4, "numeric latch shared across keys");

        if (argc > 1) {
            rf::ConfigDocument original;
            Check(original.Load(argv[1]), "read supplied distributed INI");
            const auto observed = rf::DecodePreferences(original);
            Check(observed.diagnostics.read == 56 && observed.diagnostics.missing == 14 && !observed.diagnostics.invalid, "historic supplied keys consumed with panel default on");
            Check(observed.values.hotkeys == shipped.values.hotkeys && observed.values.display.latency.Packed() == shipped.values.display.latency.Packed(), "distributed INI agrees with retained shipped defaults");
        }
        std::cout << "{\"suite\":\"preferences_ui\",\"result\":\"PASS\",\"checks\":" << checks
            << ",\"observed_keys\":46,\"live_game\":false}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL after " << checks << ": " << error.what() << '\n';
        return 1;
    }
}
