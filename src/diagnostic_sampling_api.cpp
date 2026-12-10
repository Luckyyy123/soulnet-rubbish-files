#define BS_BUILD_DLL
#include "rf/diagnostic_sampling.hpp"

static_assert(sizeof(BsDiagnosticSamplingValues)==64,"Sampling counters ABI 1");
static_assert(sizeof(BsDiagnosticSamplingReport)==208,"Sampling report ABI 1");


int BsReadDiagnosticSampling(BsDiagnosticSamplingReport* output) {
    if(!output || output->size!=sizeof(*output) || output->version!=1)return 0;
    BsDiagnosticSamplingReport value{};value.size=sizeof(value);value.version=1;
    value.enabled_mask=BS_DIAGNOSTIC_RECEIVE_SAMPLED|BS_DIAGNOSTIC_CONTRACT_SAMPLED|BS_DIAGNOSTIC_STREAM_SAMPLED;
    value.receive=rf::ReadReceiveSampling();
    value.contract=rf::ReadContractSampling();
    value.stream=rf::ReadStreamSampling();
    *output=value;return 1;
}
