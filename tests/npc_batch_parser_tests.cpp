#include "rf/npc_batch_parser.h"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <vector>
#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#endif

namespace {
using namespace rf::npc;
std::size_t checks = 0;

void Check(bool condition, const char* name) {
    ++checks;
    if (!condition) {
        std::cerr << "FAIL " << name << '\n';
        std::exit(1);
    }
}

template <typename Integer>
void Append(std::vector<std::uint8_t>& bytes, Integer value) {
    for (std::size_t i = 0; i < sizeof(Integer); ++i)
        bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) >> (i * 8)));
}

void AppendRecord(std::vector<std::uint8_t>& bytes, std::uint32_t id,
                  std::uint8_t packed, std::uint8_t opaque) {
    Append(bytes, id);
    Append(bytes, packed);
    for (std::uint32_t i = 0; i < packed; ++i)
        Append(bytes, static_cast<std::uint16_t>(0xc001u + i));
    Append(bytes, opaque);
    for (std::uint32_t i = 0; i < opaque; ++i)
        Append(bytes, UINT64_C(0x0123456789abcdef) + i);
    Append(bytes, static_cast<std::uint8_t>(0xa1));
    Append(bytes, static_cast<std::uint8_t>(0xb2));
    Append(bytes, UINT32_C(0x12345678));
    Append(bytes, UINT32_C(0x89abcdef));
    Append(bytes, UINT32_C(0x7fc01234));
    Append(bytes, UINT32_C(0x80000000));
    Append(bytes, UINT32_C(0xffffffff));
}

std::vector<std::uint8_t> Fixture(std::uint32_t count, std::uint8_t packed = 0,
                                std::uint8_t opaque = 0) {
    std::vector<std::uint8_t> bytes;
    Append(bytes, count);
    for (std::uint32_t i = 0; i < count; ++i)
        AppendRecord(bytes, 0x10203040u + i, packed, opaque);
    return bytes;
}

bool OwnedZero(const NpcBatch& batch) {
    if (batch.count) return false;
    for (const auto& record : batch.records) {
        if (record.target_id || record.packed_count || record.opaque_count ||
            record.tail_byte_a || record.tail_byte_b || record.tail_word_a || record.tail_word_b)
            return false;
        for (const auto& item : record.packed)
            if (item.wire || item.value || item.flag) return false;
        for (const auto item : record.opaque) if (item) return false;
        for (const auto item : record.tail_bits) if (item) return false;
    }
    return true;
}

BsDefenseFacts Facts() {
    BsDefenseFacts facts{};
    facts.size = static_cast<u32>(sizeof(facts));
    facts.version = 1;
    facts.available = BS_FACT_NPC;
    facts.npc_is_host = 1;
    return facts;
}

void DecodeContracts() {
    static_assert(MaxDecodedBytes == 20228);
    static_assert(MaxRecordBytes == 316);
    NpcBatch output{};
    const auto max = Fixture(64, 16, 32);
    Check(max.size() == MaxDecodedBytes, "maximum fixture size");
    auto result = DecodeNpcBatch(max.data(), max.size(), output);
    Check(result.status == ParseStatus::Ok && result.consumed == MaxDecodedBytes && !result.trailing,
          "maximum accepted read extent");
    Check(output.count == 64 && output.records[63].target_id == 0x1020307fu,
          "maximum record count");
    const auto& last = output.records[63];
    Check(last.packed_count == 16 && last.opaque_count == 32 &&
          last.packed[15].wire == 0xc010 && last.packed[15].value == -16368 &&
          last.packed[15].flag == 1, "packed bounded array decoded");
    Check(last.opaque[31] == UINT64_C(0x0123456789abce0e), "opaque qword endian preservation");
    Check(last.tail_byte_a == 0xa1 && last.tail_byte_b == 0xb2 &&
          last.tail_word_a == 0x12345678 && last.tail_word_b == 0x89abcdef &&
          last.tail_bits[0] == 0x7fc01234 && last.tail_bits[1] == 0x80000000 &&
          last.tail_bits[2] == 0xffffffff, "tail raw bit preservation without invented value limits");
    result = DecodeNpcBatch(nullptr, 1, output);
    Check(result.status == ParseStatus::InvalidBuffer && OwnedZero(output), "null input clears owned output");

    const auto row = Fixture(1, 16, 32);
    for (std::size_t length = 0; length < row.size(); ++length) {
        DecodeNpcBatch(max.data(), max.size(), output);
        result = DecodeNpcBatch(row.data(), length, output);
        Check(result.status == ParseStatus::Truncated && OwnedZero(output), "every truncated prefix clears output");
        Check(result.consumed <= length, "truncated cursor never exceeds supplied bound");
    }

    auto changed = Fixture(1);
    changed[0] = 65;
    result = DecodeNpcBatch(changed.data(), changed.size(), output);
    Check(result.status == ParseStatus::TooManyRecords && OwnedZero(output), "batch count rejected");
    changed = Fixture(1, 17, 0);
    result = DecodeNpcBatch(changed.data(), changed.size(), output);
    Check(result.status == ParseStatus::TooManyPackedValues && OwnedZero(output), "packed count rejected");
    changed = Fixture(1, 0, 33);
    result = DecodeNpcBatch(changed.data(), changed.size(), output);
    Check(result.status == ParseStatus::TooManyOpaqueValues && OwnedZero(output), "opaque count rejected");

    auto empty = Fixture(0);
    Check(DecodeNpcBatch(empty.data(), empty.size(), output).status == ParseStatus::Truncated,
          "bare zero header rejected by original protection wrapper");
    empty.push_back(0xe7);
    result = DecodeNpcBatch(empty.data(), empty.size(), output);
    Check(result.status == ParseStatus::Ok && result.consumed == 4 && result.trailing == 1 && !output.count,
          "zero records with trailing byte accepted");

    auto tail = Fixture(1, 2, 3);
    const auto consumed = tail.size();
    tail.insert(tail.end(), 100000, 0xd3);
    const auto before = tail;
    result = DecodeNpcBatch(tail.data(), tail.size(), output);
    Check(result.status == ParseStatus::Ok && result.consumed == consumed && result.trailing == 100000,
          "trailing bytes reported without being parsed");
    Check(before == tail, "input bytes remain unchanged");

    std::vector<std::uint8_t> duplicates;
    Append(duplicates, UINT32_C(2));
    AppendRecord(duplicates, 0x10203040, 0, 0);
    AppendRecord(duplicates, 0x10203040, 0, 0);
    result = DecodeNpcBatch(duplicates.data(), duplicates.size(), output);
    Check(result.status == ParseStatus::Ok && output.records[0].target_id == output.records[1].target_id,
          "duplicate records are preserved");

    auto packed = Fixture(1, 1, 0);
    for (std::uint32_t wire = 0; wire <= 0xffff; ++wire) {
        packed[9] = static_cast<std::uint8_t>(wire);
        packed[10] = static_cast<std::uint8_t>(wire >> 8);
        result = DecodeNpcBatch(packed.data(), packed.size(), output);
        Check(result.status == ParseStatus::Ok, "all packed encodings accepted");
        const auto expected = static_cast<std::int32_t>(wire % 0x4000u) -
                              ((wire & 0x4000u) ? 0x4000 : 0);
        const auto& item = output.records[0].packed[0];
        Check(item.wire == wire && item.value == expected && item.flag == (wire / 0x8000u),
              "exhaustive signed15 value and independent flag");
    }
}

void PolicyContracts() {
    auto facts = Facts();
    auto row = Fixture(1);
    Check(InspectNpcBatchValues(row.data(), row.size(), nullptr) == BS_UNCOVERED, "missing facts uncovered");
    facts.available = 0;
    Check(InspectNpcBatchValues(row.data(), row.size(), &facts) == BS_UNCOVERED, "missing NPC fact bit uncovered");
    facts = Facts();
    Check(InspectNpcBatchValues(row.data(), row.size(), &facts) == BS_ALLOW, "absent actor is complete negative observation");
    Check(InspectNpcBatchValues(nullptr, 5, &facts) == BS_DROP, "null policy input rejected");
    for (std::size_t length = 0; length < row.size(); ++length)
        Check(InspectNpcBatchValues(row.data(), length, &facts) == BS_DROP, "host truncated policy rejected");

    facts.target_count = 1;
    facts.targets[0].sid = 0x3040;
    for (u32 bits = 0; bits < 64; ++bits) {
        auto& target = facts.targets[0].state;
        target.exists = (bits >> 0) & 1;
        target.is_player = (bits >> 1) & 1;
        target.is_protected = (bits >> 2) & 1;
        facts.npc_role_allowed = (bits >> 3) & 1;
        facts.npc_coop_exists = (bits >> 4) & 1;
        target.is_coop_npc = (bits >> 5) & 1;
        const bool allow = !target.exists || target.is_player || !target.is_protected ||
            (facts.npc_role_allowed && facts.npc_coop_exists && target.is_coop_npc);
        Check(InspectNpcBatchValues(row.data(), row.size(), &facts) == (allow ? BS_ALLOW : BS_DROP),
              "complete protection truth table");
    }
    facts.targets[0].state = {1, 0, 1, 0};
    facts.npc_role_allowed = 0;
    facts.npc_coop_exists = 0;
    Check(InspectNpcBatchValues(row.data(), row.size(), &facts) == BS_DROP, "wire ID lookup truncates to low16");
    facts.targets[0].sid = 0x10203040;
    Check(InspectNpcBatchValues(row.data(), row.size(), &facts) == BS_ALLOW, "facts IDs are matched exactly against normalized SID");

    facts = Facts();
    facts.npc_is_host = 0;
    const std::uint8_t undecodable[5] = {0xff, 0xff, 0xff, 0xff, 0xff};
    Check(InspectNpcBatchValues(undecodable, sizeof(undecodable), &facts) == BS_ALLOW,
          "non-host preserves original structural bypass");
    Check(InspectNpcBatchValues(undecodable, 4, &facts) == BS_DROP, "short non-host input still rejected");
    facts.target_count = 65;
    Check(InspectNpcBatchValues(row.data(), row.size(), &facts) == BS_ERROR, "invalid fact extent bounded");
    facts = Facts();
    facts.target_count = 2;
    facts.targets[0].sid = 0x3040;
    facts.targets[1].sid = 0x3040;
    Check(InspectNpcBatchValues(row.data(), row.size(), &facts) == BS_ERROR, "duplicate fact identities rejected");
}

void GuardedExtent() {
#if defined(_WIN32)
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const auto page = static_cast<std::size_t>(info.dwPageSize);
    auto* region = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, page * 2,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Check(region != nullptr, "own test guard allocation");
    DWORD old = 0;
    Check(VirtualProtect(region + page, page, PAGE_NOACCESS, &old) != 0, "own test guard protection");
    const auto row = Fixture(1, 16, 32);
    for (std::size_t length = 0; length <= row.size(); ++length) {
        auto* edge = region + page - length;
        std::copy_n(row.data(), length, edge);
        NpcBatch batch{};
        const auto result = DecodeNpcBatch(edge, length, batch);
        Check(result.status == (length == row.size() ? ParseStatus::Ok : ParseStatus::Truncated),
              "guarded synthetic input prefix");
    }
    Check(VirtualFree(region, 0, MEM_RELEASE) != 0, "own test guard released");
#endif
}
} 

int main() {
    DecodeContracts();
    PolicyContracts();
    GuardedExtent();
    std::cout << "{\"suite\":\"npc_batch_parser\",\"result\":\"PASS\",\"checks\":" << checks
              << ",\"packed_scalar_encodings\":65536,\"max_read_bytes\":20228,"
              << "\"original_binary_executed\":false,\"game_callbacks_invoked\":false,"
              << "\"live_game\":false,\"network_io\":false}\n";
}
