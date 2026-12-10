#include "rf/stream_replay.hpp"
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
int Run(int argc,const std::filesystem::path& input_path,const std::filesystem::path& output_path){
    if(argc<2 || argc>3){std::cerr<<"Usage: rf_stream_replay inputpath [outputpath]\n";return 2;}
    std::ifstream input(input_path,std::ios::binary);
    if(!input){std::cerr<<"Cannot open input file.\n";return 2;}
    std::ofstream output;
    if(argc==3){
        std::error_code error;
        if(std::filesystem::equivalent(input_path,output_path,error)){
            std::cerr<<"Output aliases the input file.\n";return 2;
        }
        output.open(output_path,std::ios::binary|std::ios::trunc);
        if(!output){std::cerr<<"Cannot open output file.\n";return 2;}
    }
    rf::StreamReplay replay;std::array<char,4096> buffer{};
    while(input){
        input.read(buffer.data(),static_cast<std::streamsize>(buffer.size()));
        const auto size=input.gcount();
        if(size>0 && !replay.Feed({buffer.data(),static_cast<std::size_t>(size)}))break;
    }
    if(input.bad()){std::cerr<<"Input read failed.\n";return 2;}
    replay.Finish();const auto& report=replay.Report();
    auto& result=argc==3?static_cast<std::ostream&>(output):std::cout;
    result<<"{\n  \"scope\":\"provided_diagnostic_records_only\",\n  \"status\":\""<<rf::StreamReplayStatusName(report.status)<<"\",\n"
          <<"  \"first_issue\":\""<<rf::StreamReplayIssueName(report.first_issue)<<"\",\n"
          <<"  \"first_issue_line\":"<<report.first_issue_line<<",\n"
          <<"  \"first_violation\":\""<<rf::StreamReplayIssueName(report.first_violation)<<"\",\n"
          <<"  \"first_violation_line\":"<<report.first_violation_line<<",\n"
          <<"  \"stop_issue\":\""<<rf::StreamReplayIssueName(report.stop_issue)<<"\",\n"
          <<"  \"stop_line\":"<<report.stop_line<<",\n"
          <<"  \"runs\":"<<report.runs<<",\n  \"reports\":"<<report.reports
          <<",\n  \"events\":"<<report.events<<",\n  \"entries\":"<<report.entries
          <<",\n  \"returned\":"<<report.returned<<",\n  \"unwound\":"<<report.unwound
          <<",\n  \"return_zero\":"<<report.return_zero<<",\n  \"return_nonzero\":"<<report.return_nonzero
          <<",\n  \"incomplete_signals\":"<<report.incomplete_signals
          <<",\n  \"diagnostic_violations\":"<<report.diagnostic_violations
          <<",\n  \"syntax_errors\":"<<report.syntax_errors<<",\n  \"missing_events\":"<<report.missing_events
          <<",\n  \"unmatched_exits\":"<<report.unmatched_exits<<",\n  \"unfinished_calls\":"<<report.unfinished_calls
          <<",\n  \"abandoned_calls\":"<<report.abandoned_calls<<",\n  \"active_calls\":"<<report.active_calls
          <<",\n  \"active_input_bytes\":"<<report.active_input_bytes<<",\n  \"peak_calls\":"<<report.peak_calls
          <<",\n  \"peak_input_bytes\":"<<report.peak_input_bytes<<",\n  \"total_input_bytes\":"<<report.total_input_bytes
          <<",\n  \"max_input_bytes\":"<<report.max_input_bytes<<",\n  \"file_bytes\":"<<report.file_bytes
          <<",\n  \"lines\":"<<report.lines<<",\n  \"counters_saturated\":"<<(report.counters_saturated?"true":"false")<<"\n}\n";
    result.flush();
    if(!result){std::cerr<<"Output write failed.\n";return 2;}
    return report.status==rf::StreamReplayStatus::Complete || report.status==rf::StreamReplayStatus::Incomplete?0:1;
}
}
#ifdef _WIN32
int wmain(int argc,wchar_t* argv[]){
    try{return Run(argc,argc>1?std::filesystem::path(argv[1]):std::filesystem::path{},
                   argc>2?std::filesystem::path(argv[2]):std::filesystem::path{});}
    catch(const std::exception&){std::cerr<<"File/path operation failed.\n";return 2;}
}
#else
int main(int argc,char* argv[]){
    try{return Run(argc,argc>1?std::filesystem::path(argv[1]):std::filesystem::path{},
                   argc>2?std::filesystem::path(argv[2]):std::filesystem::path{});}
    catch(const std::exception&){std::cerr<<"File/path operation failed.\n";return 2;}
}
#endif
