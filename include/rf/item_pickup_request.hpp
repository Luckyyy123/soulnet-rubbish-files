#pragma once
#include "rf/core.h"
#include "rf/item_packet_guard.hpp"
#include <array>
namespace rf::items {
inline constexpr u32 ManagerCellRva=0x4769240, CompareRva=0xa31630;
inline constexpr u64 RequestListOffset=0x100, NodeKeyOffset=0x14;
inline constexpr u32 MaxRequestNodes=256;
enum class RequestMatch : u32 { NotResponse=0, Matched=1, NotRequested=2, Unavailable=3, Malformed=4 };

inline bool IsPickupResponse(const u8* bytes,u32 length) noexcept {
    return bytes && length>=4 && Le16(bytes)==1 && Le16(bytes+2)==6;
}
inline RequestMatch ObservePickupRequest(GuardedRead read,void* context,u64 cell,const u8* bytes,u32 length) noexcept {
    if(!IsPickupResponse(bytes,length))return RequestMatch::NotResponse;
    if(length!=8)return RequestMatch::Malformed;
    if(!read || !cell)return RequestMatch::Unavailable;
    struct Node {u64 address=0,next=0;u32 key=0;};
    struct Snapshot {u64 owner=0,head=0;u32 count=0;bool match=false;std::array<Node,MaxRequestNodes> nodes{};};
    const u32 wanted=Le32(bytes+4);
    auto observe=[&](Snapshot& out) {
        const auto word=[&](u64 base,u64 offset,void* dest,u32 size) {
            constexpr u64 Limit=0x00007fffffffffffULL;
            return base>=0x10000 && offset<=Limit && base<=Limit-offset &&
                base+offset<=Limit-size && read(context,base+offset,dest,size)!=0;
        };
        if(!word(cell,0,&out.owner,8) || !word(out.owner,RequestListOffset,&out.head,8))return false;
        u64 next=0;if(!word(out.head,0,&next,8))return false;
        while(next!=out.head) {
            if(out.count==MaxRequestNodes)return false;
            for(u32 i=0;i<out.count;++i)if(out.nodes[i].address==next)return false;
            auto& node=out.nodes[out.count++];node.address=next;
            if(!word(next,0,&node.next,8) || !word(next,NodeKeyOffset,&node.key,4))return false;
            
            if(node.key==wanted){out.match=true;break;}
            next=node.next;
        }
        u64 owner=0,head=0;
        return word(cell,0,&owner,8) && owner==out.owner &&
            word(owner,RequestListOffset,&head,8) && head==out.head;
    };
    Snapshot first{},second{};
    if(!observe(first) || !observe(second) || first.owner!=second.owner || first.head!=second.head ||
       first.count!=second.count || first.match!=second.match)return RequestMatch::Unavailable;
    for(u32 i=0;i<first.count;++i)if(first.nodes[i].address!=second.nodes[i].address ||
        first.nodes[i].next!=second.nodes[i].next || first.nodes[i].key!=second.nodes[i].key)return RequestMatch::Unavailable;
    
    return first.match?RequestMatch::Matched:RequestMatch::NotRequested;
}
}
