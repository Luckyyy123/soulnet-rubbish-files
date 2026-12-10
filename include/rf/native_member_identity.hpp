#pragma once
#include "rf/native_virtual_call.hpp"
#include <limits>
namespace rf {

struct NativeMemberIdentityMethods {
    void* (*acquire)(void*,void**)=nullptr;
    void (*release)(void**)=nullptr;
    u64 (*scalar)(void*)=nullptr;
    void (*enter)(void*,u32)=nullptr;
    void (*leave)(void*)=nullptr;
    GuardedRead read=nullptr;
    u64 lock_vtable=0,backing_vtable=0,expected_type_slot=0,image_base=0,image_size=0;
    NativeVirtualCheck game_check=nullptr,steam_check=nullptr;
};
inline bool CheckNativeIdentityLock(const NativeMemberIdentityMethods& m,void* lock) noexcept {
    u64 table=0;
    if(!lock || !m.read || !m.enter || !m.leave ||
       !m.read(nullptr,reinterpret_cast<u64>(lock),&table,8) || !table || table!=m.lock_vtable)return false;
    return true;
}


struct NativeMemberIdentityLease {
    void* reference=nullptr;
    u64 identity=0;
    void (*release)(void**)=nullptr;
};
inline void ReleaseNativeMemberIdentityLease(NativeMemberIdentityLease& lease) {
    void* reference=lease.reference;const auto release=lease.release;
    lease={}; 
    if(reference && release)release(&reference);
}














inline bool CopyRetainedNativeMemberIdentity(const NativeMemberIdentityMethods& m,void* wrapper,u64& out,NativeMemberIdentityLease* lease=nullptr) {
    out=0;
    if(lease && lease->reference)return false; 
    if(lease)*lease={};
    if(!wrapper || !m.acquire || !m.release || !m.scalar || !m.enter || !m.leave || !m.read)return false;
    const auto maximum=(std::numeric_limits<u64>::max)();
    const auto address=reinterpret_cast<u64>(wrapper);
    if(address>maximum-8 || !CheckNativeIdentityLock(m,reinterpret_cast<void*>(address+8)))return false;
    void* reference=nullptr;bool entered=false,supported=false;u64 value=0;
    __try {
        __try {
            m.enter(static_cast<u8*>(wrapper)+8,0xffffffffu);entered=true;
            u64 backing=0,table=0,query=0,expected=0;
            if(m.read(nullptr,address,&backing,8) && backing && m.read(nullptr,backing,&table,8)) {
                
                supported=m.backing_vtable && table==m.backing_vtable;
                if(!supported && table<=maximum-0x10 &&
                   m.read(nullptr,table+0x10,&query,8) && query>=m.image_base &&
                   query-m.image_base<m.image_size &&
                   m.read(nullptr,m.expected_type_slot,&expected,8) && expected) {
                
                const auto get_type=reinterpret_cast<u64(*)(void*)>(query);
                u64 type=get_type(reinterpret_cast<void*>(backing));
                for(u32 depth=0;type && depth<64;++depth) {
                    if(type==expected){supported=true;break;}
                    if(type>maximum-8 || !m.read(nullptr,type+8,&type,8))break;
                }
                }
                
                if(supported)m.acquire(wrapper,&reference);
            }
        } __finally {if(entered)m.leave(static_cast<u8*>(wrapper)+8);}
        // Retain the identity object across the read of backing+0x18.
        if(reference)value=m.scalar(reference);
        if(lease && supported && value) {
            lease->reference=reference;lease->identity=value;lease->release=m.release;
            reference=nullptr; 
        }
    } __finally {if(reference)m.release(&reference);}
    out=value;return supported && value!=0;
}


inline bool MatchesNativeMemberIdentityLease(const NativeMemberIdentityMethods& methods,void* wrapper,
        const NativeMemberIdentityLease& expected) {
    if(!expected.reference || !expected.identity || !expected.release)return false;
    NativeMemberIdentityLease current{};u64 identity=0;bool matches=false;
    __try {
        __try {
            matches=CopyRetainedNativeMemberIdentity(methods,wrapper,identity,&current) &&
                current.reference==expected.reference && identity==expected.identity;
        } __finally {ReleaseNativeMemberIdentityLease(current);}
    } __except(1) {matches=false;}
    return matches;
}
}
