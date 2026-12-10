#pragma once
#include "rf/api.h"
#ifdef __cplusplus
extern "C" {
#endif

enum BsDiagnosticSamplingChannel {
    BS_DIAGNOSTIC_RECEIVE_SAMPLED=1,
    BS_DIAGNOSTIC_CONTRACT_SAMPLED=2,
    BS_DIAGNOSTIC_STREAM_SAMPLED=4
};
typedef struct BsDiagnosticSamplingValues {
    u64 observed, omitted, normal_published, priority_published;
    u64 priority_seen, sampler_busy, journal_failed, reserved;
} BsDiagnosticSamplingValues;
typedef struct BsDiagnosticSamplingReport {
    u32 size,version,enabled_mask,reserved;
    BsDiagnosticSamplingValues receive,contract,stream;
} BsDiagnosticSamplingReport;







BS_API int BsReadDiagnosticSampling(BsDiagnosticSamplingReport*);
#ifdef __cplusplus
}
#endif
