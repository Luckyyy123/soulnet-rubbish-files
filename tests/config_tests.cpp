#include "rf/config.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
unsigned checks = 0;
void Check(bool condition, const char* label) {
    ++checks;
    if (!condition) throw std::runtime_error(label);
}
void WriteBytes(const std::filesystem::path& path, const std::string& bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    Check(static_cast<bool>(file), "write test fixture");
}
struct TestDirectory {
    std::filesystem::path path;
    TestDirectory() {
        const auto base = std::filesystem::temp_directory_path();
        for (unsigned attempt = 0; attempt < 32; ++attempt) {
            path = base / (L"BS_config_tests_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
                std::to_wstring(GetTickCount64()) + L"_" + std::to_wstring(attempt));
            if (std::filesystem::create_directory(path)) return;
        }
        throw std::runtime_error("cannot allocate test directory");
    }
    ~TestDirectory() { std::error_code ignored; std::filesystem::remove_all(path, ignored); }
};
}

int wmain(int argc, wchar_t** argv) {
    try {
        rf::ConfigDocument document;
        std::wstring error;
        Check(document.Parse(L"; retained\r\nRoot=first\r\n[Mod]\nUnknown = \x6d4b\x8bd5\nKey=1\nKEY = 2\nopaque line\n", &error), "parse valid document");
        Check(error.empty(), "success clears error");
        Check(document.Get(L"mod", L"key") == L"2", "last duplicate and ordinal insensitive lookup");
        Check(document.Get(L"", L"root") == L"first", "root lookup");
        Check(!document.Get(L"MOD", L"missing"), "absent key");
        Check(document.Set(L"mOd", L"Key", L"3"), "update duplicate");
        Check(document.Serialize().find(L"Key=1\r\nKey = 3") != std::wstring::npos, "earlier duplicate preserved");
        Check(document.Serialize().find(L"; retained") != std::wstring::npos, "comment preserved");
        Check(document.Serialize().find(L"opaque line") != std::wstring::npos, "unknown line preserved");
        Check(document.Get(L"mod", L"Unknown") == L"\x6d4b\x8bd5", "unicode value");
        Check(document.Set(L"New Section", L"New Key", L""), "insert empty value in new section");
        Check(document.Get(L"New Section", L"New Key") == L"", "empty differs from absent");
        Check(document.Set(L"", L"Root2", L"ok"), "insert root value");
        rf::ConfigDocument reparsed;
        Check(reparsed.Parse(document.Serialize()), "serialize round trip");
        Check(reparsed.Get(L"", L"Root2") == L"ok", "root remains outside section");
        Check(reparsed.Get(L"mod", L"key") == L"3", "updated duplicate round trip");

        const auto before = document.Serialize();
        Check(!document.Parse(L"[unterminated", &error), "malformed section rejected");
        Check(!error.empty() && document.Serialize() == before, "failed parse preserves document");
        Check(!document.Parse(std::wstring(L"a=\0b", 4)), "embedded NUL rejected");
        Check(!document.Parse(std::wstring(1, static_cast<wchar_t>(0xd800))), "unpaired high surrogate rejected");
        Check(!document.Parse(std::wstring(1, static_cast<wchar_t>(0xdc00))), "unpaired low surrogate rejected");
        Check(!document.Parse(std::wstring(rf::ConfigDocument::max_text_units + 1, L'x')), "total text limit");
        Check(!document.Parse(L"x=" + std::wstring(rf::ConfigDocument::max_line_units, L'x')), "line limit");
        std::wstring many_lines;
        for (std::size_t i = 0; i <= rf::ConfigDocument::max_lines; ++i) many_lines += L"\n";
        Check(!document.Parse(many_lines), "line count limit");
        Check(!document.Set(L"mod", L"evil\nkey", L"1"), "key newline injection rejected");
        Check(!document.Set(L"mod]\n[evil", L"key", L"1"), "section injection rejected");
        Check(!document.Set(L"mod", L"key", L"1\r\nInjected=1"), "value injection rejected");
        Check(!document.Set(L"mod", L";comment", L"1"), "comment-like key rejected");
        Check(document.Serialize() == before, "all invalid operations transactional");

        rf::ConfigValueStatus status{};
        Check(document.GetInteger(L"mod", L"key", 9, 0, 255, &status) == 3 && status == rf::ConfigValueStatus::present, "integer parse");
        Check(document.GetInteger(L"mod", L"missing", 9, 0, 255, &status) == 9 && status == rf::ConfigValueStatus::missing, "missing uses fallback");
        Check(document.Set(L"mod", L"number", L"9223372036854775807"), "set maximum");
        Check(document.GetInteger(L"mod", L"number", 0, INT64_MIN, INT64_MAX, &status) == INT64_MAX && status == rf::ConfigValueStatus::present, "signed maximum");
        Check(document.Set(L"mod", L"number", L"-9223372036854775808"), "set minimum");
        Check(document.GetInteger(L"mod", L"number", 0, INT64_MIN, INT64_MAX, &status) == INT64_MIN && status == rf::ConfigValueStatus::present, "signed minimum");
        const wchar_t* overflow[] = {L"9223372036854775808", L"-9223372036854775809", L"999999999999999999999999999999999"};
        for (const auto value : overflow) {
            Check(document.Set(L"mod", L"number", value), "set overflowing decimal");
            Check(document.GetInteger(L"mod", L"number", 7, INT64_MIN, INT64_MAX, &status) == 7 && status == rf::ConfigValueStatus::out_of_range, "overflow fallback");
        }
        const wchar_t* invalid[] = {L"", L"+", L"-", L"0x10", L"12tail", L"1 ; comment", L"true", L"1.0"};
        for (const auto value : invalid) {
            Check(document.Set(L"mod", L"number", value), "set invalid decimal");
            Check(document.GetInteger(L"mod", L"number", 7, 0, 255, &status) == 7 && status == rf::ConfigValueStatus::invalid, "strict decimal fallback");
        }
        Check(document.Set(L"mod", L"number", L"256"), "set range test");
        Check(document.GetInteger(L"mod", L"number", 7, 0, 255, &status) == 7 && status == rf::ConfigValueStatus::out_of_range, "caller supplied range");
        Check(document.Set(L"mod", L"bool", L"1") && document.GetBoolean(L"mod", L"bool", false), "boolean true");
        Check(document.Set(L"mod", L"bool", L"0") && !document.GetBoolean(L"mod", L"bool", true), "boolean false");
        Check(document.Set(L"mod", L"bool", L"2") && !document.GetBoolean(L"mod", L"bool", false, &status) && status == rf::ConfigValueStatus::out_of_range, "boolean bounded");

        auto defaults = rf::MakeDefaultPreferences();
        Check(rf::LocalPreferenceDefaults().size() == 43, "exact local schema size");
        for (const auto& entry : rf::LocalPreferenceDefaults()) Check(defaults.Get(entry.section, entry.key) == entry.value, "default key/value exact");
        Check(defaults.Get(L"GAME", L"BootVolume_Music") == L"7", "INI volume distinct from DLL fallback");
        Check(defaults.Get(L"DISPLAY", L"LatencyAlpha") == L"128", "INI latency alpha distinct from DLL fallback");
        Check(!defaults.Get(L"GAME", L"Steam_Name_As_IGN"), "undistributed key not invented");

        TestDirectory directory;
        const auto ini = directory.path / L"\x6d4b\x8bd5_preferences.ini";
        Check(document.Save(ini, &error), "atomic Unicode path save");
        rf::ConfigDocument loaded;
        Check(loaded.Load(ini, &error) && loaded.Serialize() == document.Serialize(), "UTF8 disk round trip");
        Check(document.Set(L"mod", L"Unknown", L"\xd83d\xde00"), "surrogate pair value");
        Check(document.Save(ini) && loaded.Load(ini) && loaded.Get(L"mod", L"Unknown") == L"\xd83d\xde00", "atomic replacement and non-BMP UTF8");
        WriteBytes(ini, std::string("\xff\xfe", 2) + std::string("x\0=\0\x2d\x4e\r\0\n\0", 10));
        Check(loaded.Load(ini) && loaded.Get(L"", L"x") == L"\x4e2d", "UTF16LE file load");
        WriteBytes(ini, std::string("\xff\xfe\x41", 3));
        const auto loaded_before = loaded.Serialize();
        Check(!loaded.Load(ini) && loaded.Serialize() == loaded_before, "odd UTF16 rejected transactionally");
        WriteBytes(ini, std::string("x=\xc0\xaf", 4));
        Check(!loaded.Load(ini), "invalid UTF8 rejected");
        WriteBytes(ini, std::string(rf::ConfigDocument::max_file_bytes + 1, 'x'));
        Check(!loaded.Load(ini), "bounded file read");
        Check(!loaded.Load(directory.path / L"missing.ini"), "missing file does not create defaults on disk");
        Check(!loaded.Save(directory.path / L"missing" / L"target.ini"), "save does not create directories");
        unsigned leftovers = 0;
        for (const auto& entry : std::filesystem::directory_iterator(directory.path))
            if (entry.path().filename().wstring().find(L".tmp.") != std::wstring::npos) ++leftovers;
        Check(leftovers == 0, "no temporary leftovers");

        if (argc > 1) {
            rf::ConfigDocument reference;
            Check(reference.Load(argv[1]), "read supplied original INI without mutation");
            for (const auto& entry : rf::LocalPreferenceDefaults())
                if(std::wstring_view(entry.key)!=L"StreamerMode")Check(reference.Get(entry.section, entry.key) == entry.value, "supplied INI defaults match");
        }
        std::cout << "configuration checks passed: " << checks << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "configuration check failed after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
