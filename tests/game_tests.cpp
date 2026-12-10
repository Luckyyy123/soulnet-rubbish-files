#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game.h"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

#if defined(BS_GAME_TESTING) || defined(BS_GAME_CONTROL_TESTING) || defined(BS_GAME_CALLBACK_TESTING) || defined(BS_LOCAL_PATCH_TESTING)
#error This executable tests the production DLL ABI and must not compile test seams.
#endif
static_assert(sizeof(void*) == 8 && sizeof(BsGameReport) == 88, "Expected the public Windows x64 ABI");
static_assert(offsetof(BsGameReport, game_base) == 32 && offsetof(BsGameReport, ingress_dropped) == 80,
    "Public report offsets must remain stable");
namespace {
unsigned checks = 0;
[[noreturn]] void Fail(const char* label) {
    std::fprintf(stderr, "FAIL production_dll_abi: %s (win32=%lu)\n", label, GetLastError());
    ExitProcess(1);
}
#define CHECK(expression) do { ++checks; if (!(expression)) Fail(#expression); } while (0)
const wchar_t* Filename(const wchar_t* path) {
    const wchar_t* result = path;
    for (const wchar_t* at = path; *at; ++at) if (*at == L'\\' || *at == L'/') result = at + 1;
    return result;
}
template<typename Function> Function Export(HMODULE dll, const char* name) {
    FARPROC symbol = GetProcAddress(dll, name);
    CHECK(symbol != nullptr);
    Function result{};
    static_assert(sizeof(result) == sizeof(symbol), "Expected native function pointer ABI");
    std::memcpy(&result, &symbol, sizeof(result));
    return result;
}
void CheckNoTestExports(HMODULE dll) {
    const char* names[]{
        "BsGameTestUseImage", "BsGameTestConsume", "BsGameTestOriginal",
        "SetGameControlTestBackend", "GetGameControlTestSnapshot", "TryAcquireGameControlTestLock",
        "ReleaseGameControlTestLock", "GameControlTestLockAttempts", "GameCallbackTestRuntime",
        "BindGameCallbackTestOriginal", "CallGameCallbackTestLifecycle", "CallGameCallbackTestIngress",
        "CallGameCallbackTestRaw", "SetLocalPatchTestFaults", "SetLocalPatchTestResumeFault",
        "TryAcquireLocalPatchTestLock", "ReleaseLocalPatchTestLock"
    };
    for (const auto* name : names) CHECK(GetProcAddress(dll, name) == nullptr);
    
    
    const auto* base = reinterpret_cast<const u8*>(dll);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    CHECK(dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0 && dos->e_lfanew < 4096);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    CHECK(nt->Signature == IMAGE_NT_SIGNATURE && nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC);
    const DWORD size = nt->OptionalHeader.SizeOfImage;
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    CHECK(directory.VirtualAddress < size && directory.Size >= sizeof(IMAGE_EXPORT_DIRECTORY) &&
        directory.Size <= size - directory.VirtualAddress);
    const auto* exports = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + directory.VirtualAddress);
    CHECK(exports->NumberOfNames > 0 && exports->NumberOfNames < 4096);
    CHECK(exports->AddressOfNames < size && exports->NumberOfNames <= (size - exports->AddressOfNames) / sizeof(DWORD));
    const auto* rvas = reinterpret_cast<const DWORD*>(base + exports->AddressOfNames);
    for (DWORD index = 0; index < exports->NumberOfNames; ++index) {
        CHECK(rvas[index] < size);
        const auto* name = reinterpret_cast<const char*>(base + rvas[index]);
        CHECK(std::memchr(name, 0, size - rvas[index]) != nullptr);
        CHECK(std::strstr(name, "BsGameTest") == nullptr && std::strstr(name, "GameControlTest") == nullptr &&
            std::strstr(name, "GameCallbackTest") == nullptr && std::strstr(name, "LocalPatchTest") == nullptr);
    }
}
void CheckRejectedReport(decltype(&BsGameProbe) probe) {
    struct Guarded { u64 before; BsGameReport report; u64 after; } guarded;
    std::memset(&guarded, 0xA5, sizeof(guarded));
    guarded.report.size = sizeof(guarded.report);
    CHECK(probe(&guarded.report) == 0);
    CHECK(guarded.before == 0xA5A5A5A5A5A5A5A5ull && guarded.after == 0xA5A5A5A5A5A5A5A5ull);
    BsGameReport expected{};
    expected.size = sizeof(expected); expected.version = 1;
    expected.state = BS_GAME_CONFLICT; expected.system_error = ERROR_MOD_NOT_FOUND;
    CHECK(std::memcmp(&guarded.report, &expected, sizeof(expected)) == 0);
}
}
int wmain(int argc, wchar_t** argv) {
    const bool disabled = argc == 3 && std::wcscmp(argv[1], L"--expect-disabled") == 0;
    if ((!disabled && argc != 2) || (argc == 3 && !disabled)) {
        std::fputs("usage: game_tests [--expect-disabled] ABSOLUTE_rf.dll\n", stderr);
        return 2;
    }
    wchar_t host[32768]{};
    const DWORD host_length = GetModuleFileNameW(nullptr, host, static_cast<DWORD>(std::size(host)));
    CHECK(host_length > 0 && host_length < std::size(host));
    CHECK(_wcsicmp(Filename(host), L"DarkSoulsIII.exe") != 0);
    const wchar_t* input = argv[disabled ? 2 : 1];
    CHECK(std::wcslen(input) >= 3 && input[1] == L':' && (input[2] == L'\\' || input[2] == L'/'));
    CHECK(_wcsicmp(Filename(input), L"rf.dll") == 0);
    wchar_t absolute[32768]{};
    const DWORD path_length = GetFullPathNameW(input, static_cast<DWORD>(std::size(absolute)), absolute, nullptr);
    CHECK(path_length > 0 && path_length < std::size(absolute));
    std::wstring folded = absolute;
    for (auto& value : folded) {
        if (value == L'/') value = L'\\';
        if (value >= L'A' && value <= L'Z') value += L'a' - L'A';
    }
    CHECK(folded.find(L"\\dark souls iii\\game\\") == std::wstring::npos);
    const DWORD attributes = GetFileAttributesW(absolute);
    CHECK(attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY));
    HMODULE dll = LoadLibraryExW(absolute, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(dll != nullptr);
    wchar_t loaded[32768]{};
    const DWORD loaded_length = GetModuleFileNameW(dll, loaded, static_cast<DWORD>(std::size(loaded)));
    CHECK(loaded_length > 0 && loaded_length < std::size(loaded));
    CHECK(_wcsicmp(loaded, absolute) == 0);
    const auto version = Export<decltype(&BsApiVersion)>(dll, "BsApiVersion");
    const auto build_info = Export<decltype(&BsBuildInfo)>(dll, "BsBuildInfo");
    const auto create = Export<decltype(&BsCreate)>(dll, "BsCreate");
    const auto destroy = Export<decltype(&BsDestroy)>(dll, "BsDestroy");
    const auto get_stats = Export<decltype(&BsGetStats)>(dll, "BsGetStats");
    CHECK(version() == 1);
    const char* description = build_info();
    CHECK(description != nullptr);
    CHECK(std::strstr(description, disabled ? "game_adapter=disabled;" : "game_adapter=experimental-fixed-build;") != nullptr);
    CHECK(std::strstr(description, "live_validated=false;") != nullptr && std::strstr(description, "full_equivalence=false") != nullptr);
    BsContext* context = create();
    CHECK(context != nullptr);
    BsStats stats{};
    CHECK(get_stats(context, &stats) == 1);
    const BsStats empty{};
    CHECK(std::memcmp(&stats, &empty, sizeof(stats)) == 0);
    destroy(context); 
    CheckNoTestExports(dll);
    if (disabled) {
        for (const auto* name : {"BsGameProbe", "BsGameInstall", "BsGameStop", "BsGameExtensions"})
            CHECK(GetProcAddress(dll, name) == nullptr);
    } else {
        const auto probe = Export<decltype(&BsGameProbe)>(dll, "BsGameProbe");
        const auto install = Export<decltype(&BsGameInstall)>(dll, "BsGameInstall");
        const auto stop = Export<decltype(&BsGameStop)>(dll, "BsGameStop");
        const auto extensions = Export<decltype(&BsGameExtensions)>(dll, "BsGameExtensions");
        CHECK(probe(nullptr) == 0);
        for (const u32 invalid : {0u, static_cast<u32>(sizeof(BsGameReport) - 1), static_cast<u32>(sizeof(BsGameReport) + 1)}) {
            BsGameReport report; std::memset(&report, 0xA5, sizeof(report)); report.size = invalid;
            const BsGameReport unchanged = report;
            CHECK(probe(&report) == 0);
            CHECK(std::memcmp(&report, &unchanged, sizeof(report)) == 0);
        }
        CheckRejectedReport(probe);
        CHECK(extensions() == nullptr);
        CHECK(install() == 0);
        CheckRejectedReport(probe);
        CHECK(extensions() == nullptr);
        CHECK(stop() == 1 && stop() == 1);
        CheckRejectedReport(probe); 
        CHECK(extensions() == nullptr);
    }
    std::printf("{\"suite\":\"production_dll_abi\",\"checks\":%u,\"result\":\"PASS\","
        "\"adapter_mode\":\"%s\",\"production_dll_loaded\":true,\"test_seams_absent\":true,"
        "\"non_game_host_verified\":true,\"game_accessed\":false,\"synthetic_image_selected\":false,"
        "\"game_code_compiled_into_host\":false,\"hook_installation_executed\":false,\"live_validated\":false}\n",
        checks, disabled ? "disabled" : "experimental");
    
    
    return 0;
}
