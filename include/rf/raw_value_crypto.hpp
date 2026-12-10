#pragma once
#include "rf/core.h"
#include "rf/defense_kernel.h"
#include <array>
#include <vector>
namespace rf { struct CheatReasonTrace; }
namespace rf::wire {
using CipherValue16=std::array<u8,16>;

bool PrepareRawValueCrypto() noexcept;
bool RawValueCryptoReady() noexcept;


bool TransformCtrnwValues(const CipherValue16&,const CipherValue16&,const u8*,u32,std::vector<u8>&) noexcept;


bool CopyCurrentCipherKey(GuardedRead,void*,u64 image_base,void* cipher,CipherValue16&) noexcept;
enum class RawValueDecision { Unavailable, Uncovered, Pass, Drop, Rewrite };




RawValueDecision InspectRawCipherValues(const CipherValue16&,const CipherValue16&,
    const u8*,u32,const std::array<u32,256>&,std::vector<u8>&,
    ConnectionState* peer=nullptr,const BsDefenseFacts* facts=nullptr,u64 facts_messages=~u64{0}) noexcept;

bool DecodeRawCipherValues(const CipherValue16&,const CipherValue16&,const u8*,u32,
    const std::array<u32,256>&,std::vector<u8>&) noexcept;
RawValueDecision InspectDecodedRawValues(const CipherValue16&,const CipherValue16&,std::vector<u8>&,
    const std::array<u32,256>&,std::vector<u8>&,ConnectionState*,const BsDefenseFacts*,u64,
    u32 additional_facts_message=0xffffffffu,rf::CheatReasonTrace* reasons=nullptr) noexcept;
}
