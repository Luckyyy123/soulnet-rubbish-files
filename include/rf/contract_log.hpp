#pragma once
#include "rf/message_contracts.h"
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace rf {
namespace contract_log_detail {
struct Line {
    char data[512]{};std::size_t used=0;bool valid=true;
    void Text(const char* s) noexcept {const auto n=std::strlen(s);if(n>sizeof(data)-used){valid=false;return;}std::memcpy(data+used,s,n);used+=n;}
    void Number(u64 value) noexcept {Text(" ");if(!valid)return;const auto r=std::to_chars(data+used,data+sizeof(data),value);if(r.ec!=std::errc{}){valid=false;return;}used=static_cast<std::size_t>(r.ptr-data);}
    std::size_t Finish(char* out,std::size_t capacity) const noexcept {if(!out||!capacity)return 0;out[0]=0;if(!valid||used>=capacity)return 0;std::memcpy(out,data,used);out[used]=0;return used;}
};
}


inline std::size_t FormatContractStart(char* out,std::size_t capacity) noexcept {contract_log_detail::Line l;l.Text("BS_CONTRACT_V1 S");return l.Finish(out,capacity);}
inline std::size_t FormatContractReport(char* out,std::size_t capacity,const BsContractReadReport& r) noexcept {
    contract_log_detail::Line l;l.Text("BS_CONTRACT_V1 R");l.Number(r.published);l.Number(r.consumed);l.Number(r.lost_full);l.Number(r.lost_busy);l.Number(r.count);l.Number(r.pending);l.Number(r.capacity);l.Number(r.next_sequence);return l.Finish(out,capacity);
}
inline std::size_t FormatContractEvent(char* out,std::size_t capacity,const BsContractEvent& e) noexcept {
    contract_log_detail::Line l;l.Text("BS_CONTRACT_V1 E");l.Number(e.sequence);l.Number(e.timestamp_ms);l.Number(e.message);l.Number(e.input_bytes);l.Number(e.decision);l.Number(e.reason);l.Number(e.checks);l.Number(e.passed);l.Number(e.missing_facts);l.Number(e.flags);l.Number(e.available_facts);l.Number(e.format_status);l.Number(e.contract_revision);l.Number(e.reserved);return l.Finish(out,capacity);
}
}
