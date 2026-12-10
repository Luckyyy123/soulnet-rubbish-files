#pragma once
#include "rf/diagnostic_sampling.h"
namespace rf {
BsDiagnosticSamplingValues ReadReceiveSampling() noexcept;
BsDiagnosticSamplingValues ReadContractSampling() noexcept;
BsDiagnosticSamplingValues ReadStreamSampling() noexcept;
}
