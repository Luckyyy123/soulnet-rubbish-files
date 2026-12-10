#pragma once
#include "rf/raw_cipher_call.hpp"
#include "rf/raw_plain_frame.hpp"
namespace rf::wire {
enum class FramePipelineStatus { Ok, InvalidFrame, CipherFailure, AllocationFailure, NotDecoded };





class OriginalFrameTransaction final {
public:
    FramePipelineStatus Decode(const OriginalCipherCall&,const u8*,u32,u32,u64,u64) noexcept;
    FramePipelineStatus Reencode(const OriginalCipherCall&,const u8*,u32,
        const std::array<u32,256>&,std::vector<u8>&) const noexcept;
    bool decoded() const noexcept { return valid_; }
    u32 message() const noexcept { return message_; }
    const u8* payload() const noexcept { return valid_ ? plain_.data()+OriginalPlainHeaderBytes : nullptr; }
    u32 payload_size() const noexcept { return valid_ ? static_cast<u32>(plain_.size())-OriginalPlainHeaderBytes : 0; }
private:
    void Reset() noexcept;
    bool valid_=false;
    u32 message_=0;
    u64 member_=0;
    std::vector<u8> wire_,plain_;
};
}
