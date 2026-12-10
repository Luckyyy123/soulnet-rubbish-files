#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/test_report.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
namespace {
std::string Read(const std::filesystem::path& path){std::ifstream f(path,std::ios::binary);return {(std::istreambuf_iterator<char>(f)),{}};}
std::size_t Count(const std::string& s,const std::string& token){std::size_t n=0,p=0;while((p=s.find(token,p))!=std::string::npos){++n;p+=token.size();}return n;}
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#x<<'\n';return 1;}}while(0)
int Run(const std::filesystem::path& parent){
    const auto root=parent/(L"run_"+std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(GetTickCount64()));
    CHECK(std::filesystem::create_directories(root));
    {std::ofstream dll(root/L"dinput8.dll",std::ios::binary);dll<<"abc";}
    const auto files=rf::RuntimeFiles::Load(root/L"dinput8.dll");
    rf::AutomaticTestReport report;rf::TesterSnapshot snapshot{};
    report.Poll(files,"fixture-r1","BlueSentinel,contracts",0,20261029,snapshot);
    std::filesystem::path log;unsigned logs=0;
    for(const auto& f:std::filesystem::directory_iterator(files.logs)){log=f.path();++logs;}
    CHECK(logs==1 && log.extension()==L".txt");
    auto text=Read(log);CHECK(text.find("fixture-r1")!=std::string::npos);
    CHECK(text.find(u8"问题发生时间")!=std::string::npos && text.find(u8"本次执行状态读取不可用")!=std::string::npos);
    CHECK(text.find(u8"正常")!=std::string::npos || text.find(u8"复制")!=std::string::npos);
    const auto size=std::filesystem::file_size(log);
    report.Poll(files,"fixture-r1","BlueSentinel,contracts",29999,20261029,snapshot);
    CHECK(std::filesystem::file_size(log)==size);
    snapshot.execution_available=snapshot.stream_available=snapshot.contract_available=snapshot.receive_available=true;
    snapshot.execution.state=BS_GAME_INSTALLED;snapshot.execution.enabled=1;snapshot.execution.core_seen=17;
    snapshot.contract_read.published=19;snapshot.contract_read.lost_full=3;
    snapshot.copydog_loaded=true;snapshot.copydog_bridge_exported=true;snapshot.receive_file_omitted=7;
    report.Poll(files,"fixture-r1","BlueSentinel,contracts",30000,20261029,snapshot);
    text=Read(log);CHECK(text.find(u8"检查=17")!=std::string::npos && text.find(u8"已发布=19")!=std::string::npos);
    CHECK(text.find(u8"关注判定限频省略=7")!=std::string::npos && text.find(u8"防护启用=1")!=std::string::npos);
    CHECK(text.find("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")!=std::string::npos);
    const auto forms=Count(text,u8"问题发生时间");
    report.Poll(files,"fixture-r1","BlueSentinel,contracts",30001,20261030,snapshot);
    text=Read(log);CHECK(Count(text,u8"问题发生时间")==forms+1);
    
    rf::AutomaticTestReport restarted;restarted.Poll(files,"fixture-r2","BlueSentinel,contracts",1,20261030,snapshot);
    CHECK(Read(log).find("fixture-r2")!=std::string::npos);
    logs=0;for(const auto& f:std::filesystem::directory_iterator(files.logs)){(void)f;++logs;}CHECK(logs==1);
    auto temporarily_unavailable=files;temporarily_unavailable.logs=root/L"temporarily_missing";
    rf::AutomaticTestReport recovering;
    recovering.BeginSession(temporarily_unavailable,"recover-r1","BlueSentinel",20261029);
    recovering.Poll(temporarily_unavailable,"recover-r1","BlueSentinel",0,20261029,snapshot);
    CHECK(std::filesystem::create_directory(temporarily_unavailable.logs));
    recovering.Poll(temporarily_unavailable,"recover-r1","BlueSentinel",29999,20261029,snapshot);
    CHECK(std::filesystem::is_empty(temporarily_unavailable.logs));
    recovering.Poll(temporarily_unavailable,"recover-r1","BlueSentinel",30000,20261029,snapshot);
    std::filesystem::path recovered;
    for(const auto& f:std::filesystem::directory_iterator(temporarily_unavailable.logs))recovered=f.path();
    CHECK(!recovered.empty() && Read(recovered).find("recover-r1")!=std::string::npos);
    CHECK(Read(recovered).find(u8"问题发生时间")!=std::string::npos);
    std::cout<<"single-file automatic test report: "<<checks<<" checks PASS (owned fixture)\n";return 0;
}
}
int wmain(int argc,wchar_t* argv[]){try{if(argc!=2)return 2;return Run(argv[1]);}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
