#pragma once
#include "api.h"
#ifdef __cplusplus
extern "C" {
#endif
enum BsGameState { BS_GAME_COLD=0, BS_GAME_PREPARED=1, BS_GAME_INSTALLED=2,
    BS_GAME_STOPPED=3, BS_GAME_CONFLICT=4, BS_GAME_RECOVERY=5, BS_GAME_ERROR=6 };
typedef struct BsGameReport {
    u32 size,version,state,enabled,hook_count,failed_rva,system_error,live_validated;
    u64 game_base,seen,dropped,modified,unavailable,ingress_seen,ingress_dropped;
} BsGameReport;



typedef struct BsGameExecutionReport {
    u32 size,version,state,enabled,hook_count,supplement_active;
    u32 native_crypto_bound,native_members_bound,native_facts_bound,reserved;
    u64 raw_entries,raw_deliveries,raw_boundary_drops,owned_policy_calls;
    u64 consume_entries,ingress_entries,core_seen,core_dropped,core_modified,ingress_dropped;
    u64 drain_entries,drain_reads,yield_entries,yield_budget_exits,copy_active,copy_skipped;
} BsGameExecutionReport;
BS_API int BsGameReadExecution(BsGameExecutionReport *);


typedef struct BsGameCryptoReport {
    u32 size,version,installed,enabled;
    u64 entries,original_calls,native_failures,checked,dropped,modified,uncovered,stale;
} BsGameCryptoReport;
BS_API int BsGameReadCrypto(BsGameCryptoReport *);

typedef struct BsGameRawCryptoReport {
    u32 size,version,configured,installed;
    u64 attempts,source_unavailable,decode_unavailable,decoded,uncovered,dropped,reencoded,stale;
} BsGameRawCryptoReport;
BS_API int BsGameReadRawCrypto(BsGameRawCryptoReport *);


typedef struct BsGameEquipmentReport {
    u32 size,version,installed,reserved;
    u64 checks,ring_slot_updates,glitch_marks,timestamp_updates,anomaly_marks,team_rewrites;
} BsGameEquipmentReport;
BS_API int BsGameReadEquipment(BsGameEquipmentReport *);

typedef struct BsGameProtocolReplyReport {
    u32 size,version,bound,enabled;
    u64 requested,native_true,native_false,unavailable,stale,faulted;
} BsGameProtocolReplyReport;
BS_API int BsGameReadProtocolReplies(BsGameProtocolReplyReport *);



typedef struct BsGameGlobalBlockListReport {
    u32 size,version,state,error;
    u64 entries,bytes,revision;
} BsGameGlobalBlockListReport;
BS_API int BsGameReadGlobalBlockList(BsGameGlobalBlockListReport *);


typedef struct BsGameAuthReport {u32 size,version,state,error;u64 callbacks,applied,ignored;} BsGameAuthReport;
BS_API int BsGameReadAuth(BsGameAuthReport *);


typedef struct BsGameLobbyReport {u32 size,version,state,error;u64 callbacks,seeded,ignored;} BsGameLobbyReport;
BS_API int BsGameReadLobby(BsGameLobbyReport *);


typedef struct BsGameLobbyChangesReport {u32 size,version,state,error;u64 callbacks,joined,removed,ignored;} BsGameLobbyChangesReport;
BS_API int BsGameReadLobbyChanges(BsGameLobbyChangesReport *);

typedef struct BsGameSessionReport {u32 size,version,active,reserved;u64 entered;} BsGameSessionReport;
BS_API int BsGameReadSession(BsGameSessionReport *);



typedef struct BsGameKickReport {
    u32 size,version,selected,attempted,native_true,native_false,stale,unavailable,faulted,local_disconnect;
} BsGameKickReport;
BS_API int BsGameKickFlagged(BsGameKickReport*);






typedef struct BsGameMemberObservationReport {
    u32 size,version,policy_bound,active,pending,reserved;
    u64 epoch,additions,removals,clears,matched,unavailable,stale,full,missed;
} BsGameMemberObservationReport;
BS_API int BsGameReadMemberObservations(BsGameMemberObservationReport *);

BS_API int BsGameReadSelectedRawMembers(BsGameMemberObservationReport *);







BS_API int BsGameProbe(BsGameReport *);
BS_API int BsGameInstall(void);


BS_API int BsGameConfigurePolicy(u32 flags);
BS_API int BsGameStop(void);

BS_API void BsGamePollSupplement(void);


BS_API BsContext *BsGameExtensions(void);
BS_API int BsApplyExtensions(BsContext *,u32,u8 *,u32);
#ifdef BS_GAME_TESTING

int BsGameTestUseImage(void *base);
u32 BsGameTestConsume(void *,void *,u32,u8 *,u32);
void BsGameTestOriginal(NativeConsumeOriginal);
#endif
#ifdef __cplusplus
}
#endif
