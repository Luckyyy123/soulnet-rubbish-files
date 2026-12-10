#include "rf/member_observations.hpp"
#include <cstdio>
#include <cstdlib>
namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
}
int main(){
    rf::MemberObservations raw,consume;
    CHECK(raw.ObserveLobbyMember(123) && consume.ObserveLobbyMember(123));
    auto ticket=raw.Begin(123);ticket.retained_source=true;
    CHECK(raw.BindRetainedRow(ticket));
    auto* state=raw.PolicyState(ticket);CHECK(state);
    const auto generation=state->generation;
    const u64 first=u64{1}<<BS_CHEAT_ILLEGAL_ROLE,second=u64{1}<<BS_CHEAT_FORBIDDEN_BULLET;
    CHECK(raw.CommitCheatReasons(ticket,generation,first)==0); 
    state->profile.flags|=0x100000u;
    CHECK(raw.CommitCheatReasons(ticket,generation,first)==first);
    CHECK(raw.CommitCheatReasons(ticket,generation,first)==0);
    CHECK(raw.CommitCheatReasons(ticket,generation,second)==second);
    CHECK(raw.FindValue(123)->cheat_reasons==(first|second));
    CHECK(consume.CommitCheatReasons(ticket,generation,first)==0);
    auto unretained=raw.Begin(123);
    CHECK(raw.CommitCheatReasons(unretained,generation,first)==0);
    CHECK(raw.CommitCheatReasons(ticket,generation+1,first)==0);
    CHECK(raw.CommitCheatReasons(ticket,generation,u64{1}<<63)==0);
    CHECK(raw.FindValue(123)->cheat_reasons==(first|second));
    raw.Lifecycle(2,123);
    CHECK(raw.FindValue(123)->cheat_reasons==0);
    CHECK(raw.CommitCheatReasons(ticket,generation,first)==0);
    CHECK(raw.ObserveLobbyMember(123));
    auto fresh=raw.Begin(123);fresh.retained_source=true;
    CHECK(raw.BindRetainedRow(fresh));
    auto* fresh_state=raw.PolicyState(fresh);CHECK(fresh_state && fresh_state->generation!=generation);
    CHECK(raw.FindValue(123)->cheat_reasons==0 && !(fresh_state->profile.flags&0x100000u));
    fresh_state->profile.flags|=0x100000u;
    CHECK(raw.CommitCheatReasons(ticket,generation,first)==0);
    CHECK(raw.CommitCheatReasons(fresh,fresh_state->generation,second)==second);
    CHECK(raw.FindValue(123)->cheat_reasons==second);
    raw.Reset();CHECK(!raw.FindValue(123));
    rf::MemberObservations pending;
    auto pending_ticket=pending.Begin(456);pending_ticket.retained_source=true;
    CHECK(pending.ObserveRetainedDelivery(pending_ticket));
    CHECK(pending.CommitCheatReasons(pending_ticket,1,first)==0);
    CHECK(pending.FindValue(456)->cheat_reasons==0);
    
    {
        rf::MemberObservations peers;
        constexpr u64 a=1000, b=a+DEFENSE_PEERS;
        for(u64 id=a;id<b;++id)peers.Lifecycle(1,id);
        auto old=peers.Begin(a);old.retained_source=true;
        CHECK(peers.BindRetainedRow(old) && peers.Complete(old,1));
        auto* prior=peers.PolicyState(old);CHECK(prior);
        prior->profile.flags|=0x100000u;
        CHECK(peers.CommitCheatReasons(old,old.member_generation,first)==first);
        const auto* slot=peers.FindValue(a);
        peers.Lifecycle(2,a);
        peers.Lifecycle(1,b);
        CHECK(peers.FindValue(b)==slot && !peers.FindValue(a));
        auto current=peers.Begin(b);current.retained_source=true;
        CHECK(peers.BindRetainedRow(current) && peers.Complete(current,1));
        CHECK(current.member_generation!=old.member_generation);
        CHECK(!peers.PolicyState(old) && !peers.Complete(old,1));
        CHECK(peers.CommitCheatReasons(old,old.member_generation,second)==0);
        CHECK(slot->cheat_reasons==0 && !(slot->policy.profile.flags&0x100000u));
        
        auto* active=peers.PolicyState(current);CHECK(active);
        active->profile.flags|=0x100000u;
        CHECK(peers.CommitCheatReasons(current,current.member_generation,second)==second);
    }
    std::printf("cheat reason member lineage: %u checks PASS (owned snapshots)\n",checks);
    return 0;
}
