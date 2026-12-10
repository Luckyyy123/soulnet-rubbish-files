#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rf {

enum class ConfigValueStatus { present, missing, invalid, out_of_range };


struct ReferenceIntegerResult {
    std::int32_t value;
    std::size_t consumed;
    ConfigValueStatus status;
};
struct ReferenceBooleanResult { bool value; ConfigValueStatus status; };


ReferenceIntegerResult ParseReferenceInteger(std::string_view value, std::int32_t fallback) noexcept;

ReferenceBooleanResult ParseReferenceBoolean(std::string_view value, bool fallback) noexcept;
struct PreferenceDefault {
    const wchar_t* section;
    const wchar_t* key;
    const wchar_t* value;
};

class ConfigDocument {
public:
    static constexpr std::size_t max_file_bytes = 1024 * 1024;
    static constexpr std::size_t max_text_units = 512 * 1024;
    static constexpr std::size_t max_line_units = 4096;
    static constexpr std::size_t max_lines = 16384;

    
    
    bool Parse(std::wstring_view text, std::wstring* error = nullptr);
    bool Load(const std::filesystem::path& path, std::wstring* error = nullptr);
    
    
    bool Save(const std::filesystem::path& path, std::wstring* error = nullptr) const;
    std::wstring Serialize() const;
    std::optional<std::wstring> Get(std::wstring_view section, std::wstring_view key) const;
    std::int64_t GetInteger(std::wstring_view section, std::wstring_view key,
        std::int64_t fallback, std::int64_t minimum, std::int64_t maximum,
        ConfigValueStatus* status = nullptr) const;
    bool GetBoolean(std::wstring_view section, std::wstring_view key, bool fallback,
        ConfigValueStatus* status = nullptr) const;
    
    
    ReferenceIntegerResult GetReferenceInteger(std::wstring_view section,
        std::wstring_view key, std::int32_t fallback) const;
    ReferenceBooleanResult GetReferenceBoolean(std::wstring_view section,
        std::wstring_view key, bool fallback) const;
    
    
    bool Set(std::wstring_view section, std::wstring_view key, std::wstring_view value,
        std::wstring* error = nullptr);
private:
    struct Line { std::wstring raw, section, key, value; bool entry = false; };
    std::vector<Line> lines_;
};



const std::vector<PreferenceDefault>& LocalPreferenceDefaults();
ConfigDocument MakeDefaultPreferences();
} 
