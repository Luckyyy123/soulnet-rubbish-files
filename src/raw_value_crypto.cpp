#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <bcrypt.h>
#include "rf/raw_value_crypto.hpp"
#include "rf/cheat_reasons.hpp"
#include "rf/raw_plain_frame.hpp"
#include "rf/defense_kernel.h"
#include "rf/owned_snapshot_registry.hpp"
#include <atomic>
#include <cstring>
#include <new>
namespace rf::wire {
namespace {
std::atomic<BCRYPT_ALG_HANDLE> provider{nullptr};
static_assert(decltype(provider)::is_always_lock_free,"Callback provider snapshot must be lock-free");
constexpr u64 DecrypterTable=0x3a85c78,AlgorithmTable=0x3a861c0,ModeTable=0x3a85fe8,KeyTable=0x3a28240;
struct KeyHandle {BCRYPT_KEY_HANDLE value=nullptr;~KeyHandle(){if(value)BCryptDestroyKey(value);}};
struct Secret {CipherValue16 bytes{};~Secret(){SecureZeroMemory(bytes.data(),bytes.size());}};
}
bool RawValueCryptoReady() noexcept {return provider.load(std::memory_order_acquire)!=nullptr;}
bool PrepareRawValueCrypto() noexcept {
    
    if(RawValueCryptoReady())return true;
    BCRYPT_ALG_HANDLE created=nullptr;
    if(BCryptOpenAlgorithmProvider(&created,BCRYPT_AES_ALGORITHM,nullptr,0)<0)return false;
    if(BCryptSetProperty(created,BCRYPT_CHAINING_MODE,reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_ECB)),sizeof(BCRYPT_CHAIN_MODE_ECB),0)<0){BCryptCloseAlgorithmProvider(created,0);return false;}
    BCRYPT_ALG_HANDLE empty=nullptr;
    if(!provider.compare_exchange_strong(empty,created,std::memory_order_release,std::memory_order_acquire))BCryptCloseAlgorithmProvider(created,0);
    
    return true;
}
bool TransformCtrnwValues(const CipherValue16& key,const CipherValue16& nonce,const u8* input,u32 length,std::vector<u8>& output) noexcept {
    const auto alg=provider.load(std::memory_order_acquire);
    if(!alg || !input || !length || length>handoff::MaxPayload)return false;
    try {
        const u32 blocks=(length+15)/16;
        const u32 first=static_cast<u32>(nonce[0])|(static_cast<u32>(nonce[1])<<8);
        if(blocks>65536u-first)return false;
        std::vector<u8> counters(static_cast<size_t>(blocks)*16),stream(counters.size()),result(length);
        for(u32 block=0;block<blocks;++block) {
            auto* at=counters.data()+static_cast<size_t>(block)*16;
            std::memcpy(at,nonce.data(),16);const u32 counter=first+block;
            at[0]=static_cast<u8>(counter);at[1]=static_cast<u8>(counter>>8);
        }
        KeyHandle owned;Secret secret;secret.bytes=key;
        if(BCryptGenerateSymmetricKey(alg,&owned.value,nullptr,0,secret.bytes.data(),16,0)<0)return false;
        ULONG written=0;
        if(BCryptEncrypt(owned.value,counters.data(),static_cast<ULONG>(counters.size()),nullptr,nullptr,0,stream.data(),static_cast<ULONG>(stream.size()),&written,0)<0 || written!=stream.size())return false;
        for(u32 i=0;i<length;++i)result[i]=input[i]^stream[i];
        SecureZeroMemory(stream.data(),stream.size());output.swap(result);return true;
    } catch(const std::bad_alloc&) {return false;}
}
bool CopyCurrentCipherKey(GuardedRead read,void* context,u64 base,void* object,CipherValue16& output) noexcept {
    output={};if(!read || !base || !object)return false;
    const u64 address=reinterpret_cast<u64>(object);
    auto word=[&](u64 at,u64& value){return at>=0x10000 && at<=0x00007fffffffffffULL-8 && read(context,at,&value,8)!=0;};
    u64 vt=0,algorithm=0,mode=0,key=0,bytes=0,key_length=0;
    if(!word(address,vt) || vt!=base+DecrypterTable || !word(address+8,algorithm) || !word(algorithm,vt) || vt!=base+AlgorithmTable ||
       !word(algorithm+16,mode) || !word(mode,vt) || vt!=base+ModeTable || !word(algorithm+8,key) || !word(key,vt) || vt!=base+KeyTable ||
       !word(key+8,bytes) || !word(key+16,key_length) || key_length!=16 || bytes<0x10000 || bytes>0x00007fffffffffffULL-16)return false;
    Secret copied;if(!read(context,bytes,copied.bytes.data(),16))return false;
    
    u64 again=0;Secret second;
    if(!word(address+8,again) || again!=algorithm || !word(algorithm+8,again) || again!=key || !word(algorithm+16,again) || again!=mode ||
       !word(key+8,again) || again!=bytes || !word(key+16,again) || again!=16 || !read(context,bytes,second.bytes.data(),16) || second.bytes!=copied.bytes)return false;
    output=copied.bytes;return true;
}
bool DecodeRawCipherValues(const CipherValue16& key,const CipherValue16& nonce,const u8* input,u32 size,
        const std::array<u32,256>& table,std::vector<u8>& plain) noexcept {
    plain.clear();
    if(!TransformCtrnwValues(key,nonce,input,size,plain))return false;
    OriginalPlainFrame frame{};u32 crc=0;
    if(ParseOriginalPlainFrame(plain.data(),size,frame)!=PlainFrameStatus::Ok ||
       OriginalFrameChecksum(plain.data()+4,size-4,table,crc)!=PlainFrameStatus::Ok || crc!=frame.checksum) {
        plain.clear();return false;
    }
    return true;
}
RawValueDecision InspectDecodedRawValues(const CipherValue16& key,const CipherValue16& nonce,std::vector<u8>& plain,
        const std::array<u32,256>& table,std::vector<u8>& staged_wire,ConnectionState* peer,
        const BsDefenseFacts* facts,u64 facts_messages,u32 additional_facts_message,rf::CheatReasonTrace* reasons) noexcept {
    staged_wire.clear();
    if(reasons)*reasons={};
    try {
        if(plain.size()>handoff::MaxPayload)return RawValueDecision::Unavailable;
        const auto size=static_cast<u32>(plain.size());
        OriginalPlainFrame frame{};
        if(ParseOriginalPlainFrame(plain.data(),size,frame)!=PlainFrameStatus::Ok)return RawValueDecision::Unavailable;
        u32 crc=0;
        
        if(OriginalFrameChecksum(plain.data()+4,size-4,table,crc)!=PlainFrameStatus::Ok || crc!=frame.checksum)return RawValueDecision::Unavailable;
        
        
        const auto* selected_facts=facts_messages==~u64{0} ||
            frame.message==additional_facts_message ||
            (frame.message<64 && (facts_messages&(u64{1}<<frame.message)))?facts:nullptr;
        const int decision=rf::InspectDefensePayloadExplained(peer,frame.message,plain.data()+OriginalPlainHeaderBytes,frame.payload_size,selected_facts,reasons);
        if(decision==BS_DROP || decision==BS_ERROR)return RawValueDecision::Drop;
        if(decision==BS_UNCOVERED)return RawValueDecision::Uncovered;
        if(decision!=BS_MODIFY)return RawValueDecision::Pass;
        if(OriginalFrameChecksum(plain.data()+4,size-4,table,crc)!=PlainFrameStatus::Ok)return RawValueDecision::Unavailable;
        std::memcpy(plain.data(),&crc,4);
        if(!TransformCtrnwValues(key,nonce,plain.data(),size,staged_wire))return RawValueDecision::Unavailable;
        return RawValueDecision::Rewrite;
    } catch(const std::bad_alloc&) {return RawValueDecision::Unavailable;}
}

RawValueDecision InspectRawCipherValues(const CipherValue16& key,const CipherValue16& nonce,
        const u8* input,u32 size,const std::array<u32,256>& table,std::vector<u8>& staged_wire,
        ConnectionState* peer,const BsDefenseFacts* facts,u64 facts_messages) noexcept {
    std::vector<u8> plain;staged_wire.clear();
    if(!DecodeRawCipherValues(key,nonce,input,size,table,plain))return RawValueDecision::Unavailable;
    return InspectDecodedRawValues(key,nonce,plain,table,staged_wire,peer,facts,facts_messages);
}
}
