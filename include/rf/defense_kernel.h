
#pragma once
#include "rf/api.h"
#ifdef __cplusplus
extern "C" {
#endif
enum BsDefenseFactMask {
    BS_FACT_EVENT=1, BS_FACT_GRAB=2, BS_FACT_LOCAL_ACTOR=4, BS_FACT_LOCAL_ONLINE=8,
    BS_FACT_MAP=16, BS_FACT_DAMAGE=32, BS_FACT_NPC=64, BS_FACT_EQUIPMENT=128,
    BS_FACT_CLOCK=256, BS_FACT_BLOCK_SETTINGS=512,
    
    BS_FACT_EVENT_HOST=1024,
    
    BS_FACT_NPC_HOST_ROLE=2048,
    
    BS_FACT_NPC_ROLE_PERMISSION=4096,
    
    BS_FACT_NPC_NATIVE_GATE=8192,
    
    BS_FACT_EVENT_SESSION_TYPE=16384,
    
    BS_FACT_EVENT_MAP=32768,
    
    BS_FACT_EQUIPMENT_TIMING=65536,
    

    BS_FACT_WEAPON_UPGRADES=131072,
    
    BS_FACT_SUPPORTED_MASK=262143
};
typedef struct BsDefenseTarget { u32 sid; TargetState state; } BsDefenseTarget;


















typedef struct BsDefenseFacts {
    u32 size, version, available, reserved;
    u64 host_id;
    u32 local_map_area, session_type, local_valid, local_sid;
    u32 local_online_valid, local_online_id, block_flagged, block_cheaters;
    GrabEnvironment grab;
    MapEnvironment map;
    DamageEnvironment damage;
    EquipmentEnvironment equipment;
    u32 npc_is_host, npc_role_allowed, npc_coop_exists, target_count;
    BsDefenseTarget targets[64];
} BsDefenseFacts;

























BS_API int BsInspectDefense(BsContext*, const BsPeerKey*, u32 message,
    u8* packet, u32 length, const BsDefenseFacts* facts);
#ifdef __cplusplus
}
#include <atomic>

namespace rf {


inline bool RoutingGenerationActive(u64 value) noexcept { return (value&1)!=0; }
bool DefenseFactsValid(const BsDefenseFacts*) noexcept;
bool DefenseMessageRegistered(u32) noexcept;


int InspectDefensePayload(ConnectionState* peer, u32 message, u8* packet,
    u32 length, const BsDefenseFacts* facts) noexcept;
struct NativeDefenseResult {
    u32 original_bytes=0, returned_bytes=0;
    int decision=BS_UNCOVERED;
    bool policy_ran=false;
};


u32 ConsumeRewrittenDefense(void*,void*,u32,u8*,u32,FixedExperimental*,
    NativeConsumeCleanup*,NativeDefenseResult*,
    const std::atomic<u64>* generation=nullptr,u64 expected_generation=0);
}
#endif
