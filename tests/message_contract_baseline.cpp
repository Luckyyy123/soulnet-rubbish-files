#include "rf/defense_kernel.h"
#include "rf/npc_batch_parser.h"
namespace rf::npc {
int FrozenInspectNpcBatchValues(const std::uint8_t*,std::size_t,const BsDefenseFacts*) noexcept;
}

#define DefenseFactsValid FrozenDefenseFactsValid
#define DefenseMessageRegistered FrozenDefenseMessageRegistered
#define InspectDefensePayload FrozenInspectDefensePayload
#define ConsumeRewrittenDefense FrozenConsumeRewrittenDefense
#define InspectNpcBatchValues FrozenInspectNpcBatchValues
#include "reference/pre_contract_kernel.cpp"
