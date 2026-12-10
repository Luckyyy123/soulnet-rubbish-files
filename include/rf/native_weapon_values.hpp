#pragma once
#include "rf/core.h"
#include <array>
#include <cstdint>
#include <cstring>
namespace rf {





inline bool CopyWeaponUpgradeValues(GuardedRead read,void* context,u64 cell,const u8* packet,u32 length,
        EquipmentEnvironment& output,u8* observed_slots=nullptr) noexcept {
    if(observed_slots)*observed_slots=0;
    if(!read || !packet || length!=0x90)return false;
    struct Word {u64 address=0,value=0;u32 bytes=0;};
    struct Observation {
        std::array<Word,128> words{};u32 count=0;u64 manager=0;
        std::array<u64,2> tables{};std::array<bool,2> seen{};u8 valid=0,upgrade=0;
    };
    auto query=[&](int id,Observation& o) {
        if(id<0)return true;
        auto at=[&](u64 base,u64 offset,void* value,u32 bytes) {
            constexpr u64 Limit=0x00007fffffffffffULL;
            if(base<0x10000 || offset>Limit || base>Limit-offset || base+offset>Limit-bytes ||
               bytes>8 || o.count==o.words.size())return false;
            u64 copied=0;if(!read(context,base+offset,&copied,bytes))return false;
            o.words[o.count++]={base+offset,copied,bytes};std::memcpy(value,&copied,bytes);return true;
        };
        if(!at(cell,0,&o.manager,8) || !o.manager)return false;
        auto row=[&](u32 kind,u32 key,u32 field_extent,u64& result) {
            result=0;const u32 slot=kind==0?0:1;u32 resources=0;u64 object=0,owner=0,table=0;
            o.seen[slot]=true;
            if(!at(o.manager,0x68+kind*0x48,&resources,4) || resources>8)return false;
            if(!resources)return true;
            if(!at(o.manager,0x70+kind*0x48,&object,8))return false;
            if(!object)return true;
            if(!at(object,0x68,&owner,8) || !owner || !at(owner,0x68,&table,8) || !table)return false;
            o.tables[slot]=table;
            int size=0;u16 rows=0;u8 format=0,flags=0;
            if(table<0x10010 || !at(table-16,0,&size,4) || size<0x40 || size>0x1000000 ||
               !at(table,0xa,&rows,2) || !at(table,0x2d,&format,1) || !at(table,0x2e,&flags,1))return false;
            const u64 index=(static_cast<u64>(size)+15)&~u64{15};
            int low=0,high=static_cast<int>(rows)-1;
            while(low<=high) {
                const int mid=low+(high-low)/2;u32 found=0;
                if(!at(table,index+static_cast<u64>(mid)*8,&found,4))return false;
                if(found<key){low=mid+1;continue;}if(found>key){high=mid-1;continue;}
                int entry=-1;if(!at(table,index+static_cast<u64>(mid)*8+4,&entry,4))return false;
                if(entry<0)return true;if(entry>=rows)return false;
                u64 relative=0;const u8 type=format&0x7f;
                if(type==2) {
                    const u64 off=0x34+static_cast<u64>(entry)*12;
                    if(off>static_cast<u64>(size)-4)return false;
                    u32 v=0;if(!at(table,off,&v,4))return false;relative=v;
                } else if(type==3 || type==4 || type==5) {
                    const bool wide=(type==4 || (type==5 && (format&0x80))) && (flags&2);
                    if(wide) {
                        const u64 off=(static_cast<u64>(entry)+3)*24;if(off>static_cast<u64>(size)-8)return false;
                        if(!at(table,off,&relative,8))return false;
                    } else {
                        const u64 off=0x44+static_cast<u64>(entry)*12;if(off>static_cast<u64>(size)-4)return false;
                        u32 v=0;if(!at(table,off,&v,4))return false;relative=v;
                    }
                } else return false;
                if(relative<0x30 || relative>static_cast<u64>(size) || field_extent>static_cast<u64>(size)-relative)return false;
                result=table+relative;return true;
            }
            return true; 
        };
        const int base=(id/100)*100;u64 weapon=0,reinforce=0;
        if(!row(0,static_cast<u32>(base),0xd8,weapon))return false;
        if(weapon) {
            std::int16_t base_reinforce=0;if(!at(weapon,0xd6,&base_reinforce,2))return false;
            const int reinforce_id=base_reinforce+(id-base);
            if(reinforce_id>=0) {
                if(!row(4,static_cast<u32>(reinforce_id),0x58,reinforce))return false;
                if(reinforce) {if(!at(reinforce,0x57,&o.upgrade,1))return false;o.valid=1;}
            }
        }
        u64 again=0;return at(cell,0,&again,8) && again==o.manager;
    };
    EquipmentEnvironment staged=output;std::memset(staged.weapon_valid,0,6);std::memset(staged.weapon_upgrade,0,6);
    u64 manager=0;std::array<u64,2> tables{};std::array<bool,2> seen{};
    bool complete=true;u8 observed=0;
    for(u32 i=0;i<6;++i) {
        int id=0;std::memcpy(&id,packet+12+i*4,4);Observation a{},b{};
        const bool first=query(id,a);
        const bool second=(first || observed_slots) && query(id,b);
        
        for(const auto* observed_value : {&a,&b}) {
            if(observed_value->manager) {
                if(manager && manager!=observed_value->manager)return false;
                manager=observed_value->manager;
            }
            for(u32 k=0;k<2;++k)if(observed_value->tables[k]) {
                if(seen[k] && tables[k]!=observed_value->tables[k])return false;
                seen[k]=true;tables[k]=observed_value->tables[k];
            }
        }
        bool matched=first && second && a.count==b.count;
        if(matched)for(u32 j=0;j<a.count;++j)
            if(a.words[j].address!=b.words[j].address || a.words[j].value!=b.words[j].value || a.words[j].bytes!=b.words[j].bytes){matched=false;break;}
        if(!matched) {
            if(!observed_slots)return false; 
            complete=false;continue;         
        }
        if(a.manager) {if(manager && manager!=a.manager)return false;manager=a.manager;}
        for(u32 k=0;k<2;++k)if(a.seen[k]) {if(seen[k] && tables[k]!=a.tables[k])return false;seen[k]=true;tables[k]=a.tables[k];}
        staged.weapon_valid[i]=a.valid;staged.weapon_upgrade[i]=a.upgrade;
        observed=static_cast<u8>(observed|(1u<<i));
    }
    if(manager){u64 final_manager=0;if(!read(context,cell,&final_manager,8) || final_manager!=manager)return false;}
    output=staged;
    if(observed_slots)*observed_slots=observed;
    return complete;
}
}
