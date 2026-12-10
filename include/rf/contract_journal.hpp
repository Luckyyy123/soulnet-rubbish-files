#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include "rf/message_contracts.h"
#include "rf/diagnostic_sampling.h"
#include <array>
#include <atomic>

namespace rf {
class ContractJournal final {
public:
    constexpr ContractJournal() noexcept = default;
    bool Publish(const BsContractEvent&) noexcept;
    bool PublishSampled(const BsContractEvent&) noexcept;
    bool Read(BsContractEvent*,u32 capacity,BsContractReadReport&) noexcept;
    BsDiagnosticSamplingValues Sampling() const noexcept;
private:
    friend struct ContractJournalTestAccess;
    SRWLOCK lock_=SRWLOCK_INIT;
    std::array<BsContractEvent,BS_CONTRACT_EVENT_CAPACITY> events_{};
    u64 published_=0,consumed_=0,lost_full_=0;
    std::atomic<u64> lost_busy_{0};
    u32 head_=0,count_=0;
    static constexpr u64 SampleWindowMs=1000;
    static constexpr u32 OrdinaryPerWindow=32,PriorityReserve=64;
    static constexpr u32 OrdinaryLimit=BS_CONTRACT_EVENT_CAPACITY-PriorityReserve;
    std::array<u64,4*BS_CONTRACT_REASON_COUNT> sample_last_{};
    std::array<bool,4*BS_CONTRACT_REASON_COUNT> sample_seen_{};
    u64 sample_window_=0;
    u32 ordinary_events_=0;
    std::atomic<u64> sample_observed_{0},sample_omitted_{0},sample_normal_{0},sample_priority_{0};
    std::atomic<u64> sample_priority_seen_{0},sample_busy_{0},sample_journal_failed_{0};
};
ContractJournal& SharedContractJournal() noexcept;


void PublishContractDecision(u32 message,u32 bytes,const BsContractDecision&) noexcept;
}
