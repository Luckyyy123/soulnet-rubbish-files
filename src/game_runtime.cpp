#include "rf/builtin_settings.hpp"
#include "rf/rf_skill_watch.hpp"
#define BS_BUILD_DLL
#include "rf/preference_policy.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game.h"
#include "rf/config.h"
#include "rf/global_block_source.hpp"
#include "rf/steam_auth_source.hpp"
#include "rf/steam_lobby_values.hpp"
#include "rf/notification.h"
#include "rf/ui_snapshot.h"
#include "rf/local_patch.h"
#include "rf/receive_event_journal.h"
#include "rf/defense_kernel.h"
#include "rf/cheat_reasons.hpp"
#include "rf/protocol_reply.hpp"
#include "rf/item_pickup_request.hpp"
#include "rf/native_trace.h"
#include "rf/raw_receive_chain.hpp"
#include "rf/raw_presence_scheduler.hpp"
#include "rf/ct_supplement.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <atomic>
#include <limits>
#include "static_tables.inc"
#include "game_tables.inc"
#include "ct_gateway_templates.inc"
#include "native_decrypt_gateway.inc"
#include "rf/source_dispatch.hpp"
#include "source_dispatch_gateway.inc"
#include "source_binding_gateway.inc"
#include "binding_clear_gateway.inc"
#include "session_revoke_gateway.inc"
#include "session_assignment_gateway.inc"
#include "payload_origin_gateway.inc"
#include "lifecycle_retire_gateway.inc"
#include "source_dequeue_gateway.inc"
#include "source_selection_gateway.inc"
#include "queue_ordinary_gateway.inc"
#include "queue_delayed_gateway.inc"
#include "payload_free_0_gateway.inc"
#include "payload_free_1_gateway.inc"
#include "payload_free_2_gateway.inc"
#include "payload_free_3_gateway.inc"

#include "rf/source_selection.hpp"
#include "rf/source_queue_move.hpp"
#include "queue_move_0_gateway.inc"
#include "queue_move_1_gateway.inc"
#include "queue_move_2_gateway.inc"
#include "queue_move_3_gateway.inc"
#include "queue_move_4_gateway.inc"
#include "queue_move_5_gateway.inc"

#include "rf/raw_plain_frame.hpp"
#include "rf/raw_cipher_call.hpp"
#include "rf/raw_value_crypto.hpp"
#include "rf/raw_admission_policy.hpp"
#include "rf/member_observations.hpp"
#include "rf/native_member_identity.hpp"
#include "native_image_guard.hpp"
#include "rf/current_raw_session.hpp"
#include "rf/native_npc04_targets.hpp"
#include "rf/native_npc_policy_values.hpp"
#include "rf/native_coop_npc_values.hpp"
#include "rf/native_local_actor_values.hpp"
#include "rf/native_grab_values.hpp"
#include "rf/native_weapon_values.hpp"
#include "rf/npc_batch_parser.h"
#include "rf/native_local_user.hpp"
#include "rf/flagged_kick.hpp"
#include <vector>
#include <new>
#include "native_decrypt_crc.inc"
#ifdef BS_GAME_CONTROL_TESTING
#include "rf/game_control_test.h"
#endif
#ifdef BS_GAME_CALLBACK_TESTING
static bool (*global_block_test_lookup)(u64,bool&)=nullptr;
#include "rf/game_callback_test.h"
#endif

namespace {
constexpr u32 image_size=0x56f4000,stamp=0x639c4ddd,raw_rva=0x19954f5;
constexpr u32 arena_size=0x10000;

constexpr u32 prepared_patch_count=32;
static_assert(prepared_patch_count<=rf::LocalPatchCapacity);
const u8 raw_original[]={0x48,0x8b,0xc8,0x41,0xff,0x52,0x10};
const u8 raw_boundaries[]={0,3};
SRWLOCK control=SRWLOCK_INIT;
thread_local u32 in_callback=0;
std::atomic<FixedExperimental *> published_runtime{nullptr};
std::atomic<u32> recovery_error{0};

struct ExecutionCounters {
    std::atomic<u64> raw_entries{0},raw_deliveries{0},raw_boundary_drops{0},owned_policy_calls{0};
    std::atomic<u64> consume_entries{0},ingress_entries{0};
    std::atomic<u64> drain_entries{0},drain_reads{0},yield_entries{0},yield_budget_exits{0},copy_active{0},copy_skipped{0};
} execution;
struct CryptoCounters {
    std::atomic<u64> entries{0},original_calls{0},native_failures{0},checked{0};
    std::atomic<u64> dropped{0},modified{0},uncovered{0},stale{0};
} crypto_execution;
struct RawValueCounters {
    std::atomic<u64> attempts{0},source_unavailable{0},decode_unavailable{0},decoded{0},uncovered{0},dropped{0},reencoded{0},stale{0};
} raw_value_execution;
struct EquipmentCounters {
    std::atomic<u64> checks{0},ring_slot_updates{0},glitch_marks{0},timestamp_updates{0},anomaly_marks{0},team_rewrites{0};
} equipment_execution;
std::atomic<rf::OriginalProtocolSend> native_protocol_send{nullptr};
struct ProtocolReplyCounters {
    std::atomic<u64> requested{0},native_true{0},native_false{0},unavailable{0},stale{0},faulted{0};
} protocol_reply_execution;
struct ProtocolReplyIntent {bool requested=false;u64 member_generation=0;};
thread_local bool protocol_reply_busy=false;

static_assert(sizeof(BsGameEquipmentReport)==64,"Windows x64 equipment diagnostic ABI 1");
#ifdef BS_GAME_CALLBACK_TESTING
std::atomic<u64> equipment_test_clock{0}; 
#endif
SRWLOCK member_observation_gate=SRWLOCK_INIT;
rf::MemberObservations member_observations;

void* member_observation_manager=nullptr;
bool member_observation_manager_known=false;
struct QueuedNotification {rf::MemberObservations::Ticket ticket{};BsGameNotification value{};};
std::array<QueuedNotification,32> notification_queue{};
u32 notification_head=0,notification_count=0;
u64 notification_published=0,notification_delivered=0,notification_stale=0,notification_full=0;

void queue_notification(const rf::MemberObservations::Ticket& ticket,u64 generation,u32 tag,u32 flags,u32 message) noexcept {
    
    if(notification_count==notification_queue.size()){++notification_full;return;}
    auto& item=notification_queue[(notification_head+notification_count)%notification_queue.size()];
    item.ticket=ticket;item.value={tag,message,flags,0,++notification_published,generation};++notification_count;
}

rf::MemberObservations raw_member_observations;
bool selected_raw_member_source=false;
rf::RawMatchmakingAccessor raw_matchmaking_getter=nullptr;
u64 raw_npc_gate_cell=0;
u64 raw_npc_world_cell=0;
u64 raw_game_data_cell=0;
u64 raw_weapon_param_cell=0;
u64 item_request_manager_cell=0;
rf::NativeLocalUserMethods native_local_user_methods;
rf::RawLocalUserAccessor raw_local_user_getter=nullptr;
bool copy_current_local_user(u64& out) {
    __try {return rf::CopyNativeLocalUser(native_local_user_methods,out);}
    __except(EXCEPTION_EXECUTE_HANDLER){out=0;return false;}
}
bool copy_friend_relationship(const rf::NativeLocalUserMethods& methods,u64 identity,int& out) noexcept {
    __try {return rf::CopyNativeFriendRelationship(methods,identity,out);}
    __except(EXCEPTION_EXECUTE_HANDLER){out=-1;return false;}
}
bool copy_current_friend_relationship(u64 identity,int& out) noexcept {
    return copy_friend_relationship(native_local_user_methods,identity,out);
}


std::atomic<u32> animation_fact_setting{0};

std::atomic<u32> raw_admission_setting{0};
std::atomic<u32> requested_policy{rf::DefaultPolicyFlags};
std::atomic<bool> member_observation_dirty{true};
std::atomic<u64> member_observation_missed{0};
rf::NativeMemberIdentityMethods native_member_identity_methods;
std::atomic<u64> routing_generation{2};
std::atomic<u64> auth_applied{0},auth_ignored{0};
void consume_auth_response(const rf::SteamAuthResponse&) noexcept;
std::atomic<u64> lobby_seeded{0},lobby_ignored{0};
void consume_lobby_enter(const rf::SteamLobbyEnter&) noexcept;
struct LobbyObservationContext {u64 lobby=0,local_identity=0,host=0;};
LobbyObservationContext lobby_observation_context{}; 
u64 lobby_publication_revision=0; 
u64 lobby_entered=0; 
std::atomic<u64> lobby_change_joined{0},lobby_change_removed{0},lobby_change_ignored{0};
void consume_lobby_change(const rf::SteamLobbyChange&) noexcept;
struct MemberBlockTickets {rf::MemberObservations::Ticket raw{},consume{};};

MemberBlockTickets capture_member_block_tickets(u64 identity) noexcept {
    MemberBlockTickets tickets{raw_member_observations.Begin(identity),member_observations.Begin(identity)};
    tickets.raw.retained_source=identity!=0;tickets.consume.retained_source=identity!=0;return tickets;
}
void initialize_member_blocks(const MemberBlockTickets&,u64 routing) noexcept;
static_assert(decltype(routing_generation)::is_always_lock_free,"Routing generation must not acquire hidden locks");
static_assert(decltype(published_runtime)::is_always_lock_free,"Recovery disable must not acquire a hidden lock");
static_assert(decltype(recovery_error)::is_always_lock_free,"Recovery reporting must not acquire a hidden lock");
#ifdef BS_GAME_CONTROL_TESTING
volatile LONG control_attempts{};
#endif
struct ControlGuard {
    bool held;
    ControlGuard(){
#ifdef BS_GAME_CONTROL_TESTING
        InterlockedIncrement(&control_attempts);
#endif
        held=TryAcquireSRWLockExclusive(&control)!=FALSE;
    }
    ~ControlGuard(){if(held)ReleaseSRWLockExclusive(&control);}
};
struct Adapter {
    u8 *base{},*arena{};
    FixedExperimental *runtime{};
    BsContext *extensions{};
    std::array<FixedExperimentalLifecycle,4> lifecycle{};
    std::array<rf::CodePatch,rf::LocalPatchCapacity> patches{};
    std::array<std::array<u8,64>,rf::LocalPatchCapacity> replacements{};
    std::array<PRUNTIME_FUNCTION,rf::LocalPatchCapacity> unwind{};
    u32 patch_count{},unwind_count{},state=BS_GAME_COLD,failed_rva{},system_error{};
    bool installed{},prepared{},restart_required{},ownership_known=true;
    u64 operation_id{};
};
Adapter adapter;
u8* ct_copy_forward=nullptr;
u8* ct_copy_skip=nullptr;
#ifdef BS_GAME_TESTING
u8 *test_image{};
#endif
#ifdef BS_GAME_CONTROL_TESTING
rf::GameControlTestBackend *test_backend{};
#endif
u64 advance_routing_generation() {
    auto value=routing_generation.load(std::memory_order_acquire);
    while(value) {
        const u64 next=value>=(std::numeric_limits<u64>::max)()-1?0:(value&~u64{1})+2;
        if(routing_generation.compare_exchange_weak(value,next,std::memory_order_acq_rel))return next;
    }
    return false; 
}
int enable_runtime(u64 request_generation,u64 source_epoch) {
    if(!request_generation || rf::RoutingGenerationActive(request_generation)) {
        adapter.state=BS_GAME_ERROR;adapter.system_error=ERROR_ARITHMETIC_OVERFLOW;return 0;
    }
    const auto enabled_generation=request_generation|1;
    if(!routing_generation.compare_exchange_strong(request_generation,enabled_generation,std::memory_order_acq_rel)) {
        adapter.state=BS_GAME_ERROR;adapter.system_error=ERROR_BUSY;return 0;
    }
    
    (void)rf::StartSourceDispatchObservation(source_epoch);
    InterlockedExchange(reinterpret_cast<volatile LONG *>(&adapter.runtime->basic.enabled),1);
    if(routing_generation.load(std::memory_order_acquire)!=enabled_generation) {
        InterlockedExchange(reinterpret_cast<volatile LONG *>(&adapter.runtime->basic.enabled),0);
        adapter.state=BS_GAME_ERROR;adapter.system_error=ERROR_BUSY;return 0;
    }
#ifndef BS_GAME_TESTING
    rf::StartSteamLobbySource(&consume_lobby_enter);
    rf::StartSteamLobbyChangeSource(&consume_lobby_change);
    rf::StartSteamAuthSource(&consume_auth_response);
#endif
    return 1;
}
u64 disable_runtime(u64* source_epoch=nullptr) {
    
    member_observation_dirty.store(true,std::memory_order_release);
    const auto generation=advance_routing_generation();
    const auto closed_epoch=rf::CancelSourceDispatchObservation();
    if(source_epoch)*source_epoch=closed_epoch;
    if(auto *runtime=published_runtime.load(std::memory_order_acquire))
        InterlockedExchange(reinterpret_cast<volatile LONG *>(&runtime->basic.enabled),0);
    return generation;
}
bool pending_recovery() {
#ifdef BS_GAME_CONTROL_TESTING
    if(test_backend)return test_backend->pending_recovery(test_backend->context);
#endif
    return rf::LocalPatchRecoveryRequired();
}
using rf::native_guard::readable_data_page;
using rf::native_guard::query_native_range;
using rf::native_guard::image_code_in;
using rf::native_guard::game_virtual_check;
using rf::native_guard::steam_virtual_check;
bool raw_virtual_check(u64 table,u64 slot,u64 target) noexcept {
#ifdef BS_GAME_TESTING
    if(test_image)return image_code_in(target,GetModuleHandleW(nullptr));
#endif
    return steam_virtual_check(table,slot,target) || game_virtual_check(table,slot,target);
}
bool read_native_root(u64 address,u64& target) noexcept {
    target=0;
    MEMORY_BASIC_INFORMATION region{};
    if(!query_native_range(address,8,region) || !readable_data_page(region.Protect))return false;
#ifdef BS_GAME_TESTING
    if(!test_image)
#endif
    if(region.Type!=MEM_IMAGE || region.AllocationBase!=GetModuleHandleW(nullptr))return false;
    SIZE_T read=0;
    u64 value=0;
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),&value,8,&read) ||
       read!=8 || (value && (!query_native_range(value,1,region) || !readable_data_page(region.Protect))))return false;
    target=value;
    return true;
}
int guarded_read(void *,u64 address,void *out,u32 size) {
    
    const bool root=size==8 && address && (address==raw_npc_gate_cell || address==raw_npc_world_cell ||
        address==raw_game_data_cell || address==raw_weapon_param_cell || address==item_request_manager_cell ||
        address==native_member_identity_methods.expected_type_slot);
    if(root){
        u64 target=0;
        if(!read_native_root(address,target))return 0;
        std::memcpy(out,&target,8);
        return 1;
    }
    SIZE_T read=0;
    return address && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void *>(address),out,size,&read) && read==size;
}
void configure_animation_facts() noexcept {
    
#ifdef BS_GAME_TESTING
    animation_fact_setting.store(0,std::memory_order_release);
    raw_admission_setting.store(0,std::memory_order_release);
#else
    const auto settings=rf::SettingsForPolicy(requested_policy.load(std::memory_order_acquire));
    animation_fact_setting.store(settings.animation,std::memory_order_release);
    raw_admission_setting.store(settings.raw,std::memory_order_release);
#endif
}
bool copy_animation_facts(u32 message,BsDefenseFacts& facts,bool equipment=false) noexcept {
    facts={};const auto setting=animation_fact_setting.load(std::memory_order_acquire);
    if((message!=0x18 && !(equipment && message==0xc)) || !(setting&2u))return false;
    FILETIME time{};GetSystemTimePreciseAsFileTime(&time);
    const auto ticks=(static_cast<u64>(time.dwHighDateTime)<<32)|time.dwLowDateTime;
    constexpr u64 UnixEpochTicks=116444736000000000ULL;
    if(ticks<UnixEpochTicks)return false;
    facts.size=sizeof(facts);facts.version=1;facts.available=equipment?BS_FACT_EQUIPMENT_TIMING:BS_FACT_EQUIPMENT;
    
    
    
    facts.equipment.now_ms=(ticks-UnixEpochTicks)/10000;
#ifdef BS_GAME_CALLBACK_TESTING
    if(equipment && equipment_test_clock.load(std::memory_order_relaxed))
        facts.equipment.now_ms=equipment_test_clock.load(std::memory_order_relaxed);
#endif
    facts.equipment.detect_glitches=setting&1u;return true;
}

u64 observe_callback_identity(void* wrapper) {
    u64 sid=0;rf::CopyRetainedNativeMemberIdentity(native_member_identity_methods,wrapper,sid);return sid;
}
bool lock_member_observations(bool invalidate_on_miss=false) noexcept {
    
    if(!TryAcquireSRWLockExclusive(&member_observation_gate)) {
        
        if(invalidate_on_miss)member_observation_dirty.store(true,std::memory_order_release);
        member_observation_missed.fetch_add(1,std::memory_order_relaxed);return false;
    }
    if(member_observation_dirty.exchange(false,std::memory_order_acq_rel)) {
        member_observations.Reset();raw_member_observations.Reset();
        member_observation_manager=nullptr;member_observation_manager_known=false;
        lobby_observation_context={};
    }
    return true;
}
void consume_lobby_enter(const rf::SteamLobbyEnter& event) noexcept {
    const auto routing=routing_generation.load(std::memory_order_acquire);
    if(event.response!=1 || !event.lobby || pending_recovery() || !rf::RoutingGenerationActive(routing) ||
       !lock_member_observations(true)){lobby_ignored.fetch_add(1,std::memory_order_relaxed);return;}
    const auto before=raw_member_observations.Begin(0);
    const auto publication=lobby_publication_revision;
    ReleaseSRWLockExclusive(&member_observation_gate);
    rf::SteamLobbyMembers values{};bool copied=false;
    
    
    __try {copied=rf::CopySteamLobbyMembers(event,raw_matchmaking_getter,raw_local_user_getter,&guarded_read,values,
        native_member_identity_methods.steam_check);}
    __except(EXCEPTION_EXECUTE_HANDLER){copied=false;}
    if(!copied || !lock_member_observations(true)){lobby_ignored.fetch_add(1,std::memory_order_relaxed);return;}
    const auto after=raw_member_observations.Begin(0);
    if(pending_recovery() || routing_generation.load(std::memory_order_acquire)!=routing ||
       before.epoch!=after.epoch || before.revision!=after.revision || publication!=lobby_publication_revision) {
        ReleaseSRWLockExclusive(&member_observation_gate);lobby_ignored.fetch_add(1,std::memory_order_relaxed);return;
    }
    
    
    const bool can_publish=lobby_publication_revision!=(std::numeric_limits<u64>::max)();
    if(can_publish)++lobby_publication_revision;
    if(values.lobby!=lobby_observation_context.lobby && lobby_entered!=(std::numeric_limits<u64>::max)())++lobby_entered;
    lobby_observation_context={values.lobby,values.local_identity,can_publish?values.host:0};
    for(u32 i=0;i<values.count;++i) {
        const bool raw=raw_member_observations.ObserveLobbyMember(values.identities[i]);
        const bool consume=member_observations.ObserveLobbyMember(values.identities[i]);
            if(raw && consume)member_observations.PairDisplayRow(values.identities[i],raw_member_observations);
        if(raw || consume)lobby_seeded.fetch_add(1,std::memory_order_relaxed);
    }
    
    
    std::array<MemberBlockTickets,DEFENSE_PEERS> block_tickets{};
    for(u32 i=0;i<values.count;++i)block_tickets[i]=capture_member_block_tickets(values.identities[i]);
    ReleaseSRWLockExclusive(&member_observation_gate);
    for(u32 i=0;i<values.count;++i)initialize_member_blocks(block_tickets[i],routing);
}
void consume_lobby_change(const rf::SteamLobbyChange& event) noexcept {
    const auto routing=routing_generation.load(std::memory_order_acquire);
    if(pending_recovery() || !rf::RoutingGenerationActive(routing) || !lock_member_observations(true)) {
        lobby_change_ignored.fetch_add(1,std::memory_order_relaxed);return;
    }
    const auto action=rf::ClassifySteamLobbyChange(event.state);
    bool accepted=false;
    MemberBlockTickets block_tickets{};
    if(!pending_recovery() && routing_generation.load(std::memory_order_acquire)==routing &&
       lobby_observation_context.lobby && event.lobby==lobby_observation_context.lobby &&
       event.member && event.member!=lobby_observation_context.local_identity) {
        
        
        if(action==rf::SteamLobbyChangeAction::Join) {
            const bool raw=raw_member_observations.ObserveLobbyMember(event.member,false);
            const bool consume=member_observations.ObserveLobbyMember(event.member,false);
            if(raw && consume)member_observations.PairDisplayRow(event.member,raw_member_observations);
            accepted=raw || consume;
            if(accepted) {
                lobby_change_joined.fetch_add(1,std::memory_order_relaxed);
                block_tickets=capture_member_block_tickets(event.member);
            }
        } else if(action==rf::SteamLobbyChangeAction::Leave) {
            const bool raw=raw_member_observations.RemoveLobbyMember(event.member);
            const bool consume=member_observations.RemoveLobbyMember(event.member);
            accepted=raw || consume;
            if(accepted)lobby_change_removed.fetch_add(1,std::memory_order_relaxed);
        }
    }
    if(!accepted)lobby_change_ignored.fetch_add(1,std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&member_observation_gate);
    if(accepted && action==rf::SteamLobbyChangeAction::Join)initialize_member_blocks(block_tickets,routing);
}
void consume_auth_response(const rf::SteamAuthResponse& value) noexcept {
    const auto routing=routing_generation.load(std::memory_order_acquire);
    if(value.response==6 || !value.identity || pending_recovery() || !rf::RoutingGenerationActive(routing)) {
        auth_ignored.fetch_add(1,std::memory_order_relaxed);return;
    }
    if(!lock_member_observations(true)){auth_ignored.fetch_add(1,std::memory_order_relaxed);return;}
    const auto raw_generation=raw_member_observations.CurrentAuthGeneration(value.identity);
    const auto consume_generation=member_observations.CurrentAuthGeneration(value.identity);
    auto block_tickets=capture_member_block_tickets(value.identity);
    if(!raw_generation)block_tickets.raw={};
    if(!consume_generation)block_tickets.consume={};
    ReleaseSRWLockExclusive(&member_observation_gate);
    if(!raw_generation && !consume_generation){auth_ignored.fetch_add(1,std::memory_order_relaxed);return;}
    int relationship=-1,global=-1;
    if(value.response==0 && value.owner!=value.identity) {
        copy_current_friend_relationship(value.owner,relationship);
        
        
        if(relationship>=0 && static_cast<u32>(relationship)-5u>=2u) {
            bool matched=false,available=false;
#ifdef BS_GAME_CALLBACK_TESTING
            if(global_block_test_lookup)available=global_block_test_lookup(value.owner,matched);
            else
#endif
            available=rf::CopyGlobalBlockMatch(value.owner,matched);
            if(available)global=matched?1:0;
        }
    }
    if(!lock_member_observations(true)){auth_ignored.fetch_add(1,std::memory_order_relaxed);return;}
    bool applied=false;
    if(!pending_recovery() && routing_generation.load(std::memory_order_acquire)==routing &&
       !member_observation_dirty.load(std::memory_order_acquire)) {
        
        
        applied=raw_member_observations.ApplyAuthResponse(value.identity,raw_generation,value.response,value.owner,relationship,global);
        applied=member_observations.ApplyAuthResponse(value.identity,consume_generation,value.response,value.owner,relationship,global)||applied;
    }
    ReleaseSRWLockExclusive(&member_observation_gate);
    
    
    if(applied)initialize_member_blocks(block_tickets,routing);
    (applied?auth_applied:auth_ignored).fetch_add(1,std::memory_order_relaxed);
}
rf::MemberObservations::Ticket begin_member_observation(void* manager,void* identity,rf::NativeMemberIdentityLease* lease,bool& observation_busy) {
    observation_busy=false;
    
    
    
    if(!lock_member_observations()){observation_busy=true;return {};}
    auto ticket=member_observations.Begin(0);
    if(member_observation_manager_known && manager!=member_observation_manager) {
        
        ticket.retained_source=true;ticket.owner=nullptr;
        member_observation_missed.fetch_add(1,std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&member_observation_gate);return ticket;
    }
    ReleaseSRWLockExclusive(&member_observation_gate);
    
    
    rf::CopyRetainedNativeMemberIdentity(native_member_identity_methods,identity,ticket.identity,lease);
    ticket.retained_source=ticket.identity!=0;
    if(ticket.retained_source && lock_member_observations()) {
        
        
        (void)member_observations.BindRetainedRow(ticket);
        ReleaseSRWLockExclusive(&member_observation_gate);
    }
    return ticket;
}
struct DirectBlockValues {
    u64 member_generation=0;
    int relationship=-1,global_block=-1;
};
DirectBlockValues copy_direct_block_values(rf::MemberObservations& records,
        const rf::MemberObservations::Ticket& ticket,u64 routing,bool consume,u64 expected_generation=0,bool pending_control=false) noexcept {
    DirectBlockValues values{};
    
    
    if(!ticket.retained_source || !ticket.identity || pending_recovery() ||
       !rf::RoutingGenerationActive(routing) || routing_generation.load(std::memory_order_acquire)!=routing ||
       !lock_member_observations())return values;
    ConnectionState source{};
    if(!pending_recovery() && !member_observation_dirty.load(std::memory_order_acquire) &&
       routing_generation.load(std::memory_order_acquire)==routing &&
       
       (consume?records.ObserveRetainedDelivery(ticket):(pending_control || records.PolicyState(ticket)!=nullptr)) &&
       records.CopyPolicyCandidate(ticket,source) && (!expected_generation || source.generation==expected_generation)) {
        values.member_generation=source.generation;
        values.relationship=records.Relationship(ticket);values.global_block=records.GlobalBlock(ticket);
    }
    ReleaseSRWLockExclusive(&member_observation_gate);
    if(!values.member_generation)return values;
    // Steam relationship 5 or 6 sets the individual block bit.
    if(values.relationship<0)copy_current_friend_relationship(ticket.identity,values.relationship);
    if(values.relationship>=0 && static_cast<u32>(values.relationship)-5u>=2u && values.global_block<0) {
        bool matched=false,available=false;
#ifdef BS_GAME_CALLBACK_TESTING
        if(global_block_test_lookup)available=global_block_test_lookup(ticket.identity,matched);
        else
#endif
        available=rf::CopyGlobalBlockMatch(ticket.identity,matched);
        if(available)values.global_block=matched?1:0;
    }
    return values;
}

DirectBlockValues apply_direct_block_values(rf::MemberObservations& records,
        const rf::MemberObservations::Ticket& ticket,ConnectionState& candidate,const DirectBlockValues& observed) noexcept {
    DirectBlockValues values{};
    ConnectionState current{};
    if(!records.CopyPolicyCandidate(ticket,current) || !observed.member_generation || current.generation!=observed.member_generation ||
       candidate.generation!=observed.member_generation)return values;
    values=observed;
    
    const auto relationship=records.Relationship(ticket),global=records.GlobalBlock(ticket);
    if(relationship>=0)values.relationship=relationship;
    if(global>=0)values.global_block=global;
    if(values.relationship>=0 && static_cast<u32>(values.relationship)-5u<2u)
        candidate.profile.flags|=rf::wire::kRawFlagUnconditionalDrop;
    else if(values.relationship>=0 && values.global_block==1)
        candidate.profile.flags|=rf::wire::kRawFlagGlobalBlocked;
    return values;
}
void commit_direct_block_values(rf::MemberObservations& records,
        const rf::MemberObservations::Ticket& ticket,const DirectBlockValues& values) noexcept {
    records.CommitRelationship(ticket,values.member_generation,values.relationship);
    records.CommitGlobalBlock(ticket,values.member_generation,values.global_block);
}
void initialize_member_blocks(const MemberBlockTickets& tickets,u64 routing) noexcept {
    auto initialize=[&](rf::MemberObservations& records,const rf::MemberObservations::Ticket& ticket) noexcept {
        
        
        const auto observed=copy_direct_block_values(records,ticket,routing,false);
        if(!observed.member_generation || !lock_member_observations())return;
        auto* state=records.PolicyState(ticket);
        if(state && state->generation==observed.member_generation && !pending_recovery() &&
           !member_observation_dirty.load(std::memory_order_acquire) &&
           routing_generation.load(std::memory_order_acquire)==routing) {
            
            auto candidate=*state;
            const auto values=apply_direct_block_values(records,ticket,candidate,observed);
            *state=candidate;commit_direct_block_values(records,ticket,values);
        }
        ReleaseSRWLockExclusive(&member_observation_gate);
    };
    initialize(raw_member_observations,tickets.raw);
    initialize(member_observations,tickets.consume);
}
std::atomic_flag block_refresh_busy=ATOMIC_FLAG_INIT;
u64 block_refresh_last_ms=0; 
void refresh_member_blocks(const rf::NativeLocalUserMethods& methods,u64 routing,u64 now_ms) noexcept {
    if(!rf::RoutingGenerationActive(routing) || pending_recovery() ||
       routing_generation.load(std::memory_order_acquire)!=routing || block_refresh_busy.test_and_set(std::memory_order_acquire))return;
    struct BusyGuard {~BusyGuard(){block_refresh_busy.clear(std::memory_order_release);}} busy;
    if(block_refresh_last_ms && now_ms>=block_refresh_last_ms &&
       now_ms-block_refresh_last_ms<rf::settings::BlockRelationshipRefreshMs)return;
    struct Value {
        rf::MemberObservations* records=nullptr;
        rf::MemberObservations::Ticket ticket{};
        u64 generation=0,owner=0;
    };
    std::array<Value,DEFENSE_PEERS*2> values{};u32 count=0;
    if(!lock_member_observations())return;
    auto snapshot=[&](rf::MemberObservations& records) noexcept {
        records.VisitJoined([&](u32,const rf::MemberObservations::Row& row) noexcept {
            if(!row.generation || count>=values.size())return;
            auto ticket=records.Begin(row.identity);ticket.retained_source=true;
            values[count++]={&records,ticket,row.generation,row.auth_owner};
        });
    };
    if(!pending_recovery() && routing_generation.load(std::memory_order_acquire)==routing) {
        snapshot(raw_member_observations);snapshot(member_observations);
    }
    ReleaseSRWLockExclusive(&member_observation_gate);
    if(!count)return;
    block_refresh_last_ms=now_ms;
    auto global_match=[](u64 identity,int relationship) noexcept {
        if(relationship<0 || static_cast<u32>(relationship)-5u<2u)return -1;
        bool matched=false,available=false;
#ifdef BS_GAME_CALLBACK_TESTING
        if(global_block_test_lookup)available=global_block_test_lookup(identity,matched);
        else
#endif
        available=rf::CopyGlobalBlockMatch(identity,matched);
        return available?(matched?1:0):-1;
    };
    for(u32 i=0;i<count;++i) {
        const auto& value=values[i];
        if(pending_recovery() || routing_generation.load(std::memory_order_acquire)!=routing)break;
        
        int relationship=-1,owner_relationship=-1;
        copy_friend_relationship(methods,value.ticket.identity,relationship);
        const int global=global_match(value.ticket.identity,relationship);
        if(value.owner && value.owner!=value.ticket.identity)
            copy_friend_relationship(methods,value.owner,owner_relationship);
        const int owner_global=global_match(value.owner,owner_relationship);
        if(!lock_member_observations())continue;
        if(!pending_recovery() && !member_observation_dirty.load(std::memory_order_acquire) &&
           routing_generation.load(std::memory_order_acquire)==routing)
            value.records->RefreshBlockValues(value.ticket,value.generation,value.owner,
                relationship,owner_relationship,global,owner_global);
        ReleaseSRWLockExclusive(&member_observation_gate);
    }
}
constexpr u64 StagingObservationBudget=4ull*rf::handoff::MaxPayload;
std::atomic<u64> staging_requested_bytes{},staging_peak_bytes{},staging_over_budget{};

constexpr bool payload_address_range_valid(u64 address,u64 bytes) noexcept {
    return address && (!bytes || bytes-1<=(std::numeric_limits<u64>::max)()-address);
}
static_assert(payload_address_range_valid((std::numeric_limits<u64>::max)(),1));
static_assert(!payload_address_range_valid((std::numeric_limits<u64>::max)(),2));

void observe_staging(u32 bytes,u32 message,u64 generation,u32& charge) noexcept {
    charge=bytes;
    const auto current=staging_requested_bytes.fetch_add(bytes,std::memory_order_relaxed)+bytes;
    auto peak=staging_peak_bytes.load(std::memory_order_relaxed);
    while(current>peak && !staging_peak_bytes.compare_exchange_weak(peak,current,std::memory_order_relaxed)) {}
    const auto over=current>StagingObservationBudget
        ? staging_over_budget.fetch_add(1,std::memory_order_relaxed)+1 : 0;
    if(current>peak || (over && !(over&(over-1)))) {
        const auto crossings=staging_over_budget.load(std::memory_order_relaxed);
        rf::PublishNativeTrace(8,4,staging_peak_bytes.load(std::memory_order_relaxed),
            nullptr,nullptr,generation,message,static_cast<u32>(StagingObservationBudget),
            static_cast<u32>(crossings>(std::numeric_limits<u32>::max)()
                ? (std::numeric_limits<u32>::max)() : crossings),bytes);
    }
}

void finish_staging(u32& charge) noexcept {
    if(charge){
        staging_requested_bytes.fetch_sub(charge,std::memory_order_relaxed);
        charge=0;
    }
}

u32 complete_member_policy(const rf::MemberObservations::Ticket& ticket,u32 message,u8* packet,u32 bytes,u64 generation,u32& staging_charge,int* outcome,ProtocolReplyIntent* reply=nullptr,bool account_result=true,
    const rf::NativeMemberIdentityLease* source_identity=nullptr,void* source_wrapper=nullptr,u16* throw_source_sid=nullptr) noexcept {
    *outcome=BS_UNCOVERED;
    if(reply)*reply={};
    if(!bytes || !packet || bytes>rf::handoff::MaxPayload)return bytes;
    if(!ticket.retained_source) {
        if(lock_member_observations()) {
            member_observations.Complete(ticket,bytes);
            ReleaseSRWLockExclusive(&member_observation_gate);
        }
        return bytes;
    }
    try {
        
        if(!payload_address_range_valid(reinterpret_cast<u64>(packet),bytes)){*outcome=BS_DROP;return 0;}
        observe_staging(bytes,message,generation,staging_charge);
        std::vector<u8> staged(bytes);
        if(!guarded_read(nullptr,reinterpret_cast<u64>(packet),staged.data(),bytes)){
            *outcome=BS_DROP;
            return 0;
        }
        const auto direct_block=copy_direct_block_values(member_observations,ticket,generation,true);
        
        
        LobbyObservationContext authority{};u64 authority_publication=0;bool authority_captured=false;
        if((message==4 || message==0x0e || message==0x15 || message==0x31 || message==0x46) && lock_member_observations()) {
            if(!member_observations.Retired(ticket) && !member_observation_dirty.load(std::memory_order_acquire)) {
                authority=lobby_observation_context;authority_publication=lobby_publication_revision;
                authority_captured=authority.lobby && authority.host;
            }
            ReleaseSRWLockExclusive(&member_observation_gate);
        }
        const bool authority_relation=authority_captured && authority.local_identity;
        const bool authority_is_host=authority_relation && authority.local_identity==authority.host;
        
        
        BsDefenseFacts equipment_values{};
        u8 observed_weapon_slots=0;
        const bool full_weapon_values=message==0xc && bytes==0x90 &&
            rf::CopyWeaponUpgradeValues(&guarded_read,nullptr,raw_weapon_param_cell,
                staged.data(),bytes,equipment_values.equipment,&observed_weapon_slots);
        
        
        
        rf::LocalOnlineValue local_online{};
        const bool have_local_online=message==0x1f && bytes==12 && raw_game_data_cell &&
            rf::CopyLocalOnlineValue(&guarded_read,nullptr,raw_game_data_cell,local_online);
        // Reject packets targeting the local SteamID before parsing target counts.
        
        rf::LocalActorValues local_actor{};
        const bool need_actor_sid=message==0x1c && bytes==0x78;
        const bool need_event_area=(message==0x0e && bytes==20) || (message==0x31 && authority_is_host);
        const bool have_local_actor=(need_actor_sid || need_event_area) && raw_npc_world_cell &&
            rf::CopyLocalActorValues(&guarded_read,nullptr,raw_npc_world_cell,need_actor_sid,need_event_area,local_actor);
        // Session type controls the duplicate DeadEvent exemption.
        
        u32 event_session_type=0;
        const bool have_event_session_type=message==0x0e && bytes==20 && raw_game_data_cell &&
            rf::CopyEventSessionType(&guarded_read,nullptr,raw_game_data_cell,event_session_type);
        
        rf::LocalGrabValues local_grab{};
        const bool critical_damage=message==0x14 && rf::critical::IsDamage(staged.data(),bytes);
        const bool melee_hit=message==0x14 && rf::critical::IsOrdinaryMelee(staged.data(),bytes);
        const bool have_local_grab=((message==0x12 && bytes==0x30) || critical_damage || melee_hit) && raw_npc_world_cell &&
            rf::CopyLocalGrabValues(&guarded_read,nullptr,raw_npc_world_cell,local_grab);
        
        
        const auto npc_values=rf::CopyNativeNpcPolicyValues(&guarded_read,nullptr,raw_npc_world_cell,raw_npc_gate_cell,
            game_protected_npcs,static_cast<u32>(std::size(game_protected_npcs)),message,staged.data(),bytes,authority_is_host);
        const auto& damage_target=npc_values.targets;
        const bool have_damage_target=message==0x15 && npc_values.targets_complete;
        const bool damage_player_group=message==0x15 && npc_values.player_group;
        const bool have_damage_terminal=have_damage_target && damage_target.target_count==1 &&
            (!damage_target.targets[0].state.exists || damage_target.targets[0].state.is_player);
        
        
        const bool source_matches=!source_identity ||
            rf::MatchesNativeMemberIdentityLease(native_member_identity_methods,source_wrapper,*source_identity);
        
        
        if(pending_recovery() || !rf::RoutingGenerationActive(generation) ||
           routing_generation.load(std::memory_order_acquire)!=generation)return bytes;
        if(!source_matches){*outcome=BS_DROP;return 0;}
        if(!lock_member_observations()) {
            
            
            
            return bytes;
        }
        
        if(pending_recovery() || !rf::RoutingGenerationActive(generation) ||
           routing_generation.load(std::memory_order_acquire)!=generation) {
            ReleaseSRWLockExclusive(&member_observation_gate);return bytes;
        }
        int decision=BS_UNCOVERED;
        rf::CheatReasonTrace cheat_trace{};
        if(member_observations.Retired(ticket)) {
            member_observations.RejectedCompletion(ticket);decision=BS_DROP;
        } else if(member_observations.ObserveRetainedDelivery(ticket) && member_observations.Complete(ticket,bytes)) {
            if(auto* state=member_observations.PolicyState(ticket)) {
                auto candidate=*state;
                const auto direct_values=apply_direct_block_values(member_observations,ticket,candidate,direct_block);
                
                
                
                const auto settings=raw_admission_setting.load(std::memory_order_acquire);
                
                
                const auto protocol=(message==rf::ProtocolRequestMessage && (settings&4u))?
                    rf::EvaluateConsumedProtocolRequest(staged.data(),bytes,candidate.profile.flags,
                        (settings&1u)!=0,(settings&2u)!=0):rf::ProtocolRequestDecision{};
                const auto admission=rf::wire::EvaluateRawAdmission(candidate.profile.flags,
                    (settings&4u)!=0,(settings&1u)!=0,(settings&2u)!=0);
                
                if(admission==rf::wire::RawAdmission::Drop)decision=BS_DROP;
                else {
                    
                    BsDefenseFacts facts{};copy_animation_facts(message,facts,message==0xc);
                    
                    
                    
                    
                    const bool authority_current=authority_captured && authority_publication==lobby_publication_revision &&
                        authority.lobby==lobby_observation_context.lobby && authority.host==lobby_observation_context.host &&
                        authority.local_identity==lobby_observation_context.local_identity;
                    if(message==0x0e && authority_current) {
                        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_EVENT_HOST;
                        facts.host_id=authority.host;
                    }
                    bool npc_terminal_reject=false;
                    if(authority_current && authority_relation) {
                        if(message==0x31 && (!authority_is_host || have_local_actor)) {
                            facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_MAP;
                            facts.map={authority_is_host?1u:0u,local_actor.valid?1u:0u,local_actor.area};
                        }
                        if(message==4 || message==0x15 || message==0x46)
                            npc_terminal_reject=rf::ApplyNativeNpcPolicyValues(npc_values,message,authority.host,
                                authority.local_identity,candidate.profile.role,game_npc_permissions,
                                static_cast<u32>(std::size(game_npc_permissions)),facts);
                    }
                    if(have_local_online) {
                        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_LOCAL_ONLINE;
                        facts.local_online_valid=local_online.valid?1u:0u;
                        facts.local_online_id=local_online.id;
                    }
                    if(have_local_actor && need_actor_sid) {
                        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_LOCAL_ACTOR;
                        facts.local_valid=local_actor.valid?1u:0u;facts.local_sid=local_actor.sid;
                    }
                    if(message==0x0e && have_local_actor && need_event_area) {
                        
                        
                        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_EVENT_MAP;
                        facts.local_map_area=local_actor.valid?local_actor.area:255u;
                    }
                    if(have_event_session_type) {
                        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_EVENT_SESSION_TYPE;
                        facts.session_type=event_session_type;
                    }
                    if(have_damage_terminal) {
                        
                        const auto& target=damage_target.targets[0].state;
                        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_DAMAGE;
                        facts.damage={};facts.damage.target_exists=target.exists;
                        facts.damage.target_is_player=target.is_player;
                    }
                    
                    if(!critical_damage && !melee_hit && have_local_grab && !local_grab.valid) {
                        
                        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_GRAB;
                        facts.grab={};
                    } else if(!critical_damage && !melee_hit && have_local_grab && (candidate.profile.flags&0x20) && member_observations.HasPosition(ticket)) {
                        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_GRAB;
                        facts.grab.valid=local_grab.valid?1u:0u;facts.grab.local_sid=local_grab.sid;
                        facts.grab.online_id=candidate.profile.online_id;
                        std::memcpy(facts.grab.peer_position,candidate.position.xyz,sizeof(facts.grab.peer_position));
                        std::memcpy(facts.grab.local_position,local_grab.position.data(),sizeof(facts.grab.local_position));
                    }
                    if(observed_weapon_slots) {
                        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_WEAPON_UPGRADES;
                        std::memcpy(facts.equipment.weapon_valid,equipment_values.equipment.weapon_valid,
                            sizeof(facts.equipment.weapon_valid));
                        std::memcpy(facts.equipment.weapon_upgrade,equipment_values.equipment.weapon_upgrade,
                            sizeof(facts.equipment.weapon_upgrade));
                    }
                    
                    
                    if(message==0xc && (facts.available&BS_FACT_EQUIPMENT_TIMING) &&
                       (!(candidate.profile.flags&0x10) || full_weapon_values))facts.available|=BS_FACT_EQUIPMENT;
                    
                    decision=npc_terminal_reject || (damage_player_group && !have_damage_target)?BS_DROP:
                        rf::InspectDefensePayloadExplained(&candidate,message,staged.data(),bytes,facts.available?&facts:nullptr,&cheat_trace);
                }
                if(!pending_recovery() && routing_generation.load(std::memory_order_acquire)==generation &&
                   !member_observation_dirty.load(std::memory_order_acquire)) {
                    if (message == 0x14) rf::rf_watch::Observe(staged.data(), bytes);
                    
                    
                    if(auto* proof=member_observations.CriticalEvidence(ticket)){
                        const auto tick=GetTickCount64();
                        if(message==1 && decision==BS_ALLOW)proof->position_time=tick;
                        if(message==0x12)proof->OnThrow(staged.data(),bytes,decision==BS_DROP,local_grab,candidate,tick);
                        if(have_local_grab && ((critical_damage && proof->Reject(local_grab,candidate,tick)) ||
                           (melee_hit && proof->RemoteMelee(local_grab,candidate,tick))))decision=BS_DROP;
                    }
                    if(message==0x1c && bytes==0x78 && decision!=BS_ERROR && decision!=BS_DROP &&
                       member_observations.HitBurstExceeded(ticket,candidate.generation,GetTickCount64()))decision=BS_DROP;
                    
                    
                    if(message==0x3f && decision==BS_ALLOW && staged[0]!=0 &&
                       member_observations.BulletBurstExceeded(ticket,candidate.generation,GetTickCount64()))decision=BS_DROP;
                    if(decision!=BS_ERROR) {
                        
                        
                        
                        
                        const auto added_flags=candidate.profile.flags&~state->profile.flags;
                        if(added_flags&0x100000u)
                            queue_notification(ticket,candidate.generation,8,0x100000, message);
                        
                        
                        if(message==0xc && decision!=BS_DROP && (added_flags&0x80000u))
                            queue_notification(ticket,candidate.generation,9,0x80000,message);
                        
                        if(throw_source_sid && message==0x12 && bytes==0x30 &&
                           (candidate.profile.flags&0x20) && candidate.profile.online_id>=0){
                            *throw_source_sid=static_cast<u16>((candidate.profile.online_id&0x7ff)|0xd000);
                        }
                        *state=candidate;
                        member_observations.CommitCheatReasons(ticket,candidate.generation,cheat_trace.reasons);
                        if(cheat_trace.suspect_light)member_observations.NoteLightMismatch(ticket,candidate.generation,GetTickCount64(),cheat_trace.light_detail);
                        commit_direct_block_values(member_observations,ticket,direct_values);
                    }
                    
                    if(message==1 && decision==BS_ALLOW)member_observations.MarkPosition(ticket);
                    if(decision==BS_MODIFY)std::memcpy(packet,staged.data(),bytes);
                    
                    if(reply && protocol.reply && decision==BS_DROP)*reply={true,candidate.generation};
                } else decision=BS_DROP;
            }
        }
        ReleaseSRWLockExclusive(&member_observation_gate);
        *outcome=decision;
        if(account_result && !pending_recovery() && (decision==BS_DROP || decision==BS_ERROR || decision==BS_MODIFY)) {
            auto* runtime=adapter.runtime;runtime->enter(&runtime->gate);
            if(decision==BS_MODIFY)++runtime->modified;else ++runtime->dropped;
            runtime->leave(&runtime->gate);
        }
        return decision==BS_DROP || decision==BS_ERROR?0:bytes;
    } catch(const std::bad_alloc&) {*outcome=BS_ERROR;return 0;}
}


void reply_to_current_consume_peer(void* manager,void* identity,const rf::MemberObservations::Ticket& ticket,
    const ProtocolReplyIntent& intent,u64 generation,const rf::NativeMemberIdentityLease& source_identity) noexcept {
    
    if(!intent.requested)return;
    protocol_reply_execution.requested.fetch_add(1,std::memory_order_relaxed);
    const auto send=native_protocol_send.load(std::memory_order_acquire);
    
    if(!send || !manager || !identity || protocol_reply_busy){++protocol_reply_execution.unavailable;return;}
    
    if(pending_recovery() || routing_generation.load(std::memory_order_acquire)!=generation ||
       !rf::RoutingGenerationActive(generation)){++protocol_reply_execution.stale;return;}
    
    if(!lock_member_observations()){++protocol_reply_execution.unavailable;return;}
    const auto* current=member_observations.PolicyState(ticket);
    
    const bool valid=current && current->generation==intent.member_generation;
    ReleaseSRWLockExclusive(&member_observation_gate);
    
    if(!valid){++protocol_reply_execution.stale;return;}
    __try {
        
        
        if(source_identity.identity!=ticket.identity ||
           !rf::MatchesNativeMemberIdentityLease(native_member_identity_methods,identity,source_identity) || pending_recovery() ||
           routing_generation.load(std::memory_order_acquire)!=generation){++protocol_reply_execution.stale;return;}
        protocol_reply_busy=true;
        __try {
            const auto result=rf::SendProtocolReplyToCurrentPeer(manager,identity,send);
            
            if(result==rf::ProtocolReplyAttempt::CalledTrue)++protocol_reply_execution.native_true;
            
            else if(result==rf::ProtocolReplyAttempt::CalledFalse)++protocol_reply_execution.native_false;
            
            else ++protocol_reply_execution.unavailable;
        
        } __finally {protocol_reply_busy=false;}
    
    } __except(EXCEPTION_EXECUTE_HANDLER){++protocol_reply_execution.faulted;}
}

void lifecycle_member_observation(u32 kind,void* manager,void* identity) {
    
    if(!lock_member_observations(true))return;
    
    if(kind!=1 && member_observation_manager_known && manager!=member_observation_manager) {
        member_observation_missed.fetch_add(1,std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&member_observation_gate);return;
    }
    
    const auto before=member_observations.Begin(0);
    ReleaseSRWLockExclusive(&member_observation_gate);
    
    const auto sid=kind==3?0:observe_callback_identity(identity);
    
    if(!lock_member_observations(true))return;
    
    if(kind!=1 && member_observation_manager_known && manager!=member_observation_manager) {
        member_observation_missed.fetch_add(1,std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&member_observation_gate);return;
    }
    const auto after=member_observations.Begin(0);
    
    if(before.epoch!=after.epoch || before.revision!=after.revision) {
        member_observations.Reset();raw_member_observations.Reset();member_observation_missed.fetch_add(1,std::memory_order_relaxed);
        lobby_observation_context={};
        ReleaseSRWLockExclusive(&member_observation_gate);return;
    }
    
    if(kind==3 && manager && member_observation_manager_known)rf::RotateSourceQueueAccountingSession();
    if(!member_observation_manager_known || manager!=member_observation_manager) {
        
        if(member_observation_manager_known){member_observations.Reset();raw_member_observations.Reset();lobby_observation_context={};}
        member_observation_manager=manager;member_observation_manager_known=true;
    }
    member_observations.Lifecycle(kind,sid);
    raw_member_observations.Lifecycle(kind,sid);
    if(kind==1 && sid)member_observations.PairDisplayRow(sid,raw_member_observations);
    
    if(kind==3)lobby_observation_context={};
    ReleaseSRWLockExclusive(&member_observation_gate);
}
void enter(void *lock){AcquireSRWLockExclusive(static_cast<PSRWLOCK>(lock));}
void leave(void *lock){ReleaseSRWLockExclusive(static_cast<PSRWLOCK>(lock));}
bool equal_memory(const void *address,const u8 *expected,u32 count) {
    u8 local[64]{};return count<=sizeof(local) && guarded_read(nullptr,reinterpret_cast<u64>(address),local,count) && std::memcmp(local,expected,count)==0;
}
void configure_native_member_identity(u8* base) {
    native_protocol_send.store(nullptr,std::memory_order_release);
    item_request_manager_cell=0;
    
    static const u8 item_compare_bytes[]={0x8b,0x12,0x39,0x11,0x0f,0x94,0xc0,0xc3};
    if(equal_memory(base+rf::items::CompareRva,item_compare_bytes,sizeof(item_compare_bytes)))
        item_request_manager_cell=reinterpret_cast<u64>(base+rf::items::ManagerCellRva);
    native_member_identity_methods={};
    native_member_identity_methods.steam_check=&steam_virtual_check;
    selected_raw_member_source=false;
    raw_matchmaking_getter=nullptr;
    raw_npc_gate_cell=0;
    raw_npc_world_cell=0;
    raw_game_data_cell=0;
    raw_weapon_param_cell=0;
    raw_local_user_getter=nullptr;native_local_user_methods={};
    constexpr u32 Acquire=0x195a6d0,Release=0x1962a10,Scalar=0x198d900;
    constexpr u32 LockTable=0x2766008,BackingTable=0x3a58888,ExpectedTypeSlot=0x4931388;
    
    const u8 selected_bytes[]={0x48,0x8b,0x55,0xc0,0x48,0x8b,0x18,0x48,0x39,0x93,0xc8,0,0,0,0x74,0x0e};
    selected_raw_member_source=equal_memory(base+0x19955ac,selected_bytes,sizeof(selected_bytes));
    // Scanner slot 5 supplies the table referenced by context+0x18.
    
    constexpr u32 NpcGateProbe=0x761505,NpcGateCell=0x4763258;
    const u8 npc_gate_bytes[]={0x48,0x8b,0x05,0x4c,0x1d,0x00,0x04,0x48,0x63,0xc9,0x48,0x05,0xf8};
    if(equal_memory(base+NpcGateProbe,npc_gate_bytes,sizeof(npc_gate_bytes)))
        raw_npc_gate_cell=reinterpret_cast<u64>(base+NpcGateCell);
    const u8 world_bytes[]={0x41,0x88,0x46,0x1d,0x48,0x8b,0x05,0x7a,0x59,0xf3,0x03};
    // Dependency table+0x58 uses scanner slot 16 for ParamManager.
    const u8 param_bytes[]={0x48,0x8b,0x0d,0x3d,0x6a,0x95,0x03};
    if(equal_memory(base+0xe416c4,param_bytes,sizeof(param_bytes)))
        raw_weapon_param_cell=reinterpret_cast<u64>(base+0x4798108);
    // The RIP target at RVA 0x597290 resolves GameDataMan.
    const u8 game_data_bytes[]={0x48,0x8b,0x05,0x21,0x00,0x1c,0x04,0x48,0x85,0xc0,0x74,0x05,0x48,0x8b,0x40,0x58};
    if(equal_memory(base+0x597290,game_data_bytes,sizeof(game_data_bytes)))
        raw_game_data_cell=reinterpret_cast<u64>(base+0x47572b8);
    if(equal_memory(base+0x84a433,world_bytes,sizeof(world_bytes)))
        raw_npc_world_cell=reinterpret_cast<u64>(base+0x477fdb8);
    
    
    if(auto api=GetModuleHandleW(L"steam_api64.dll")) {
        const auto accessor=rf::native_guard::steam_export_address(api,"SteamMatchmaking");u64 imported=0;HMODULE pinned=nullptr;
        if(accessor && guarded_read(nullptr,reinterpret_cast<u64>(base)+0x4dbc4fc,&imported,8) &&
           imported==reinterpret_cast<u64>(accessor) &&
           GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN,L"steam_api64.dll",&pinned))
            raw_matchmaking_getter=reinterpret_cast<rf::RawMatchmakingAccessor>(accessor);
        
        
        if(auto client=GetModuleHandleW(L"steamclient64.dll")) {
            const auto factory=rf::native_guard::steam_export_address(client,"CreateInterface");
            const auto user=rf::native_guard::steam_export_address(api,"SteamAPI_GetHSteamUser");
            const auto pipe=rf::native_guard::steam_export_address(api,"SteamAPI_GetHSteamPipe");
            HMODULE client_pin=nullptr,api_pin=nullptr;
            if(factory && user && pipe &&
               GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN,L"steamclient64.dll",&client_pin) &&
               GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN,L"steam_api64.dll",&api_pin)) {
                native_local_user_methods={reinterpret_cast<int(*)()>(user),reinterpret_cast<int(*)()>(pipe),
                    reinterpret_cast<void*(*)(const char*,int*)>(factory),&guarded_read,&steam_virtual_check};
                raw_local_user_getter=&copy_current_local_user;
            }
        }
    }
    const u8 acquire_bytes[]={0x48,0x89,0x54,0x24,0x10,0x56,0x57,0x41};
    const u8 release_bytes[]={0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b};
    const u8 scalar_bytes[]={0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83};
    if(!equal_memory(base+Acquire,acquire_bytes,sizeof(acquire_bytes)) ||
       !equal_memory(base+Release,release_bytes,sizeof(release_bytes)) ||
       !equal_memory(base+Scalar,scalar_bytes,sizeof(scalar_bytes)))return;
    const auto start=reinterpret_cast<u64>(base);u64 enter_target=0,leave_target=0;
    if(!guarded_read(nullptr,start+LockTable+0x10,&enter_target,8) ||
       !guarded_read(nullptr,start+LockTable+0x20,&leave_target,8) ||
       enter_target<start || enter_target-start>=image_size ||
       leave_target<start || leave_target-start>=image_size)return;
    auto& m=native_member_identity_methods;
    m.acquire=reinterpret_cast<decltype(m.acquire)>(base+Acquire);
    m.release=reinterpret_cast<decltype(m.release)>(base+Release);
    m.scalar=reinterpret_cast<decltype(m.scalar)>(base+Scalar);
    m.enter=reinterpret_cast<decltype(m.enter)>(enter_target);m.leave=reinterpret_cast<decltype(m.leave)>(leave_target);
    m.read=&guarded_read;m.lock_vtable=start+LockTable;m.backing_vtable=start+BackingTable;
    m.expected_type_slot=start+ExpectedTypeSlot;
    m.image_base=start;m.image_size=image_size;
    m.game_check=&game_virtual_check;
    
    const u8 send_entry[]={0x48,0x8b,0xc4,0x4c,0x89,0x48,0x20,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57};
    const u8 send_identity[]={0x49,0x8b,0xcf,0xe8,0xe8,0xbe,0x1c,0x01};
    if(equal_memory(base+0x78eb90,send_entry,sizeof(send_entry)) &&
       equal_memory(base+0x78ec70,send_identity,sizeof(send_identity)))
        native_protocol_send.store(reinterpret_cast<rf::OriginalProtocolSend>(base+0x78eb90),std::memory_order_release);
}
bool check_image(u8 *base,bool hooked) {
    adapter.failed_rva=0;adapter.system_error=0;
#ifdef BS_GAME_CONTROL_TESTING
    if(test_backend)return test_backend->verify(test_backend->context,hooked,&adapter.failed_rva,&adapter.system_error);
#endif
    u8 header[4096]{};
    if(!base){adapter.system_error=ERROR_MOD_NOT_FOUND;return false;}
    if(!guarded_read(nullptr,reinterpret_cast<u64>(base),header,sizeof(header))){adapter.system_error=ERROR_PARTIAL_COPY;return false;}
    IMAGE_DOS_HEADER dos{};std::memcpy(&dos,header,sizeof(dos));
    if(dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<64 || dos.e_lfanew>4096-static_cast<LONG>(sizeof(IMAGE_NT_HEADERS64))){adapter.system_error=ERROR_BAD_EXE_FORMAT;return false;}
    IMAGE_NT_HEADERS64 nt{};std::memcpy(&nt,header+dos.e_lfanew,sizeof(nt));
    if(nt.Signature!=IMAGE_NT_SIGNATURE || nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64 ||
       nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC || nt.FileHeader.TimeDateStamp!=stamp ||
       nt.OptionalHeader.SizeOfImage!=image_size){adapter.system_error=ERROR_BAD_EXE_FORMAT;return false;}
    for(const auto &probe:game_probes) {
        if(probe.rva>image_size || probe.size>image_size-probe.rva)return false;
        const u8 *expected=probe.bytes;u32 skip=0;
        if(hooked)for(u32 i=0;i<adapter.patch_count;++i)if(const auto &patch=adapter.patches[i];patch.site==base+probe.rva){
            if(!equal_memory(patch.site,patch.replacement,static_cast<u32>(patch.length))){adapter.failed_rva=probe.rva;return false;}
            skip=static_cast<u32>(patch.length);break;
        }
        if(skip>probe.size || !equal_memory(base+probe.rva+skip,expected+skip,probe.size-skip)){
            adapter.failed_rva=probe.rva;return false;
        }
    }
    const auto &raw=adapter.patches[5];
    const u8 *bytes=hooked?raw.replacement:raw_original;
    if(!equal_memory(base+raw_rva,bytes,sizeof(raw_original))){adapter.failed_rva=raw_rva;return false;}
    adapter.failed_rva=0;return true;
}
u8 *current_game() {
#ifdef BS_GAME_TESTING
    if(test_image)return test_image;
#endif
    auto module=GetModuleHandleW(nullptr);wchar_t name[32768]{};
    const DWORD size=GetModuleFileNameW(module,name,static_cast<DWORD>(std::size(name)));
    if(!size || size>=std::size(name))return nullptr;
    const wchar_t *filename=name;for(const wchar_t *p=name;*p;++p)if(*p==L'\\' || *p==L'/')filename=p+1;
    if(_wcsicmp(filename,L"DarkSoulsIII.exe")!=0)return nullptr;
    return reinterpret_cast<u8 *>(module);
}
u8 *allocate_near(u8 *base) {
    const auto low=reinterpret_cast<uintptr_t>(base)+image_size;
    const auto high=reinterpret_cast<uintptr_t>(base)+0x70000000ull;
    uintptr_t at=(low+0xffff)&~uintptr_t(0xffff);
    while(at<high) {
        MEMORY_BASIC_INFORMATION region{};
        if(!VirtualQuery(reinterpret_cast<void *>(at),&region,sizeof(region)))return nullptr;
        if(region.State==MEM_FREE){
            if(auto *memory=static_cast<u8 *>(VirtualAlloc(reinterpret_cast<void *>(at),arena_size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)))return memory;
        }
        const auto end=reinterpret_cast<uintptr_t>(region.BaseAddress)+region.RegionSize;
        if(end<=at)break;
        at=(end+0xffff)&~uintptr_t(0xffff);
    }
    return nullptr;
}
struct ThrowReadScope {
    const volatile u8* source;
    u32 size;
};
thread_local const ThrowReadScope* active_throw_read=nullptr;

LONG filter_throw_read(EXCEPTION_POINTERS* exception,const ThrowReadScope* scope) noexcept {
    const auto& record=*exception->ExceptionRecord;
    if(active_throw_read!=scope || record.ExceptionCode!=EXCEPTION_ACCESS_VIOLATION ||
       record.NumberParameters<2 || record.ExceptionInformation[0]!=0)
        return EXCEPTION_CONTINUE_SEARCH;
    const auto address=record.ExceptionInformation[1];
    const auto start=reinterpret_cast<ULONG_PTR>(scope->source);
    return address>=start && address-start<scope->size
        ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

bool copy_throw_fields(const u8* packet,rf::critical::ThrowParticipants& roles) noexcept {
    
    u8 snapshot[36]{};
    const ThrowReadScope scope{packet+32,4};
    const auto* previous=active_throw_read;
    bool copied=false;
    active_throw_read=&scope;
    __try {
        __try {
            for(u32 index=0;index<scope.size;++index)
                snapshot[32+index]=scope.source[index];
            copied=true;
        } __except(filter_throw_read(GetExceptionInformation(),&scope)) {
            copied=false;
        }
    } __finally {
        active_throw_read=previous;
    }
    if(copied)roles=rf::critical::ThrowParticipants::Read(snapshot);
    return copied;
}

rf::items::RequestMatch observe_pickup_response(const u8* packet,u32 received,u32 capacity) noexcept {
    using rf::items::RequestMatch;
    if(!packet || received>capacity)return RequestMatch::Malformed;
    if(received<rf::items::HeaderBytes)return RequestMatch::NotResponse;
    
    constexpr u32 response_size=8;
    u8 snapshot[response_size]{};
    const u32 size=received==response_size?response_size:rf::items::HeaderBytes;
    if(!guarded_read(nullptr,reinterpret_cast<u64>(packet),snapshot,size))
        return RequestMatch::Unavailable;
    return rf::items::ObservePickupRequest(&guarded_read,nullptr,item_request_manager_cell,snapshot,received);
}






bool combat_delivery_message(u32 message) noexcept {
    switch(message) {
    case 0x12: case 0x14: case 0x15: case 0x1c: case 0x3f: case 0x40:
        return true;
    default:
        return false;
    }
}
bool native_combat_phase_allows(const rf::MemberObservations::Ticket& ticket) noexcept {
    if(!ticket.member_generation || !lock_member_observations())return true;
    const auto phases=member_observations.NativePhases(ticket);
    if(phases&rf::kPhaseDisconnecting)member_observations.RejectedCompletion(ticket);
    else member_observations.ObserveNativeDequeue(ticket);
    ReleaseSRWLockExclusive(&member_observation_gate);
    return !(phases&rf::kPhaseDisconnecting);
}
u32 consume_entry(void *manager,void *identity,u32 message,u8 *packet,u32 capacity) {
    execution.consume_entries.fetch_add(1,std::memory_order_relaxed);
    NativeConsumeCleanup cleanup{};rf::NativeDefenseResult observation{};u32 received=0;u32 staging_charge=0;u32 trace_phase=3;++in_callback;rf::NativeTraceActivityEnter(1);
    const auto generation=routing_generation.load(std::memory_order_acquire);
    rf::MemberObservations::Ticket member_ticket{};rf::NativeMemberIdentityLease source_identity{};bool observation_busy=false;
    const u64 trace_call=rf::PublishNativeTrace(1,1,0,manager,identity,generation,message,capacity);
    __try {
        if(rf::RoutingGenerationActive(generation) && !pending_recovery())member_ticket=begin_member_observation(manager,identity,&source_identity,observation_busy);
        received=rf::ConsumeRewrittenDefense(manager,identity,message,packet,capacity,adapter.runtime,&cleanup,&observation,
            &routing_generation,generation);
        
        
        if(received && observation.policy_ran && member_ticket.retained_source &&
           rf::RoutingGenerationActive(generation) && !pending_recovery() &&
           routing_generation.load(std::memory_order_acquire)==generation &&
           !rf::MatchesNativeMemberIdentityLease(native_member_identity_methods,identity,source_identity) &&
           rf::RoutingGenerationActive(generation) && !pending_recovery() &&
           routing_generation.load(std::memory_order_acquire)==generation) {
            received=0;observation.decision=BS_DROP;observation.returned_bytes=0;
            rf::PublishNativeTrace(7,5,trace_call,manager,identity,generation,message,capacity,1,observation.original_bytes);
            
            member_ticket={};
        }
        
        
        if(received && observation.policy_ran && combat_delivery_message(message) &&
           rf::RoutingGenerationActive(generation) && !pending_recovery() &&
           routing_generation.load(std::memory_order_acquire)==generation &&
           !native_combat_phase_allows(member_ticket) &&
           rf::RoutingGenerationActive(generation) && !pending_recovery() &&
           routing_generation.load(std::memory_order_acquire)==generation){
            received=0;observation.decision=BS_DROP;observation.returned_bytes=0;
            member_ticket={}; 
        }
        
        if(received && observation.policy_ran && message==rf::items::Message) {
            const auto match=observe_pickup_response(packet,received,capacity);
            if(match!=rf::items::RequestMatch::NotResponse)
                rf::PublishNativeTrace(7,4,trace_call,manager,identity,generation,message,capacity,static_cast<u32>(match),received);
            if(match!=rf::items::RequestMatch::Matched && match!=rf::items::RequestMatch::NotResponse) {
                
                received=0;observation.decision=BS_DROP;observation.returned_bytes=0;
            }
        }
        if(!member_ticket.epoch && !observation_busy && received && rf::RoutingGenerationActive(generation) &&
           routing_generation.load(std::memory_order_acquire)==generation && !pending_recovery()) {
            
            received=0;observation.decision=BS_DROP;observation.returned_bytes=0;
        }
        u16 throw_source_sid=0;
        if(member_ticket.epoch && routing_generation.load(std::memory_order_acquire)==generation && !pending_recovery()) {
            if(received) {
                int member_decision=BS_UNCOVERED;ProtocolReplyIntent reply{};
                
                received=complete_member_policy(member_ticket,message,packet,received,generation,staging_charge,&member_decision,&reply,true,&source_identity,identity,&throw_source_sid);
                finish_staging(staging_charge);
                reply_to_current_consume_peer(manager,identity,member_ticket,reply,generation,source_identity);
                if(member_decision==BS_DROP || member_decision==BS_ERROR || member_decision==BS_MODIFY ||
                   (member_decision==BS_ALLOW && observation.decision!=BS_MODIFY))observation.decision=member_decision;
                observation.returned_bytes=received;
            }
            else if(observation.policy_ran && observation.decision==BS_DROP && packet &&
                    observation.original_bytes && observation.original_bytes<=capacity &&
                    observation.original_bytes<=rf::handoff::MaxPayload &&
                    (message==0xe || message==0x3f || message==0x40)) {
                
                
                
                int rejected_decision=BS_UNCOVERED;
                
                (void)complete_member_policy(member_ticket,message,packet,observation.original_bytes,
                    generation,staging_charge,&rejected_decision,nullptr,false,&source_identity,identity);
                finish_staging(staging_charge);
            } else if(observation.original_bytes && lock_member_observations()) {
                member_observations.RejectedCompletion(member_ticket);
                ReleaseSRWLockExclusive(&member_observation_gate);
            }
        }
        rf::PublishReceiveEvent(BS_RECEIVE_NATIVE_CONSUME,observation.policy_ran?static_cast<u32>(observation.decision):
            static_cast<u32>(received?BS_RECEIVE_CONTINUE:BS_RECEIVE_NO_DELIVERY),message,0,capacity,
            observation.original_bytes,received,BS_RECEIVE_INPUT_KNOWN|BS_RECEIVE_OUTPUT_KNOWN|
            (observation.policy_ran?BS_RECEIVE_POLICY_RESULT:0),received);
        if(received && adapter.runtime->basic.enabled && adapter.extensions && rf::RoutingGenerationActive(generation) &&
           routing_generation.load(std::memory_order_acquire)==generation) {
            
            const int result=BsApplyExtensions(adapter.extensions,message,packet,received);
            if(result!=BS_ALLOW && result!=BS_MODIFY)received=0;
        }
        
        
        
        if(received && observation.policy_ran && member_ticket.retained_source &&
           rf::RoutingGenerationActive(generation) && !pending_recovery() &&
           routing_generation.load(std::memory_order_acquire)==generation) {
            bool source_valid=rf::MatchesNativeMemberIdentityLease(native_member_identity_methods,identity,source_identity);
            if(source_valid) {
                if(lock_member_observations()) {
                    source_valid=!member_observations.Retired(member_ticket);
                    ReleaseSRWLockExclusive(&member_observation_gate);
                }
                
                
            }
            
            if(!source_valid && rf::RoutingGenerationActive(generation) && !pending_recovery() &&
               routing_generation.load(std::memory_order_acquire)==generation) {
                received=0;observation.decision=BS_DROP;observation.returned_bytes=0;
                rf::PublishNativeTrace(7,6,trace_call,manager,identity,generation,message,capacity,1,observation.original_bytes);
            }
        }
        
        
        if(received==0x30 && message==0x12 && packet &&
           rf::RoutingGenerationActive(generation) && !pending_recovery() &&
           routing_generation.load(std::memory_order_acquire)==generation){
            rf::critical::ThrowParticipants roles{};
            rf::LocalActorValues local{};
            const bool copied=capacity>=received && copy_throw_fields(packet,roles);
            if(!copied || (roles.NeedsLocalVictimCheck(throw_source_sid) &&
               rf::CopyLocalActorValues(&guarded_read,nullptr,raw_npc_world_cell,true,false,local) &&
               local.valid && roles.victim==local.sid)){
                received=0;observation.decision=BS_DROP;observation.returned_bytes=0;
            }
        }
        trace_phase=2;
    } __finally {
        
        finish_staging(staging_charge);
        __try {rf::ReleaseNativeMemberIdentityLease(source_identity);}
        __finally {native_consume_cleanup(&cleanup);rf::PublishNativeTrace(1,trace_phase,trace_call,manager,identity,
            routing_generation.load(std::memory_order_acquire),message,capacity,received,observation.original_bytes);rf::NativeTraceActivityLeave(1);--in_callback;}
    }
    return received;
}
void life_entry(u32 index,void *manager,void *identity) {
    
    
    
    
    
    
    
    NativeConsumeCleanup cleanup{};u32 phase=3;++in_callback;rf::NativeTraceActivityEnter(index+2);
    const u64 call=rf::PublishNativeTrace(index+2,1,0,manager,identity,routing_generation.load(std::memory_order_acquire));
    __try {
        if(rf::RoutingGenerationActive(routing_generation.load(std::memory_order_acquire)) && !pending_recovery())
            lifecycle_member_observation(index+1,manager,identity);
        fixed_experimental_lifecycle(manager,identity,0,nullptr,0,&adapter.lifecycle[index],&cleanup);phase=2;
    }
    __finally {native_consume_cleanup(&cleanup);rf::PublishNativeTrace(index+2,phase,call,manager,identity,
        routing_generation.load(std::memory_order_acquire));rf::NativeTraceActivityLeave(index+2);--in_callback;}
}
void create_entry(void *a,void *b){life_entry(0,a,b);}
void remove_entry(void *a,void *b){life_entry(1,a,b);}
void clear_entry(void *a){life_entry(2,a,nullptr);}

void ingress_entry(void *manager,void *identity,u32 channel,const u8 *frame,u32 length) {
    execution.ingress_entries.fetch_add(1,std::memory_order_relaxed);
    NativeConsumeCleanup cleanup{};u32 rejected=0;++in_callback;
    const auto generation=routing_generation.load(std::memory_order_acquire);
    __try {
        if(!rf::RoutingGenerationActive(generation) || routing_generation.load(std::memory_order_acquire)!=generation) {
            using Original=void (*)(void*,void*,u32,const u8*,u32);
            reinterpret_cast<Original>(adapter.lifecycle[3].original)(manager,identity,channel,frame,length);
        } else rejected=fixed_experimental_ingress(manager,identity,channel,frame,length,&adapter.lifecycle[3],&cleanup);
    }
    __finally {native_consume_cleanup(&cleanup);--in_callback;}
    rf::PublishReceiveEvent(BS_RECEIVE_NATIVE_INGRESS,rejected?BS_DROP:BS_RECEIVE_CONTINUE,
        0,channel,0,length,rejected?0:length,BS_RECEIVE_INPUT_KNOWN|BS_RECEIVE_OUTPUT_KNOWN,rejected);
}
constexpr u32 CtReadWrapperRva=0x19954a0,CtPumpContinueRva=0x1997541;
constexpr u32 CtLoopBodyRva=0x19974d2,CtLoopExitRva=0x1997561;
constexpr u32 CtOversizeLoggerRva=0x1969b40;
constexpr u32 CtOversizeFormatRva=0x19974ec+7+0x20cad5d;
#ifdef BS_GAME_CALLBACK_TESTING
u8 (*ct_test_read)(void*,u8*,u32)=nullptr;
void (*ct_test_log)(const char*,u32)=nullptr;
#endif
bool ct_active() noexcept {
    const auto* runtime=published_runtime.load(std::memory_order_acquire);
    return runtime && runtime->basic.enabled && rf::RoutingGenerationActive(routing_generation.load(std::memory_order_acquire)) && rf::RawSupplementActive();
}
u64 ct_drain_worker(void* session,u32 available) {
    execution.drain_entries.fetch_add(1,std::memory_order_relaxed);
    ++in_callback;
    __try {
        if(ct_active()) {
            
            u8 sink[rf::CtDrainSinkBytes]{};
            using ReadWrapper=u8 (*)(void*,u8*,u32);
            auto read=reinterpret_cast<ReadWrapper>(adapter.base+CtReadWrapperRva);
#ifdef BS_GAME_CALLBACK_TESTING
            if(ct_test_read)read=ct_test_read;
#endif
            execution.drain_reads.fetch_add(1,std::memory_order_relaxed);
            read(session,sink,rf::CtStrictRawWireLimit);
        } else {
            
            using Log=void (*)(const char*,u32);
            auto log=reinterpret_cast<Log>(adapter.base+CtOversizeLoggerRva);
#ifdef BS_GAME_CALLBACK_TESTING
            if(ct_test_log)log=ct_test_log;
#endif
            log(
                reinterpret_cast<const char*>(adapter.base+CtOversizeFormatRva),available);
        }
    } __finally {--in_callback;}
    return reinterpret_cast<u64>(adapter.base+CtPumpContinueRva);
}
u64 ct_yield_worker(u8 available) noexcept {
    execution.yield_entries.fetch_add(1,std::memory_order_relaxed);
    const bool active=ct_active();
    const bool again=rf::CtLoopContinue(active,available);
    if(active && available && !again)execution.yield_budget_exits.fetch_add(1,std::memory_order_relaxed);
    return reinterpret_cast<u64>(adapter.base+(again?CtLoopBodyRva:CtLoopExitRva));
}
u64 ct_copy_worker(void* destination,const void* source,u64 count) noexcept {
    const bool active=ct_active();
    const bool admitted=rf::CtCopyAdmitted(active,destination,source,count);
    if(active)execution.copy_active.fetch_add(1,std::memory_order_relaxed);
    if(!admitted)execution.copy_skipped.fetch_add(1,std::memory_order_relaxed);
    return reinterpret_cast<u64>(admitted?ct_copy_forward:ct_copy_skip);
}






bool original_plain_kind01(u8 header) noexcept {return !(header&0x40u) && (header&7u)<=1u;}
// For ignored members, drop control codes 0x2e and 0x32.


bool original_plain_kind3_blocked(const u8* wire,u32 received,const u64* sender) noexcept {
    if(!wire || !sender || !*sender || received<8 || (wire[0]&0x47u)!=3u)return false;
    bool member=false,known_non_host=false;u32 flags=0;int relationship=-1;
    if(lock_member_observations()) {
        const auto* row=raw_member_observations.FindValue(*sender);
        if(row && row->joined && row->active && !row->closed && row->policy.active) {
            member=true;flags=row->policy.profile.flags;relationship=row->relationship;
            const auto& lobby=lobby_observation_context;
            if(wire[7]==0x2eu && lobby.lobby && lobby.local_identity && lobby.host && lobby.host!=row->identity) {
                // A departed host leaves the cached lobby authority unknown.
                const auto* host_row=raw_member_observations.FindValue(lobby.host);
                known_non_host=lobby.host==lobby.local_identity ||
                    (host_row && host_row->joined && host_row->active && !host_row->closed);
            }
        }
        ReleaseSRWLockExclusive(&member_observation_gate);
    }
    if(!member)return false;
    if(known_non_host)return true; // Block spoofed 0x2e kicks from non-hosts.
    
    if(!(flags&0x4000u) && relationship<0)copy_current_friend_relationship(*sender,relationship);
    const bool ignored=(flags&0x4000u) || (relationship>=0 && static_cast<u32>(relationship)-5u<2u);
    const auto shifted=static_cast<u8>(wire[7]+0xd2u);
    return ignored && (shifted&0xfbu)==0;
}



u32 raw_entry(void *object,u8 *wire,u32 capacity,u32 *received,u64 *sender,u32 channel,FixedExperimental *runtime,u64 caller_session_tag) {
    execution.raw_entries.fetch_add(1,std::memory_order_relaxed);
    u32 result=0;++in_callback;rf::RawCall* call=nullptr;bool required=false,owned_ran=false;u32 owned_decision=BS_UNCOVERED;
    const auto generation=routing_generation.load(std::memory_order_acquire);
    __try {
        
        
        const bool strict_receive=runtime->basic.enabled && !pending_recovery() &&
            rf::RoutingGenerationActive(generation) && rf::RawSupplementActive();
        const u32 receive_capacity=strict_receive && capacity>rf::CtStrictRawWireLimit?
            rf::CtStrictRawWireLimit:capacity;
        
        
        using Original=u8 (*)(void*,u8*,u32,u32*,u64*,u32);
        if(!pending_recovery() && runtime->basic.enabled && rf::RoutingGenerationActive(generation) &&
           routing_generation.load(std::memory_order_acquire)==generation)call=rf::AcquireRawCall(object,&required,caller_session_tag);
        
        
        if(required && !call) {
            owned_ran=true;owned_decision=BS_DROP;
            if(received)*received=0;
        } else {
            u64 target=0;
            if(!call && !rf::ReadNativeVirtualTarget(&guarded_read,&raw_virtual_check,object,0x10,target)){
                if(received)*received=0;
                return 0;
            }
            const auto original=call?rf::RawCallOriginal(call):reinterpret_cast<Original>(target);
            result=original(object,wire,receive_capacity,received,sender,channel);
            
            if(strict_receive && (!result || !received || *received>receive_capacity)) {
                if(received)*received=0;
                if(result)execution.raw_boundary_drops.fetch_add(1,std::memory_order_relaxed);
                result=0;
            }
        }
        if(result && runtime->basic.enabled && rf::RoutingGenerationActive(generation) &&
           routing_generation.load(std::memory_order_acquire)==generation &&
           
           (!received || *received<2 || transport_receive_bounds(wire,*received,capacity) || original_plain_kind01(wire[0]) ||
            (rf::RawSupplementActive() && rf::CheckRawIngress(wire,capacity,*received,
             {rf::CtStrictRawWireLimit,true})!=rf::RawIngressStatus::Ok))) {
            if(received)*received=0;
            result=0;
            execution.raw_boundary_drops.fetch_add(1,std::memory_order_relaxed);
        }
        
        if(result && runtime->basic.enabled && !pending_recovery() && rf::RoutingGenerationActive(generation) &&
           routing_generation.load(std::memory_order_acquire)==generation &&
           original_plain_kind3_blocked(wire,*received,sender)) {
            if(received)*received=0;
            result=0;
            execution.raw_boundary_drops.fetch_add(1,std::memory_order_relaxed);
        }
        
        if(result && required) {
            owned_ran=true;
            if(!call || !runtime->basic.enabled || !rf::RoutingGenerationActive(generation) ||
               routing_generation.load(std::memory_order_acquire)!=generation) {
                if(received)*received=0;result=0;owned_decision=BS_DROP;
            } else {result=rf::InspectRawCall(call,wire,capacity,received,sender,channel,result);owned_decision=rf::RawCallDecision(call);}
        }
    }
    __finally {rf::ReleaseRawCall(call);--in_callback;}
    if(result)execution.raw_deliveries.fetch_add(1,std::memory_order_relaxed);
    if(owned_ran)execution.owned_policy_calls.fetch_add(1,std::memory_order_relaxed);
    
    rf::PublishReceiveEvent(BS_RECEIVE_NATIVE_RAW,owned_ran?owned_decision:static_cast<u32>(result?BS_RECEIVE_CONTINUE:BS_RECEIVE_NO_DELIVERY),
        0,channel,capacity,0,0,owned_ran?BS_RECEIVE_POLICY_RESULT:0,result);
    return result;
}


std::int32_t inspect_native_plain(u8* plain,u32 extent,u32 header,std::int32_t status,u64 generation,u32& staging_charge) noexcept {
    if((header&0x47u)!=0x40u){crypto_execution.uncovered.fetch_add(1,std::memory_order_relaxed);return status;}
    try {
        rf::wire::OriginalPlainFrame frame{};
        if(rf::wire::ParseOriginalPlainFrame(plain,extent,frame)!=rf::wire::PlainFrameStatus::Ok) {
            crypto_execution.dropped.fetch_add(1,std::memory_order_relaxed);return -1;
        }
        u32 checksum=0;
        if(rf::wire::OriginalFrameChecksum(plain+4,extent-4,native_decrypt_crc,checksum)!=rf::wire::PlainFrameStatus::Ok || checksum!=frame.checksum) {
            crypto_execution.dropped.fetch_add(1,std::memory_order_relaxed);return -1;
        }
        
        observe_staging(extent,frame.message,generation,staging_charge);
        std::vector<u8> staged(extent);
        if(!guarded_read(nullptr,reinterpret_cast<u64>(plain),staged.data(),extent)){
            crypto_execution.dropped.fetch_add(1,std::memory_order_relaxed);return -1;
        }
        
        const int decision=rf::InspectDefensePayload(nullptr,frame.message,
            staged.data()+rf::wire::OriginalPlainHeaderBytes,frame.payload_size,nullptr);
        crypto_execution.checked.fetch_add(1,std::memory_order_relaxed);
        if(routing_generation.load(std::memory_order_acquire)!=generation || pending_recovery()) {
            crypto_execution.stale.fetch_add(1,std::memory_order_relaxed);return status;
        }
        if(decision==BS_DROP || decision==BS_ERROR) {
            crypto_execution.dropped.fetch_add(1,std::memory_order_relaxed);return -1;
        }
        if(decision==BS_MODIFY) {
            if(rf::wire::OriginalFrameChecksum(staged.data()+4,extent-4,native_decrypt_crc,checksum)!=rf::wire::PlainFrameStatus::Ok) {
                crypto_execution.dropped.fetch_add(1,std::memory_order_relaxed);return -1;
            }
            std::memcpy(staged.data(),&checksum,4);std::memcpy(plain,staged.data(),extent);
            crypto_execution.modified.fetch_add(1,std::memory_order_relaxed);
        } else if(decision==BS_UNCOVERED)crypto_execution.uncovered.fetch_add(1,std::memory_order_relaxed);
        
        return status;
    } catch(const std::bad_alloc&) {crypto_execution.dropped.fetch_add(1,std::memory_order_relaxed);return -1;}
}


int inspect_pre_native_wire(void* cipher,const u8* input,u32 length,const u8* nonce,u64 nonce_length,u32 header,u64 generation,
        const rf::MemberObservations::Ticket& ticket,const rf::CurrentRawSessionValues* session_values) noexcept {
    if((header&0x47u)!=0x40u || !rf::wire::RawValueCryptoReady())return 0;
    raw_value_execution.attempts.fetch_add(1,std::memory_order_relaxed);
    struct Secrets {
        rf::wire::CipherValue16 key{},nonce{};
        ~Secrets(){SecureZeroMemory(key.data(),key.size());SecureZeroMemory(nonce.data(),nonce.size());}
    } values;
    if(nonce_length!=16 || !rf::wire::CopyCurrentCipherKey(&guarded_read,nullptr,reinterpret_cast<u64>(adapter.base),cipher,values.key) ||
       !guarded_read(nullptr,reinterpret_cast<u64>(nonce),values.nonce.data(),16)) {
        raw_value_execution.source_unavailable.fetch_add(1,std::memory_order_relaxed);return 0;
    }
    
    std::vector<u8> plain;
    if(!rf::wire::DecodeRawCipherValues(values.key,values.nonce,input,length,native_decrypt_crc,plain)) {
        raw_value_execution.decode_unavailable.fetch_add(1,std::memory_order_relaxed);return 0;
    }
    rf::wire::OriginalPlainFrame frame{};
    if(rf::wire::ParseOriginalPlainFrame(plain.data(),length,frame)!=rf::wire::PlainFrameStatus::Ok)return 0;
    int relationship=-1;bool need_relationship=false;
    
    if(ticket.retained_source && lock_member_observations()) {
        relationship=raw_member_observations.Relationship(ticket);need_relationship=relationship<0;
        ReleaseSRWLockExclusive(&member_observation_gate);
    }
    if(need_relationship)copy_current_friend_relationship(ticket.identity,relationship);
    int global_block=-1;bool need_global_block=false;
    if(ticket.retained_source && lock_member_observations()) {
        global_block=raw_member_observations.GlobalBlock(ticket);need_global_block=global_block<0;
        ReleaseSRWLockExclusive(&member_observation_gate);
    }
    
    if(need_global_block && relationship>=0 && static_cast<u32>(relationship)-5u>=2u) {
        bool matched=false,available=false;
#ifdef BS_GAME_CALLBACK_TESTING
        if(global_block_test_lookup)available=global_block_test_lookup(ticket.identity,matched);
        else
#endif
        available=rf::CopyGlobalBlockMatch(ticket.identity,matched);
        if(available)global_block=matched?1:0;
    }

    BsDefenseFacts npc_targets{};bool have_npc_targets=false,have_coop_ids=false;
    bool npc_gate_current=false;
    const bool have_relation=session_values && session_values->local_identity && session_values->host;
    const bool local_host=have_relation && session_values->local_identity==session_values->host;
    rf::LocalActorValues local_actor{};bool have_local_actor=false;
    u32 event_session_type=0;
    const bool have_event_session_type=frame.message==0x0e && raw_game_data_cell &&
        rf::CopyEventSessionType(&guarded_read,nullptr,raw_game_data_cell,event_session_type);
    rf::LocalOnlineValue local_online{};
    BsDefenseFacts equipment_facts{};
    u8 observed_weapon_slots=0;
    const bool have_weapon_values=frame.message==0xc && frame.payload_size==0x90 &&
        rf::CopyWeaponUpgradeValues(&guarded_read,nullptr,raw_weapon_param_cell,
            plain.data()+rf::wire::OriginalPlainHeaderBytes,frame.payload_size,equipment_facts.equipment,&observed_weapon_slots);
    rf::LocalGrabValues local_grab{};
    const bool critical_damage=frame.message==0x14 && rf::critical::IsDamage(frame.payload,frame.payload_size);
    const bool melee_hit=frame.message==0x14 && rf::critical::IsOrdinaryMelee(frame.payload,frame.payload_size);
        const bool have_local_grab=((frame.message==0x12) || critical_damage || melee_hit) && raw_npc_world_cell &&
        rf::CopyLocalGrabValues(&guarded_read,nullptr,raw_npc_world_cell,local_grab);
    const bool have_local_online=frame.message==0x1f && raw_game_data_cell &&
        rf::CopyLocalOnlineValue(&guarded_read,nullptr,raw_game_data_cell,local_online);
    if(raw_npc_world_cell && (frame.message==0x1c || frame.message==0x0e || (frame.message==0x31 && local_host)))
        have_local_actor=rf::CopyLocalActorValues(&guarded_read,nullptr,raw_npc_world_cell,
            frame.message==0x1c,frame.message==0x31 || frame.message==0x0e,local_actor);
    std::array<u32,64> npc_types{};
    
    
    BsDefenseFacts damage_target{};bool have_damage_target=false,have_damage_terminal=false,damage_player_group=false;
    if(frame.message==0x15 && frame.payload_size==0xc0 && raw_npc_world_cell) {
        u16 sid=0;std::memcpy(&sid,frame.payload,2);
        have_damage_target=rf::CopyNativeNpcTargetValues(&guarded_read,nullptr,raw_npc_world_cell,&sid,1,
            game_protected_npcs,static_cast<u32>(std::size(game_protected_npcs)),damage_target,&npc_types,nullptr,&damage_player_group);
        if(have_damage_target && damage_target.target_count==1) {
            const auto& target=damage_target.targets[0].state;
            have_damage_terminal=!target.exists || target.is_player;
        }
    }
    
    
    rf::NativeNpcProtectedTargetValues protected_npc_targets{};
    BsDefenseFacts batch46_targets{};bool have_batch46_targets=false,batch46_valid=false;
    std::array<u16,64> batch46_sids{};u32 batch46_count=0;
    if(frame.message==0x46 && local_host && raw_npc_world_cell && frame.payload_size>4) {
        rf::npc::NpcBatch batch{};
        batch46_valid=rf::npc::DecodeNpcBatch(frame.payload,frame.payload_size,batch).status==rf::npc::ParseStatus::Ok;
        if(batch46_valid) {
            for(u32 i=0;i<batch.count;++i)batch46_sids[batch46_count++]=static_cast<u16>(batch.records[i].target_id);
            have_batch46_targets=rf::CopyNativeNpcTargetValues(&guarded_read,nullptr,raw_npc_world_cell,
                batch46_sids.data(),batch46_count,game_protected_npcs,
                static_cast<u32>(std::size(game_protected_npcs)),batch46_targets,&npc_types,&protected_npc_targets);
        }
    }
    if(have_relation && session_values->npc_gate_available && raw_npc_world_cell &&
       ((frame.message==4 && local_host && !session_values->npc_gate_nonzero && frame.payload_size<=0xe0) ||
        (frame.message==0x15 && frame.payload_size==0xc0) || (frame.message==0x46 && local_host && frame.payload_size>4))) {
        std::array<u16,64> requested{};u32 count=0;bool valid=true;
        if(frame.message==4)for(u32 i=0;i<frame.payload_size/0x1c;++i)std::memcpy(&requested[count++],frame.payload+i*0x1c,2);
        else if(frame.message==0x15){std::memcpy(&requested[0],frame.payload,2);count=1;}
        else {
            valid=batch46_valid;count=batch46_count;requested=batch46_sids;
        }
        if(valid) {
            if(frame.message==0x15) {
                
                if(have_damage_target)npc_targets=damage_target;
                have_npc_targets=have_damage_target;
            } else if(frame.message==0x46) {
                
                if(have_batch46_targets)npc_targets=batch46_targets;
                have_npc_targets=have_batch46_targets;
            } else have_npc_targets=rf::CopyNativeNpcTargetValues(&guarded_read,nullptr,raw_npc_world_cell,requested.data(),count,
                game_protected_npcs,static_cast<u32>(sizeof(game_protected_npcs)/sizeof(game_protected_npcs[0])),npc_targets,&npc_types,
                frame.message==4?&protected_npc_targets:nullptr);
        }
        
        if(!valid && frame.message==0x46)have_npc_targets=true;
        u64 gate_word=0;
        npc_gate_current=raw_npc_gate_cell && guarded_read(nullptr,raw_npc_gate_cell,&gate_word,8) &&
            (gate_word!=0)==session_values->npc_gate_nonzero;
        if(!npc_gate_current)have_npc_targets=false;
        if(have_npc_targets && frame.message!=4) {
            bool needs_types=false;
            for(u32 i=0;i<npc_targets.target_count;++i)if(npc_targets.targets[i].state.is_protected)needs_types=true;
            have_coop_ids=!local_host || !needs_types || !gate_word;
            if(!have_coop_ids && gate_word<=0x00007fffffffffffULL-0x1c30) {
                std::array<u32,3> ids{};have_coop_ids=true;
                for(u32 i=0;i<3;++i)if(!guarded_read(nullptr,gate_word+0x1afc+static_cast<u64>(i)*0x98,&ids[i],4))have_coop_ids=false;
                for(u32 i=0;i<3;++i) {
                    u32 check_id=0;
                    if(!guarded_read(nullptr,gate_word+0x1afc+static_cast<u64>(i)*0x98,&check_id,4) || check_id!=ids[i])have_coop_ids=false;
                }
                u64 after=0;
                if(!guarded_read(nullptr,raw_npc_gate_cell,&after,8) || after!=gate_word)have_coop_ids=false;
                if(have_coop_ids)for(u32 i=0;i<npc_targets.target_count;++i)
                    for(u32 id:ids)if(npc_types[i]==id && npc_targets.targets[i].state.exists && !npc_targets.targets[i].state.is_player)
                        npc_targets.targets[i].state.is_coop_npc=1;
            }
        }
    }
    
    
    
    auto damage_coop_match=rf::NativeCoopNpcMatch::Unavailable;
    if(frame.message==0x15 && have_damage_target && damage_target.target_count==1 && local_host &&
       (!have_npc_targets || !have_coop_ids)) {
        const auto& target=damage_target.targets[0].state;
        if(target.exists && !target.is_player && target.is_protected)
            damage_coop_match=rf::CopyNativeCoopNpcMatch(&guarded_read,nullptr,raw_npc_gate_cell,npc_types[0]);
    }
    
    
    
    bool batch46_coop_reject=false;
    if(frame.message==0x46 && local_host && protected_npc_targets.count &&
       (!have_npc_targets || !have_coop_ids)) {
        for(u32 i=0;i<protected_npc_targets.count;++i) {
            const auto match=rf::CopyNativeCoopNpcMatch(&guarded_read,nullptr,raw_npc_gate_cell,protected_npc_targets.targets[i].type);
            if(match==rf::NativeCoopNpcMatch::Empty || match==rf::NativeCoopNpcMatch::Mismatch) {
                batch46_coop_reject=true;
                break;
            }
        }
    }
    std::vector<u8> rewritten;
    
    struct MemberGate {
        bool held=false;
        ~MemberGate(){if(held)ReleaseSRWLockExclusive(&member_observation_gate);}
    } gate;
    ConnectionState candidate{};bool has_candidate=false;
    if(ticket.retained_source) {
        gate.held=lock_member_observations();
        if(!gate.held || raw_member_observations.Retired(ticket)) {
            if(gate.held)raw_member_observations.RejectedCompletion(ticket);
            raw_value_execution.stale.fetch_add(1,std::memory_order_relaxed);return -1;
        }
        raw_member_observations.ObserveRetainedDelivery(ticket);
        has_candidate=raw_member_observations.CopyPolicyCandidate(ticket,candidate);
        if(has_candidate) {
            
            
            const auto cached_relationship=raw_member_observations.Relationship(ticket);
            const auto cached_global=raw_member_observations.GlobalBlock(ticket);
            if(cached_relationship>=0)relationship=cached_relationship;
            if(cached_global>=0)global_block=cached_global;
        }
    }
    
    if(has_candidate && relationship>=0 && static_cast<u32>(relationship)-5u<2u)candidate.profile.flags|=0x4000;
    else if(has_candidate && relationship>=0 && global_block==1)candidate.profile.flags|=0x10000;
    BsDefenseFacts facts{};const bool have_facts=copy_animation_facts(0x18,facts);
    bool npc_terminal_reject=false;
    u64 fact_messages=have_facts?(u64{1}<<0x18):0;
    u32 additional_facts_message=0xffffffffu;
    
    
    const bool have_equipment_clock=frame.message==0xc && has_candidate && copy_animation_facts(0xc,facts,true);
    if(frame.message==0xc && has_candidate && (have_equipment_clock || observed_weapon_slots)) {
        
        
        facts.size=sizeof(facts);facts.version=1;
        facts.available&=~static_cast<u32>(BS_FACT_EQUIPMENT);
        if(have_equipment_clock)facts.available|=BS_FACT_EQUIPMENT_TIMING;
        if(observed_weapon_slots)facts.available|=BS_FACT_WEAPON_UPGRADES;
        if(have_equipment_clock && (!(candidate.profile.flags&0x10) || have_weapon_values))facts.available|=BS_FACT_EQUIPMENT;
        
        std::memcpy(facts.equipment.weapon_valid,equipment_facts.equipment.weapon_valid,sizeof(facts.equipment.weapon_valid));
        std::memcpy(facts.equipment.weapon_upgrade,equipment_facts.equipment.weapon_upgrade,sizeof(facts.equipment.weapon_upgrade));
        fact_messages|=u64{1}<<0xc;
    }
    if(!critical_damage && !melee_hit && have_local_grab && !local_grab.valid) {
        
        
        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_GRAB;
        facts.grab={};fact_messages|=u64{1}<<0x12;
    } else if(!critical_damage && !melee_hit && have_local_grab && has_candidate && (candidate.profile.flags&0x20) && raw_member_observations.HasPosition(ticket)) {
        
        
        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_GRAB;
        facts.grab.valid=local_grab.valid?1u:0u;facts.grab.local_sid=local_grab.sid;
        facts.grab.online_id=candidate.profile.online_id;
        std::memcpy(facts.grab.peer_position,candidate.position.xyz,sizeof(facts.grab.peer_position));
        std::memcpy(facts.grab.local_position,local_grab.position.data(),sizeof(facts.grab.local_position));
        fact_messages|=u64{1}<<0x12;
    }
    if(frame.message==0x0e && have_local_actor) {
        
        
        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_EVENT_MAP;
        facts.local_map_area=local_actor.valid?local_actor.area:255u;
        fact_messages|=u64{1}<<0x0e;
    }
    if(have_event_session_type) {
        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_EVENT_SESSION_TYPE;
        facts.session_type=event_session_type;fact_messages|=u64{1}<<0x0e;
    }
    if(have_local_online) {
        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_LOCAL_ONLINE;
        facts.local_online_valid=local_online.valid?1u:0u;facts.local_online_id=local_online.id;
        fact_messages|=u64{1}<<0x1f;
    }
    if(frame.message==0x1c && have_local_actor) {
        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_LOCAL_ACTOR;
        facts.local_valid=local_actor.valid?1u:0u;facts.local_sid=local_actor.sid;
        fact_messages|=u64{1}<<0x1c;
    }
    if(frame.message==0x31 && have_relation && (!local_host || have_local_actor)) {
        
        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_MAP;
        facts.map={local_host?1u:0u,local_actor.valid?1u:0u,local_actor.area};
        fact_messages|=u64{1}<<0x31;
    }
    if(session_values) {
        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_EVENT_HOST;
        facts.host_id=session_values->host;fact_messages|=u64{1}<<0xe;
        if(session_values->local_identity && session_values->host) {
            
            facts.available|=BS_FACT_NPC_HOST_ROLE;
            facts.npc_is_host=session_values->local_identity==session_values->host?1u:0u;
            fact_messages|=u64{1}<<4;
            if(frame.message==0x46)additional_facts_message=0x46;
            if(session_values->npc_gate_available) {
                
                
                facts.npc_coop_exists=session_values->npc_gate_nonzero?1u:0u;
                facts.available|=BS_FACT_NPC_NATIVE_GATE;
            }
            if(has_candidate) {
                // Profile 0x08 maps payload+0x58 to member+0x6a.
                
                
                const auto role=candidate.profile.role;
                facts.npc_role_allowed=role<sizeof(game_npc_permissions) && game_npc_permissions[role]!=0?1u:0u;
                facts.available|=BS_FACT_NPC_ROLE_PERMISSION;
                if(have_npc_targets && (frame.message==4 || have_coop_ids || !facts.npc_role_allowed)) {
                    facts.target_count=npc_targets.target_count;
                    std::memcpy(facts.targets,npc_targets.targets,sizeof(facts.targets));
                    if(frame.message==4 || frame.message==0x46)facts.available|=BS_FACT_NPC;
                    if(frame.message==0x15) {
                        const auto& target=npc_targets.targets[0].state;
                        facts.damage={target.exists,target.is_player,facts.npc_is_host,target.is_protected,
                            facts.npc_role_allowed,session_values->npc_gate_nonzero?1u:0u,target.is_coop_npc};
                        facts.available|=BS_FACT_DAMAGE;fact_messages|=u64{1}<<0x15;
                    }
                }
                
                
                if(facts.npc_is_host && protected_npc_targets.count) {
                    if(frame.message==4 && facts.npc_role_allowed && npc_gate_current &&
                       !session_values->npc_gate_nonzero)npc_terminal_reject=true;
                    if(frame.message==0x46 && (!facts.npc_role_allowed || batch46_coop_reject))
                        npc_terminal_reject=true;
                }
                
                
                
                if(frame.message==0x15 && have_damage_target && damage_target.target_count==1 &&
                   facts.npc_is_host && (!facts.npc_role_allowed ||
                    damage_coop_match==rf::NativeCoopNpcMatch::Empty || damage_coop_match==rf::NativeCoopNpcMatch::Mismatch)) {
                    const auto& target=damage_target.targets[0].state;
                    if(target.exists && !target.is_player && target.is_protected) {
                        
                        
                        facts.damage={target.exists,target.is_player,facts.npc_is_host,target.is_protected,
                            facts.npc_role_allowed,damage_coop_match==rf::NativeCoopNpcMatch::Mismatch?1u:0u,0};
                        facts.available|=BS_FACT_DAMAGE;fact_messages|=u64{1}<<0x15;
                    }
                }
            }
        }
    }
    if(have_damage_terminal) {
        
        
        const auto& target=damage_target.targets[0].state;
        facts.size=sizeof(facts);facts.version=1;facts.available|=BS_FACT_DAMAGE;
        facts.damage={};facts.damage.target_exists=target.exists;facts.damage.target_is_player=target.is_player;
        fact_messages|=u64{1}<<0x15;
    }
    
    
    const auto block_settings=raw_admission_setting.load(std::memory_order_acquire);
    const auto admission=rf::wire::EvaluateRawAdmission(has_candidate?candidate.profile.flags:0u,
        (block_settings&4u)!=0,(block_settings&1u)!=0,(block_settings&2u)!=0);
    
    rf::CheatReasonTrace cheat_trace{};
    auto decision=admission==rf::wire::RawAdmission::Unavailable?rf::wire::RawValueDecision::Unavailable:
        admission==rf::wire::RawAdmission::Drop?rf::wire::RawValueDecision::Drop:
        
        (npc_terminal_reject || (has_candidate && damage_player_group && !have_damage_target))?rf::wire::RawValueDecision::Drop:
        rf::wire::InspectDecodedRawValues(values.key,values.nonce,plain,native_decrypt_crc,rewritten,
        has_candidate?&candidate:nullptr,(fact_messages || additional_facts_message!=0xffffffffu)?&facts:nullptr,fact_messages,additional_facts_message,&cheat_trace);
    if(decision==rf::wire::RawValueDecision::Unavailable) {
        raw_value_execution.decode_unavailable.fetch_add(1,std::memory_order_relaxed);return 0;
    }
    raw_value_execution.decoded.fetch_add(1,std::memory_order_relaxed);
    if(pending_recovery() || routing_generation.load(std::memory_order_acquire)!=generation ||
       (ticket.retained_source && member_observation_dirty.load(std::memory_order_acquire))) {
        raw_value_execution.stale.fetch_add(1,std::memory_order_relaxed);return -1;
    }
    
    if(ticket.retained_source && raw_member_observations.Complete(ticket,length)) {
        if(auto* proof=raw_member_observations.CriticalEvidence(ticket)){
            const auto tick=GetTickCount64();
            if(frame.message==1 && decision==rf::wire::RawValueDecision::Pass)proof->position_time=tick;
            if(frame.message==0x12)proof->OnThrow(frame.payload,frame.payload_size,decision==rf::wire::RawValueDecision::Drop,local_grab,candidate,tick);
            if(have_local_grab && ((critical_damage && proof->Reject(local_grab,candidate,tick)) ||
               (melee_hit && proof->RemoteMelee(local_grab,candidate,tick))))decision=rf::wire::RawValueDecision::Drop;
        }
        if(frame.message==1 && decision==rf::wire::RawValueDecision::Pass)raw_member_observations.MarkPosition(ticket);
        if(auto* state=raw_member_observations.PolicyState(ticket)) {
            if(has_candidate) {
                const auto added_flags=candidate.profile.flags&~state->profile.flags;
                
                
                if(added_flags&0x100000)queue_notification(ticket,candidate.generation,8,0x100000,frame.message);
                
                
                if(frame.message==0xc && decision!=rf::wire::RawValueDecision::Drop && (added_flags&0x80000))
                    queue_notification(ticket,candidate.generation,9,0x80000,frame.message);
                
                if(frame.message==0xc && (fact_messages&(u64{1}<<0xc)) &&
                   decision!=rf::wire::RawValueDecision::Uncovered && decision!=rf::wire::RawValueDecision::Drop) {
                    equipment_execution.checks.fetch_add(1,std::memory_order_relaxed);
                    for(u32 i=0;i<4;++i)if(state->profile.rings[i]!=candidate.profile.rings[i])
                        equipment_execution.ring_slot_updates.fetch_add(1,std::memory_order_relaxed);
                    if(added_flags&0x80000)equipment_execution.glitch_marks.fetch_add(1,std::memory_order_relaxed);
                    if(added_flags&0x100000)equipment_execution.anomaly_marks.fetch_add(1,std::memory_order_relaxed);
                    if(state->profile.glitch_time_seconds!=candidate.profile.glitch_time_seconds)
                        equipment_execution.timestamp_updates.fetch_add(1,std::memory_order_relaxed);
                    if(decision==rf::wire::RawValueDecision::Rewrite)
                        equipment_execution.team_rewrites.fetch_add(1,std::memory_order_relaxed);
                }
                *state=candidate;
                raw_member_observations.CommitCheatReasons(ticket,candidate.generation,cheat_trace.reasons);
                if(cheat_trace.suspect_light)raw_member_observations.NoteLightMismatch(ticket,candidate.generation,GetTickCount64(),cheat_trace.light_detail);
                raw_member_observations.CommitRelationship(ticket,candidate.generation,relationship);
                raw_member_observations.CommitGlobalBlock(ticket,candidate.generation,global_block);
            }
        }
    }
    if(decision==rf::wire::RawValueDecision::Drop) {
        raw_value_execution.dropped.fetch_add(1,std::memory_order_relaxed);return -1;
    }
    if(decision==rf::wire::RawValueDecision::Rewrite) {
        
        
        if(rewritten.size()!=length)return 0;
        std::memcpy(const_cast<u8*>(input),rewritten.data(),length);
        raw_value_execution.reencoded.fetch_add(1,std::memory_order_relaxed);
    } else if(decision==rf::wire::RawValueDecision::Uncovered)raw_value_execution.uncovered.fetch_add(1,std::memory_order_relaxed);
    return 0;
}
std::int32_t native_decrypt_worker(void* object,u8* output,u32 capacity,const u8* input,u64 length,
        const u8* nonce,u64 nonce_length,rf::wire::OriginalCipherTransform original,u32 header,
        void* selected_member,u64 sender,void* current_session) {
    crypto_execution.entries.fetch_add(1,std::memory_order_relaxed);
    const u64 generation=routing_generation.load(std::memory_order_acquire);
    std::int32_t result=-1;u32 staging_charge=0;++in_callback;
    __try {
        if(!original)return -1;
        const bool active=rf::RoutingGenerationActive(generation) && !pending_recovery() &&
            routing_generation.load(std::memory_order_acquire)==generation;
        const bool application_kind0=(header&0x47u)==0x40u;
        const bool control_kind1=(header&0x47u)==0x41u;
        
        
        if(active && (application_kind0 || control_kind1) &&
           (!object || !output || !input || !nonce || nonce_length!=16 ||
            length>capacity || length>rf::handoff::MaxPayload ||
            !payload_address_range_valid(reinterpret_cast<u64>(input),length) ||
            !payload_address_range_valid(reinterpret_cast<u64>(output),length) ||
            (application_kind0 && length<rf::wire::OriginalPlainHeaderBytes))) {
            crypto_execution.dropped.fetch_add(1,std::memory_order_relaxed);return -1;
        }
        rf::MemberObservations::Ticket ticket{};
        u64 control_generation=0;
        rf::CurrentRawSessionValues session_values{};bool have_session_values=false;
        if(active && ((header&0x47u)==0x40u || control_kind1) && selected_raw_member_source && selected_member && current_session && sender) {
            if(lock_member_observations()) {
                ticket=raw_member_observations.Begin(0);
                
                
                ReleaseSRWLockExclusive(&member_observation_gate);
                have_session_values=!control_kind1 && rf::CopyCurrentRawSession(native_member_identity_methods,raw_matchmaking_getter,
                    current_session,selected_member,sender,session_values,raw_local_user_getter);
                if(have_session_values && raw_npc_gate_cell) {
                    u64 word=0;
                    session_values.npc_gate_available=guarded_read(nullptr,raw_npc_gate_cell,&word,8)!=0;
                    session_values.npc_gate_nonzero=session_values.npc_gate_available && word!=0;
                }
                const auto address=reinterpret_cast<u64>(selected_member);u64 reported=0;
                if(address<=0x00007fffffffffffULL-0xd0) {
                    ticket.identity=observe_callback_identity(reinterpret_cast<void*>(address+0x68));
                    if(ticket.identity && guarded_read(nullptr,address+0xc8,&reported,8)) {
                        if(reported!=sender || ticket.identity!=sender) {
                            raw_value_execution.stale.fetch_add(1,std::memory_order_relaxed);return -1;
                        }
                        ticket.retained_source=true;
                        if(control_kind1 && lock_member_observations()) {
                            
                            
                            ConnectionState candidate{};
                            if(!pending_recovery() && routing_generation.load(std::memory_order_acquire)==generation &&
                               raw_member_observations.ObserveRetainedDelivery(ticket) &&
                               raw_member_observations.CopyPolicyCandidate(ticket,candidate))control_generation=candidate.generation;
                            ReleaseSRWLockExclusive(&member_observation_gate);
                        }
                    }
                }
            }
        }
        if(active && selected_raw_member_source && selected_member && current_session && sender &&
           ((header&0x47u)==0x40u || control_kind1) && !ticket.epoch) {
            raw_value_execution.stale.fetch_add(1,std::memory_order_relaxed);return -1;
        }
        if(active && length<=capacity && length<=rf::handoff::MaxPayload &&
           inspect_pre_native_wire(object,input,static_cast<u32>(length),nonce,nonce_length,header,generation,ticket,
               have_session_values?&session_values:nullptr)<0)return -1;
        
        
        crypto_execution.original_calls.fetch_add(1,std::memory_order_relaxed);
        result=original(object,output,capacity,input,length,nonce,nonce_length);
        if(result<0)crypto_execution.native_failures.fetch_add(1,std::memory_order_relaxed);
        else if(rf::RoutingGenerationActive(generation) && !pending_recovery() &&
                routing_generation.load(std::memory_order_acquire)==generation) {
            if((header&0x47u)==0x40u && (length>capacity || length>rf::handoff::MaxPayload || !output)) {
                crypto_execution.dropped.fetch_add(1,std::memory_order_relaxed);result=-1;
            } else if(control_kind1) {
                
                
                
                
                const auto direct_block=control_generation?
                    copy_direct_block_values(raw_member_observations,ticket,generation,false,control_generation,true):DirectBlockValues{};
                auto admission=rf::wire::RawAdmission::Unavailable;
                if(control_generation && lock_member_observations()) {
                    ConnectionState candidate{};
                    if(raw_member_observations.CopyPolicyCandidate(ticket,candidate) && candidate.generation==control_generation && !pending_recovery() &&
                       !member_observation_dirty.load(std::memory_order_acquire) &&
                       routing_generation.load(std::memory_order_acquire)==generation) {
                        const auto direct_values=apply_direct_block_values(raw_member_observations,ticket,candidate,direct_block);
                        const auto settings=raw_admission_setting.load(std::memory_order_acquire);
                        admission=rf::wire::EvaluateRawAdmission(candidate.profile.flags,
                            (settings&4u)!=0,(settings&1u)!=0,(settings&2u)!=0);
                        if(auto* state=raw_member_observations.PolicyState(ticket)) {
                            *state=candidate;
                            commit_direct_block_values(raw_member_observations,ticket,direct_values);
                        } else {
                            
                            raw_member_observations.CommitPendingBlockValues(ticket,direct_values.member_generation,
                                direct_values.relationship,direct_values.global_block);
                        }
                    }
                    ReleaseSRWLockExclusive(&member_observation_gate);
                }
                if(admission==rf::wire::RawAdmission::Unavailable)crypto_execution.uncovered.fetch_add(1,std::memory_order_relaxed);
                else {
                    crypto_execution.checked.fetch_add(1,std::memory_order_relaxed);
                    if(admission==rf::wire::RawAdmission::Drop) {
                        crypto_execution.dropped.fetch_add(1,std::memory_order_relaxed);result=-1;
                    }
                }
            } else result=inspect_native_plain(output,static_cast<u32>(length),header,result,generation,staging_charge);
        } else crypto_execution.stale.fetch_add(1,std::memory_order_relaxed);
    } __finally {finish_staging(staging_charge);--in_callback;}
    return result;
}
void set64(u8 *target,u64 value){std::memcpy(target,&value,sizeof(value));}
bool prepare(u8 *base) {
    if(adapter.prepared)return adapter.base==base;
#ifdef BS_GAME_CONTROL_TESTING
    if(test_backend){
        bool retained=false;u32 error=0;
        const bool okay=test_backend->prepare(test_backend->context,&retained,&error);
        adapter.restart_required=retained && !okay;adapter.system_error=error;
        if(okay){adapter.base=base;adapter.patch_count=prepared_patch_count;adapter.prepared=true;adapter.state=BS_GAME_PREPARED;}
        return okay;
    }
#endif
    
    
    if(adapter.arena || !check_image(base,false))return false;
    adapter.base=base;adapter.arena=allocate_near(base);
    adapter.runtime=static_cast<FixedExperimental *>(VirtualAlloc(nullptr,sizeof(FixedExperimental),MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    adapter.extensions=BsCreate();
    if(!adapter.arena || !adapter.runtime || !adapter.extensions)return false;
    HMODULE pinned{};
#ifndef BS_GAME_TESTING
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&BsGameInstall),&pinned))return false;
#else
    (void)pinned;
#endif
    const void *workers[]={reinterpret_cast<void *>(&consume_entry),reinterpret_cast<void *>(&create_entry),
        reinterpret_cast<void *>(&remove_entry),reinterpret_cast<void *>(&clear_entry),reinterpret_cast<void *>(&ingress_entry)};
    u32 cursor=0;
    for(u32 i=0;i<5;++i){
        const auto &h=game_hooks[i];u8 *trampoline=adapter.arena+cursor;
        std::memcpy(trampoline,h.image,h.image_size);set64(trampoline+h.continuation,reinterpret_cast<u64>(base+h.rva+h.size));
        adapter.unwind[i]=reinterpret_cast<PRUNTIME_FUNCTION>(trampoline+h.table_offset);
        if(!RtlAddFunctionTable(adapter.unwind[i],1,reinterpret_cast<DWORD64>(trampoline)))return false;
        ++adapter.unwind_count;cursor=(cursor+h.image_size+15)&~15u;
        auto &bytes=adapter.replacements[i];bytes.fill(0x90);bytes[0]=0xff;bytes[1]=0x25;
        for(u32 j=2;j<6;++j)bytes[j]=0;set64(bytes.data()+6,reinterpret_cast<u64>(workers[i]));
        adapter.patches[i]={base+h.rva,h.original,bytes.data(),h.size,trampoline,h.boundaries,h.boundary_count,false};
        if(i)adapter.lifecycle[i-1]={trampoline,adapter.runtime,i};
    }
    u8 *raw=adapter.arena+cursor;std::memcpy(raw,raw_gateway,sizeof(raw_gateway));
    set64(raw+raw_context_offset,reinterpret_cast<u64>(adapter.runtime));set64(raw+raw_worker_offset,reinterpret_cast<u64>(&raw_entry));
    adapter.unwind[5]=reinterpret_cast<PRUNTIME_FUNCTION>(raw+raw_table_offset);
    if(!RtlAddFunctionTable(adapter.unwind[5],1,reinterpret_cast<DWORD64>(raw)))return false;
    ++adapter.unwind_count;
    const auto displacement=reinterpret_cast<intptr_t>(raw)-reinterpret_cast<intptr_t>(base+raw_rva+5);
    if(displacement<std::numeric_limits<int32_t>::min() || displacement>std::numeric_limits<int32_t>::max())return false;
    auto &replacement=adapter.replacements[5];replacement.fill(0x90);replacement[0]=0xe8;
    const auto relative=static_cast<int32_t>(displacement);std::memcpy(replacement.data()+1,&relative,4);
    adapter.patches[5]={base+raw_rva,raw_original,replacement.data(),7,raw,raw_boundaries,2,true};
    cursor=(cursor+sizeof(raw_gateway)+15)&~15u;
    const u8* ct_images[]={ct_drain_gateway,ct_yield_gateway,ct_copy_gateway};
    const u32 ct_sizes[]={sizeof(ct_drain_gateway),sizeof(ct_yield_gateway),sizeof(ct_copy_gateway)};
    const u32 ct_workers[]={ct_drain_worker_offset,ct_yield_worker_offset,ct_copy_worker_offset};
    const u32 ct_tables[]={ct_drain_table_offset,ct_yield_table_offset,ct_copy_table_offset};
    const void* ct_callbacks[]={reinterpret_cast<void*>(&ct_drain_worker),reinterpret_cast<void*>(&ct_yield_worker),reinterpret_cast<void*>(&ct_copy_worker)};
    const u32 ct_rvas[]={0x19974e9,0x1997559,0x1fd0f30};
    const u8* ct_originals[]={ct_drain_original,ct_yield_original,ct_copy_original};
    const u32 ct_lengths[]={sizeof(ct_drain_original),sizeof(ct_yield_original),sizeof(ct_copy_original)};
    static const u8 entry_only[]={0};
    for(u32 i=0;i<3;++i) {
        if(cursor+ct_sizes[i]+80>=arena_size)return false;
        u8* gateway=adapter.arena+cursor;std::memcpy(gateway,ct_images[i],ct_sizes[i]);
        set64(gateway+ct_workers[i],reinterpret_cast<u64>(ct_callbacks[i]));
        adapter.unwind[6+i]=reinterpret_cast<PRUNTIME_FUNCTION>(gateway+ct_tables[i]);
        if(!RtlAddFunctionTable(adapter.unwind[6+i],1,reinterpret_cast<DWORD64>(gateway)))return false;
        ++adapter.unwind_count;cursor=(cursor+ct_sizes[i]+15)&~15u;
        u8* resume=adapter.arena+cursor;std::memset(resume,0x90,32);
        if(i==2) {
            std::memcpy(resume,ct_copy_original,sizeof(ct_copy_original));
            resume[10]=0xff;resume[11]=0x25;std::memset(resume+12,0,4);
            set64(resume+16,reinterpret_cast<u64>(base+ct_rvas[i]+ct_lengths[i]));
            ct_copy_forward=resume;
        } else {
            
            
            resume[0]=0xff;resume[1]=0x25;std::memset(resume+2,0,4);
            set64(resume+6,reinterpret_cast<u64>(base+ct_rvas[i]));
        }
        cursor+=32;
        if(i==2) {
            ct_copy_skip=adapter.arena+cursor;
            const u8 skip[]={0x48,0x89,0xc8,0xc3}; 
            std::memcpy(ct_copy_skip,skip,sizeof(skip));cursor+=16;
        }
        auto& ct_replacement=adapter.replacements[6+i];ct_replacement.fill(0x90);ct_replacement[0]=0xe8;
        const auto delta=reinterpret_cast<intptr_t>(gateway)-reinterpret_cast<intptr_t>(base+ct_rvas[i]+5);
        if(delta<std::numeric_limits<int32_t>::min() || delta>std::numeric_limits<int32_t>::max())return false;
        const auto rel=static_cast<int32_t>(delta);std::memcpy(ct_replacement.data()+1,&rel,4);
        adapter.patches[6+i]={base+ct_rvas[i],ct_originals[i],ct_replacement.data(),ct_lengths[i],resume,entry_only,1,false};
    }
    
    
    cursor=(cursor+15)&~15u;
    u8* decrypt=adapter.arena+cursor;
    if(cursor+sizeof(native_decrypt_gateway)+32>=arena_size)return false;
    std::memcpy(decrypt,native_decrypt_gateway,sizeof(native_decrypt_gateway));
    set64(decrypt+native_decrypt_worker_offset,reinterpret_cast<u64>(&native_decrypt_worker));
    adapter.unwind[9]=reinterpret_cast<PRUNTIME_FUNCTION>(decrypt+native_decrypt_table_offset);
    if(!RtlAddFunctionTable(adapter.unwind[9],1,reinterpret_cast<DWORD64>(decrypt)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(native_decrypt_gateway)+15)&~15u;
    u8* resume=adapter.arena+cursor;
    std::memcpy(resume,native_decrypt_site,5);
    resume[5]=0x0f;resume[6]=0x89;
    const auto resume_delta=reinterpret_cast<intptr_t>(base+NativeDecryptSuccessRva)-reinterpret_cast<intptr_t>(resume+11);
    if(resume_delta<std::numeric_limits<int32_t>::min() || resume_delta>std::numeric_limits<int32_t>::max())return false;
    const auto resume_relative=static_cast<int32_t>(resume_delta);std::memcpy(resume+7,&resume_relative,4);
    resume[11]=0xff;resume[12]=0x25;std::memset(resume+13,0,4);
    set64(resume+17,reinterpret_cast<u64>(base+NativeDecryptRva+7));
    auto& replacement_decrypt=adapter.replacements[9];replacement_decrypt.fill(0x90);replacement_decrypt[0]=0xe8;
    const auto delta_decrypt=reinterpret_cast<intptr_t>(decrypt)-reinterpret_cast<intptr_t>(base+NativeDecryptRva+5);
    if(delta_decrypt<std::numeric_limits<int32_t>::min() || delta_decrypt>std::numeric_limits<int32_t>::max())return false;
    const auto relative_decrypt=static_cast<int32_t>(delta_decrypt);std::memcpy(replacement_decrypt.data()+1,&relative_decrypt,4);
    static const u8 decrypt_boundaries[]={0};
    adapter.patches[9]={base+NativeDecryptRva,native_decrypt_site,replacement_decrypt.data(),7,resume,decrypt_boundaries,1,false};
    cursor+=32; 
    
    namespace sg=rf::source_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(sg::Image)+16>=arena_size)return false;
    u8* source=adapter.arena+cursor;
    std::memcpy(source,sg::Image,sizeof(sg::Image));
    set64(source+sg::WorkerOffset,reinterpret_cast<u64>(&rf::SourceDispatchWorker));
    set64(source+sg::ThunkPointerOffset,reinterpret_cast<u64>(source+sg::ThunkEntry));
    set64(source+sg::HandlerPointerOffset,rf::SourceDispatchUnwindAddress());
    adapter.unwind[10]=reinterpret_cast<PRUNTIME_FUNCTION>(source+sg::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[10],sg::FunctionCount,reinterpret_cast<DWORD64>(source)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(sg::Image)+15)&~15u;
    u8* source_resume=adapter.arena+cursor;
    
    
    for(u32 offset:sg::Boundaries) {
        source_resume[offset]=0xe9;
        const auto jump=reinterpret_cast<intptr_t>(base+sg::SiteRva)-reinterpret_cast<intptr_t>(source_resume+offset+5);
        if(jump<std::numeric_limits<int32_t>::min() || jump>std::numeric_limits<int32_t>::max())return false;
        const auto rel=static_cast<int32_t>(jump);std::memcpy(source_resume+offset+1,&rel,4);
    }
    cursor+=16;
    auto& source_replacement=adapter.replacements[10];source_replacement.fill(0x90);source_replacement[0]=0xe8;
    const auto source_delta=reinterpret_cast<intptr_t>(source)-reinterpret_cast<intptr_t>(base+sg::SiteRva+5);
    if(source_delta<std::numeric_limits<int32_t>::min() || source_delta>std::numeric_limits<int32_t>::max())return false;
    const auto source_rel=static_cast<int32_t>(source_delta);std::memcpy(source_replacement.data()+1,&source_rel,4);
    adapter.patches[10]={base+sg::SiteRva,sg::OriginalSite,source_replacement.data(),sizeof(sg::OriginalSite),
        source_resume,sg::Boundaries,sizeof(sg::Boundaries),false};
    
    
    namespace bg=rf::binding_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(bg::Image)+16>=arena_size)return false;
    u8* binding=adapter.arena+cursor;std::memcpy(binding,bg::Image,sizeof(bg::Image));
    set64(binding+bg::WorkerOffset,reinterpret_cast<u64>(&rf::SourceBindingWorker));
    set64(binding+bg::NativeOffset,reinterpret_cast<u64>(base+bg::TargetRva));
    adapter.unwind[11]=reinterpret_cast<PRUNTIME_FUNCTION>(binding+bg::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[11],1,reinterpret_cast<DWORD64>(binding)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(bg::Image)+15)&~15u;
    u8* binding_resume=adapter.arena+cursor;binding_resume[0]=0xe9;
    const auto binding_back=reinterpret_cast<intptr_t>(base+bg::SiteRva)-reinterpret_cast<intptr_t>(binding_resume+5);
    if(binding_back<std::numeric_limits<int32_t>::min() || binding_back>std::numeric_limits<int32_t>::max())return false;
    const auto binding_back_rel=static_cast<int32_t>(binding_back);std::memcpy(binding_resume+1,&binding_back_rel,4);cursor+=16;
    auto& binding_replacement=adapter.replacements[11];binding_replacement.fill(0x90);binding_replacement[0]=0xe8;
    const auto binding_delta=reinterpret_cast<intptr_t>(binding)-reinterpret_cast<intptr_t>(base+bg::SiteRva+5);
    if(binding_delta<std::numeric_limits<int32_t>::min() || binding_delta>std::numeric_limits<int32_t>::max())return false;
    const auto binding_rel=static_cast<int32_t>(binding_delta);std::memcpy(binding_replacement.data()+1,&binding_rel,4);
    adapter.patches[11]={base+bg::SiteRva,bg::OriginalSite,binding_replacement.data(),sizeof(bg::OriginalSite),
        binding_resume,bg::Boundaries,sizeof(bg::Boundaries),false};
    
    
    namespace bc=rf::binding_clear_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(bc::Image)+16>=arena_size)return false;
    u8* binding_clear=adapter.arena+cursor;std::memcpy(binding_clear,bc::Image,sizeof(bc::Image));
    set64(binding_clear+bc::WorkerOffset,reinterpret_cast<u64>(&rf::InvalidateSourceBindingObservation));
    adapter.unwind[12]=reinterpret_cast<PRUNTIME_FUNCTION>(binding_clear+bc::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[12],1,reinterpret_cast<DWORD64>(binding_clear)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(bc::Image)+15)&~15u;
    u8* clear_resume=adapter.arena+cursor;clear_resume[0]=0xe9;
    const auto clear_back=reinterpret_cast<intptr_t>(base+bc::SiteRva)-reinterpret_cast<intptr_t>(clear_resume+5);
    if(clear_back<std::numeric_limits<int32_t>::min() || clear_back>std::numeric_limits<int32_t>::max())return false;
    const auto clear_back_rel=static_cast<int32_t>(clear_back);std::memcpy(clear_resume+1,&clear_back_rel,4);cursor+=16;
    auto& clear_replacement=adapter.replacements[12];clear_replacement.fill(0x90);clear_replacement[0]=0xe8;
    const auto clear_delta=reinterpret_cast<intptr_t>(binding_clear)-reinterpret_cast<intptr_t>(base+bc::SiteRva+5);
    if(clear_delta<std::numeric_limits<int32_t>::min() || clear_delta>std::numeric_limits<int32_t>::max())return false;
    const auto clear_rel=static_cast<int32_t>(clear_delta);std::memcpy(clear_replacement.data()+1,&clear_rel,4);
    adapter.patches[12]={base+bc::SiteRva,bc::OriginalSite,clear_replacement.data(),sizeof(bc::OriginalSite),
        clear_resume,bc::Boundaries,sizeof(bc::Boundaries),false};
    
    
    namespace sr=rf::session_revoke_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(sr::Image)+16>=arena_size)return false;
    u8* revoke=adapter.arena+cursor;std::memcpy(revoke,sr::Image,sizeof(sr::Image));
    set64(revoke+sr::WorkerOffset,reinterpret_cast<u64>(&rf::InvalidateSourceSessionObservation));
    set64(revoke+sr::NativeOffset,reinterpret_cast<u64>(base+sr::TargetRva));
    adapter.unwind[13]=reinterpret_cast<PRUNTIME_FUNCTION>(revoke+sr::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[13],1,reinterpret_cast<DWORD64>(revoke)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(sr::Image)+15)&~15u;
    u8* revoke_resume=adapter.arena+cursor;revoke_resume[0]=0xe9;
    const auto revoke_back=reinterpret_cast<intptr_t>(base+sr::SiteRva)-reinterpret_cast<intptr_t>(revoke_resume+5);
    if(revoke_back<std::numeric_limits<int32_t>::min() || revoke_back>std::numeric_limits<int32_t>::max())return false;
    const auto revoke_back_rel=static_cast<int32_t>(revoke_back);std::memcpy(revoke_resume+1,&revoke_back_rel,4);cursor+=16;
    auto& revoke_replacement=adapter.replacements[13];revoke_replacement.fill(0x90);revoke_replacement[0]=0xe8;
    const auto revoke_delta=reinterpret_cast<intptr_t>(revoke)-reinterpret_cast<intptr_t>(base+sr::SiteRva+5);
    if(revoke_delta<std::numeric_limits<int32_t>::min() || revoke_delta>std::numeric_limits<int32_t>::max())return false;
    const auto revoke_rel=static_cast<int32_t>(revoke_delta);std::memcpy(revoke_replacement.data()+1,&revoke_rel,4);
    adapter.patches[13]={base+sr::SiteRva,sr::OriginalSite,revoke_replacement.data(),sizeof(sr::OriginalSite),
        revoke_resume,sr::Boundaries,sizeof(sr::Boundaries),false};
    
    namespace sa=rf::session_assignment_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(sa::Image)+16>=arena_size)return false;
    u8* assignment=adapter.arena+cursor;std::memcpy(assignment,sa::Image,sizeof(sa::Image));
    set64(assignment+sa::WorkerOffset,reinterpret_cast<u64>(&rf::SourceSessionAssignmentWorker));
    set64(assignment+sa::NativeOffset,reinterpret_cast<u64>(base+sa::TargetRva));
    adapter.unwind[14]=reinterpret_cast<PRUNTIME_FUNCTION>(assignment+sa::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[14],1,reinterpret_cast<DWORD64>(assignment)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(sa::Image)+15)&~15u;
    u8* assignment_resume=adapter.arena+cursor;assignment_resume[0]=0xe9;
    const auto assignment_back=reinterpret_cast<intptr_t>(base+sa::SiteRva)-reinterpret_cast<intptr_t>(assignment_resume+5);
    if(assignment_back<std::numeric_limits<int32_t>::min() || assignment_back>std::numeric_limits<int32_t>::max())return false;
    const auto assignment_back_rel=static_cast<int32_t>(assignment_back);std::memcpy(assignment_resume+1,&assignment_back_rel,4);cursor+=16;
    auto& assignment_replacement=adapter.replacements[14];assignment_replacement.fill(0x90);assignment_replacement[0]=0xe8;
    const auto assignment_delta=reinterpret_cast<intptr_t>(assignment)-reinterpret_cast<intptr_t>(base+sa::SiteRva+5);
    if(assignment_delta<std::numeric_limits<int32_t>::min() || assignment_delta>std::numeric_limits<int32_t>::max())return false;
    const auto assignment_rel=static_cast<int32_t>(assignment_delta);std::memcpy(assignment_replacement.data()+1,&assignment_rel,4);
    adapter.patches[14]={base+sa::SiteRva,sa::OriginalSite,assignment_replacement.data(),sizeof(sa::OriginalSite),
        assignment_resume,sa::Boundaries,sizeof(sa::Boundaries),false};
    
    namespace po=rf::payload_origin_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(po::Image)+16>=arena_size)return false;
    u8* payload=adapter.arena+cursor;std::memcpy(payload,po::Image,sizeof(po::Image));
    set64(payload+po::WorkerOffset,reinterpret_cast<u64>(&rf::SourcePayloadCopyWorker));
    set64(payload+po::NativeOffset,reinterpret_cast<u64>(base+po::TargetRva));
    adapter.unwind[15]=reinterpret_cast<PRUNTIME_FUNCTION>(payload+po::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[15],1,reinterpret_cast<DWORD64>(payload)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(po::Image)+15)&~15u;
    u8* payload_resume=adapter.arena+cursor;payload_resume[0]=0xe9;
    const auto payload_back=reinterpret_cast<intptr_t>(base+po::SiteRva)-reinterpret_cast<intptr_t>(payload_resume+5);
    if(payload_back<std::numeric_limits<int32_t>::min() || payload_back>std::numeric_limits<int32_t>::max())return false;
    const auto payload_back_rel=static_cast<int32_t>(payload_back);std::memcpy(payload_resume+1,&payload_back_rel,4);cursor+=16;
    auto& payload_replacement=adapter.replacements[15];payload_replacement.fill(0x90);payload_replacement[0]=0xe8;
    const auto payload_delta=reinterpret_cast<intptr_t>(payload)-reinterpret_cast<intptr_t>(base+po::SiteRva+5);
    if(payload_delta<std::numeric_limits<int32_t>::min() || payload_delta>std::numeric_limits<int32_t>::max())return false;
    const auto payload_rel=static_cast<int32_t>(payload_delta);std::memcpy(payload_replacement.data()+1,&payload_rel,4);
    adapter.patches[15]={base+po::SiteRva,po::OriginalSite,payload_replacement.data(),sizeof(po::OriginalSite),
        payload_resume,po::Boundaries,sizeof(po::Boundaries),false};
    
    
    namespace lr=rf::lifecycle_retire_gateway;
    for(u32 ordinal=0;ordinal<2;++ordinal) {
        const auto& site=lr::Sites[ordinal];const u32 index=16+ordinal;
        cursor=(cursor+15)&~15u;
        if(cursor+sizeof(lr::Image)+16>=arena_size)return false;
        u8* gate=adapter.arena+cursor;std::memcpy(gate,lr::Image,sizeof(lr::Image));
        set64(gate+lr::WorkerOffset,reinterpret_cast<u64>(&rf::InvalidateSourceSessionObservation));
        set64(gate+lr::NativeOffset,reinterpret_cast<u64>(base+site.target));
        adapter.unwind[index]=reinterpret_cast<PRUNTIME_FUNCTION>(gate+lr::FunctionTableOffset);
        if(!RtlAddFunctionTable(adapter.unwind[index],1,reinterpret_cast<DWORD64>(gate)))return false;
        ++adapter.unwind_count;cursor=(cursor+sizeof(lr::Image)+15)&~15u;
        u8* retire_resume=adapter.arena+cursor;retire_resume[0]=0xe9;
        const auto back=reinterpret_cast<intptr_t>(base+site.rva)-reinterpret_cast<intptr_t>(retire_resume+5);
        if(back<std::numeric_limits<int32_t>::min() || back>std::numeric_limits<int32_t>::max())return false;
        const auto back_rel=static_cast<int32_t>(back);std::memcpy(retire_resume+1,&back_rel,4);cursor+=16;
        auto& retire_replacement=adapter.replacements[index];retire_replacement.fill(0x90);retire_replacement[0]=0xe8;
        const auto delta=reinterpret_cast<intptr_t>(gate)-reinterpret_cast<intptr_t>(base+site.rva+5);
        if(delta<std::numeric_limits<int32_t>::min() || delta>std::numeric_limits<int32_t>::max())return false;
        const auto rel=static_cast<int32_t>(delta);std::memcpy(retire_replacement.data()+1,&rel,4);
        adapter.patches[index]={base+site.rva,site.original,retire_replacement.data(),sizeof(site.original),
            retire_resume,lr::Boundaries,sizeof(lr::Boundaries),false};
    }
    
    namespace dq=rf::source_dequeue_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(dq::Image)+16>=arena_size)return false;
    u8* dequeue_gate=adapter.arena+cursor;std::memcpy(dequeue_gate,dq::Image,sizeof(dq::Image));
    set64(dequeue_gate+dq::WorkerOffset,reinterpret_cast<u64>(&rf::SourceDequeueWorker));
    set64(dequeue_gate+dq::NativeOffset,reinterpret_cast<u64>(base+dq::TargetRva));
    set64(dequeue_gate+dq::ThunkPointerOffset,reinterpret_cast<u64>(dequeue_gate+dq::ThunkOffset));
    adapter.unwind[18]=reinterpret_cast<PRUNTIME_FUNCTION>(dequeue_gate+dq::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[18],dq::FunctionCount,reinterpret_cast<DWORD64>(dequeue_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(dq::Image)+15)&~15u;
    u8* dequeue_resume=adapter.arena+cursor;dequeue_resume[0]=0xe9;
    const auto dequeue_back=reinterpret_cast<intptr_t>(base+dq::SiteRva)-reinterpret_cast<intptr_t>(dequeue_resume+5);
    if(dequeue_back<std::numeric_limits<int32_t>::min() || dequeue_back>std::numeric_limits<int32_t>::max())return false;
    const auto dequeue_back_rel=static_cast<int32_t>(dequeue_back);std::memcpy(dequeue_resume+1,&dequeue_back_rel,4);cursor+=16;
    auto& dequeue_replacement=adapter.replacements[18];dequeue_replacement.fill(0x90);dequeue_replacement[0]=0xe8;
    const auto dequeue_delta=reinterpret_cast<intptr_t>(dequeue_gate)-reinterpret_cast<intptr_t>(base+dq::SiteRva+5);
    if(dequeue_delta<std::numeric_limits<int32_t>::min() || dequeue_delta>std::numeric_limits<int32_t>::max())return false;
    const auto dequeue_rel=static_cast<int32_t>(dequeue_delta);std::memcpy(dequeue_replacement.data()+1,&dequeue_rel,4);
    adapter.patches[18]={base+dq::SiteRva,dq::OriginalSite,dequeue_replacement.data(),sizeof(dq::OriginalSite),
        dequeue_resume,dq::Boundaries,sizeof(dq::Boundaries),false};
    namespace sl=rf::source_selection_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(sl::Image)+16>=arena_size)return false;
    u8* selection_gate=adapter.arena+cursor;std::memcpy(selection_gate,sl::Image,sizeof(sl::Image));
    set64(selection_gate+sl::WorkerOffset,reinterpret_cast<u64>(&rf::SourceSelectionWorker));
    set64(selection_gate+sl::NativeOffset,reinterpret_cast<u64>(base+sl::TargetRva));
    adapter.unwind[19]=reinterpret_cast<PRUNTIME_FUNCTION>(selection_gate+sl::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[19],sl::FunctionCount,reinterpret_cast<DWORD64>(selection_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(sl::Image)+15)&~15u;
    u8* selection_resume=adapter.arena+cursor;selection_resume[0]=0xe9;
    const auto selection_back=reinterpret_cast<intptr_t>(base+sl::SiteRva)-reinterpret_cast<intptr_t>(selection_resume+5);
    if(selection_back<std::numeric_limits<int32_t>::min() || selection_back>std::numeric_limits<int32_t>::max())return false;
    const auto selection_back_rel=static_cast<int32_t>(selection_back);std::memcpy(selection_resume+1,&selection_back_rel,4);cursor+=16;
    auto& selection_replacement=adapter.replacements[19];selection_replacement.fill(0x90);selection_replacement[0]=0xe8;
    const auto selection_delta=reinterpret_cast<intptr_t>(selection_gate)-reinterpret_cast<intptr_t>(base+sl::SiteRva+5);
    if(selection_delta<std::numeric_limits<int32_t>::min() || selection_delta>std::numeric_limits<int32_t>::max())return false;
    const auto selection_rel=static_cast<int32_t>(selection_delta);std::memcpy(selection_replacement.data()+1,&selection_rel,4);
    adapter.patches[19]={base+sl::SiteRva,sl::OriginalSite,selection_replacement.data(),sizeof(sl::OriginalSite),
        selection_resume,sl::Boundaries,sizeof(sl::Boundaries),false};
    
    namespace qo=rf::queue_ordinary_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(qo::Image)+16>=arena_size)return false;
    u8* queue_ordinary_gate=adapter.arena+cursor;std::memcpy(queue_ordinary_gate,qo::Image,sizeof(qo::Image));
    set64(queue_ordinary_gate+qo::WorkerOffset,reinterpret_cast<u64>(&rf::SourceQueueCommitWorker));
    adapter.unwind[20]=reinterpret_cast<PRUNTIME_FUNCTION>(queue_ordinary_gate+qo::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[20],1,reinterpret_cast<DWORD64>(queue_ordinary_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(qo::Image)+15)&~15u;
    u8* queue_ordinary_resume=adapter.arena+cursor;queue_ordinary_resume[0]=0xe9;
    const auto queue_ordinary_back=reinterpret_cast<intptr_t>(base+qo::SiteRva)-reinterpret_cast<intptr_t>(queue_ordinary_resume+5);
    if(queue_ordinary_back<std::numeric_limits<int32_t>::min() || queue_ordinary_back>std::numeric_limits<int32_t>::max())return false;
    const auto queue_ordinary_back_rel=static_cast<int32_t>(queue_ordinary_back);std::memcpy(queue_ordinary_resume+1,&queue_ordinary_back_rel,4);cursor+=16;
    auto& queue_ordinary_replacement=adapter.replacements[20];queue_ordinary_replacement.fill(0x90);queue_ordinary_replacement[0]=0xe8;
    const auto queue_ordinary_delta=reinterpret_cast<intptr_t>(queue_ordinary_gate)-reinterpret_cast<intptr_t>(base+qo::SiteRva+5);
    if(queue_ordinary_delta<std::numeric_limits<int32_t>::min() || queue_ordinary_delta>std::numeric_limits<int32_t>::max())return false;
    const auto queue_ordinary_rel=static_cast<int32_t>(queue_ordinary_delta);std::memcpy(queue_ordinary_replacement.data()+1,&queue_ordinary_rel,4);
    adapter.patches[20]={base+qo::SiteRva,qo::OriginalSite,queue_ordinary_replacement.data(),sizeof(qo::OriginalSite),
        queue_ordinary_resume,qo::Boundaries,sizeof(qo::Boundaries),false};
    namespace qd=rf::queue_delayed_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(qd::Image)+16>=arena_size)return false;
    u8* queue_delayed_gate=adapter.arena+cursor;std::memcpy(queue_delayed_gate,qd::Image,sizeof(qd::Image));
    set64(queue_delayed_gate+qd::WorkerOffset,reinterpret_cast<u64>(&rf::SourceQueueCommitWorker));
    adapter.unwind[21]=reinterpret_cast<PRUNTIME_FUNCTION>(queue_delayed_gate+qd::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[21],1,reinterpret_cast<DWORD64>(queue_delayed_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(qd::Image)+15)&~15u;
    u8* queue_delayed_resume=adapter.arena+cursor;queue_delayed_resume[0]=0xe9;
    const auto queue_delayed_back=reinterpret_cast<intptr_t>(base+qd::SiteRva)-reinterpret_cast<intptr_t>(queue_delayed_resume+5);
    if(queue_delayed_back<std::numeric_limits<int32_t>::min() || queue_delayed_back>std::numeric_limits<int32_t>::max())return false;
    const auto queue_delayed_back_rel=static_cast<int32_t>(queue_delayed_back);std::memcpy(queue_delayed_resume+1,&queue_delayed_back_rel,4);cursor+=16;
    auto& queue_delayed_replacement=adapter.replacements[21];queue_delayed_replacement.fill(0x90);queue_delayed_replacement[0]=0xe8;
    const auto queue_delayed_delta=reinterpret_cast<intptr_t>(queue_delayed_gate)-reinterpret_cast<intptr_t>(base+qd::SiteRva+5);
    if(queue_delayed_delta<std::numeric_limits<int32_t>::min() || queue_delayed_delta>std::numeric_limits<int32_t>::max())return false;
    const auto queue_delayed_rel=static_cast<int32_t>(queue_delayed_delta);std::memcpy(queue_delayed_replacement.data()+1,&queue_delayed_rel,4);
    adapter.patches[21]={base+qd::SiteRva,qd::OriginalSite,queue_delayed_replacement.data(),sizeof(qd::OriginalSite),
        queue_delayed_resume,qd::Boundaries,sizeof(qd::Boundaries),false};
    
    // Resume at offset 0 or 3 without repeating a completed free.
    namespace pf0=rf::payload_free_0_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(pf0::Image)+48>=arena_size)return false;
    u8* payload_free_0_gate=adapter.arena+cursor;std::memcpy(payload_free_0_gate,pf0::Image,sizeof(pf0::Image));
    set64(payload_free_0_gate+pf0::WorkerOffset,reinterpret_cast<u64>(&rf::SourcePayloadReleaseWorker));
    adapter.unwind[22]=reinterpret_cast<PRUNTIME_FUNCTION>(payload_free_0_gate+pf0::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[22],1,reinterpret_cast<DWORD64>(payload_free_0_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(pf0::Image)+15)&~15u;
    u8* payload_free_0_resume=adapter.arena+cursor;std::memset(payload_free_0_resume,0x90,48);
    payload_free_0_resume[0]=0xeb;payload_free_0_resume[1]=30; 
    payload_free_0_resume[3]=0xeb;payload_free_0_resume[4]=27; 
    payload_free_0_resume[32]=0xe9;
    const auto payload_free_0_back=reinterpret_cast<intptr_t>(base+pf0::SiteRva)-reinterpret_cast<intptr_t>(payload_free_0_resume+37);
    if(payload_free_0_back<std::numeric_limits<int32_t>::min() || payload_free_0_back>std::numeric_limits<int32_t>::max())return false;
    const auto payload_free_0_back_rel=static_cast<int32_t>(payload_free_0_back);std::memcpy(payload_free_0_resume+33,&payload_free_0_back_rel,4);cursor+=48;
    auto& payload_free_0_replacement=adapter.replacements[22];payload_free_0_replacement.fill(0x90);payload_free_0_replacement[0]=0xe8;
    const auto payload_free_0_delta=reinterpret_cast<intptr_t>(payload_free_0_gate)-reinterpret_cast<intptr_t>(base+pf0::SiteRva+5);
    if(payload_free_0_delta<std::numeric_limits<int32_t>::min() || payload_free_0_delta>std::numeric_limits<int32_t>::max())return false;
    const auto payload_free_0_rel=static_cast<int32_t>(payload_free_0_delta);std::memcpy(payload_free_0_replacement.data()+1,&payload_free_0_rel,4);
    adapter.patches[22]={base+pf0::SiteRva,pf0::OriginalSite,payload_free_0_replacement.data(),sizeof(pf0::OriginalSite),
        payload_free_0_resume,pf0::Boundaries,sizeof(pf0::Boundaries),false};
    namespace pf1=rf::payload_free_1_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(pf1::Image)+48>=arena_size)return false;
    u8* payload_free_1_gate=adapter.arena+cursor;std::memcpy(payload_free_1_gate,pf1::Image,sizeof(pf1::Image));
    set64(payload_free_1_gate+pf1::WorkerOffset,reinterpret_cast<u64>(&rf::SourcePayloadReleaseWorker));
    adapter.unwind[23]=reinterpret_cast<PRUNTIME_FUNCTION>(payload_free_1_gate+pf1::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[23],1,reinterpret_cast<DWORD64>(payload_free_1_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(pf1::Image)+15)&~15u;
    u8* payload_free_1_resume=adapter.arena+cursor;std::memset(payload_free_1_resume,0x90,48);
    payload_free_1_resume[0]=0xeb;payload_free_1_resume[1]=30; 
    payload_free_1_resume[3]=0xeb;payload_free_1_resume[4]=27; 
    payload_free_1_resume[32]=0xe9;
    const auto payload_free_1_back=reinterpret_cast<intptr_t>(base+pf1::SiteRva)-reinterpret_cast<intptr_t>(payload_free_1_resume+37);
    if(payload_free_1_back<std::numeric_limits<int32_t>::min() || payload_free_1_back>std::numeric_limits<int32_t>::max())return false;
    const auto payload_free_1_back_rel=static_cast<int32_t>(payload_free_1_back);std::memcpy(payload_free_1_resume+33,&payload_free_1_back_rel,4);cursor+=48;
    auto& payload_free_1_replacement=adapter.replacements[23];payload_free_1_replacement.fill(0x90);payload_free_1_replacement[0]=0xe8;
    const auto payload_free_1_delta=reinterpret_cast<intptr_t>(payload_free_1_gate)-reinterpret_cast<intptr_t>(base+pf1::SiteRva+5);
    if(payload_free_1_delta<std::numeric_limits<int32_t>::min() || payload_free_1_delta>std::numeric_limits<int32_t>::max())return false;
    const auto payload_free_1_rel=static_cast<int32_t>(payload_free_1_delta);std::memcpy(payload_free_1_replacement.data()+1,&payload_free_1_rel,4);
    adapter.patches[23]={base+pf1::SiteRva,pf1::OriginalSite,payload_free_1_replacement.data(),sizeof(pf1::OriginalSite),
        payload_free_1_resume,pf1::Boundaries,sizeof(pf1::Boundaries),false};
    namespace pf2=rf::payload_free_2_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(pf2::Image)+48>=arena_size)return false;
    u8* payload_free_2_gate=adapter.arena+cursor;std::memcpy(payload_free_2_gate,pf2::Image,sizeof(pf2::Image));
    set64(payload_free_2_gate+pf2::WorkerOffset,reinterpret_cast<u64>(&rf::SourcePayloadReleaseWorker));
    adapter.unwind[24]=reinterpret_cast<PRUNTIME_FUNCTION>(payload_free_2_gate+pf2::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[24],1,reinterpret_cast<DWORD64>(payload_free_2_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(pf2::Image)+15)&~15u;
    u8* payload_free_2_resume=adapter.arena+cursor;std::memset(payload_free_2_resume,0x90,48);
    payload_free_2_resume[0]=0xeb;payload_free_2_resume[1]=30; 
    payload_free_2_resume[3]=0xeb;payload_free_2_resume[4]=27; 
    payload_free_2_resume[32]=0xe9;
    const auto payload_free_2_back=reinterpret_cast<intptr_t>(base+pf2::SiteRva)-reinterpret_cast<intptr_t>(payload_free_2_resume+37);
    if(payload_free_2_back<std::numeric_limits<int32_t>::min() || payload_free_2_back>std::numeric_limits<int32_t>::max())return false;
    const auto payload_free_2_back_rel=static_cast<int32_t>(payload_free_2_back);std::memcpy(payload_free_2_resume+33,&payload_free_2_back_rel,4);cursor+=48;
    auto& payload_free_2_replacement=adapter.replacements[24];payload_free_2_replacement.fill(0x90);payload_free_2_replacement[0]=0xe8;
    const auto payload_free_2_delta=reinterpret_cast<intptr_t>(payload_free_2_gate)-reinterpret_cast<intptr_t>(base+pf2::SiteRva+5);
    if(payload_free_2_delta<std::numeric_limits<int32_t>::min() || payload_free_2_delta>std::numeric_limits<int32_t>::max())return false;
    const auto payload_free_2_rel=static_cast<int32_t>(payload_free_2_delta);std::memcpy(payload_free_2_replacement.data()+1,&payload_free_2_rel,4);
    adapter.patches[24]={base+pf2::SiteRva,pf2::OriginalSite,payload_free_2_replacement.data(),sizeof(pf2::OriginalSite),
        payload_free_2_resume,pf2::Boundaries,sizeof(pf2::Boundaries),false};
    namespace pf3=rf::payload_free_3_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(pf3::Image)+48>=arena_size)return false;
    u8* payload_free_3_gate=adapter.arena+cursor;std::memcpy(payload_free_3_gate,pf3::Image,sizeof(pf3::Image));
    set64(payload_free_3_gate+pf3::WorkerOffset,reinterpret_cast<u64>(&rf::SourcePayloadReleaseWorker));
    adapter.unwind[25]=reinterpret_cast<PRUNTIME_FUNCTION>(payload_free_3_gate+pf3::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[25],1,reinterpret_cast<DWORD64>(payload_free_3_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(pf3::Image)+15)&~15u;
    u8* payload_free_3_resume=adapter.arena+cursor;std::memset(payload_free_3_resume,0x90,48);
    payload_free_3_resume[0]=0xeb;payload_free_3_resume[1]=30; 
    payload_free_3_resume[3]=0xeb;payload_free_3_resume[4]=27; 
    payload_free_3_resume[32]=0xe9;
    const auto payload_free_3_back=reinterpret_cast<intptr_t>(base+pf3::SiteRva)-reinterpret_cast<intptr_t>(payload_free_3_resume+37);
    if(payload_free_3_back<std::numeric_limits<int32_t>::min() || payload_free_3_back>std::numeric_limits<int32_t>::max())return false;
    const auto payload_free_3_back_rel=static_cast<int32_t>(payload_free_3_back);std::memcpy(payload_free_3_resume+33,&payload_free_3_back_rel,4);cursor+=48;
    auto& payload_free_3_replacement=adapter.replacements[25];payload_free_3_replacement.fill(0x90);payload_free_3_replacement[0]=0xe8;
    const auto payload_free_3_delta=reinterpret_cast<intptr_t>(payload_free_3_gate)-reinterpret_cast<intptr_t>(base+pf3::SiteRva+5);
    if(payload_free_3_delta<std::numeric_limits<int32_t>::min() || payload_free_3_delta>std::numeric_limits<int32_t>::max())return false;
    const auto payload_free_3_rel=static_cast<int32_t>(payload_free_3_delta);std::memcpy(payload_free_3_replacement.data()+1,&payload_free_3_rel,4);
    adapter.patches[25]={base+pf3::SiteRva,pf3::OriginalSite,payload_free_3_replacement.data(),sizeof(pf3::OriginalSite),
        payload_free_3_resume,pf3::Boundaries,sizeof(pf3::Boundaries),false};
    
    namespace qm0=rf::queue_move_0_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(qm0::Image)+16>=arena_size)return false;
    u8* queue_move_0_gate=adapter.arena+cursor;std::memcpy(queue_move_0_gate,qm0::Image,sizeof(qm0::Image));
    set64(queue_move_0_gate+qm0::WorkerOffset,reinterpret_cast<u64>(&rf::SourceQueueMoveWorker));
    set64(queue_move_0_gate+qm0::NativeOffset,reinterpret_cast<u64>(base+qm0::TargetRva));
    set64(queue_move_0_gate+qm0::ThunkPointerOffset,reinterpret_cast<u64>(queue_move_0_gate+qm0::ThunkOffset));
    adapter.unwind[26]=reinterpret_cast<PRUNTIME_FUNCTION>(queue_move_0_gate+qm0::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[26],qm0::FunctionCount,reinterpret_cast<DWORD64>(queue_move_0_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(qm0::Image)+15)&~15u;
    u8* queue_move_0_resume=adapter.arena+cursor;queue_move_0_resume[0]=0xe9;
    const auto queue_move_0_back=reinterpret_cast<intptr_t>(base+qm0::SiteRva)-reinterpret_cast<intptr_t>(queue_move_0_resume+5);
    if(queue_move_0_back<std::numeric_limits<int32_t>::min() || queue_move_0_back>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_0_back_rel=static_cast<int32_t>(queue_move_0_back);std::memcpy(queue_move_0_resume+1,&queue_move_0_back_rel,4);cursor+=16;
    auto& queue_move_0_replacement=adapter.replacements[26];queue_move_0_replacement.fill(0x90);queue_move_0_replacement[0]=0xe8;
    const auto queue_move_0_delta=reinterpret_cast<intptr_t>(queue_move_0_gate)-reinterpret_cast<intptr_t>(base+qm0::SiteRva+5);
    if(queue_move_0_delta<std::numeric_limits<int32_t>::min() || queue_move_0_delta>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_0_rel=static_cast<int32_t>(queue_move_0_delta);std::memcpy(queue_move_0_replacement.data()+1,&queue_move_0_rel,4);
    adapter.patches[26]={base+qm0::SiteRva,qm0::OriginalSite,queue_move_0_replacement.data(),sizeof(qm0::OriginalSite),
        queue_move_0_resume,qm0::Boundaries,sizeof(qm0::Boundaries),false};
    namespace qm1=rf::queue_move_1_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(qm1::Image)+16>=arena_size)return false;
    u8* queue_move_1_gate=adapter.arena+cursor;std::memcpy(queue_move_1_gate,qm1::Image,sizeof(qm1::Image));
    set64(queue_move_1_gate+qm1::WorkerOffset,reinterpret_cast<u64>(&rf::SourceQueueMoveWorker));
    set64(queue_move_1_gate+qm1::NativeOffset,reinterpret_cast<u64>(base+qm1::TargetRva));
    set64(queue_move_1_gate+qm1::ThunkPointerOffset,reinterpret_cast<u64>(queue_move_1_gate+qm1::ThunkOffset));
    adapter.unwind[27]=reinterpret_cast<PRUNTIME_FUNCTION>(queue_move_1_gate+qm1::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[27],qm1::FunctionCount,reinterpret_cast<DWORD64>(queue_move_1_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(qm1::Image)+15)&~15u;
    u8* queue_move_1_resume=adapter.arena+cursor;queue_move_1_resume[0]=0xe9;
    const auto queue_move_1_back=reinterpret_cast<intptr_t>(base+qm1::SiteRva)-reinterpret_cast<intptr_t>(queue_move_1_resume+5);
    if(queue_move_1_back<std::numeric_limits<int32_t>::min() || queue_move_1_back>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_1_back_rel=static_cast<int32_t>(queue_move_1_back);std::memcpy(queue_move_1_resume+1,&queue_move_1_back_rel,4);cursor+=16;
    auto& queue_move_1_replacement=adapter.replacements[27];queue_move_1_replacement.fill(0x90);queue_move_1_replacement[0]=0xe8;
    const auto queue_move_1_delta=reinterpret_cast<intptr_t>(queue_move_1_gate)-reinterpret_cast<intptr_t>(base+qm1::SiteRva+5);
    if(queue_move_1_delta<std::numeric_limits<int32_t>::min() || queue_move_1_delta>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_1_rel=static_cast<int32_t>(queue_move_1_delta);std::memcpy(queue_move_1_replacement.data()+1,&queue_move_1_rel,4);
    adapter.patches[27]={base+qm1::SiteRva,qm1::OriginalSite,queue_move_1_replacement.data(),sizeof(qm1::OriginalSite),
        queue_move_1_resume,qm1::Boundaries,sizeof(qm1::Boundaries),false};
    namespace qm2=rf::queue_move_2_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(qm2::Image)+16>=arena_size)return false;
    u8* queue_move_2_gate=adapter.arena+cursor;std::memcpy(queue_move_2_gate,qm2::Image,sizeof(qm2::Image));
    set64(queue_move_2_gate+qm2::WorkerOffset,reinterpret_cast<u64>(&rf::SourceQueueMoveWorker));
    set64(queue_move_2_gate+qm2::NativeOffset,reinterpret_cast<u64>(base+qm2::TargetRva));
    set64(queue_move_2_gate+qm2::ThunkPointerOffset,reinterpret_cast<u64>(queue_move_2_gate+qm2::ThunkOffset));
    adapter.unwind[28]=reinterpret_cast<PRUNTIME_FUNCTION>(queue_move_2_gate+qm2::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[28],qm2::FunctionCount,reinterpret_cast<DWORD64>(queue_move_2_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(qm2::Image)+15)&~15u;
    u8* queue_move_2_resume=adapter.arena+cursor;queue_move_2_resume[0]=0xe9;
    const auto queue_move_2_back=reinterpret_cast<intptr_t>(base+qm2::SiteRva)-reinterpret_cast<intptr_t>(queue_move_2_resume+5);
    if(queue_move_2_back<std::numeric_limits<int32_t>::min() || queue_move_2_back>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_2_back_rel=static_cast<int32_t>(queue_move_2_back);std::memcpy(queue_move_2_resume+1,&queue_move_2_back_rel,4);cursor+=16;
    auto& queue_move_2_replacement=adapter.replacements[28];queue_move_2_replacement.fill(0x90);queue_move_2_replacement[0]=0xe8;
    const auto queue_move_2_delta=reinterpret_cast<intptr_t>(queue_move_2_gate)-reinterpret_cast<intptr_t>(base+qm2::SiteRva+5);
    if(queue_move_2_delta<std::numeric_limits<int32_t>::min() || queue_move_2_delta>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_2_rel=static_cast<int32_t>(queue_move_2_delta);std::memcpy(queue_move_2_replacement.data()+1,&queue_move_2_rel,4);
    adapter.patches[28]={base+qm2::SiteRva,qm2::OriginalSite,queue_move_2_replacement.data(),sizeof(qm2::OriginalSite),
        queue_move_2_resume,qm2::Boundaries,sizeof(qm2::Boundaries),false};
    namespace qm3=rf::queue_move_3_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(qm3::Image)+16>=arena_size)return false;
    u8* queue_move_3_gate=adapter.arena+cursor;std::memcpy(queue_move_3_gate,qm3::Image,sizeof(qm3::Image));
    set64(queue_move_3_gate+qm3::WorkerOffset,reinterpret_cast<u64>(&rf::SourceQueueMoveWorker));
    set64(queue_move_3_gate+qm3::NativeOffset,reinterpret_cast<u64>(base+qm3::TargetRva));
    set64(queue_move_3_gate+qm3::ThunkPointerOffset,reinterpret_cast<u64>(queue_move_3_gate+qm3::ThunkOffset));
    adapter.unwind[29]=reinterpret_cast<PRUNTIME_FUNCTION>(queue_move_3_gate+qm3::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[29],qm3::FunctionCount,reinterpret_cast<DWORD64>(queue_move_3_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(qm3::Image)+15)&~15u;
    u8* queue_move_3_resume=adapter.arena+cursor;queue_move_3_resume[0]=0xe9;
    const auto queue_move_3_back=reinterpret_cast<intptr_t>(base+qm3::SiteRva)-reinterpret_cast<intptr_t>(queue_move_3_resume+5);
    if(queue_move_3_back<std::numeric_limits<int32_t>::min() || queue_move_3_back>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_3_back_rel=static_cast<int32_t>(queue_move_3_back);std::memcpy(queue_move_3_resume+1,&queue_move_3_back_rel,4);cursor+=16;
    auto& queue_move_3_replacement=adapter.replacements[29];queue_move_3_replacement.fill(0x90);queue_move_3_replacement[0]=0xe8;
    const auto queue_move_3_delta=reinterpret_cast<intptr_t>(queue_move_3_gate)-reinterpret_cast<intptr_t>(base+qm3::SiteRva+5);
    if(queue_move_3_delta<std::numeric_limits<int32_t>::min() || queue_move_3_delta>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_3_rel=static_cast<int32_t>(queue_move_3_delta);std::memcpy(queue_move_3_replacement.data()+1,&queue_move_3_rel,4);
    adapter.patches[29]={base+qm3::SiteRva,qm3::OriginalSite,queue_move_3_replacement.data(),sizeof(qm3::OriginalSite),
        queue_move_3_resume,qm3::Boundaries,sizeof(qm3::Boundaries),false};
    namespace qm4=rf::queue_move_4_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(qm4::Image)+16>=arena_size)return false;
    u8* queue_move_4_gate=adapter.arena+cursor;std::memcpy(queue_move_4_gate,qm4::Image,sizeof(qm4::Image));
    set64(queue_move_4_gate+qm4::WorkerOffset,reinterpret_cast<u64>(&rf::SourceQueueMoveWorker));
    set64(queue_move_4_gate+qm4::NativeOffset,reinterpret_cast<u64>(base+qm4::TargetRva));
    set64(queue_move_4_gate+qm4::ThunkPointerOffset,reinterpret_cast<u64>(queue_move_4_gate+qm4::ThunkOffset));
    adapter.unwind[30]=reinterpret_cast<PRUNTIME_FUNCTION>(queue_move_4_gate+qm4::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[30],qm4::FunctionCount,reinterpret_cast<DWORD64>(queue_move_4_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(qm4::Image)+15)&~15u;
    u8* queue_move_4_resume=adapter.arena+cursor;queue_move_4_resume[0]=0xe9;
    const auto queue_move_4_back=reinterpret_cast<intptr_t>(base+qm4::SiteRva)-reinterpret_cast<intptr_t>(queue_move_4_resume+5);
    if(queue_move_4_back<std::numeric_limits<int32_t>::min() || queue_move_4_back>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_4_back_rel=static_cast<int32_t>(queue_move_4_back);std::memcpy(queue_move_4_resume+1,&queue_move_4_back_rel,4);cursor+=16;
    auto& queue_move_4_replacement=adapter.replacements[30];queue_move_4_replacement.fill(0x90);queue_move_4_replacement[0]=0xe8;
    const auto queue_move_4_delta=reinterpret_cast<intptr_t>(queue_move_4_gate)-reinterpret_cast<intptr_t>(base+qm4::SiteRva+5);
    if(queue_move_4_delta<std::numeric_limits<int32_t>::min() || queue_move_4_delta>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_4_rel=static_cast<int32_t>(queue_move_4_delta);std::memcpy(queue_move_4_replacement.data()+1,&queue_move_4_rel,4);
    adapter.patches[30]={base+qm4::SiteRva,qm4::OriginalSite,queue_move_4_replacement.data(),sizeof(qm4::OriginalSite),
        queue_move_4_resume,qm4::Boundaries,sizeof(qm4::Boundaries),false};
    namespace qm5=rf::queue_move_5_gateway;
    cursor=(cursor+15)&~15u;
    if(cursor+sizeof(qm5::Image)+16>=arena_size)return false;
    u8* queue_move_5_gate=adapter.arena+cursor;std::memcpy(queue_move_5_gate,qm5::Image,sizeof(qm5::Image));
    set64(queue_move_5_gate+qm5::WorkerOffset,reinterpret_cast<u64>(&rf::SourceQueueMoveWorker));
    set64(queue_move_5_gate+qm5::NativeOffset,reinterpret_cast<u64>(base+qm5::TargetRva));
    set64(queue_move_5_gate+qm5::ThunkPointerOffset,reinterpret_cast<u64>(queue_move_5_gate+qm5::ThunkOffset));
    adapter.unwind[31]=reinterpret_cast<PRUNTIME_FUNCTION>(queue_move_5_gate+qm5::FunctionTableOffset);
    if(!RtlAddFunctionTable(adapter.unwind[31],qm5::FunctionCount,reinterpret_cast<DWORD64>(queue_move_5_gate)))return false;
    ++adapter.unwind_count;cursor=(cursor+sizeof(qm5::Image)+15)&~15u;
    u8* queue_move_5_resume=adapter.arena+cursor;queue_move_5_resume[0]=0xe9;
    const auto queue_move_5_back=reinterpret_cast<intptr_t>(base+qm5::SiteRva)-reinterpret_cast<intptr_t>(queue_move_5_resume+5);
    if(queue_move_5_back<std::numeric_limits<int32_t>::min() || queue_move_5_back>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_5_back_rel=static_cast<int32_t>(queue_move_5_back);std::memcpy(queue_move_5_resume+1,&queue_move_5_back_rel,4);cursor+=16;
    auto& queue_move_5_replacement=adapter.replacements[31];queue_move_5_replacement.fill(0x90);queue_move_5_replacement[0]=0xe8;
    const auto queue_move_5_delta=reinterpret_cast<intptr_t>(queue_move_5_gate)-reinterpret_cast<intptr_t>(base+qm5::SiteRva+5);
    if(queue_move_5_delta<std::numeric_limits<int32_t>::min() || queue_move_5_delta>std::numeric_limits<int32_t>::max())return false;
    const auto queue_move_5_rel=static_cast<int32_t>(queue_move_5_delta);std::memcpy(queue_move_5_replacement.data()+1,&queue_move_5_rel,4);
    adapter.patches[31]={base+qm5::SiteRva,qm5::OriginalSite,queue_move_5_replacement.data(),sizeof(qm5::OriginalSite),
        queue_move_5_resume,qm5::Boundaries,sizeof(qm5::Boundaries),false};
    
    (void)rf::wire::PrepareRawValueCrypto();
    u64 values[]={reinterpret_cast<u64>(adapter.patches[0].trampoline),reinterpret_cast<u64>(&guarded_read),
        reinterpret_cast<u64>(&enter),reinterpret_cast<u64>(&leave),reinterpret_cast<u64>(&GetTickCount64),reinterpret_cast<u64>(base),
        reinterpret_cast<u64>(rf_events),133,reinterpret_cast<u64>(rf_map_events),623,
        reinterpret_cast<u64>(rf_denied_bullets),13,reinterpret_cast<u64>(rf_invalid_roles),reinterpret_cast<u64>(rf_safe_name),
        reinterpret_cast<u64>(game_npc_permissions),22,reinterpret_cast<u64>(game_protected_npcs),31};
    if(fixed_experimental_initialize(adapter.runtime,values)!=sizeof(FixedExperimental))return false;
    
    
    adapter.runtime->env.native_context=nullptr;adapter.runtime->env.position_constructor=nullptr;
    adapter.runtime->env.animation_constructor=nullptr;adapter.runtime->env.npc_parser=nullptr;
    adapter.runtime->native.equipment.lookup=nullptr;
    configure_native_member_identity(base);
    configure_animation_facts();
    published_runtime.store(adapter.runtime,std::memory_order_release);
    DWORD previous{};
    if(!VirtualProtect(adapter.arena,arena_size,PAGE_EXECUTE_READ,&previous) ||
       !FlushInstructionCache(GetCurrentProcess(),adapter.arena,arena_size))return false;
    adapter.patch_count=prepared_patch_count;adapter.prepared=true;adapter.state=BS_GAME_PREPARED;return true;
}
int recover_before_control() {
    if(!pending_recovery())return 1;
#ifdef BS_GAME_CONTROL_TESTING
    const auto result=test_backend?test_backend->recover(test_backend->context):rf::RecoverLocalPatchTransaction();
#else
    const auto result=rf::RecoverLocalPatchTransaction();
#endif
    if(pending_recovery())return -1;
    if(result==rf::PatchResult::Ok)return 1;
    recovery_error.store(result==rf::PatchResult::ThreadFailure?ERROR_BUSY:ERROR_INVALID_STATE,std::memory_order_release);
    return 0;
}
int apply(bool installed) {
    if(adapter.operation_id==std::numeric_limits<u64>::max()){
        adapter.restart_required=true;adapter.state=BS_GAME_ERROR;adapter.system_error=ERROR_INVALID_STATE;return 0;
    }
    const u64 id=++adapter.operation_id;
#ifdef BS_GAME_CONTROL_TESTING
    const auto outcome=test_backend?test_backend->apply(test_backend->context,installed,id):
        rf::ApplyLocalPatchesOutcome(adapter.patches.data(),adapter.patch_count,installed,id);
#else
    const auto outcome=rf::ApplyLocalPatchesOutcome(adapter.patches.data(),adapter.patch_count,installed,id);
#endif
    const bool valid=outcome.result==rf::PatchResult::Ok || outcome.result==rf::PatchResult::Conflict ||
        outcome.result==rf::PatchResult::Invalid || outcome.result==rf::PatchResult::ThreadFailure ||
        outcome.result==rf::PatchResult::WriteFailure || outcome.result==rf::PatchResult::RollbackFailure;
    if(outcome.operation_id!=id || !valid){
        adapter.ownership_known=false;adapter.restart_required=true;adapter.system_error=ERROR_INVALID_STATE;
        const bool pending=pending_recovery();adapter.state=pending?BS_GAME_RECOVERY:BS_GAME_ERROR;return pending?-1:0;
    }
    if(outcome.committed)adapter.installed=installed;
    if(outcome.recovery_pending){adapter.state=BS_GAME_RECOVERY;return -1;}
    if(outcome.result!=rf::PatchResult::Ok || !outcome.committed){
        adapter.state=outcome.result==rf::PatchResult::Conflict?BS_GAME_CONFLICT:BS_GAME_ERROR;return 0;
    }
    adapter.state=installed?BS_GAME_INSTALLED:BS_GAME_STOPPED;return 1;
}
}
void BsGamePollSupplement(void) {
    if(in_callback || pending_recovery())return;
    rf::NativeLocalUserMethods block_methods{};u64 block_routing=0;
    {
    ControlGuard lock;if(!lock.held || pending_recovery())return;
    if(!adapter.installed || !adapter.runtime || !adapter.ownership_known || adapter.restart_required) {
        rf::ResetRawSupplement();return;
    }
#ifdef BS_GAME_CONTROL_TESTING
    if(test_backend){rf::ResetRawSupplement();return;}
#endif
    
    
    FILETIME time{};GetSystemTimePreciseAsFileTime(&time);
    const u64 ticks=(static_cast<u64>(time.dwHighDateTime)<<32)|time.dwLowDateTime;
    constexpr u64 UnixEpochTicks=116444736000000000ULL;
    if(ticks>=UnixEpochTicks && lock_member_observations()) {
        const u64 seconds=(ticks-UnixEpochTicks)/10000000;
        raw_member_observations.ExpireGlitching(seconds);
        member_observations.ExpireGlitching(seconds);
        ReleaseSRWLockExclusive(&member_observation_gate);
    }
    rf::PollRawSupplement(&guarded_read,nullptr,reinterpret_cast<u64>(adapter.base));
    block_methods=native_local_user_methods;block_routing=routing_generation.load(std::memory_order_acquire);
    }
    
    refresh_member_blocks(block_methods,block_routing,GetTickCount64());
}

namespace {
bool read_kick_lobby_guarded(const rf::NativeLocalUserMethods& methods,u64 lobby,rf::KickLobbyValues& values) noexcept {
    __try {return rf::ReadKickLobby(methods,lobby,values);}
    __except(EXCEPTION_EXECUTE_HANDLER){values={};return false;}
}
rf::HostKickResult host_kick_guarded(const rf::NativeLocalUserMethods& methods,u64 identity,bool& faulted) noexcept {
    __try {return rf::SendOriginalHostKick(methods,identity);}
    __except(EXCEPTION_EXECUTE_HANDLER){faulted=true;return rf::HostKickResult::Unavailable;}
}
bool kick_session_manager(u8* base,u64& manager) noexcept {
    // The reference at RVA 0x78e58e resolves SprjSessionManager.
    const u8 root_probe[]={0x4c,0x8b,0x3d,0xcb,0x7c,0,4,0x4c,0x8b,0xe9};
    u64 session=0;manager=0;
    return base && equal_memory(base+0x78e58e,root_probe,sizeof(root_probe)) &&
        read_native_root(reinterpret_cast<u64>(base)+rf::KickManagerCellRva,manager) &&
        manager>=0x10000 && manager<=0x00007fffffffffe7ULL &&
        guarded_read(nullptr,manager+0x18,&session,8) && session;
}
rf::HostKickResult leave_kick_guarded(u8* base,bool& faulted) noexcept {
    // The call at RVA 0x9516f4 resolves the session leave routine.
    const u8 expected[]={0x48,0x89,0x5c,0x24,0x10,0x57,0x48,0x83,0xec,0x20,0x8b,0x81,0x6c,0x01,0,0};
    u64 manager=0;
    __try {
        if(!base || !equal_memory(base+rf::KickLeaveRva,expected,sizeof(expected)) ||
           !kick_session_manager(base,manager))return rf::HostKickResult::Unavailable;
        const bool accepted=reinterpret_cast<bool(*)(void*)>(base+rf::KickLeaveRva)(reinterpret_cast<void*>(manager));
        return accepted?rf::HostKickResult::CalledTrue:rf::HostKickResult::CalledFalse;
    } __except(EXCEPTION_EXECUTE_HANDLER){faulted=true;return rf::HostKickResult::Unavailable;}
}
}
int BsGameKickFlagged(BsGameKickReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    BsGameKickReport report{};report.size=sizeof(report);report.version=1;
    *out=report;
    if(in_callback || pending_recovery())return 0;
    rf::FlaggedKickTargets targets{};rf::NativeLocalUserMethods methods{};
    u64 routing=0,lobby=0,publication=0;u8* base=nullptr;
    {
        ControlGuard lock;if(!lock.held || pending_recovery() || !adapter.installed || !adapter.runtime ||
            !adapter.ownership_known || adapter.restart_required)return 0;
        routing=routing_generation.load(std::memory_order_acquire);
        if(!rf::RoutingGenerationActive(routing) || !lock_member_observations(false))return 0;
        lobby=lobby_observation_context.lobby;publication=lobby_publication_revision;
        targets=rf::CollectFlaggedKickTargets(raw_member_observations,member_observations);
        ReleaseSRWLockExclusive(&member_observation_gate);
        methods=native_local_user_methods;base=adapter.base;
    }
    report.selected=targets.count;
    if(!targets.count){*out=report;return 1;}
    u64 manager=0;
    if(!kick_session_manager(base,manager)){report.unavailable=targets.count;*out=report;return 1;}
    rf::KickLobbyValues values{};
    if(!read_kick_lobby_guarded(methods,lobby,values)){report.unavailable=targets.count;*out=report;return 1;}
    for(u32 i=0;i<targets.count;++i) {
        const auto& target=targets.values[i];
        if(target.identity==values.local || !values.Contains(target.identity)){++report.stale;continue;}
        bool current=false;
        {
            ControlGuard lock;
            if(lock.held && adapter.installed && routing_generation.load(std::memory_order_acquire)==routing &&
               !pending_recovery() && lock_member_observations(false)) {
                current=lobby_observation_context.lobby==lobby && lobby_publication_revision==publication &&
                    rf::KickTargetCurrent(raw_member_observations,member_observations,target);
                ReleaseSRWLockExclusive(&member_observation_gate);
            }
        }
        if(!current){++report.stale;continue;}
        
        bool faulted=false;
        const bool host=values.local==values.host;
        const auto result=host?host_kick_guarded(methods,target.identity,faulted):leave_kick_guarded(base,faulted);
        ++report.attempted;
        if(!host)report.local_disconnect=1;
        if(faulted)++report.faulted;
        if(result==rf::HostKickResult::Unavailable){++report.unavailable;}
        else {
            const bool accepted=result==rf::HostKickResult::CalledTrue;
            if(accepted)++report.native_true;else ++report.native_false;
            ControlGuard lock;
            if(lock.held && routing_generation.load(std::memory_order_acquire)==routing && lock_member_observations(false)) {
                if(lobby_observation_context.lobby==lobby && lobby_publication_revision==publication)
                    rf::MarkFlaggedKickResult(raw_member_observations,member_observations,target,accepted);
                ReleaseSRWLockExclusive(&member_observation_gate);
            }
        }
        // As a guest, leave the session once per keypress.
        if(!host)break;
    }
    *out=report;return 1;
}

static_assert(sizeof(BsUiPlayerValue)==344 && sizeof(BsUiSnapshot)==5536,"UI value ABI 1");
int BsGameConfigurePolicy(u32 flags) {
    if(flags>7 || in_callback || pending_recovery())return 0;
    ControlGuard control_lock;
    if(!control_lock.held || pending_recovery() || (adapter.prepared && !adapter.installed) ||
       (adapter.installed && adapter.state!=BS_GAME_INSTALLED))return 0;
    
    requested_policy.store(flags,std::memory_order_release);
    if(adapter.installed)configure_animation_facts();
    return 1;
}
int BsGameReadSession(BsGameSessionReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1 || in_callback)return 0;
    if(pending_recovery())return -1;
    ControlGuard control_lock;
    if(!control_lock.held || pending_recovery() || !lock_member_observations(false))return 0;
    const BsGameSessionReport value{sizeof(value),1,adapter.installed && lobby_observation_context.lobby &&
        rf::RoutingGenerationActive(routing_generation.load(std::memory_order_acquire))?1u:0u,0,lobby_entered};
    ReleaseSRWLockExclusive(&member_observation_gate);*out=value;return 1;
}
static int read_ui_snapshot(BsUiSnapshot* out,u64* auth_owners,u32* auth_log_reasons,
                            BsCheatReasonValue* reasons=nullptr,u32* reason_count=nullptr) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    if(pending_recovery())return -1;
    if(in_callback)return 0;
    ControlGuard control_lock;if(!control_lock.held || pending_recovery() || !lock_member_observations(false))return 0;
    BsUiSnapshot value{};value.size=sizeof(value);value.version=1;
    const auto report=raw_member_observations.Read();value.epoch=report.epoch;value.revision=report.revision;
    value.enabled=adapter.installed && rf::RoutingGenerationActive(routing_generation.load(std::memory_order_acquire))?1u:0u;
    
    if(value.enabled)raw_member_observations.VisitJoined([&](u32 slot,const rf::MemberObservations::Row& row) noexcept {
        if(value.count>=16)return;
        const auto index=value.count++;
        auto& p=value.players[index];p.identity=row.identity;p.generation=row.generation;p.slot=slot;
        
        const auto* other=member_observations.FindValue(row.identity);
        const bool paired=other && other->joined && other->active && !other->closed && other->display_generation==row.generation;
        const auto now=GetTickCount64();
        const auto rf_reasons=row.cheat_reasons|(paired?other->cheat_reasons:0);
        p.flags=static_cast<u32>((rf_reasons>>BS_CHEAT_SPELL_WEAPON)&7u)<<27;
        const auto& latest=(paired && other->light_until_ms>row.light_until_ms)?*other:row;
        if(latest.light_until_ms>now){
            p.flags|=0x80000000u;
            p.known|=latest.light_detail<<8; 
        }
        if(!row.policy.active)return;
        if(auth_owners && (row.policy.profile.flags&4u)) {
            auth_owners[index]=row.auth_owner;
            auth_log_reasons[index]=row.auth_log_reason;
        }
        if(row.active && row.deliveries)p.known|=8; 
        const auto& profile=row.policy.profile;p.flags|=profile.flags;
        if((profile.flags&0x40u) && !(row.cheat_reasons &
           ((u64{1}<<BS_CHEAT_ILLEGAL_ROLE)|(u64{1}<<BS_CHEAT_ROLE_CHANGE)))) {
            
            switch(row.policy.character_type) {
            case 0: case 8: p.known|=BS_UI_ROLE_HOST<<BS_UI_ROLE_SHIFT;break;
            case 1: p.known|=BS_UI_ROLE_WHITE<<BS_UI_ROLE_SHIFT;break;
            case 2: p.known|=BS_UI_ROLE_DARK<<BS_UI_ROLE_SHIFT;break;
            default: break;
            }
        }
        if(profile.flags&0x10) {
            p.known|=1;p.level=profile.soul_level;p.weapon=profile.max_upgrade;
            for(u32 i=0;i<17;++i)p.character_name[i]=profile.name[i];
        }
        
        if(row.policy.protocol.samples) {p.known|=2;p.ping_ms=row.policy.protocol.average_ms;}
    });
    if(reasons && reason_count) {
        *reason_count=0;
        const auto append=[&](const rf::MemberObservations::Row& row,u32 source) noexcept {
            if(*reason_count>=32 || !row.active || !row.policy.active)return;
            reasons[(*reason_count)++]={row.identity,row.generation,row.cheat_reasons,source,row.policy.profile.flags};
        };
        if(value.enabled) {
            raw_member_observations.VisitJoined([&](u32,const rf::MemberObservations::Row& row) noexcept {append(row,BS_CHEAT_SOURCE_RAW);});
            member_observations.VisitJoined([&](u32,const rf::MemberObservations::Row& row) noexcept {append(row,BS_CHEAT_SOURCE_CONSUME);});
        }
    }
    ReleaseSRWLockExclusive(&member_observation_gate);*out=value;return 1;
}

int BsGameReadUiSnapshot(BsUiSnapshot* out) {return read_ui_snapshot(out,nullptr,nullptr);}
int BsGameReadPlayerLogSnapshot(BsPlayerLogSnapshot* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    BsPlayerLogSnapshot value{};value.size=sizeof(value);value.version=1;
    value.ui.size=sizeof(value.ui);value.ui.version=1;
    const auto result=read_ui_snapshot(&value.ui,value.auth_owners,value.auth_log_reasons);
    if(result==1)*out=value;
    return result;
}
int BsGameReadCheatReasons(BsCheatReasonSnapshot* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    BsCheatReasonSnapshot value{};value.size=sizeof(value);value.version=1;
    value.players.size=sizeof(value.players);value.players.version=1;
    value.players.ui.size=sizeof(value.players.ui);value.players.ui.version=1;
    const auto result=read_ui_snapshot(&value.players.ui,value.players.auth_owners,value.players.auth_log_reasons,
                                     value.reasons,&value.reason_count);
    if(result==1)*out=value;
    return result;
}
int BsGameReadNotifications(BsGameNotification* out,u32 capacity,BsGameNotificationReport* report) {
    if(!report || report->size!=sizeof(*report) || report->version!=1 || capacity>32 || (capacity && !out))return 0;
    if(pending_recovery())return -1;
    if(in_callback || !lock_member_observations())return 0;
    u32 delivered=0;
    while(notification_count && delivered<capacity) {
        const auto item=notification_queue[notification_head];
        notification_head=(notification_head+1)%static_cast<u32>(notification_queue.size());--notification_count;
        
        const auto* state=item.ticket.owner==&raw_member_observations?
            raw_member_observations.PolicyState(item.ticket):
            item.ticket.owner==&member_observations?member_observations.PolicyState(item.ticket):nullptr;
        if(!state || state->generation!=item.value.member_generation){++notification_stale;continue;}
        out[delivered++]=item.value;++notification_delivered;
    }
    *report={sizeof(*report),1,notification_count,delivered,notification_published,notification_delivered,notification_stale,notification_full};
    ReleaseSRWLockExclusive(&member_observation_gate);return 1;
}
int BsGameReadProtocolReplies(BsGameProtocolReplyReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    const BsGameProtocolReplyReport value={sizeof(*out),1,
        native_protocol_send.load(std::memory_order_acquire)?1u:0u,
        rf::RoutingGenerationActive(routing_generation.load(std::memory_order_acquire))?1u:0u,
        protocol_reply_execution.requested.load(),protocol_reply_execution.native_true.load(),
        protocol_reply_execution.native_false.load(),protocol_reply_execution.unavailable.load(),
        protocol_reply_execution.stale.load(),protocol_reply_execution.faulted.load()};
    *out=value;return 1;
}
int BsGameReadAuth(BsGameAuthReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    const auto value=rf::ReadSteamAuthSourceStatus();
    *out={sizeof(*out),1,value.state,value.error,value.callbacks,auth_applied.load(std::memory_order_relaxed),auth_ignored.load(std::memory_order_relaxed)};return 1;
}
int BsGameReadLobby(BsGameLobbyReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    const auto value=rf::ReadSteamLobbySourceStatus();
    *out={sizeof(*out),1,value.state,value.error,value.callbacks,lobby_seeded.load(std::memory_order_relaxed),lobby_ignored.load(std::memory_order_relaxed)};return 1;
}
int BsGameReadLobbyChanges(BsGameLobbyChangesReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    const auto value=rf::ReadSteamLobbyChangeSourceStatus();
    *out={sizeof(*out),1,value.state,value.error,value.callbacks,lobby_change_joined.load(std::memory_order_relaxed),
        lobby_change_removed.load(std::memory_order_relaxed),lobby_change_ignored.load(std::memory_order_relaxed)};return 1;
}
int BsGameReadGlobalBlockList(BsGameGlobalBlockListReport* out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    const auto value=rf::ReadGlobalBlockSourceStatus();
    *out={sizeof(*out),1,value.state,value.error,value.entries,value.bytes,value.revision};return 1;
}
int BsGameReadEquipment(BsGameEquipmentReport *out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    if(pending_recovery())return -1;if(in_callback)return 0;
    ControlGuard lock;if(!lock.held || pending_recovery())return 0;
    BsGameEquipmentReport report{};report.size=sizeof(report);report.version=1;report.installed=adapter.installed?1u:0u;
    report.checks=equipment_execution.checks.load(std::memory_order_relaxed);
    report.ring_slot_updates=equipment_execution.ring_slot_updates.load(std::memory_order_relaxed);
    report.glitch_marks=equipment_execution.glitch_marks.load(std::memory_order_relaxed);
    report.timestamp_updates=equipment_execution.timestamp_updates.load(std::memory_order_relaxed);
    report.anomaly_marks=equipment_execution.anomaly_marks.load(std::memory_order_relaxed);
    report.team_rewrites=equipment_execution.team_rewrites.load(std::memory_order_relaxed);
    *out=report;return 1;
}
int BsGameReadRawCrypto(BsGameRawCryptoReport *out) {
    if(!out || out->size!=sizeof(BsGameRawCryptoReport) || out->version!=1)return 0;
    if(pending_recovery())return -1;
    if(in_callback)return 0;
    ControlGuard lock;if(!lock.held || pending_recovery())return 0;
    BsGameRawCryptoReport report{};report.size=sizeof(report);report.version=1;
    report.configured=rf::wire::RawValueCryptoReady()?1u:0u;report.installed=adapter.installed?1u:0u;
    report.attempts=raw_value_execution.attempts.load(std::memory_order_relaxed);
    report.source_unavailable=raw_value_execution.source_unavailable.load(std::memory_order_relaxed);
    report.decode_unavailable=raw_value_execution.decode_unavailable.load(std::memory_order_relaxed);
    report.decoded=raw_value_execution.decoded.load(std::memory_order_relaxed);
    report.uncovered=raw_value_execution.uncovered.load(std::memory_order_relaxed);
    report.dropped=raw_value_execution.dropped.load(std::memory_order_relaxed);
    report.reencoded=raw_value_execution.reencoded.load(std::memory_order_relaxed);
    report.stale=raw_value_execution.stale.load(std::memory_order_relaxed);
    *out=report;return 1;
}
int BsGameReadMemberObservations(BsGameMemberObservationReport *out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    if(pending_recovery())return -1;
    if(in_callback || !lock_member_observations(false))return 0;
    const auto r=member_observations.Read();
    ReleaseSRWLockExclusive(&member_observation_gate);
    BsGameMemberObservationReport value{};value.size=sizeof(value);value.version=1;
    value.policy_bound=native_member_identity_methods.acquire && adapter.installed &&
        rf::RoutingGenerationActive(routing_generation.load(std::memory_order_acquire))?1u:0u;
    value.active=r.active;value.pending=r.pending;value.epoch=r.epoch;
    value.additions=r.additions;value.removals=r.removals;value.clears=r.clears;
    value.matched=r.matched;value.unavailable=r.unavailable;value.stale=r.stale;value.full=r.full;
    value.missed=member_observation_missed.load(std::memory_order_relaxed);*out=value;return 1;
}
int BsGameReadCrypto(BsGameCryptoReport *out) {
    if(!out || out->size!=sizeof(BsGameCryptoReport) || out->version!=1)return 0;
    if(pending_recovery())return -1;
    if(in_callback)return 0;
    ControlGuard lock;if(!lock.held || pending_recovery())return 0;
    BsGameCryptoReport report{};report.size=sizeof(report);report.version=1;
    report.installed=adapter.installed?1u:0u;
    report.enabled=rf::RoutingGenerationActive(routing_generation.load(std::memory_order_acquire))?1u:0u;
    report.entries=crypto_execution.entries.load(std::memory_order_relaxed);
    report.original_calls=crypto_execution.original_calls.load(std::memory_order_relaxed);
    report.native_failures=crypto_execution.native_failures.load(std::memory_order_relaxed);
    report.checked=crypto_execution.checked.load(std::memory_order_relaxed);
    report.dropped=crypto_execution.dropped.load(std::memory_order_relaxed);
    report.modified=crypto_execution.modified.load(std::memory_order_relaxed);
    report.uncovered=crypto_execution.uncovered.load(std::memory_order_relaxed);
    report.stale=crypto_execution.stale.load(std::memory_order_relaxed);
    *out=report;return 1;
}
int BsGameReadSelectedRawMembers(BsGameMemberObservationReport *out) {
    if(!out || out->size!=sizeof(*out) || out->version!=1)return 0;
    if(pending_recovery())return -1;
    if(in_callback || !lock_member_observations(false))return 0;
    const auto r=raw_member_observations.Read();
    ReleaseSRWLockExclusive(&member_observation_gate);
    BsGameMemberObservationReport value{};value.size=sizeof(value);value.version=1;
    value.policy_bound=selected_raw_member_source && native_member_identity_methods.acquire && adapter.installed &&
        rf::RoutingGenerationActive(routing_generation.load(std::memory_order_acquire))?1u:0u;
    value.active=r.active;value.pending=r.pending;value.epoch=r.epoch;
    value.additions=r.additions;value.removals=r.removals;value.clears=r.clears;
    value.matched=r.matched;value.unavailable=r.unavailable;value.stale=r.stale;value.full=r.full;
    value.missed=member_observation_missed.load(std::memory_order_relaxed);*out=value;return 1;
}
int BsGameReadExecution(BsGameExecutionReport *out) {
    if(!out || out->size!=sizeof(BsGameExecutionReport) || out->version!=1)return 0;
    
    if(pending_recovery())return -1;
    if(in_callback)return 0;
    ControlGuard lock;if(!lock.held || pending_recovery())return 0;
    BsGameExecutionReport report{};report.size=sizeof(report);report.version=1;
    report.state=adapter.state;report.hook_count=adapter.installed?adapter.patch_count:0u;
    report.enabled=rf::RoutingGenerationActive(routing_generation.load(std::memory_order_acquire))?1u:0u;
    report.supplement_active=report.enabled && rf::RawSupplementActive()?1u:0u;
    
    if(adapter.runtime && adapter.ownership_known && !adapter.restart_required) {
        auto* gate=reinterpret_cast<PSRWLOCK>(&adapter.runtime->gate);
        if(!TryAcquireSRWLockExclusive(gate))return 0;
        report.core_seen=adapter.runtime->seen;report.core_dropped=adapter.runtime->dropped;
        report.core_modified=adapter.runtime->modified;report.ingress_dropped=adapter.runtime->ingress_dropped;
        ReleaseSRWLockExclusive(gate);
    }
    report.raw_entries=execution.raw_entries.load(std::memory_order_relaxed);
    report.raw_deliveries=execution.raw_deliveries.load(std::memory_order_relaxed);
    report.raw_boundary_drops=execution.raw_boundary_drops.load(std::memory_order_relaxed);
    report.owned_policy_calls=execution.owned_policy_calls.load(std::memory_order_relaxed);
    report.consume_entries=execution.consume_entries.load(std::memory_order_relaxed);
    report.ingress_entries=execution.ingress_entries.load(std::memory_order_relaxed);
    report.drain_entries=execution.drain_entries.load(std::memory_order_relaxed);
    report.drain_reads=execution.drain_reads.load(std::memory_order_relaxed);
    report.yield_entries=execution.yield_entries.load(std::memory_order_relaxed);
    report.yield_budget_exits=execution.yield_budget_exits.load(std::memory_order_relaxed);
    report.copy_active=execution.copy_active.load(std::memory_order_relaxed);
    report.copy_skipped=execution.copy_skipped.load(std::memory_order_relaxed);
    *out=report;return 1;
}
int BsGameProbe(BsGameReport *out){
    if(!out || out->size!=sizeof(BsGameReport))return 0;
    BsGameReport report{};report.size=sizeof(report);report.version=1;
    
    
    if(pending_recovery()){report.state=BS_GAME_RECOVERY;*out=report;return -1;}
    if(const u32 error=recovery_error.load(std::memory_order_acquire)){
        report.state=BS_GAME_ERROR;report.system_error=error;*out=report;return 0;
    }
    if(in_callback){report.state=BS_GAME_ERROR;report.system_error=ERROR_BUSY;*out=report;return 0;}
    ControlGuard lock;
    if(!lock.held){report.state=BS_GAME_ERROR;report.system_error=ERROR_BUSY;*out=report;return 0;}
    if(pending_recovery()){report.state=BS_GAME_RECOVERY;*out=report;return -1;}
    u8 *base=current_game();const bool compatible=check_image(base,adapter.installed);
    report.state=compatible?adapter.state:BS_GAME_CONFLICT;
    report.game_base=reinterpret_cast<u64>(base);report.failed_rva=adapter.failed_rva;report.system_error=adapter.system_error;
    report.hook_count=adapter.installed?adapter.patch_count:0u;report.live_validated=0;
    if(adapter.runtime && compatible && adapter.ownership_known && !adapter.restart_required){
        if(!TryAcquireSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&adapter.runtime->gate))){
            report.state=BS_GAME_ERROR;report.system_error=ERROR_BUSY;*out=report;return 0;
        }
        report.enabled=adapter.runtime->basic.enabled;report.seen=adapter.runtime->seen;
        report.dropped=adapter.runtime->dropped;report.modified=adapter.runtime->modified;report.unavailable=adapter.runtime->unavailable;
        report.ingress_seen=adapter.runtime->ingress_seen;report.ingress_dropped=adapter.runtime->ingress_dropped;
        ReleaseSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&adapter.runtime->gate));
    }
    *out=report;return compatible?1:0;
}

int BsGameInstall(void){
    if(in_callback)return 0;
    u64 source_epoch=0;
    const auto request_generation=disable_runtime(&source_epoch);
    recovery_error.store(0,std::memory_order_release);
    const int recovered=recover_before_control();if(recovered!=1)return recovered;
    ControlGuard lock;if(!lock.held)return 0;
    if(pending_recovery()){adapter.state=BS_GAME_RECOVERY;return -1;}
    adapter.failed_rva=0;adapter.system_error=0;
    if(!adapter.ownership_known || adapter.restart_required){adapter.state=BS_GAME_ERROR;adapter.system_error=ERROR_INVALID_STATE;return 0;}
    u8 *base=current_game();
    if(adapter.installed){
        if(!check_image(base,true)){adapter.state=BS_GAME_CONFLICT;return 0;}
        adapter.state=BS_GAME_INSTALLED;
        return enable_runtime(request_generation,source_epoch);
    }
    if(!check_image(base,false)){adapter.state=BS_GAME_CONFLICT;return 0;}
    SetLastError(ERROR_SUCCESS);
    if(!prepare(base)){
        if(!adapter.system_error)adapter.system_error=GetLastError();
        if(!adapter.system_error)adapter.system_error=ERROR_INVALID_STATE;
#ifndef BS_GAME_CONTROL_TESTING
        adapter.restart_required=adapter.arena || adapter.runtime || adapter.extensions || adapter.unwind_count;
#else
        if(!test_backend)adapter.restart_required=adapter.arena || adapter.runtime || adapter.extensions || adapter.unwind_count;
#endif
        adapter.state=BS_GAME_ERROR;return 0;
    }
    const int result=apply(true);if(result!=1)return result;
    return enable_runtime(request_generation,source_epoch);
}

int BsGameStop(void){
    if(in_callback)return 0;
    disable_runtime();
    recovery_error.store(0,std::memory_order_release);
    const int recovered=recover_before_control();if(recovered!=1)return recovered;
    ControlGuard lock;if(!lock.held)return 0;
    if(pending_recovery()){adapter.state=BS_GAME_RECOVERY;return -1;}
    rf::ResetRawSupplement();
    if(!rf::StopPublishedRawChain(0)){adapter.system_error=ERROR_BUSY;return 0;}
    adapter.failed_rva=0;adapter.system_error=0;
    if(!adapter.ownership_known){adapter.state=BS_GAME_ERROR;adapter.system_error=ERROR_INVALID_STATE;return 0;}
    if(!adapter.installed){adapter.state=BS_GAME_STOPPED;return 1;}
    return apply(false);
}
BsContext *BsGameExtensions(void){
    if(in_callback || pending_recovery())return nullptr;
    ControlGuard lock;if(!lock.held || pending_recovery() || !adapter.ownership_known || adapter.restart_required)return nullptr;
    return adapter.extensions;
}
namespace rf {
u32 GameReceiveEventReadPreflight() noexcept {
    if(pending_recovery())return BS_RECEIVE_READ_RECOVERY;
    if(in_callback)return BS_RECEIVE_READ_CALLBACK;
    return BS_RECEIVE_READ_OK;
}
}
#ifdef BS_GAME_TESTING
int BsGameTestUseImage(void *base){if(adapter.prepared)return 0;test_image=static_cast<u8 *>(base);return 1;}
u32 BsGameTestConsume(void *a,void *b,u32 msg,u8 *packet,u32 length){return consume_entry(a,b,msg,packet,length);}
bool BsGameTestReadNativeRoot(u64 address,u64& target) {return read_native_root(address,target);}
bool BsGameTestCheckImageSlot(u64 slot,u64 target) {return game_virtual_check(slot,slot,target);}
bool BsGameTestObserveStagingBudget() {
    const auto baseline=staging_requested_bytes.load(std::memory_order_relaxed);
    const auto over_before=staging_over_budget.load(std::memory_order_relaxed);
    u32 charges[5]{};
    for(auto& charge:charges)observe_staging(rf::handoff::MaxPayload,0,0,charge);
    const bool counted=staging_requested_bytes.load(std::memory_order_relaxed)==baseline+5ull*rf::handoff::MaxPayload &&
        staging_peak_bytes.load(std::memory_order_relaxed)>=baseline+5ull*rf::handoff::MaxPayload &&
        staging_over_budget.load(std::memory_order_relaxed)==over_before+1;
    for(auto& charge:charges)finish_staging(charge);
    return counted && staging_requested_bytes.load(std::memory_order_relaxed)==baseline;
}
rf::items::RequestMatch BsGameTestObservePickup(const u8* packet,u32 received,u32 capacity) {
    return observe_pickup_response(packet,received,capacity);
}
bool BsGameTestCopyThrow(const u8* packet,u16& victim,u16& attacker,bool& scope_restored) {
    rf::critical::ThrowParticipants roles{};
    const bool copied=copy_throw_fields(packet,roles);
    scope_restored=active_throw_read==nullptr;
    if(copied){
        victim=roles.victim;
        attacker=roles.attacker;
    }
    return copied;
}
void BsGameTestOriginal(NativeConsumeOriginal fn){adapter.runtime->basic.original=fn;}
#endif
#ifdef BS_GAME_CONTROL_TESTING
namespace rf {
bool SetGameControlTestBackend(GameControlTestBackend *backend,FixedExperimental *runtime) noexcept {
    if(!backend || !runtime || !backend->pending_recovery || !backend->recover ||
       !backend->verify || !backend->prepare || !backend->apply)return false;
    ControlGuard guard;if(!guard.held || adapter.arena || adapter.extensions || adapter.unwind_count)return false;
    
    
    disable_runtime();published_runtime.store(nullptr,std::memory_order_release);
    adapter=Adapter{};adapter.runtime=runtime;test_backend=backend;recovery_error.store(0,std::memory_order_release);
    InterlockedExchange(reinterpret_cast<volatile LONG *>(&runtime->basic.enabled),0);
    published_runtime.store(runtime,std::memory_order_release);return true;
}
bool GetGameControlTestSnapshot(GameControlTestSnapshot *out) noexcept {
    if(!out)return false;
    ControlGuard guard;if(!guard.held)return false;
    *out={adapter.installed,adapter.prepared,adapter.ownership_known,adapter.restart_required,
        adapter.state,adapter.failed_rva,adapter.system_error,adapter.operation_id};return true;
}
bool TryAcquireGameControlTestLock() noexcept {return TryAcquireSRWLockExclusive(&control)!=FALSE;}
void ReleaseGameControlTestLock() noexcept {ReleaseSRWLockExclusive(&control);}
unsigned GameControlTestLockAttempts() noexcept {return static_cast<unsigned>(InterlockedCompareExchange(&control_attempts,0,0));}
}
#endif
#ifdef BS_GAME_CALLBACK_TESTING
namespace rf {
bool ReadMemberDiagnosticsBusyTest() {
    AcquireSRWLockExclusive(&member_observation_gate);
    BsGameMemberObservationReport a{};a.size=sizeof(a);a.version=1;
    BsGameMemberObservationReport b{};b.size=sizeof(b);b.version=1;
    BsUiSnapshot ui{};ui.size=sizeof(ui);ui.version=1;
    const bool refused=BsGameReadMemberObservations(&a)==0 &&
        BsGameReadSelectedRawMembers(&b)==0 && BsGameReadUiSnapshot(&ui)==0 && !lock_member_observations();
    ReleaseSRWLockExclusive(&member_observation_gate);return refused;
}
void BindNativeNpcGateTestCell(u64 address) noexcept {
    if(!in_callback)raw_npc_gate_cell=address;
}
void BindNativeNpcWorldTestCell(u64 address) noexcept {
    if(!in_callback)raw_npc_world_cell=address;
}
void BindNativeGameDataTestCell(u64 address) noexcept {
    if(!in_callback)raw_game_data_cell=address;
}
void BindNativeWeaponParamTestCell(u64 address) noexcept {
    if(!in_callback)raw_weapon_param_cell=address;
}
void CallAuthResponseTest(const SteamAuthResponse& value) noexcept {consume_auth_response(value);}
void CallLobbyEnterTest(u64 lobby,u32 response) noexcept {SteamLobbyEnter event{};event.lobby=lobby;event.response=response;consume_lobby_enter(event);}
void CallLobbyChangeTest(u64 lobby,u64 member,u64 actor,u32 state) noexcept {consume_lobby_change({lobby,member,actor,state,0});}
void BindGlobalBlockTestLookup(bool (*lookup)(u64,bool&)) noexcept {
    if(!in_callback)global_block_test_lookup=lookup;
}
void BindNativeRelationshipTestMethods(const NativeLocalUserMethods* methods) noexcept {
    native_local_user_methods=methods?*methods:NativeLocalUserMethods{};
}
void BindCurrentRawSessionTestAccessor(RawMatchmakingAccessor source,RawLocalUserAccessor local) noexcept {
    if(!in_callback){raw_matchmaking_getter=source;raw_local_user_getter=local;}
}
void BindAnimationFactTestSetting(u32 flag) noexcept {
    if(!in_callback)animation_fact_setting.store(flag<=1?2u|flag:0u,std::memory_order_release);
}

void BindRawAdmissionTestSettings(bool available,bool alts,bool global) noexcept {
    if(!in_callback)raw_admission_setting.store(available?(4u|(alts?1u:0u)|(global?2u:0u)):0u,std::memory_order_release);
}
bool SetRawAdmissionTestFlags(u64 identity,u32 flags) noexcept {
    if(in_callback || !lock_member_observations())return false;
    auto ticket=raw_member_observations.Begin(identity);ticket.retained_source=true;
    auto* state=raw_member_observations.PolicyState(ticket);
    if(state)state->profile.flags=flags;
    ReleaseSRWLockExclusive(&member_observation_gate);return state!=nullptr;
}
void BindEquipmentTestClock(u64 now) noexcept {
    if(!in_callback)equipment_test_clock.store(now,std::memory_order_relaxed);
}
bool CopyAnimationFactsTest(u32 message,BsDefenseFacts* out) noexcept {
    return out && copy_animation_facts(message,*out);
}
bool CopyMemberPolicyTest(bool raw,u64 identity,ConnectionState* out) noexcept {
    if(!out || in_callback || !lock_member_observations())return false;
    auto& records=raw?raw_member_observations:member_observations;
    auto ticket=records.Begin(identity);ticket.retained_source=true;
    const auto* state=records.PolicyState(ticket);if(state)*out=*state;
    ReleaseSRWLockExclusive(&member_observation_gate);return state!=nullptr;
}
std::int32_t CallNativeDecryptTest(void* o,u8* d,u32 c,const u8* i,u64 n,const u8* v,u64 z,
    std::int32_t (*f)(void*,u8*,u32,const u8*,u64,const u8*,u64),u32 h,void* member,u64 sender,void* session) {
    return native_decrypt_worker(o,d,c,i,n,v,z,f,h,member,sender,session);
}
void BindCtSupplementTestSources(u8 (*read)(void*,u8*,u32),void (*log)(const char*,u32)) noexcept {ct_test_read=read;ct_test_log=log;}
bool BindNativeMemberIdentityTestMethods(const NativeMemberIdentityMethods* methods) noexcept {
    if(in_callback || !adapter.prepared)return false;
    native_member_identity_methods=methods?*methods:NativeMemberIdentityMethods{};
    selected_raw_member_source=methods!=nullptr;return true;
}
u64 CallCtDrainTest(void* session,u32 available) {return ct_drain_worker(session,available);}
u64 CallCtYieldTest(u8 available) noexcept {return ct_yield_worker(available);}
u64 CallCtCopyTest(void* d,const void* s,u64 n) noexcept {return ct_copy_worker(d,s,n);}
FixedExperimental* GameCallbackTestRuntime() noexcept {return adapter.runtime;}
bool BindGameCallbackTestOriginal(u32 index,void* original) noexcept {
    if(!adapter.prepared || !adapter.runtime || index>=4 || !original)return false;
    adapter.lifecycle[index].original=original;return true;
}
bool CallGameCallbackTestLifecycle(u32 index,void* manager,void* identity) {
    if(!adapter.prepared || !adapter.runtime || index>=3)return false;
    life_entry(index,manager,identity);return true;
}
void CallGameCallbackTestIngress(void* manager,void* identity,u32 channel,const u8* frame,u32 length) {
    if(adapter.prepared && adapter.runtime)ingress_entry(manager,identity,channel,frame,length);
}
u32 CallGameCallbackTestRaw(void* object,u8* wire,u32 capacity,u32* received,u64* sender,u32 channel,u64 caller_session_tag) {
    return adapter.prepared && adapter.runtime?raw_entry(object,wire,capacity,received,sender,channel,adapter.runtime,caller_session_tag):0;
}
}
#endif

