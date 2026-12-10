#pragma once
#include <cstdint>
#include <cstddef>
namespace rf {

struct SourceDequeueCall {
    std::uint64_t connection,type,output,capacity,manager,identity,target,thunk,callee_stack;
};
struct SourceSelectionCall {
    std::uint64_t output,input,length,message,node,queue,capacity,native_stack,target;
};
static_assert(sizeof(SourceDequeueCall)==72 && offsetof(SourceDequeueCall,callee_stack)==64);
static_assert(sizeof(SourceSelectionCall)==72 && offsetof(SourceSelectionCall,native_stack)==56);

struct SourceSelectionObservation {
    std::uint64_t sequence=0,observation_epoch=0,session_revision=0,binding_revision=0;
    std::uint64_t connection=0,manager=0,identity=0,message=0,node=0,queue=0,input=0,output=0;
    std::uint32_t type=0,length=0,capacity=0;
};
std::uint64_t SourceDequeueWorker(SourceDequeueCall* call);
std::uint64_t SourceSelectionWorker(const SourceSelectionCall* call);
bool ReadSourceSelectionObservation(SourceSelectionObservation* out) noexcept;
}
