#pragma once
#include "rf/config.h"
#include <array>

namespace rf {

struct Rgba {
    std::uint8_t red = 255, green = 255, blue = 255, alpha = 255;
    std::uint32_t Packed() const noexcept;
};
struct NotificationPreference { bool enabled = true; std::wstring sound; };
struct DisplayPreferences {
    std::uint32_t flags = 0x0f;
    bool streamer_mode = false;
    int panel_corner = 2;
    int panel_width = 600, panel_row_height = 36;
    bool panel_slot = true, panel_role = true, panel_avatar = true;
    bool panel_character = true, panel_steam = true, panel_level = true, panel_ping = true;
    bool health_enabled = true; 
    std::wstring font;
    float banner_font_size = 12.0f, menu_font_size = 12.0f;
    std::int32_t port = 0;
    Rgba banner{}, cheating{205, 0, 26, 255}, glitch{255, 255, 106, 255}, latency{};
};
struct GamePreferences {
    std::array<std::uint8_t, 3> boot_volume{{5, 5, 5}};
    std::int32_t latency_definition = 99999, backup_count = 5;
    
    bool block_owner_flagged = true, block_global_flagged = false, flag_glitches = true;
    bool steam_name_as_ign = false, backup_saves = false;
};
struct Preferences {
    std::array<NotificationPreference, 3> notifications;
    std::array<std::uint8_t, 5> hotkeys{{112, 113, 114, 115, 116}};
    DisplayPreferences display;
    GamePreferences game;
};
struct PreferenceDiagnostics {
    std::size_t read = 0, missing = 0, invalid = 0, out_of_range = 0, narrowed = 0;
};
struct DecodedPreferences { Preferences values; PreferenceDiagnostics diagnostics; };
struct ReferenceRealResult { double value; std::size_t consumed; ConfigValueStatus status; };



ReferenceRealResult ParseReferenceReal(std::string_view value);



DecodedPreferences DecodePreferences(const ConfigDocument& document);
} 
