#pragma once
#include "rf/api.h"
#ifdef __cplusplus
extern "C" {
#endif

enum BsStreamPhase { BS_STREAM_ENTER=1, BS_STREAM_RETURNED=2, BS_STREAM_UNWOUND=3 };
enum BsStreamOriginReason {
    BS_STREAM_ORIGIN_AVAILABLE=0, BS_STREAM_NO_BATCH=1,
    BS_STREAM_BATCH_UNAVAILABLE=2, BS_STREAM_NO_LOOKUP=3,
    BS_STREAM_STACK_MISMATCH=4, BS_STREAM_ARGUMENT_MISMATCH=5,
    BS_STREAM_RECORD_CHANGED=6, BS_STREAM_PAYLOAD_UNAVAILABLE=7,
    BS_STREAM_RECORD_UNAVAILABLE=8, BS_STREAM_ALLOCATION_CHANGED=9,
    BS_STREAM_REASON_COUNT=10
};
enum BsStreamEventFlags {
    BS_STREAM_ORIGIN_CAPTURED=1, BS_STREAM_ORIGIN_CURRENT_AT_EXIT=2,
    BS_STREAM_LENGTH_HIGH_BITS=4, BS_STREAM_RETURN_KNOWN=8
};
enum BsStreamCapability { BS_STREAM_CALL_STAGES=1, BS_STREAM_INPUT_LENGTH=2 };
enum { BS_STREAM_EVENT_CAPACITY=256, BS_STREAM_ACTIVE_CAPACITY=64 };





typedef struct BsStreamEvent {
    u64 sequence,call_id,timestamp_ms,observation_epoch;
    u32 phase,origin_reason,input_bytes,transport_kind;
    u32 thread_id,flags,native_boolean,reserved;
} BsStreamEvent;






typedef struct BsGameStreamReport {
    u32 size,version,status,capabilities;
    u64 entries,returned,unwound,return_zero,return_nonzero;
    u64 origin_available,origin_unavailable;
    u64 active_calls,active_input_bytes,peak_calls,peak_input_bytes;
    u64 total_input_bytes,max_input_bytes,missed_entries,unknown_exits;
    u64 reasons[BS_STREAM_REASON_COUNT];
} BsGameStreamReport;

typedef struct BsStreamReadReport {
    u32 size,version,status,count;
    u64 published,consumed,lost_full,lost_busy;
    u32 pending,capacity;
    u64 next_sequence;
} BsStreamReadReport;





BS_API int BsGameReadStream(BsGameStreamReport*);
BS_API int BsReadStreamEvents(BsStreamEvent*,u32 capacity,BsStreamReadReport*);
#ifdef __cplusplus
}
#endif
