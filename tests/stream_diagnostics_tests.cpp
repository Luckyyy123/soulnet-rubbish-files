#include "rf/stream_diagnostics.hpp"
#include "rf/receive_events.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

namespace rf {

struct StreamDiagnosticsTestAccess {
    static bool Hold(StreamDiagnostics& value) noexcept {
        return TryAcquireSRWLockExclusive(&value.lock_) != FALSE;
    }
    static void Release(StreamDiagnostics& value) noexcept {
        ReleaseSRWLockExclusive(&value.lock_);
    }
    static void LastId(StreamDiagnostics& value) noexcept {
        value.next_id_ = StreamDiagnostics::MaximumId;
    }
    static void Saturate(StreamDiagnostics& value) noexcept {
        const u64 maximum = (std::numeric_limits<u64>::max)();
        value.stats_.entries = maximum;
        value.stats_.returned = maximum;
        value.stats_.unwound = maximum;
        value.stats_.return_zero = maximum;
        value.stats_.return_nonzero = maximum;
        value.stats_.origin_available = maximum;
        value.stats_.origin_unavailable = maximum;
        value.stats_.total_input_bytes = maximum - 1;
        for (u64& reason : value.stats_.reasons) reason = maximum;
        value.missed_entries_.store(maximum, std::memory_order_relaxed);
        value.lost_busy_.store(maximum, std::memory_order_relaxed);
        value.unknown_exits_.store(maximum, std::memory_order_relaxed);
        value.published_ = maximum - 1;
        value.consumed_ = maximum;
        value.lost_full_ = maximum;
    }
};
}

namespace {
unsigned checks = 0;
void Check(bool condition, const char* expression, int line) {
    ++checks;
    if (!condition) {
        std::printf("FAIL line %d: %s\n", line, expression);
        ExitProcess(1);
    }
}
#define CHECK(expression) Check((expression), #expression, __LINE__)
constexpr u64 Maximum = (std::numeric_limits<u64>::max)();
constexpr DWORD Marker = 0x6d539a12;
BsStreamEvent Entry(u32 bytes = 0, bool origin = false) {
    BsStreamEvent event{};
    event.timestamp_ms = 11;
    event.observation_epoch = origin ? 19u : 0u;
    event.phase = BS_STREAM_ENTER;
    event.origin_reason = origin ? BS_STREAM_ORIGIN_AVAILABLE : BS_STREAM_NO_BATCH;
    event.input_bytes = bytes;
    event.transport_kind = 2;
    event.thread_id = 37;
    event.flags = origin ? BS_STREAM_ORIGIN_CAPTURED : 0u;
    return event;
}
BsGameStreamReport Snapshot(rf::StreamDiagnostics& diagnostics) {
    BsGameStreamReport report{};
    report.size = sizeof(report);
    report.version = 1;
    CHECK(diagnostics.Snapshot(report));
    return report;
}
BsStreamReadReport Read(rf::StreamDiagnostics& diagnostics,
    BsStreamEvent* events = nullptr, u32 capacity = 0) {
    BsStreamReadReport report{};
    report.size = sizeof(report);
    report.version = 1;
    CHECK(diagnostics.Read(events, capacity, report));
    return report;
}
void Basic() {
    rf::StreamDiagnostics diagnostics;
    auto report = Snapshot(diagnostics);
    CHECK(report.size == 216 && report.version == 1 && report.status == BS_RECEIVE_READ_OK);
    CHECK(report.capabilities == (BS_STREAM_CALL_STAGES | BS_STREAM_INPUT_LENGTH));
    CHECK(report.entries == 0 && report.active_calls == 0 && report.unknown_exits == 0);
    auto read = Read(diagnostics);
    CHECK(read.capacity == 256 && read.next_sequence == 1 && read.pending == 0);
    BsStreamEvent input = Entry(0);
    input.sequence = 777;
    input.call_id = 888;
    SetLastError(Marker);
    const u64 zero = diagnostics.Begin(input);
    CHECK(GetLastError() == Marker);
    CHECK(zero == 1);
    report = Snapshot(diagnostics);
    CHECK(report.active_calls == 1 && report.active_input_bytes == 0);
    SetLastError(Marker);
    diagnostics.End(zero, BS_STREAM_RETURNED, false, 0, 23);
    CHECK(GetLastError() == Marker);
    SetLastError(Marker);
    report = Snapshot(diagnostics);
    CHECK(GetLastError() == Marker);
    CHECK(report.entries == 1 && report.returned == 1 && report.return_zero == 1);
    CHECK(report.active_calls == 0 && report.active_input_bytes == 0);
    CHECK(report.origin_unavailable == 1 && report.reasons[BS_STREAM_NO_BATCH] == 1);
    std::array<BsStreamEvent, 8> events{};
    SetLastError(Marker);
    read = Read(diagnostics, events.data(), static_cast<u32>(events.size()));
    CHECK(GetLastError() == Marker);
    CHECK(read.count == 2 && read.published == 2 && read.consumed == 2 && read.pending == 0);
    CHECK(events[0].sequence == 1 && events[0].call_id == zero && events[0].timestamp_ms == 11);
    CHECK(events[0].phase == BS_STREAM_ENTER && events[0].flags == 0 && events[0].native_boolean == 0);
    CHECK(events[1].sequence == 2 && events[1].phase == BS_STREAM_RETURNED);
    CHECK(events[1].timestamp_ms == 23 && events[1].flags == BS_STREAM_RETURN_KNOWN);
    CHECK(events[1].native_boolean == 0 && events[1].reserved == 0);

    input = Entry((std::numeric_limits<u32>::max)(), true);
    input.flags |= BS_STREAM_LENGTH_HIGH_BITS;
    const u64 known = diagnostics.Begin(input);
    diagnostics.End(known, BS_STREAM_RETURNED, true, BS_STREAM_ORIGIN_CURRENT_AT_EXIT, 29);
    const u64 unwound = diagnostics.Begin(Entry(3, true));
    diagnostics.End(unwound, BS_STREAM_UNWOUND, true, 0, 31);
    report = Snapshot(diagnostics);
    CHECK(report.returned == 2 && report.return_nonzero == 1 && report.unwound == 1);
    CHECK(report.origin_available == 2 && report.reasons[BS_STREAM_ORIGIN_AVAILABLE] == 2);
    CHECK(report.total_input_bytes == u64{(std::numeric_limits<u32>::max)()} + 3);
    CHECK(report.max_input_bytes == (std::numeric_limits<u32>::max)());
    read = Read(diagnostics, events.data(), static_cast<u32>(events.size()));
    CHECK(read.count == 4);
    CHECK(events[1].native_boolean == 1 && events[1].flags == 15);
    CHECK(events[3].phase == BS_STREAM_UNWOUND && events[3].native_boolean == 0);
    CHECK(events[3].flags == BS_STREAM_ORIGIN_CAPTURED);
    CHECK(&rf::SharedStreamDiagnostics() == &rf::SharedStreamDiagnostics());
}
void InvalidAndBusy() {
    rf::StreamDiagnostics diagnostics;
    const auto initial = Snapshot(diagnostics);
    for (unsigned mode = 0; mode != 8; ++mode) {
        auto event = Entry();
        switch (mode) {
        case 0: event.phase = BS_STREAM_RETURNED; break;
        case 1: event.origin_reason = BS_STREAM_REASON_COUNT; break;
        case 2: event.flags = BS_STREAM_RETURN_KNOWN; break;
        case 3: event.reserved = 1; break;
        case 4: event.native_boolean = 1; break;
        case 5: event.flags = BS_STREAM_ORIGIN_CAPTURED; break;
        case 6: event.origin_reason = BS_STREAM_ORIGIN_AVAILABLE; break;
        default: event.flags = 0x80000000; break;
        }
        SetLastError(Marker);
        CHECK(diagnostics.Begin(event) == 0);
        CHECK(GetLastError() == Marker);
    }
    const auto after_invalid = Snapshot(diagnostics);
    CHECK(std::memcmp(&initial, &after_invalid, sizeof(initial)) == 0);
    auto game = initial;
    game.version = 2;
    const auto invalid_game = game;
    SetLastError(Marker);
    CHECK(!diagnostics.Snapshot(game));
    CHECK(GetLastError() == Marker);
    CHECK(std::memcmp(&game, &invalid_game, sizeof(game)) == 0);
    BsStreamReadReport read{};
    read.size = sizeof(read);
    read.version = 1;
    read.count = 99;
    const auto invalid_read = read;
    std::array<BsStreamEvent, 2> events{};
    events[0].sequence = 123;
    SetLastError(Marker);
    CHECK(!diagnostics.Read(nullptr, 1, read));
    CHECK(GetLastError() == Marker);
    CHECK(!diagnostics.Read(events.data(), 257, read));
    CHECK(!diagnostics.Read(reinterpret_cast<BsStreamEvent*>(&read), 1, read));
    CHECK(std::memcmp(&read, &invalid_read, sizeof(read)) == 0);
    CHECK(events[0].sequence == 123);
    read.version = 0;
    const auto wrong_version = read;
    CHECK(!diagnostics.Read(events.data(), 1, read));
    CHECK(std::memcmp(&read, &wrong_version, sizeof(read)) == 0);

    const u64 id = diagnostics.Begin(Entry(17));
    diagnostics.End(0, BS_STREAM_RETURNED, false, 0, 0);
    diagnostics.End(id, BS_STREAM_ENTER, false, 0, 0);
    diagnostics.End(id, BS_STREAM_RETURNED, false, BS_STREAM_RETURN_KNOWN, 0);
    diagnostics.End(id, BS_STREAM_RETURNED, false, BS_STREAM_ORIGIN_CURRENT_AT_EXIT, 0);
    game = Snapshot(diagnostics);
    CHECK(game.active_calls == 1 && game.unknown_exits == 0);
    CHECK(rf::StreamDiagnosticsTestAccess::Hold(diagnostics));
    SetLastError(Marker);
    CHECK(diagnostics.Begin(Entry()) == 0);
    CHECK(GetLastError() == Marker);
    auto busy_game = initial;
    auto busy_read = invalid_read;
    SetLastError(Marker);
    CHECK(!diagnostics.Snapshot(busy_game));
    CHECK(GetLastError() == Marker);
    CHECK(!diagnostics.Read(events.data(), 1, busy_read));
    CHECK(GetLastError() == Marker);
    CHECK(std::memcmp(&busy_game, &initial, sizeof(initial)) == 0);
    CHECK(std::memcmp(&busy_read, &invalid_read, sizeof(invalid_read)) == 0);
    CHECK(events[0].sequence == 123);
    SetLastError(Marker);
    diagnostics.End(id, BS_STREAM_RETURNED, true, 0, 42);
    CHECK(GetLastError() == Marker);
    rf::StreamDiagnosticsTestAccess::Release(diagnostics);
    game = Snapshot(diagnostics);
    CHECK(game.active_calls == 0 && game.returned == 1 && game.missed_entries == 1);
    read = Read(diagnostics);
    CHECK(read.lost_busy == 1);
    diagnostics.End(id, BS_STREAM_RETURNED, false, 0, 0);
    diagnostics.End(999, BS_STREAM_UNWOUND, false, 0, 0);
    diagnostics.End(Maximum, BS_STREAM_RETURNED, false, 0, 0);
    CHECK(Snapshot(diagnostics).unknown_exits == 2);
}
void CapacityAndIdentity() {
    rf::StreamDiagnostics diagnostics;
    std::array<u64, 64> ids{};
    for (u64& id : ids) {
        id = diagnostics.Begin(Entry((std::numeric_limits<u32>::max)()));
        CHECK(id != 0);
    }
    CHECK(diagnostics.Begin(Entry()) == 0);
    auto game = Snapshot(diagnostics);
    CHECK(game.entries == 64 && game.active_calls == 64 && game.missed_entries == 1);
    CHECK(game.active_input_bytes == u64{64} * (std::numeric_limits<u32>::max)());
    CHECK(game.peak_input_bytes == game.active_input_bytes && game.peak_calls == 64);
    CHECK(rf::StreamDiagnosticsTestAccess::Hold(diagnostics));
    for (u64 id : ids) diagnostics.End(id, BS_STREAM_RETURNED, false, 0, 44);
    rf::StreamDiagnosticsTestAccess::Release(diagnostics);
    game = Snapshot(diagnostics);
    CHECK(game.active_calls == 0 && game.active_input_bytes == 0 && game.returned == 64);
    CHECK(Read(diagnostics).lost_busy == 0);
    const u64 reused = diagnostics.Begin(Entry(9));
    CHECK(reused > ids.back());
    diagnostics.End(ids.front(), BS_STREAM_UNWOUND, false, 0, 45);
    game = Snapshot(diagnostics);
    CHECK(game.active_calls == 1 && game.active_input_bytes == 9 && game.unknown_exits == 1);
    diagnostics.End(reused, BS_STREAM_RETURNED, false, 0, 46);
    CHECK(Snapshot(diagnostics).active_calls == 0);

    rf::StreamDiagnostics boundary;
    rf::StreamDiagnosticsTestAccess::LastId(boundary);
    const u64 last = boundary.Begin(Entry());
    CHECK(last == (Maximum >> 2));
    boundary.End(last, BS_STREAM_RETURNED, false, 0, 0);
    CHECK(Snapshot(boundary).returned == 1);
    CHECK(boundary.Begin(Entry()) == 0);
    CHECK(Snapshot(boundary).missed_entries == 1);
}
void FifoAndSaturation() {
    rf::StreamDiagnostics diagnostics;
    for (unsigned index = 0; index != 140; ++index) {
        const u64 id = diagnostics.Begin(Entry(1));
        CHECK(id != 0);
        diagnostics.End(id, BS_STREAM_RETURNED, false, 0, index);
        CHECK(Snapshot(diagnostics).active_calls == 0);
    }
    auto read = Read(diagnostics);
    CHECK(read.published == 256 && read.pending == 256 && read.lost_full == 24);
    std::array<BsStreamEvent, 256> events{};
    read = Read(diagnostics, events.data(), static_cast<u32>(events.size()));
    CHECK(read.count == 256 && read.pending == 0 && read.consumed == 256);
    for (u32 index = 0; index != 256; ++index) CHECK(events[index].sequence == index + 1);
    const u64 next = diagnostics.Begin(Entry());
    diagnostics.End(next, BS_STREAM_UNWOUND, false, 0, 0);
    read = Read(diagnostics, events.data(), 1);
    CHECK(read.count == 1 && events[0].sequence == 257 && read.pending == 1);

    rf::StreamDiagnostics saturated;
    rf::StreamDiagnosticsTestAccess::Saturate(saturated);
    const u64 id = saturated.Begin(Entry(5, true));
    saturated.End(id, BS_STREAM_RETURNED, true, BS_STREAM_ORIGIN_CURRENT_AT_EXIT, 0);
    auto game = Snapshot(saturated);
    CHECK(game.entries == Maximum && game.returned == Maximum && game.return_nonzero == Maximum);
    CHECK(game.origin_available == Maximum && game.total_input_bytes == Maximum);
    CHECK(game.reasons[0] == Maximum && game.active_calls == 0);
    saturated.End(id, BS_STREAM_RETURNED, true, 0, 0);
    CHECK(rf::StreamDiagnosticsTestAccess::Hold(saturated));
    CHECK(saturated.Begin(Entry()) == 0);
    rf::StreamDiagnosticsTestAccess::Release(saturated);
    game = Snapshot(saturated);
    CHECK(game.missed_entries == Maximum && game.unknown_exits == Maximum);
    read = Read(saturated, events.data(), 2);
    CHECK(read.count == 1 && events[0].sequence == Maximum);
    CHECK(read.published == Maximum && read.consumed == Maximum && read.lost_full == Maximum);
    CHECK(read.lost_busy == Maximum && read.next_sequence == 0);
}
void Concurrent() {
    rf::StreamDiagnostics diagnostics;
    constexpr unsigned Workers = 8, Iterations = 4000;
    std::atomic<unsigned> running{Workers};
    std::atomic<u64> accepted{0}, event_count{0};
    std::atomic<bool> bad_event{false};
    std::thread reader([&] {
        std::array<BsStreamEvent, 31> events{};
        u64 previous = 0;
        while (running.load(std::memory_order_acquire) != 0) {
            BsStreamReadReport report{};
            report.size = sizeof(report);
            report.version = 1;
            if (!diagnostics.Read(events.data(), static_cast<u32>(events.size()), report)) {
                SwitchToThread();
                continue;
            }
            event_count.fetch_add(report.count, std::memory_order_relaxed);
            for (u32 index = 0; index < report.count; ++index) {
                const auto& event = events[index];
                if (event.sequence != previous + 1 || event.call_id == 0 || event.reserved != 0 ||
                    (event.phase != BS_STREAM_ENTER && event.phase != BS_STREAM_RETURNED) ||
                    event.native_boolean > 1) bad_event.store(true, std::memory_order_relaxed);
                previous = event.sequence;
            }
        }
        for (;;) {
            BsStreamReadReport report{};
            report.size = sizeof(report);
            report.version = 1;
            if (!diagnostics.Read(events.data(), static_cast<u32>(events.size()), report)) continue;
            event_count.fetch_add(report.count, std::memory_order_relaxed);
            for (u32 index = 0; index < report.count; ++index) {
                if (events[index].sequence != previous + 1) bad_event.store(true, std::memory_order_relaxed);
                previous = events[index].sequence;
            }
            if (report.pending == 0) break;
        }
    });
    std::vector<std::thread> workers;
    for (unsigned worker = 0; worker != Workers; ++worker) {
        workers.emplace_back([&, worker] {
            auto event = Entry(7, (worker & 1) != 0);
            event.thread_id = worker + 1;
            for (unsigned iteration = 0; iteration != Iterations; ++iteration) {
                const u64 id = diagnostics.Begin(event);
                if (id != 0) {
                    accepted.fetch_add(1, std::memory_order_relaxed);
                    diagnostics.End(id, BS_STREAM_RETURNED, (iteration & 1) != 0, 0, iteration);
                }
            }
            running.fetch_sub(1, std::memory_order_release);
        });
    }
    for (auto& worker : workers) worker.join();
    reader.join();
    const auto game = Snapshot(diagnostics);
    const auto read = Read(diagnostics);
    CHECK(!bad_event.load(std::memory_order_relaxed));
    CHECK(game.entries == accepted.load(std::memory_order_relaxed));
    const u64 misses = u64{Workers} * Iterations - game.entries;
    
    
    CHECK(game.missed_entries == misses || game.missed_entries == Maximum);
    CHECK(game.returned == game.entries && game.active_calls == 0 && game.active_input_bytes == 0);
    CHECK(game.return_zero + game.return_nonzero == game.returned && game.unknown_exits == 0);
    CHECK(game.origin_available + game.origin_unavailable == game.entries);
    CHECK(game.total_input_bytes == game.entries * 7);
    CHECK(game.peak_calls <= 64 && game.peak_input_bytes <= 64 * 7);
    CHECK(read.published + read.lost_full == game.entries * 2);
    CHECK(read.consumed == read.published && read.pending == 0);
    CHECK(read.consumed == event_count.load(std::memory_order_relaxed));
    
    CHECK(read.lost_busy == misses || read.lost_busy == Maximum);
}
}

int main() {
    Basic();
    InvalidAndBusy();
    CapacityAndIdentity();
    FifoAndSaturation();
    Concurrent();
    std::printf("stream diagnostics: %u checks passed (offline only)\n", checks);
    return 0;
}
