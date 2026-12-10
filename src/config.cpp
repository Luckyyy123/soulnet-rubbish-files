#include "rf/config.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <algorithm>
#include <limits>
#include <utility>

namespace rf {
namespace {
bool Fail(std::wstring* error, const wchar_t* message) {
    if (error) *error = message;
    return false;
}
std::wstring_view Trim(std::wstring_view text) {
    while (!text.empty() && (text.front() == L' ' || text.front() == L'\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == L' ' || text.back() == L'\t')) text.remove_suffix(1);
    return text;
}
bool Equal(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    if (a.empty()) return true;
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
        static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}
bool ValidUtf16(std::wstring_view text) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto ch = static_cast<unsigned>(text[i]);
        if (ch == 0) return false;
        if (ch >= 0xd800 && ch <= 0xdbff) {
            if (++i == text.size()) return false;
            const auto low = static_cast<unsigned>(text[i]);
            if (low < 0xdc00 || low > 0xdfff) return false;
        } else if (ch >= 0xdc00 && ch <= 0xdfff) return false;
    }
    return true;
}
bool HasLineControl(std::wstring_view text) {
    return text.find_first_of(std::wstring_view(L"\r\n\0", 3)) != std::wstring_view::npos;
}
class Handle {
public:
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() { if (value_ != INVALID_HANDLE_VALUE) CloseHandle(value_); }
    HANDLE get() const { return value_; }
    void close() { if (value_ != INVALID_HANDLE_VALUE) { CloseHandle(value_); value_ = INVALID_HANDLE_VALUE; } }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
private:
    HANDLE value_;
};
}

bool ConfigDocument::Parse(std::wstring_view text, std::wstring* error) {
    if (error) error->clear();
    if (text.size() > max_text_units) return Fail(error, L"INI text exceeds limit");
    if (!ValidUtf16(text)) return Fail(error, L"INI contains NUL or invalid UTF-16");
    if (!text.empty() && text.front() == 0xfeff) text.remove_prefix(1);
    std::vector<Line> parsed;
    std::wstring section;
    while (!text.empty()) {
        const auto end = text.find_first_of(L"\r\n");
        const auto raw = text.substr(0, end);
        if (raw.size() > max_line_units || parsed.size() >= max_lines)
            return Fail(error, L"INI line limit exceeded");
        Line line; line.raw.assign(raw); line.section = section;
        const auto clean = Trim(raw);
        if (!clean.empty() && clean.front() != L';' && clean.front() != L'#') {
            if (clean.front() == L'[') {
                if (clean.size() < 3 || clean.back() != L']')
                    return Fail(error, L"Invalid INI section");
                const auto name = Trim(clean.substr(1, clean.size() - 2));
                if (name.empty() || name.find_first_of(L"[]") != std::wstring_view::npos)
                    return Fail(error, L"Invalid INI section name");
                section.assign(name); line.section = section;
            } else {
                const auto equals = clean.find(L'=');
                if (equals != std::wstring_view::npos) {
                    const auto key = Trim(clean.substr(0, equals));
                    if (key.empty()) return Fail(error, L"Empty INI key");
                    line.entry = true; line.key.assign(key);
                    line.value.assign(Trim(clean.substr(equals + 1)));
                }
                
            }
        }
        parsed.push_back(std::move(line));
        if (end == std::wstring_view::npos) break;
        const auto skip = (text[end] == L'\r' && end + 1 < text.size() && text[end + 1] == L'\n') ? 2u : 1u;
        text.remove_prefix(end + skip);
    }
    lines_ = std::move(parsed);
    return true;
}

std::wstring ConfigDocument::Serialize() const {
    std::wstring text;
    for (const auto& line : lines_) { text += line.raw; text += L"\r\n"; }
    return text;
}

std::optional<std::wstring> ConfigDocument::Get(std::wstring_view section, std::wstring_view key) const {
    section = Trim(section); key = Trim(key);
    if (section.size() > max_line_units || key.size() > max_line_units) return std::nullopt;
    for (auto i = lines_.rbegin(); i != lines_.rend(); ++i)
        if (i->entry && Equal(i->section, section) && Equal(i->key, key)) return i->value;
    return std::nullopt;
}

std::int64_t ConfigDocument::GetInteger(std::wstring_view section, std::wstring_view key,
    std::int64_t fallback, std::int64_t minimum, std::int64_t maximum, ConfigValueStatus* status) const {
    const auto result = [&](ConfigValueStatus state) { if (status) *status = state; return fallback; };
    if (minimum > maximum) return result(ConfigValueStatus::invalid);
    const auto stored = Get(section, key);
    if (!stored) return result(ConfigValueStatus::missing);
    auto value = Trim(*stored);
    bool negative = false;
    if (!value.empty() && (value.front() == L'+' || value.front() == L'-')) {
        negative = value.front() == L'-'; value.remove_prefix(1);
    }
    if (value.empty()) return result(ConfigValueStatus::invalid);
    const std::uint64_t limit = static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)()) + (negative ? 1u : 0u);
    std::uint64_t number = 0;
    for (const auto digit : value) {
        if (digit < L'0' || digit > L'9') return result(ConfigValueStatus::invalid);
        const auto n = static_cast<std::uint64_t>(digit - L'0');
        if (number > (limit - n) / 10u) return result(ConfigValueStatus::out_of_range);
        number = number * 10u + n;
    }
    const auto signed_value = negative ? (number == limit ? (std::numeric_limits<std::int64_t>::min)() : -static_cast<std::int64_t>(number)) : static_cast<std::int64_t>(number);
    if (signed_value < minimum || signed_value > maximum) return result(ConfigValueStatus::out_of_range);
    if (status) *status = ConfigValueStatus::present;
    return signed_value;
}

bool ConfigDocument::GetBoolean(std::wstring_view section, std::wstring_view key, bool fallback,
    ConfigValueStatus* status) const {
    return GetInteger(section, key, fallback ? 1 : 0, 0, 1, status) != 0;
}

bool ConfigDocument::Set(std::wstring_view section, std::wstring_view key, std::wstring_view value,
    std::wstring* error) {
    if (error) error->clear();
    section = Trim(section); key = Trim(key); value = Trim(value);
    if (section.size() > max_line_units - 2 || key.empty() || key.size() > max_line_units ||
        value.size() > max_line_units || HasLineControl(section) || HasLineControl(key) || HasLineControl(value) ||
        section.find_first_of(L"[]") != std::wstring_view::npos || key.find_first_of(L"=[]") != std::wstring_view::npos ||
        key.front() == L';' || key.front() == L'#' || !ValidUtf16(section) || !ValidUtf16(key) || !ValidUtf16(value))
        return Fail(error, L"Invalid INI name or value");
    const auto raw = std::wstring(key) + L" = " + std::wstring(value);
    if (raw.size() > max_line_units) return Fail(error, L"INI line limit exceeded");
    auto candidate = *this;
    auto found = std::find_if(candidate.lines_.rbegin(), candidate.lines_.rend(), [&](const Line& line) {
        return line.entry && Equal(line.section, section) && Equal(line.key, key);
    });
    if (found != candidate.lines_.rend()) { found->raw = raw; found->value.assign(value); }
    else {
        
        std::size_t position = 0;
        bool section_found = section.empty();
        for (std::size_t i = 0; i < candidate.lines_.size(); ++i) {
            if (Equal(candidate.lines_[i].section, section)) { position = i + 1; section_found = true; }
        }
        if (!section_found) {
            Line heading; heading.raw = L"[" + std::wstring(section) + L"]"; heading.section.assign(section);
            candidate.lines_.push_back(std::move(heading)); position = candidate.lines_.size();
        }
        Line entry; entry.raw = raw; entry.section.assign(section); entry.key.assign(key); entry.value.assign(value); entry.entry = true;
        candidate.lines_.insert(candidate.lines_.begin() + static_cast<std::ptrdiff_t>(position), std::move(entry));
    }
    if (candidate.lines_.size() > max_lines || candidate.Serialize().size() > max_text_units)
        return Fail(error, L"INI document limit exceeded");
    lines_ = std::move(candidate.lines_);
    return true;
}


bool ConfigDocument::Load(const std::filesystem::path& path, std::wstring* error) {
    if (error) error->clear();
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) return Fail(error, L"Cannot open INI");
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file.get(), &length) || length.QuadPart < 0 || length.QuadPart > max_file_bytes)
        return Fail(error, L"INI file size exceeds limit");
    std::string bytes(static_cast<std::size_t>(length.QuadPart), '\0');
    DWORD read = 0;
    if (!bytes.empty() && (!ReadFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size()))
        return Fail(error, L"Cannot read complete INI");
    std::wstring decoded;
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(bytes[i]); };
    if (bytes.size() >= 2 && byte(0) == 0xff && byte(1) == 0xfe) {
        if (bytes.size() % 2 != 0) return Fail(error, L"Truncated UTF-16 INI");
        decoded.reserve((bytes.size() - 2) / 2);
        for (std::size_t i = 2; i < bytes.size(); i += 2)
            decoded.push_back(static_cast<wchar_t>(byte(i) | (static_cast<unsigned>(byte(i + 1)) << 8)));
    } else {
        const auto offset = bytes.size() >= 3 && byte(0) == 0xef && byte(1) == 0xbb && byte(2) == 0xbf ? 3u : 0u;
        const auto count = static_cast<int>(bytes.size() - offset);
        if (count != 0) {
            const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data() + offset, count, nullptr, 0);
            if (units <= 0) return Fail(error, L"INI must be UTF-8 or UTF-16LE");
            decoded.resize(static_cast<std::size_t>(units));
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data() + offset, count, decoded.data(), units))
                return Fail(error, L"Cannot decode INI");
        }
    }
    return Parse(decoded, error);
}

bool ConfigDocument::Save(const std::filesystem::path& path, std::wstring* error) const {
    if (error) error->clear();
    const auto text = Serialize();
    const int count = text.empty() ? 0 : WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if ((!text.empty() && count <= 0) || static_cast<std::size_t>(count) + 3 > max_file_bytes)
        return Fail(error, L"Encoded INI exceeds limit");
    std::string bytes("\xef\xbb\xbf"); bytes.resize(static_cast<std::size_t>(count) + 3);
    if (count && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), bytes.data() + 3, count, nullptr, nullptr))
        return Fail(error, L"Cannot encode INI");
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        auto temporary = path;
        temporary += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) + L"." + std::to_wstring(attempt);
        Handle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file.get() == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS) continue;
            return Fail(error, L"Cannot create temporary INI");
        }
        DWORD written = 0;
        const bool complete = WriteFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size() && FlushFileBuffers(file.get());
        file.close();
        if (complete && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        DeleteFileW(temporary.c_str());
        return Fail(error, L"Cannot commit INI");
    }
    return Fail(error, L"Cannot allocate temporary INI name");
}

const std::vector<PreferenceDefault>& LocalPreferenceDefaults() {
    static const std::vector<PreferenceDefault> defaults = {
        {L"MOD", L"StartUpBeep", L"1"}, {L"MOD", L"StartUpBeepSound", L""},
        {L"MOD", L"NewSessionBeep", L"1"}, {L"MOD", L"NewSessionBeepSound", L""},
        {L"MOD", L"CheaterBeep", L"1"}, {L"MOD", L"CheaterBeepSound", L""},
        {L"MOD", L"Toggle_Banner_Hotkey", L"112"}, {L"MOD", L"Toggle_PlayerDisplay_Hotkey", L"113"},
        {L"MOD", L"Toggle_EventLog_Hotkey", L"114"}, {L"MOD", L"Toggle_NetStats_Hotkey", L"115"},
        {L"MOD", L"Kick_Flagged_Players_Hotkey", L"116"},
        {L"DISPLAY", L"StreamerMode", L"0"}, {L"DISPLAY", L"DisplayBanner", L"1"}, {L"DISPLAY", L"DisplayPlayers", L"1"},
        {L"DISPLAY", L"DisplayTime", L"1"}, {L"DISPLAY", L"DisplayPing", L"1"},
        {L"DISPLAY", L"BannerFont", L""}, {L"DISPLAY", L"BannerFontSize", L"12"},
        {L"DISPLAY", L"DisplayPort", L"0"}, {L"DISPLAY", L"BannerRed", L"255"},
        {L"DISPLAY", L"BannerGreen", L"255"}, {L"DISPLAY", L"BannerBlue", L"255"},
        {L"DISPLAY", L"BannerAlpha", L"255"}, {L"DISPLAY", L"CheaterRed", L"205"},
        {L"DISPLAY", L"CheaterGreen", L"0"}, {L"DISPLAY", L"CheaterBlue", L"26"},
        {L"DISPLAY", L"CheaterAlpha", L"255"}, {L"DISPLAY", L"GlitcherRed", L"255"},
        {L"DISPLAY", L"GlitcherGreen", L"255"}, {L"DISPLAY", L"GlitcherBlue", L"106"},
        {L"DISPLAY", L"GlitcherAlpha", L"255"}, {L"DISPLAY", L"LatencyRed", L"255"},
        {L"DISPLAY", L"LatencyGreen", L"255"}, {L"DISPLAY", L"LatencyBlue", L"255"},
        {L"DISPLAY", L"LatencyAlpha", L"128"}, {L"GAME", L"BootVolume_Music", L"7"},
        {L"GAME", L"BootVolume_Sound", L"7"}, {L"GAME", L"BootVolume_Voice", L"7"},
        {L"GAME", L"Latency_Definition", L"99999"}, {L"GAME", L"Block_Alts", L"1"},
        {L"GAME", L"Flag_Glitches", L"1"},
        {L"GAME", L"Backup_Saves", L"1"}, {L"GAME", L"Backup_Count", L"5"}
    };
    return defaults;
}

ConfigDocument MakeDefaultPreferences() {
    ConfigDocument document;
    for (const auto& entry : LocalPreferenceDefaults()) document.Set(entry.section, entry.key, entry.value);
    return document;
}
} 
