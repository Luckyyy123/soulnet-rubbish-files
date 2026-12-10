#include "rf/stream_replay.hpp"
#include <limits>

namespace rf {
namespace {
constexpr auto Max64=(std::numeric_limits<std::uint64_t>::max)();
constexpr auto Max32=(std::numeric_limits<std::uint32_t>::max)();
enum class NumberResult { Ok, Missing, Invalid, Overflow };
NumberResult Numbers(std::string_view text,std::size_t count,std::array<std::uint64_t,12>& values) noexcept {
    std::size_t cursor=0;
    for(std::size_t i=0;i<count;++i){
        while(cursor<text.size() && text[cursor]==' ')++cursor;
        if(cursor==text.size())return NumberResult::Missing;
        std::uint64_t value=0;
        for(;cursor<text.size() && text[cursor]!=' ';++cursor){
            const char c=text[cursor];if(c<'0' || c>'9')return NumberResult::Invalid;
            const auto digit=static_cast<std::uint64_t>(c-'0');
            
            if(value>(Max64-digit)/10)return NumberResult::Overflow;
            value=value*10+digit;
        }
        values[i]=value;
    }
    while(cursor<text.size() && text[cursor]==' ')++cursor;
    return cursor==text.size()?NumberResult::Ok:NumberResult::Invalid;
}
bool SameMetadata(const BsStreamEvent& a,const BsStreamEvent& b) noexcept {
    constexpr std::uint32_t immutable=BS_STREAM_ORIGIN_CAPTURED|BS_STREAM_LENGTH_HIGH_BITS;
    return a.call_id==b.call_id && a.observation_epoch==b.observation_epoch &&
        a.origin_reason==b.origin_reason && a.input_bytes==b.input_bytes &&
        a.transport_kind==b.transport_kind && a.thread_id==b.thread_id &&
        (a.flags&immutable)==(b.flags&immutable);
}
void AddMissing(StreamReplayReport& report,std::uint64_t value) noexcept {
    if(value>Max64-report.missing_events){report.missing_events=Max64;report.counters_saturated=true;}
    else report.missing_events+=value;
}
}
const char* StreamReplayStatusName(StreamReplayStatus value) noexcept {
    switch(value){
    case StreamReplayStatus::Complete:return "complete";
    case StreamReplayStatus::Incomplete:return "incomplete";
    case StreamReplayStatus::DiagnosticViolation:return "diagnostic_violation";
    case StreamReplayStatus::BudgetExhausted:return "budget_exhausted";
    }return "diagnostic_violation";
}
const char* StreamReplayIssueName(StreamReplayIssue value) noexcept {
    switch(value){
    case StreamReplayIssue::None:return "none";
    case StreamReplayIssue::MissingStart:return "missing_start";
    case StreamReplayIssue::MissingEntry:return "missing_entry";
    case StreamReplayIssue::MissingEvents:return "missing_events";
    case StreamReplayIssue::LossObserved:return "loss_observed";
    case StreamReplayIssue::MissedEntries:return "missed_entries";
    case StreamReplayIssue::UnknownExits:return "unknown_exits";
    case StreamReplayIssue::ActiveAtEnd:return "active_at_end";
    case StreamReplayIssue::TruncatedRecord:return "truncated_record";
    case StreamReplayIssue::UnexpectedEvent:return "event_without_batch";
    case StreamReplayIssue::SequenceGap:return "sequence_gap";
    case StreamReplayIssue::BadSyntax:return "bad_syntax";
    case StreamReplayIssue::BadNumber:return "bad_number";
    case StreamReplayIssue::NumberOverflow:return "number_overflow";
    case StreamReplayIssue::UnknownRecord:return "unknown_record";
    case StreamReplayIssue::InvalidReport:return "invalid_report";
    case StreamReplayIssue::CounterRegressed:return "counter_regressed";
    case StreamReplayIssue::InvalidPhase:return "invalid_phase";
    case StreamReplayIssue::InvalidEvent:return "invalid_event";
    case StreamReplayIssue::DuplicateEntry:return "duplicate_entry";
    case StreamReplayIssue::DuplicateExit:return "duplicate_exit";
    case StreamReplayIssue::MetadataMismatch:return "metadata_mismatch";
    case StreamReplayIssue::SequenceRegression:return "sequence_regression";
    case StreamReplayIssue::FileBudget:return "file_budget";
    case StreamReplayIssue::LineBudget:return "line_budget";
    case StreamReplayIssue::EventBudget:return "event_budget";
    case StreamReplayIssue::ActiveBudget:return "active_budget";
    case StreamReplayIssue::InvalidLimits:return "invalid_limits";
    case StreamReplayIssue::MissingReport:return "missing_report";
    case StreamReplayIssue::PendingAtEnd:return "pending_at_end";
    case StreamReplayIssue::LogFileBudget:return "log_file_budget";
    }return "unknown_issue";
}
StreamReplay::StreamReplay(StreamReplayLimits limits) noexcept:limits_(limits){
    if(!limits.max_file_bytes || limits.max_file_bytes>32ull*1024*1024 ||
       !limits.max_events || limits.max_events>1000000 ||
       !limits.max_line_bytes || limits.max_line_bytes>line_.size() ||
       !limits.max_active_calls || limits.max_active_calls>active_.size())Budget(StreamReplayIssue::InvalidLimits);
}
void StreamReplay::FirstIssue(StreamReplayIssue value) noexcept {
    if(report_.first_issue==StreamReplayIssue::None){
        report_.first_issue=value;report_.first_issue_line=report_.lines+1;
    }
}
void StreamReplay::Incomplete(StreamReplayIssue value) noexcept {
    FirstIssue(value);++report_.incomplete_signals;
    if(report_.status==StreamReplayStatus::Complete)report_.status=StreamReplayStatus::Incomplete;
}
void StreamReplay::Violation(StreamReplayIssue value,bool syntax) noexcept {
    FirstIssue(value);++report_.diagnostic_violations;
    if(report_.first_violation==StreamReplayIssue::None){report_.first_violation=value;report_.first_violation_line=report_.lines+1;}
    if(syntax){++report_.syntax_errors;halted_=true;report_.stop_issue=value;report_.stop_line=report_.lines+1;}
    if(report_.status!=StreamReplayStatus::BudgetExhausted)report_.status=StreamReplayStatus::DiagnosticViolation;
}
void StreamReplay::Budget(StreamReplayIssue value) noexcept {
    FirstIssue(value);report_.status=StreamReplayStatus::BudgetExhausted;halted_=true;
    report_.stop_issue=value;report_.stop_line=report_.lines+1;
}
bool StreamReplay::Feed(std::string_view bytes) noexcept {
    if(halted_ || finished_)return false;
    for(const char c:bytes){
        if(report_.file_bytes==limits_.max_file_bytes){Budget(StreamReplayIssue::FileBudget);return false;}
        ++report_.file_bytes;
        if(c=='\n'){
            ParseLine(false);line_size_=0;++report_.lines;
            if(halted_)return false;
        }else{
            if(line_size_==limits_.max_line_bytes){Budget(StreamReplayIssue::LineBudget);return false;}
            line_[line_size_++]=c;
        }
    }return true;
}
void StreamReplay::Finish() noexcept {
    if(finished_)return;
    if(!halted_ && line_size_){ParseLine(true);line_size_=0;++report_.lines;}
    if(!halted_){if(!have_run_)Incomplete(StreamReplayIssue::MissingStart);EndRun();}
    finished_=true;
}
void StreamReplay::ParseLine(bool final_partial) noexcept {
    std::string_view text(line_.data(),line_size_);
    if(!text.empty() && text.back()=='\r')text.remove_suffix(1);
    
    
    std::size_t body=0;
    while(body<text.size()){
        if(text[body]==' ' || text[body]=='\t'){++body;continue;}
        if(text[body]!='[')break;
        const auto close=text.find(']',body+1);if(close==std::string_view::npos)break;
        body=close+1;
    }
    constexpr std::string_view log_limit="BS_LOG_LIMIT_V1";
    const auto message=text.substr(body);
    if(message.substr(0,log_limit.size())==log_limit &&
       (message.size()==log_limit.size() || message[log_limit.size()]==' ' || message[log_limit.size()]=='\t')){
        Incomplete(StreamReplayIssue::LogFileBudget);return;
    }
    const auto marker=text.find("BS_STREAM_");
    if(marker==std::string_view::npos)return; 
    
    
    std::size_t prefix_cursor=0;
    while(prefix_cursor<marker){
        if(text[prefix_cursor]==' ' || text[prefix_cursor]=='\t'){++prefix_cursor;continue;}
        if(text[prefix_cursor]!='[')return;
        const auto close=text.find(']',prefix_cursor+1);
        if(close==std::string_view::npos || close>=marker)return;
        prefix_cursor=close+1;
    }
    
    if(final_partial)Incomplete(StreamReplayIssue::TruncatedRecord);
    text.remove_prefix(marker);
    constexpr std::string_view prefix="BS_STREAM_V1 ";
    if(text.size()<prefix.size()+1){
        if(!final_partial)Violation(StreamReplayIssue::BadSyntax,true);
        return;
    }
    if(text.substr(0,prefix.size())!=prefix){Violation(StreamReplayIssue::UnknownRecord,true);return;}
    const char kind=text[prefix.size()];text.remove_prefix(prefix.size()+1);
    if(kind!='S' && kind!='R' && kind!='E'){Violation(StreamReplayIssue::UnknownRecord,true);return;}
    if(!text.empty() && text.front()!=' '){Violation(StreamReplayIssue::BadSyntax,true);return;}
    std::array<std::uint64_t,12> values{};
    const auto result=Numbers(text,kind=='R'?10u:kind=='E'?12u:0u,values);
    if(result!=NumberResult::Ok){
        if(!(result==NumberResult::Missing && final_partial))Violation(result==NumberResult::Overflow?StreamReplayIssue::NumberOverflow:
                       result==NumberResult::Invalid?StreamReplayIssue::BadNumber:StreamReplayIssue::BadSyntax,true);
        return;
    }
    if(kind=='S')StartRun();
    else {EnsureRun();if(kind=='R')ObserveReport(values);else ObserveEvent(values);}
}
void StreamReplay::ClearPairs() noexcept {
    for(auto& row:active_)row={};
    closed_.fill(0);closed_cursor_=0;report_.active_calls=0;report_.active_input_bytes=0;
}
void StreamReplay::Gap(StreamReplayIssue value) noexcept {
    Incomplete(value);report_.abandoned_calls+=report_.active_calls;ClearPairs();
}
void StreamReplay::EndRun() noexcept {
    if(!have_report_)Incomplete(StreamReplayIssue::MissingReport);
    else if(previous_report_[5])Incomplete(StreamReplayIssue::PendingAtEnd);
    if(expected_events_){AddMissing(report_,expected_events_);Gap(StreamReplayIssue::MissingEvents);}
    expected_events_=0;
    if(report_.active_calls){
        report_.unfinished_calls+=report_.active_calls;Incomplete(StreamReplayIssue::ActiveAtEnd);
    }
}
void StreamReplay::StartRun() noexcept {
    if(have_run_)EndRun();
    ClearPairs();previous_report_.fill(0);last_sequence_=0;batch_published_=0;highest_entry_id_=0;
    expected_events_=0;have_report_=false;have_run_=true;++report_.runs;
}
void StreamReplay::EnsureRun() noexcept {
    if(!have_run_){have_run_=true;Incomplete(StreamReplayIssue::MissingStart);}
}
void StreamReplay::ObserveReport(const std::array<std::uint64_t,12>& value) noexcept {
    ++report_.reports;
    if(expected_events_){AddMissing(report_,expected_events_);Gap(StreamReplayIssue::MissingEvents);}
    expected_events_=0;
    const auto published=value[0],consumed=value[1],count=value[4],pending=value[5],capacity=value[6];
    if(capacity!=BS_STREAM_EVENT_CAPACITY || count>capacity || pending>capacity ||
       count>consumed || consumed>published || published-consumed!=pending ||
       value[7]!=(published==Max64?0:published+1)){
        Violation(StreamReplayIssue::InvalidReport);return;
    }
    constexpr std::array<std::size_t,6> monotonic{{0,1,2,3,8,9}};
    if(have_report_){
        for(const auto index:monotonic)if(value[index]<previous_report_[index]){
            Violation(StreamReplayIssue::CounterRegressed);return;
        }
    }
    const auto previous_consumed=have_report_?previous_report_[1]:0;
    const auto consumed_delta=consumed-previous_consumed;
    if(consumed_delta<count){Violation(StreamReplayIssue::InvalidReport);return;}
    if(consumed_delta>count){AddMissing(report_,consumed_delta-count);Gap(StreamReplayIssue::MissingEvents);}
    if(value[2]>previous_report_[2] || value[3]>previous_report_[3])Gap(StreamReplayIssue::LossObserved);
    if(value[8]>previous_report_[8])Gap(StreamReplayIssue::MissedEntries);
    if(value[9]>previous_report_[9])Gap(StreamReplayIssue::UnknownExits);
    for(std::size_t i=0;i<previous_report_.size();++i)previous_report_[i]=value[i];
    have_report_=true;expected_events_=static_cast<std::uint32_t>(count);batch_published_=published;
}
void StreamReplay::RememberClosed(std::uint64_t call) noexcept {
    closed_[closed_cursor_]=call;closed_cursor_=(closed_cursor_+1)%closed_.size();
}
bool StreamReplay::Closed(std::uint64_t call) const noexcept {
    for(const auto value:closed_)if(value==call)return true;
    return false;
}

void StreamReplay::ObserveEvent(const std::array<std::uint64_t,12>& value) noexcept {
    if(report_.events==limits_.max_events){Budget(StreamReplayIssue::EventBudget);return;}
    ++report_.events;
    for(std::size_t i=4;i<value.size();++i)if(value[i]>Max32){Violation(StreamReplayIssue::NumberOverflow,true);return;}
    BsStreamEvent event{};event.sequence=value[0];event.call_id=value[1];event.timestamp_ms=value[2];event.observation_epoch=value[3];
    event.phase=static_cast<std::uint32_t>(value[4]);event.origin_reason=static_cast<std::uint32_t>(value[5]);
    event.input_bytes=static_cast<std::uint32_t>(value[6]);event.transport_kind=static_cast<std::uint32_t>(value[7]);
    event.thread_id=static_cast<std::uint32_t>(value[8]);event.flags=static_cast<std::uint32_t>(value[9]);
    event.native_boolean=static_cast<std::uint32_t>(value[10]);event.reserved=static_cast<std::uint32_t>(value[11]);
    if(!expected_events_)Gap(StreamReplayIssue::UnexpectedEvent);
    else {--expected_events_;if(event.sequence>batch_published_)Violation(StreamReplayIssue::InvalidReport);}
    if(!event.sequence || (last_sequence_ && event.sequence<=last_sequence_)){
        Violation(StreamReplayIssue::SequenceRegression);return;
    }
    if((last_sequence_ && event.sequence-last_sequence_!=1) || (!last_sequence_ && event.sequence!=1))Gap(StreamReplayIssue::SequenceGap);
    last_sequence_=event.sequence;
    if(event.phase<BS_STREAM_ENTER || event.phase>BS_STREAM_UNWOUND){Violation(StreamReplayIssue::InvalidPhase);return;}
    constexpr std::uint32_t flags=BS_STREAM_ORIGIN_CAPTURED|BS_STREAM_ORIGIN_CURRENT_AT_EXIT|BS_STREAM_LENGTH_HIGH_BITS|BS_STREAM_RETURN_KNOWN;
    const bool captured=(event.flags&BS_STREAM_ORIGIN_CAPTURED)!=0;
    const bool known=(event.flags&BS_STREAM_RETURN_KNOWN)!=0;
    if(!event.call_id || event.reserved || event.origin_reason>=BS_STREAM_REASON_COUNT ||
       (event.flags&~flags) || captured!=(event.origin_reason==BS_STREAM_ORIGIN_AVAILABLE) ||
       ((event.flags&BS_STREAM_ORIGIN_CURRENT_AT_EXIT) && (!captured || event.phase==BS_STREAM_ENTER)) ||
       (known!=(event.phase==BS_STREAM_RETURNED)) || event.native_boolean>1 ||
       (event.native_boolean && (!known || event.phase!=BS_STREAM_RETURNED))){
        Violation(StreamReplayIssue::InvalidEvent);return;
    }
    Active* found=nullptr;Active* vacant=nullptr;
    for(auto& row:active_){if(row.used && row.entry.call_id==event.call_id)found=&row;if(!row.used && !vacant)vacant=&row;}
    if(event.phase==BS_STREAM_ENTER){
        ++report_.entries;
        if(found || Closed(event.call_id) || event.call_id<=highest_entry_id_){Violation(StreamReplayIssue::DuplicateEntry);return;}
        highest_entry_id_=event.call_id;
        if(report_.active_calls==limits_.max_active_calls || !vacant){Budget(StreamReplayIssue::ActiveBudget);return;}
        vacant->used=true;vacant->entry=event;++report_.active_calls;report_.active_input_bytes+=event.input_bytes;
        report_.total_input_bytes+=event.input_bytes;
        if(event.input_bytes>report_.max_input_bytes)report_.max_input_bytes=event.input_bytes;
        if(report_.active_calls>report_.peak_calls)report_.peak_calls=report_.active_calls;
        if(report_.active_input_bytes>report_.peak_input_bytes)report_.peak_input_bytes=report_.active_input_bytes;
    }else{
        if(event.phase==BS_STREAM_RETURNED){++report_.returned;if(known){if(event.native_boolean)++report_.return_nonzero;else ++report_.return_zero;}}
        else ++report_.unwound;
        if(Closed(event.call_id)){Violation(StreamReplayIssue::DuplicateExit);return;}
        if(!found){++report_.unmatched_exits;Incomplete(StreamReplayIssue::MissingEntry);}
        else{
            if(!SameMetadata(found->entry,event))Violation(StreamReplayIssue::MetadataMismatch);
            report_.active_input_bytes-=found->entry.input_bytes;--report_.active_calls;*found={};
        }
        RememberClosed(event.call_id);
    }
}
}
