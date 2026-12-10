#include "rf/diagnostics.h"

#include <fstream>
#include <stdexcept>
#include <utility>

namespace rf {
namespace {
bool IsLocalAbsolute(const std::filesystem::path& path) {
    
    if (path.empty() || !path.is_absolute()) return false;
    const auto raw = path.native();
    
    
    if (raw.size() > 1 && ((raw[0] == '\\' && raw[1] == '\\') ||
                          (raw[0] == '/' && raw[1] == '/'))) return false;
    return true;
}
const char* LevelName(LogLevel level) {
    switch (level) {
    case LogLevel::Info: return "Info";
    case LogLevel::Warning: return "Warning";
    case LogLevel::Error: return "Error";
    }
    return nullptr;
}
std::string Escape(std::string_view message) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(message.size());
    for (const unsigned char c : message) {
        if (c == '\\') { text += "\\\\"; }
        else if (c < 0x20 || c == 0x7f) {
            text += "\\x"; text += hex[c >> 4]; text += hex[c & 0xf];
        } else { text += static_cast<char>(c); }
    }
    return text;
}
} 

LocalLog::LocalLog(LogOptions options) : options_(options) {
    if (!options.queue_capacity || options.queue_capacity > 4096 ||
        !options.max_message_bytes || options.max_message_bytes > 4096 ||
        !options.max_file_bytes || options.max_file_bytes > (1ull << 30))
        throw std::invalid_argument("LocalLog bounds outside supported range");
}
LogResult LocalLog::Result(LogResult result) { stats_.last_result = result; return result; }
LogResult LocalLog::Open(const std::filesystem::path& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!IsLocalAbsolute(path)) return Result(LogResult::InvalidArgument);
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    
    if (error && error != std::errc::no_such_file_or_directory) {
        ++stats_.io_failures; return Result(LogResult::OpenFailed);
    }
    if (std::filesystem::exists(status) && !std::filesystem::is_regular_file(status))
        return Result(LogResult::InvalidArgument);
    std::ofstream stream(path, std::ios::binary | std::ios::app);
    if (!stream) { ++stats_.io_failures; return Result(LogResult::OpenFailed); }
    stream.close();
    if (!stream) { ++stats_.io_failures; return Result(LogResult::OpenFailed); }
    path_ = path;
    return Result(LogResult::Ok);
}
LogResult LocalLog::Enqueue(std::uint64_t timestamp, LogLevel level, std::string_view message) {
    std::lock_guard<std::mutex> lock(mutex_);
    const char* name = LevelName(level);
    if (!name || message.size() > options_.max_message_bytes) {
        ++stats_.rejected; return Result(LogResult::InvalidArgument);
    }
    if (queue_.size() >= options_.queue_capacity) {
        ++stats_.rejected; return Result(LogResult::QueueFull);
    }
    std::string line = "[" + std::to_string(timestamp) + "] [" + name + "] ";
    line += Escape(message); line += '\n';
    queue_.push_back(std::move(line));
    ++stats_.accepted;
    return Result(LogResult::Ok);
}
LogResult LocalLog::Flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (path_.empty()) return Result(LogResult::NotOpen);
    if (queue_.empty()) return Result(LogResult::Ok);
    std::error_code error;
    auto size = std::filesystem::file_size(path_, error);
    if (error) { ++stats_.io_failures; return Result(LogResult::OpenFailed); }
    std::ofstream stream(path_, std::ios::binary | std::ios::app);
    if (!stream) { ++stats_.io_failures; return Result(LogResult::OpenFailed); }
    while (!queue_.empty()) {
        const auto& line = queue_.front();
        if (size > options_.max_file_bytes || line.size() > options_.max_file_bytes - size)
            return Result(LogResult::FileLimit);
        stream.write(line.data(), static_cast<std::streamsize>(line.size()));
        stream.flush();
        const auto written_size = line.size();
        queue_.pop_front();
        if (!stream) { ++stats_.io_failures; return Result(LogResult::WriteFailed); }
        size += written_size; ++stats_.written;
    }
    stream.close();
    if (!stream) { ++stats_.io_failures; return Result(LogResult::WriteFailed); }
    return Result(LogResult::Ok);
}
void LocalLog::Close() { std::lock_guard<std::mutex> lock(mutex_); path_.clear(); }
LogStats LocalLog::Stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto result = stats_; result.pending = queue_.size(); return result;
}

bool LocalHotkeys::Configure(const HotkeyBindings& bindings, DisplayState initial) {
    if (initial.selected_tab >= 5) return false;
    for (std::size_t i = 0; i < bindings.keys.size(); ++i) {
        const auto key = bindings.keys[i];
        
        
        if (key > 255 || (key >= 0x31 && key <= 0x35)) return false;
        for (std::size_t j = 0; j < i; ++j)
            if (key && key == bindings.keys[j]) return false;
    }
    bindings_ = bindings; state_ = initial; ResetKeys(); return true;
}
bool LocalHotkeys::OnKey(std::uint16_t key, bool released) {
    if (!key || key > 255) return false;
    constexpr std::array<std::uint32_t, 4> masks{{1, 2, 0x10, 0x20}};
    for (std::size_t i = 0; i < bindings_.keys.size(); ++i) {
        if (key != bindings_.keys[i]) continue;
        if (released) { latched_[i] = false; return false; }
        if (latched_[i]) return false;
        latched_[i] = true; state_.flags ^= masks[i]; return true;
    }
    if (key >= 0x31 && key <= 0x35) {
        if (released) { tab_latched_ = false; return false; }
        if (tab_latched_) return false;
        tab_latched_ = true;
        
        if (!(state_.flags & DisplayPlayers)) return false;
        const auto tab = static_cast<std::uint32_t>(key - 0x31);
        const bool changed = state_.selected_tab != tab;
        state_.selected_tab = tab; return changed;
    }
    return false;
}

void LocalHotkeys::Poll(const KeySnapshot& down, bool focused) {
    if (!focused) { ResetKeys(); return; }
    if (baseline_needed_) {
        previous_ = down; baseline_needed_ = false;
        
        for (std::size_t i = 0; i < bindings_.keys.size(); ++i)
            latched_[i] = bindings_.keys[i] && down[bindings_.keys[i]];
        for (std::size_t key = 0x31; key <= 0x35; ++key) tab_latched_ |= down[key];
        return;
    }
    
    for (std::uint16_t key = 1; key < 256; ++key)
        if (previous_[key] && !down[key]) OnKey(key, true);
    for (std::uint16_t key = 1; key < 256; ++key)
        if (!previous_[key] && down[key]) OnKey(key, false);
    previous_ = down;
}
void LocalHotkeys::ResetKeys() {
    latched_.fill(false); tab_latched_ = false;
    previous_.fill(false); baseline_needed_ = true;
}
} 
