#include "rf/contract_replay.hpp"
#include "rf/contract_event_validation.hpp"
#include "rf/defense_kernel.h"
#include <limits>
namespace rf {
namespace {
constexpr u64 Max64=(std::numeric_limits<u64>::max)();
constexpr u64 Max32=(std::numeric_limits<u32>::max)();
enum class Number {Ok,Missing,Invalid,Overflow};
Number Numbers(std::string_view s,std::size_t count,std::array<u64,14>& out) noexcept {
    std::size_t p=0;
    for(std::size_t i=0;i<count;++i){
        while(p<s.size()&&s[p]==' ')++p;if(p==s.size())return Number::Missing;
        u64 value=0;
        for(;p<s.size()&&s[p]!=' ';++p){if(s[p]<'0'||s[p]>'9')return Number::Invalid;const auto digit=static_cast<u64>(s[p]-'0');if(value>(Max64-digit)/10)return Number::Overflow;value=value*10+digit;}
        out[i]=value;
    }
    while(p<s.size()&&s[p]==' ')++p;return p==s.size()?Number::Ok:Number::Invalid;
}
void Add(u64& value,u64 n=1) noexcept {value=n>Max64-value?Max64:value+n;}

}
const char* ContractReplayStatusName(ContractReplayStatus s) noexcept {
    switch(s){case ContractReplayStatus::Complete:return "complete";case ContractReplayStatus::Incomplete:return "incomplete";case ContractReplayStatus::DiagnosticViolation:return "diagnostic_violation";case ContractReplayStatus::BudgetExhausted:return "budget_exhausted";}return "diagnostic_violation";
}
ContractReplay::ContractReplay(ContractReplayLimits limits) noexcept:limits_(limits){if(!limits.max_file_bytes||limits.max_file_bytes>32ull*1024*1024||!limits.max_events||limits.max_events>1000000||!limits.max_line_bytes||limits.max_line_bytes>line_.size())Budget("invalid_limits");}

void ContractReplay::First(const char* issue) noexcept {if(report_.first_issue_line==0){report_.first_issue=issue;report_.first_issue_line=report_.lines+1;}}
void ContractReplay::Incomplete(const char* issue) noexcept {First(issue);Add(report_.incomplete_signals);if(report_.status==ContractReplayStatus::Complete)report_.status=ContractReplayStatus::Incomplete;}
void ContractReplay::Violation(const char* issue,bool syntax) noexcept {First(issue);Add(report_.diagnostic_violations);if(syntax){Add(report_.syntax_errors);halted_=true;}if(report_.status!=ContractReplayStatus::BudgetExhausted)report_.status=ContractReplayStatus::DiagnosticViolation;}
void ContractReplay::Budget(const char* issue) noexcept {First(issue);report_.status=ContractReplayStatus::BudgetExhausted;halted_=true;}
bool ContractReplay::Feed(std::string_view bytes) noexcept {
    if(finished_||halted_)return false;
    for(char c:bytes){if(report_.file_bytes==limits_.max_file_bytes){Budget("file_budget");return false;}++report_.file_bytes;
        if(c=='\n'){Parse(false);used_=0;++report_.lines;if(halted_)return false;}
        else {if(used_==limits_.max_line_bytes){Budget("line_budget");return false;}line_[used_++]=c;}}
    return true;
}

void ContractReplay::Finish() noexcept {if(finished_)return;if(!halted_&&used_){Parse(true);used_=0;++report_.lines;}if(!halted_){if(!started_)Incomplete("missing_start");End();}finished_=true;}
void ContractReplay::End() noexcept {if(expected_){Add(report_.missing_events,expected_);Incomplete("missing_events");}if(started_&&!have_report_)Incomplete("missing_report");if(have_report_&&previous_[5])Incomplete("pending_at_end");expected_=0;}
void ContractReplay::Start() noexcept {if(started_)End();started_=true;have_report_=false;previous_.fill(0);sequence_=0;batch_end_=0;expected_=0;Add(report_.runs);}
void ContractReplay::Parse(bool partial) noexcept {
    std::string_view s(line_.data(),used_);if(!s.empty()&&s.back()=='\r')s.remove_suffix(1);
    
    
    std::size_t body=0;
    while(body<s.size()){
        if(s[body]==' '||s[body]=='\t'){++body;continue;}
        if(s[body]!='[')break;
        const auto close=s.find(']',body+1);if(close==std::string_view::npos)break;
        body=close+1;
    }
    constexpr std::string_view log_limit="BS_LOG_LIMIT_V1";
    const auto message=s.substr(body);
    if(message.substr(0,log_limit.size())==log_limit&&
       (message.size()==log_limit.size()||message[log_limit.size()]==' '||message[log_limit.size()]=='\t')){Incomplete("log_file_budget");return;}
    const auto marker=s.find("BS_CONTRACT_");if(marker==std::string_view::npos)return;
    std::size_t p=0;while(p<marker){if(s[p]==' '||s[p]=='\t'){++p;continue;}if(s[p]!='[')return;const auto close=s.find(']',p+1);if(close==std::string_view::npos||close>=marker)return;p=close+1;}
    s.remove_prefix(marker);if(partial)Incomplete("truncated_record");
    constexpr std::string_view prefix="BS_CONTRACT_V1 ";if(s.size()<prefix.size()+1){if(!partial)Violation("bad_syntax",true);return;}
    if(s.substr(0,prefix.size())!=prefix){Violation("unknown_version",true);return;}
    const char kind=s[prefix.size()];s.remove_prefix(prefix.size()+1);if(kind!='S'&&kind!='R'&&kind!='E'){Violation("unknown_record",true);return;}
    if(!s.empty()&&s.front()!=' '){Violation("bad_syntax",true);return;}
    std::array<u64,14> values{};const auto number=Numbers(s,kind=='S'?0u:kind=='R'?8u:14u,values);
    if(number!=Number::Ok){if(number==Number::Missing&&partial)return;Violation(number==Number::Overflow?"number_overflow":"bad_number",true);return;}
    if(kind=='S'){Start();return;}if(!started_){started_=true;Incomplete("missing_start");}
    if(kind=='R')ReadReport(values);else Event(values);
}
void ContractReplay::ReadReport(const std::array<u64,14>& v) noexcept {
    Add(report_.reports);if(expected_){Add(report_.missing_events,expected_);Incomplete("missing_events");}expected_=0;
    if(v[6]!=BS_CONTRACT_EVENT_CAPACITY||v[4]>v[6]||v[5]>v[6]||v[4]>v[1]||v[1]>v[0]||v[0]-v[1]!=v[5]||v[7]!=(v[0]==Max64?0:v[0]+1)){Violation("invalid_report");return;}
    if(have_report_)for(std::size_t i=0;i<4;++i)if(v[i]<previous_[i]){Violation("counter_regressed");return;}
    const auto prior=have_report_?previous_[1]:0;if(v[1]-prior<v[4]){Violation("invalid_report");return;}
    if(v[1]-prior>v[4]){Add(report_.missing_events,v[1]-prior-v[4]);Incomplete("missing_events");}
    if(v[2]>previous_[2]||v[3]>previous_[3])Incomplete("loss_observed");
    for(std::size_t i=0;i<previous_.size();++i)previous_[i]=v[i];have_report_=true;expected_=static_cast<u32>(v[4]);batch_end_=v[1];
}
void ContractReplay::Event(const std::array<u64,14>& v) noexcept {
    if(report_.events==limits_.max_events){Budget("event_budget");return;}Add(report_.events);
    for(std::size_t i=2;i<v.size();++i)if(v[i]>Max32){Violation("number_overflow",true);return;}
    if(!v[0]||(sequence_&&v[0]<=sequence_)){Violation("sequence_regression");return;}
    if((!sequence_&&v[0]!=1)||(sequence_&&v[0]-sequence_!=1))Incomplete("sequence_gap");sequence_=v[0];
    if(!expected_)Incomplete("event_without_batch");else {const auto wanted=batch_end_-expected_+1;if(v[0]!=wanted)Incomplete("batch_sequence_gap");--expected_;}
    BsContractEvent event{};event.sequence=v[0];event.timestamp_ms=v[1];
    event.message=static_cast<u32>(v[2]);event.input_bytes=static_cast<u32>(v[3]);
    event.decision=static_cast<u32>(v[4]);event.reason=static_cast<u32>(v[5]);
    event.checks=static_cast<u32>(v[6]);event.passed=static_cast<u32>(v[7]);event.missing_facts=static_cast<u32>(v[8]);
    event.flags=static_cast<u32>(v[9]);event.available_facts=static_cast<u32>(v[10]);event.format_status=static_cast<u32>(v[11]);
    event.contract_revision=static_cast<u32>(v[12]);event.reserved=static_cast<u32>(v[13]);
    const auto issue=ValidateContractEventV1(event);
    if(issue!=ContractEventIssue::None){Violation(ContractEventIssueName(issue));return;}
    Add(report_.decisions[static_cast<std::size_t>(v[4])]);Add(report_.reasons[static_cast<std::size_t>(v[5])]);
}
}
