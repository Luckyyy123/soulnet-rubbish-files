#pragma once
#include "rf/api.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { BS_CONTRACT_REVISION=1, BS_CONTRACT_EVENT_CAPACITY=256, BS_CONTRACT_MAX_PAYLOAD=1024*1024 };
enum BsContractCoverage { BS_CONTRACT_LEGACY_ONLY=0, BS_CONTRACT_EXPLAINED=1 };
enum BsContractFamily { BS_CONTRACT_OTHER=0, BS_CONTRACT_EVENT_ROUTE=1, BS_CONTRACT_BULLET_LIST=2, BS_CONTRACT_NPC_LIST=3 };
enum BsContractFormat { BS_CONTRACT_LEGACY_FORMAT=0, BS_CONTRACT_SELF_SIZED=1, BS_CONTRACT_COUNTED_FIXED=2, BS_CONTRACT_NPC_VARIABLE=3 };
enum BsContractScope { BS_CONTRACT_SCOPE_UNSPECIFIED=0, BS_CONTRACT_WORLD_EVENT=1, BS_CONTRACT_PROJECTILES=2, BS_CONTRACT_NPC_TARGETS=3 };
enum BsContractMissingPolicy { BS_CONTRACT_KEEP_LEGACY=0, BS_CONTRACT_REPORT_UNCOVERED=1,
    BS_CONTRACT_NO_FACTS_REQUIRED=2 };
enum BsContractStateEffect { BS_CONTRACT_STATE_EFFECT_UNSPECIFIED=0,
    BS_CONTRACT_NO_STATE_EFFECT=1, BS_CONTRACT_MAY_MARK_DENIED_BULLET=2 };
enum BsContractCheck { BS_CONTRACT_CHECK_INPUT=1, BS_CONTRACT_CHECK_LENGTH=2, BS_CONTRACT_CHECK_FORMAT=4,
    BS_CONTRACT_CHECK_VALUES=8, BS_CONTRACT_CHECK_FACTS=16, BS_CONTRACT_CHECK_ROLE_BRANCH=32, BS_CONTRACT_CHECK_TARGETS=64 };
enum BsContractFlags { BS_CONTRACT_EXISTING_POLICY=1, BS_CONTRACT_REQUIRE_ANY=2,
    BS_CONTRACT_PEER_FLAG_CHANGED=4, BS_CONTRACT_TRAILING_BYTES=8 };
enum BsContractReason { BS_CONTRACT_REASON_NONE=0, BS_CONTRACT_ALLOWED=1,
    BS_CONTRACT_INVALID_BUFFER=2, BS_CONTRACT_INVALID_FACTS=3, BS_CONTRACT_BAD_LENGTH=4,
    BS_CONTRACT_BAD_MARKER=5, BS_CONTRACT_BAD_DECLARED_LENGTH=6,
    BS_CONTRACT_BLOCKED_EVENT=7, BS_CONTRACT_MISSING_MAP=8, BS_CONTRACT_NON_HOST=9,
    BS_CONTRACT_INVALID_MAP=10, BS_CONTRACT_MAP_ROUTE_UNKNOWN=11, BS_CONTRACT_MAP_MODE_MISMATCH=12,
    BS_CONTRACT_BULLET_COUNT_MISMATCH=13, BS_CONTRACT_DENIED_BULLET=14,
    BS_CONTRACT_NPC_STRUCTURE_INVALID=15, BS_CONTRACT_MISSING_NPC_ROLE=16,
    BS_CONTRACT_MISSING_NPC_TARGETS=17, BS_CONTRACT_PROTECTED_NPC=18,
    BS_CONTRACT_RF_SPELL_BULLET=19, BS_CONTRACT_REASON_COUNT=20 };





typedef struct BsMessageContract {
    u32 size,version,message,revision;
    u32 coverage,family,format,scope;
    u32 min_bytes,max_bytes,potential_facts,missing_policy;
    u32 state_effects,reserved[3];
} BsMessageContract;






typedef struct BsContractDecision {
    u32 size,version,decision,reason;
    u32 checks,passed,missing_facts,flags;
    u32 available_facts,format_status,contract_revision,reserved;
} BsContractDecision;



typedef struct BsContractEvent {
    u64 sequence,timestamp_ms;
    u32 message,input_bytes,decision,reason;
    u32 checks,passed,missing_facts,flags;
    u32 available_facts,format_status,contract_revision,reserved;
} BsContractEvent;
typedef struct BsContractReadReport {
    u32 size,version,status,count;
    u64 published,consumed,lost_full,lost_busy;
    u32 pending,capacity;
    u64 next_sequence;
} BsContractReadReport;





BS_API int BsGetMessageContract(u32 message,BsMessageContract*);
BS_API int BsReadContractEvents(BsContractEvent*,u32 capacity,BsContractReadReport*);
#ifdef __cplusplus
}
#endif
