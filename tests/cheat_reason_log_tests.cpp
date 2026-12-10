#include "rf/cheat_reason_log.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
BsCheatReasonSnapshot Snapshot() {
    BsCheatReasonSnapshot value{};value.size=sizeof(value);value.version=1;
    value.players.size=sizeof(value.players);value.players.version=1;
    auto& ui=value.players.ui;ui.size=sizeof(ui);ui.version=1;ui.enabled=1;ui.epoch=2;ui.revision=3;ui.count=1;
    ui.players[0].identity=100;ui.players[0].generation=7;ui.players[0].flags=0x100000;ui.players[0].slot=1;
    value.reason_count=1;value.reasons[0]={100,7,u64{1}<<BS_CHEAT_ATTRIBUTE_RANGE,BS_CHEAT_SOURCE_RAW,0x100000};
    return value;
}
}
int main() {
    auto value=Snapshot();CHECK(rf::CheatReasonSnapshotValid(value));CHECK(rf::CheatReasonSnapshotCurrent(value,value));
    const auto& player=value.players.ui.players[0];
    CHECK(rf::CheatReasonsForPlayer(player,value.reasons,1)==(u64{1}<<BS_CHEAT_ATTRIBUTE_RANGE));
    auto mismatch=value;mismatch.reasons[0].source=BS_CHEAT_SOURCE_CONSUME;
    CHECK(rf::CheatReasonsForPlayer(player,mismatch.reasons,1)==0);
    mismatch=value;++mismatch.reasons[0].generation;CHECK(rf::CheatReasonsForPlayer(player,mismatch.reasons,1)==0);
    mismatch=value;mismatch.reasons[0].reasons|=u64{1}<<BS_CHEAT_LEVEL_MISMATCH;
    CHECK(!rf::CheatReasonSnapshotCurrent(value,mismatch));
    mismatch=value;mismatch.players.ui.players[0].known|=4;CHECK(rf::CheatReasonSnapshotCurrent(value,mismatch));
    mismatch=value;mismatch.players.auth_owners[0]=300;CHECK(!rf::CheatReasonSnapshotCurrent(value,mismatch));
    mismatch=value;mismatch.reason_count=33;CHECK(!rf::CheatReasonSnapshotValid(mismatch));
    mismatch=value;mismatch.reasons[0].reasons|=u64{1}<<63;CHECK(!rf::CheatReasonSnapshotValid(mismatch));
    mismatch=value;mismatch.reason_count=2;mismatch.reasons[1]=mismatch.reasons[0];CHECK(!rf::CheatReasonSnapshotValid(mismatch));
    mismatch=value;mismatch.reserved=1;CHECK(!rf::CheatReasonSnapshotValid(mismatch));

    rf::CheatReasonLog log;std::vector<std::string> records;
    auto sink=[&](const std::string& text){CHECK(text.size()<800);records.push_back(text);return true;};
    CHECK(log.Poll(value,rf::GameLanguage::English,20261029,sink));CHECK(records.size()==1);
    CHECK(records.back().find("source=raw")!=std::string::npos);
    CHECK(records.back().find(rf::CheatReasonCode(BS_CHEAT_ATTRIBUTE_RANGE))!=std::string::npos);
    CHECK(log.Poll(value,rf::GameLanguage::English,20261029,sink));CHECK(records.size()==1);
    value.reasons[0].reasons|=u64{1}<<BS_CHEAT_LEVEL_MISMATCH;
    log.Poll(value,rf::GameLanguage::English,20261029,sink);CHECK(records.size()==2);
    CHECK(records.back().find(rf::CheatReasonCode(BS_CHEAT_LEVEL_MISMATCH))!=std::string::npos);
    log.Poll(value,rf::GameLanguage::English,20261030,sink);CHECK(records.size()==4);
    log.Poll(value,rf::GameLanguage::SimplifiedChinese,20261030,sink);CHECK(records.size()==6);
    CHECK(records.back().find("language=schinese")!=std::string::npos);

    rf::CheatReasonLog retry;unsigned attempts=0;
    retry.Poll(value,rf::GameLanguage::English,20261029,[&](const std::string&){++attempts;return false;});CHECK(attempts==2);
    records.clear();retry.Poll(value,rf::GameLanguage::English,20261029,sink);CHECK(records.size()==2);
    retry.Poll(value,rf::GameLanguage::English,20261029,sink);CHECK(records.size()==2);
    mismatch=value;mismatch.reason_count=33;
    CHECK(!retry.Poll(mismatch,rf::GameLanguage::English,20261030,sink));
    retry.Poll(value,rf::GameLanguage::English,20261029,sink);CHECK(records.size()==2);

    rf::CheatReasonLog domains;value=Snapshot();value.reason_count=2;value.reasons[1]=value.reasons[0];value.reasons[1].source=BS_CHEAT_SOURCE_CONSUME;
    records.clear();domains.Poll(value,rf::GameLanguage::English,20261029,sink);CHECK(records.size()==2);
    CHECK(records.back().find("source=consume")!=std::string::npos);
    ++value.reasons[0].generation;domains.Poll(value,rf::GameLanguage::English,20261029,sink);CHECK(records.size()==3);
    value.reason_count=0;domains.Poll(value,rf::GameLanguage::English,20261029,sink);
    value=Snapshot();domains.Poll(value,rf::GameLanguage::English,20261029,sink);CHECK(records.size()==4);

    rf::CheatReasonLog unknown;value=Snapshot();value.reasons[0].reasons=0;records.clear();
    unknown.Poll(value,rf::GameLanguage::English,20261029,sink);CHECK(records.size()==1);
    CHECK(records.back().find(rf::CheatReasonCode(BS_CHEAT_UNKNOWN))!=std::string::npos);
    value.reasons[0].flags=0;unknown.Poll(value,rf::GameLanguage::English,20261030,sink);CHECK(records.size()==1);
    value.players.ui.enabled=0;unknown.Poll(value,rf::GameLanguage::English,20261030,sink);CHECK(records.size()==1);

    rf::CheatReasonLog bounded;value=Snapshot();value.reason_count=32;
    for(u32 i=0;i<32;++i)value.reasons[i]={100+i,7,rf::CheatReasonSupportedMask,BS_CHEAT_SOURCE_RAW,0x100000};
    records.clear();
    for(unsigned poll=0;poll<BS_CHEAT_REASON_COUNT+1;++poll){const auto before=records.size();bounded.Poll(value,rf::GameLanguage::English,20261029,sink);CHECK(records.size()-before<=32);}
    CHECK(records.size()==32*BS_CHEAT_REASON_COUNT);
    for(std::size_t i=0;i<rf::GameLanguageCount;++i)for(u32 reason=0;reason<BS_CHEAT_REASON_COUNT;++reason) {
        const auto text=rf::FormatCheatReasonRecord(value.reasons[0],reason,static_cast<rf::GameLanguage>(i));
        CHECK(!text.empty() && text.size()<800);CHECK(text.find(" | en: ")!=std::string::npos);
    }
    std::printf("cheat reason display matching/logging: %u checks PASS (owned values only)\n",checks);return 0;
}
