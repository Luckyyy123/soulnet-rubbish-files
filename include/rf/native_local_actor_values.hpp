#pragma once
#include "rf/core.h"
namespace rf {


inline bool CopyEventSessionType(GuardedRead read,void* context,u64 cell,u32& out) noexcept {
    out=0;if(!read || !cell)return false;
    struct Value {u64 manager=0,data=0;u8 type=0;};
    auto at=[&](u64 base,u64 offset,void* value,u32 count) {
        constexpr u64 Limit=0x00007fffffffffffULL;
        return base>=0x10000 && base<=Limit-offset-count && read(context,base+offset,value,count)!=0;
    };
    auto observe=[&](Value& value) {
        if(!at(cell,0,&value.manager,8))return false;
        if(!value.manager)return true;
        if(!at(value.manager,0x10,&value.data,8))return false;
        return !value.data || at(value.data,0xfc,&value.type,1);
    };
    Value a{},b{};
    if(!observe(a)||!observe(b)||a.manager!=b.manager||a.data!=b.data||a.type!=b.type)return false;
    out=a.type;return true;
}
struct LocalOnlineValue {bool valid=false;u32 id=0;};
// Dependencies+0x10 points to the GameDataMan slot.

inline bool CopyLocalOnlineValue(GuardedRead read,void* context,u64 cell,LocalOnlineValue& out) noexcept {
    out={};if(!read || !cell)return false;
    struct Value {u64 manager=0,data=0;u32 id=0;};
    auto at=[&](u64 base,u64 offset,void* value,u32 count) {
        constexpr u64 Limit=0x00007fffffffffffULL;
        return base>=0x10000 && base<=Limit-offset-count && read(context,base+offset,value,count)!=0;
    };
    auto observe=[&](Value& value) {
        if(!at(cell,0,&value.manager,8))return false;
        if(!value.manager)return true;
        if(!at(value.manager,0x10,&value.data,8))return false;
        return !value.data || at(value.data,0x10,&value.id,4);
    };
    Value first{},second{};
    if(!observe(first) || !observe(second) || first.manager!=second.manager || first.data!=second.data || first.id!=second.id)return false;
    out={first.data!=0,first.id};return true;
}
struct LocalActorValues {bool valid=false;u32 sid=0,area=0;};
// Actor+0x78 is the local SteamID. Actor+0x1fe3 is the area byte.

inline bool CopyLocalActorValues(GuardedRead read,void* context,u64 world_cell,bool need_sid,
        bool need_area,LocalActorValues& out) noexcept {
    out={};if(!read || !world_cell)return false;
    constexpr u64 Limit=0x00007fffffffffffULL;
    struct Value {u64 world=0,actor=0;u16 sid=0;u8 area=0;};
    auto at=[&](u64 base,u64 offset,void* value,u32 count) {
        return base>=0x10000 && offset<=Limit && base<=Limit-offset && base+offset<=Limit-count &&
            read(context,base+offset,value,count)!=0;
    };
    auto observe=[&](Value& value) {
        if(!at(world_cell,0,&value.world,8))return false;
        if(!value.world)return true;
        if(!at(value.world,0x80,&value.actor,8))return false;
        if(!value.actor)return true;
        return (!need_sid || at(value.actor,0x78,&value.sid,2)) &&
            (!need_area || at(value.actor,0x1fe3,&value.area,1));
    };
    Value first{},second{};
    if(!observe(first) || !observe(second) || first.world!=second.world || first.actor!=second.actor ||
       first.sid!=second.sid || first.area!=second.area)return false;
    out={first.actor!=0,first.sid,first.area};return true;
}
}
