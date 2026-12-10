
#define BS_BUILD_DLL
#include "rf/receive_event_journal.h"
#include <cstddef>
#include <cstdint>

static_assert(offsetof(BsReceiveEvent, stage) == 24 && offsetof(BsReceiveEvent, return_value) == 60,
    "Receive event field offsets must remain stable");
static_assert(offsetof(BsReceiveReadReport, published) == 16 && offsetof(BsReceiveReadReport, next_sequence) == 56,
    "Receive report field offsets must remain stable");
namespace {
bool Overlap(const void* a, std::size_t a_size, const void* b, std::size_t b_size) noexcept {
    if (!a_size || !b_size) return false;
    const auto x = reinterpret_cast<std::uintptr_t>(a), y = reinterpret_cast<std::uintptr_t>(b);
    return x <= y ? y - x < a_size : x - y < b_size;
}
}

int BsReadReceiveEvents(BsReceiveEvent* events, u32 capacity, BsReceiveReadReport* output) {
    
    if (!output || output->size != sizeof(*output) || output->version != 1 ||
        capacity > rf::ReceiveEventJournal::Capacity || (capacity && !events) ||
        Overlap(events, static_cast<std::size_t>(capacity) * sizeof(*events), output, sizeof(*output))) return 0;
    BsReceiveReadReport report{}; report.size = sizeof(report); report.version = 1;
#ifdef BS_WITH_GAME_ADAPTER
    report.status = rf::GameReceiveEventReadPreflight();
    
    if (report.status != BS_RECEIVE_READ_OK) { *output = report; return 1; }
#endif
    if (!rf::SharedReceiveEvents().Read(events, capacity, report)) report.status = BS_RECEIVE_READ_BUSY;
    *output = report; return 1;
}

#include "rf/native_trace.h"

int BsReadNativeTrace(BsNativeTrace* events,u32 capacity,BsNativeTraceReport* output) {
    if(!output || output->size!=sizeof(*output) || output->version!=1 || capacity>1024 ||
       (capacity && !events) || Overlap(events,static_cast<std::size_t>(capacity)*sizeof(*events),output,sizeof(*output)))return 0;
    BsNativeTraceReport report{};report.size=sizeof(report);report.version=1;
#ifdef BS_WITH_GAME_ADAPTER
    report.status=rf::GameReceiveEventReadPreflight();
    if(report.status!=BS_RECEIVE_READ_OK){*output=report;return 1;}
#endif
    if(!rf::ReadNativeTrace(events,capacity,report))report.status=BS_RECEIVE_READ_BUSY;
    *output=report;return 1;
}
