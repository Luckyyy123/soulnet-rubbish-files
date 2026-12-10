#include "rf/stream_log.hpp"
#include "rf/stream_replay.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>

namespace {
unsigned checks=0;
void Check(bool value,const char* description){
    ++checks;if(!value){std::cerr<<"FAIL: "<<description<<'\n';std::exit(1);}
}
std::string Start(){char line[512]{};Check(rf::FormatStreamStart(line,sizeof(line))>0,"format start");return std::string(line)+'\n';}
std::string Read(std::uint64_t published,std::uint64_t consumed,std::uint32_t count,
    std::uint64_t lost=0,std::uint64_t missed=0,std::uint64_t unknown=0){
    BsStreamReadReport read{};read.published=published;read.consumed=consumed;read.count=count;
    read.pending=static_cast<std::uint32_t>(published-consumed);read.capacity=BS_STREAM_EVENT_CAPACITY;
    read.next_sequence=published==(std::numeric_limits<std::uint64_t>::max)()?0:published+1;read.lost_full=lost;
    BsGameStreamReport state{};state.missed_entries=missed;state.unknown_exits=unknown;
    char line[512]{};Check(rf::FormatStreamReport(line,sizeof(line),read,state)>0,"format report");return std::string(line)+'\n';
}
BsStreamEvent Event(std::uint64_t sequence,std::uint64_t call,std::uint32_t phase){
    BsStreamEvent value{};value.sequence=sequence;value.call_id=call;value.timestamp_ms=100-sequence;
    value.observation_epoch=3;value.phase=phase;value.origin_reason=BS_STREAM_ORIGIN_AVAILABLE;
    value.input_bytes=48;value.thread_id=7;value.flags=BS_STREAM_ORIGIN_CAPTURED;
    if(phase==BS_STREAM_RETURNED){value.flags|=BS_STREAM_RETURN_KNOWN|BS_STREAM_ORIGIN_CURRENT_AT_EXIT;value.native_boolean=1;}
    return value;
}
std::string Line(const BsStreamEvent& event){char line[512]{};Check(rf::FormatStreamEvent(line,sizeof(line),event)>0,"format event");return std::string(line)+'\n';}
rf::StreamReplayReport Replay(const std::string& input,std::size_t chunk=4096,rf::StreamReplayLimits limits={}){
    rf::StreamReplay replay(limits);
    for(std::size_t cursor=0;cursor<input.size();){
        const auto size=(input.size()-cursor)<chunk?input.size()-cursor:chunk;
        if(!replay.Feed(std::string_view(input).substr(cursor,size)))break;
        cursor+=size;
    }
    replay.Finish();return replay.Report();
}
bool Same(const rf::StreamReplayReport& a,const rf::StreamReplayReport& b){
    return a.status==b.status && a.first_issue==b.first_issue && a.first_violation==b.first_violation &&
        a.stop_issue==b.stop_issue && a.first_violation_line==b.first_violation_line && a.stop_line==b.stop_line &&
        a.first_issue_line==b.first_issue_line && a.file_bytes==b.file_bytes && a.lines==b.lines &&
        a.runs==b.runs && a.reports==b.reports && a.events==b.events && a.entries==b.entries &&
        a.returned==b.returned && a.unwound==b.unwound && a.return_zero==b.return_zero && a.return_nonzero==b.return_nonzero &&
        a.incomplete_signals==b.incomplete_signals && a.diagnostic_violations==b.diagnostic_violations &&
        a.syntax_errors==b.syntax_errors && a.missing_events==b.missing_events && a.unmatched_exits==b.unmatched_exits &&
        a.unfinished_calls==b.unfinished_calls && a.abandoned_calls==b.abandoned_calls && a.active_calls==b.active_calls &&
        a.active_input_bytes==b.active_input_bytes && a.peak_calls==b.peak_calls && a.peak_input_bytes==b.peak_input_bytes &&
        a.total_input_bytes==b.total_input_bytes && a.max_input_bytes==b.max_input_bytes && a.counters_saturated==b.counters_saturated;
}
void Partitions(const std::string& text,rf::StreamReplayLimits limits={}){
    const auto expected=Replay(text,4096,limits);
    for(const auto chunk:std::array<std::size_t,7>{{1,2,3,7,31,128,1024}})
        Check(Same(expected,Replay(text,chunk,limits)),"Feed partition invariance");
}
}
int main(){
    using Status=rf::StreamReplayStatus;using Issue=rf::StreamReplayIssue;
    const auto enter=Event(1,10,BS_STREAM_ENTER),normal=Event(2,10,BS_STREAM_RETURNED);
    const auto valid=Start()+Read(2,2,2)+Line(enter)+Line(normal)+Read(2,2,0);
    auto result=Replay(valid);Check(result.status==Status::Complete && result.entries==1 && result.return_nonzero==1 &&
        result.active_calls==0 && result.peak_calls==1 && result.peak_input_bytes==48,"legal call and empty batch");
    Partitions(valid);
    result=Replay(Start()+Read(2,1,1)+Line(enter)+Read(2,2,1)+Line(normal));
    Check(result.status==Status::Complete,"pair across report batches");
    const auto prefixed=std::string("human line\n[123] [Info] ")+Start()+"[124] [Info] "+Read(2,2,2)+
        "[125] [Info] "+Line(enter)+"[126] [Info] "+Line(normal);
    Check(Replay(prefixed).status==Status::Complete,"timestamp logger prefixes");Partitions(prefixed);
    const auto named=std::string("[time] [Event] [info] [Log] Player 1 (BS_STREAM_V1 S) has connected\n")+
        "[Player BS_STREAM_V1 S] human text\n"+valid;
    Check(Replay(named).status==Status::Complete,"embedded player markers are human text");Partitions(named);
    const auto log_limit=valid+"[time] [Event] [info] [Log] BS_LOG_LIMIT_V1 已达到当日日志容量上限；后续记录可能缺失，请按观察不完整处理。\r\n";
    result=Replay(log_limit);Check(result.status==Status::Incomplete && result.first_issue==Issue::LogFileBudget &&
        result.diagnostic_violations==0 && result.stop_issue==Issue::None,"production daily-log limit means incomplete");Partitions(log_limit);
    const auto bare_limit=valid+"BS_LOG_LIMIT_V1\n";Check(Replay(bare_limit).first_issue==Issue::LogFileBudget,"bare budget token");Partitions(bare_limit);
    const auto partial_limit=valid+"BS_LOG_LIMIT_V1";Check(Replay(partial_limit).status==Status::Incomplete,"budget marker at EOF");Partitions(partial_limit);
    const auto false_limits=std::string("[time] [Event] [info] [Log] Player 1 (BS_LOG_LIMIT_V1) connected\n")+
        "[BS_LOG_LIMIT_V1] human text\nBS_LOG_LIMIT_V12 explanation\nBS_LOG_LIMIT_V1_suffix\nnote BS_LOG_LIMIT_V1\n"+valid;
    Check(Replay(false_limits).status==Status::Complete,"player names and approximate limit tokens ignored");Partitions(false_limits);
    result=Replay(Start()+Read(1,1,1)+Line(enter));
    Check(result.status==Status::Incomplete && result.unfinished_calls==1,"EOF active is incomplete");
    result=Replay(Start()+Read(2,2,2)+Line(enter));
    Check(result.status==Status::Incomplete && result.missing_events==1,"batch event shortage");
    const auto truncated=Start()+Read(2,2,2)+Line(enter)+"BS_STREAM_V1 E 2 10 0";
    Check(Replay(truncated).status==Status::Incomplete,"partial final record is incomplete");Partitions(truncated);
    result=Replay(Read(2,2,2)+Line(enter)+Line(normal));
    Check(result.status==Status::Incomplete && result.first_issue==Issue::MissingStart,"missing run start");
    Check(Replay("unrelated TXT log\n").status==Status::Incomplete,"no marker means missing start");
    Check(Replay(Start()).status==Status::Incomplete,"start without report has no capture");
    Check(Replay(Start()+Read(1,0,0)).first_issue==Issue::PendingAtEnd,"unread FIFO entries at EOF");
    auto no_newline=valid;no_newline.pop_back();
    Check(Replay(no_newline).status==Status::Incomplete,"complete-looking EOF record without newline");Partitions(no_newline);
    const auto loss=Start()+Read(1,1,1)+Line(enter)+Read(2,2,1,1)+Line(normal);
    result=Replay(loss);Check(result.status==Status::Incomplete && !result.diagnostic_violations && result.unmatched_exits==1,
        "loss before old terminal is incomplete");Partitions(loss);
    result=Replay(valid+Read(3,3,1,1)+Line(Event(3,10,BS_STREAM_RETURNED)));
    Check(result.status==Status::Incomplete && !result.diagnostic_violations,"loss invalidates old closed terminal cache");
    auto duplicate=Event(3,10,BS_STREAM_RETURNED);
    result=Replay(Start()+Read(3,3,3)+Line(enter)+Line(normal)+Line(duplicate));
    Check(result.status==Status::DiagnosticViolation && result.first_violation==Issue::DuplicateExit,"duplicate terminal");
    result=Replay(valid+valid);Check(result.status==Status::Complete && result.runs==2 && result.entries==2,"run switch resets seq and pairing");
    result=Replay(Start()+Read(1,1,1)+Line(enter)+valid);
    Check(result.status==Status::Incomplete && result.runs==2 && result.unfinished_calls==1,"run switch preserves incompleteness");
    Check(Replay(Start()+"BS_STREAM_V1 E -1 10 1 3 1 0 48 0 7 1 0 0\n").syntax_errors==1,"negative number");
    Check(Replay(Start()+"BS_STREAM_V1 E 18446744073709551616 10 1 3 1 0 48 0 7 1 0 0\n").syntax_errors==1,"u64 overflow");
    Check(Replay(Start()+"BS_STREAM_V1 E 1 10 1 3 1 0 4294967296 0 7 1 0 0\n").syntax_errors==1,"u32 overflow");
    Check(Replay(Start()+"BS_STREAM_V1 R 2 2 x 0 2 0 256 3 0 0\n").syntax_errors==1,"non-numeric token");
    Check(Replay(Start()+"BS_STREAM_V2 S\n").syntax_errors==1,"unknown format version");
    auto invalid=enter;invalid.phase=9;
    Check(Replay(Start()+Read(1,1,1)+Line(invalid)).first_violation==Issue::InvalidPhase,"unknown phase");
    invalid=normal;invalid.input_bytes=49;
    Check(Replay(Start()+Read(2,2,2)+Line(enter)+Line(invalid)).first_violation==Issue::MetadataMismatch,"immutable metadata");
    invalid=enter;invalid.native_boolean=1;
    Check(Replay(Start()+Read(1,1,1)+Line(invalid)).first_violation==Issue::InvalidEvent,"native bool only normal return");
    invalid=normal;invalid.flags=BS_STREAM_ORIGIN_CAPTURED;invalid.native_boolean=0;
    Check(Replay(Start()+Read(2,2,2)+Line(enter)+Line(invalid)).first_violation==Issue::InvalidEvent,"normal return must mark AL known");
    auto unwind=Event(2,10,BS_STREAM_UNWOUND);
    Check(Replay(Start()+Read(2,2,2)+Line(enter)+Line(unwind)).unwound==1,"unwind pair");
    unwind.flags|=BS_STREAM_RETURN_KNOWN;
    Check(Replay(Start()+Read(2,2,2)+Line(enter)+Line(unwind)).first_violation==Issue::InvalidEvent,"unwind must not claim known return");
    auto threaded_entry=Event(2,11,BS_STREAM_ENTER);threaded_entry.thread_id=8;threaded_entry.timestamp_ms=999;
    auto threaded_exit=Event(3,11,BS_STREAM_RETURNED);threaded_exit.thread_id=8;threaded_exit.timestamp_ms=1;
    auto late_exit=Event(4,10,BS_STREAM_RETURNED);late_exit.timestamp_ms=2;
    Check(Replay(Start()+Read(4,4,4)+Line(enter)+Line(threaded_entry)+Line(threaded_exit)+Line(late_exit)).status==Status::Complete,
        "interleaved calls with unordered timestamps");
    const auto missed=Start()+Read(1,1,1)+Line(enter)+Read(2,2,1,0,1,1)+Line(normal);
    Check(Replay(missed).status==Status::Incomplete && !Replay(missed).diagnostic_violations,"missed entries and unknown exits");
    Partitions(missed);
    std::string old_id=Start()+Read(132,132,132);
    for(std::uint64_t i=0;i<65;++i){old_id+=Line(Event(i*2+1,i+1,BS_STREAM_ENTER));old_id+=Line(Event(i*2+2,i+1,BS_STREAM_RETURNED));}
    old_id+=Line(Event(131,1,BS_STREAM_ENTER));old_id+=Line(Event(132,1,BS_STREAM_RETURNED));
    Check(Replay(old_id).first_violation==Issue::DuplicateEntry,"old id reuse beyond recent closed cache");
    const auto maximum=(std::numeric_limits<std::uint64_t>::max)();
    result=Replay(Start()+Read(maximum,maximum,0)+Start()+Read(maximum,maximum,0));
    Check(result.status==Status::Incomplete && result.missing_events==maximum && result.counters_saturated,"aggregate imported counters saturate");
    Check(Replay(Start()+"BS_STREAM_V1 R 2 3 0 0 0 0 256 3 0 0\n").first_violation==Issue::InvalidReport,"invalid FIFO counters");
    Check(Replay(Start()+Read(2,2,0)+Read(1,1,0)).first_violation==Issue::CounterRegressed,"regressed counters");
    auto limits=rf::StreamReplayLimits{};limits.max_events=1;
    Check(Replay(valid,4096,limits).status==Status::BudgetExhausted,"event budget");Partitions(valid,limits);
    limits={};limits.max_file_bytes=30;
    Check(Replay(valid,4096,limits).stop_issue==Issue::FileBudget,"file budget");Partitions(valid,limits);
    limits={};limits.max_line_bytes=10;
    Check(Replay(valid,4096,limits).stop_issue==Issue::LineBudget,"line budget");Partitions(valid,limits);
    limits={};limits.max_active_calls=1;
    auto second=Event(2,11,BS_STREAM_ENTER);
    Check(Replay(Start()+Read(2,2,2)+Line(enter)+Line(second),4096,limits).stop_issue==Issue::ActiveBudget,"active budget");
    limits={};limits.max_events=1000001;
    Check(Replay(valid,4096,limits).stop_issue==Issue::InvalidLimits,"hard ceilings cannot be raised");
    char short_output[4]={'x','x','x','x'};
    Check(!rf::FormatStreamStart(short_output,sizeof(short_output)) && !short_output[0],"short formatter output cleared");
    Check(!rf::FormatStreamStart(nullptr,99),"null formatter output");
    char formatted[512]{};const auto size=rf::FormatStreamEvent(formatted,sizeof(formatted),normal);
    Check(size==std::char_traits<char>::length(formatted) && formatted[size]=='\0' && formatted[size-1]!='\n',"formatter excludes NUL and newline");
    std::cout<<"PASS "<<checks<<" checks\n";return 0;
}
