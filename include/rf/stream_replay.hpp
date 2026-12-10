#pragma once
#include "rf/stream_diagnostics.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace rf {
enum class StreamReplayStatus { Complete, Incomplete, DiagnosticViolation, BudgetExhausted };
enum class StreamReplayIssue {
    None, MissingStart, MissingEntry, MissingEvents, LossObserved, MissedEntries,
    UnknownExits, ActiveAtEnd, TruncatedRecord, UnexpectedEvent, SequenceGap,
    BadSyntax, BadNumber, NumberOverflow, UnknownRecord, InvalidReport,
    CounterRegressed, InvalidPhase, InvalidEvent, DuplicateEntry, DuplicateExit,
    MetadataMismatch, SequenceRegression, FileBudget, LineBudget, EventBudget,
    ActiveBudget, InvalidLimits, MissingReport, PendingAtEnd, LogFileBudget
};
const char* StreamReplayStatusName(StreamReplayStatus) noexcept;
const char* StreamReplayIssueName(StreamReplayIssue) noexcept;

struct StreamReplayLimits {
    std::uint64_t max_file_bytes=32ull*1024*1024,max_events=1000000;
    std::uint32_t max_line_bytes=1024,max_active_calls=BS_STREAM_ACTIVE_CAPACITY;
};
struct StreamReplayReport {
    StreamReplayStatus status=StreamReplayStatus::Complete;
    StreamReplayIssue first_issue=StreamReplayIssue::None;
    StreamReplayIssue first_violation=StreamReplayIssue::None,stop_issue=StreamReplayIssue::None;
    std::uint64_t first_violation_line=0,stop_line=0;
    std::uint64_t first_issue_line=0,file_bytes=0,lines=0,runs=0,reports=0,events=0;
    std::uint64_t entries=0,returned=0,unwound=0,return_zero=0,return_nonzero=0;
    std::uint64_t incomplete_signals=0,diagnostic_violations=0,syntax_errors=0;
    std::uint64_t missing_events=0,unmatched_exits=0,unfinished_calls=0,abandoned_calls=0;
    std::uint64_t active_calls=0,active_input_bytes=0,peak_calls=0,peak_input_bytes=0;
    std::uint64_t total_input_bytes=0,max_input_bytes=0;
    bool counters_saturated=false;
};








class StreamReplay final {
public:
    explicit StreamReplay(StreamReplayLimits limits={}) noexcept;
    bool Feed(std::string_view bytes) noexcept;
    void Finish() noexcept;
    const StreamReplayReport& Report() const noexcept { return report_; }
private:
    struct Active { bool used=false; BsStreamEvent entry{}; };
    void ParseLine(bool final_partial) noexcept;
    void StartRun() noexcept;
    void EnsureRun() noexcept;
    void EndRun() noexcept;
    void ClearPairs() noexcept;
    void Gap(StreamReplayIssue) noexcept;
    void ObserveReport(const std::array<std::uint64_t,12>&) noexcept;
    void ObserveEvent(const std::array<std::uint64_t,12>&) noexcept;
    void Incomplete(StreamReplayIssue) noexcept;
    void Violation(StreamReplayIssue,bool syntax=false) noexcept;
    void Budget(StreamReplayIssue) noexcept;
    void FirstIssue(StreamReplayIssue) noexcept;
    void RememberClosed(std::uint64_t) noexcept;
    bool Closed(std::uint64_t) const noexcept;
    StreamReplayLimits limits_;
    StreamReplayReport report_{};
    std::array<char,1024> line_{};
    std::size_t line_size_=0,closed_cursor_=0;
    std::array<Active,BS_STREAM_ACTIVE_CAPACITY> active_{};
    std::array<std::uint64_t,BS_STREAM_ACTIVE_CAPACITY> closed_{};
    std::array<std::uint64_t,10> previous_report_{};
    std::uint64_t last_sequence_=0,batch_published_=0,highest_entry_id_=0;
    std::uint32_t expected_events_=0;
    bool halted_=false,finished_=false,have_run_=false,have_report_=false;
};
}
