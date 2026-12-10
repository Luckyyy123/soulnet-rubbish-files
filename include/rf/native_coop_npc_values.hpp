#pragma once
#include "rf/core.h"
#include <array>
namespace rf {
// Context+0x18 points to the MenuMan slot.

enum class NativeCoopNpcMatch { Unavailable, Empty, Match, Mismatch };
inline NativeCoopNpcMatch CopyNativeCoopNpcMatch(GuardedRead read,void* context,u64 cell,u32 target_type) noexcept {
    constexpr u64 AddressLimit=0x00007fffffffffffULL;
    constexpr u64 FirstTypeOffset=0x1afc,EntryStride=0x98;
    constexpr u32 EntryCount=3;
    auto at=[&](u64 base,u64 offset,void* value,u32 bytes) {
        return read && base>=0x10000 && offset<=AddressLimit && base<=AddressLimit-offset &&
            base+offset<=AddressLimit-bytes && read(context,base+offset,value,bytes)!=0;
    };
    u64 object=0,after=0;
    if(!at(cell,0,&object,8))return NativeCoopNpcMatch::Unavailable;
    if(!object) {
        
        if(!at(cell,0,&after,8) || after)return NativeCoopNpcMatch::Unavailable;
        return NativeCoopNpcMatch::Empty;
    }
    std::array<u32,EntryCount> first{},second{};
    for(u32 i=0;i<EntryCount;++i)
        if(!at(object,FirstTypeOffset+static_cast<u64>(i)*EntryStride,&first[i],4))return NativeCoopNpcMatch::Unavailable;
    for(u32 i=0;i<EntryCount;++i)
        if(!at(object,FirstTypeOffset+static_cast<u64>(i)*EntryStride,&second[i],4) || second[i]!=first[i])return NativeCoopNpcMatch::Unavailable;
    if(!at(cell,0,&after,8) || after!=object)return NativeCoopNpcMatch::Unavailable;
    for(auto type:first)if(type==target_type)return NativeCoopNpcMatch::Match;
    return NativeCoopNpcMatch::Mismatch;
}
} 
