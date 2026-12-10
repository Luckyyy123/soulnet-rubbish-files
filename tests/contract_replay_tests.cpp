#include "rf/contract_replay.hpp"
#include "rf/contract_log.hpp"
#include "rf/defense_kernel.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
namespace {
unsigned checks=0;
void Check(bool value,const char* why){++checks;if(!value){std::printf("FAIL %u: %s\n",checks,why);std::exit(1);}}
std::string Start(){char b[512]{};Check(rf::FormatContractStart(b,sizeof(b))!=0,"start formatted");return std::string(b)+'\n';}
std::string Read(u64 published,u64 consumed,u32 count,u64 full=0,u64 busy=0){BsContractReadReport r{};r.published=published;r.consumed=consumed;r.count=count;r.pending=static_cast<u32>(published-consumed);r.capacity=BS_CONTRACT_EVENT_CAPACITY;r.next_sequence=published+1;r.lost_full=full;r.lost_busy=busy;char b[512]{};Check(rf::FormatContractReport(b,sizeof(b),r)!=0,"report formatted");return std::string(b)+'\n';}
BsContractEvent Event(u64 sequence=1){BsContractEvent e{};e.sequence=sequence;e.timestamp_ms=100;e.message=0x3f;e.input_bytes=1;e.decision=BS_ALLOW;e.reason=BS_CONTRACT_ALLOWED;e.checks=7;e.passed=7;e.flags=BS_CONTRACT_EXISTING_POLICY;e.contract_revision=BS_CONTRACT_REVISION;return e;}
std::string Line(const BsContractEvent& e){char b[512]{};Check(rf::FormatContractEvent(b,sizeof(b),e)!=0,"event formatted");return std::string(b)+'\n';}
rf::ContractReplayReport Replay(const std::string& text,std::size_t chunk=4096,rf::ContractReplayLimits limits={}){rf::ContractReplay r(limits);for(std::size_t p=0;p<text.size();p+=chunk)if(!r.Feed(std::string_view(text).substr(p,chunk)))break;r.Finish();return r.Report();}
bool Same(const rf::ContractReplayReport& a,const rf::ContractReplayReport& b){return a.status==b.status&&!std::strcmp(a.first_issue,b.first_issue)&&a.first_issue_line==b.first_issue_line&&a.file_bytes==b.file_bytes&&a.lines==b.lines&&a.runs==b.runs&&a.reports==b.reports&&a.events==b.events&&a.incomplete_signals==b.incomplete_signals&&a.diagnostic_violations==b.diagnostic_violations&&a.syntax_errors==b.syntax_errors&&a.missing_events==b.missing_events&&a.decisions==b.decisions&&a.reasons==b.reasons;}
void Partitions(const std::string& text,rf::ContractReplayLimits limits={}){const auto expected=Replay(text,4096,limits);for(auto size:std::array<std::size_t,7>{{1,2,3,7,31,128,1024}})Check(Same(expected,Replay(text,size,limits)),"partition invariance");}
}
int main(){
    using Status=rf::ContractReplayStatus;
    const auto event=Event();const auto valid=Start()+Read(1,1,1)+Line(event)+Read(1,1,0);
    auto r=Replay(valid);Check(r.status==Status::Complete&&r.events==1&&r.decisions[BS_ALLOW]==1,"valid capture");Partitions(valid);
    const auto prefixed=std::string("human line\n[time] [Event] [info] [Log] ")+Start()+"[time] [Event] [info] [Log] "+Read(1,1,1)+"[time] [Event] [info] [Log] "+Line(event);
    Check(Replay(prefixed).status==Status::Complete,"production prefix");Partitions(prefixed);
    const auto names=std::string("[time] [Event] [info] [Log] Player 1 (BS_CONTRACT_V1 S) connected\n[Player BS_CONTRACT_V1 S] text\n")+valid;
    Check(Replay(names).status==Status::Complete,"embedded marker ignored");Partitions(names);
    const auto log_limit=valid+"[time] [Event] [info] [Log] BS_LOG_LIMIT_V1 已达到当日日志容量上限；后续记录可能缺失，请按观察不完整处理。\r\n";
    r=Replay(log_limit);Check(r.status==Status::Incomplete&&!std::strcmp(r.first_issue,"log_file_budget")&&r.diagnostic_violations==0,"production daily-log limit means incomplete");Partitions(log_limit);
    const auto bare_limit=valid+"BS_LOG_LIMIT_V1\n";Check(!std::strcmp(Replay(bare_limit).first_issue,"log_file_budget"),"bare budget token");Partitions(bare_limit);
    const auto partial_limit=valid+"BS_LOG_LIMIT_V1";Check(Replay(partial_limit).status==Status::Incomplete,"budget marker at EOF");Partitions(partial_limit);
    const auto false_limits=std::string("[time] [Event] [info] [Log] Player 1 (BS_LOG_LIMIT_V1) connected\n")+
        "[BS_LOG_LIMIT_V1] human text\nBS_LOG_LIMIT_V12 explanation\nBS_LOG_LIMIT_V1_suffix\nnote BS_LOG_LIMIT_V1\n"+valid;
    Check(Replay(false_limits).status==Status::Complete,"player names and approximate limit tokens ignored");Partitions(false_limits);
    Check(Replay("").status==Status::Incomplete,"empty input");Check(Replay(Start()).status==Status::Incomplete,"start without report");
    Check(Replay(Read(1,1,1)+Line(event)).status==Status::Incomplete,"missing start");
    const auto loss=Start()+Read(1,1,1,2)+Line(event);r=Replay(loss);Check(r.status==Status::Incomplete&&r.diagnostic_violations==0,"loss despite continuous sequence");Partitions(loss);
    Check(Replay(Start()+Read(1,1,1,0,2)+Line(event)).status==Status::Incomplete,"busy loss");
    Check(Replay(Start()+Read(1,0,0)).status==Status::Incomplete,"pending at EOF");
    Check(Replay(Start()+Read(2,2,2)+Line(event)).status==Status::Incomplete,"batch truncated");
    const auto cut=Start()+Read(1,1,1)+"BS_CONTRACT_V1 E 1 2 3";Check(Replay(cut).status==Status::Incomplete,"partial record EOF");Partitions(cut);
    auto no_newline=valid;no_newline.pop_back();Check(Replay(no_newline).status==Status::Incomplete,"final numeric record without newline");
    Check(Replay(valid+Start()+Read(1,1,1)+Line(event)).status==Status::Complete,"multiple runs");
    auto duplicate=valid+Read(2,2,1)+Line(event);Check(Replay(duplicate).status==Status::DiagnosticViolation,"duplicate sequence");
    Check(Replay(Start()+Read(2,2,1)+Line(Event(2))).status==Status::Incomplete,"lost leading batch");
    Check(Replay(Start()+"BS_CONTRACT_V2 S\n").syntax_errors==1,"unknown version");
    Check(Replay(Start()+"BS_CONTRACT_V1 R -1 0 0 0 0 0 256 1\n").syntax_errors==1,"negative number");
    Check(Replay(Start()+"BS_CONTRACT_V1 R 18446744073709551616 0 0 0 0 0 256 1\n").syntax_errors==1,"u64 overflow");
    Check(Replay(Start()+"BS_CONTRACT_V1 R 0 0 0 0 0 0 255 1\n").status==Status::DiagnosticViolation,"wrong journal capacity");
    Check(Replay(valid+Read(0,0,0)).status==Status::DiagnosticViolation,"counter regression");
    for(u32 field=0;field<10;++field){auto bad=event;switch(field){case 0:bad.message=8;break;case 1:bad.reason=BS_CONTRACT_REASON_COUNT;break;case 2:bad.passed=128;break;case 3:bad.reserved=1;break;case 4:bad.contract_revision=2;break;case 5:bad.flags=0;break;case 6:bad.format_status=1;break;case 7:bad.decision=BS_DROP;break;case 8:bad.available_facts=0x80000000u;break;case 9:bad.flags|=BS_CONTRACT_TRAILING_BYTES;break;default:break;}Check(Replay(Start()+Read(1,1,1)+Line(bad)).status==Status::DiagnosticViolation,"invalid event contract");}
    auto rejected=event;rejected.reason=BS_CONTRACT_INVALID_FACTS;rejected.decision=BS_ERROR;rejected.available_facts=0x80000000u;
    Check(Replay(Start()+Read(1,1,1)+Line(rejected)).status==Status::Complete,"invalid facts retain unknown rejected mask");
    auto missing=event;missing.message=0x46;missing.reason=BS_CONTRACT_MISSING_NPC_ROLE;missing.decision=BS_UNCOVERED;missing.flags|=BS_CONTRACT_REQUIRE_ANY;missing.missing_facts=BS_FACT_NPC|BS_FACT_NPC_HOST_ROLE;
    Check(Replay(Start()+Read(1,1,1)+Line(missing)).status==Status::Complete,"alternative fact requirement");
    missing.available_facts=BS_FACT_NPC;Check(Replay(Start()+Read(1,1,1)+Line(missing)).status==Status::DiagnosticViolation,"missing mask cannot already be available");
    rf::ContractReplayLimits limits;limits.max_events=1;const auto two=Start()+Read(2,2,2)+Line(event)+Line(Event(2));Check(Replay(two,4096,limits).status==Status::BudgetExhausted,"event budget");Partitions(two,limits);
    limits={};limits.max_line_bytes=8;Check(Replay(valid,4096,limits).status==Status::BudgetExhausted,"line budget");Partitions(valid,limits);
    limits={};limits.max_file_bytes=4;Check(Replay(valid,4096,limits).status==Status::BudgetExhausted,"file budget");Partitions(valid,limits);
    limits={};limits.max_events=0;Check(Replay(valid,4096,limits).status==Status::BudgetExhausted,"invalid limits");
    char short_buffer[2]={'x','x'};Check(rf::FormatContractStart(short_buffer,sizeof(short_buffer))==0&&short_buffer[0]==0,"short output cleared");
    Check(rf::FormatContractStart(nullptr,512)==0,"null format destination");char buffer[512]{};const auto count=rf::FormatContractEvent(buffer,sizeof(buffer),event);Check(count==std::strlen(buffer)&&buffer[count]==0&&buffer[count-1]!='\n',"formatter length convention");
    std::printf("contract replay: %u checks PASS (diagnostic records only)\n",checks);return 0;
}
