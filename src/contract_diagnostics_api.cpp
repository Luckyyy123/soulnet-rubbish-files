#define BS_BUILD_DLL
#include "rf/contract_journal.hpp"
#include "rf/message_contracts.hpp"
#include "rf/receive_event_journal.h"
#include <cstddef>
#include <cstdint>
namespace {
bool Overlap(const void* a,std::size_t bytes,const void* b,std::size_t other_bytes) noexcept {
    if(!bytes || !other_bytes)return false;
    const auto x=reinterpret_cast<std::uintptr_t>(a),y=reinterpret_cast<std::uintptr_t>(b);
    return x<=y?y-x<bytes:x-y<other_bytes;
}
}
int BsGetMessageContract(u32 message,BsMessageContract* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    const auto* contract=rf::FindMessageContract(message);
    if(!contract)return 0;
    *out=*contract;return 1;
}

int BsReadContractEvents(BsContractEvent* events,u32 capacity,BsContractReadReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1 || capacity>BS_CONTRACT_EVENT_CAPACITY ||
        (capacity && !events) || Overlap(events,static_cast<std::size_t>(capacity)*sizeof(*events),out,sizeof(*out)))return 0;
    BsContractReadReport report{};report.size=sizeof(report);report.version=1;
    report.status=rf::GameReceiveEventReadPreflight();
    if(report.status==BS_RECEIVE_READ_OK && !rf::SharedContractJournal().Read(events,capacity,report))report.status=BS_RECEIVE_READ_BUSY;
    *out=report;return 1;
}
