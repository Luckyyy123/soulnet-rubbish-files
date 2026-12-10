#pragma once
#include "rf/ui_snapshot.h"
#include <array>
#include <string>

namespace rf {

class PlayerEventLog final {
    struct Row {u64 identity=0,generation=0,owner=0;bool connected=false,joined=false;};
    std::array<Row,16> rows_{};
    u64 epoch_=0;
    static std::string Text(const u16* text,std::size_t count) {
        std::string result;
        for(std::size_t i=0;i<count && text[i];++i) {
            unsigned cp=text[i];
            if(cp>=0xd800 && cp<=0xdbff) {
                if(i+1<count && text[i+1]>=0xdc00 && text[i+1]<=0xdfff) {
                    cp=0x10000+((cp-0xd800)<<10)+(text[++i]-0xdc00);
                } else cp=0xfffd;
            } else if(cp>=0xdc00 && cp<=0xdfff)cp=0xfffd;
            if(cp<32 || cp==127)cp=' ';
            if(cp<0x80)result+=static_cast<char>(cp);
            else if(cp<0x800) {result+=static_cast<char>(0xc0|(cp>>6));result+=static_cast<char>(0x80|(cp&63));}
            else if(cp<0x10000) {result+=static_cast<char>(0xe0|(cp>>12));result+=static_cast<char>(0x80|((cp>>6)&63));result+=static_cast<char>(0x80|(cp&63));}
            else {result+=static_cast<char>(0xf0|(cp>>18));result+=static_cast<char>(0x80|((cp>>12)&63));result+=static_cast<char>(0x80|((cp>>6)&63));result+=static_cast<char>(0x80|(cp&63));}
        }
        return result;
    }
public:
    
    
    static bool Current(const BsPlayerLogSnapshot& first,const BsPlayerLogSnapshot& second) noexcept {
        const auto& a=first.ui;const auto& b=second.ui;
        if(a.count>16 || b.count!=a.count || a.enabled!=b.enabled || a.epoch!=b.epoch || a.revision!=b.revision)return false;
        for(u32 i=0;i<a.count;++i) {
            const auto& x=a.players[i];const auto& y=b.players[i];
            if(x.identity!=y.identity || x.generation!=y.generation || x.slot!=y.slot ||
               x.flags!=y.flags || ((x.known^y.known)&~4u) ||
               first.auth_owners[i]!=second.auth_owners[i] ||
               first.auth_log_reasons[i]!=second.auth_log_reasons[i])return false;
            for(u32 j=0;j<18;++j)if(x.character_name[j]!=y.character_name[j])return false;
        }
        return true;
    }
    template<class Sink> void Poll(const BsPlayerLogSnapshot& snapshot,Sink&& sink) {
        const auto& ui=snapshot.ui;
        if(ui.count>16)return;
        if(!ui.enabled || epoch_!=ui.epoch) {rows_={};epoch_=ui.epoch;}
        if(!ui.enabled)return;
        std::array<bool,16> seen{};
        for(u32 i=0;i<ui.count;++i) {
            const auto& p=ui.players[i];
            if(!p.identity || !p.generation || p.slot>=rows_.size() || seen[p.slot])continue;
            seen[p.slot]=true;
            auto& row=rows_[p.slot];
            if(row.identity!=p.identity || row.generation!=p.generation)row={p.identity,p.generation,0,false,false};
            auto name=(p.known&4u)?Text(p.steam_name,128):std::string{};
            if(name.empty())name=std::to_string(p.identity);
            const auto prefix="Player "+std::to_string(p.slot+1)+" ("+name+") ";
            if(!row.connected) {
                sink(prefix+"has connected | https://steamcommunity.com/profiles/"+std::to_string(p.identity));
                row.connected=true;
            }
            const auto owner=snapshot.auth_owners[i];
            if((p.flags&4u) && owner && owner!=p.identity && owner!=row.owner) {
                const auto reason=snapshot.auth_log_reasons[i];
                const char* action=reason==1?"is a family shared account of someone you've blocked":
                    reason==2?"is a family shared account of a player on the global blocklist":
                    "is playing the game from a family shared account";
                sink(prefix+action+" | https://steamcommunity.com/profiles/"+std::to_string(owner));
                row.owner=owner;
            }
            if(!row.joined && (p.known&1u)) {
                const auto character=Text(p.character_name,18);
                if(!character.empty()) {sink(prefix+"has joined | IGN: "+character);row.joined=true;}
            }
        }
        for(std::size_t i=0;i<rows_.size();++i)if(!seen[i])rows_[i]={};
    }
};
}
