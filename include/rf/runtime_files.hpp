#pragma once
#include "rf/preferences.h"
#include "rf/borderless_chord.hpp"
#include "rf/notification_sound.hpp"
#include <filesystem>
namespace rf {

struct RuntimeFiles {
    std::filesystem::path root, logs, resources;
    DecodedPreferences preferences;
    NotificationSoundSettings sounds;
    std::array<std::uint16_t,4> display_hotkeys{{112,113,0,0}};
    std::wstring diagnostic;
    std::filesystem::path font_file;
    std::uint16_t kick_hotkey=116;
    unsigned borderless_chord=DefaultBorderlessChord;
    bool loaded=false;
    static RuntimeFiles Load(const std::filesystem::path& dll);
    void Event(const char* message) const noexcept;
    
    
    
    
    
    bool TryEvent(const char* message) const noexcept;
    
    
    
    bool WriteTestSessionHeader(const char* build_id,const char* modules) const noexcept;
};
}
