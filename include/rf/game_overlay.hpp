#pragma once
#include "rf/ui_snapshot.h"
#include "rf/player_health_ui.hpp"
#include "rf/preferences.h"
#include "rf/cheat_reasons.h"
#include "rf/cheat_localization.hpp"
#include <cstdint>
#include <array>
#include <string>
#include <optional>
namespace rf::overlay {

struct Report {std::uint64_t presents=0,drawn=0,busy=0,failed=0;std::uint32_t installed=0,error=0;};
bool Initialize() noexcept;
void RequestBorderlessToggle() noexcept;

void ConfigurePresentation(const DisplayPreferences&);
bool ConfigureFont(const std::wstring& path) noexcept;
struct RosterAvatar {
    u64 identity=0,retry_at=0;
    bool ready=false;
    std::array<u32,32*32> bgra{};
};
inline std::wstring PanelPingText(const BsUiPlayerValue& player,const std::optional<u64>& estimate) {
    if(player.known&2u)return std::to_wstring(player.ping_ms)+L"ms";
    if(estimate)return std::to_wstring(*estimate)+L"ms";
    return L"—";
}
struct Details {
    std::array<std::optional<u64>,6> panel_ping{};
    std::array<RosterAvatar,6> avatars{};
    bool nickname_unavailable=false;
    std::uint32_t flags=15;
    std::array<std::wstring,8> events{};
    std::array<std::wstring,6> statistics{};
    GameLanguage language=GameLanguage::English;
    u64 reason_epoch=0,reason_revision=0;
    u32 reason_count=0;
    std::array<BsCheatReasonValue,32> reasons{};
};
void Publish(const BsUiSnapshot*,bool valid,const Details* details=nullptr) noexcept;
Report ReadReport() noexcept;
}
