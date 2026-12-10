#include "rf/player_event_log.hpp"
#include <stdexcept>
#include <vector>
#include <iostream>
static void Check(bool ok) {if(!ok)throw std::runtime_error("player event log contract");}
int main() {
    rf::PlayerEventLog log;
    BsPlayerLogSnapshot s{};s.ui.enabled=1;s.ui.epoch=1;s.ui.count=1;
    auto& p=s.ui.players[0];p.identity=123;p.generation=1;p.slot=0;
    std::vector<std::string> events;
    auto poll=[&]{log.Poll(s,[&](const std::string& text){events.push_back(text);});};
    poll();poll();Check(events.size()==1 && events[0].find("profiles/123")!=std::string::npos);
    
    s.auth_owners[0]=789;p.flags=8;poll();Check(events.size()==1);
    p.flags=4;s.auth_owners[0]=123;poll();Check(events.size()==1);
    s.auth_owners[0]=789;p.known=4;p.steam_name[0]=0x4e2d;p.steam_name[1]='\n';p.steam_name[2]='A';
    poll();poll();Check(events.size()==2 && events.back().find("family shared account | https://steamcommunity.com/profiles/789")!=std::string::npos);
    Check(events.back().find('\n')==std::string::npos && events.back().find("中 A")!=std::string::npos);
    p.known|=1;p.character_name[0]='X';poll();poll();Check(events.size()==3 && events.back().find("IGN: X")!=std::string::npos);
    auto stale=s;stale.auth_owners[0]=555;Check(!rf::PlayerEventLog::Current(s,stale));
    stale=s;stale.ui.players[0].generation++;Check(!rf::PlayerEventLog::Current(s,stale));
    Check(rf::PlayerEventLog::Current(s,s));
    p.generation++;poll();Check(events.size()==6);
    s.ui.count=0;poll();s.ui.count=1;poll();Check(events.size()==9);
    s.ui.epoch++;poll();Check(events.size()==12);
    s.ui.enabled=0;poll();Check(events.size()==12);
    s.ui.enabled=1;p.slot=16;poll();Check(events.size()==12);
    p.slot=0;s.auth_log_reasons[0]=1;poll();
    Check(events[13].find("family shared account of someone you've blocked")!=std::string::npos);
    p.generation++;s.auth_log_reasons[0]=2;poll();
    Check(events[16].find("family shared account of a player on the global blocklist")!=std::string::npos);
    std::cout<<"player connection, late auth/profile, owner, dedup, lifecycle, Unicode and stale snapshot contracts passed\n";
}
