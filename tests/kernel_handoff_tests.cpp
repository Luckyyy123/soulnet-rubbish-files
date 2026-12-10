#include "rf/owned_snapshot_registry.hpp"
#include "parser_fixtures.h"
#include <cstdlib>
#include <iostream>

using namespace rf::handoff;
namespace {
unsigned checks=0;
void Check(bool value, const char* text, int line) {
    ++checks;
    if(!value) { std::cerr << "FAIL line " << line << ": " << text << '\n'; std::exit(1); }
}
#define CHECK(x) Check((x),#x,__LINE__)
PeerHandle Setup(Registry& registry) {
    const PeerIdentity identity{400,500};
    CHECK(registry.ReplaceSession({1,100,200,300},&identity,1)==Status::Ok);
    PeerHandle handle;
    CHECK(registry.FindPeer(identity,handle)==Status::Ok);
    return handle;
}
Transaction Stage(Registry& registry, const PeerHandle& peer, u32 message,
                  const fixture::Bytes& input, const BsDefenseFacts* facts=nullptr) {
    Transaction tx;
    CHECK(registry.Begin(peer,message,input.data(),static_cast<u32>(input.size()),tx)==Status::Ok);
    CHECK(registry.SealFacts(tx,facts)==Status::Ok);
    return tx;
}
int Inspect(Transaction& tx) {
    CHECK(tx.sealed());
    return rf::InspectDefensePayload(&tx.candidate(),tx.message(),tx.bytes(),tx.length(),tx.facts());
}
void PositionPublication() {
    Registry registry; const auto peer=Setup(registry);
    auto input=fixture::Position(); const auto original=input;
    auto tx=Stage(registry,peer,1,input);
    input.assign(input.size(),0);
    const int decision=Inspect(tx);
    CHECK(decision==BS_ALLOW);
    ConnectionState before{};
    CHECK(registry.CopyPeer(peer,before)==Status::Ok);
    CHECK(before.position.xyz[0]==0.0f);
    CHECK(tx.candidate().position.xyz[0]==1.25f);
    Publication publication;
    CHECK(registry.Commit(tx,decision,publication)==Status::Ok);
    CHECK(publication.decision==BS_ALLOW && publication.bytes==original);
    CHECK(input==fixture::Bytes(original.size(),0));
    ConnectionState after{};
    CHECK(registry.CopyPeer(peer,after)==Status::Ok);
    CHECK(after.position.xyz[0]==1.25f && after.position.xyz[1]==-2.5f && after.position.xyz[2]==3.75f);
    CHECK(after.position.state_a==0x1234 && after.position.state_b==0x5678);

    tx=Stage(registry,peer,1,original);
    CHECK(Inspect(tx)==BS_ALLOW);
    CHECK(registry.ClosePeer(peer)==Status::Ok);
    PeerHandle replacement;
    CHECK(registry.OpenPeer({400,500},replacement)==Status::Ok);
    CHECK(registry.Commit(tx,BS_ALLOW,publication)==Status::Stale);
    CHECK(publication.decision==BS_ERROR && publication.bytes.empty());
    CHECK(registry.CopyPeer(replacement,after)==Status::Ok && after.position.xyz[0]==0.0f);
}
void AnimationFactsAndErrors() {
    Registry registry; const auto peer=Setup(registry);
    auto input=fixture::Animation({0xbeef0123,0xffff0456});
    auto facts=fixture::Facts();
    auto tx=Stage(registry,peer,0x18,input,&facts);
    facts.available=0;
    CHECK(tx.facts()->available!=0);
    const int decision=Inspect(tx); CHECK(decision==BS_ALLOW);
    Publication publication;
    CHECK(registry.Commit(tx,decision,publication)==Status::Ok);
    CHECK(publication.bytes==input);
    ConnectionState stored{};
    CHECK(registry.CopyPeer(peer,stored)==Status::Ok);
    CHECK(stored.animation.count==1 && stored.animation.rows[0][0]==0x123 && stored.animation.rows[0][1]==0x456);

    tx=Stage(registry,peer,0x18,input);
    const int uncovered=Inspect(tx); CHECK(uncovered==BS_UNCOVERED);
    CHECK(registry.Commit(tx,uncovered,publication)==Status::Ok);
    CHECK(publication.decision==BS_UNCOVERED && publication.bytes.empty());
    CHECK(registry.CopyPeer(peer,stored)==Status::Ok && stored.animation.count==2);

    const auto cancellation=fixture::Animation({0x787});
    tx=Stage(registry,peer,0x18,cancellation);
    tx.candidate().profile.flags|=0x20;tx.candidate().profile.glitch_time_seconds=77;
    tx.candidate().animation.rows[1][0]=0x831;
    CHECK(Inspect(tx)==BS_UNCOVERED);
    CHECK((tx.candidate().profile.flags&0x80000) && tx.candidate().profile.glitch_time_seconds==77);
    CHECK(registry.CopyPeer(peer,stored)==Status::Ok && !(stored.profile.flags&0x80000));
    CHECK(registry.Commit(tx,BS_UNCOVERED,publication)==Status::Ok);
    CHECK(publication.decision==BS_UNCOVERED && publication.bytes.empty());
    CHECK(registry.CopyPeer(peer,stored)==Status::Ok && stored.animation.count==3 &&
          (stored.profile.flags&0x80000) && stored.profile.glitch_time_seconds==77);

    facts=fixture::Facts();
    tx=Stage(registry,peer,0x18,input,&facts);
    tx.candidate().animation.count=9;
    const int invalid=Inspect(tx); CHECK(invalid==BS_ERROR);
    CHECK(registry.Commit(tx,invalid,publication)==Status::Invalid);
    CHECK(!tx.valid() && publication.bytes.empty() && publication.decision==BS_ERROR);
    CHECK(registry.CopyPeer(peer,stored)==Status::Ok && stored.animation.count==3);

    
    tx=Stage(registry,peer,0x18,cancellation);
    tx.candidate().animation.rows[tx.candidate().animation.count-1][0]=0x831;
    CHECK(Inspect(tx)==BS_UNCOVERED);
    CHECK(registry.ClosePeer(peer)==Status::Ok);
    PeerHandle replacement;CHECK(registry.OpenPeer({400,500},replacement)==Status::Ok);
    CHECK(registry.Commit(tx,BS_UNCOVERED,publication)==Status::Stale);
    CHECK(publication.bytes.empty() && publication.decision==BS_ERROR);
    CHECK(registry.CopyPeer(replacement,stored)==Status::Ok && !(stored.profile.flags&0x80000));
}
void NpcAndStop() {
    Registry registry; const auto peer=Setup(registry);
    auto input=fixture::Npc(); const auto original=input;
    auto facts=fixture::Facts();
    auto tx=Stage(registry,peer,0x46,input,&facts);
    const int denied=Inspect(tx); CHECK(denied==BS_DROP);
    Publication publication;
    CHECK(registry.Commit(tx,denied,publication)==Status::Ok);
    CHECK(publication.decision==BS_DROP && publication.bytes.empty() && input==original);

    facts.npc_role_allowed=1; facts.npc_coop_exists=1; facts.targets[0].state.is_coop_npc=1;
    tx=Stage(registry,peer,0x46,input,&facts);
    const int allowed=Inspect(tx); CHECK(allowed==BS_ALLOW);
    CHECK(registry.Commit(tx,allowed,publication)==Status::Ok && publication.bytes==original);
    tx=Stage(registry,peer,0x46,input,&facts);
    CHECK(Inspect(tx)==BS_ALLOW);
    registry.Stop();
    CHECK(registry.Commit(tx,BS_ALLOW,publication)==Status::Stopped);
    CHECK(!tx.valid() && publication.bytes.empty() && publication.decision==BS_ERROR);
}
void EventPublicationScope() {
    Registry registry; const auto peer=Setup(registry);
    fixture::Bytes input(20,0);fixture::Put<u32>(input,0,6);
    auto tx=Stage(registry,peer,0xe,input);
    CHECK(Inspect(tx)==BS_ALLOW);
    Publication publication;
    CHECK(registry.Commit(tx,BS_ALLOW,publication)==Status::Ok && publication.bytes==input);

    
    fixture::Put<u32>(input,0,12);fixture::Put<u32>(input,4,4042);fixture::Put<u32>(input,8,3);
    ConnectionState before{},after{};
    CHECK(registry.CopyPeer(peer,before)==Status::Ok);
    tx=Stage(registry,peer,0xe,input);
    const int uncovered=Inspect(tx);CHECK(uncovered==BS_UNCOVERED);
    CHECK(registry.Commit(tx,uncovered,publication)==Status::Ok);
    CHECK(publication.decision==BS_UNCOVERED && publication.bytes.empty());
    CHECK(registry.CopyPeer(peer,after)==Status::Ok);
    CHECK(std::memcmp(&before,&after,sizeof(before))==0);

    auto facts=fixture::Facts();facts.available=BS_FACT_EVENT;facts.host_id=200;
    tx=Stage(registry,peer,0xe,input,&facts);
    facts.available=0;facts.host_id=400;
    CHECK(tx.facts()->host_id==200 && tx.facts()->available==BS_FACT_EVENT);
    const int denied=Inspect(tx);CHECK(denied==BS_DROP);
    CHECK(registry.Commit(tx,denied,publication)==Status::Ok);
    CHECK(publication.decision==BS_DROP && publication.bytes.empty());

    
    input.assign(20,0);fixture::Put<u32>(input,0,6);
    tx=Stage(registry,peer,0xe,input);CHECK(Inspect(tx)==BS_ALLOW);
    const PeerIdentity identity{400,500};
    CHECK(registry.ReplaceSession({2,100,200,300},&identity,1)==Status::Ok);
    CHECK(registry.Commit(tx,BS_ALLOW,publication)==Status::Stale);
    CHECK(publication.decision==BS_ERROR && publication.bytes.empty() && !tx.valid());
}
}
int main() {
    PositionPublication(); AnimationFactsAndErrors(); NpcAndStop(); EventPublicationScope();
    std::cout << "{\"suite\":\"snapshot_kernel_handoff\",\"result\":\"PASS\",\"checks\":" << checks
              << ",\"groups\":4,\"native_execution\":false,\"live_binding\":false}\n";
    return 0;
}
