#pragma once

#include "rf/defense_kernel.h"
#include "rf/message_contracts.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace rf::npc {

inline constexpr std::size_t MaxRecords = 64;
inline constexpr std::size_t MaxPackedValues = 16;
inline constexpr std::size_t MaxOpaqueValues = 32;
inline constexpr std::size_t MaxRecordBytes = 28 + 2 * MaxPackedValues + 8 * MaxOpaqueValues;
inline constexpr std::size_t MaxDecodedBytes = 4 + MaxRecords * MaxRecordBytes;

struct PackedValue {
    std::uint16_t wire = 0;
    std::int16_t value = 0;
    std::uint8_t flag = 0;
};

struct NpcRecord {
    std::uint32_t target_id = 0;
    std::uint8_t packed_count = 0;
    std::uint8_t opaque_count = 0;
    std::array<PackedValue, MaxPackedValues> packed{};
    std::array<std::uint64_t, MaxOpaqueValues> opaque{};
    std::uint8_t tail_byte_a = 0;
    std::uint8_t tail_byte_b = 0;
    std::uint32_t tail_word_a = 0;
    std::uint32_t tail_word_b = 0;
    std::array<std::uint32_t, 3> tail_bits{};
};

struct NpcBatch {
    std::uint32_t count = 0;
    std::array<NpcRecord, MaxRecords> records{};
};

enum class ParseStatus {
    Ok,
    InvalidBuffer,
    Truncated,
    TooManyRecords,
    TooManyPackedValues,
    TooManyOpaqueValues
};

struct ParseResult {
    ParseStatus status = ParseStatus::InvalidBuffer;
    std::size_t consumed = 0;
    std::size_t trailing = 0;
};






ParseResult DecodeNpcBatch(const std::uint8_t* bytes, std::size_t length,
                           NpcBatch& output) noexcept;









int InspectNpcBatchValues(const std::uint8_t* bytes, std::size_t length,
                          const BsDefenseFacts* facts) noexcept;


int InspectNpcBatchValuesDetailed(const std::uint8_t* bytes, std::size_t length,
                          const BsDefenseFacts* facts,BsContractDecision* trace) noexcept;

} 
