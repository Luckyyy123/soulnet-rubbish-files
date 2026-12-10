#pragma once
#include <Windows.h>
#include "rf/native_virtual_call.hpp"
#include <cstring>

namespace rf::native_guard {
inline bool readable_data_page(DWORD protect) noexcept {
    return !(protect&PAGE_GUARD) && ((protect&0xff)==PAGE_READONLY ||
        (protect&0xff)==PAGE_READWRITE || (protect&0xff)==PAGE_WRITECOPY);
}
inline bool query_native_range(u64 address,u32 size,MEMORY_BASIC_INFORMATION& region) noexcept {
    if(address<0x10000 || !size ||
       !VirtualQuery(reinterpret_cast<const void*>(address),&region,sizeof(region)) ||
       region.State!=MEM_COMMIT || (region.Protect&PAGE_GUARD))return false;
    const auto base=reinterpret_cast<u64>(region.BaseAddress);
    return address>=base && address-base<region.RegionSize &&
        size<=region.RegionSize-(address-base);
}
inline bool image_slot_in(u64 slot,HMODULE module) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    return module && query_native_range(slot,8,region) && region.Type==MEM_IMAGE &&
        region.AllocationBase==module && (region.Protect&0xff)==PAGE_READONLY;
}
inline bool image_code_in(u64 target,HMODULE module) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    if(!module || !query_native_range(target,1,region) || region.Type!=MEM_IMAGE ||
       region.AllocationBase!=module)return false;
    const auto protect=region.Protect&0xff;
    return protect==PAGE_EXECUTE || protect==PAGE_EXECUTE_READ;
}
inline bool image_table_slot_in(u64 table,u64 slot,HMODULE module) noexcept {
    return image_slot_in(table,module) && (table==slot || image_slot_in(slot,module));
}
inline bool game_virtual_check(u64 table,u64 slot,u64 target) noexcept {
    const auto module=GetModuleHandleW(nullptr);
    return image_table_slot_in(table,slot,module) && image_code_in(target,module);
}
inline bool steam_virtual_check(u64 table,u64 slot,u64 target) noexcept {
    const auto client=GetModuleHandleW(L"steamclient64.dll");
    const auto api=GetModuleHandleW(L"steam_api64.dll");
    return (image_table_slot_in(table,slot,client) || image_table_slot_in(table,slot,api)) &&
        (image_code_in(target,client) || image_code_in(target,api));
}
inline FARPROC steam_export_address(HMODULE module,const char* name) noexcept {
    if(!module)return nullptr;
    const auto address=GetProcAddress(module,name);
    return image_code_in(reinterpret_cast<u64>(address),module)?address:nullptr;
}
template<class Function>
Function steam_export(HMODULE module,const char* name) noexcept {
    const auto address=steam_export_address(module,name);
    Function function=nullptr;
    static_assert(sizeof(function)==sizeof(address));
    std::memcpy(&function,&address,sizeof(function));
    return function;
}

inline int read_current(void*,u64 address,void* out,u32 size) noexcept {
    SIZE_T read=0;
    return address && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),out,size,&read) && read==size;
}

template<class Function>
Function steam_method(const void* object,u64 offset,u64* borrowed_table=nullptr) noexcept {
    u64 target=0;
    return ReadNativeVirtualTarget(&read_current,&steam_virtual_check,object,offset,target,borrowed_table)
        ? reinterpret_cast<Function>(target) : nullptr;
}
}
