#pragma once
#include "rf/preferences.h"
#include "rf/diagnostics.h"
#include "rf/adapter_status.h"
#include <optional>

namespace rf {
constexpr std::uint32_t DisplayTime = 4, DisplayPing = 8;
constexpr std::uint32_t UiPlayerActive = 1, UiPlayerGlitch = 0x80000, UiPlayerCheating = 0x100000;
struct UiPlayer {
    std::uint32_t slot = 0, flags = 0;
    std::wstring name, connection;
    std::uint32_t level = 0, weapon = 0;
    std::optional<std::uint64_t> ping_ms;
    
    bool connecting = false;
};
struct UiInput {
    std::wstring version = L"0.1 - By NoNo", clock;
    std::vector<UiPlayer> players;
    std::vector<std::wstring> events;
    AdapterStatusSnapshot adapter;
    
    std::wstring identity = L"rf";
};
struct UiRow { std::uint32_t slot; std::wstring text; Rgba color; };
struct UiFrame {
    DisplayState state;
    DisplayPreferences style;
    std::wstring banner;
    std::vector<UiRow> players;
    std::vector<std::wstring> events;
    AdapterStatusSnapshot adapter;
};


class UiModel final {
public:
    bool Configure(const Preferences& preferences, std::wstring* error = nullptr);
    bool OnKey(std::uint16_t key, bool released) { return hotkeys_.OnKey(key, released); }
    void FocusLost() { hotkeys_.ResetKeys(); }
    const Preferences& Settings() const { return preferences_; }
    const DisplayState& State() const { return hotkeys_.State(); }
    UiFrame BuildFrame(const UiInput&) const;
private:
    Preferences preferences_;
    LocalHotkeys hotkeys_;
};

int PreviewFontHeight(float requested) noexcept;
} 
