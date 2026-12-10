#pragma once
#include "rf/api.h"
#ifdef __cplusplus
extern "C" {
#endif






enum {
    BS_UI_ROLE_SHIFT = 24, BS_UI_ROLE_MASK = 7u << BS_UI_ROLE_SHIFT,
    BS_UI_ROLE_HOST = 1, BS_UI_ROLE_WHITE = 2, BS_UI_ROLE_DARK = 3
};
typedef struct BsUiPlayerValue {
    u64 identity,generation,ping_ms;
    u32 slot,flags,known,level,weapon,reserved;
    u16 character_name[18];
    
    u16 steam_name[128];
} BsUiPlayerValue;
typedef struct BsUiSnapshot {
    u32 size,version,count,enabled;
    u64 epoch,revision;
    BsUiPlayerValue players[16];
} BsUiSnapshot;
BS_API int BsGameReadUiSnapshot(BsUiSnapshot*);


typedef struct BsPlayerLogSnapshot {
    u32 size,version;
    BsUiSnapshot ui;
    u64 auth_owners[16];
    u32 auth_log_reasons[16]; 
} BsPlayerLogSnapshot;
BS_API int BsGameReadPlayerLogSnapshot(BsPlayerLogSnapshot*);
#ifdef __cplusplus
}
#endif
