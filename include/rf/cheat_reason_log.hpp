#pragma once
#include "rf/cheat_reasons.h"
#include "rf/cheat_localization.hpp"
#include "rf/player_event_log.hpp"
#include <array>
#include <string>
#include <string_view>

namespace rf {
inline constexpr u64 CheatReasonSupportedMask=(u64{1}<<BS_CHEAT_REASON_COUNT)-1;
inline bool CheatReasonSnapshotValid(const BsCheatReasonSnapshot& value) noexcept {
    if(value.size!=sizeof(value) || value.version!=1 || value.reserved || value.reason_count>32 ||
       value.players.size!=sizeof(value.players) || value.players.version!=1 ||
       value.players.ui.size!=sizeof(value.players.ui) || value.players.ui.version!=1 || value.players.ui.count>16)return false;
    for(u32 i=0;i<value.reason_count;++i) {
        const auto& row=value.reasons[i];
        if(!row.identity || !row.generation || (row.reasons&~CheatReasonSupportedMask) ||
           (row.source!=BS_CHEAT_SOURCE_RAW && row.source!=BS_CHEAT_SOURCE_CONSUME))return false;
        for(u32 j=0;j<i;++j)if(value.reasons[j].source==row.source &&
            value.reasons[j].identity==row.identity && value.reasons[j].generation==row.generation)return false;
    }
    return true;
}
inline bool CheatReasonSnapshotCurrent(const BsCheatReasonSnapshot& first,const BsCheatReasonSnapshot& second) noexcept {
    if(!CheatReasonSnapshotValid(first) || !CheatReasonSnapshotValid(second) ||
       first.reason_count!=second.reason_count || !PlayerEventLog::Current(first.players,second.players))return false;
    for(u32 i=0;i<first.reason_count;++i) {
        const auto& a=first.reasons[i];const auto& b=second.reasons[i];
        if(a.identity!=b.identity || a.generation!=b.generation || a.source!=b.source ||
           a.flags!=b.flags || a.reasons!=b.reasons)return false;
    }
    return true;
}
inline u64 CheatReasonsForPlayer(const BsUiPlayerValue& player,const BsCheatReasonValue* rows,u32 count) noexcept {
    if(!rows || count>32 || !(player.flags&0x100000u))return 0;
    for(u32 i=0;i<count;++i)if(rows[i].source==BS_CHEAT_SOURCE_RAW &&
        rows[i].identity==player.identity && rows[i].generation==player.generation && (rows[i].flags&0x100000u))
        return rows[i].reasons&CheatReasonSupportedMask;
    return 0;
}
inline std::string CheatReasonUtf8(std::wstring_view text) {
    std::string result;
    const auto count=text.size()<96?text.size():std::size_t{96};
    for(std::size_t i=0;i<count;++i) {
        unsigned cp=static_cast<unsigned>(text[i]);
        if(cp>=0xd800 && cp<=0xdbff) {
            if(i+1<count && text[i+1]>=0xdc00 && text[i+1]<=0xdfff)
                cp=0x10000+((cp-0xd800)<<10)+(static_cast<unsigned>(text[++i])-0xdc00);
            else cp=0xfffd;
        }else if(cp>=0xdc00 && cp<=0xdfff)cp=0xfffd;
        if(cp<32 || cp==127)cp=' ';
        if(cp<0x80)result+=static_cast<char>(cp);
        else if(cp<0x800){result+=static_cast<char>(0xc0|(cp>>6));result+=static_cast<char>(0x80|(cp&63));}
        else if(cp<0x10000){result+=static_cast<char>(0xe0|(cp>>12));result+=static_cast<char>(0x80|((cp>>6)&63));result+=static_cast<char>(0x80|(cp&63));}
        else {result+=static_cast<char>(0xf0|(cp>>18));result+=static_cast<char>(0x80|((cp>>12)&63));result+=static_cast<char>(0x80|((cp>>6)&63));result+=static_cast<char>(0x80|(cp&63));}
    }
    return result;
}
inline std::string FormatCheatReasonRecord(const BsCheatReasonValue& row,u32 reason,GameLanguage language) {
    const auto prefix=std::string("BS_CHEAT_REASON_V1 source=")+(row.source==BS_CHEAT_SOURCE_RAW?"raw":"consume")+
        " identity="+std::to_string(row.identity)+" generation="+std::to_string(row.generation)+
        " reason="+CheatReasonCode(reason)+" language="+GameLanguageCode(language);
    const auto english=CheatReasonUtf8(CheatReasonLabel(reason,GameLanguage::English));
    const auto localized=CheatReasonUtf8(CheatReasonLabel(reason,language));
    auto result=prefix+" | CHEATING: "+localized+" | en: "+english;
    if(result.size()>=790)result=prefix+" | en: "+english;
    return result;
}



class CheatReasonLog final {
    struct Row {u64 identity=0,generation=0,written=0;u32 source=0;};
    std::array<Row,32> rows_{};u32 day_=0;
    GameLanguage language_=GameLanguage::English;bool have_language_=false;
public:
    template<class Sink> bool Poll(const BsCheatReasonSnapshot& value,GameLanguage language,u32 day,Sink&& sink) {
        if(!CheatReasonSnapshotValid(value))return false;
        if(day!=day_ || !have_language_ || language!=language_){rows_={};day_=day;language_=language;have_language_=true;}
        std::array<Row,32> next{};
        u32 attempts=0;
        if(!value.players.ui.enabled){rows_=next;return true;}
        for(u32 i=0;i<value.reason_count;++i) {
            const auto& current=value.reasons[i];auto& retained=next[i];
            retained.identity=current.identity;retained.generation=current.generation;retained.source=current.source;
            for(const auto& old:rows_)if(old.identity==current.identity && old.generation==current.generation && old.source==current.source){retained.written=old.written;break;}
            if(!(current.flags&0x100000u))continue;
            const auto reasons=current.reasons?current.reasons:(u64{1}<<BS_CHEAT_UNKNOWN);
            for(u32 reason=0;reason<BS_CHEAT_REASON_COUNT;++reason) {
                const auto bit=u64{1}<<reason;
                if((reasons&bit) && !(retained.written&bit) && attempts<32) {
                    ++attempts;
                    if(sink(FormatCheatReasonRecord(current,reason,language)))retained.written|=bit;
                }
            }
        }
        rows_=next;return true;
    }
};
}
