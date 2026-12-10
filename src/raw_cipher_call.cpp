#include "rf/raw_cipher_call.hpp"
#include "rf/raw_plain_frame.hpp"
#include "rf/owned_snapshot_registry.hpp"
#include <cstring>
#include <new>
namespace rf::wire {

std::array<u8,OriginalNonceBytes> OriginalCipherNonce(u16 sequence,u64 member) noexcept {
    std::array<u8,OriginalNonceBytes> nonce{};
    const u64 first=static_cast<u64>(sequence)<<16;
    std::memcpy(nonce.data(),&first,8);std::memcpy(nonce.data()+8,&member,8);return nonce;
}
namespace {
CipherCallStatus Transform(const OriginalCipherCall& call,const u8* input,u32 length,
        u32 capacity,const std::array<u8,OriginalNonceBytes>& nonce,std::vector<u8>& output) noexcept {
    
    if(!call.object || !call.transform)return CipherCallStatus::Unavailable;
    try {
        
        
        std::vector<u8> scratch(capacity,0);
        const std::int32_t status=call.transform(call.object,scratch.data(),capacity,input,
            static_cast<u64>(length),nonce.data(),OriginalNonceBytes);
        if(status<0)return CipherCallStatus::CipherFailure;
        output.swap(scratch);return CipherCallStatus::Ok;
    } catch(const std::bad_alloc&) {return CipherCallStatus::AllocationFailure;}
    catch(...) {return CipherCallStatus::CipherFailure;}
}
}

CipherCallStatus DecryptOriginalRange(const OriginalCipherCall& call,const u8* wire,u32 size,
        u32 session_limit,u64 scratch_limit,u64 member,std::vector<u8>& output) noexcept {
    if(!wire || size<7 || size>handoff::MaxPayload)return CipherCallStatus::InvalidBounds;
    const u32 extent=size-OriginalWirePrefixBytes;
    
    if(extent>=session_limit || extent>=scratch_limit)return CipherCallStatus::InvalidBounds;
    u16 sequence=0;std::memcpy(&sequence,wire+1,2);
    return Transform(call,wire+OriginalWirePrefixBytes,extent,extent,
        OriginalCipherNonce(sequence,member),output);
}
CipherCallStatus EncryptOriginalRange(const OriginalCipherCall& call,const u8* plain,u32 extent,
        u16 sequence,u64 member,std::vector<u8>& output) noexcept {
    OriginalPlainFrame frame{};
    if(ParseOriginalPlainFrame(plain,extent,frame)!=PlainFrameStatus::Ok ||
       extent>handoff::MaxPayload-OriginalEncryptSlack)return CipherCallStatus::InvalidBounds;
    
    
    return Transform(call,plain,extent,extent+OriginalEncryptSlack,
        OriginalCipherNonce(sequence,member),output);
}
}
