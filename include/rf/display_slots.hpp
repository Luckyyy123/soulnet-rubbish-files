#pragma once
#include "rf/ui_snapshot.h"
#include <algorithm>
#include <array>
#include <iterator>
namespace rf::overlay {
inline void MergeDisplaySlots(BsUiSnapshot& ui,const std::array<u64,6>& members,
                              const std::array<u64,6>& slots,u64 local) noexcept {
    const auto previous=ui;
    ui.count=0;
    if(!local || previous.count>std::size(previous.players))return;
    for(const auto id:members) {
        if(!id || id==local || std::count(members.begin(),members.end(),id)!=1)continue;
        const auto end=previous.players+previous.count;
        const auto old=std::find_if(previous.players,end,[&](const auto& row){return row.identity==id;});
        auto& player=ui.players[ui.count++];
        player=old!=end?*old:BsUiPlayerValue{};
        player.identity=id;
        player.reserved=0;
        const auto remoteEnd=slots.begin()+5;
        const auto slot=std::find(slots.begin(),remoteEnd,id);
        if(slot!=remoteEnd && std::count(slot,remoteEnd,id)==1)
            player.reserved=static_cast<u32>(slot-slots.begin()+1);
    }
    std::sort(ui.players,ui.players+ui.count,[](const auto& a,const auto& b){
        return (a.reserved?a.reserved:6u)<(b.reserved?b.reserved:6u);
    });
}
}
