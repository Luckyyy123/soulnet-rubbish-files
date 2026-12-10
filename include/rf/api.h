#pragma once
#include "core.h"
#if defined(_WIN32)
# if defined(BS_BUILD_DLL)
#  define BS_API __declspec(dllexport)
# else
#  define BS_API __declspec(dllimport)
# endif
#else
# define BS_API
#endif
#ifdef __cplusplus
extern "C" {
#endif
typedef struct BsContext BsContext;
typedef enum BsDecision {
    BS_ALLOW=0, BS_DROP=1, BS_MODIFY=2, BS_UNCOVERED=3, BS_ERROR=4
} BsDecision;
typedef struct BsPeerKey {
    u64 epoch, steam_id, transport, generation;
} BsPeerKey;




typedef int (*BsModuleFilter)(void *user, u32 message, u8 *packet, u32 length);
typedef struct BsStats {
    u64 inspected, allowed, dropped, modified, uncovered, errors;
} BsStats;
BS_API u32 BsApiVersion(void);
BS_API const char *BsBuildInfo(void);
BS_API BsContext *BsCreate(void);
BS_API void BsDestroy(BsContext *context);
BS_API int BsBeginSession(BsContext *, u64 lobby, u64 host, u64 epoch);
BS_API int BsOpenPeer(BsContext *, const BsPeerKey *);
BS_API int BsClosePeer(BsContext *, const BsPeerKey *);
BS_API void BsDefaultEnvironment(DispatchEnvironment *);
BS_API int BsMessageRegistered(u32 message);





BS_API int BsInspect(BsContext *, const BsPeerKey *, u32 message,
                     u8 *packet, u32 length, const DispatchEnvironment *);
BS_API int BsCopyPeer(BsContext *, const BsPeerKey *, ConnectionState *);
BS_API int BsRegisterModule(BsContext *, const char *name, BsModuleFilter, void *user);
BS_API int BsUnregisterModule(BsContext *, const char *name);
BS_API int BsGetStats(BsContext *, BsStats *);
#ifdef __cplusplus
}
#endif
