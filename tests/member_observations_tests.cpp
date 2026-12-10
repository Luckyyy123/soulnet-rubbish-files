#include "rf/member_observations.hpp"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL: %s\n",#x);std::exit(1);}++checks;}while(0)
int main(){
    unsigned checks=0;
    {
        rf::MemberObservations peers;CHECK(peers.ObserveLobbyMember(71));CHECK(peers.ObserveLobbyMember(72));
        auto ticket=[&](u64 id){auto t=peers.Begin(id);t.retained_source=true;CHECK(peers.BindRetainedRow(t));return t;};
        auto a=ticket(71),b=ticket(72);
        for(unsigned i=0;i<17;++i)CHECK(!peers.HitBurstExceeded(a,a.member_generation,0));
        CHECK(peers.HitBurstExceeded(a,a.member_generation,511));
        CHECK(!peers.HitBurstExceeded(b,b.member_generation,511));
        CHECK(!peers.HitBurstExceeded(a,a.member_generation,512));
        for(unsigned i=0;i<6;++i)CHECK(!peers.BulletBurstExceeded(a,a.member_generation,512));
        CHECK(peers.BulletBurstExceeded(a,a.member_generation,1023));
        CHECK(!peers.BulletBurstExceeded(b,b.member_generation,1023));
        CHECK(!peers.BulletBurstExceeded(a,a.member_generation,1024));
        CHECK(peers.RemoveLobbyMember(71));CHECK(peers.ObserveLobbyMember(71));
        auto replacement=ticket(71);
        for(unsigned i=0;i<10;++i)CHECK(!peers.BulletBurstExceeded(a,a.member_generation,1025));
        for(unsigned i=0;i<6;++i)CHECK(!peers.BulletBurstExceeded(replacement,replacement.member_generation,1025));
        CHECK(peers.BulletBurstExceeded(replacement,replacement.member_generation,1025));
        for(unsigned i=0;i<20;++i)CHECK(!peers.HitBurstExceeded(a,a.member_generation,513));
        for(unsigned i=0;i<17;++i)CHECK(!peers.HitBurstExceeded(replacement,replacement.member_generation,513));
        CHECK(peers.HitBurstExceeded(replacement,replacement.member_generation,513));
    }
    {
        rf::MemberObservations phases;
        phases.Lifecycle(1,51);
        auto bound=[&](u64 identity) {
            auto t=phases.Begin(identity);
            t.retained_source=true;
            CHECK(phases.BindRetainedRow(t));
            return t;
        };
        const auto old=bound(51);
        CHECK(phases.NativePhases(old)==0);
        phases.ObserveNativeDequeue(old);
        CHECK(phases.NativePhases(old)==rf::kPhaseConnected);
        phases.Lifecycle(1,52);
        CHECK(phases.NativePhases(old)==rf::kPhaseConnected);
        phases.Lifecycle(2,51);
        CHECK(phases.NativePhases(old)==rf::kPhaseDisconnecting);
        phases.Lifecycle(1,51);
        const auto fresh=bound(51);
        phases.ObserveNativeDequeue(old);
        CHECK(phases.NativePhases(old)==rf::kPhaseDisconnecting && phases.NativePhases(fresh)==0);
        phases.ObserveNativeDequeue(fresh);
        CHECK(phases.NativePhases(fresh)==rf::kPhaseConnected);
        phases.Lifecycle(3,0);
        CHECK(phases.NativePhases(fresh)==rf::kPhaseDisconnecting);
        auto unknown=phases.Begin(51);
        unknown.retained_source=true;
        phases.ObserveNativeDequeue(unknown);
        CHECK(phases.NativePhases(unknown)==0);
    }
    rf::MemberObservations m;const auto epoch=m.Read().epoch;
    {
        rf::MemberObservations expiry;CHECK(expiry.ObserveLobbyMember(777));
        auto t=expiry.Begin(777);t.retained_source=true;
        auto* state=expiry.PolicyState(t);CHECK(state);
        state->profile.flags|=0x180020;state->profile.glitch_time_seconds=77;
        state->animation.count=2;state->animation.rows[1][0]=0x831;
        expiry.ExpireGlitching(87);CHECK(state->profile.flags&0x80000);
        expiry.ExpireGlitching(88);CHECK(!(state->profile.flags&0x80000));
        CHECK((state->profile.flags&0x100020)==0x100020 && state->profile.glitch_time_seconds==77 &&
              state->animation.count==2 && state->animation.rows[1][0]==0x831);
        state->profile.flags|=0x80000;state->profile.glitch_time_seconds=0;
        expiry.ExpireGlitching(11);CHECK(!(state->profile.flags&0x80000));
        CHECK((state->profile.flags&0x100020)==0x100020 && state->profile.glitch_time_seconds==0);
    }
    {
        rf::MemberObservations observed,other;
        auto t=observed.Begin(123);
        CHECK(!observed.ObserveRetainedDelivery(t));
        t.retained_source=true;
        CHECK(!other.ObserveRetainedDelivery(t));
        CHECK(observed.ObserveRetainedDelivery(t));
        CHECK(observed.Read().additions==0 && observed.Read().active==0 && observed.Read().pending==1);
        CHECK(observed.Complete(t,4) && observed.PolicyState(t));
        observed.PolicyState(t)->character_type=9;
        CHECK(observed.ObserveRetainedDelivery(t) && observed.PolicyState(t)->character_type==9);
        CHECK(observed.PolicyState(t)->profile.flags==1); 
        observed.Lifecycle(2,123);auto removed=observed.Begin(123);removed.retained_source=true;
        CHECK(!observed.ObserveRetainedDelivery(removed) && !observed.Complete(removed,4));
        CHECK(!observed.ObserveRetainedDelivery(t));
        observed.Reset();CHECK(!observed.ObserveRetainedDelivery(removed));
        auto fresh=observed.Begin(123);fresh.retained_source=true;
        CHECK(observed.ObserveRetainedDelivery(fresh) && observed.Complete(fresh,4));
    }
    {
        
        rf::MemberObservations raw,consume;
        CHECK(raw.ObserveLobbyMember(123) && consume.ObserveLobbyMember(123));
        auto raw_ticket=raw.Begin(123);raw_ticket.retained_source=true;
        auto consume_ticket=consume.Begin(123);consume_ticket.retained_source=true;
        CHECK(raw_ticket.epoch==consume_ticket.epoch && raw_ticket.revision==consume_ticket.revision);
        CHECK(raw.PolicyState(raw_ticket) && consume.PolicyState(consume_ticket));
        CHECK(!consume.PolicyState(raw_ticket) && !raw.PolicyState(consume_ticket));
        ConnectionState foreign{};
        CHECK(!consume.CopyPolicyCandidate(raw_ticket,foreign) &&
              !consume.RefreshBlockValues(raw_ticket,consume.FindValue(123)->generation,0,5,-1,-1,-1));
        const auto before=consume.Read();
        CHECK(!consume.Complete(raw_ticket,4));
        CHECK(consume.Retired(raw_ticket));
        consume.RejectedCompletion(raw_ticket);
        CHECK(consume.Read().matched==before.matched && consume.Read().stale==before.stale &&
              consume.Read().unavailable==before.unavailable);
        consume.PolicyState(consume_ticket)->profile.flags|=0x190000; 
        consume.RefreshBlockValues(consume_ticket,consume.FindValue(123)->generation,0,5,-1,1,-1);
        CHECK(consume.Relationship(consume_ticket)==5 && consume.GlobalBlock(consume_ticket)==1 &&
              (consume.PolicyState(consume_ticket)->profile.flags&0x194000)==0x194000);
        CHECK(consume.Relationship(raw_ticket)==-1 && consume.GlobalBlock(raw_ticket)==-1);
        consume.CommitRelationship(raw_ticket,consume.FindValue(123)->generation,7);
        consume.CommitGlobalBlock(raw_ticket,consume.FindValue(123)->generation,0);
        consume.RefreshBlockValues(consume_ticket,consume.FindValue(123)->generation,0,-1,-1,-1,-1);
        CHECK(consume.Relationship(consume_ticket)==5 && consume.GlobalBlock(consume_ticket)==1 &&
              (consume.PolicyState(consume_ticket)->profile.flags&0x4000));
        auto foreign_plain=raw.Begin(123);
        CHECK(!consume.Complete(foreign_plain,4));
        consume.RefreshBlockValues(consume_ticket,consume.FindValue(123)->generation,0,0,-1,0,-1);
        CHECK(raw.Complete(raw_ticket,4) && consume.Complete(consume_ticket,4) &&
              consume.Relationship(consume_ticket)==0 && !(consume.PolicyState(consume_ticket)->profile.flags&0x4000) &&
              (consume.PolicyState(consume_ticket)->profile.flags&0x190000)==0x190000);
        rf::MemberObservations::Ticket empty{};
        empty.identity=123;empty.epoch=consume_ticket.epoch;empty.revision=consume_ticket.revision;
        empty.retained_source=true;
        CHECK(!consume.PolicyState(empty) && !consume.Complete(empty,4));
    }
    {
        rf::MemberObservations lobby;
        CHECK(!lobby.ObserveLobbyMember(0));
        CHECK(lobby.ObserveLobbyMember(999));
        const auto* row=lobby.FindValue(999);
        CHECK(row && row->active && row->joined && !row->pending && row->policy.profile.flags==3);
        CHECK(row->deliveries==0 && lobby.Read().matched==0 && !row->auth_owner);
        const auto generation=row->generation;
        CHECK(lobby.ApplyAuthResponse(999,generation,1,999,0,0));
        CHECK(lobby.FindValue(999)->policy.profile.flags==0xb);
        CHECK(lobby.ApplyAuthResponse(999,generation,0,999,0,0));
        CHECK(lobby.FindValue(999)->policy.profile.flags==0xf);
        CHECK(lobby.ObserveLobbyMember(999) && lobby.FindValue(999)->generation==generation);
        CHECK(lobby.FindValue(999)->policy.profile.flags==0xf);
        lobby.Lifecycle(2,999);CHECK(!lobby.CurrentAuthGeneration(999));
        CHECK(lobby.ObserveLobbyMember(999) && lobby.FindValue(999)->policy.profile.flags==3);
        CHECK(!lobby.ApplyAuthResponse(999,generation,0,999,0,0));
    }
    {
        rf::MemberObservations changes;
        CHECK(!changes.RemoveLobbyMember(999) && !changes.FindValue(999));
        CHECK(changes.ObserveLobbyMember(999,false));
        const auto generation=changes.CurrentAuthGeneration(999);
        CHECK(generation && changes.FindValue(999)->policy.profile.flags==1);
        CHECK(changes.ApplyAuthResponse(999,generation,0,123,5,0));
        auto refresh=changes.Begin(999);refresh.retained_source=true;
        CHECK(changes.FindValue(999)->policy.profile.flags==0x8005 && changes.FindValue(999)->auth_owner==123 &&
              changes.RefreshBlockValues(refresh,generation,123,0,0,-1,-1) && changes.FindValue(999)->policy.profile.flags==5);
        auto stale=changes.Begin(999);stale.retained_source=true;
        CHECK(changes.RemoveLobbyMember(999));
        CHECK(!changes.FindValue(999)->auth_owner && !changes.FindValue(999)->policy.profile.flags);
        CHECK(!changes.Complete(stale,4) && !changes.RemoveLobbyMember(999));
        CHECK(changes.ObserveLobbyMember(999,false) && changes.CurrentAuthGeneration(999)!=generation);
        CHECK(changes.FindValue(999)->policy.profile.flags==1 && !changes.FindValue(999)->auth_owner);
        CHECK(changes.FindValue(999)->deliveries==0 && changes.Read().matched==0);
        CHECK(!changes.ApplyAuthResponse(999,generation,0,123,5,0) &&
              !changes.RefreshBlockValues(refresh,generation,123,5,5,-1,-1));
    }
    m.Lifecycle(1,101);CHECK(m.Complete(m.Begin(101),12));const auto gen=m.FindValue(101)->generation;
    CHECK(m.Read().active==1);
    CHECK(!m.FindValue(101)->policy.active && !m.FindValue(101)->policy.profile.flags);
    const auto duplicate_revision=m.Read().revision;
    m.Lifecycle(1,101);
    CHECK(m.Read().active==1 && m.Read().pending==0 && m.Read().revision==duplicate_revision);
    CHECK(m.FindValue(101)->generation==gen && m.FindValue(101)->deliveries==1);
    auto ticket=m.Begin(101);m.Lifecycle(2,101);
    CHECK(m.FindValue(101)->generation==gen);
    m.Lifecycle(2,101);CHECK(m.FindValue(101)->generation==gen);
    CHECK(!m.Complete(ticket,12));CHECK(!m.Complete(m.Begin(101),12));
    CHECK(m.Read().active==0 && m.Read().epoch==epoch);
    m.Lifecycle(1,101);CHECK(m.Read().pending==1 && m.Read().active==0);
    const auto pending_gen=m.FindValue(101)->generation;
    m.Lifecycle(1,101);CHECK(m.FindValue(101)->generation==pending_gen);
    CHECK(m.Complete(m.Begin(101),12));CHECK(m.FindValue(101)->generation>gen);
    CHECK(m.FindValue(101)->deliveries==1 && m.Read().epoch==epoch);
    CHECK(m.Complete(m.Begin(202),12));m.Lifecycle(2,101);CHECK(m.FindValue(202)->active);
    ticket=m.Begin(202);m.Lifecycle(3,0);CHECK(m.Read().epoch>epoch && m.Read().active==0);
    CHECK(!m.Complete(ticket,12));CHECK(!m.Complete(m.Begin(0),12));
    CHECK(!m.Complete(m.Begin(303),0));CHECK(!m.FindValue(303));
    m.Lifecycle(1,404);m.Lifecycle(2,0);CHECK(m.Read().pending==0 && m.Read().active==0);
    CHECK(m.Read().unavailable>=2);
    auto retained=m.Begin(505);CHECK(m.Complete(retained,4));CHECK(!m.PolicyState(retained));
    retained.retained_source=true;CHECK(!m.Complete(retained,4));CHECK(!m.PolicyState(retained));
    m.Lifecycle(1,505);retained=m.Begin(505);retained.retained_source=true;
    ConnectionState candidate{};const auto report_before=m.Read();
    CHECK(m.BindRetainedRow(retained) && m.CopyPolicyCandidate(retained,candidate) && candidate.active && candidate.profile.steam_id==505);
    CHECK(candidate.profile.flags==1 && m.FindValue(505)->pending && !m.FindValue(505)->policy.profile.flags);
    CHECK(m.Read().active==report_before.active && m.Read().pending==report_before.pending && m.Read().matched==report_before.matched);
    candidate.character_type=9;CHECK(!m.PolicyState(retained));
    CHECK(m.Complete(retained,4));
    auto* state=m.PolicyState(retained);CHECK(state && state->profile.steam_id==505 && state->transport==0);
    CHECK(state->profile.flags==candidate.profile.flags);
    state->profile.flags|=0x800c; 
    state->character_type=8;m.Lifecycle(1,505);
    
    CHECK(m.PolicyState(retained) && m.PolicyState(retained)->character_type==8);
    
    m.Lifecycle(1,606);m.Lifecycle(2,606);
    CHECK(m.PolicyState(retained) && m.PolicyState(retained)->profile.flags==0x800d);
    m.Lifecycle(2,505);CHECK(!m.PolicyState(retained));
    auto removed_ticket=retained;
    m.Lifecycle(1,505);retained=m.Begin(505);retained.retained_source=true;
    CHECK(!m.BindRetainedRow(removed_ticket) && !m.PolicyState(removed_ticket) && m.Complete(retained,4));CHECK(m.PolicyState(retained)->character_type==0);
    CHECK(m.PolicyState(retained)->profile.flags==1);
    for(u64 id=1000;id<1000+DEFENSE_PEERS*2;++id){m.Lifecycle(1,id);m.Lifecycle(2,id);}
    CHECK(m.PolicyState([&]{auto t=m.Begin(505);t.retained_source=true;return t;}())->profile.steam_id==505);
    retained=m.Begin(1000);retained.retained_source=true;
    CHECK(!m.Complete(retained,4) && !m.PolicyState(retained));
    std::printf("member observations: %u checks passed\n",checks);
}
