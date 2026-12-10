#include "rf/receive_event_journal.h"
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <thread>
#include <vector>

namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL receive sampling line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
BsReceiveEvent Event(u32 decision=BS_UNCOVERED) {
    BsReceiveEvent event{};event.timestamp_ms=1000;event.stage=BS_RECEIVE_NATIVE_CONSUME;
    event.decision=decision;event.message=0x31;event.input_bytes=32;event.output_bytes=32;
    event.return_value=32;event.flags=7;return event;
}
BsReceiveReadReport ReadReport() {BsReceiveReadReport value{};value.size=sizeof(value);value.version=1;return value;}
void Conservation(rf::ReceiveDiagnosticSampler& sampler,rf::ReceiveEventJournal& journal) {
    const auto value=sampler.Snapshot();auto report=ReadReport();CHECK(journal.Read(nullptr,0,report));
    CHECK(!value.reserved);
    CHECK(value.observed==value.omitted+value.sampler_busy+value.journal_failed+value.normal_published+value.priority_published);
    CHECK(report.published==value.normal_published+value.priority_published);
    CHECK(report.lost_full+report.lost_busy==value.journal_failed);
}
void MillionZeroExtents() {
    rf::ReceiveDiagnosticSampler sampler;rf::ReceiveEventJournal journal;
    auto event=Event(BS_RECEIVE_NO_DELIVERY);event.input_bytes=0;event.output_bytes=0;event.return_value=0;
    SetLastError(0x72ca1234);
    for(unsigned i=0;i<1000000;++i)CHECK(!sampler.Publish(journal,event));
    CHECK(GetLastError()==0x72ca1234);
    const auto value=sampler.Snapshot();CHECK(value.observed==1000000 && value.omitted==1000000);
    CHECK(!value.priority_seen && !value.normal_published && !value.priority_published && !value.journal_failed && !value.sampler_busy);
    auto report=ReadReport();CHECK(journal.Read(nullptr,0,report) && !report.pending && !report.lost_full && !report.lost_busy);
    Conservation(sampler,journal);
}
void KeysAndBudget() {
    rf::ReceiveDiagnosticSampler sampler;rf::ReceiveEventJournal journal;
    auto event=Event();
    CHECK(sampler.Publish(journal,event));
    event.timestamp_ms=1100;CHECK(!sampler.Publish(journal,event)); 
    event.channel=1;CHECK(sampler.Publish(journal,event));
    event.stage=BS_RECEIVE_NATIVE_RAW;CHECK(sampler.Publish(journal,event));
    event.message=0x40;CHECK(sampler.Publish(journal,event));
    event.decision=BS_ALLOW;CHECK(sampler.Publish(journal,event));
    for(u32 i=0;i<10;++i){event.message=i;const bool selected=sampler.Publish(journal,event);CHECK(selected==(i<4));}
    event.timestamp_ms=2000;event.message=0x31;event.channel=0;event.stage=BS_RECEIVE_NATIVE_CONSUME;event.decision=BS_UNCOVERED;
    CHECK(sampler.Publish(journal,event));
    event.timestamp_ms=(std::numeric_limits<u64>::max)();event.message=0xffff;event.channel=0xffffffffu;
    CHECK(!sampler.Publish(journal,event));
    Conservation(sampler,journal);
}
void FloodCannotConsumePriorityReserve() {
    rf::ReceiveDiagnosticSampler sampler;rf::ReceiveEventJournal journal;
    auto event=Event();
    for(u32 i=0;i<512;++i) {
        event.timestamp_ms=1000+(i/8)*100;event.message=i%79;event.channel=(i/79)%9;
        CHECK(sampler.Publish(journal,event)==(i<128));
    }
    auto report=ReadReport();CHECK(journal.Read(nullptr,0,report) && report.pending==128 && !report.lost_full);
    const auto normal=sampler.Snapshot();CHECK(normal.normal_published==128 && normal.omitted==384 && !normal.journal_failed);
    for(u32 i=0;i<128;++i){event.decision=i%3==0?BS_DROP:(i%3==1?BS_MODIFY:BS_ERROR);CHECK(sampler.Publish(journal,event));}
    event.decision=BS_ERROR;CHECK(!sampler.Publish(journal,event));
    CHECK(journal.Read(nullptr,0,report) && report.pending==256 && report.lost_full==1);
    std::array<BsReceiveEvent,256> output{};CHECK(journal.Read(output.data(),256,report) && report.count==256);
    for(u32 i=0;i<256;++i) {
        CHECK(output[i].sequence==i+1);
        CHECK(i<128?output[i].decision==BS_UNCOVERED:
            (output[i].decision==BS_DROP || output[i].decision==BS_MODIFY || output[i].decision==BS_ERROR));
    }
    Conservation(sampler,journal);
}
void OutOfOrderArrivalCannotRefillBudget() {
    rf::ReceiveDiagnosticSampler sampler;rf::ReceiveEventJournal journal;auto event=Event();
    event.timestamp_ms=2000;CHECK(sampler.Publish(journal,event));
    event.timestamp_ms=1000;CHECK(!sampler.Publish(journal,event)); 
    for(u32 i=0;i<32;++i){event.message=i;CHECK(!sampler.Publish(journal,event));} 
    event.timestamp_ms=2000;
    for(u32 i=0;i<32;++i){event.message=i;CHECK(sampler.Publish(journal,event)==(i<7));}
    const auto value=sampler.Snapshot();CHECK(value.normal_published==8 && !value.journal_failed && !value.sampler_busy);
    Conservation(sampler,journal);
}
void RealBusyAndUnexpectedMetadata() {
    rf::ReceiveDiagnosticSampler sampler;rf::ReceiveEventJournal journal;auto event=Event(BS_DROP);
    CHECK(journal.TryHoldForTest());SetLastError(0x7239);
    CHECK(!sampler.Publish(journal,event) && GetLastError()==0x7239);
    journal.ReleaseForTest();
    auto report=ReadReport();CHECK(journal.Read(nullptr,0,report) && report.lost_busy==1 && !report.pending);
    const auto lost=sampler.Snapshot();CHECK(lost.priority_seen==1 && lost.journal_failed==1 && !lost.omitted);
    event.stage=0;event.decision=BS_ALLOW;CHECK(sampler.Publish(journal,event));
    event.stage=BS_RECEIVE_NATIVE_RAW;event.decision=999;CHECK(sampler.Publish(journal,event));
    Conservation(sampler,journal);
}
void ConcurrentBudget() {
    rf::ReceiveDiagnosticSampler sampler;rf::ReceiveEventJournal journal;
    constexpr u32 Threads=8,PerThread=20000;
    std::vector<std::thread> workers;
    for(u32 thread=0;thread<Threads;++thread)workers.emplace_back([&,thread]{
        auto event=Event();event.channel=thread;
        for(u32 i=0;i<PerThread;++i){event.message=i%79;(void)sampler.Publish(journal,event);}
    });
    for(auto& worker:workers)worker.join();
    const auto sample=sampler.Snapshot();CHECK(sample.observed==u64{Threads}*PerThread);
    CHECK(sample.normal_published<=rf::ReceiveDiagnosticSampler::SamplesPerWindow && !sample.priority_seen && !sample.priority_published);
    CHECK(sample.omitted>159000);
    Conservation(sampler,journal);
}
void ActualProducerAndLegacyFifo() {
    auto& journal=rf::SharedReceiveEvents();auto report=ReadReport();std::array<BsReceiveEvent,256> output{};
    CHECK(journal.Read(output.data(),256,report) && !report.pending);
    const auto before=rf::ReadReceiveSampling();
    SetLastError(0x72f1);
    rf::PublishReceiveEvent(BS_RECEIVE_NATIVE_CONSUME,BS_RECEIVE_NO_DELIVERY,0,0,99,0,0,6,0);
    CHECK(GetLastError()==0x72f1);
    CHECK(journal.Read(output.data(),256,report) && !report.count);
    const auto after=rf::ReadReceiveSampling();CHECK(after.observed==before.observed+1 && after.omitted==before.omitted+1);
    rf::PublishReceiveEvent(BS_RECEIVE_NATIVE_CONSUME,BS_DROP,0x3f,0,99,32,0,7,0);
    CHECK(GetLastError()==0x72f1);
    CHECK(journal.Read(output.data(),256,report) && report.count==1 && output[0].decision==BS_DROP);
    CHECK(output[0].input_bytes==32 && output[0].output_bytes==0 && output[0].thread_id==GetCurrentThreadId());
    rf::ReceiveEventJournal legacy;auto event=Event();
    for(u32 i=0;i<256;++i)CHECK(legacy.Publish(event));
    CHECK(!legacy.Publish(event));CHECK(legacy.Read(nullptr,0,report) && report.pending==256 && report.lost_full==1);
}
}
int main() {
    MillionZeroExtents();KeysAndBudget();FloodCannotConsumePriorityReserve();OutOfOrderArrivalCannotRefillBudget();RealBusyAndUnexpectedMetadata();ConcurrentBudget();ActualProducerAndLegacyFifo();
    std::printf("receive production sampling: %u checks PASS; million zero-extent observations, priority reserve, actual loss and concurrency (no game)\n",checks);
}
