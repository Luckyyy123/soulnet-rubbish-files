#include "rf/native_trace.h"

#include "rf/receive_event_journal.h"
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <thread>
#include <vector>

namespace {
unsigned checks=0;
[[noreturn]] void Fail(const char* label) { std::fprintf(stderr,"FAIL receive_events: %s\n",label); ExitProcess(1); }
#define CHECK(x) do { ++checks; if(!(x)) Fail(#x); } while(0)
BsReceiveReadReport Report() { BsReceiveReadReport r{}; r.size=sizeof(r); r.version=1; return r; }
BsReceiveEvent Event(u32 value) {
    BsReceiveEvent e{}; e.sequence=999; e.timestamp_ms=1234; e.session_epoch=3;
    e.stage=BS_RECEIVE_INSPECT; e.decision=BS_ALLOW; e.message=value;
    e.channel=2; e.buffer_capacity=32; e.input_bytes=4; e.output_bytes=4;
    e.flags=7; e.thread_id=11; e.return_value=BS_ALLOW; return e;
}
void FifoAndLoss() {
    rf::ReceiveEventJournal journal;
    auto r=Report();
    CHECK(journal.Read(nullptr,0,r) && r.published==0 && r.pending==0 && r.next_sequence==1);
    for(u32 i=0;i<256;++i) CHECK(journal.Publish(Event(i)));
    CHECK(!journal.Publish(Event(999)));
    CHECK(journal.Read(nullptr,0,r) && r.pending==256 && r.lost_full==1 && r.published==256);
    std::array<BsReceiveEvent,256> out{};
    CHECK(journal.Read(out.data(),17,r) && r.count==17 && r.pending==239 && r.consumed==17);
    for(u32 i=0;i<17;++i) CHECK(out[i].sequence==i+1 && out[i].message==i && out[i].timestamp_ms==1234);
    for(u32 i=0;i<17;++i) CHECK(journal.Publish(Event(256+i)));
    CHECK(journal.Read(out.data(),256,r) && r.count==256 && r.pending==0 && r.consumed==273);
    for(u32 i=0;i<256;++i) CHECK(out[i].sequence==i+18 && out[i].message==i+17);
    CHECK(r.published==273 && r.next_sequence==274 && r.lost_busy==0 && r.lost_full==1);
    CHECK(journal.TryHoldForTest());
    CHECK(!journal.Publish(Event(555)));
    auto unchanged=r;
    CHECK(!journal.Read(out.data(),1,r) && std::memcmp(&r,&unchanged,sizeof(r))==0);
    journal.ReleaseForTest();
    CHECK(journal.Read(nullptr,0,r) && r.lost_busy==1 && r.published==273 && r.pending==0);
    CHECK(!journal.Read(nullptr,1,r) && !journal.Read(out.data(),257,r));
}
void Concurrent() {
    rf::ReceiveEventJournal journal;
    constexpr unsigned Threads=8, PerThread=3000;
    std::atomic<unsigned> running{Threads},accepted{0};
    std::vector<std::thread> threads;
    for(unsigned t=0;t<Threads;++t) threads.emplace_back([&,t]{
        for(unsigned i=0;i<PerThread;++i) {
            auto e=Event(t*PerThread+i); e.thread_id=t+1;
            if(journal.Publish(e)) accepted.fetch_add(1,std::memory_order_relaxed);
        }
        running.fetch_sub(1,std::memory_order_release);
    });
    u64 sequence=0,consumed=0;
    std::array<BsReceiveEvent,64> out{};
    auto r=Report();
    for(;;) {
        const bool producers_done=!running.load(std::memory_order_acquire);
        if(!journal.Read(out.data(),64,r)) { SwitchToThread(); continue; }
        for(u32 i=0;i<r.count;++i) {
            CHECK(out[i].sequence==++sequence);
            CHECK(out[i].thread_id>=1 && out[i].thread_id<=Threads);
            CHECK(out[i].message/PerThread==out[i].thread_id-1 && out[i].flags==7);
        }
        consumed+=r.count;
        if(producers_done && !r.pending) break;
    }
    for(auto& thread:threads) thread.join();
    CHECK(journal.Read(nullptr,0,r));
    CHECK(consumed==accepted.load() && consumed==r.published && r.consumed==r.published);
    CHECK(r.published+r.lost_full+r.lost_busy==Threads*PerThread);
    CHECK(r.pending==0 && r.next_sequence==r.published+1);
}
void Metadata() {
    auto& journal=rf::SharedReceiveEvents();
    SetLastError(0x1234ABCD);
    rf::PublishReceiveEvent(BS_RECEIVE_NATIVE_RAW,BS_RECEIVE_CONTINUE,0,7,99,0,0,0,1);
    CHECK(GetLastError()==0x1234ABCD);
    BsReceiveEvent e{}; auto r=Report();
    CHECK(journal.Read(&e,1,r) && r.count==1);
    CHECK(e.sequence==1 && e.thread_id==GetCurrentThreadId() && e.timestamp_ms<=GetTickCount64());
    CHECK(e.stage==BS_RECEIVE_NATIVE_RAW && e.decision==BS_RECEIVE_CONTINUE && e.flags==0 && e.return_value==1);
    CHECK(e.buffer_capacity==99 && e.channel==7 && !e.session_epoch);
    CHECK(std::wcscmp(rf::ReceiveEventStageName(999),L"unknown-stage")==0);
    CHECK(std::wcscmp(rf::ReceiveEventDecisionName(999),L"unknown-decision")==0);
    CHECK(std::wcscmp(rf::ReceiveEventDecisionName(BS_RECEIVE_CONTINUE),L"continue")==0);
}
}
void NativeTraceContracts() {
    BsNativeTraceReport report{};BsNativeTrace events[4]{};
    SetLastError(0x51AB);
    int manager=0,identity=0;
    const auto call=rf::PublishNativeTrace(2,1,0,&manager,&identity,7);
    CHECK(GetLastError()==0x51AB && call!=0);
    rf::PublishNativeTrace(2,2,call,&manager,&identity,7);
    CHECK(rf::ReadNativeTrace(events,4,report) && report.count==2 && !report.lost);
    CHECK(events[0].phase==1 && events[1].phase==2 && events[0].call_id==events[1].call_id);
    CHECK(events[0].manager==reinterpret_cast<u64>(&manager) && events[0].identity==reinterpret_cast<u64>(&identity));
    CHECK(events[0].thread_id==GetCurrentThreadId() && events[0].mutation==1 && events[1].mutation==1);
    const auto consume=rf::PublishNativeTrace(1,1,0,&manager,&identity,7,1,40);
    rf::PublishNativeTrace(1,3,consume,&manager,&identity,8,1,40);
    CHECK(rf::ReadNativeTrace(events,4,report) && report.count==1);
    CHECK(events[0].phase==3 && events[0].route==8 && events[0].mutation==1);
    CHECK(!rf::ReadNativeTrace(nullptr,1,report));
    CHECK(!rf::ReadNativeTrace(events,1025,report));
    for(u32 i=0;i<100000;++i){const auto id=rf::PublishNativeTrace(1,1,0,nullptr,nullptr,9);
        rf::PublishNativeTrace(1,2,id,nullptr,nullptr,9);}
    CHECK(rf::ReadNativeTrace(events,4,report) && report.count==1 && !report.lost);
    CHECK(events[0].kind==5 && events[0].phase==4 && events[0].call_id==100000);
    for(u32 i=0;i<1000;++i)rf::PublishNativeTrace(1,2,1,nullptr,nullptr,9,1,40,40,40);
    CHECK(rf::ReadNativeTrace(nullptr,0,report) && report.pending==896 && report.lost==104);
    for(u32 i=0;i<128;++i)rf::PublishNativeTrace(2,1,0,nullptr,nullptr,9);
    CHECK(rf::ReadNativeTrace(nullptr,0,report) && report.pending==1024 && report.lost==104);
    while(report.pending)CHECK(rf::ReadNativeTrace(events,4,report));
    for(u32 i=0;i<1027;++i)rf::PublishNativeTrace(2,1,0,nullptr,nullptr,9);
    CHECK(rf::ReadNativeTrace(nullptr,0,report) && report.pending==1024 && report.lost==107);
    u32 drained=0;
    do {CHECK(rf::ReadNativeTrace(events,4,report));drained+=report.count;}while(report.pending);
    CHECK(drained==1024);
}

void NativeActivityContracts() {
    std::atomic<unsigned> stage{0};
    std::thread receive([&]{
        rf::NativeTraceActivityEnter(1);
        stage.store(1,std::memory_order_release);
        while(stage.load(std::memory_order_acquire)<2)SwitchToThread();
        rf::NativeTraceActivityLeave(1);
        rf::NativeTraceActivityEnter(1);
        rf::NativeTraceActivityLeave(1);
        stage.store(3,std::memory_order_release);
    });
    while(stage.load(std::memory_order_acquire)<1)SwitchToThread();
    SetLastError(0x71AB);
    rf::NativeTraceActivityEnter(3);
    CHECK(GetLastError()==0x71AB);
    stage.store(2,std::memory_order_release);
    while(stage.load(std::memory_order_acquire)<3)SwitchToThread();
    rf::NativeTraceActivityLeave(3);
    CHECK(GetLastError()==0x71AB);
    receive.join();
    BsNativeTrace events[4]{};BsNativeTraceReport report{};
    CHECK(rf::ReadNativeTrace(events,4,report) && report.count==1);
    CHECK(events[0].kind==6 && events[0].phase==4 && events[0].call_id==1);
    CHECK(events[0].manager==1 && events[0].identity==1);
    rf::NativeTraceActivityEnter(1);rf::NativeTraceActivityLeave(1);
    rf::NativeTraceActivityEnter(2);rf::NativeTraceActivityLeave(2);
    CHECK(rf::ReadNativeTrace(events,4,report) && report.count==1);
    CHECK(events[0].kind==6 && events[0].call_id==1 && !events[0].manager && !events[0].identity);
    CHECK(rf::ReadNativeTrace(events,4,report) && report.count==0);
}
int main() {
    FifoAndLoss(); Concurrent(); Metadata(); NativeTraceContracts(); NativeActivityContracts();
    std::printf("{\"suite\":\"receive_event_journal\",\"result\":\"PASS\",\"checks\":%u,\"concurrent_attempts\":24000,\"game_accessed\":false}\n",checks);
}
