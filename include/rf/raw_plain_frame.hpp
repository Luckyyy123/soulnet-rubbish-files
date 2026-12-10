#pragma once
#include "rf/core.h"
#include <array>
#include <vector>
namespace rf::wire {

inline constexpr u32 OriginalPlainHeaderBytes=12;
struct OriginalPlainFrame {
    u32 checksum=0,message=0,payload_size=0;
    const u8* payload=nullptr;
};
enum class PlainFrameStatus { Ok, InvalidBounds, LengthMismatch, SizeChanged, AllocationFailure };


PlainFrameStatus ParseOriginalPlainFrame(const u8* plain,u32 extent,OriginalPlainFrame& out) noexcept;
// Context+0x60 points to the 256-entry lookup table.

PlainFrameStatus OriginalFrameChecksum(const u8* bytes,u32 length,
    const std::array<u32,256>& table,u32& checksum) noexcept;


PlainFrameStatus RebuildOriginalPlainFrame(const u8* original,u32 extent,
    const u8* replacement,u32 replacement_size,const std::array<u32,256>& table,
    std::vector<u8>& output) noexcept;
}
