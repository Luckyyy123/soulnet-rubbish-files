#pragma once
#include "rf/stream_diagnostics.h"
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rf {
namespace stream_log_detail {

struct Line {
    char text[512]{};
    std::size_t used=0;
    bool valid=true;
    void Literal(const char* value) noexcept {
        const auto size=std::strlen(value);
        if(size>sizeof(text)-used){valid=false;return;}
        std::memcpy(text+used,value,size);used+=size;
    }
    void Number(std::uint64_t value) noexcept {
        Literal(" ");
        if(!valid)return;
        const auto result=std::to_chars(text+used,text+sizeof(text),value);
        if(result.ec!=std::errc{}){valid=false;return;}
        used=static_cast<std::size_t>(result.ptr-text);
    }
    std::size_t Finish(char* output,std::size_t capacity) const noexcept {
        if(!output || !capacity)return 0;
        output[0]='\0';
        if(!valid || used>=capacity)return 0;
        std::memcpy(output,text,used);output[used]='\0';return used;
    }
};
}



inline std::size_t FormatStreamStart(char* output,std::size_t capacity) noexcept {
    stream_log_detail::Line line;line.Literal("BS_STREAM_V1 S");
    return line.Finish(output,capacity);
}
inline std::size_t FormatStreamReport(char* output,std::size_t capacity,
    const BsStreamReadReport& read,const BsGameStreamReport& state) noexcept {
    stream_log_detail::Line line;line.Literal("BS_STREAM_V1 R");
    line.Number(read.published);line.Number(read.consumed);
    line.Number(read.lost_full);line.Number(read.lost_busy);
    line.Number(read.count);line.Number(read.pending);line.Number(read.capacity);
    line.Number(read.next_sequence);line.Number(state.missed_entries);line.Number(state.unknown_exits);
    return line.Finish(output,capacity);
}
inline std::size_t FormatStreamEvent(char* output,std::size_t capacity,
    const BsStreamEvent& event) noexcept {
    stream_log_detail::Line line;line.Literal("BS_STREAM_V1 E");
    line.Number(event.sequence);line.Number(event.call_id);line.Number(event.timestamp_ms);
    line.Number(event.observation_epoch);line.Number(event.phase);line.Number(event.origin_reason);
    line.Number(event.input_bytes);line.Number(event.transport_kind);line.Number(event.thread_id);
    line.Number(event.flags);line.Number(event.native_boolean);line.Number(event.reserved);
    return line.Finish(output,capacity);
}
}
