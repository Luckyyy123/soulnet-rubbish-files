#pragma once
#include "rf/api.h"


// RVA 0x78b2e0 runs after conversion from event+0x20.



typedef struct BsNativeTrace {
    u64 sequence, timestamp_ms, call_id, manager, identity, route, mutation;
    u32 thread_id, kind, phase, message, capacity, result, original_bytes;
} BsNativeTrace;
typedef struct BsNativeTraceReport {
    u32 size, version, status, count;
    u64 lost, pending;
} BsNativeTraceReport;
#ifdef __cplusplus
extern "C" {
#endif
BS_API int BsReadNativeTrace(BsNativeTrace*,u32,BsNativeTraceReport*);
#ifdef __cplusplus
}
namespace rf {










void NativeTraceActivityEnter(u32 kind) noexcept;
void NativeTraceActivityLeave(u32 kind) noexcept;
u64 PublishNativeTrace(u32 kind,u32 phase,u64 call,void* manager,void* identity,
    u64 route,u32 message=0,u32 capacity=0,u32 result=0,u32 original=0) noexcept;
bool ReadNativeTrace(BsNativeTrace*,u32,BsNativeTraceReport&) noexcept;
}
#endif
