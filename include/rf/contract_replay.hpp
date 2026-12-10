#pragma once
#include "rf/message_contracts.h"
#include <array>
#include <cstddef>
#include <string_view>
namespace rf {
enum class ContractReplayStatus {Complete,Incomplete,DiagnosticViolation,BudgetExhausted};
const char* ContractReplayStatusName(ContractReplayStatus) noexcept;
struct ContractReplayLimits {u64 max_file_bytes=32ull*1024*1024,max_events=1000000;u32 max_line_bytes=1024;};
struct ContractReplayReport {
    ContractReplayStatus status=ContractReplayStatus::Complete;
    const char* first_issue="none";u64 first_issue_line=0;
    u64 file_bytes=0,lines=0,runs=0,reports=0,events=0,incomplete_signals=0,diagnostic_violations=0,syntax_errors=0,missing_events=0;
    std::array<u64,5> decisions{};std::array<u64,BS_CONTRACT_REASON_COUNT> reasons{};
};


class ContractReplay final {
public:
    explicit ContractReplay(ContractReplayLimits limits={}) noexcept;
    bool Feed(std::string_view) noexcept;
    void Finish() noexcept;
    const ContractReplayReport& Report() const noexcept{return report_;}
private:
    void Parse(bool partial) noexcept;
    void Start() noexcept;
    void End() noexcept;
    void Incomplete(const char*) noexcept;
    void Violation(const char*,bool syntax=false) noexcept;
    void Budget(const char*) noexcept;
    void First(const char*) noexcept;
    void ReadReport(const std::array<u64,14>&) noexcept;
    void Event(const std::array<u64,14>&) noexcept;
    ContractReplayLimits limits_;ContractReplayReport report_{};
    std::array<char,1024> line_{};std::size_t used_=0;
    std::array<u64,8> previous_{};
    u64 sequence_=0,batch_end_=0;u32 expected_=0;
    bool started_=false,have_report_=false,finished_=false,halted_=false;
};
}
