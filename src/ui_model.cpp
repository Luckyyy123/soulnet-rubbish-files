#include "rf/ui_model.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace rf {
namespace {
std::wstring Text(std::wstring_view input, std::size_t bound = 160) {
    std::wstring out(input.substr(0, bound));
    for (auto& ch : out) if (ch < L' ' || ch == 0x7f) ch = L' ';
    
    
    if (!out.empty() && out.back() >= 0xd800 && out.back() <= 0xdbff) out.pop_back();
    return out;
}
}
bool UiModel::Configure(const Preferences& preferences, std::wstring* error) {
    if (error) error->clear();
    HotkeyBindings bindings;
    for (std::size_t i = 0; i < bindings.keys.size(); ++i) bindings.keys[i] = preferences.hotkeys[i];
    LocalHotkeys candidate;
    
    if (!candidate.Configure(bindings, {preferences.display.flags, 0})) {
        if (error) *error = L"Display hotkeys conflict with each other or numeric page keys";
        return false;
    }
    auto copy = preferences;
    preferences_ = std::move(copy);
    hotkeys_ = candidate;
    return true;
}


UiFrame UiModel::BuildFrame(const UiInput& input) const {
    UiFrame frame;
    frame.state = hotkeys_.State(); frame.style = preferences_.display; frame.adapter = input.adapter;
    if (frame.state.flags & DisplayBanner) {
        if ((frame.state.flags & DisplayTime) && !input.clock.empty())
            frame.banner = L"[" + Text(input.clock, 32) + L"] ";
        frame.banner += L"[" + Text(input.identity, 96) + L" " + Text(input.version, 64) + L"]";
    }
    if (frame.state.flags & DisplayPlayers) {
        
        const auto candidates = (std::min)(input.players.size(), std::size_t{32});
        for (std::size_t i = 0; i < candidates; ++i) {
            const auto& player = input.players[i];
            if (!(player.flags & UiPlayerActive)) continue;
            auto color = preferences_.display.banner;
            std::wstring tag;
            
            
            const auto threshold = static_cast<std::uint64_t>(static_cast<std::int64_t>(preferences_.game.latency_definition));
            if ((frame.state.flags & DisplayPing) && player.ping_ms && threshold < *player.ping_ms) {
                color = preferences_.display.latency; tag += L" [PING]";
            }
            if (player.flags & UiPlayerGlitch) { color = preferences_.display.glitch; tag += L" [GLITCHING]"; }
            if (player.flags & UiPlayerCheating) { color = preferences_.display.cheating; tag += L" [CHEATING]"; }
            auto text = preferences_.display.streamer_mode ? L"玩家" + std::to_wstring(player.slot) : L"[" + std::to_wstring(player.slot) + L"] " + Text(player.name);
            if(player.connecting)text += L" (connecting...)";
            else {
                if (!preferences_.display.streamer_mode) text += L" (" + Text(player.connection, 64) + L")";
                text += L" [L:" + std::to_wstring(player.level) +
                    L" | W:" + std::to_wstring(player.weapon) + L"]";
                if(frame.state.flags & DisplayPing)
                    text += player.ping_ms ? L" [" + std::to_wstring(*player.ping_ms) + L"ms]" : L" [No Data]";
            }
            frame.players.push_back({player.slot, text + tag, color});
        }
    }
    if (!preferences_.display.streamer_mode && (frame.state.flags & DisplayEventLog)) {
        const auto first = input.events.size() > 8 ? input.events.size() - 8 : 0;
        for (auto i = first; i < input.events.size(); ++i) frame.events.push_back(Text(input.events[i], 240));
    }
    return frame;
}

int PreviewFontHeight(float requested) noexcept {
    if (!std::isfinite(requested) || requested < 8.0f || requested > 48.0f) return 18;
    return static_cast<int>(std::lround(requested * 1.5f));
}
} 
