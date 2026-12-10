
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include "rf/stream_diagnostics.h"
#include "rf/diagnostic_sampling.h"
#include <array>
#include <atomic>

namespace rf {
class StreamDiagnostics final {
public:
    constexpr explicit StreamDiagnostics(bool production_sampling=false) noexcept
        : production_sampling_(production_sampling) {}
    u64 Begin(const BsStreamEvent&) noexcept;
    void End(u64 id, u32 phase, bool native_boolean, u32 extra_flags,
        u64 timestamp_ms) noexcept;
    bool Snapshot(BsGameStreamReport&) noexcept;
    bool Read(BsStreamEvent*, u32 capacity, BsStreamReadReport&) noexcept;
    BsDiagnosticSamplingValues Sampling() const noexcept;
private:
    friend struct StreamDiagnosticsTestAccess;
    struct Slot {
        std::atomic<u64> tag{0};
        BsStreamEvent entry{};
        u64 exit_timestamp_ms = 0;
        u32 exit_phase = 0, exit_flags = 0, exit_boolean = 0;
        bool detail_entry = false, detail_failed = false;
    };
    static constexpr u64 MaximumId = (~u64{0}) >> 2;
    void FlushFinished() noexcept;
    void Publish(BsStreamEvent) noexcept;
    bool SelectOrdinary(const BsStreamEvent&) noexcept;
    bool RoomForPair(u32 limit) const noexcept;
    static constexpr u64 SampleWindowMs = 1000;
    static constexpr u32 OrdinaryCallsPerWindow = 32;
    static constexpr u32 PriorityReserve = 64;
    static constexpr u32 OrdinaryLimit = BS_STREAM_EVENT_CAPACITY-PriorityReserve;
    static constexpr u32 LengthBuckets = 7;
    SRWLOCK lock_ = SRWLOCK_INIT;
    std::array<Slot, BS_STREAM_ACTIVE_CAPACITY> slots_{};
    std::array<BsStreamEvent, BS_STREAM_EVENT_CAPACITY> events_{};
    BsGameStreamReport stats_{};
    std::atomic<u64> missed_entries_{0}, lost_busy_{0}, unknown_exits_{0};
    u64 next_id_ = 1, published_ = 0, consumed_ = 0, lost_full_ = 0;
    u32 head_ = 0, count_ = 0;
    const bool production_sampling_ = false;
    std::array<u64,BS_STREAM_REASON_COUNT*LengthBuckets> sample_last_{};
    std::array<bool,BS_STREAM_REASON_COUNT*LengthBuckets> sample_seen_{};
    u64 sample_window_ = 0;
    u32 ordinary_calls_ = 0, reserved_exits_ = 0;
    std::atomic<u64> sample_observed_{0},sample_omitted_{0},sample_normal_{0},sample_priority_{0};
    std::atomic<u64> sample_priority_seen_{0},sample_busy_{0},sample_journal_failed_{0};
};
StreamDiagnostics& SharedStreamDiagnostics() noexcept;
}
