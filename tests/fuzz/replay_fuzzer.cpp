#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/contract_replay.hpp"
#include "rf/stream_replay.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <tuple>
namespace {
constexpr std::size_t MaximumInput=65536;
[[noreturn]] void Fail(const char* why){std::fprintf(stderr,"owned replay fuzz invariant: %s\n",why);std::abort();}
bool Same(const rf::ContractReplayReport& a,const rf::ContractReplayReport& b) {
    return a.status==b.status && !std::strcmp(a.first_issue,b.first_issue) &&
        std::tie(a.first_issue_line,a.file_bytes,a.lines,a.runs,a.reports,a.events,a.incomplete_signals,a.diagnostic_violations,a.syntax_errors,a.missing_events,a.decisions,a.reasons)==
        std::tie(b.first_issue_line,b.file_bytes,b.lines,b.runs,b.reports,b.events,b.incomplete_signals,b.diagnostic_violations,b.syntax_errors,b.missing_events,b.decisions,b.reasons);
}
bool Same(const rf::StreamReplayReport& a,const rf::StreamReplayReport& b) {
    return std::tie(a.status,a.first_issue,a.first_violation,a.stop_issue,a.first_violation_line,a.stop_line,a.first_issue_line,a.file_bytes,a.lines,a.runs,a.reports,a.events,
        a.entries,a.returned,a.unwound,a.return_zero,a.return_nonzero,a.incomplete_signals,a.diagnostic_violations,a.syntax_errors,a.missing_events,a.unmatched_exits,
        a.unfinished_calls,a.abandoned_calls,a.active_calls,a.active_input_bytes,a.peak_calls,a.peak_input_bytes,a.total_input_bytes,a.max_input_bytes,a.counters_saturated)==
        std::tie(b.status,b.first_issue,b.first_violation,b.stop_issue,b.first_violation_line,b.stop_line,b.first_issue_line,b.file_bytes,b.lines,b.runs,b.reports,b.events,
        b.entries,b.returned,b.unwound,b.return_zero,b.return_nonzero,b.incomplete_signals,b.diagnostic_violations,b.syntax_errors,b.missing_events,b.unmatched_exits,
        b.unfinished_calls,b.abandoned_calls,b.active_calls,b.active_input_bytes,b.peak_calls,b.peak_input_bytes,b.total_input_bytes,b.max_input_bytes,b.counters_saturated);
}
template<class Replay> void Feed(Replay& replay,std::string_view input,std::size_t chunk) {
    for(std::size_t position=0;position<input.size();) {
        const auto take=(std::min)(chunk,input.size()-position);
        if(!replay.Feed(input.substr(position,take)))break;
        position+=take;
    }
    replay.Finish();
}
}
extern "C" int LLVMFuzzerInitialize(int*,char***) {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);return 0;
}
extern "C" int LLVMFuzzerTestOneInput(const unsigned char* bytes,std::size_t size) {
    if(!size || size>MaximumInput)return 0;
    const std::string_view input(reinterpret_cast<const char*>(bytes),size);
    
    const auto file_limit=(bytes[0]&1)?MaximumInput:std::size_t{128}+(size/2);
    const auto event_limit=u64{1}+(bytes[size-1]%32);
    rf::ContractReplayLimits contract_limits;contract_limits.max_file_bytes=file_limit;contract_limits.max_events=event_limit;
    rf::StreamReplayLimits stream_limits;stream_limits.max_file_bytes=file_limit;stream_limits.max_events=event_limit;
    rf::ContractReplay contract_full(contract_limits);rf::StreamReplay stream_full(stream_limits);
    Feed(contract_full,input,size);Feed(stream_full,input,size);
    const std::size_t chunks[]{1,7,127};
    for(const auto chunk:chunks){
        rf::ContractReplay contract_split(contract_limits);rf::StreamReplay stream_split(stream_limits);
        Feed(contract_split,input,chunk);Feed(stream_split,input,chunk);
        if(!Same(contract_full.Report(),contract_split.Report()))Fail("contract partition invariance");
        if(!Same(stream_full.Report(),stream_split.Report()))Fail("stream partition invariance");
    }
    return 0;
}
