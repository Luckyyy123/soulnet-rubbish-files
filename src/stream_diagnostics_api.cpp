#define BS_BUILD_DLL
#include "rf/stream_diagnostics.hpp"
#include "rf/receive_event_journal.h"
#include <cstddef>
#include <cstdint>

namespace {
bool Overlap(const void* a,std::size_t n,const void* b,std::size_t m) noexcept {
    if(!n || !m)return false;
    const auto x=reinterpret_cast<std::uintptr_t>(a),y=reinterpret_cast<std::uintptr_t>(b);
    return x<=y?y-x<n:x-y<m;
}
}

int BsGameReadStream(BsGameStreamReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    BsGameStreamReport fresh{};fresh.size=sizeof(fresh);fresh.version=1;
    fresh.status=rf::GameReceiveEventReadPreflight();
    if(fresh.status==BS_RECEIVE_READ_OK && !rf::SharedStreamDiagnostics().Snapshot(fresh))
        fresh.status=BS_RECEIVE_READ_BUSY;
    *out=fresh;return 1;
}
int BsReadStreamEvents(BsStreamEvent* events,u32 capacity,BsStreamReadReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1 || capacity>BS_STREAM_EVENT_CAPACITY ||
        (capacity && !events) || Overlap(events,static_cast<std::size_t>(capacity)*sizeof(*events),out,sizeof(*out)))return 0;
    BsStreamReadReport fresh{};fresh.size=sizeof(fresh);fresh.version=1;
    fresh.status=rf::GameReceiveEventReadPreflight();
    if(fresh.status==BS_RECEIVE_READ_OK && !rf::SharedStreamDiagnostics().Read(events,capacity,fresh))
        fresh.status=BS_RECEIVE_READ_BUSY;
    *out=fresh;return 1;
}
