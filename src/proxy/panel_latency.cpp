
#include "panel_latency.hpp"
#include "../native_image_guard.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
namespace rf::latency {
namespace {
constexpr GUID Network={0x7dd42a49,0x5329,0x4832,{0x8d,0xfd,0x43,0xd9,0x79,0x15,0x3a,0x88}};
constexpr GUID SessionId={0x9e698309,0x9ac0,0x4de5,{0x89,0x52,0x55,0x9b,0x00,0xfc,0x91,0xad}};
constexpr wchar_t SessionName[]=L"rf.PlayerPanel.PassiveRTT";
struct Properties {
    EVENT_TRACE_PROPERTIES data{};
    wchar_t name[128]{};
    Properties() noexcept {
        data.Wnode.BufferSize=sizeof(*this);data.Wnode.Guid=SessionId;
        data.Wnode.ClientContext=1;data.Wnode.Flags=WNODE_FLAG_TRACED_GUID;
        data.LogFileMode=EVENT_TRACE_REAL_TIME_MODE;data.FlushTimer=1;
        data.LoggerNameOffset=offsetof(Properties,name);
    }
};
Tick NowUs() noexcept {
    FILETIME t{};GetSystemTimePreciseAsFileTime(&t);
    return ((static_cast<Tick>(t.dwHighDateTime)<<32)|t.dwLowDateTime)/10;
}
bool Same(const Peer& a,const Peer& b) noexcept {
    return a.identity==b.identity && a.generation==b.generation && a.address==b.address && a.port==b.port;
}

bool QueryPeer(HMODULE steam,Peer& peer) noexcept {
    struct State {unsigned char active,connecting,error,relay;int bytes,packets;unsigned ip;unsigned short port;};
    static_assert(offsetof(State,ip)==12 && offsetof(State,port)==16);
    using Getter=void*(*)();using Query=bool(*)(void*,u64,State*);
    __try {
        const auto get=native_guard::steam_export<Getter>(steam,"SteamNetworking");
        void* service=get?get():nullptr;if(!service)return false;
        const auto query=native_guard::steam_method<Query>(service,6*sizeof(void*));
        State state{};
        if(!query || !query(service,peer.identity,&state) ||
           (!state.active && !state.connecting) || state.relay || !state.ip || !state.port)return false;
        peer.address=Estimator::SteamIpToEvent(state.ip);peer.port=state.port;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
}
PanelMonitor::~PanelMonitor(){Stop();}
DWORD WINAPI PanelMonitor::Consume(void* context) noexcept {
    auto& self=*static_cast<PanelMonitor*>(context);
    ProcessTrace(&self.reader_,1,nullptr,nullptr);return 0;
}
bool PanelMonitor::Start() noexcept {
    owner_=CreateMutexW(nullptr,FALSE,L"Global\\rf.PlayerPanel.PassiveRTT.Owner");
    if(!owner_)return false;
    const DWORD wait=WaitForSingleObject(owner_,0);
    if(wait!=WAIT_OBJECT_0 && wait!=WAIT_ABANDONED){CloseHandle(owner_);owner_=nullptr;return false;}
    Properties props;
    ULONG error=StartTraceW(&session_,SessionName,&props.data);
    if(error==ERROR_ALREADY_EXISTS) {
        
        Properties old;
        if(ControlTraceW(0,SessionName,&old.data,EVENT_TRACE_CONTROL_QUERY)==ERROR_SUCCESS &&
           IsEqualGUID(old.data.Wnode.Guid,SessionId) &&
           ControlTraceW(0,SessionName,&old.data,EVENT_TRACE_CONTROL_STOP)==ERROR_SUCCESS) {
            Properties fresh;error=StartTraceW(&session_,SessionName,&fresh.data);
        }
    }
    if(error!=ERROR_SUCCESS){session_=0;Stop();return false;}
    if(EnableTraceEx2(session_,&Network,EVENT_CONTROL_CODE_ENABLE_PROVIDER,TRACE_LEVEL_VERBOSE,0x10,0,0,nullptr)!=ERROR_SUCCESS){
        Stop();return false;
    }
    EVENT_TRACE_LOGFILEW log{};log.LoggerName=const_cast<wchar_t*>(SessionName);
    log.ProcessTraceMode=PROCESS_TRACE_MODE_REAL_TIME|PROCESS_TRACE_MODE_EVENT_RECORD;
    log.Context=this;log.EventRecordCallback=OnEvent;
    reader_=OpenTraceW(&log);
    if(reader_!=INVALID_PROCESSTRACE_HANDLE)thread_=CreateThread(nullptr,0,Consume,this,0,nullptr);
    if(!thread_){Stop();return false;}
    return true;
}
void PanelMonitor::Stop() noexcept {
    if(session_){Properties p;ControlTraceW(session_,nullptr,&p.data,EVENT_TRACE_CONTROL_STOP);session_=0;}
    if(reader_!=INVALID_PROCESSTRACE_HANDLE)CloseTrace(reader_);
    if(thread_){WaitForSingleObject(thread_,INFINITE);CloseHandle(thread_);thread_=nullptr;}
    reader_=INVALID_PROCESSTRACE_HANDLE;
    if(owner_){ReleaseMutex(owner_);CloseHandle(owner_);owner_=nullptr;}
}
void WINAPI PanelMonitor::OnEvent(EVENT_RECORD* record) noexcept {
    const auto& h=record->EventHeader;
    const bool send=h.EventDescriptor.Id==42;
    if((!send && h.EventDescriptor.Id!=43) || h.EventDescriptor.Version!=0 || !IsEqualGUID(h.ProviderId,Network))return;
    struct Udp {DWORD pid,size,dst,src;USHORT dport,sport;};
    static_assert(sizeof(Udp)==20);
    if(!record->UserData || record->UserDataLength<sizeof(Udp))return;
    Udp udp{};std::memcpy(&udp,record->UserData,sizeof(udp));
    if(udp.size!=(send?Estimator::SendSize:Estimator::ReceiveSize) || h.TimeStamp.QuadPart<=0)return;
    auto& self=*static_cast<PanelMonitor*>(record->UserContext);
    Event e{};e.pid=udp.pid;e.size=udp.size;e.us=static_cast<Tick>(h.TimeStamp.QuadPart)/10;e.send=send;
    e.remote.address=send?udp.dst:udp.src;e.remote.port=_byteswap_ushort(send?udp.dport:udp.sport);
    e.local_port=_byteswap_ushort(send?udp.sport:udp.dport);
    AcquireSRWLockExclusive(&self.lock_);
    if(e.pid && (e.pid==self.game_pid_ || e.pid==self.steam_pid_)) {
        for(size_t i=0;i<self.peers_.size();++i) {
            const auto& p=self.peers_[i];
            if(p.identity && e.remote.address==p.address && e.remote.port==p.port && e.us>=self.joined_[i]){
                self.estimator_.Observe(e,e.pid);break;
            }
        }
    }
    ReleaseSRWLockExclusive(&self.lock_);
}
void PanelMonitor::SetPeers(const Peers& next) noexcept {
    const auto now=GetTickCount64(),us=NowUs();
    AcquireSRWLockExclusive(&lock_);
    auto joined=joined_;bool any=false;
    for(size_t i=0;i<next.size();++i){
        if(!next[i].identity)continue;
        any=true;
        const auto found=std::find_if(peers_.begin(),peers_.end(),[&](const Peer& old){return Same(old,next[i]);});
        joined[i]=found==peers_.end()?us:joined_[found-peers_.begin()];
    }
    joined_=joined;peers_=next;estimator_.SetPeers(next);
    ReleaseSRWLockExclusive(&lock_);
    if(!any) {
        if(!idle_)idle_=now;
        if(thread_ && now-idle_>=3000)Stop();
        return;
    }
    idle_=0;
    if(thread_ && WaitForSingleObject(thread_,0)==WAIT_OBJECT_0)Stop();
    if(!thread_ && now>=retry_) {retry_=now+15000;Start();}
}
Reading PanelMonitor::Read(const Peer& p) noexcept {
    AcquireSRWLockShared(&lock_);const auto value=estimator_.Read(p,NowUs());ReleaseSRWLockShared(&lock_);
    return value;
}
void PanelMonitor::Update(const BsUiSnapshot& ui,bool show,overlay::Details& details) noexcept {
    const auto now=GetTickCount64();
    const size_t count=show && ui.enabled && ui.count<=std::size(ui.players)?
        (std::min)(static_cast<size_t>(ui.count),details.panel_ping.size()):0;
    details.panel_ping={};
    bool changed=epoch_!=ui.epoch;
    if(changed){SetPeers({});endpoints_={};epoch_=ui.epoch;}
    for(size_t i=0;i<details.panel_ping.size();++i){
        const auto id=i<count?ui.players[i].identity:0;
        const auto generation=i<count && ui.players[i].generation?ui.players[i].generation:1;
        if(endpoints_[i].identity!=id || (id && endpoints_[i].generation!=generation))changed=true;
    }
    if(changed || now>=next_query_) {
        next_query_=now+1000;endpoints_={};
        HMODULE steam=nullptr;
        if(count && GetModuleHandleExW(0,L"steam_api64.dll",&steam)) {
            for(size_t i=0;i<count;++i){
                const auto& p=ui.players[i];if(!p.identity)continue;
                auto& peer=endpoints_[i];peer.identity=p.identity;peer.generation=p.generation?p.generation:1;
                QueryPeer(steam,peer);
            }
            FreeLibrary(steam);
            DWORD pid{},bytes=sizeof(pid);
            RegGetValueW(HKEY_CURRENT_USER,L"Software\\Valve\\Steam\\ActiveProcess",L"pid",RRF_RT_REG_DWORD,nullptr,&pid,&bytes);
            AcquireSRWLockExclusive(&lock_);steam_pid_=pid;ReleaseSRWLockExclusive(&lock_);
        }
    }
    Peers direct=endpoints_;
    for(auto& p:direct)if(!p.address || !p.port)p={};
    SetPeers(direct);
    for(size_t i=0;i<count;++i)if(!(ui.players[i].known&2u) && direct[i].identity){
        const auto r=Read(direct[i]);if(r.available)details.panel_ping[i]=r.average_ms;
    }
}
}
