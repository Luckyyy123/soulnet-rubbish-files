#include "rf/raw_frame_pipeline.hpp"
#include <cstring>
#include <new>
namespace rf::wire {
void OriginalFrameTransaction::Reset() noexcept {
    valid_=false;message_=0;member_=0;wire_.clear();plain_.clear();
}

FramePipelineStatus OriginalFrameTransaction::Decode(const OriginalCipherCall& cipher,
        const u8* wire,u32 size,u32 session_limit,u64 scratch_limit,u64 member) noexcept {
    
    Reset();
    
    if(!wire || size<OriginalWirePrefixBytes+OriginalPlainHeaderBytes)
        return FramePipelineStatus::InvalidFrame;
    try {
        std::vector<u8> plain;
        const auto status=DecryptOriginalRange(cipher,wire,size,session_limit,scratch_limit,member,plain);
        
        if(status==CipherCallStatus::AllocationFailure)return FramePipelineStatus::AllocationFailure;
        if(status==CipherCallStatus::InvalidBounds)return FramePipelineStatus::InvalidFrame;
        if(status!=CipherCallStatus::Ok)return FramePipelineStatus::CipherFailure;
        OriginalPlainFrame frame{};
        if(ParseOriginalPlainFrame(plain.data(),static_cast<u32>(plain.size()),frame)!=PlainFrameStatus::Ok)
            return FramePipelineStatus::InvalidFrame;
        std::vector<u8> original(wire,wire+size);
        message_=frame.message;member_=member;wire_.swap(original);plain_.swap(plain);valid_=true;
        return FramePipelineStatus::Ok;
    } catch(const std::bad_alloc&) {return FramePipelineStatus::AllocationFailure;}
}

FramePipelineStatus OriginalFrameTransaction::Reencode(const OriginalCipherCall& cipher,
        const u8* replacement,u32 size,const std::array<u32,256>& table,std::vector<u8>& output) const noexcept {
    if(!valid_)return FramePipelineStatus::NotDecoded;
    try {
        std::vector<u8> plain;
        const auto rebuilt=RebuildOriginalPlainFrame(plain_.data(),static_cast<u32>(plain_.size()),replacement,size,table,plain);
        if(rebuilt==PlainFrameStatus::AllocationFailure)return FramePipelineStatus::AllocationFailure;
        if(rebuilt!=PlainFrameStatus::Ok)return FramePipelineStatus::InvalidFrame;
        u16 sequence=0;std::memcpy(&sequence,wire_.data()+1,2);
        std::vector<u8> encoded;
        const auto status=EncryptOriginalRange(cipher,plain.data(),static_cast<u32>(plain.size()),sequence,member_,encoded);
        
        if(status==CipherCallStatus::AllocationFailure)return FramePipelineStatus::AllocationFailure;
        if(status!=CipherCallStatus::Ok)return FramePipelineStatus::CipherFailure;
        std::vector<u8> result=wire_;
        
        
        std::memcpy(result.data()+OriginalWirePrefixBytes,encoded.data(),plain_.size());
        output.swap(result);return FramePipelineStatus::Ok;
    } catch(const std::bad_alloc&) {return FramePipelineStatus::AllocationFailure;}
}
}
