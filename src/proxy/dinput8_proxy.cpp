#include "rf/builtin_settings.hpp"
#include "rf/ini_reload.hpp"
#include "rf/diagnostic_trace.hpp"
#include "rf/game.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define DIRECTINPUT_VERSION 0x0800
#include <Windows.h>
#include "rf/graphics_heap.hpp"
#include <dinput.h>
#include <mmsystem.h>
#include "rf/notification.h"
#include "rf/ui_snapshot.h"
#include "rf/game_overlay.hpp"
#include "panel_latency.hpp"
#include "rf/ui_snapshot_cache.hpp"
#include "rf/player_event_log.hpp"
#include "rf/steam_persona.hpp"
#include "rf/notification_sound.hpp"
#include "rf/diagnostics.h"
#include <cstring>
#include <atomic>
#include "rf/display_slots.hpp"
#include "rf/native_local_user.hpp"
#include <iterator>
#include <string>
#include <array>
#include <cwchar>
#include "rf/proxy_control.h"
#include "rf/receive_event_journal.h"
#include "rf/native_trace.h"
#include "rf/source_dispatch.hpp"
#include "../native_image_guard.hpp"
#include "rf/stream_log.hpp"
#include "rf/contract_log.hpp"
#include "rf/test_report.hpp"
#include "rf/framework_build.hpp"
#include "rf/cheat_reason_log.hpp"
#include "rf/game_language.hpp"
#include "rf/flagged_kick.hpp"
#include <cstdio>




namespace {
HMODULE proxy_module = nullptr;
HMODULE system_module = nullptr;
INIT_ONCE system_once = INIT_ONCE_STATIC_INIT;
INIT_ONCE worker_once = INIT_ONCE_STATIC_INIT;
DWORD system_error = ERROR_MOD_NOT_FOUND;

using CreateInput = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
using CanUnload = HRESULT(WINAPI*)();
using GetClass = HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*);
using RegisterServer = HRESULT(WINAPI*)();
using JoystickFormat = LPCDIDATAFORMAT(WINAPI*)();
using RuntimeOperation = int(*)();
using RuntimeProbe = int(*)(void*);
CreateInput create_input = nullptr;
CanUnload can_unload = nullptr;
GetClass get_class = nullptr;
RegisterServer register_server = nullptr;
RegisterServer unregister_server = nullptr;
JoystickFormat joystick_format = nullptr;

void Trace(const wchar_t* message) noexcept {
    rf::diagnostic::Trace(message);
}

template<class T> T Resolve(HMODULE module, const char* name) noexcept {
    const auto address = GetProcAddress(module, name);
    T typed = nullptr;
    static_assert(sizeof(typed) == sizeof(address), "Windows x64 function pointer size");
    std::memcpy(&typed, &address, sizeof(typed));
    return typed;
}

BOOL CALLBACK InitializeSystem(PINIT_ONCE, PVOID, PVOID*) noexcept {
    try {
        wchar_t directory[32768]{};
        const auto length = GetSystemDirectoryW(directory, static_cast<UINT>(std::size(directory)));
        if (!length || length >= std::size(directory)) {
            system_error = GetLastError();
            if (!system_error) system_error = ERROR_INSUFFICIENT_BUFFER;
            Trace(L"Cannot resolve the System32 directory.");
            return TRUE; 
        }
        std::wstring path(directory, length);
        path += L"\\dinput8.dll";
        system_module = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!system_module) {
            system_error = GetLastError();
            Trace(L"Cannot load genuine System32 dinput8.dll.");
            return TRUE;
        }
        if (system_module == proxy_module) {
            system_error = ERROR_BAD_EXE_FORMAT;
            Trace(L"System module unexpectedly resolved to this proxy.");
            return TRUE;
        }
        create_input = Resolve<CreateInput>(system_module, "DirectInput8Create");
        can_unload = Resolve<CanUnload>(system_module, "DllCanUnloadNow");
        get_class = Resolve<GetClass>(system_module, "DllGetClassObject");
        register_server = Resolve<RegisterServer>(system_module, "DllRegisterServer");
        unregister_server = Resolve<RegisterServer>(system_module, "DllUnregisterServer");
        joystick_format = Resolve<JoystickFormat>(system_module, "GetdfDIJoystick");
        system_error = ERROR_PROC_NOT_FOUND;
    } catch (...) {
        system_error = ERROR_NOT_ENOUGH_MEMORY;
        Trace(L"Cannot initialize DirectInput forwarding.");
    }
    return TRUE;
}

std::wstring SiblingPath(const wchar_t* name) {
    wchar_t module_path[32768]{};
    const auto length = GetModuleFileNameW(proxy_module, module_path, static_cast<DWORD>(std::size(module_path)));
    if (!length || length >= std::size(module_path)) return {};
    std::wstring path(module_path, length);
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    path.resize(slash + 1);
    path += name;
    return path;
}

struct Runtime {
    HMODULE module = nullptr;
    RuntimeOperation install = nullptr;
    RuntimeOperation stop = nullptr;
    decltype(&BsGamePollSupplement) poll_supplement = nullptr;
    decltype(&BsGameKickFlagged) kick_flagged = nullptr;
    decltype(&BsGameReadExecution) read_execution = nullptr;
    decltype(&BsGameReadCrypto) read_crypto = nullptr;
    decltype(&BsGameReadRawCrypto) read_raw_crypto = nullptr;
    decltype(&BsGameReadEquipment) read_equipment = nullptr;
    decltype(&BsGameReadProtocolReplies) read_protocol_replies = nullptr;
    decltype(&BsGameReadGlobalBlockList) read_global_block = nullptr;
    decltype(&BsGameReadAuth) read_auth = nullptr;
    decltype(&BsGameReadLobby) read_lobby = nullptr;
    decltype(&BsGameReadLobbyChanges) read_lobby_changes = nullptr;
    decltype(&BsGameReadSession) read_session = nullptr;
    decltype(&BsGameConfigurePolicy) configure_policy = nullptr;
    decltype(&BsGameReadNotifications) read_notifications = nullptr;
    decltype(&BsGameReadUiSnapshot) read_ui = nullptr;
    decltype(&BsGameReadPlayerLogSnapshot) read_player_log = nullptr;
    decltype(&BsGameReadCheatReasons) read_cheat_reasons = nullptr;
    decltype(&BsGameReadSelectedRawMembers) read_raw_members = nullptr;
    decltype(&BsGameReadMemberObservations) read_members = nullptr;
    decltype(&BsGameProbe) probe_status = nullptr;
    decltype(&BsReadReceiveEvents) read_events = nullptr;
    decltype(&BsReadNativeTrace) read_trace = nullptr;
    decltype(&BsGameReadStream) read_stream = nullptr;
    decltype(&BsReadStreamEvents) read_stream_events = nullptr;
    decltype(&BsReadContractEvents) read_contract_events = nullptr;
    decltype(&BsReadDiagnosticSampling) read_sampling = nullptr;
    bool pinned = false;
    bool ready = false;

    bool Load(const std::wstring& path) {
        (void)path;
        if (ready) return true;
        if (!module) {
            
            module = proxy_module;
            if (!module) { Trace(L"Built-in runtime module unavailable."); return false; }
        }
        if (!pinned) {
            HMODULE pinned_module = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                reinterpret_cast<LPCWSTR>(module), &pinned_module)) {
                Trace(L"Cannot pin integrated runtime; installation disabled.");
                
                return false;
            }
            pinned = true;
        }
        install = Resolve<RuntimeOperation>(module, "BsGameInstall");
        stop = Resolve<RuntimeOperation>(module, "BsGameStop");
        poll_supplement = Resolve<decltype(poll_supplement)>(module, "BsGamePollSupplement");
        kick_flagged = Resolve<decltype(kick_flagged)>(module,"BsGameKickFlagged");
        read_events = Resolve<decltype(read_events)>(module, "BsReadReceiveEvents");
        read_trace = Resolve<decltype(read_trace)>(module, "BsReadNativeTrace");
        read_stream = Resolve<decltype(read_stream)>(module,"BsGameReadStream");
        read_stream_events = Resolve<decltype(read_stream_events)>(module,"BsReadStreamEvents");
        read_contract_events = Resolve<decltype(read_contract_events)>(module,"BsReadContractEvents");
        read_sampling = Resolve<decltype(read_sampling)>(module,"BsReadDiagnosticSampling");
        const auto probe = Resolve<RuntimeProbe>(module, "BsGameProbe");
        probe_status = Resolve<decltype(probe_status)>(module, "BsGameProbe");
        read_execution = Resolve<decltype(read_execution)>(module, "BsGameReadExecution");
        read_crypto = Resolve<decltype(read_crypto)>(module, "BsGameReadCrypto");
        read_raw_crypto = Resolve<decltype(read_raw_crypto)>(module, "BsGameReadRawCrypto");
        read_equipment = Resolve<decltype(read_equipment)>(module, "BsGameReadEquipment");
        read_protocol_replies = Resolve<decltype(read_protocol_replies)>(module, "BsGameReadProtocolReplies");
        read_global_block = Resolve<decltype(read_global_block)>(module,"BsGameReadGlobalBlockList");
        read_auth = Resolve<decltype(read_auth)>(module,"BsGameReadAuth");
        read_lobby = Resolve<decltype(read_lobby)>(module,"BsGameReadLobby");
        read_lobby_changes = Resolve<decltype(read_lobby_changes)>(module,"BsGameReadLobbyChanges");
        read_session=Resolve<decltype(read_session)>(module,"BsGameReadSession");
        configure_policy=Resolve<decltype(configure_policy)>(module,"BsGameConfigurePolicy");
        read_notifications = Resolve<decltype(read_notifications)>(module, "BsGameReadNotifications");
        read_ui = Resolve<decltype(read_ui)>(module,"BsGameReadUiSnapshot");
        read_player_log = Resolve<decltype(read_player_log)>(module,"BsGameReadPlayerLogSnapshot");
        read_cheat_reasons = Resolve<decltype(read_cheat_reasons)>(module,"BsGameReadCheatReasons");
        read_raw_members = Resolve<decltype(read_raw_members)>(module, "BsGameReadSelectedRawMembers");
        read_members = Resolve<decltype(read_members)>(module, "BsGameReadMemberObservations");
        if (!install || !stop || !poll_supplement || !read_execution || !probe_status || !read_crypto || !read_raw_crypto) { Trace(L"Runtime lifecycle or fixed scheduler export unavailable."); return false; }
        ready = true;
        Trace(probe ? L"Runtime loaded and pinned; probe export present." : L"Runtime loaded and pinned; optional probe absent.");
        return true;
    }
};



void ReportOperation(const wchar_t* operation, int result) {
    const auto message = std::wstring(operation) + L" returned " + std::to_wstring(result);
    Trace(message.c_str());
}

int InstallRuntime(void* context) noexcept {
    return static_cast<Runtime*>(context)->install();
}
int StopRuntime(void* context) noexcept {
    return static_cast<Runtime*>(context)->stop();
}
void YieldForRecovery(void*) noexcept { Sleep(1); }

struct ReceiveFileLogState {
    u64 last_loss=0,omitted=0,last_loss_report=0,next_failure_retry=0;
    u64 last_file_critical_loss=0,last_file_omitted=0,last_file_failed=0;
    u32 last_file_pending=0;
    bool valid=false;
    BsReceiveReadReport read{};
    rf::diagnostic::ReceiveFileSamples samples;
    u64 last_queue_sample=0;
    rf::SourceQueueAccounting previous_queue{};
};
void ReportQueueAccounting(const rf::RuntimeFiles& files,u64 now,u64& last_sample,
                           rf::SourceQueueAccounting& previous) noexcept {
    if(now-last_sample<30000)return;
    last_sample=now;
    const auto queue=rf::ReadSourceQueueAccounting();
    if(queue.snapshot_partial || queue==previous)return;
    char line[512]{};
    const int count=sprintf_s(line,
        "BS_SOURCE_QUEUE_ACCOUNTING_V1 session=%llu ordinary_origin_count=%llu ordinary_origin_bytes=%llu "
        "delayed_origin_count=%llu delayed_origin_bytes=%llu prior_count=%llu prior_bytes=%llu "
        "matched_release_sites=%llu missed_events=%llu",
        queue.session,queue.ordinary_count,queue.ordinary_bytes,queue.delayed_count,queue.delayed_bytes,
        queue.prior_count,queue.prior_bytes,queue.release_sites,queue.missed_events);
    if(count>0 && files.TryEvent(line))previous=queue;
}

void ReportReceiveEvents(Runtime& runtime,ReceiveFileLogState& state,const rf::RuntimeFiles& files) noexcept {
    const auto now=GetTickCount64();
    const auto sink=[&](const char* text) noexcept {return files.TryEvent(text);};
    state.samples.Poll(nullptr,0,now,sink);
    if(!runtime.ready || !runtime.read_events)return;
    ReportQueueAccounting(files,now,state.last_queue_sample,state.previous_queue);
    std::array<BsReceiveEvent,64> events{};
    BsReceiveReadReport report{};report.size=sizeof(report);report.version=1;
    if(runtime.read_events(events.data(),static_cast<u32>(events.size()),&report)!=1 ||
       report.status!=BS_RECEIVE_READ_OK || report.count>events.size()){state.valid=false;return;}
    state.read=report;state.valid=true;
    
    u32 kept=0;
    for(u32 i=0;i<report.count;++i) {
        const auto decision=events[i].decision;
        if(decision==BS_DROP || decision==BS_MODIFY || decision==BS_ERROR)events[kept++]=events[i];
    }
    state.samples.Poll(events.data(),kept,now,sink);
    const auto file=state.samples.Read();state.omitted=file.omitted;
    const u64 losses=report.lost_full>~u64{0}-report.lost_busy?~u64{0}:report.lost_full+report.lost_busy;
    const bool changed=losses!=state.last_loss || file.critical_lost!=state.last_file_critical_loss ||
        file.omitted!=state.last_file_omitted || file.write_failed!=state.last_file_failed || file.pending!=state.last_file_pending;
    if(changed && now>=state.next_failure_retry && (!state.last_loss_report || now-state.last_loss_report>=30000)) {
        char line[512]{};
        sprintf_s(line,u8"BS_RECEIVE_DIAGNOSTIC_LOSS_V1 full=%llu busy=%llu pending=%u file_critical_lost=%llu file_routine_omitted=%llu file_write_failed=%llu file_critical_pending=%u | 诊断细节受队列或文件预算限制；不是游戏丢包，回放不能视作全量。",
            report.lost_full,report.lost_busy,report.pending,file.critical_lost,
            file.omitted,file.write_failed,file.pending);
        if(files.TryEvent(line)) {
            state.last_loss=losses;state.last_file_critical_loss=file.critical_lost;
            state.last_file_omitted=file.omitted;state.last_file_failed=file.write_failed;state.last_loss_report=now;
            state.last_file_pending=file.pending;
        }else state.next_failure_retry=now+1000;
    }
}

u32 LocalCalendarDay() noexcept {
    SYSTEMTIME time{};GetLocalTime(&time);
    return static_cast<u32>(time.wYear)*10000+static_cast<u32>(time.wMonth)*100+time.wDay;
}
struct NativeTraceFile {
    HANDLE file=INVALID_HANDLE_VALUE;
    u64 bytes=0,last_lost=0,last_flush=0,last_status=0;
    static constexpr u64 Limit=32ull*1024*1024;
    ~NativeTraceFile(){if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);}
    void Write(const char* data,DWORD size) noexcept {
        if(file==INVALID_HANDLE_VALUE)return;
        if(bytes+size>Limit-128){
            const char end[]="{\"type\":\"capture_limit\",\"complete\":false}\n";
            DWORD end_written=0;WriteFile(file,end,sizeof(end)-1,&end_written,nullptr);
            CloseHandle(file);file=INVALID_HANDLE_VALUE;return;
        }
        DWORD written=0;
        if(!WriteFile(file,data,size,&written,nullptr) || written!=size){CloseHandle(file);file=INVALID_HANDLE_VALUE;return;}
        bytes+=written;
    }
    
    void Status(Runtime& runtime,bool force=false) noexcept {
        if(file==INVALID_HANDLE_VALUE)return;
        const u64 now=GetTickCount64();
        if(!force && now-last_status<5000)return;
        last_status=now;
        BsGameExecutionReport e{};e.size=sizeof(e);e.version=1;
        const int query=runtime.ready && runtime.read_execution?runtime.read_execution(&e):0;
        char line[2048]{};
        const int n=sprintf_s(line,
            "{\"type\":\"protection_status\",\"ms\":%llu,\"runtime_loaded\":%u,\"query\":%d,"
            "\"state\":%u,\"enabled\":%u,\"hooks\":%u,\"supplement_active\":%u,"
            "\"native_crypto_bound\":0,\"native_members_bound\":0,\"native_facts_bound\":0,"
            "\"raw_entries\":%llu,\"raw_deliveries\":%llu,\"raw_boundary_drops\":%llu,\"owned_policy_calls\":%llu,"
            "\"consume_entries\":%llu,\"ingress_entries\":%llu,\"core_seen\":%llu,\"core_dropped\":%llu,\"core_modified\":%llu,\"ingress_dropped\":%llu,"
            "\"drain_entries\":%llu,\"drain_reads\":%llu,\"yield_entries\":%llu,\"yield_budget_exits\":%llu,\"copy_active\":%llu,\"copy_skipped\":%llu}\n",
            now,runtime.ready?1u:0u,query,e.state,e.enabled,e.hook_count,e.supplement_active,
            e.raw_entries,e.raw_deliveries,e.raw_boundary_drops,e.owned_policy_calls,
            e.consume_entries,e.ingress_entries,e.core_seen,e.core_dropped,e.core_modified,e.ingress_dropped,
            e.drain_entries,e.drain_reads,e.yield_entries,e.yield_budget_exits,e.copy_active,e.copy_skipped);
        if(n>0)Write(line,static_cast<DWORD>(n));
        BsGameProtocolReplyReport reply{};reply.size=sizeof(reply);reply.version=1;
        const int reply_query=runtime.ready && runtime.read_protocol_replies?runtime.read_protocol_replies(&reply):0;
        const int reply_bytes=sprintf_s(line,"{\"type\":\"protocol_reply_status\",\"query\":%d,\"bound\":%u,\"enabled\":%u,\"requested\":%llu,\"native_true\":%llu,\"native_false\":%llu,\"unavailable\":%llu,\"stale\":%llu,\"faulted\":%llu,\"delivery_confirmed\":false}\n",
            reply_query,reply.bound,reply.enabled,reply.requested,reply.native_true,reply.native_false,reply.unavailable,reply.stale,reply.faulted);
        if(reply_bytes>0)Write(line,static_cast<DWORD>(reply_bytes));
        BsGameCryptoReport c{};c.size=sizeof(c);c.version=1;
        const int cq=runtime.ready && runtime.read_crypto?runtime.read_crypto(&c):0;
        const int cn=sprintf_s(line,"{\"type\":\"native_crypto_status\",\"query\":%d,\"native_decrypt_guard_installed\":%u,\"enabled\":%u,\"entries\":%llu,\"original_calls\":%llu,\"native_failures\":%llu,\"checked\":%llu,\"dropped\":%llu,\"modified\":%llu,\"uncovered\":%llu,\"stale\":%llu,\"owned_raw_crypto_bound\":false}\n",
            cq,c.installed,c.enabled,c.entries,c.original_calls,c.native_failures,c.checked,c.dropped,c.modified,c.uncovered,c.stale);
        if(cn>0)Write(line,static_cast<DWORD>(cn));
        BsGameRawCryptoReport raw{};raw.size=sizeof(raw);raw.version=1;
        const int rq=runtime.ready && runtime.read_raw_crypto?runtime.read_raw_crypto(&raw):0;
        const int rn=sprintf_s(line,"{\"type\":\"raw_crypto_status\",\"query\":%d,\"configured\":%u,\"installed\":%u,\"attempts\":%llu,\"source_unavailable\":%llu,\"decode_unavailable\":%llu,\"decoded\":%llu,\"uncovered\":%llu,\"dropped\":%llu,\"reencoded\":%llu,\"stale\":%llu,\"real_members_bound\":false,\"real_facts_bound\":false}\n",
            rq,raw.configured,raw.installed,raw.attempts,raw.source_unavailable,raw.decode_unavailable,raw.decoded,raw.uncovered,raw.dropped,raw.reencoded,raw.stale);
        if(rn>0)Write(line,static_cast<DWORD>(rn));
        BsGameEquipmentReport equipment{};equipment.size=sizeof(equipment);equipment.version=1;
        const int eq=runtime.ready && runtime.read_equipment?runtime.read_equipment(&equipment):0;
        const int en=sprintf_s(line,"{\"type\":\"raw_equipment_status\",\"query\":%d,\"checks\":%llu,\"ring_slot_updates\":%llu,\"glitch_marks\":%llu,\"timestamp_updates\":%llu,\"anomaly_marks\":%llu,\"team_rewrites\":%llu}\n",
            eq,equipment.checks,equipment.ring_slot_updates,equipment.glitch_marks,equipment.timestamp_updates,equipment.anomaly_marks,equipment.team_rewrites);
        if(en>0)Write(line,static_cast<DWORD>(en));
        BsGameGlobalBlockListReport global{};global.size=sizeof(global);global.version=1;
        BsGameAuthReport auth{};auth.size=sizeof(auth);auth.version=1;
        const int aq=runtime.ready && runtime.read_auth?runtime.read_auth(&auth):0;
        const int an=sprintf_s(line,"{\"type\":\"raw_auth_status\",\"scope\":\"raw-or-consume\",\"query\":%d,\"state\":%u,\"error\":%u,\"callbacks\":%llu,\"applied\":%llu,\"ignored\":%llu}\n",
            aq,auth.state,auth.error,auth.callbacks,auth.applied,auth.ignored);
        if(an>0)Write(line,static_cast<DWORD>(an));
        BsGameLobbyReport lobby{};lobby.size=sizeof(lobby);lobby.version=1;
        const int lq=runtime.ready && runtime.read_lobby?runtime.read_lobby(&lobby):0;
        const int ln=sprintf_s(line,"{\"type\":\"raw_lobby_status\",\"query\":%d,\"state\":%u,\"error\":%u,\"callbacks\":%llu,\"seeded\":%llu,\"ignored\":%llu}\n",
            lq,lobby.state,lobby.error,lobby.callbacks,lobby.seeded,lobby.ignored);
        if(ln>0)Write(line,static_cast<DWORD>(ln));
        BsGameLobbyChangesReport change{};change.size=sizeof(change);change.version=1;
        const int lobby_change_query=runtime.ready && runtime.read_lobby_changes?runtime.read_lobby_changes(&change):0;
        const int lobby_change_line_size=sprintf_s(line,"{\"type\":\"raw_lobby_change_status\",\"query\":%d,\"state\":%u,\"error\":%u,\"callbacks\":%llu,\"joined\":%llu,\"removed\":%llu,\"ignored\":%llu}\n",
            lobby_change_query,change.state,change.error,change.callbacks,change.joined,change.removed,change.ignored);
        if(lobby_change_line_size>0)Write(line,static_cast<DWORD>(lobby_change_line_size));
        const int gq=runtime.ready && runtime.read_global_block?runtime.read_global_block(&global):0;
        const int gn=sprintf_s(line,"{\"type\":\"raw_global_list_status\",\"query\":%d,\"state\":%u,\"error\":%u,\"entries\":%llu,\"bytes\":%llu,\"revision\":%llu,\"original_full_id_compare\":true}\n",
            gq,global.state,global.error,global.entries,global.bytes,global.revision);
        if(gn>0)Write(line,static_cast<DWORD>(gn));
        BsGameMemberObservationReport members{};members.size=sizeof(members);members.version=1;
        const int mq=runtime.ready && runtime.read_members?runtime.read_members(&members):0;
        const int mn=sprintf_s(line,"{\"type\":\"member_policy_status\",\"query\":%d,\"policy_bound\":%s,\"scope\":\"application-consume\",\"active\":%u,\"pending\":%u,\"member_epoch\":%llu,\"create_entries\":%llu,\"remove_entries\":%llu,\"clear_entries\":%llu,\"matched_deliveries\":%llu,\"unavailable\":%llu,\"stale\":%llu,\"full\":%llu,\"missed\":%llu}\n",
            mq,members.policy_bound?"true":"false",members.active,members.pending,members.epoch,members.additions,members.removals,members.clears,
            members.matched,members.unavailable,members.stale,members.full,members.missed);
        if(mn>0)Write(line,static_cast<DWORD>(mn));
        BsGameMemberObservationReport raw_members{};raw_members.size=sizeof(raw_members);raw_members.version=1;
        const int bq=runtime.ready && runtime.read_raw_members?runtime.read_raw_members(&raw_members):0;
        const int bn=sprintf_s(line,"{\"type\":\"raw_member_policy_status\",\"query\":%d,\"policy_bound\":%s,\"scope\":\"current-selected-cipher-member\",\"active\":%u,\"pending\":%u,\"matched\":%llu,\"unavailable\":%llu,\"stale\":%llu,\"raw_chain_published\":false,\"real_facts_bound\":false}\n",
            bq,raw_members.policy_bound?"true":"false",raw_members.active,raw_members.pending,raw_members.matched,raw_members.unavailable,raw_members.stale);
        if(bn>0)Write(line,static_cast<DWORD>(bn));

        if(file!=INVALID_HANDLE_VALUE)FlushFileBuffers(file);
    }
    void Failure(const char* stage,DWORD error) noexcept {
        char line[160]{};const int n=sprintf_s(line,"{\"type\":\"failure\",\"stage\":\"%s\",\"system_error\":%lu}\n",stage,error);
        if(n>0)Write(line,static_cast<DWORD>(n));
        if(file!=INVALID_HANDLE_VALUE)FlushFileBuffers(file);
    }
    void Probe(Runtime& runtime) noexcept {
        BsGameReport report{};report.size=sizeof(report);
        const int result=runtime.probe_status?runtime.probe_status(&report):0;
        char line[256]{};const int n=sprintf_s(line,"{\"type\":\"install_probe\",\"query\":%d,\"state\":%u,\"enabled\":%u,\"hooks\":%u,\"failed_rva\":%u,\"system_error\":%u}\n",
            result,report.state,report.enabled,report.hook_count,report.failed_rva,report.system_error);
        if(n>0)Write(line,static_cast<DWORD>(n));
    }
    void Operation(u32 action,int initial,int final_result) noexcept {
        char line[160]{};const int n=sprintf_s(line,"{\"type\":\"control\",\"action\":%u,\"initial\":%d,\"final\":%d}\n",action,initial,final_result);
        if(n>0)Write(line,static_cast<DWORD>(n));
    }
    void Drain(Runtime& runtime) noexcept {
        if(file==INVALID_HANDLE_VALUE || bytes>=Limit || !runtime.ready || !runtime.read_trace)return;
        for(unsigned batch=0;batch<8;++batch){
        std::array<BsNativeTrace,128> events{};BsNativeTraceReport report{};
        std::array<char,65536> buffer{};DWORD used=0;
        report.size=sizeof(report);report.version=1;
        if(runtime.read_trace(events.data(),static_cast<u32>(events.size()),&report)!=1 || report.status!=BS_RECEIVE_READ_OK || report.count>events.size())return;
        for(u32 i=0;i<report.count;++i){
            const auto& e=events[i];char line[512]{};
            if(e.kind==6){
                const int n=sprintf_s(line,"{\"type\":\"activity\",\"ms\":%llu,\"lifecycle_entries\":%llu,\"receive_entries_during_lifecycle\":%llu,\"lifecycle_entries_during_receive\":%llu}\n",
                    e.timestamp_ms,e.call_id,e.manager,e.identity);
                if(n>0){memcpy(buffer.data()+used,line,static_cast<size_t>(n));used+=static_cast<DWORD>(n);}
                continue;
            }
            if(e.kind==8 && e.phase==4){
                const int n=sprintf_s(line,"{\"type\":\"staging_budget\",\"ms\":%llu,\"peak_requested_bytes\":%llu,\"budget_bytes\":%u,\"would_reject_sample\":%u,\"request_bytes\":%u}\n",
                    e.timestamp_ms,e.call_id,e.capacity,e.result,e.original_bytes);
                if(n>0){memcpy(buffer.data()+used,line,static_cast<size_t>(n));used+=static_cast<DWORD>(n);}
                continue;
            }
            const int size=sprintf_s(line,"{\"seq\":%llu,\"ms\":%llu,\"call\":%llu,\"manager\":\"%llx\",\"identity\":\"%llx\",\"route\":%llu,\"mutation\":%llu,\"thread\":%u,\"kind\":%u,\"phase\":%u,\"message\":%u,\"capacity\":%u,\"result\":%u,\"original\":%u}\n",
                e.sequence,e.timestamp_ms,e.call_id,e.manager,e.identity,e.route,e.mutation,e.thread_id,e.kind,e.phase,e.message,e.capacity,e.result,e.original_bytes);
            if(size>0){memcpy(buffer.data()+used,line,static_cast<size_t>(size));used+=static_cast<DWORD>(size); }
        }
        if(used)Write(buffer.data(),used);
        if(report.lost!=last_lost){char line[128]{};const int n=sprintf_s(line,"{\"type\":\"loss\",\"lost\":%llu,\"pending\":%llu}\n",report.lost,report.pending);if(n>0)Write(line,static_cast<DWORD>(n));last_lost=report.lost;}
        if(bytes>Limit-1024){const char end[]="{\"type\":\"capture_limit\",\"complete\":false}\n";Write(end,sizeof(end)-1);CloseHandle(file);file=INVALID_HANDLE_VALUE;}
        if(file==INVALID_HANDLE_VALUE)return;
        if(!report.pending)break;
        }
        const auto now=GetTickCount64();
        if(now-last_flush>=2000 && file!=INVALID_HANDLE_VALUE){FlushFileBuffers(file);last_flush=now;}
    }
};
int NotificationFile(void*,const wchar_t* filename,std::uint32_t flags) {
    return PlaySoundW(filename,nullptr,flags)!=FALSE;
}
int NotificationBeep(void*,std::uint32_t kind) {return MessageBeep(kind)!=FALSE;}
void AddOverlayEvent(rf::overlay::Details& details,const std::wstring& message) noexcept {
    try {
        for(std::size_t i=1;i<details.events.size();++i)details.events[i-1]=std::move(details.events[i]);
        details.events.back()=message.substr(0,240);
    }catch(...){}
}
void DrainNotifications(Runtime& runtime,NativeTraceFile& log,const rf::NotificationSoundSettings& settings,const rf::RuntimeFiles& files,rf::overlay::Details& details) noexcept {
    if(!runtime.ready || !runtime.read_notifications)return;
    std::array<BsGameNotification,32> events{};
    BsGameNotificationReport report{};report.size=sizeof(report);report.version=1;
    if(runtime.read_notifications(events.data(),static_cast<u32>(events.size()),&report)!=1)return;
    static u64 last_stale=0,last_full=0;
    if(report.stale!=last_stale || report.full!=last_full) {
        char status[192]{};
        const int bytes=sprintf_s(status,"{\"type\":\"notification_queue_status\",\"stale\":%llu,\"full\":%llu,\"pending\":%u}\n",report.stale,report.full,report.pending);
        if(bytes>0)log.Write(status,static_cast<DWORD>(bytes));last_stale=report.stale;last_full=report.full;
    }
    const rf::NotificationSoundBackend backend{nullptr,NotificationFile,NotificationBeep};
    for(u32 i=0;i<report.count && i<events.size();++i) {
        const auto result=rf::DispatchNotificationSound(events[i].tag,settings,backend);
        const char* outcome="backend_unavailable";
        switch(result) {
        case rf::NotificationSoundResult::Muted:outcome="muted";break;
        case rf::NotificationSoundResult::FileRequested:outcome="file_requested";break;
        case rf::NotificationSoundResult::BeepRequested:outcome="system_beep_requested";break;
        case rf::NotificationSoundResult::Failed:outcome="api_failed";break;
        case rf::NotificationSoundResult::Unavailable:break;
        }
        char line[512]{};
        const int bytes=sprintf_s(line,"{\"type\":\"notification_sound\",\"message\":%u,\"flags\":%u,\"tag\":%u,\"result\":\"%s\",\"independent_game_ui_implemented\":true,\"original_ui_connected\":false,\"tag9_source_configured\":false}\n",
            events[i].message,events[i].flags,events[i].tag,outcome);
        if(bytes>0)log.Write(line,static_cast<DWORD>(bytes));
        char event[160]{};
        sprintf_s(event,"Committed rule notification: message=0x%X flags=0x%X tag=%u sound=%s",
            events[i].message,events[i].flags,events[i].tag,outcome);
        files.Event(event);
        try {AddOverlayEvent(details,L"防护规则通知：消息 "+std::to_wstring(events[i].message)+L"，标志 "+std::to_wstring(events[i].flags));}catch(...){}
    }
}

struct PersonaScope {void* client=nullptr;int user=0,pipe=0;};
void* CurrentFriends(void* raw) {
    auto& scope=*static_cast<PersonaScope*>(raw);
    using Query=void*(*)(void*,int,int,const char*);
    const auto query=rf::native_guard::steam_method<Query>(scope.client,0x60);
    return query?query(scope.client,scope.user,scope.pipe,"SteamFriends017"):nullptr;
}
const char* CurrentPersona(void* friends,u64 identity) {
    using Query=const char*(*)(void*,u64);
    const auto query=rf::native_guard::steam_method<Query>(friends,0x38);
    return query?query(friends,identity):nullptr;
}
int PersonaRead(void*,u64 address,void* out,u32 bytes) {
    __try {std::memcpy(out,reinterpret_cast<const void*>(address),bytes);return 1;}
    __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
bool CopyPersonaGuarded(HMODULE steam,HMODULE client,u64 identity,char (&out)[512]) noexcept {
    __try {
        using Handle=int(*)();using Factory=void*(*)(const char*,int*);
        const auto user=rf::native_guard::steam_export<Handle>(steam,"SteamAPI_GetHSteamUser");
        const auto pipe=rf::native_guard::steam_export<Handle>(steam,"SteamAPI_GetHSteamPipe");
        const auto factory=rf::native_guard::steam_export<Factory>(client,"CreateInterface");
        if(!user || !pipe || !factory)return false;
        PersonaScope scope{};scope.user=user();scope.pipe=pipe();
        if(scope.user<=0 || scope.pipe<=0)return false;
        scope.client=factory("SteamClient020",nullptr);if(!scope.client)return false;
        rf::PersonaMethods methods{&CurrentFriends,&CurrentPersona,&PersonaRead,&scope};
        return rf::CopyPersonaUtf8(methods,identity,out) && user()==scope.user && pipe()==scope.pipe;
    } __except(EXCEPTION_EXECUTE_HANDLER){out[0]=0;return false;}
}

void PopulatePersonaNames(BsUiSnapshot& snapshot,bool session_only=false) noexcept {
    if(!snapshot.enabled || snapshot.count>16)return;
    HMODULE steam=nullptr,client=nullptr;
    
    if(!GetModuleHandleExW(0,L"steam_api64.dll",&steam))return;
    if(!GetModuleHandleExW(0,L"steamclient64.dll",&client)){FreeLibrary(steam);return;}
    for(u32 i=0;i<snapshot.count;++i) {
        auto& p=snapshot.players[i];
        if(session_only && (p.generation || (p.known&4u)))continue;
        char text[512]{};wchar_t converted[128]{};
        if(!CopyPersonaGuarded(steam,client,p.identity,text))continue;
        const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,converted,128);
        if(count<=1)continue;
        for(int j=0;j<count;++j)p.steam_name[j]=static_cast<u16>(converted[j]);
        p.known|=4;
    }
    FreeLibrary(client);FreeLibrary(steam);
}




struct AvatarWatch {
    std::atomic<u64> identity{0};
    std::atomic<bool> changed{false};
};
std::array<AvatarWatch,6> avatar_watches{};
struct PersonaNotice { u64 identity; int flags; };
static_assert(sizeof(PersonaNotice)==16);
class AvatarCallback {
public:
    virtual void Run(PersonaNotice* event) noexcept {
        if(!event)return;
        for(auto& watch:avatar_watches)
            if(watch.identity.load()==event->identity)watch.changed.store(true);
    }
    virtual void Run(PersonaNotice* event,bool failed,u64) noexcept { if(!failed)Run(event); }
    virtual int Size() noexcept { return sizeof(PersonaNotice); }
private:
    unsigned char flags_=0;
    int callback_id_=304;
};
static_assert(sizeof(AvatarCallback)==16);
void RegisterAvatarCallback(HMODULE steam) noexcept {
    
    static AvatarCallback callback;
    static bool registered=false;
    if(!registered) {
        using Register=void(*)(AvatarCallback*,int);
        if(auto reg=rf::native_guard::steam_export<Register>(steam,"SteamAPI_RegisterCallback")) {
            reg(&callback,304);
            registered=true;
        }
    }
}
struct AvatarEntry {
    rf::overlay::RosterAvatar image{};
    u64 next_request=0;
};
using AvatarCache=std::array<AvatarEntry,6>;
bool ReadRosterAvatar(HMODULE steam,HMODULE client,u64 id,rf::overlay::RosterAvatar& avatar,u64 now,u64& next_request) noexcept {
    __try {
        using Handle=int(*)();using Factory=void*(*)(const char*,int*);
        const auto user=rf::native_guard::steam_export<Handle>(steam,"SteamAPI_GetHSteamUser");
        const auto pipe=rf::native_guard::steam_export<Handle>(steam,"SteamAPI_GetHSteamPipe");
        const auto factory=rf::native_guard::steam_export<Factory>(client,"CreateInterface");
        if(!user || !pipe || !factory)return false;
        const int u=user(),p=pipe();if(u<=0 || p<=0)return false;
        auto* api=factory("SteamClient017",nullptr);if(!api)return false;
        using Friends=void*(*)(void*,int,int,const char*);
        using Utils=void*(*)(void*,int,const char*);
        u64 api_table=0,friends_table=0,utils_table=0;
        const auto get_friends=rf::native_guard::steam_method<Friends>(api,8*sizeof(void*),&api_table);
        if(!get_friends)return false;
        auto* friends=get_friends(api,u,p,"SteamFriends013");
        const auto get_utils=rf::native_guard::steam_method<Utils>(api,9*sizeof(void*),&api_table);
        if(!get_utils)return false;
        auto* utils=get_utils(api,p,"SteamUtils005");
        if(!friends || !utils)return false;
        using Small=int(*)(void*,u64);using Request=bool(*)(void*,u64,bool);
        using Size=bool(*)(void*,int,unsigned*,unsigned*);using Read=bool(*)(void*,int,unsigned char*,int);
        const auto get_avatar=rf::native_guard::steam_method<Small>(friends,27*sizeof(void*),&friends_table);
        if(!get_avatar)return false;
        const int handle=get_avatar(friends,id);
        if(handle<=0) {
            if(now>=next_request) {
                const auto request=rf::native_guard::steam_method<Request>(friends,30*sizeof(void*),&friends_table);
                if(request){
                    next_request=now+30000;
                    request(friends,id,false);
                }
            }
            return false;
        }
        unsigned w{},h{};unsigned char rgba[32*32*4]{};
        const auto size=rf::native_guard::steam_method<Size>(utils,5*sizeof(void*),&utils_table);
        if(!size || !size(utils,handle,&w,&h) || w!=32 || h!=32)return false;
        const auto read=rf::native_guard::steam_method<Read>(utils,6*sizeof(void*),&utils_table);
        if(!read || !read(utils,handle,rgba,sizeof(rgba)) || user()!=u || pipe()!=p)return false;
        for(size_t i=0;i<avatar.bgra.size();++i) {
            const auto* pixel=rgba+4*i;
            avatar.bgra[i]=(static_cast<u32>(pixel[0])<<16)|(static_cast<u32>(pixel[1])<<8)|pixel[2];
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void UpdateRosterAvatars(const BsUiSnapshot& ui,const BsUiSnapshot* session_ui,
                         AvatarCache& cache,rf::overlay::Details& details,bool enabled) noexcept {
    if(!enabled) {
        for(size_t i=0;i<cache.size();++i) {
            avatar_watches[i].identity.store(0);
            if(cache[i].image.identity)cache[i]={};
            if(details.avatars[i].identity)details.avatars[i]={};
        }
        return;
    }
    const auto now=GetTickCount64();
    HMODULE steam=nullptr,client=nullptr;
    std::array<u64,6> ids{};
    size_t count=0;
    const auto collect=[&](const BsUiSnapshot& roster) {
        for(size_t i=0;i<roster.count && i<std::size(roster.players) && count<ids.size();++i) {
            const auto id=roster.players[i].identity;
            if((id>>52)==0x11 && (id&0xffffffffu) && std::find(ids.begin(),ids.end(),id)==ids.end())
                ids[count++]=id;
        }
    };
    collect(ui);
    if(session_ui)collect(*session_ui);
    for(size_t j=0;j<count;++j) {
        const auto id=ids[j];
        auto entry=std::find_if(cache.begin(),cache.end(),[&](const auto& e){return e.image.identity==id;});
        if(entry==cache.end()) {
            entry=std::find_if(cache.begin(),cache.end(),[&](const auto& e){
                return !e.image.identity || std::find(ids.begin(),ids.end(),e.image.identity)==ids.end();
            });
            if(entry==cache.end())continue;
            *entry={};
            entry->image.identity=id;
            auto& watch=avatar_watches[entry-cache.begin()];
            watch.changed.store(false);
            watch.identity.store(id);
        }
        auto& image=entry->image;
        const bool notified=avatar_watches[entry-cache.begin()].changed.exchange(false);
        if(!notified && now<image.retry_at)continue;
        if(!steam)GetModuleHandleExW(0,L"steam_api64.dll",&steam);
        if(!client)GetModuleHandleExW(0,L"steamclient64.dll",&client);
        if(steam && client) {
            RegisterAvatarCallback(steam);
            if(ReadRosterAvatar(steam,client,id,image,now,entry->next_request))image.ready=true;
        }
        image.retry_at=now+(image.ready?60000:1000);
    }
    if(client)FreeLibrary(client);
    if(steam)FreeLibrary(steam);
    for(size_t i=0;i<details.avatars.size();++i) {
        const auto id=i<ui.count?ui.players[i].identity:0;
        const auto entry=std::find_if(cache.begin(),cache.end(),[&](const auto& e){return id && e.image.identity==id;});
        if(entry!=cache.end())details.avatars[i]=entry->image;
        else if(details.avatars[i].identity)details.avatars[i]={};
    }
}


struct DisplayRoster {
    u64 manager{},session{},begin{},end{},lobby{},world{},characters{};
    u32 serial{};
    std::array<u64,6> members{},handles{},identities{},ids{};
    bool SameSession(const DisplayRoster& rhs) const noexcept {
        return manager==rhs.manager && session==rhs.session && begin==rhs.begin && end==rhs.end &&
            lobby==rhs.lobby && serial==rhs.serial &&
            members==rhs.members && handles==rhs.handles && identities==rhs.identities;
    }
};
bool ReadDisplayRoster(DisplayRoster& out) noexcept {
    const auto base=reinterpret_cast<u64>(GetModuleHandleW(nullptr));
    auto read=[](u64 object,u64 offset,auto& value) {
        SIZE_T copied{};
        return object>=0x10000 && object<=0x00007fffffffffffULL-offset-sizeof(value) &&
            ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(object+offset),
                              &value,sizeof(value),&copied) && copied==sizeof(value);
    };
    if(!read(base,rf::KickManagerCellRva,out.manager) || !read(out.manager,0x18,out.session) ||
       !read(out.session,0x68,out.begin) || !read(out.session,0x70,out.end) ||
       !read(out.session,0x328,out.serial) || !read(out.session,0x3f8,out.lobby) || !out.lobby ||
       out.end<out.begin || (out.end-out.begin)%8 || (out.end-out.begin)/8>out.ids.size())return false;
    for(size_t i=0;i<(out.end-out.begin)/8;++i) {
        if(!read(out.begin,i*8,out.members[i]))return false;
        if(!read(out.members[i],0xc8,out.identities[i]))return false;
        if((out.identities[i]>>52)!=0x11 || !(out.identities[i]&0xffffffffu))out.identities[i]=0;
        if(!read(out.members[i],0x68,out.handles[i]))out.handles[i]=0;
    }
    
    if(!read(base,0x477fdb8,out.world) || !read(out.world,0x40,out.characters))return true;
    u64 local{};
    if(!read(out.characters,0,local) || !local)return true;
    for(size_t slot=1;slot<=5;++slot) {
        u64 character{},network{},handle{};
        if(!read(out.characters,0x38*slot,character) || !character || character==local ||
           !read(character,0x1fd0,network) || !read(network,8,handle) || !handle)continue;
        const auto found=std::find(out.handles.begin(),out.handles.end(),handle);
        if(found==out.handles.end() || std::count(out.handles.begin(),out.handles.end(),handle)!=1)continue;
        const auto id=out.identities[found-out.handles.begin()];
        if((id>>52)==0x11 && (id&0xffffffffu) && std::count(out.identities.begin(),out.identities.end(),id)==1)
            out.ids[slot-1]=id;
    }
    return true;
}
u64 CurrentDisplayUser() noexcept {
    HMODULE steam=nullptr,client=nullptr;
    if(!GetModuleHandleExW(0,L"steam_api64.dll",&steam))return 0;
    u64 local=0;
    if(GetModuleHandleExW(0,L"steamclient64.dll",&client)) {
        __try {
            rf::NativeLocalUserMethods methods{};
            methods.user=rf::native_guard::steam_export<decltype(methods.user)>(steam,"SteamAPI_GetHSteamUser");
            methods.pipe=rf::native_guard::steam_export<decltype(methods.pipe)>(steam,"SteamAPI_GetHSteamPipe");
            methods.factory=rf::native_guard::steam_export<decltype(methods.factory)>(client,"CreateInterface");
            methods.read=&rf::native_guard::read_current;methods.check=&rf::native_guard::steam_virtual_check;
            rf::CopyNativeLocalUser(methods,local);
        } __except(EXCEPTION_EXECUTE_HANDLER){local=0;}
        FreeLibrary(client);
    }
    FreeLibrary(steam);
    return local;
}
void AddSessionDisplayRows(BsUiSnapshot& ui,bool names_needed) noexcept {
    DisplayRoster first{},second{};
    const auto local=CurrentDisplayUser();
    if(!local || !ReadDisplayRoster(first) || !ReadDisplayRoster(second) || !first.SameSession(second)){
        ui.count=0;
        return;
    }
    for(size_t i=0;i<first.ids.size();++i)
        if(first.world!=second.world || first.characters!=second.characters || first.ids[i]!=second.ids[i])first.ids[i]=0;
    rf::overlay::MergeDisplaySlots(ui,first.identities,first.ids,local);
    if(names_needed)PopulatePersonaNames(ui,true);
}

DWORD WINAPI Worker(PVOID) noexcept {
    try {
        const auto runtime_path = SiblingPath(L"dinput8.dll");
        if (runtime_path.empty()) { Trace(L"Cannot resolve sibling paths."); return 0; }
        Trace(runtime_path.c_str());
        
        constexpr bool initially_enabled=rf::settings::ProtectionEnabled;
        Runtime runtime;
        rf::IniReload ini_reload(runtime_path);
        auto files=rf::RuntimeFiles::Load(runtime_path);
        bool display_panel=files.preferences.values.display.health_enabled;
        if(!files.diagnostic.empty())Trace(files.diagnostic.c_str());
        const auto configure_names=[&](bool streamer) {
            rf::health_ui::SetStreamerMode(streamer);
            if(streamer && !rf::health_ui::InitializeNickname().installed) {
                files.Event("Streamer mode: native nickname unavailable; overlay aliases active.");
                return false;
            }
            return true;
        };
        bool nickname_ready=configure_names(files.loaded && files.preferences.values.display.streamer_mode);
        if(files.loaded)rf::overlay::ConfigurePresentation(files.preferences.values.display);
        if(!files.font_file.empty() && !rf::overlay::ConfigureFont(files.font_file.wstring()))Trace(L"Custom font loading failed; built-in font retained.");
        const auto& notification_sounds=files.sounds;
        NativeTraceFile trace_file;
        files.Event(files.loaded?"Rebuild worker started; presentation INI loaded; protection remains always on.":
            "Rebuild worker started; presentation INI unavailable; built-in defaults retained.");
        
        runtime.Load(runtime_path);
        if(files.loaded && !runtime.configure_policy)Trace(L"INI policy export missing; existing defaults retained.");
        if(files.loaded && runtime.configure_policy) {
            const auto& policy=files.preferences.values.game;
            const u32 flags=(policy.block_owner_flagged?1u:0u)|(policy.block_global_flagged?2u:0u)|(policy.flag_glitches?4u:0u);
            if(runtime.configure_policy(flags)!=1)Trace(L"INI policy rejected; existing defaults retained.");
        }
        rf::overlay::Publish(nullptr,false);
        const bool overlay_installed=rf::overlay::Initialize();
        Trace(overlay_installed?L"UI Present table bound; awaiting real frame counters.":L"UI Present binding failed; see ui_status error.");
        u64 last_ui_status=0;
        const char capabilities[]=u8"{\"type\":\"capabilities\",\"note\":\"当次raw值观察已接事件、NPC、抓取和装备参数；已提交规则的新增CHEATING统一接tag8声音，戒指新增GLITCHING保留原版tag9；独立DX11 UI已实现，是否取得实际帧见ui_status，仍非完整原版等价。补充防护安装后自动调度，无独立手动开关。\",\"equipment_sound_tag8_implemented\":true,\"native_equipment_notifications_called\":false,\"independent_game_ui_implemented\":true,\"original_ui_connected\":false,\"tag9_source_configured\":false,\"missing\":[\"完整原版菜单\",\"tag9声音启用/配置来源\",\"长期owned RawReceiveChain与完整自有epoch桥接\",\"原生对象强寿命/原子快照证明\"],\"live_validated\":false}\n";
        trace_file.Write(capabilities,sizeof(capabilities)-1);
        trace_file.Status(runtime,true);
        ReceiveFileLogState receive_file;
        rf::proxy::ProxyControlState state{};
        rf::proxy::InitializeProxyControl(state, initially_enabled);
        
        const rf::proxy::ProxyControlBackend backend{ &runtime, InstallRuntime, StopRuntime, YieldForRecovery };
        if (initially_enabled) {
            
            
            if(runtime.Load(runtime_path)) {
                const auto outcome=rf::proxy::HandleForegroundToggle(state,backend,true);
                if(!outcome.safe_to_report)for(;;)Sleep(1);
                trace_file.Operation(static_cast<u32>(outcome.action),outcome.initial_result,outcome.final_result);
                trace_file.Probe(runtime);trace_file.Status(runtime,true);
                ReportOperation(L"Startup BsGameInstall",outcome.initial_result);
                char install_result[120]{};sprintf_s(install_result,"Protection install returned %d; final result %d",outcome.initial_result,outcome.final_result);
                files.Event(install_result);
                if(outcome.initial_result==1) {
                    const rf::NotificationSoundBackend sound_backend{nullptr,NotificationFile,NotificationBeep};
                    rf::DispatchNotificationSound(6,notification_sounds,sound_backend);
                }
                if(outcome.recovery_stop_calls)ReportOperation(L"Startup recovery BsGameStop",outcome.final_result);
            } else trace_file.Failure("startup_runtime_load_or_exports",GetLastError());
        }
        rf::UiSnapshotCache display_cache;
        rf::overlay::Details details;
        AvatarCache avatar_cache{};
        rf::latency::PanelMonitor panel_monitor;
        details.flags=files.loaded?files.preferences.values.display.flags:7u;
        rf::HotkeyBindings bindings;bindings.keys=files.display_hotkeys;
        rf::LocalHotkeys display_keys;
        if(!display_keys.Configure(bindings,{details.flags,0})) {
            bindings.keys.fill(0);display_keys.Configure(bindings,{details.flags,0});Trace(L"Conflicting display hotkeys disabled.");
        }
        rf::KickPressLatch kick_key;bool kick_pending=false;
        rf::KickPressLatch window_key;
        unsigned captured_window_key=0;
        auto kick_binding=files.kick_hotkey;
        for(const auto key:bindings.keys)if(key && key==kick_binding){kick_binding=0;files.Event("F5 kick binding conflicts with a display key; kick binding disabled.");}
        u64 last_session_entered=0;
        rf::PlayerEventLog player_events;
        rf::CheatReasonLog cheat_reason_events;
        rf::GameLanguageObservation game_language{};
        u64 last_language_poll=0,next_reason_log=0;
        bool language_logged=false;
        rf::GameLanguage logged_language=rf::GameLanguage::English;
        bool logged_language_detected=false;
        u32 language_log_day=0;
        u64 last_service_ms=0;
        AddOverlayEvent(details,L"防护控制线程已启动；按配置热键切换显示。");
        Trace(L"Worker ready; presentation INI loaded separately; protection and F10 toggles remain disabled.");
        for (;;) {
            
            Sleep(10);
            DWORD foreground_pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&foreground_pid);
            const bool focused=foreground_pid==GetCurrentProcessId();
            rf::KeySnapshot keys{};
            if(focused)for(const auto key:bindings.keys)if(key)keys[key]=(GetAsyncKeyState(key)&0x8000)!=0;
            const unsigned chord=files.borderless_chord;
            const unsigned key=chord&255;
            const auto down=[](unsigned vk){return (GetAsyncKeyState(static_cast<int>(vk))&0x8000)!=0;};
            if(captured_window_key && (!focused || !down(captured_window_key)))captured_window_key=0;
            const unsigned modifiers=(down(VK_CONTROL)?0x100u:0u)|(down(VK_MENU)?0x200u:0u)|(down(VK_SHIFT)?0x400u:0u);
            const bool window_down=focused && key && down(key) && modifiers==(chord&~255u);
            if(window_key.Poll(window_down,focused))rf::overlay::RequestBorderlessToggle();
            if(window_down)captured_window_key=key;
            if(captured_window_key)keys[captured_window_key]=false;
            display_keys.Poll(keys,focused);details.flags=display_keys.State().flags;
            const bool kick_down=focused && kick_binding && kick_binding!=captured_window_key && (GetAsyncKeyState(kick_binding)&0x8000)!=0;
            if(kick_key.Poll(kick_down,focused))kick_pending=true;
            if(!focused)kick_pending=false;
            const auto service_now=GetTickCount64();
            if(service_now-last_service_ms<100)continue;
            last_service_ms=service_now;
            
            ini_reload.poll(service_now,files,[&](const rf::RuntimeFiles& next) {
                const auto& prefs=next.preferences.values;
                const auto& previous=files.preferences.values;
                rf::HotkeyBindings keys_next;keys_next.keys=next.display_hotkeys;
                rf::LocalHotkeys staged;
                const auto flags=details.flags^(previous.display.flags^prefs.display.flags);
                if(!staged.Configure(keys_next,{flags,display_keys.State().selected_tab}))return false;
                for(auto key:keys_next.keys)if(key && key==next.kick_hotkey)return false;
                if(!next.diagnostic.empty())return false;
                const bool policy_changed=!files.loaded || previous.game.block_global_flagged!=prefs.game.block_global_flagged ||
                    previous.game.flag_glitches!=prefs.game.flag_glitches;
                const auto policy=[](const rf::GamePreferences& g){return (g.block_global_flagged?2u:0u)|(g.flag_glitches?4u:0u);};
                if(policy_changed && (!runtime.configure_policy || runtime.configure_policy(policy(prefs.game))!=1))return false;
                if(next.font_file!=files.font_file && !rf::overlay::ConfigureFont(next.font_file.wstring())) {
                    if(policy_changed)runtime.configure_policy(policy(previous.game));
                    return false;
                }
                nickname_ready=configure_names(prefs.display.streamer_mode);
                rf::overlay::ConfigurePresentation(prefs.display);
                display_panel=prefs.display.health_enabled;
                if(keys_next.keys!=bindings.keys || flags!=details.flags){bindings=keys_next;display_keys=staged;details.flags=flags;}
                if(files.borderless_chord!=next.borderless_chord)window_key={};
                if(kick_binding!=next.kick_hotkey){kick_binding=next.kick_hotkey;kick_pending=false;kick_key=rf::KickPressLatch{};}
                return true;
            });
            if(kick_pending) {
                kick_pending=false;
                BsGameKickReport report{};report.size=sizeof(report);report.version=1;
                const int result=runtime.kick_flagged?runtime.kick_flagged(&report):0;
                char line[320]{};
                sprintf_s(line,"BS_F5_KICK_V1 ready=%d selected=%u attempted=%u native_true=%u native_false=%u stale=%u unavailable=%u faulted=%u local_disconnect=%u",
                    result,report.selected,report.attempted,report.native_true,report.native_false,report.stale,report.unavailable,report.faulted,report.local_disconnect);
                files.Event(line);
                AddOverlayEvent(details,result!=1?L"F5：防护或会话暂不可用。":
                    !report.selected?L"F5：当前没有可处理的标记玩家。":
                    !report.attempted?L"F5：标记玩家的会话不可用或已变化，未执行。":
                    report.local_disconnect?L"F5：非火主，按原版执行本机会话退出；结果见日志。":
                    L"F5：已处理标记玩家；本机调用结果见日志，未确认远端离开。");
            }
            if(!last_language_poll || service_now-last_language_poll>=5000) {
                game_language=rf::ReadGameLanguage();last_language_poll=service_now;
            }
            details.language=game_language.language;
            const auto reason_log_day=LocalCalendarDay();
            if(!language_logged || logged_language!=game_language.language || logged_language_detected!=game_language.detected || language_log_day!=reason_log_day) {
                const auto language_record=std::string("BS_GAME_LANGUAGE_V1 language=")+rf::GameLanguageCode(game_language.language)+
                    " detected="+(game_language.detected?"1":"0")+" source="+(game_language.source?game_language.source:"unavailable");
                if(files.TryEvent(language_record.c_str())){language_logged=true;logged_language=game_language.language;logged_language_detected=game_language.detected;language_log_day=reason_log_day;}
            }
            BsGameSessionReport session{sizeof(session),1,0,0,0};
            if(runtime.read_session && runtime.read_session(&session)==1 && session.entered>last_session_entered) {
                last_session_entered=session.entered;
                if(session.active) {
                    const rf::NotificationSoundBackend sound_backend{nullptr,NotificationFile,NotificationBeep};
                    rf::DispatchNotificationSound(7,notification_sounds,sound_backend);
                    files.Event("New lobby session accepted; session notification requested.");
                    AddOverlayEvent(details,L"已接受新的联机会话。");
                }
            }
            
            
            if(runtime.poll_supplement)runtime.poll_supplement();
            ReportReceiveEvents(runtime,receive_file,files);
            trace_file.Drain(runtime);
            trace_file.Status(runtime);
            
            DrainNotifications(runtime,trace_file,notification_sounds,files,details);
            BsCheatReasonSnapshot reason_ui{};reason_ui.size=sizeof(reason_ui);reason_ui.version=1;
            const int reason_result=runtime.read_cheat_reasons?runtime.read_cheat_reasons(&reason_ui):0;
            const bool reason_valid=reason_result==1 && rf::CheatReasonSnapshotValid(reason_ui);
            BsUiSnapshot ui{};ui.size=sizeof(ui);ui.version=1;
            const int ui_result=reason_valid?(ui=reason_ui.players.ui,1):(runtime.read_ui?runtime.read_ui(&ui):0);
            const bool ui_valid=ui_result==1;
            if(ui_valid)PopulatePersonaNames(ui);
            
            BsUiSnapshot check_ui{};check_ui.size=sizeof(check_ui);check_ui.version=1;
            BsCheatReasonSnapshot reason_check{};reason_check.size=sizeof(reason_check);reason_check.version=1;
            const int reason_check_result=reason_valid?runtime.read_cheat_reasons(&reason_check):0;
            const bool reasons_current=reason_valid && reason_check_result==1 && rf::CheatReasonSnapshotCurrent(reason_ui,reason_check);
            const int check_result=reason_valid?(reason_check_result==1 && rf::CheatReasonSnapshotValid(reason_check)?(check_ui=reason_check.players.ui,1):(reason_check_result==1?0:reason_check_result)):
                (ui_valid && runtime.read_ui?runtime.read_ui(&check_ui):0);
            const bool ui_current=ui_valid && check_result==1 && check_ui.enabled==ui.enabled &&
                check_ui.epoch==ui.epoch && check_ui.revision==ui.revision && (!reason_valid || reasons_current);
            if(ui_current) {
                details.reason_epoch=ui.epoch;details.reason_revision=ui.revision;details.reason_count=0;
                if(reasons_current) {
                    details.reason_count=reason_ui.reason_count;
                    for(u32 i=0;i<reason_ui.reason_count;++i)details.reasons[i]=reason_ui.reasons[i];
                }
            }
            
            
            if(reasons_current) {
                reason_ui.players.ui=ui;
                player_events.Poll(reason_ui.players,[&](const std::string& text){files.Event(text.c_str());});
                if(service_now>=next_reason_log) {
                    bool write_failed=false;
                    cheat_reason_events.Poll(reason_ui,game_language.language,reason_log_day,[&](const std::string& text){
                        const bool written=files.TryEvent(text.c_str());write_failed|=!written;return written;
                    });
                    if(write_failed)next_reason_log=service_now+1000;
                }
            } else if(runtime.read_player_log) {
                BsPlayerLogSnapshot log_ui{};log_ui.size=sizeof(log_ui);log_ui.version=1;
                if(runtime.read_player_log(&log_ui)==1) {
                    PopulatePersonaNames(log_ui.ui);
                    BsPlayerLogSnapshot log_check{};log_check.size=sizeof(log_check);log_check.version=1;
                    if(runtime.read_player_log(&log_check)==1 && rf::PlayerEventLog::Current(log_ui,log_check))
                        player_events.Poll(log_ui,[&](const std::string& text){files.Event(text.c_str());});
                }
            }
            
            const auto* visible=display_cache.Select(ui_current?&ui:nullptr,
                ui_result<0 || check_result<0 || (ui_valid && !ui.enabled) ||
                (ui_valid && check_result==1 && !ui_current),GetTickCount64());
            const bool panel_visible=display_panel && visible && visible->enabled;
            details.nickname_unavailable=!nickname_ready;
            BsUiSnapshot display{};
            if(visible)display=*visible;
            const bool show_rows=visible && display.enabled && ((details.flags&2u) || panel_visible);
            const bool want_avatars=display_panel && files.preferences.values.display.panel_avatar &&
                !files.preferences.values.display.streamer_mode;
            
            if(show_rows || want_avatars)AddSessionDisplayRows(display,show_rows);
            panel_monitor.Update(display,panel_visible,details);
            UpdateRosterAvatars(display,ui_valid?&ui:nullptr,avatar_cache,details,want_avatars);
            rf::overlay::Publish(visible?&display:nullptr,visible!=nullptr,&details);
            const auto ui_now=GetTickCount64();
            if(ui_now-last_ui_status>=5000) {
                const auto overlay=rf::overlay::ReadReport();char line[1024]{};
                const auto captions=rf::health_ui::ReadReport();
                u32 names=0,profiles=0;
                if(ui_current)for(u32 i=0;i<ui.count;++i){names+=(ui.players[i].known&4)?1u:0u;profiles+=(ui.players[i].known&1)?1u:0u;}
                const int n=sprintf_s(line,"{\"type\":\"ui_status\",\"installed\":%u,\"presents\":%llu,\"drawn\":%llu,\"busy\":%llu,\"failed\":%llu,\"error\":%u,\"snapshot_ok\":%s,\"members\":%u,\"persona_names\":%u,\"profiles\":%u,\"panel_players\":%u,\"head_health_installed\":%u,\"head_health_error\":%u,\"latency_display\":%s,\"steam_name_source_implemented\":true,\"live_validated\":false}\n",
                    overlay.installed,overlay.presents,overlay.drawn,overlay.busy,overlay.failed,overlay.error,
                    ui_current?"true":"false",ui_current?ui.count:0u,names,profiles,panel_visible?display.count:0u,captions.installed,captions.error,panel_visible?"true":"false");
                if(n>0)trace_file.Write(line,static_cast<DWORD>(n));last_ui_status=ui_now;
            }
        }
    } catch (...) {
        Trace(L"Runtime worker stopped after an exception; modules remain retained.");
        return 0;
    }
}

BOOL CALLBACK StartWorker(PINIT_ONCE, PVOID, PVOID*) noexcept {
    
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&proxy_module), &pinned)) {
        Trace(L"Cannot pin proxy; runtime worker disabled.");
        return TRUE;
    }
    const HANDLE thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
    else Trace(L"Cannot start runtime worker.");
    return TRUE;
}

void AfterForward(DWORD forwarded_error) noexcept {
    InitOnceExecuteOnce(&worker_once, StartWorker, nullptr, nullptr);
    SetLastError(forwarded_error);
}
void EnsureSystem() noexcept { InitOnceExecuteOnce(&system_once, InitializeSystem, nullptr, nullptr); }
HRESULT Missing() noexcept { SetLastError(system_error); return HRESULT_FROM_WIN32(system_error); }
}

extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE instance, DWORD version, REFIID iid, LPVOID* output, LPUNKNOWN outer) {
    EnsureSystem();
    const auto result = create_input ? create_input(instance, version, iid, output, outer) : Missing();
    AfterForward(GetLastError());
    return result;
}
extern "C" HRESULT WINAPI DllCanUnloadNow() {
    EnsureSystem();
    const auto result = can_unload ? can_unload() : Missing();
    AfterForward(GetLastError());
    return result;
}
extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID iid, LPVOID* output) {
    EnsureSystem();
    const auto result = get_class ? get_class(clsid, iid, output) : Missing();
    AfterForward(GetLastError());
    return result;
}
extern "C" HRESULT WINAPI DllRegisterServer() {
    EnsureSystem();
    const auto result = register_server ? register_server() : Missing();
    AfterForward(GetLastError());
    return result;
}
extern "C" HRESULT WINAPI DllUnregisterServer() {
    EnsureSystem();
    const auto result = unregister_server ? unregister_server() : Missing();
    AfterForward(GetLastError());
    return result;
}
extern "C" LPCDIDATAFORMAT WINAPI GetdfDIJoystick() {
    EnsureSystem();
    const auto result = joystick_format ? joystick_format() : nullptr;
    if (!joystick_format) SetLastError(system_error);
    AfterForward(GetLastError());
    return result;
}


BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        rf::graphics::ConfigureSystemSharedHeap();
        proxy_module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
