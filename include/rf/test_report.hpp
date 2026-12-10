#pragma once
#include "rf/runtime_files.hpp"
#include "rf/game.h"
#include "rf/stream_diagnostics.h"
#include "rf/message_contracts.h"
#include "rf/receive_events.h"
#include <array>
namespace rf {


struct TesterSnapshot {
    bool execution_available=false,stream_available=false,contract_available=false,receive_available=false;
    bool copydog_loaded=false,copydog_bridge_exported=false;
    BsGameExecutionReport execution{};
    BsGameStreamReport stream{};
    BsStreamReadReport stream_read{};
    BsContractReadReport contract_read{};
    BsReceiveReadReport receive_read{};
    u64 receive_file_omitted=0;
};
class AutomaticTestReport final {
public:
    static constexpr u64 IntervalMs=30000;
    void BeginSession(const RuntimeFiles&,const char* build_id,const char* modules,u32 calendar_day) noexcept;
    bool Due(u64 now_ms,u32 calendar_day) const noexcept;
    void Poll(const RuntimeFiles&,const char* build_id,const char* modules,
        u64 now_ms,u32 calendar_day,const TesterSnapshot&) noexcept;
private:
    u64 last_ms_=0;
    u32 day_=0;
    bool started_=false,header_written_=false;
    std::array<char,65> dll_sha_{};
};
}
