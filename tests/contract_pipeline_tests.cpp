#define BS_BUILD_DLL
#include "rf/message_contracts.hpp"
#include "rf/contract_log.hpp"
#include "rf/contract_replay.hpp"
#include "rf/contract_journal.hpp"
#include "rf/receive_event_journal.h"
#include "rf/runtime_files.hpp"
#include "rf/test_report.hpp"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <array>
#include <algorithm>
#include <string>
namespace rf {u32 GameReceiveEventReadPreflight() noexcept {return BS_RECEIVE_READ_OK;}}
namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
void Drain(const rf::RuntimeFiles& files) {
    BsContractReadReport report{};
    do {
        report={};report.size=sizeof(report);report.version=1;
        BsContractEvent events[16]{};
        if(BsReadContractEvents(events,16,&report)!=1 || report.status)throw 1;
        char line[768]{};
        if(!rf::FormatContractReport(line,sizeof(line),report))throw 2;
        files.Event(line);
        for(u32 i=0;i<report.count;++i) {
            if(!rf::FormatContractEvent(line,sizeof(line),events[i]))throw 3;
            files.Event(line);
        }
    }while(report.pending);
}
rf::ContractReplayReport Replay(const std::filesystem::path& path) {
    std::ifstream input(path,std::ios::binary);if(!input)throw 4;
    rf::ContractReplay replay;std::array<char,127> bytes{};
    while(input){input.read(bytes.data(),bytes.size());if(!replay.Feed({bytes.data(),static_cast<std::size_t>(input.gcount())}))break;}
    replay.Finish();return replay.Report();
}
int Run(const std::filesystem::path& parent) {
    const auto path=parent/(L"run_"+std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(GetTickCount64()));
    CHECK(std::filesystem::create_directories(path));
    const auto files=rf::RuntimeFiles::Load(path/L"dinput8.dll");
    rf::AutomaticTestReport test_report;rf::TesterSnapshot unavailable{};
    test_report.Poll(files,"pipeline-fixture","BlueSentinel; contracts",0,20261029,unavailable);
    char line[768]{};CHECK(rf::FormatContractStart(line,sizeof(line))!=0);files.Event(line);
    BsDefenseFacts facts{};facts.size=sizeof(facts);facts.version=1;facts.available=BS_FACT_MAP;
    facts.map.valid=1;facts.map.is_host=0;
    std::array<u8,25> event{};u32 n=1;std::memcpy(event.data()+4,&n,4);
    SetLastError(0x51ab);
    CHECK(rf::InspectDefensePayload(nullptr,0x31,event.data(),25,&facts)==BS_ALLOW);
    CHECK(GetLastError()==0x51ab);
    CHECK(rf::InspectDefensePayload(nullptr,0x31,event.data(),25,nullptr)==BS_UNCOVERED);
    const u32 blocked=13705644;std::memcpy(event.data()+8,&blocked,4);
    CHECK(rf::InspectDefensePayload(nullptr,0x31,event.data(),25,nullptr)==BS_DROP);
    u8 empty_list=0;
    CHECK(rf::InspectDefensePayload(nullptr,0x3f,&empty_list,1,nullptr)==BS_ALLOW);
    std::array<u8,5> npc{};
    CHECK(rf::InspectDefensePayload(nullptr,0x46,npc.data(),5,nullptr)==BS_UNCOVERED);
    facts={};facts.size=sizeof(facts);facts.version=1;facts.available=BS_FACT_NPC_HOST_ROLE;facts.host_id=1;
    CHECK(rf::InspectDefensePayload(nullptr,0x46,npc.data(),5,&facts)==BS_ALLOW);
    facts.available=0x80000000u;
    CHECK(rf::InspectDefensePayload(nullptr,0x31,nullptr,0,&facts)==BS_ERROR);
    Drain(files);
    std::filesystem::path daily;
    for(const auto& file:std::filesystem::directory_iterator(files.logs))if(file.path().extension()==L".txt")daily=file.path();
    CHECK(!daily.empty());
    const auto complete=path/L"complete.txt";
    CHECK(std::filesystem::copy_file(daily,complete));
    const auto report=Replay(complete);
    CHECK(report.status==rf::ContractReplayStatus::Complete && report.events==7 && !report.diagnostic_violations);
    CHECK(report.reasons[BS_CONTRACT_BLOCKED_EVENT]==1 && report.reasons[BS_CONTRACT_MISSING_NPC_ROLE]==1);
    {std::ifstream f(complete,std::ios::binary);const std::string text((std::istreambuf_iterator<char>(f)),{});
        CHECK(text.find(u8"问题发生时间")!=std::string::npos && text.find("BS_CONTRACT_V1")!=std::string::npos);}
    
    
    BsContractEvent forced{};forced.message=0x31;forced.input_bytes=25;
    forced.decision=BS_UNCOVERED;forced.reason=BS_CONTRACT_MISSING_MAP;
    forced.checks=BS_CONTRACT_CHECK_INPUT|BS_CONTRACT_CHECK_LENGTH|BS_CONTRACT_CHECK_FORMAT|BS_CONTRACT_CHECK_FACTS;
    forced.passed=BS_CONTRACT_CHECK_INPUT|BS_CONTRACT_CHECK_LENGTH|BS_CONTRACT_CHECK_FORMAT;
    forced.missing_facts=BS_FACT_MAP;forced.flags=BS_CONTRACT_EXISTING_POLICY;
    forced.contract_revision=BS_CONTRACT_REVISION;forced.timestamp_ms=27;
    for(unsigned i=0;i<300;++i)CHECK(rf::SharedContractJournal().Publish(forced)==(i<BS_CONTRACT_EVENT_CAPACITY));
    Drain(files);
    const auto overflow=path/L"overflow.txt";CHECK(std::filesystem::copy_file(daily,overflow));
    const auto lost=Replay(overflow);
    CHECK(lost.status==rf::ContractReplayStatus::Incomplete && lost.diagnostic_violations==0 && lost.events==263);
    const auto capacity_files=rf::RuntimeFiles::Load(path/L"capacity"/L"dinput8.dll");
    const auto capacity_log=capacity_files.logs/daily.filename();
    CHECK(std::filesystem::copy_file(complete,capacity_log));
    constexpr std::uintmax_t LogLimit=32ull*1024*1024,Reserve=512;
    auto current=std::filesystem::file_size(capacity_log);
    std::array<char,65536> blank{};blank.fill(' ');
    for(std::size_t i=255;i<blank.size();i+=256)blank[i]='\n';
    {std::ofstream fill(capacity_log,std::ios::binary|std::ios::app);
        while(current<LogLimit-Reserve){const auto write_count=(std::min)(static_cast<std::uintmax_t>(blank.size()),LogLimit-Reserve-current);
            fill.write(blank.data(),static_cast<std::streamsize>(write_count));current+=write_count;}
        CHECK(static_cast<bool>(fill));}
    CHECK(!capacity_files.TryEvent(std::string(800,'x').c_str()));
    CHECK(std::filesystem::file_size(capacity_log)==LogLimit);
    const auto capped=Replay(capacity_log);
    CHECK(capped.status==rf::ContractReplayStatus::Incomplete && !capped.diagnostic_violations &&
        std::string(capped.first_issue)=="log_file_budget");
    std::printf("contract pipeline: %u checks PASS; complete=7 events, overflow=263 retained events (owned values, no game)\n",checks);
    return 0;
}
}
int wmain(int argc,wchar_t* argv[]) {
    try {if(argc!=2)return 2;return Run(argv[1]);}
    catch(...){std::fprintf(stderr,"pipeline fixture setup or I/O failed\n");return 2;}
}
