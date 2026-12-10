/* Generated declarations for the preserved C core; x64 ABI. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#define DEFENSE_PEERS 16
#define CONNECTION_EVENTS 64
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef struct EventRule {
    u32 kind, a, b, c, flags;
} EventRule;
typedef struct PeerState {
    u64 steam_id;
    int online_id;
    u32 flags;
} PeerState;
typedef struct EventEnvironment {
    u64 host_id;
    u32 local_map_area;
    u32 session_type;
} EventEnvironment;
typedef struct GrabEnvironment {
    u32 valid; int online_id; u32 local_sid;
    float peer_position[3],local_position[3];
} GrabEnvironment;
typedef struct MapEvent {u32 area,id;} MapEvent;
typedef struct MapEnvironment {u32 is_host,valid,area;} MapEnvironment;
typedef struct DamageEnvironment {
    u32 target_exists,target_is_player,is_host,target_protected;
    u32 role_allowed,coop_state_exists,target_is_coop_npc;
} DamageEnvironment;
typedef struct RoleState {u32 flags,character_type;} RoleState;
typedef struct NativeStream {const u8 *cursor;int remaining;u8 error;u8 pad[3];} NativeStream;
typedef void (*NativeConstructor)(void *);
typedef void (*NativeParser)(void *,NativeStream *);
typedef void (*NativeFree)(void *,void *);
typedef struct PositionState {float xyz[3];u16 state_a,state_b;} PositionState;
typedef struct TargetState {u32 exists,is_player,is_protected,is_coop_npc;} TargetState;
typedef void (*ResolveTarget)(void *context,u16 sid,TargetState *target);
typedef struct NpcEnvironment {
    u32 is_host,role_allowed,coop_exists,pad;
    void *context;ResolveTarget resolve;
} NpcEnvironment;
typedef struct ProfileState {
    u64 steam_id;
    u32 flags;int online_id;
    u8 team,max_upgrade,role,pad;
    u16 soul_level,name[17];
    u32 armour[4],weapons[6],rings[4];
    u64 last_ring_change_ms,glitch_time_seconds;
    u32 ring_changes;
} ProfileState;
typedef struct EquipmentEnvironment {
    u64 now_ms;
    u32 detect_glitches;
    u8 weapon_upgrade[6];u8 weapon_valid[6];
} EquipmentEnvironment;
typedef struct AnimationHistory {u32 count;u16 rows[8][8];} AnimationHistory;
typedef struct ProtocolState {
    u32 flags,history_count;
    u64 sent_ms,last_ms,min_ms,max_ms,samples,total_ms,average_ms;
    u32 history[64];
} ProtocolState;
typedef struct ConnectionState {
    u64 transport,generation;
    u32 active,character_type;
    ProfileState profile;
    PositionState position;
    u32 position_flags[2];
    AnimationHistory animation;
    ProtocolState protocol;
} ConnectionState;
typedef struct ConnectionTable {
    u64 lobby,host,epoch,last_generation;
    ConnectionState peers[DEFENSE_PEERS];
} ConnectionTable;
typedef struct DispatchEnvironment {
    const EventRule *events;u32 event_count;
    const MapEvent *map_events;u32 map_event_count;
    const u32 *denied_bullets;u32 denied_bullet_count;
    const u8 *invalid_roles;
    const u16 *safe_name;
    NativeConstructor position_constructor,animation_constructor;
    NativeParser npc_parser;
    u8 *scratch;
    EventEnvironment event;
    MapEnvironment map;
    GrabEnvironment grab;
    DamageEnvironment damage;
    NpcEnvironment npc;
    EquipmentEnvironment equipment;
    u32 local_valid,local_sid,local_online_id,block_flagged,block_cheaters,reply_blocked;
    u32 local_online_valid;
    void *native_context; 
} DispatchEnvironment;
typedef int (*EnvelopeSink)(void *,u8 *,u32);
typedef struct DatagramAdapter {
    ConnectionTable *table;
    DispatchEnvironment *env;
    EnvelopeSink sink;
    void *context;
    u8 *work;
    u32 capacity,slot;
    u64 lobby,host,epoch,steam_id,transport,generation;
} DatagramAdapter;
typedef u32 (*NativeConsumeOriginal)(void *,void *,u32,u8 *,u32);
typedef DatagramAdapter *(*NativeConsumeBegin)(void *,void *,void *);
typedef void (*NativeConsumeEnd)(void *,DatagramAdapter *);
typedef struct NativeConsumeBridge {
    NativeConsumeOriginal original;
    NativeConsumeBegin begin;
    NativeConsumeEnd end;
    void *context;
} NativeConsumeBridge;
typedef struct NativeConsumeCleanup {
    NativeConsumeEnd end;
    void *context;
    DatagramAdapter *adapter;
} NativeConsumeCleanup;
typedef DatagramAdapter *(*NativeConsumeBeginGuarded)(void *,void *,void *,NativeConsumeCleanup *);
typedef struct DatagramTransaction {
    DatagramAdapter adapter;
    u32 size,decision,status,state;
} DatagramTransaction;
typedef struct DatagramBinding {
    DatagramTransaction transaction;
    u64 token,payload,epoch;
    u8 *work;
    u32 capacity,active;
} DatagramBinding;
typedef struct DatagramBindings {
    DatagramBinding *entries;
    u64 last_token,epoch;
    u32 capacity,reserved;
} DatagramBindings;
typedef struct FrameStream {
    u8 header[8];
    u32 header_used,message,length,payload_used,failed,capacity;
    u8 *payload;
} FrameStream;
typedef int (*FrameConsumer)(void *,u32,u8 *,u32);
typedef void *(*IdentityAcquire)(void *,void **);
typedef void (*IdentityRelease)(void **);
typedef unsigned char (*IdentitySerialize)(void *,u64 *,u64 *);
typedef struct NativeIdentityLease {
    void *reference;
    IdentityRelease release;
    u64 steam_id;
} NativeIdentityLease;
typedef struct NativeIdentityConsumeContext {
    DatagramAdapter adapter; 
    NativeIdentityLease lease;
    IdentityAcquire acquire;
    IdentityRelease release;
    void *expected_vtable;
    void *manager;
    void *wrapper;
    u32 active;
} NativeIdentityConsumeContext;
typedef int (*DefenseTryLock)(void *);
typedef void (*DefenseUnlock)(void *);
typedef struct ConnectionGuard {
    ConnectionTable *table;
    void *lock;
    DefenseTryLock try_enter;
    DefenseUnlock leave;
    void *session;
    u64 epoch;
    u32 stopped;
} ConnectionGuard;
typedef void (*NativeSessionLock)(void *,u32);
typedef void (*DefenseEnter)(void *);
typedef struct ConnectionEvent {
    u64 epoch,steam_id,transport,generation,next_epoch;
    u32 kind,reserved; 
} ConnectionEvent;
typedef struct ConnectionInbox {
    ConnectionGuard *guard;
    void *lock;
    DefenseEnter enter;
    DefenseTryLock try_enter;
    DefenseUnlock leave;
    u32 head,count,overflowed,revision;
    u64 applied,rejected;
    ConnectionEvent events[CONNECTION_EVENTS];
    u64 mutations;
} ConnectionInbox;
typedef struct ConnectionSnapshotEntry {u64 steam_id,transport,generation;} ConnectionSnapshotEntry;
typedef struct ConnectionSnapshot {
    void *session;
    u64 lobby,host,expected_epoch,next_epoch;
    u32 revision,count;
    ConnectionSnapshotEntry entries[DEFENSE_PEERS];
} ConnectionSnapshot;
typedef void (*NativeSessionRef)(void *);
typedef struct NativeSessionConsumeContext {
    NativeIdentityConsumeContext identity;
    ConnectionGuard *guard;
    void **source;
    NativeSessionLock source_enter;
    DefenseUnlock source_leave;
    NativeSessionRef retain;
    NativeSessionRef release;
    void *pinned;
    u32 source_locked,gate_held,active;
} NativeSessionConsumeContext;
typedef struct NativeInboxConsumeContext {
    NativeSessionConsumeContext session;
    ConnectionInbox *inbox;
} NativeInboxConsumeContext;
typedef struct FilteredStream {
    FrameStream frame;
    ConnectionTable *table;
    ConnectionState *peer;
    DispatchEnvironment *env;
    FrameConsumer sink;
    void *context;
    u64 steam_id,transport,generation;
    u64 lobby,host,epoch;
    u32 allowed,dropped,modified,unavailable,sink_errors;
} FilteredStream;
typedef int (*GuardedRead)(void *,u64,void *,u32);
typedef struct LocalSnapshot {
    u32 available,local_sid,area,online_id,session_type;
    float position[3];
} LocalSnapshot;
typedef struct NativeConnectionRow {u64 node,connection,steam_id;} NativeConnectionRow;
typedef struct NativeConnectionSnapshot {
    u64 head,count;
    NativeConnectionRow rows[DEFENSE_PEERS];
} NativeConnectionSnapshot;
typedef struct NativeTrackedConnection {u64 node,connection,steam_id,generation;} NativeTrackedConnection;
typedef struct NativeConnectionTracker {
    u64 epoch,last_generation;
    u32 count,reserved;
    NativeTrackedConnection rows[DEFENSE_PEERS];
} NativeConnectionTracker;
typedef struct ActorSnapshot {
    u32 available,exists,is_player,npc_id;
    u64 actor,world,container;
} ActorSnapshot;
typedef struct NativeQueueRecord {
    u64 payload,identity;
    u32 channel,size,retries,queue_kind;
} NativeQueueRecord;
typedef struct NativeTargetContext {
    GuardedRead read;void *read_context;
    u64 world_global,coop_global,expected_coop;
    const u32 *protected_ids;
    u32 protected_count,failed,ready,pad;
} NativeTargetContext;
typedef void (*NativeWeaponLookup)(void *,int);
typedef struct NativeEquipmentContext {
    GuardedRead read;void *read_context;
    NativeWeaponLookup lookup;u64 param_global;
} NativeEquipmentContext;
typedef u64 (*NativeClock)(void);
typedef struct NativeDispatchContext {
    NativeTargetContext target;
    NativeEquipmentContext equipment;
    u64 game_data_global,local_steam,host_steam;
    NativeClock clock;
    const u8 *role_permissions;
    u32 role_permission_count,pad;
} NativeDispatchContext;
typedef u32 (*NativeThreadId)(void);
typedef struct NativeLifecycleContext {
    void *original;
    void *manager;
    ConnectionInbox *inbox;
    NativeConnectionTracker *tracker;
    GuardedRead read;
    void *read_context;
    u64 backing_vtable,identity_vtable,epoch;
    u32 kind,owner_thread;
    NativeThreadId current_thread;
} NativeLifecycleContext;
typedef struct NativeLifecycleLease {
    NativeLifecycleContext *context;
    u32 active,completed;
} NativeLifecycleLease;
typedef struct FixedBasicConfig {
    NativeConsumeOriginal original;
    const u32 *denied_bullets;
    u32 denied_bullet_count;
    volatile u32 enabled;
} FixedBasicConfig;
typedef struct FixedExperimental {
    FixedBasicConfig basic;
    GuardedRead read;
    void (*enter)(void *);
    void (*leave)(void *);
    u64 gate,base;
    volatile u64 revision;
    u64 session,generation,seen,dropped,modified,unavailable;
    DispatchEnvironment env;
    NativeDispatchContext native;
    ConnectionTable table;
    u8 scratch[0x3000];
    u64 ingress_seen,ingress_dropped,ingress_stream,ingress_forwarded;
} FixedExperimental;
typedef struct FixedExperimentalLifecycle {
    void *original;
    FixedExperimental *runtime;
    u32 kind;
} FixedExperimentalLifecycle;
typedef void (*FixedIngressOriginal)(void *,void *,u32,const u8 *,u32);
typedef u8 (*FixedRawReceive)(void *,u8 *,u32,u32 *,u64 *,u32);
int event_policy(const EventRule *rules, u32 count, const u32 *packet,
                 u32 length, PeerState *peer, const EventEnvironment *env);
int bullet_policy(const u8 *packet,u32 length,u32 stride,const u32 *denied,u32 denied_count);
int effect_policy(u8 *packet,u32 length,u32 message);
int grab_policy(const u8 *packet,u32 length,const GrabEnvironment *env);
int position_flags_policy(const u8 *packet,u32 length,u32 *peer_fields);
int knockback_policy(u8 *packet,u32 length,u32 valid,u32 local_sid);
int kick_policy(const u8 *packet,u32 length,u32 valid,u32 local_online_id);
int map_event_policy(const u8 *packet,u32 length,const MapEvent *rules,u32 count,
                     const MapEnvironment *env);
int npc_damage_policy(u32 length,const DamageEnvironment *env);
int role_policy(const u8 *packet,u32 length,RoleState *peer,const u8 *invalid_types);
int native_position_policy(const u8 *packet,u32 length,PositionState *peer,
                           NativeConstructor construct,u8 *scratch);
int npc_state_policy(const u8 *packet,u32 length,const NpcEnvironment *env);
int native_npc_batch_policy(const u8 *packet,u32 length,const NpcEnvironment *env,NativeParser parse);
int profile_policy(u8 *packet,u32 length,ProfileState *peer,const u16 *safe_name);
int equipment_policy(u8 *packet,u32 length,ProfileState *peer,const EquipmentEnvironment *env);
void dragon_effect_state(u32 effect,u32 batch,ProfileState *peer);
int native_animation_policy(const u8 *packet,u32 length,ProfileState *peer,
                            NativeConstructor construct,u8 *scratch,
                            AnimationHistory *history,const EquipmentEnvironment *env);
int protocol_request_policy(const u8 *packet,u32 length,u32 flags,
                            u32 block_flagged,u32 block_cheaters,u32 *reply_blocked);
int protocol_response_policy(const u8 *packet,u32 length,ProtocolState *state,u64 now_ms);
void connection_session(ConnectionTable *table,u64 lobby,u64 host,u64 epoch);
int connection_find(const ConnectionTable *table,u64 steam_id,u64 transport,u64 generation);
int connection_open(ConnectionTable *table,u64 steam_id,u64 transport,u64 generation);
int connection_close(ConnectionTable *table,u64 steam_id,u64 transport,u64 generation);
u32 connection_table_size(void);
u32 connection_state_size(void);
void native_target_resolve(void *context,u16 sid,TargetState *target);
int native_target_checked_policy(u32 message,u8 *packet,u32 length,DispatchEnvironment *env);
int native_prepare_dispatch(DispatchEnvironment *env,ConnectionState *peer,u32 message,u8 *packet,u32 length);
int defense_dispatch(ConnectionState *peer,u32 message,u8 *packet,u32 length,DispatchEnvironment *env);
u32 dispatch_environment_size(void);
int application_message_registered(u32 message);
int application_dispatch(ConnectionState *peer,u32 message,u8 *packet,u32 length,DispatchEnvironment *env);
int transport_route_policy(const u8 *wire,u32 size,u32 flags,u32 block_flagged,u32 block_cheaters);
int native_frame_header(const u8 *frame,u32 available,u32 callback_channel,u32 *message,u32 *payload_size);
u32 datagram_adapter_size(void);
u32 application_consumed(DatagramAdapter *a,u32 message,u8 *packet,
                         u32 received,u32 capacity,u32 *decision);
u32 native_consume_bridge_size(void);
u32 native_consume_call(void *manager,void *identity,u32 message,u8 *packet,
                       u32 capacity,NativeConsumeBridge *bridge);
u32 native_consume_cleanup_size(void);
void native_consume_cleanup(NativeConsumeCleanup *state);
u32 native_consume_call_guarded(void *manager,void *identity,u32 message,u8 *packet,
        u32 capacity,NativeConsumeBridge *bridge,NativeConsumeCleanup *state);
int datagram_adapter_feed(DatagramAdapter *a,const u8 *input,u32 size,u32 channel,u32 *decision);
int datagram_native_acknowledge(u32 status,u32 decision);
u32 datagram_transaction_size(void);
void datagram_transaction_reset(DatagramTransaction *t);
int datagram_transaction_retry(DatagramTransaction *t,u32 *decision);
int datagram_transaction_begin(DatagramTransaction *t,DatagramAdapter *a,
        const u8 *input,u32 size,u32 channel,u32 *decision);
u32 datagram_binding_size(void);
u32 datagram_bindings_size(void);
int datagram_binding_find(DatagramBindings *b,u64 payload,u64 token);
int datagram_binding_acquire(DatagramBindings *b,u64 payload,u8 *work,u32 capacity,u64 *token);
int datagram_binding_release(DatagramBindings *b,u64 payload,u64 token);
int datagram_binding_begin(DatagramBindings *b,u64 payload,u64 token,
        DatagramAdapter *a,u32 size,u32 channel,u32 *decision);
int datagram_binding_retry(DatagramBindings *b,u64 payload,u64 token,u32 *decision);
int datagram_bindings_clear(DatagramBindings *b);
int datagram_bindings_epoch(DatagramBindings *b,u64 epoch);
void frame_stream_reset(FrameStream *s,u8 *payload,u32 capacity);
int frame_stream_feed(FrameStream *s,const u8 *input,u32 size,FrameConsumer consume,
                      void *context,u32 *used,u32 *frames);
u32 frame_stream_size(void);
int native_identity_read(void *wrapper,IdentityAcquire acquire,
    IdentityRelease release,void *expected_vtable,u64 *steam_id);
/* Arm caller cleanup before acquire; on native unwind release this lease even
   if acquire did not return. This pins identity only, not wrapper/session/peer.
   Acquire must retain the selected identity while its backing source is locked;
   retaining backing alone does not pin a replaceable backing identity slot.
   The acquire callback owns references retained but not published to its slot. */
u32 native_identity_lease_size(void);
int native_identity_lease_acquire(void *wrapper,IdentityAcquire acquire,
        IdentityRelease release,void *expected_vtable,NativeIdentityLease *lease);
int native_identity_lease_release(NativeIdentityLease *lease);
u32 native_identity_consume_context_size(void);
void native_identity_consume_end(void *context,DatagramAdapter *adapter);
DatagramAdapter *native_identity_consume_begin(void *context,void *manager,
        void *wrapper,NativeConsumeCleanup *cleanup);
u32 connection_guard_size(void);
int connection_guard_session(ConnectionGuard *g,void *session,u64 lobby,u64 host,u64 epoch);
int connection_guard_open(ConnectionGuard *g,u64 epoch,u64 steam_id,u64 transport,u64 generation);
int connection_guard_close(ConnectionGuard *g,u64 epoch,u64 steam_id,u64 transport,u64 generation);
int connection_guard_stop(ConnectionGuard *g);
int connection_guard_retire(ConnectionGuard *g,u64 expected_epoch,u64 next_epoch);
u32 connection_inbox_size(void);
int connection_inbox_push_batch(ConnectionInbox *q,const ConnectionEvent *events,u32 count);
int connection_inbox_push(ConnectionInbox *q,const ConnectionEvent *event);
int connection_inbox_fault(ConnectionInbox *q);
int connection_inbox_mutation_begin(ConnectionInbox *q);
int connection_inbox_mutation_end(ConnectionInbox *q,u32 completed);
int connection_inbox_ready(ConnectionInbox *q);
int connection_inbox_drain(ConnectionInbox *q);
u32 connection_snapshot_size(void);
int connection_inbox_revision(ConnectionInbox *q,u32 *revision);
int connection_inbox_restore(ConnectionInbox *q,const ConnectionSnapshot *s);
u32 native_session_consume_context_size(void);
void native_session_consume_end(void *context,DatagramAdapter *adapter);
DatagramAdapter *native_session_consume_begin(void *context,void *manager,
        void *wrapper,NativeConsumeCleanup *cleanup);
u32 native_inbox_consume_context_size(void);
void native_inbox_consume_end(void *context,DatagramAdapter *adapter);
DatagramAdapter *native_inbox_consume_begin(void *context,void *manager,void *wrapper,
        NativeConsumeCleanup *cleanup);
u32 native_inbox_consume_call_guarded(void *manager,void *identity,u32 message,u8 *packet,
        u32 capacity,NativeConsumeBridge *bridge,NativeConsumeCleanup *state);
void filtered_stream_reset(FilteredStream *s,ConnectionTable *table,u32 slot,
    DispatchEnvironment *env,u8 *payload,u32 capacity,FrameConsumer sink,void *context);
int filtered_stream_feed(FilteredStream *s,const u8 *input,u32 size,u32 *used,u32 *frames);
u32 filtered_stream_size(void);
u32 native_connection_snapshot_size(void);
u32 native_connection_tracker_size(void);
int native_connection_tracker_init(NativeConnectionTracker *t,u64 epoch,u64 generation_floor);
int native_connection_tracker_publish(NativeConnectionTracker *t,ConnectionInbox *inbox,
        const NativeConnectionSnapshot *snapshot,u64 epoch);
int native_connection_snapshot(GuardedRead read,void *context,u64 manager,
        u64 backing_vtable,u64 identity_vtable,NativeConnectionSnapshot *out);
u32 native_local_snapshot(GuardedRead read,void *context,u64 world_global,
    u64 game_data_global,LocalSnapshot *out);
u32 local_snapshot_size(void);
u32 native_actor_snapshot(GuardedRead read,void *context,u64 world_global,u32 sid,ActorSnapshot *out);
u32 actor_snapshot_size(void);
u32 native_queue_record_size(void);
int native_queue_snapshot(GuardedRead read,void *context,u64 sprj,
                         NativeQueueRecord *out,u32 capacity,u32 *count);
int native_queue_appended(const NativeQueueRecord *before,u32 before_count,
                          const NativeQueueRecord *after,u32 after_count,
                          NativeQueueRecord *created);
u32 native_target_context_size(void);
int native_npc_prepare(NpcEnvironment *env,NativeTargetContext *context,
        u64 local_steam,u64 host_steam,u32 role,const u8 *permissions,u32 permission_count);
void native_target_resolve(void *opaque,u16 sid,TargetState *target);
int native_equipment_prepare(const u8 *packet,u32 length,const ProfileState *peer,
        EquipmentEnvironment *env,const NativeEquipmentContext *context);
u32 native_dispatch_context_size(void);
u32 native_lifecycle_context_size(void);
void native_lifecycle_end(void *context,DatagramAdapter *opaque);
u32 native_lifecycle_call_guarded(void *manager,void *identity,u64 unused2,u64 unused3,
        u64 unused4,NativeLifecycleContext *c,NativeConsumeCleanup *state);
u32 fixed_basic_consume(void *manager,void *identity,u32 message,u8 *packet,
                        u32 capacity,FixedBasicConfig *config);
u32 fixed_experimental_size(void);
u32 fixed_experimental_status_offset(void);
u32 fixed_experimental_ingress_status_offset(void);
u32 fixed_experimental_initialize(FixedExperimental *c,const u64 *v);
void fixed_experimental_end(void *context,DatagramAdapter *unused);
u32 fixed_experimental_consume(void *manager,void *identity,u32 message,u8 *packet,u32 capacity,
        FixedExperimental *c,NativeConsumeCleanup *state);
u32 fixed_experimental_lifecycle(void *manager,void *identity,u32 a,void *b,u32 d,
        FixedExperimentalLifecycle *l,NativeConsumeCleanup *unused);
u32 fixed_experimental_ingress(void *manager,void *identity,u32 channel,const u8 *frame,u32 length,
        FixedExperimentalLifecycle *binding,NativeConsumeCleanup *unused);
u32 transport_receive_bounds(const u8 *wire,u32 received,u32 capacity);
u32 fixed_raw_receive(void *object,u8 *wire,u32 capacity,u32 *received,
        u64 *sender,u32 channel,FixedExperimental *c);
#ifdef __cplusplus
}
#endif
