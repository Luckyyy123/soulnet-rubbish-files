
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include "rf/receive_events.h"
#include "rf/diagnostic_sampling.h"
#include <array>
#include <atomic>

namespace rf {
class ReceiveEventJournal final {
public:
    static constexpr u32 Capacity = 256;
    enum class DiagnosticAdmission { Published, Omitted, Lost };
    bool Publish(const BsReceiveEvent&) noexcept;
    
    DiagnosticAdmission PublishDiagnostic(const BsReceiveEvent&, bool priority) noexcept;
    bool Read(BsReceiveEvent*, u32 capacity, BsReceiveReadReport&) noexcept;
#ifdef BS_RECEIVE_EVENT_TESTING
    bool TryHoldForTest() noexcept { return TryAcquireSRWLockExclusive(&lock_) != FALSE; }
    void ReleaseForTest() noexcept { ReleaseSRWLockExclusive(&lock_); }
#endif
private:
    SRWLOCK lock_ = SRWLOCK_INIT;
    std::array<BsReceiveEvent, Capacity> events_{};
    u64 published_ = 0, consumed_ = 0, lost_full_ = 0;
    std::atomic<u64> lost_busy_{0};
    u32 head_ = 0, count_ = 0;
};



class ReceiveDiagnosticSampler final {
public:
    static constexpr u32 SamplesPerWindow=8;
    static constexpr u64 WindowMilliseconds=100,KeyWindowMilliseconds=1000;
    bool Publish(ReceiveEventJournal&,const BsReceiveEvent&) noexcept;
    BsDiagnosticSamplingValues Snapshot() const noexcept;
private:
    enum class Selection { Selected, Omitted, Busy };
    static constexpr u32 Stages=5,Messages=0x4f,Decisions=7,Channels=9;
    std::array<std::atomic<u64>,Stages*Messages*Decisions*Channels> key_windows_{};
    std::atomic<u64> window_budget_{0};
    std::array<std::atomic<u64>,7> counts_{};
    Selection Select(const BsReceiveEvent&) noexcept;
};
BsDiagnosticSamplingValues ReadReceiveSampling() noexcept;

ReceiveEventJournal& SharedReceiveEvents() noexcept;
void PublishReceiveEvent(u32 stage, u32 decision, u32 message, u32 channel,
    u32 capacity, u32 input, u32 output, u32 flags, u32 returned,
    u64 epoch = 0) noexcept;
const wchar_t* ReceiveEventStageName(u32) noexcept;
const wchar_t* ReceiveEventDecisionName(u32) noexcept;
#ifdef BS_WITH_GAME_ADAPTER
u32 GameReceiveEventReadPreflight() noexcept;
#endif
}
