#pragma once
#include "rf/core.h"
#include <array>
#include <cstdint>
#include <vector>
namespace rf::wire {
inline constexpr u32 OriginalNonceBytes=16;
inline constexpr u32 OriginalWirePrefixBytes=3;
inline constexpr u32 OriginalEncryptSlack=16;

// Cipher+0x8 points to Rijndael. Rijndael+0x10 points to CTRNW mode.





using OriginalCipherTransform=std::int32_t (*)(void*,u8*,u32,const u8*,u64,const u8*,u64);
struct OriginalCipherCall { void* object=nullptr; OriginalCipherTransform transform=nullptr; };
enum class CipherCallStatus { Ok, InvalidBounds, Unavailable, CipherFailure, AllocationFailure };
std::array<u8,OriginalNonceBytes> OriginalCipherNonce(u16 wire_sequence,u64 member_value) noexcept;


CipherCallStatus DecryptOriginalRange(const OriginalCipherCall&,const u8* wire,u32 wire_size,
    u32 session_limit,u64 scratch_limit,u64 member_value,std::vector<u8>& scratch) noexcept;
CipherCallStatus EncryptOriginalRange(const OriginalCipherCall&,const u8* plain,u32 extent,
    u16 wire_sequence,u64 member_value,std::vector<u8>& scratch) noexcept;
}
