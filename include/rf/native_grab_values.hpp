#pragma once
#include "rf/core.h"
#include <array>
#include <cstring>
namespace rf {
struct LocalGrabValues {bool valid=false;u32 sid=0;std::array<float,3> position{};};
// World+0x80 holds the local actor. Transform+0x80 holds its position.

inline bool CopyLocalGrabValues(GuardedRead read,void* context,u64 cell,LocalGrabValues& out) noexcept {
    out={};if(!read || !cell)return false;
    struct Value {u64 world=0,actor=0,module=0,transform=0;u16 sid=0;std::array<float,3> xyz{};};
    auto at=[&](u64 base,u64 offset,void* value,u32 bytes) {
        constexpr u64 Limit=0x00007fffffffffffULL;
        return base>=0x10000 && base<=Limit-offset-bytes && read(context,base+offset,value,bytes)!=0;
    };
    auto observe=[&](Value& v) {
        if(!at(cell,0,&v.world,8))return false;if(!v.world)return true;
        if(!at(v.world,0x80,&v.actor,8))return false;if(!v.actor)return true;
        if(!at(v.actor,0x1f90,&v.module,8))return false;if(!v.module)return true;
        if(!at(v.module,0x68,&v.transform,8))return false;if(!v.transform)return true;
        return at(v.actor,0x78,&v.sid,2) && at(v.transform,0x80,v.xyz.data(),12);
    };
    Value a{},b{};
    if(!observe(a)||!observe(b)||a.world!=b.world||a.actor!=b.actor||a.module!=b.module||
       a.transform!=b.transform||a.sid!=b.sid||std::memcmp(a.xyz.data(),b.xyz.data(),12))return false;
    out={a.transform!=0,a.sid,a.xyz};return true;
}
}
