#pragma once
#include "rf/core.h"

namespace rf {
using NativeVirtualCheck = bool (*)(u64 table_address,u64 slot_address,u64 target) noexcept;

inline bool ReadNativeVirtualTarget(GuardedRead read,NativeVirtualCheck check,
        const void* object,u64 offset,u64& target,u64* borrowed_table=nullptr) noexcept {
    constexpr u64 limit=0x00007fffffffffffULL;
    const auto address=reinterpret_cast<u64>(object);
    u64 table=0,value=0;
    target=0;
    if(!read || address<0x10000 || address>limit-7 || offset>limit-7 ||
       !read(nullptr,address,&table,8) || table<0x10000 || table>limit-offset-7 ||
       (borrowed_table && *borrowed_table && *borrowed_table!=table) ||
       !read(nullptr,table+offset,&value,8) || value<0x10000 || value>limit)return false;
    if(check){
        u64 current_table=0,current_target=0;
        if(!check(table,table+offset,value) ||
           !read(nullptr,address,&current_table,8) || current_table!=table ||
           !read(nullptr,table+offset,&current_target,8) || current_target!=value)return false;
    }
    if(borrowed_table)*borrowed_table=table;
    target=value;return true;
}
}
