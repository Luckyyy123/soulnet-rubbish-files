#include "rf/config.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <limits>

namespace rf {
namespace {
bool Space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}
unsigned Digit(char c) noexcept {
    if (c >= '0' && c <= '9') return static_cast<unsigned>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c - 'a') + 10u;
    if (c >= 'A' && c <= 'F') return static_cast<unsigned>(c - 'A') + 10u;
    return 16u;
}
bool Token(std::string_view value, std::string_view expected) noexcept {
    if (value.size() != expected.size()) return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        auto c = value[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != expected[i]) return false;
    }
    return true;
}
std::string Utf8(const std::wstring& value) {
    if (value.empty()) return {};
    
    const auto length = static_cast<int>(value.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        value.data(), length, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return {};
    std::string encoded(static_cast<std::size_t>(bytes), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), length,
        encoded.data(), bytes, nullptr, nullptr)) return {};
    return encoded;
}
}


ReferenceIntegerResult ParseReferenceInteger(std::string_view value, std::int32_t fallback) noexcept {
    std::size_t cursor = 0;
    while (cursor < value.size() && Space(value[cursor])) ++cursor;
    bool negative = false;
    if (cursor < value.size() && (value[cursor] == '+' || value[cursor] == '-'))
        negative = value[cursor++] == '-';
    unsigned base = 10;
    if (cursor < value.size() && value[cursor] == '0') {
        base = 8;
        
        
        if (value.size() - cursor >= 2 && (value[cursor + 1] == 'x' || value[cursor + 1] == 'X'))
            { base = 16; cursor += 2; }
    }
    const auto start = cursor;
    const auto maximum = static_cast<std::uint32_t>((std::numeric_limits<std::int32_t>::max)());
    const std::uint32_t limit = maximum + (negative ? 1u : 0u);
    std::uint32_t number = 0;
    bool overflow = false;
    while (cursor < value.size()) {
        const auto digit = Digit(value[cursor]);
        if (digit >= base) break;
        if (!overflow) {
            if (number > (limit - digit) / base) overflow = true;
            else number = number * base + digit;
        }
        ++cursor; 
    }
    if (cursor == start) return {fallback, 0, ConfigValueStatus::invalid};
    if (overflow) return {negative ? (std::numeric_limits<std::int32_t>::min)() :
        (std::numeric_limits<std::int32_t>::max)(), cursor, ConfigValueStatus::out_of_range};
    const auto result = negative ? (number == maximum + 1u ?
        (std::numeric_limits<std::int32_t>::min)() : -static_cast<std::int32_t>(number)) :
        static_cast<std::int32_t>(number);
    return {result, cursor, ConfigValueStatus::present};
}

ReferenceBooleanResult ParseReferenceBoolean(std::string_view value, bool fallback) noexcept {
    for (const auto token : {"1", "on", "yes", "true"})
        if (Token(value, token)) return {true, ConfigValueStatus::present};
    for (const auto token : {"0", "no", "off", "false"})
        if (Token(value, token)) return {false, ConfigValueStatus::present};
    return {fallback, ConfigValueStatus::invalid};
}

ReferenceIntegerResult ConfigDocument::GetReferenceInteger(std::wstring_view section,
    std::wstring_view key, std::int32_t fallback) const {
    const auto value = Get(section, key);
    return value ? ParseReferenceInteger(Utf8(*value), fallback) :
        ReferenceIntegerResult{fallback, 0, ConfigValueStatus::missing};
}

ReferenceBooleanResult ConfigDocument::GetReferenceBoolean(std::wstring_view section,
    std::wstring_view key, bool fallback) const {
    const auto value = Get(section, key);
    return value ? ParseReferenceBoolean(Utf8(*value), fallback) :
        ReferenceBooleanResult{fallback, ConfigValueStatus::missing};
}
} 
