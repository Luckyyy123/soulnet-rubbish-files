#include "rf/diagnostic_trace.hpp"
#include "rf/runtime_files.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
namespace {
unsigned checks=0;
#define CHECK(value) do{++checks;if(!(value)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#value);std::exit(1);}}while(0)
constexpr DWORD Error=0x1234abcd;
void QueueCases() {
    rf::diagnostic::TraceQueue queue;
    SetLastError(Error);CHECK(queue.Push(L"启动\r\n诊断\tlabel",99));CHECK(GetLastError()==Error);
    rf::diagnostic::TraceQueue::Record record{};
    CHECK(queue.Peek(record));CHECK(GetLastError()==Error && record.timestamp_ms==99 && record.sequence==1);
    CHECK(std::string(record.text)==u8"启动  诊断 label");
    CHECK(!queue.Commit(2) && queue.Read().pending==1);CHECK(queue.Commit(1));CHECK(GetLastError()==Error);
    CHECK(!queue.Peek(record) && queue.Read().pending==0);
    for(unsigned i=0;i<1000;++i)CHECK(queue.Push(L"bounded",i)==(i<queue.Capacity));
    const auto full=queue.Read();CHECK(full.seen==1001 && full.published==33 && full.lost_full==968 && full.pending==32);
    for(unsigned i=0;i<queue.Capacity;++i){CHECK(queue.Peek(record));CHECK(record.sequence==i+2);CHECK(queue.Commit(record.sequence));}
    CHECK(queue.Push(std::wstring(4096,L'x').c_str(),0));CHECK(queue.Read().truncated==1);
    CHECK(queue.Peek(record));CHECK(std::string(record.text).size()==256);CHECK(queue.Commit(record.sequence));
    const wchar_t surrogate[]{L'A',0xd800,L'B',0xdc00,L'C',0xd83d,0xde00,0};
    CHECK(queue.Push(surrogate,0));CHECK(queue.Peek(record));
    CHECK(std::string(record.text)=="A\xef\xbf\xbd" "B\xef\xbf\xbd" "C\xf0\x9f\x98\x80");
    CHECK(queue.Commit(record.sequence));CHECK(queue.Push(nullptr,0));CHECK(queue.Peek(record));
    CHECK(!record.text[0]);CHECK(queue.Commit(record.sequence));
    const auto before=GetLastError();rf::diagnostic::Trace(L"global early startup value");CHECK(GetLastError()==before);
    CHECK(rf::diagnostic::early_trace.Peek(record));CHECK(rf::diagnostic::early_trace.Commit(record.sequence));
}
void ConcurrentCases() {
    rf::diagnostic::TraceQueue queue;std::vector<std::thread> threads;
    for(unsigned thread=0;thread<4;++thread)threads.emplace_back([&](){for(unsigned i=0;i<10000;++i)queue.Push(L"thread-owned constant",i);});
    for(auto& thread:threads)thread.join();
    const auto stats=queue.Read();const auto saturated=(std::numeric_limits<rf::diagnostic::Count>::max)();
    CHECK((stats.seen==40000 || stats.seen==saturated) && stats.pending==32 && stats.published==32);
    if(stats.seen!=saturated && stats.lost_full!=saturated && stats.lost_busy!=saturated)
        CHECK(stats.published+stats.lost_full+stats.lost_busy==stats.seen);
    else CHECK(stats.seen==saturated || stats.lost_full==saturated || stats.lost_busy==saturated);
}
void RetryCases() {
    rf::diagnostic::TraceQueue queue;rf::diagnostic::TraceDrain drain;
    CHECK(queue.Push(L"retain until file recovers",10));unsigned attempts=0;
    SetLastError(Error);
    drain.Poll(queue,1000,[&](const char*) noexcept {++attempts;return false;});
    CHECK(attempts==1 && queue.Read().pending==1 && GetLastError()==Error);
    drain.Poll(queue,1999,[&](const char*) noexcept {++attempts;return false;});CHECK(attempts==1);
    std::vector<std::string> written;
    drain.Poll(queue,2000,[&](const char* text){written.emplace_back(text);return true;});
    CHECK(queue.Read().pending==0 && written.size()==2);
    CHECK(written[0].find("retain until file recovers")!=std::string::npos && written[1].find("BS_DIAGNOSTIC_FILE_V1 debugger_output=0")!=std::string::npos);
    drain.Poll(queue,3000,[&](const char* text){written.emplace_back(text);return true;});CHECK(written.size()==2);
    for(unsigned i=0;i<32;++i)CHECK(queue.Push(L"batch limit",i));
    drain.Poll(queue,4000,[&](const char* text){written.emplace_back(text);return true;});CHECK(queue.Read().pending==24 && written.size()==10);
}
BsReceiveEvent Event(u64 sequence,u32 decision) {
    BsReceiveEvent result{};result.sequence=sequence;result.stage=BS_RECEIVE_NATIVE_CONSUME;
    result.decision=decision;result.message=0x31;return result;
}
void ReceiveFileCases() {
    rf::diagnostic::ReceiveFileSamples samples;std::vector<std::string> lines;
    const auto sink=[&](const char* text){lines.emplace_back(text);return true;};
    std::array<BsReceiveEvent,64> routine{};
    for(unsigned i=0;i<routine.size();++i)routine[i]=Event(i+1,BS_UNCOVERED);
    SetLastError(Error);samples.Poll(routine.data(),64,100,sink);
    CHECK(GetLastError()==Error && lines.size()==8 && samples.Read().omitted==56);
    const auto important=Event(999,BS_DROP);samples.Poll(&important,1,100,sink);
    CHECK(lines.size()==9 && lines.back().find("seq=999")!=std::string::npos && samples.Read().pending==0);
    rf::diagnostic::ReceiveFileSamples critical;
    std::array<BsReceiveEvent,64> burst{};for(unsigned i=0;i<burst.size();++i)burst[i]=Event(i,BS_MODIFY);
    unsigned writes=0;
    const auto count=[&](const char*) noexcept {++writes;return true;};
    critical.Poll(burst.data(),64,1000,count);CHECK(writes==16 && critical.Read().pending==48);
    critical.Poll(burst.data(),32,1000,count);CHECK(writes==16 && critical.Read().pending==64 && critical.Read().critical_lost==16);
    CHECK(critical.Read().omitted==0); 
    for(u64 now=2000;now<=5000;now+=1000)critical.Poll(nullptr,0,now,count);
    CHECK(writes==80 && critical.Read().pending==0 && critical.Read().omitted==0 && critical.Read().critical_lost==16);
    rf::diagnostic::ReceiveFileSamples failure;unsigned attempts=0;
    failure.Poll(burst.data(),3,100,[&](const char*) noexcept {++attempts;return false;});
    CHECK(attempts==1 && failure.Read().pending==3 && failure.Read().write_failed==1);
    failure.Poll(nullptr,0,1099,[&](const char*) noexcept {++attempts;return false;});CHECK(attempts==1);
    failure.Poll(nullptr,0,1100,count);CHECK(failure.Read().pending==0 && failure.Read().critical_lost==0);
    failure.Poll(nullptr,65,2100,count);CHECK(failure.Read().pending==0);
}
void SamplingFormatCases() {
    BsDiagnosticSamplingReport report{};report.size=sizeof(report);report.version=1;report.enabled_mask=7;
    u64 number=1;
    for(auto* channel:{&report.receive,&report.contract,&report.stream}) {
        channel->observed=number++;channel->omitted=number++;channel->normal_published=number++;
        channel->priority_published=number++;channel->priority_seen=number++;channel->sampler_busy=number++;channel->journal_failed=number++;
    }
    char output[768]{};CHECK(rf::diagnostic::FormatSamplingReport(output,sizeof(output),report));
    std::istringstream stream(output);std::vector<std::string> tokens;for(std::string token;stream>>token;)tokens.push_back(token);
    CHECK(tokens.size()==27 && tokens[0]=="BS_DIAGNOSTIC_SAMPLING_V1" && tokens[1]=="R" && tokens[2]=="7");
    CHECK(tokens[3]=="1" && tokens[9]=="7" && tokens[10]=="0" && tokens[11]=="8" && tokens[26]=="0");
    CHECK(!rf::diagnostic::FormatSamplingReport(output,4,report));
    report.reserved=1;CHECK(!rf::diagnostic::FormatSamplingReport(output,sizeof(output),report));report.reserved=0;
    report.receive.reserved=1;CHECK(!rf::diagnostic::FormatSamplingReport(output,sizeof(output),report));report.receive.reserved=0;
    report.enabled_mask=8;CHECK(!rf::diagnostic::FormatSamplingReport(output,sizeof(output),report));
    report.enabled_mask=7;
    for(auto* channel:{&report.receive,&report.contract,&report.stream}) {
        channel->observed=~u64{0};channel->omitted=~u64{0};channel->normal_published=~u64{0};
        channel->priority_published=~u64{0};channel->priority_seen=~u64{0};
        channel->sampler_busy=~u64{0};channel->journal_failed=~u64{0};
    }
    CHECK(rf::diagnostic::FormatSamplingReport(output,sizeof(output),report));
    CHECK(std::char_traits<char>::length(output)<800);
}
void RealFileCases() {
    const auto base=std::filesystem::current_path()/(L"diagnostic_trace_fixture_"+std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(GetTickCount64()));
    CHECK(std::filesystem::create_directories(base));
    rf::RuntimeFiles files;files.logs=base/L"Logs";
    rf::diagnostic::TraceQueue queue;rf::diagnostic::TraceDrain drain;
    CHECK(queue.Push(L"early diagnostic survives inaccessible file",0));
    const auto before=rf::diagnostic::ReadFileFailures();const auto queue_before=rf::diagnostic::early_trace.Read();
    SetLastError(Error);
    drain.Poll(queue,1000,[&](const char* message) noexcept {return files.TryEvent(message);});
    CHECK(GetLastError()==Error && queue.Read().pending==1);
    const auto failed=rf::diagnostic::ReadFileFailures();CHECK(failed.counts[1]==before.counts[1]+1);
    CHECK(rf::diagnostic::early_trace.Read().seen==queue_before.seen);
    CHECK(std::filesystem::create_directories(files.logs));
    drain.Poll(queue,2000,[&](const char* message) noexcept {return files.TryEvent(message);});CHECK(queue.Read().pending==0);
    std::filesystem::path log;unsigned count=0;
    for(const auto& item:std::filesystem::directory_iterator(files.logs)){log=item.path();++count;}
    CHECK(count==1 && log.extension()==L".txt");
    std::ifstream input(log,std::ios::binary);const std::string text{std::istreambuf_iterator<char>(input),{}};
    CHECK(text.find("early diagnostic survives inaccessible file")!=std::string::npos);
    CHECK(text.find("BS_DIAGNOSTIC_FILE_V1 debugger_output=0")!=std::string::npos);
    input.close();
    const auto lock=CreateFileW(log.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    CHECK(lock!=INVALID_HANDLE_VALUE);SetLastError(Error);CHECK(!files.TryEvent("must retry later"));CHECK(GetLastError()==Error);CloseHandle(lock);
    CHECK(files.TryEvent("file recovery succeeds") && GetLastError()==Error);
    
}
}
int main() {
    QueueCases();ConcurrentCases();RetryCases();ReceiveFileCases();SamplingFormatCases();RealFileCases();
    std::printf("diagnostic file sink: %u checks PASS; bounded early queue, critical retry, real file recovery, debugger-free path\n",checks);
}
