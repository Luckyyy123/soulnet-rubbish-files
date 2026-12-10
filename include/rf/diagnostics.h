#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

namespace rf {

enum class LogLevel { Info, Warning, Error };
enum class LogResult { Ok, InvalidArgument, QueueFull, NotOpen, OpenFailed, WriteFailed, FileLimit };
struct LogOptions {
    std::size_t queue_capacity = 256;
    std::size_t max_message_bytes = 2048;
    std::uint64_t max_file_bytes = 4 * 1024 * 1024;
};
struct LogStats {
    std::uint64_t accepted = 0, written = 0, rejected = 0, io_failures = 0;
    std::size_t pending = 0;
    LogResult last_result = LogResult::Ok;
};










class LocalLog final {
public:
    explicit LocalLog(LogOptions options = {});
    LogResult Open(const std::filesystem::path& caller_selected_local_path);
    LogResult Enqueue(std::uint64_t caller_timestamp_ms, LogLevel, std::string_view);
    LogResult Flush();
    void Close(); 
    LogStats Stats() const;
private:
    LogResult Result(LogResult);
    LogOptions options_;
    mutable std::mutex mutex_;
    std::filesystem::path path_;
    std::deque<std::string> queue_;
    LogStats stats_;
};


constexpr std::uint32_t DisplayBanner = 0x01;
constexpr std::uint32_t DisplayPlayers = 0x02;
constexpr std::uint32_t DisplayEventLog = 0x10;
constexpr std::uint32_t DisplayNetStats = 0x20;
struct HotkeyBindings {
    
    
    std::array<std::uint16_t, 4> keys{{112, 113, 114, 115}};
};
struct DisplayState {
    std::uint32_t flags = 0x0f; 
    std::uint32_t selected_tab = 0;
};
using KeySnapshot = std::array<bool, 256>;





class LocalHotkeys final {
public:
    bool Configure(const HotkeyBindings&, DisplayState initial = {});
    bool OnKey(std::uint16_t virtual_key, bool released);
    void Poll(const KeySnapshot& down, bool focused = true);
    void ResetKeys();
    const DisplayState& State() const { return state_; }
private:
    HotkeyBindings bindings_;
    DisplayState state_;
    std::array<bool, 4> latched_{};
    bool tab_latched_ = false, baseline_needed_ = true;
    KeySnapshot previous_{};
};

} 
