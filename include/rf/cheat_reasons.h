#pragma once
#include "rf/ui_snapshot.h"
#ifdef __cplusplus
extern "C" {
#endif

enum BsCheatReason {
    BS_CHEAT_ATTRIBUTE_RANGE=0, BS_CHEAT_LEVEL_MISMATCH=1,
    BS_CHEAT_EMPTY_NAME=2, BS_CHEAT_UNSAFE_NAME=3,
    BS_CHEAT_INVALID_ONLINE_ID=4, BS_CHEAT_ILLEGAL_ROLE=5,
    BS_CHEAT_ROLE_CHANGE=6, BS_CHEAT_DRAGON_ARMOUR=7,
    BS_CHEAT_WEAPON_UPGRADE=8, BS_CHEAT_FORBIDDEN_EVENT=9,
    BS_CHEAT_EVENT_HOST_ONLY=10, BS_CHEAT_EVENT_PERMISSION=11,
    BS_CHEAT_DUPLICATE_DEATH=12, BS_CHEAT_EVENT_NETWORK_ID=13,
    BS_CHEAT_PLAYER_DAMAGE_CHANNEL=14, BS_CHEAT_PROTECTED_NPC=15,
    BS_CHEAT_FORBIDDEN_BULLET=16, BS_CHEAT_UNKNOWN=17,
    BS_CHEAT_SPELL_WEAPON=18, BS_CHEAT_BOW_WEAPON=19, BS_CHEAT_SKILL_WEAPON=20,
    BS_CHEAT_REASON_COUNT=21
};
enum BsCheatReasonSource { BS_CHEAT_SOURCE_RAW=1, BS_CHEAT_SOURCE_CONSUME=2 };
typedef struct BsCheatReasonValue {
    u64 identity,generation,reasons;
    u32 source,flags;
} BsCheatReasonValue;


typedef struct BsCheatReasonSnapshot {
    u32 size,version;
    BsPlayerLogSnapshot players;
    u32 reason_count,reserved;
    BsCheatReasonValue reasons[32];
} BsCheatReasonSnapshot;
BS_API int BsGameReadCheatReasons(BsCheatReasonSnapshot*);
#ifdef __cplusplus
}
#endif
