
#pragma once
#include "rf/api.h"
#ifdef __cplusplus
extern "C" {
#endif

enum BsReceiveEventStage {
    BS_RECEIVE_INSPECT = 1, BS_RECEIVE_EXTENSIONS = 2,
    BS_RECEIVE_NATIVE_CONSUME = 3, BS_RECEIVE_NATIVE_INGRESS = 4,
    BS_RECEIVE_NATIVE_RAW = 5
};


enum BsReceiveEventDecision { BS_RECEIVE_CONTINUE = 5, BS_RECEIVE_NO_DELIVERY = 6 };
enum BsReceiveEventFlags {
    BS_RECEIVE_POLICY_RESULT = 1, BS_RECEIVE_INPUT_KNOWN = 2,
    BS_RECEIVE_OUTPUT_KNOWN = 4
};
enum BsReceiveReadStatus {
    BS_RECEIVE_READ_OK = 0, BS_RECEIVE_READ_BUSY = 1,
    BS_RECEIVE_READ_RECOVERY = 2, BS_RECEIVE_READ_CALLBACK = 3
};

typedef struct BsReceiveEvent {
    u64 sequence, timestamp_ms, session_epoch;
    u32 stage, decision, message, channel, buffer_capacity;
    u32 input_bytes, output_bytes, flags, thread_id, return_value;
} BsReceiveEvent;

typedef struct BsReceiveReadReport {
    u32 size, version, status, count;
    u64 published, consumed, lost_full, lost_busy;
    u32 pending, capacity;
    u64 next_sequence;
} BsReceiveReadReport;











BS_API int BsReadReceiveEvents(BsReceiveEvent* events, u32 capacity,
    BsReceiveReadReport* report);
#ifdef __cplusplus
}
#endif
