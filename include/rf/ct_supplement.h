#pragma once
#include "rf/core.h"
namespace rf {
inline constexpr u32 CtDrainSinkBytes=0x500;
inline constexpr u64 CtCopyMinimumAddress=0x10000,CtCopyAddressLimit=u64{1}<<47;

bool CtCopyAdmitted(bool active,const void* destination,const void* source,u64 count) noexcept;

bool CtLoopContinue(bool active,u8 available) noexcept;
void ResetCtLoop() noexcept;
}
