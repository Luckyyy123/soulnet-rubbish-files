#pragma once
#include "rf/owned_snapshot_registry.hpp"
#include <condition_variable>
#include <chrono>

namespace rf {




struct RawCodecContext {
    handoff::SessionValue session{};
    BsPeerKey peer{};
    
    
    u64 caller_session_tag=0;
};
struct RawDecoded {
    u32 message=0;
    std::vector<u8> payload;
    bool has_facts=false;
    BsDefenseFacts facts{};
};
class RawWireCodec {
public:
    virtual ~RawWireCodec() = default;
    
    
    
    
    
    
    
    
    
    
    
    virtual bool Decode(const RawCodecContext&,const u8*,u32,u32,RawDecoded&) = 0;
    virtual bool Encode(const RawCodecContext&,const u8*,u32,const RawDecoded&,const std::vector<u8>&,
                        std::vector<u8>&) = 0;
};
class RawReceiveChain;
struct RawCall;



inline constexpr u32 CtStrictRawWireLimit=0x4d0;



inline constexpr u32 DefaultRawWireLimit=handoff::MaxPayload;
struct RawIngressPolicy {
    u32 max_wire_bytes=DefaultRawWireLimit;
    bool reject_ct_prefix=true;
};
enum class RawIngressStatus { Ok, InvalidPolicy, InvalidBounds, OverLimit, DeniedPrefix };


RawIngressStatus CheckRawIngress(const u8*,u32 capacity,u32 reported_length,
                                const RawIngressPolicy& = {}) noexcept;




struct RawBinding {
    void* object=nullptr;
    FixedRawReceive original=nullptr;
    u64 binding_generation=0;
    std::shared_ptr<const void> owner;
    std::shared_ptr<RawWireCodec> codec;
};
class RawReceiveChain final {
public:
    explicit RawReceiveChain(RawBinding);
    handoff::Status ReplaceSession(const handoff::SessionValue&,
                                  const handoff::PeerIdentity*,u32);
    
    
    
    handoff::Status InvalidateSession(u64 expected_epoch,u64 expected_lobby);
    
    
    
    handoff::Status OpenPeer(u64 expected_epoch,u64 expected_lobby,
                            const handoff::PeerIdentity&,handoff::PeerHandle&);
    handoff::Status ClosePeer(const handoff::PeerHandle&);
    
    
    bool StopAndDrain(u32 timeout_ms);
    bool valid() const noexcept;
private:
    friend bool PublishRawChain(const std::shared_ptr<RawReceiveChain>&);
    friend RawCall* AcquireRawCall(void*,bool*,u64) noexcept;
    friend FixedRawReceive RawCallOriginal(const RawCall*) noexcept;
    friend void ReleaseRawCall(RawCall*) noexcept;
    friend u32 InspectRawCall(RawCall*,u8*,u32,u32*,u64*,u32,u32) noexcept;
    std::mutex admission_, records_;
    std::condition_variable drained_;
    RawBinding binding_;
    handoff::Registry registry_;
    handoff::SessionValue session_{};
    std::array<handoff::PeerIdentity,DEFENSE_PEERS> members_{};
    std::atomic<bool> stopped_{false};
    std::atomic<u64> membership_{1};
    handoff::Status Changed(handoff::Status);
    u32 active_=0;
};





bool PublishRawChain(const std::shared_ptr<RawReceiveChain>&);
bool StopPublishedRawChain(u32 timeout_ms);




handoff::Status InvalidatePublishedRawSession(const std::shared_ptr<RawReceiveChain>& expected,
                                            u64 expected_epoch,u64 expected_lobby);
RawCall* AcquireRawCall(void*,bool* required,u64 caller_session_tag=0) noexcept;



FixedRawReceive RawCallOriginal(const RawCall*) noexcept;
u32 RawCallDecision(const RawCall*) noexcept;
u32 InspectRawCall(RawCall*,u8*,u32,u32*,u64*,u32,u32) noexcept;
void ReleaseRawCall(RawCall*) noexcept;
}
