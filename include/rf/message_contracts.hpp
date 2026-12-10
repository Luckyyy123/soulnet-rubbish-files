#pragma once
#include "rf/message_contracts.h"
#include "rf/defense_kernel.h"
#include <cstddef>
#include <cstdint>
namespace rf {
const BsMessageContract* FindMessageContract(u32 message) noexcept;
std::size_t MessageContractCount() noexcept;
const BsMessageContract* MessageContractAt(std::size_t index) noexcept;
const char* ContractReasonName(u32 reason) noexcept;


bool TryInspectMessageContract(ConnectionState*,u32 message,u8*,u32 length,
    const BsDefenseFacts*,BsContractDecision&,std::uintptr_t repository_slot=0) noexcept;
}
