#pragma once
#include "rf/rf_spell_bullet.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstring>

namespace rf::rf {


using Address=std::uintptr_t;
inline Address CurrentRepositorySlot() noexcept {
    static const auto image=reinterpret_cast<Address>(GetModuleHandleW(L"DarkSoulsIII.exe"));
    return image ? image+0x4798108 : 0;
}
template<class T> bool Copy(Address address,T& out) noexcept {
    if(address<0x10000 || address>0x00007fffffffffffULL-sizeof(T))return false;
    __try { std::memcpy(&out,reinterpret_cast<const void*>(address),sizeof(T));return true; }
    __except(GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION || GetExceptionCode()==EXCEPTION_IN_PAGE_ERROR
             ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH){return false;}
}
enum class Lookup { Unavailable, Missing, Found };
struct ParamSlice { Address address{}; unsigned remaining{}; };
inline Lookup FindLoadedRow(Address repository,unsigned category,int id,ParamSlice& row,
                            unsigned expected_width=0) noexcept {
    unsigned banks=0,size=0; Address holder=0,file=0,table=0;
    const auto bucket=repository+category*0x48;
    if(!Copy(bucket+0x68,banks) || banks==0 || banks>8 ||
       !Copy(bucket+0x70,holder) || !holder || !Copy(holder+0x68,file) || !file ||
       !Copy(file+0x68,table) || table<0x10010 || !Copy(table-0x10,size) ||
       size<0x40 || size>0x7ffffff0)return Lookup::Unavailable;
    unsigned short count=0;
    if(!Copy(table+0xa,count) || !count)return Lookup::Unavailable;
    
    
    struct Entry {unsigned key;int ordinal;};
    const Address index=table+((size+15u)&~15u);
    int low=0,high=count-1;
    while(low<=high){
        const int mid=low+(high-low)/2;Entry entry{};
        if(!Copy(index+sizeof(Entry)*mid,entry))return Lookup::Unavailable;
        if(entry.key<static_cast<unsigned>(id)){low=mid+1;continue;}
        if(entry.key>static_cast<unsigned>(id)){high=mid-1;continue;}
        if(entry.ordinal<0 || entry.ordinal>=count)return Lookup::Unavailable;
        unsigned char version=0,flags=0;
        if(!Copy(table+0x2d,version) || !Copy(table+0x2e,flags))return Lookup::Unavailable;
        const unsigned layout=version&0x7f;
        const bool wide=(layout==4 || (layout==5 && (version&0x80))) && (flags&2);
        if(layout<2 || layout>5)return Lookup::Unavailable;
        const unsigned field=(wide?0x48u:layout==2?0x34u:0x44u)+(wide?24u:12u)*entry.ordinal;
        Address offset=0;unsigned narrow=0;
        if(field>size-(wide?8u:4u))return Lookup::Unavailable;
        if(wide){if(!Copy(table+field,offset))return Lookup::Unavailable;}
        else {if(!Copy(table+field,narrow))return Lookup::Unavailable;offset=narrow;}
        if(offset<0x30 || offset>=size)return Lookup::Unavailable;
        if(expected_width){
            
            
            int directory_id=0;
            if(!Copy(table+field-(wide?8u:4u),directory_id) || directory_id!=id)return Lookup::Unavailable;
            Address end=0;
            if(entry.ordinal+1<count){
                const unsigned next=field+(wide?24u:12u);
                if(next>size-(wide?8u:4u))return Lookup::Unavailable;
                if(wide){if(!Copy(table+next,end))return Lookup::Unavailable;}
                else {if(!Copy(table+next,narrow))return Lookup::Unavailable;end=narrow;}
            }else{
                if(!Copy(table,narrow))return Lookup::Unavailable;
                end=narrow;
            }
            if(end>size || end!=offset+expected_width)return Lookup::Unavailable;
            row={table+offset,expected_width};
            return Lookup::Found;
        }
        row={table+offset,size-static_cast<unsigned>(offset)};
        return Lookup::Found;
    }
    return Lookup::Missing;
}
inline bool LoadedMismatch(Address slot,int bullet,int spell) noexcept {
    Address repo=0;
    if(!Copy(slot,repo) || !repo)return false;
    ParamSlice b{},a{},m{};int attack=0;
    if(FindLoadedRow(repo,11,bullet,b)!=Lookup::Found || b.remaining<sizeof(attack) ||
       !Copy(b.address,attack))return false;
    const auto attack_row=FindLoadedRow(repo,8,attack,a);
    if(attack_row==Lookup::Unavailable)return false;
    if(attack_row==Lookup::Missing)return true;
    const auto magic=FindLoadedRow(repo,14,spell,m);
    if(magic==Lookup::Unavailable)return false;
    std::array<std::int32_t,4> refs{};
    if(magic==Lookup::Found && (m.remaining<0x64+sizeof(refs) || !Copy(m.address+0x64,refs)))return false;
    return RejectSpellBullet(bullet,true,true,magic==Lookup::Found?&refs:nullptr);
}
}
