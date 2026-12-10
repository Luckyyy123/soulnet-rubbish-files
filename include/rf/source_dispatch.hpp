#pragma once
#include <cstdint>
#include <cstddef>
namespace rf {
inline constexpr std::uint32_t SourceDispatchCallAbi=2;

struct SourceDispatchCall {
    
    std::uint64_t identity,channel,payload,length,context,session,callback;
    std::uint64_t callback_stack,thunk,caller_argument_slot,cleanup_status;
};
static_assert(sizeof(SourceDispatchCall)==88);
static_assert(offsetof(SourceDispatchCall,callback_stack)==56);
static_assert(offsetof(SourceDispatchCall,thunk)==64);
static_assert(offsetof(SourceDispatchCall,caller_argument_slot)==72);
static_assert(offsetof(SourceDispatchCall,cleanup_status)==80);
struct SourcePayloadObservation {
    std::uint64_t allocation_serial=0,observation_epoch=0,session_revision=0,binding_revision=0;
    std::uint64_t session_tag=0,context_tag=0,identity_tag=0,callback_tag=0;
    std::uint64_t input=0,destination=0;
    std::uint32_t length=0,channel=0;
};
struct SourceDispatchFrame {
    const SourceDispatchCall* call;
    const SourceDispatchFrame* previous;
    std::uint64_t observation_epoch;
    
    std::uint64_t session_revision,binding_revision;
    
    SourcePayloadObservation payload{};
    std::uint64_t payload_stack=0;
    bool payload_committed=false;
    std::uint64_t queue_session=0;
};

const SourceDispatchFrame* CurrentSourceDispatch() noexcept;
struct SourceQueueAccounting {
    std::uint64_t session=0, ordinary_bytes=0, delayed_bytes=0, prior_bytes=0;
    std::uint64_t ordinary_count=0, delayed_count=0, prior_count=0;
    std::uint64_t release_sites=0, missed_events=0;
    bool snapshot_partial=false;
    bool operator==(const SourceQueueAccounting& other) const noexcept {
        return session==other.session && ordinary_bytes==other.ordinary_bytes &&
            delayed_bytes==other.delayed_bytes && prior_bytes==other.prior_bytes &&
            ordinary_count==other.ordinary_count && delayed_count==other.delayed_count &&
            prior_count==other.prior_count && release_sites==other.release_sites &&
            missed_events==other.missed_events && snapshot_partial==other.snapshot_partial;
    }
};
void RotateSourceQueueAccountingSession() noexcept;
SourceQueueAccounting ReadSourceQueueAccounting() noexcept;
std::uint64_t SourceDispatchWorker(SourceDispatchCall* call);


std::uint64_t SourceDispatchObservationEpoch() noexcept;
bool StartSourceDispatchObservation(std::uint64_t expected_closed_epoch) noexcept;
std::uint64_t CancelSourceDispatchObservation() noexcept;


bool SourceDispatchFrameCurrent(const SourceDispatchFrame* frame) noexcept;
std::uintptr_t SourceDispatchUnwindAddress() noexcept;
std::uint64_t SourceDispatchUnwindFailures() noexcept;


struct SourceBindingObservation {
    std::uint64_t sequence=0,observation_epoch=0,session_revision=0,binding_revision=0,session=0,context=0,callback=0;
    std::uint32_t key=0,callback_type=0;
};
bool ReadSourceBindingObservation(SourceBindingObservation* out) noexcept;


std::uint64_t InvalidateSourceBindingObservation() noexcept;


std::uint64_t InvalidateSourceSessionObservation() noexcept;

struct SourceSessionAssignmentObservation {
    std::uint64_t sequence=0,observation_epoch=0,session_revision=0,session=0;
    std::uint32_t serial=0,previous_serial=0;
};
bool ReadSourceSessionAssignmentObservation(SourceSessionAssignmentObservation* out) noexcept;
std::uint64_t SourceSessionAssignmentWorker(std::uint64_t cell,std::uint64_t serial,
                                          std::uint64_t session,std::uint64_t native_target);

inline constexpr std::uint32_t SourcePayloadCopyCallAbi=1;
struct SourcePayloadCopyCall {
    std::uint64_t destination,input,length,context,channel,native_stack,native_target;
};
static_assert(sizeof(SourcePayloadCopyCall)==56);
static_assert(offsetof(SourcePayloadCopyCall,destination)==0);
static_assert(offsetof(SourcePayloadCopyCall,input)==8);
static_assert(offsetof(SourcePayloadCopyCall,length)==16);
static_assert(offsetof(SourcePayloadCopyCall,context)==24);
static_assert(offsetof(SourcePayloadCopyCall,channel)==32);
static_assert(offsetof(SourcePayloadCopyCall,native_target)==48);
static_assert(offsetof(SourcePayloadCopyCall,native_stack)==40);


bool ReadSourcePayloadObservation(SourcePayloadObservation* out) noexcept;
std::uint64_t SourcePayloadCopyWorker(const SourcePayloadCopyCall* call);
std::uint64_t SourceBindingWorker(std::uint64_t vector,std::uint64_t descriptor,
                                 std::uint64_t session,std::uint64_t native_target);


struct SourceQueueObservation {
    std::uint64_t sequence=0;
    SourcePayloadObservation payload{};
    std::uint64_t vector=0,record=0;
    std::uint32_t kind=0;
};
bool ReadSourceQueueObservation(SourceQueueObservation* out) noexcept;
void SourceQueueCommitWorker(std::uint64_t vector,std::uint64_t kind,std::uint64_t native_stack) noexcept;



bool ReadSourceActivePayload(std::uint64_t payload,std::uint64_t context,std::uint32_t channel,
                             std::uint32_t length,SourcePayloadObservation* out) noexcept;
bool SourcePayloadActive(const SourcePayloadObservation& value) noexcept;
void SourcePayloadReleaseWorker(std::uint64_t payload) noexcept;

}
