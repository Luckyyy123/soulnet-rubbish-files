#include "rf/npc_batch_parser.h"

namespace rf::npc {
namespace {

class Cursor {
public:
    Cursor(const std::uint8_t* bytes, std::size_t length) noexcept
        : bytes_(bytes), length_(length) {}

    template <typename Integer>
    bool Read(Integer& value) noexcept {
        if (sizeof(Integer) > length_ - position_) return false;
        std::uint64_t decoded = 0;
        for (std::size_t i = 0; i < sizeof(Integer); ++i)
            decoded |= static_cast<std::uint64_t>(bytes_[position_ + i]) << (i * 8);
        value = static_cast<Integer>(decoded);
        position_ += sizeof(Integer);
        return true;
    }

    std::size_t Position() const noexcept { return position_; }

private:
    const std::uint8_t* bytes_;
    std::size_t length_;
    std::size_t position_ = 0;
};

bool FactsShapeValid(const BsDefenseFacts& facts) noexcept {
    if (facts.size != sizeof(facts) || facts.version != 1 || facts.reserved ||
        (facts.available & ~static_cast<u32>(BS_FACT_SUPPORTED_MASK)) || facts.target_count > MaxRecords) return false;
    
    if ((facts.available & BS_FACT_NPC_HOST_ROLE) && (!facts.host_id || facts.npc_is_host > 1)) return false;
    if ((facts.available & BS_FACT_NPC_ROLE_PERMISSION) && facts.npc_role_allowed > 1) return false;
    if ((facts.available & BS_FACT_NPC_NATIVE_GATE) && facts.npc_coop_exists > 1) return false;
    if (facts.available & BS_FACT_NPC) {
        for (std::uint32_t i = 0; i < facts.target_count; ++i)
            for (std::uint32_t j = 0; j < i; ++j)
                if (facts.targets[i].sid == facts.targets[j].sid) return false;
    }
    return true;
}

} 

ParseResult DecodeNpcBatch(const std::uint8_t* bytes, std::size_t length,
                           NpcBatch& output) noexcept {
    output = {};
    if (!bytes && length) return {ParseStatus::InvalidBuffer, 0, 0};
    
    if (length <= 4) return {ParseStatus::Truncated, 0, 0};

    Cursor cursor(bytes, length);
    const auto fail = [&](ParseStatus status) noexcept {
        output = {};
        return ParseResult{status, cursor.Position(), 0};
    };
    if (!cursor.Read(output.count)) return fail(ParseStatus::Truncated);
    if (output.count > MaxRecords) return fail(ParseStatus::TooManyRecords);

    for (std::uint32_t i = 0; i < output.count; ++i) {
        auto& record = output.records[i];
        if (!cursor.Read(record.target_id) || !cursor.Read(record.packed_count))
            return fail(ParseStatus::Truncated);
        if (record.packed_count > MaxPackedValues)
            return fail(ParseStatus::TooManyPackedValues);
        for (std::uint32_t j = 0; j < record.packed_count; ++j) {
            auto& item = record.packed[j];
            if (!cursor.Read(item.wire)) return fail(ParseStatus::Truncated);
            const auto low = static_cast<std::int32_t>(item.wire & 0x7fffu);
            
            
            item.value = static_cast<std::int16_t>(low - ((low & 0x4000) ? 0x8000 : 0));
            item.flag = static_cast<std::uint8_t>(item.wire >> 15);
        }
        if (!cursor.Read(record.opaque_count)) return fail(ParseStatus::Truncated);
        if (record.opaque_count > MaxOpaqueValues)
            return fail(ParseStatus::TooManyOpaqueValues);
        for (std::uint32_t j = 0; j < record.opaque_count; ++j)
            if (!cursor.Read(record.opaque[j])) return fail(ParseStatus::Truncated);

        if (!cursor.Read(record.tail_byte_a) || !cursor.Read(record.tail_byte_b) ||
            !cursor.Read(record.tail_word_a) || !cursor.Read(record.tail_word_b))
            return fail(ParseStatus::Truncated);
        for (auto& word : record.tail_bits)
            if (!cursor.Read(word)) return fail(ParseStatus::Truncated);
    }

    return {ParseStatus::Ok, cursor.Position(), length - cursor.Position()};
}


int InspectNpcBatchValuesDetailed(const std::uint8_t* bytes, std::size_t length,
                          const BsDefenseFacts* facts,BsContractDecision* trace) noexcept {
    const auto visit=[&](u32 bit,bool passed) noexcept {
        if(trace){trace->checks|=bit;if(passed)trace->passed|=bit;}
    };
    const auto finish=[&](int decision,u32 reason) noexcept {
        if(trace){trace->decision=static_cast<u32>(decision);trace->reason=reason;}
        return decision;
    };
    visit(BS_CONTRACT_CHECK_FACTS,false);
    if (facts && !FactsShapeValid(*facts)) return finish(BS_ERROR,BS_CONTRACT_INVALID_FACTS);
    if (!facts || !(facts->available & (BS_FACT_NPC|BS_FACT_NPC_HOST_ROLE))) {
        if(trace){trace->missing_facts=BS_FACT_NPC|BS_FACT_NPC_HOST_ROLE;trace->flags|=BS_CONTRACT_REQUIRE_ANY;}
        return finish(BS_UNCOVERED,BS_CONTRACT_MISSING_NPC_ROLE);
    }
    visit(BS_CONTRACT_CHECK_LENGTH,length>4);
    if ((!bytes && length) || length <= 4) return finish(BS_DROP,BS_CONTRACT_BAD_LENGTH);
    visit(BS_CONTRACT_CHECK_ROLE_BRANCH,true);
    
    if (!facts->npc_is_host) {
        visit(BS_CONTRACT_CHECK_FACTS,true);return finish(BS_ALLOW,BS_CONTRACT_NON_HOST);
    }
    if (!(facts->available & BS_FACT_NPC)) {
        if(trace)trace->missing_facts=BS_FACT_NPC;
        return finish(BS_UNCOVERED,BS_CONTRACT_MISSING_NPC_TARGETS);
    }
    visit(BS_CONTRACT_CHECK_FACTS,true);
    NpcBatch batch{};visit(BS_CONTRACT_CHECK_FORMAT,false);
    const auto parsed=DecodeNpcBatch(bytes,length,batch);
    if(trace){trace->format_status=static_cast<u32>(parsed.status);if(parsed.trailing)trace->flags|=BS_CONTRACT_TRAILING_BYTES;}
    if (parsed.status != ParseStatus::Ok) return finish(BS_DROP,BS_CONTRACT_NPC_STRUCTURE_INVALID);
    visit(BS_CONTRACT_CHECK_FORMAT,true);visit(BS_CONTRACT_CHECK_TARGETS,false);
    for (std::uint32_t i = 0; i < batch.count; ++i) {
        const auto sid = static_cast<std::uint16_t>(batch.records[i].target_id);
        for (std::uint32_t j = 0; j < facts->target_count; ++j) {
            if (facts->targets[j].sid != sid) continue;
            const auto& target = facts->targets[j].state;
            if (target.exists && !target.is_player && target.is_protected &&
                (!facts->npc_role_allowed || !facts->npc_coop_exists || !target.is_coop_npc))
                return finish(BS_DROP,BS_CONTRACT_PROTECTED_NPC);
            break;
        }
    }
    visit(BS_CONTRACT_CHECK_TARGETS,true);return finish(BS_ALLOW,BS_CONTRACT_ALLOWED);
}
int InspectNpcBatchValues(const std::uint8_t* bytes, std::size_t length,
                          const BsDefenseFacts* facts) noexcept {
    return InspectNpcBatchValuesDetailed(bytes,length,facts,nullptr);
}

} 
