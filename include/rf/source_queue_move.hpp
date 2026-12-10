#pragma once
#include "rf/source_dispatch.hpp"
#include <array>
namespace rf {

struct SourceQueueMoveCall {
    std::uint64_t vector,source,range_begin,range_end,fifth,context,kind,native_stack,target,thunk,callee_stack;
};
static_assert(sizeof(SourceQueueMoveCall)==88);
static_assert(offsetof(SourceQueueMoveCall,fifth)==32 && offsetof(SourceQueueMoveCall,context)==40);
static_assert(offsetof(SourceQueueMoveCall,target)==64 && offsetof(SourceQueueMoveCall,callee_stack)==80);
inline constexpr std::size_t QueueMoveCaptureCapacity=64;


struct SourceQueueMoveObservation {
    std::uint64_t sequence=0,epoch=0,session_revision=0,binding_revision=0;
    std::uint64_t context=0,kind=0,source_begin=0,destination_vector=0,destination_begin=0;
    
    std::uint64_t record_revision=0;
    std::uint32_t count=0,active_matches=0;
    std::array<SourcePayloadObservation,QueueMoveCaptureCapacity> candidates{};
};
std::uint64_t SourceQueueMoveWorker(SourceQueueMoveCall* call);
bool ReadSourceQueueMoveObservation(SourceQueueMoveObservation* out) noexcept;
}
