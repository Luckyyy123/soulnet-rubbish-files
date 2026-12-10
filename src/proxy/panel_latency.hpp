#pragma once
#include "rf/passive_latency.hpp"
#include "rf/game_overlay.hpp"
#include <Windows.h>
#include <evntrace.h>
#include <evntcons.h>
namespace rf::latency {

using Peers=std::array<Peer,Estimator::Capacity>;
class PanelMonitor {
public:
    PanelMonitor()=default;
    PanelMonitor(const PanelMonitor&)=delete;
    ~PanelMonitor();
    void Update(const BsUiSnapshot&,bool,overlay::Details&) noexcept;
    void SetPeers(const Peers&) noexcept;
    Reading Read(const Peer&) noexcept;
private:
    static void WINAPI OnEvent(EVENT_RECORD*) noexcept;
    static DWORD WINAPI Consume(void*) noexcept;
    bool Start() noexcept;
    void Stop() noexcept;
    Estimator estimator_{};
    SRWLOCK lock_=SRWLOCK_INIT;
    Peers peers_{};
    std::array<Tick,Estimator::Capacity> joined_{};
    TRACEHANDLE session_=0,reader_=INVALID_PROCESSTRACE_HANDLE;
    HANDLE thread_=nullptr,owner_=nullptr;
    DWORD game_pid_=GetCurrentProcessId(),steam_pid_=0;
    ULONGLONG retry_=0,idle_=0,next_query_=0;
    u64 epoch_=0;
    Peers endpoints_{};
};
}
