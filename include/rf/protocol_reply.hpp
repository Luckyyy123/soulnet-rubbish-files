#pragma once
#include "rf/core.h"
#include <cstring>

namespace rf {
inline constexpr u32 ProtocolRequestMessage=0x48,ProtocolReplyMessage=0x49;
inline constexpr u32 ProtocolRequestBytes=12,ProtocolReplyBytes=4,ProtocolRequestMarker=0x584e4b59;
struct ProtocolRequestDecision { bool drop=false,reply=false; };

inline ProtocolRequestDecision EvaluateProtocolRequest(const u8* bytes,u32 length,u32 flags,
        bool block_alts,bool block_global) noexcept {
    if(length!=ProtocolRequestBytes || !bytes)return {true,false};
    u32 marker=0;std::memcpy(&marker,bytes,sizeof(marker));
    if(marker==ProtocolRequestMarker)return {};
    const bool blocked=(block_alts && (flags&0x8000)) || (block_global && (flags&0x10000));
    return {blocked,blocked};
}
using OriginalProtocolSend=bool (*)(void*,void*,u32,const void*,u32);


inline ProtocolRequestDecision EvaluateConsumedProtocolRequest(const u8* bytes,u32 length,u32 flags,
        bool block_alts,bool block_global) noexcept {
    if(flags&0x4000u)return {true,false};
    return EvaluateProtocolRequest(bytes,length,flags,block_alts,block_global);
}
struct OriginalProtocolReplyProvider {
    GuardedRead read=nullptr;
    void* read_context=nullptr;
    
    u64 manager_cell=0,sender_cell=0;
    OriginalProtocolSend send=nullptr;
};
enum class ProtocolReplyAttempt { NotRequested,Unavailable,PeerAbsent,CalledFalse,CalledTrue };


inline ProtocolReplyAttempt SendProtocolReplyToCurrentPeer(void* manager,void* identity,OriginalProtocolSend send) {
    if(!manager || !identity || !send)return ProtocolReplyAttempt::Unavailable;
    u32 value=1;const u32* pointer_cell=&value;
    
    const bool result=send(manager,identity,ProtocolReplyMessage,&pointer_cell,ProtocolReplyBytes);
    return result?ProtocolReplyAttempt::CalledTrue:ProtocolReplyAttempt::CalledFalse;
}






inline ProtocolReplyAttempt SendOriginalProtocolReply(const ProtocolRequestDecision& decision,u64 identity,
        const OriginalProtocolReplyProvider& provider) {
    if(!decision.reply)return ProtocolReplyAttempt::NotRequested;
    if(!identity || !provider.read || !provider.send)return ProtocolReplyAttempt::Unavailable;
    constexpr u64 Limit=0x00007fffffffffffULL,PeerStride=0x40;
    auto word=[&](u64 at,u64& value) {
        return at>=0x10000 && at<=Limit-sizeof(value) && provider.read(provider.read_context,at,&value,sizeof(value))!=0;
    };
    u64 manager=0,sender=0,session=0,begin=0,end=0;
    if(!word(provider.manager_cell,manager) || manager<0x10000 || manager>Limit-0x150 ||
       !word(provider.sender_cell,sender) || sender<0x10000 || sender>Limit ||
       !word(manager+0x18,session) || !session || !word(manager+0x140,begin) ||
       !word(manager+0x148,end) || end<begin || (end-begin)%PeerStride ||
       (end-begin)/PeerStride>DEFENSE_PEERS || (begin!=end && (begin<0x10000 || end>Limit)))
        return ProtocolReplyAttempt::Unavailable;
    for(u64 entry=begin;entry!=end;entry+=PeerStride) {
        u64 object=0,backing=0,sid=0;
        if(!word(entry,object) || object>Limit-0x20 || !word(object+0x18,backing) ||
           backing>Limit-0x50 || !word(backing+0x48,sid))return ProtocolReplyAttempt::Unavailable;
        if(sid!=identity)continue;
        u32 local_value=1;
        const u32* pointer_cell=&local_value;
        
        
        
        const bool result=provider.send(reinterpret_cast<void*>(sender),reinterpret_cast<void*>(entry),
            ProtocolReplyMessage,&pointer_cell,ProtocolReplyBytes);
        
        return result?ProtocolReplyAttempt::CalledTrue:ProtocolReplyAttempt::CalledFalse;
    }
    return ProtocolReplyAttempt::PeerAbsent;
}
}
