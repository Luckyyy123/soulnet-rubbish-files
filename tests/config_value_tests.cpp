#include "rf/config.h"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <locale.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
unsigned checks = 0, integer_cases = 0, boolean_cases = 0;
void Check(bool condition, const char* message) {
    ++checks;
    if (!condition) throw std::runtime_error(message);
}
struct Locale {
    _locale_t value = _create_locale(LC_ALL, "C");
    ~Locale() { if (value) _free_locale(value); }
};
void CompareInteger(const std::string& input, std::int32_t fallback, _locale_t locale) {
    char* end = nullptr;
    errno = 0;
    const auto crt = _strtol_l(input.c_str(), &end, 0, locale);
    const auto range = errno == ERANGE;
    const auto consumed = static_cast<std::size_t>(end - input.c_str());
    const auto actual = rf::ParseReferenceInteger(input, fallback);
    const auto status = consumed == 0 ? rf::ConfigValueStatus::invalid :
        (range ? rf::ConfigValueStatus::out_of_range : rf::ConfigValueStatus::present);
    if (actual.value != (consumed ? crt : fallback) || actual.consumed != consumed || actual.status != status) {
        std::cerr << "integer mismatch: input bytes=";
        for (const unsigned char c : input) std::cerr << std::hex << static_cast<unsigned>(c) << ' ';
        std::cerr << std::dec << " expected=" << crt << " consumed=" << consumed << '\n';
    }
    Check(actual.value == (consumed ? crt : fallback), "integer CRT result");
    Check(actual.consumed == consumed, "integer CRT consumed length");
    Check(actual.status == status, "integer CRT conversion/range status");
    ++integer_cases;
}
void Boolean(const std::string& input, bool expected, bool recognized) {
    for (const bool fallback : {false, true}) {
        const auto actual = rf::ParseReferenceBoolean(input, fallback);
        Check(actual.value == (recognized ? expected : fallback), "boolean result or fallback");
        Check(actual.status == (recognized ? rf::ConfigValueStatus::present : rf::ConfigValueStatus::invalid), "boolean recognition status");
        ++boolean_cases;
    }
}
}

int main() {
    try {
        static_assert(sizeof(long) == 4, "Oracle must use Windows 32-bit long");
        Locale locale;
        Check(locale.value != nullptr, "C-locale oracle available");
        const std::vector<std::string> edges = {
            "", " ", "\t\r\n\v\f", "+", "-", " +", " -x", "x12", "0", "-0", "+0", "00",
            "08", "09", "019", "077", "-077tail", "0x", "0X", "+0x", "-0x", "0xg", "0x1g",
            "-0XfFtail", "0b11", "42suffix", "1 ; comment", "1.25", "0x1.0", "  +42tail",
            "2147483647", "2147483648", "-2147483648", "-2147483649", "0x7fffffff", "0x80000000",
            "-0x80000000", "-0x80000001", "017777777777", "020000000000", "-020000000000",
            "-020000000001", "99999999999999999999999tail", "-99999999999999999999999tail",
            std::string("12\0tail", 7), std::string("\0" "12", 3), std::string("12\xff", 3),
            std::string("\xff" "12", 3), std::string(4096, '9')
        };
        for (const auto& text : edges)
            for (const auto fallback : {INT32_MIN, -71, 0, 93, INT32_MAX}) CompareInteger(text, fallback, locale.value);
        
        std::uint32_t rng = 0x51a7e91bu;
        const auto random = [&]() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; };
        const std::string alphabet = "0123456789abcdefABCDEFxXbB+-. \t\v\f!";
        for (unsigned i = 0; i < 12000; ++i) {
            std::string text;
            const auto length = random() % 48;
            for (unsigned j = 0; j < length; ++j) text += alphabet[random() % alphabet.size()];
            CompareInteger(text, static_cast<std::int32_t>(random() & 0x7fffffffu), locale.value);
        }
        for (unsigned i = 0; i < 3000; ++i) {
            const auto value = static_cast<std::int64_t>(random()) - static_cast<std::int64_t>(random());
            const auto text = std::to_string(value);
            CompareInteger(text + "tail", -19, locale.value);
            CompareInteger(" \t" + text, 19, locale.value);
        }
        
        for (const auto token : {"1", "on", "yes", "true", "0", "no", "off", "false"}) {
            const std::string lower(token);
            const bool expected = lower == "1" || lower == "on" || lower == "yes" || lower == "true";
            for (unsigned mask = 0; mask < (1u << lower.size()); ++mask) {
                auto value = lower;
                for (std::size_t j = 0; j < value.size(); ++j)
                    if ((mask & (1u << j)) && value[j] >= 'a' && value[j] <= 'z') value[j] = static_cast<char>(value[j] - 'a' + 'A');
                Boolean(value, expected, true);
            }
        }
        for (const auto token : {"", "2", "-1", "+1", "01", "true!", " true", "true ", "yesplease", "ON\t", "falsehood"})
            Boolean(token, false, false);
        Boolean(std::string("on\0", 3), false, false);
        Boolean(std::string("\xff", 1), false, false);
        rf::ConfigDocument document;
        Check(document.Parse(L"[MOD]\nInteger=0x10suffix\nBool=YeS\nBad=none\nEmpty=\nSaturated=2147483648\nUnicode=12\x4e2d\n"), "document fixture");
        const auto integer = document.GetReferenceInteger(L"mod", L"integer", -1);
        Check(integer.value == 16 && integer.consumed == 4 && integer.status == rf::ConfigValueStatus::present, "document compatible integer");
        Check(document.GetReferenceBoolean(L"MOD", L"bool", false).value, "document compatible boolean");
        Check(document.GetInteger(L"MOD", L"Integer", -1, -100, 100) == -1, "strict integer API unchanged");
        Check(!document.GetBoolean(L"MOD", L"Bool", false), "strict boolean API unchanged");
        Check(document.GetReferenceInteger(L"MOD", L"Missing", -7).status == rf::ConfigValueStatus::missing, "missing integer status");
        Check(document.GetReferenceInteger(L"MOD", L"Empty", -7).status == rf::ConfigValueStatus::invalid, "empty integer status");
        Check(document.GetReferenceInteger(L"MOD", L"Bad", -7).value == -7, "invalid integer fallback");
        const auto saturated = document.GetReferenceInteger(L"MOD", L"Saturated", -7);
        Check(saturated.value == INT32_MAX && saturated.status == rf::ConfigValueStatus::out_of_range, "saturation is not fallback");
        Check(document.GetReferenceInteger(L"MOD", L"Unicode", -7).value == 12, "Unicode suffix preserves numeric prefix");
        Check(document.GetReferenceBoolean(L"MOD", L"Missing", true).status == rf::ConfigValueStatus::missing, "missing boolean status");
        Check(document.GetReferenceBoolean(L"MOD", L"Empty", true).value, "empty boolean fallback");
        std::cout << "{\"result\":\"PASS\",\"checks\":" << checks << ",\"integer_crt_cases\":" << integer_cases
            << ",\"boolean_cases\":" << boolean_cases << ",\"original_dll_executed\":false,\"live_game\":false}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL after " << checks << ": " << error.what() << '\n';
        return 1;
    }
}
