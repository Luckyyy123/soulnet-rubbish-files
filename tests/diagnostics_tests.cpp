#include "rf/diagnostics.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <thread>
#include <vector>

static unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL diagnostics %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
static std::string Read(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
int main(int argc, char** argv) {
    using namespace rf;
    namespace fs = std::filesystem;
    const auto directory = argc > 1 ? fs::path(argv[1]) : fs::current_path() / "work" / "diagnostics_test_data";
    CHECK(directory.is_absolute());
    fs::create_directories(directory);
    const auto log_file = directory / "records.log";
    const auto cap_file = directory / "limited.log";
    const auto concurrent_file = directory / "concurrent.log";
    
    { std::ofstream reset(log_file, std::ios::trunc); }
    { std::ofstream reset(cap_file, std::ios::trunc); }
    { std::ofstream reset(concurrent_file, std::ios::trunc); }
    LocalLog log({2, 32, 1024});
    CHECK(log.Flush() == LogResult::NotOpen);
    CHECK(log.Open("relative.log") == LogResult::InvalidArgument);
    CHECK(log.Open(directory) == LogResult::InvalidArgument);
    CHECK(log.Open("\\\\server\\share\\records.log") == LogResult::InvalidArgument);
    CHECK(log.Enqueue(0, LogLevel::Info, "queued") == LogResult::Ok);
    CHECK(log.Open(directory / "missing_parent" / "records.log") == LogResult::OpenFailed);
    CHECK(log.Stats().pending == 1);
    CHECK(log.Open(log_file) == LogResult::Ok);
    CHECK(log.Enqueue(1, LogLevel::Warning, "line\n\r\t\\") == LogResult::Ok);
    CHECK(log.Enqueue(2, LogLevel::Error, "overflow") == LogResult::QueueFull);
    CHECK(log.Enqueue(2, LogLevel::Info, std::string(33, 'x')) == LogResult::InvalidArgument);
    CHECK(log.Enqueue(2, static_cast<LogLevel>(999), "invalid") == LogResult::InvalidArgument);
    CHECK(log.Flush() == LogResult::Ok);
    CHECK(Read(log_file) == "[0] [Info] queued\n[1] [Warning] line\\x0A\\x0D\\x09\\\\\n");
    CHECK(log.Stats().written == 2 && log.Stats().pending == 0 && log.Stats().rejected == 3);
    CHECK(log.Open(directory / "missing_parent" / "other.log") == LogResult::OpenFailed);
    CHECK(log.Enqueue(3, LogLevel::Error, std::string_view("x\0y", 3)) == LogResult::Ok);
    CHECK(log.Flush() == LogResult::Ok); 
    CHECK(Read(log_file).find("x\\x00y") != std::string::npos);
    log.Close();
    CHECK(log.Enqueue(4, LogLevel::Info, "preserved") == LogResult::Ok);
    CHECK(log.Flush() == LogResult::NotOpen);
    CHECK(log.Stats().pending == 1);
    CHECK(log.Open(log_file) == LogResult::Ok);
    CHECK(log.Flush() == LogResult::Ok);
    CHECK(Read(log_file).find("preserved") != std::string::npos);

    LocalLog limited({4, 16, 25});
    CHECK(limited.Open(cap_file) == LogResult::Ok);
    CHECK(limited.Enqueue(1, LogLevel::Info, "a") == LogResult::Ok);
    CHECK(limited.Enqueue(2, LogLevel::Info, "b") == LogResult::Ok);
    CHECK(limited.Flush() == LogResult::FileLimit);
    CHECK(limited.Stats().written == 1 && limited.Stats().pending == 1);
    CHECK(fs::file_size(cap_file) == 13);
    CHECK(limited.Flush() == LogResult::FileLimit && fs::file_size(cap_file) == 13);
    CHECK(limited.Open(log_file) == LogResult::Ok);
    CHECK(limited.Flush() == LogResult::FileLimit); 
    bool invalid_bounds = false;
    try { LocalLog invalid({0, 16, 100}); } catch (const std::invalid_argument&) { invalid_bounds = true; }
    CHECK(invalid_bounds);

    LocalLog concurrent({512, 32, 65536});
    CHECK(concurrent.Open(concurrent_file) == LogResult::Ok);
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < 4; ++i) workers.emplace_back([&concurrent, i] {
        for (unsigned j = 0; j < 100; ++j)
            if (concurrent.Enqueue(i * 100 + j, LogLevel::Info, "parallel") != LogResult::Ok) std::abort();
    });
    for (auto& worker : workers) worker.join();
    CHECK(concurrent.Stats().accepted == 400 && concurrent.Stats().pending == 400);
    CHECK(concurrent.Flush() == LogResult::Ok);
    const auto content = Read(concurrent_file);
    CHECK(std::count(content.begin(), content.end(), '\n') == 400);
    CHECK(concurrent.Stats().written == 400);

    LocalHotkeys hotkeys;
    CHECK(hotkeys.Configure({}));
    CHECK(hotkeys.State().flags == 0x0f);
    CHECK(hotkeys.OnKey(112, false));
    CHECK(hotkeys.State().flags == 0x0e);
    CHECK(!hotkeys.OnKey(112, false) && hotkeys.State().flags == 0x0e);
    CHECK(!hotkeys.OnKey(112, true));
    CHECK(hotkeys.OnKey(112, false) && hotkeys.State().flags == 0x0f);
    CHECK(hotkeys.OnKey(114, false) && hotkeys.State().flags == 0x1f);
    CHECK(hotkeys.OnKey(115, false) && hotkeys.State().flags == 0x3f);
    CHECK(!hotkeys.OnKey(116, false)); 
    CHECK(!hotkeys.OnKey(256, false) && !hotkeys.OnKey(0, false));
    CHECK(hotkeys.OnKey(0x35, false) && hotkeys.State().selected_tab == 4);
    CHECK(!hotkeys.OnKey(0x32, false) && hotkeys.State().selected_tab == 4); 
    CHECK(!hotkeys.OnKey(0x35, true));
    CHECK(hotkeys.OnKey(0x32, false) && hotkeys.State().selected_tab == 1);
    CHECK(hotkeys.OnKey(113, false));
    CHECK(!hotkeys.OnKey(0x32, true));
    CHECK(!hotkeys.OnKey(0x33, false) && hotkeys.State().selected_tab == 1);

    HotkeyBindings custom; custom.keys = {{65, 66, 0, 68}};
    CHECK(hotkeys.Configure(custom, {0x8000000f, 2}));
    CHECK(hotkeys.OnKey(65, false) && hotkeys.State().flags == 0x8000000e);
    CHECK(!hotkeys.OnKey(114, false));
    custom.keys[0] = 66;
    CHECK(!hotkeys.Configure(custom)); 
    CHECK(hotkeys.State().flags == 0x8000000e);
    custom.keys[0] = 0x31; CHECK(!hotkeys.Configure(custom));
    custom.keys[0] = 256; CHECK(!hotkeys.Configure(custom));
    CHECK(!hotkeys.Configure({}, {0x0f, 5}));

    CHECK(hotkeys.Configure({}));
    KeySnapshot down{};
    down[112] = true;
    hotkeys.Poll(down); CHECK(hotkeys.State().flags == 0x0f); 
    hotkeys.Poll(down); CHECK(hotkeys.State().flags == 0x0f);
    down[112] = false; hotkeys.Poll(down);
    down[112] = true; hotkeys.Poll(down); CHECK(hotkeys.State().flags == 0x0e);
    hotkeys.Poll(down); CHECK(hotkeys.State().flags == 0x0e);
    hotkeys.Poll(down, false);
    hotkeys.Poll(down, true); CHECK(hotkeys.State().flags == 0x0e);
    down[112] = false; hotkeys.Poll(down);
    down[112] = true; down[113] = true; hotkeys.Poll(down);
    CHECK(hotkeys.State().flags == 0x0d);
    std::printf("{\"suite\":\"diagnostics\",\"checks\":%u,\"result\":\"PASS\",\"live_game\":false}\n", checks);
    return 0;
}
