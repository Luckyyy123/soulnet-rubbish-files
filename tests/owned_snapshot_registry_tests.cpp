#include "rf/owned_snapshot_registry.hpp"
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <new>
#include <thread>
#include <type_traits>

using namespace rf::handoff;
namespace {
unsigned checks=0;
void Check(bool condition, const char* expression, int line) {
    ++checks;
    if(!condition) { std::cerr<<"FAIL line "<<line<<": "<<expression<<'\n'; std::exit(1); }
}
#define CHECK(x) Check((x),#x,__LINE__)
SessionValue Session(u64 epoch=1) { return {epoch,100,200,300}; }
PeerIdentity Identity(u64 id=400, u64 transport=500) { return {id,transport}; }
PeerHandle Setup(Registry& registry) {
    const auto identity=Identity();
    CHECK(registry.ReplaceSession(Session(),&identity,1)==Status::Ok);
    PeerHandle key{};
    CHECK(registry.FindPeer(identity,key)==Status::Ok);
    return key;
}
BsDefenseFacts Facts() {
    BsDefenseFacts facts{}; facts.size=sizeof(facts); facts.version=1;
    return facts;
}
void Empty(const Transaction& tx) {
    CHECK(!tx.valid()); CHECK(!tx.sealed()); CHECK(tx.length()==0);
    CHECK(tx.message()==0); CHECK(tx.key().epoch==0); CHECK(tx.facts()==nullptr);
}
void Empty(const PeerHandle& handle) {
    CHECK(!handle.valid()); CHECK(handle.key().epoch==0);
    CHECK(handle.key().steam_id==0); CHECK(handle.key().transport==0);
    CHECK(handle.key().generation==0);
}
void Empty(const Publication& value) {
    CHECK(value.key.epoch==0); CHECK(value.message==0);
    CHECK(value.decision==BS_ERROR); CHECK(value.bytes.empty());
}
Transaction Begun(Registry& registry,const PeerHandle& key) {
    Transaction tx;
    const u8 bytes[]{1,2,3,4};
    CHECK(registry.Begin(key,0x18,bytes,4,tx)==Status::Ok);
    return tx;
}
Transaction Sealed(Registry& registry,const PeerHandle& key) {
    auto tx=Begun(registry,key);
    CHECK(registry.SealFacts(tx,nullptr)==Status::Ok);
    return tx;
}
void OwnershipAndCommit() {
    Registry registry; auto key=Setup(registry);
    auto tx=Begun(registry,key);
    auto facts=Facts(); facts.available=BS_FACT_NPC|BS_FACT_EVENT;
    facts.host_id=200; facts.target_count=1; facts.targets[0].sid=0xffff;
    facts.targets[0].state.exists=1;
    CHECK(registry.SealFacts(tx,&facts)==Status::Ok);
    facts.targets[0].state.exists=0;
    CHECK(tx.facts()->targets[0].state.exists==1);
    CHECK(tx.session().local_identity==300);
    tx.candidate().position.xyz[0]=42.0f; tx.bytes()[2]=9;
    Publication pub;
    CHECK(registry.Commit(tx,BS_ALLOW,pub)==Status::Ok);
    CHECK(pub.decision==BS_MODIFY); CHECK(pub.bytes==std::vector<u8>({1,2,9,4}));
    CHECK(pub.message==0x18); CHECK(pub.key.generation==key.key().generation);
    Empty(tx);
    ConnectionState peer{};
    CHECK(registry.CopyPeer(key,peer)==Status::Ok); CHECK(peer.position.xyz[0]==42.0f);
    CHECK(registry.Commit(tx,BS_ALLOW,pub)==Status::WrongRegistry); Empty(pub);

    
    tx=Sealed(registry,key); tx.bytes()[0]=77;
    CHECK(registry.Begin(key,1,tx.bytes(),tx.length(),tx)==Status::Ok);
    CHECK(tx.bytes()[0]==77); CHECK(!tx.sealed());
    Transaction moved=std::move(tx); Empty(tx); CHECK(moved.bytes()[0]==77);
    CHECK(registry.SealFacts(moved,nullptr)==Status::Ok);
    CHECK(registry.Commit(moved,BS_ALLOW,pub)==Status::Ok); CHECK(pub.decision==BS_ALLOW);
}
void RejectionState() {
    Registry registry; auto key=Setup(registry); Publication pub;
    for(int decision: {BS_DROP,BS_UNCOVERED}) {
        auto tx=Sealed(registry,key); tx.candidate().profile.flags+=1; tx.bytes()[0]=99;
        CHECK(registry.Commit(tx,decision,pub)==Status::Ok);
        CHECK(pub.bytes.empty()); CHECK(pub.decision==decision);
    }
    ConnectionState peer{};
    CHECK(registry.CopyPeer(key,peer)==Status::Ok); CHECK(peer.profile.flags==2);
    for(int decision: std::array<int,3>{-1,BS_ERROR,9}) {
        auto tx=Sealed(registry,key); tx.candidate().profile.flags=77;
        CHECK(registry.Commit(tx,decision,pub)==Status::Invalid); Empty(tx); Empty(pub);
        CHECK(registry.CopyPeer(key,peer)==Status::Ok); CHECK(peer.profile.flags==2);
    }
    auto tx=Begun(registry,key);
    CHECK(registry.Commit(tx,BS_ALLOW,pub)==Status::Invalid); Empty(tx); Empty(pub);
    for(unsigned field=0;field<4;++field) {
        tx=Sealed(registry,key);
        if(field==0) tx.candidate().active=2;
        if(field==1) ++tx.candidate().profile.steam_id;
        if(field==2) ++tx.candidate().transport;
        if(field==3) ++tx.candidate().generation;
        CHECK(registry.Commit(tx,BS_ALLOW,pub)==Status::Invalid); Empty(pub);
    }
}
void Validation() {
    Registry registry; Transaction tx; Publication pub; ConnectionState peer{};
    PeerHandle key{};
    CHECK(registry.Begin(key,1,nullptr,0,tx)==Status::WrongRegistry); Empty(tx);
    CHECK(registry.ReplaceSession(Session(),nullptr,1)==Status::Invalid);
    CHECK(registry.ReplaceSession({},nullptr,0)==Status::Invalid);
    auto id=Identity(); key=Setup(registry);
    CHECK(registry.ReplaceSession(Session(),&id,1)==Status::Stale);
    CHECK(registry.ReplaceSession(Session(2),&id,DEFENSE_PEERS+1)==Status::Invalid);
    PeerIdentity duplicate[2]{id,id};
    CHECK(registry.ReplaceSession(Session(2),duplicate,2)==Status::Invalid);
    duplicate[1]=Identity(401,500);
    CHECK(registry.ReplaceSession(Session(2),duplicate,2)==Status::Invalid);
    duplicate[1]=Identity(400,501);
    CHECK(registry.ReplaceSession(Session(2),duplicate,2)==Status::Invalid);
    CHECK(registry.OpenPeer({},key)==Status::Invalid); Empty(key);
    CHECK(registry.FindPeer(id,key)==Status::Ok);
    std::vector<u8> maximum(MaxPayload,17);
    CHECK(registry.Begin(key,1,maximum.data(),MaxPayload,tx)==Status::Ok);
    maximum[0]=99; CHECK(tx.bytes()[0]==17);
    CHECK(registry.Begin(key,1,maximum.data(),MaxPayload+1,tx)==Status::Invalid); Empty(tx);
    CHECK(registry.Begin(key,1,nullptr,1,tx)==Status::Invalid); Empty(tx);
    CHECK(registry.Begin(key,1,nullptr,0,tx)==Status::Ok);
    CHECK(registry.SealFacts(tx,nullptr)==Status::Ok);
    CHECK(registry.Commit(tx,BS_ALLOW,pub)==Status::Ok); CHECK(pub.bytes.empty());
    for(unsigned kind=0;kind<12;++kind) {
        auto f=Facts();
        if(kind==0) f.size=0;
        if(kind==1) f.version=2;
        if(kind==2) f.reserved=1;
        
        if(kind==3) f.available=0x80000000u;
        if(kind==4) f.target_count=65;
        if(kind==5) { f.available=BS_FACT_NPC; f.target_count=2; }
        if(kind==6) { f.available=BS_FACT_EVENT; f.host_id=999; }
        if(kind==8) { f.available=BS_FACT_EVENT; f.host_id=200; f.local_map_area=256; }
        if(kind==9) { f.available=BS_FACT_EVENT; f.host_id=200; f.session_type=256; }
        if(kind==10) {f.available=BS_FACT_EVENT_HOST;f.host_id=999;}
        if(kind==11) {f.available=BS_FACT_NPC_HOST_ROLE;f.host_id=999;f.npc_is_host=0;}
        tx=Begun(registry,key);
        if(kind==7) CHECK(registry.SealFacts(tx,nullptr)==Status::Ok);
        CHECK(registry.SealFacts(tx,&f)==Status::Invalid); Empty(tx);
    }
    auto f=Facts(); f.available=BS_FACT_NPC; f.target_count=64;
    for(u32 i=0;i<64;++i) f.targets[i].sid=i;
    tx=Begun(registry,key); CHECK(registry.SealFacts(tx,&f)==Status::Ok);
    CHECK(registry.Commit(tx,BS_ALLOW,pub)==Status::Ok);
    CHECK(registry.ReplaceSession(Session(2),&id,1)==Status::Ok); peer.active=1;
    CHECK(registry.CopyPeer(key,peer)==Status::Stale); CHECK(peer.active==0);
}
void LifecycleFences() {
    Registry registry; auto key=Setup(registry); Publication pub;
    auto old=Sealed(registry,key);
    CHECK(registry.ClosePeer(key)==Status::Ok);
    PeerHandle reopened{};
    CHECK(registry.OpenPeer(Identity(),reopened)==Status::Ok);
    CHECK(reopened.key().generation>key.key().generation);
    CHECK(registry.ClosePeer(key)==Status::Stale);
    CHECK(registry.Commit(old,BS_ALLOW,pub)==Status::Stale); Empty(pub);
    old=Begun(registry,reopened);
    PeerHandle newkey{};
    CHECK(registry.OpenPeer(Identity(),newkey)==Status::Ok);
    CHECK(registry.SealFacts(old,nullptr)==Status::Stale); Empty(old);
    auto first=Sealed(registry,newkey), second=Sealed(registry,newkey);
    CHECK(registry.Commit(first,BS_ALLOW,pub)==Status::Ok);
    CHECK(registry.Commit(second,BS_ALLOW,pub)==Status::Stale); Empty(pub);
    old=Sealed(registry,newkey); registry.Invalidate();
    CHECK(registry.Commit(old,BS_ALLOW,pub)==Status::Unavailable); Empty(pub);
    CHECK(registry.FindPeer(Identity(),key)==Status::Unavailable); Empty(key);
    const auto identity=Identity();
    CHECK(registry.ReplaceSession(Session(),&identity,1)==Status::Stale);
    CHECK(registry.ReplaceSession(Session(2),&identity,1)==Status::Ok);
    CHECK(registry.FindPeer(identity,key)==Status::Ok); CHECK(key.key().epoch==2);
    CHECK(key.key().generation>newkey.key().generation);
    old=Sealed(registry,key);
    CHECK(registry.ReplaceSession(Session(3),&identity,1)==Status::Ok);
    CHECK(registry.Commit(old,BS_ALLOW,pub)==Status::Stale); Empty(pub);
    CHECK(registry.FindPeer(identity,key)==Status::Ok);
    old=Sealed(registry,key); registry.Stop();
    CHECK(registry.Commit(old,BS_ALLOW,pub)==Status::Stopped); Empty(pub);
    CHECK(registry.ReplaceSession(Session(4),&identity,1)==Status::Stopped);
    CHECK(registry.OpenPeer(identity,key)==Status::Stopped); Empty(key);
    registry.Invalidate();
    CHECK(registry.ReplaceSession(Session(5),nullptr,0)==Status::Stopped);
}
void CapacityAndReplacement() {
    Registry registry; std::array<PeerIdentity,DEFENSE_PEERS> ids{};
    for(u32 i=0;i<DEFENSE_PEERS;++i) ids[i]=Identity(1000+i,2000+i);
    CHECK(registry.ReplaceSession(Session(),ids.data(),DEFENSE_PEERS)==Status::Ok);
    PeerHandle key{}; CHECK(registry.FindPeer(ids[0],key)==Status::Ok);
    auto tx=Sealed(registry,key); PeerHandle out=key; Publication pub;
    CHECK(registry.OpenPeer(Identity(9999,8888),out)==Status::Full); Empty(out);
    CHECK(registry.Commit(tx,BS_ALLOW,pub)==Status::Ok);
    CHECK(registry.OpenPeer(Identity(ids[0].steam_id,ids[1].transport),out)==Status::Ok);
    CHECK(registry.FindPeer(ids[0],key)==Status::Stale);
    CHECK(registry.FindPeer(ids[1],key)==Status::Stale);
    CHECK(registry.OpenPeer(Identity(9999,8888),out)==Status::Ok);
    CHECK(registry.ReplaceSession(Session((std::numeric_limits<u64>::max)()),nullptr,0)==Status::Ok);
    CHECK(registry.ReplaceSession(Session(1),nullptr,0)==Status::Stale);
}
void InstanceIdentity() {
    Registry first, second; auto key=Setup(first); auto other=Setup(second);
    CHECK(key.key().generation==other.key().generation);
    auto tx=Sealed(first,key); Publication pub;
    CHECK(second.Commit(tx,BS_ALLOW,pub)==Status::WrongRegistry); Empty(pub); Empty(tx);
    CHECK(first.Commit(tx,BS_ALLOW,pub)==Status::WrongRegistry);
    alignas(Registry) unsigned char storage[sizeof(Registry)];
    Registry* reused=new(storage) Registry();
    key=Setup(*reused); tx=Sealed(*reused,key);
    reused->~Registry();
    reused=new(storage) Registry(); other=Setup(*reused);
    CHECK(key.key().epoch==other.key().epoch); CHECK(key.key().generation==other.key().generation);
    CHECK(reused->Commit(tx,BS_ALLOW,pub)==Status::WrongRegistry); Empty(pub); Empty(tx);
    reused->~Registry();
}
void PeerHandleIdentity() {
    Registry first, second;
    const auto old_handle=Setup(first), current_handle=Setup(second);
    CHECK(old_handle.key().epoch==current_handle.key().epoch);
    CHECK(old_handle.key().steam_id==current_handle.key().steam_id);
    CHECK(old_handle.key().transport==current_handle.key().transport);
    CHECK(old_handle.key().generation==current_handle.key().generation);
    
    ConnectionState peer{}; peer.active=1; peer.profile.flags=99;
    CHECK(second.CopyPeer(old_handle,peer)==Status::WrongRegistry);
    CHECK(peer.active==0); CHECK(peer.profile.flags==0); CHECK(peer.transport==0);
    auto tx=Sealed(second,current_handle);
    CHECK(second.Begin(old_handle,1,nullptr,0,tx)==Status::WrongRegistry); Empty(tx);
    tx=Sealed(second,current_handle); Publication pub;
    CHECK(second.ClosePeer(old_handle)==Status::WrongRegistry);
    CHECK(second.Commit(tx,BS_ALLOW,pub)==Status::Ok);
    CHECK(second.CopyPeer(current_handle,peer)==Status::Ok); CHECK(peer.active==1);
    CHECK(first.CopyPeer(old_handle,peer)==Status::Ok);

    PeerHandle copied=old_handle;
    CHECK(first.CopyPeer(copied,peer)==Status::Ok);
    PeerHandle moved=std::move(copied); Empty(copied);
    CHECK(first.CopyPeer(moved,peer)==Status::Ok);
    copied=std::move(moved); Empty(moved);
    CHECK(first.CopyPeer(copied,peer)==Status::Ok);
    CHECK(first.FindPeer(Identity(9999,8888),copied)==Status::Stale); Empty(copied);
    CHECK(first.ClosePeer(copied)==Status::WrongRegistry);
    peer.active=1;
    CHECK(first.CopyPeer(copied,peer)==Status::WrongRegistry); CHECK(peer.active==0);

    alignas(Registry) unsigned char storage[sizeof(Registry)];
    Registry* reused=new(storage) Registry();
    const auto retired_handle=Setup(*reused);
    reused->~Registry();
    reused=new(storage) Registry(); const auto replacement_handle=Setup(*reused);
    CHECK(retired_handle.key().epoch==replacement_handle.key().epoch);
    CHECK(retired_handle.key().steam_id==replacement_handle.key().steam_id);
    CHECK(retired_handle.key().transport==replacement_handle.key().transport);
    CHECK(retired_handle.key().generation==replacement_handle.key().generation);
    peer.active=1; peer.profile.flags=99;
    CHECK(reused->CopyPeer(retired_handle,peer)==Status::WrongRegistry);
    CHECK(peer.active==0); CHECK(peer.profile.flags==0);
    tx=Sealed(*reused,replacement_handle);
    CHECK(reused->Begin(retired_handle,1,nullptr,0,tx)==Status::WrongRegistry); Empty(tx);
    tx=Sealed(*reused,replacement_handle);
    CHECK(reused->ClosePeer(retired_handle)==Status::WrongRegistry);
    CHECK(reused->Commit(tx,BS_ALLOW,pub)==Status::Ok);
    CHECK(reused->CopyPeer(replacement_handle,peer)==Status::Ok); CHECK(peer.active==1);
    CHECK(reused->ClosePeer(replacement_handle)==Status::Ok);
    CHECK(reused->CopyPeer(replacement_handle,peer)==Status::Stale); CHECK(peer.active==0);
    reused->~Registry();
}
void ThreadedConditionalCommit() {
    Registry registry; const auto key=Setup(registry);
    constexpr unsigned Workers=8;
    std::array<Transaction,Workers> work;
    for(auto& tx:work) { tx=Sealed(registry,key); tx.candidate().profile.flags=123; }
    std::mutex gate; std::condition_variable cv; bool release=false;
    unsigned waiting=0;
    std::array<Status,Workers> results{};
    std::array<std::thread,Workers> threads;
    for(unsigned i=0;i<Workers;++i) threads[i]=std::thread([&,i] {
        { std::unique_lock<std::mutex> lock(gate); ++waiting; cv.notify_all();
          cv.wait(lock,[&] { return release; }); }
        Publication pub; results[i]=registry.Commit(work[i],BS_ALLOW,pub);
    });
    { std::unique_lock<std::mutex> lock(gate); cv.wait(lock,[&] { return waiting==Workers; }); release=true; }
    cv.notify_all(); for(auto& thread:threads) thread.join();
    unsigned committed=0, stale=0;
    for(const auto result:results) { committed+=result==Status::Ok; stale+=result==Status::Stale; }
    CHECK(committed==1); CHECK(stale==Workers-1);
    for(const auto& tx:work) Empty(tx);
    ConnectionState peer{}; CHECK(registry.CopyPeer(key,peer)==Status::Ok); CHECK(peer.profile.flags==123);
    auto tx=Sealed(registry,key); Status stopped_result=Status::Invalid;
    waiting=0; release=false;
    std::thread late([&] {
        { std::unique_lock<std::mutex> lock(gate); waiting=1; cv.notify_all();
          cv.wait(lock,[&] { return release; }); }
        Publication pub; stopped_result=registry.Commit(tx,BS_ALLOW,pub);
    });
    { std::unique_lock<std::mutex> lock(gate); cv.wait(lock,[&] { return waiting==1; }); }
    registry.Stop();
    { std::lock_guard<std::mutex> lock(gate); release=true; }
    cv.notify_all(); late.join(); CHECK(stopped_result==Status::Stopped); Empty(tx);
}
}
int main() {
    static_assert(!std::is_copy_constructible_v<Transaction>);
    static_assert(std::is_nothrow_move_constructible_v<Transaction>);
    static_assert(std::is_trivially_copyable_v<ConnectionState>);
    static_assert(std::is_trivially_copyable_v<BsDefenseFacts>);
    static_assert(!std::is_constructible_v<PeerHandle,BsPeerKey>);
    static_assert(std::is_same_v<decltype(std::declval<PeerHandle&>().key()),const BsPeerKey&>);
    static_assert(std::is_copy_constructible_v<PeerHandle>);
    static_assert(std::is_nothrow_move_constructible_v<PeerHandle>);
    OwnershipAndCommit(); RejectionState(); Validation(); LifecycleFences();
    CapacityAndReplacement(); InstanceIdentity(); PeerHandleIdentity(); ThreadedConditionalCommit();
    std::cout<<"{\"status\":\"PASS\",\"checks\":"<<checks
             <<",\"groups\":8,\"max_payload\":"<<MaxPayload
             <<",\"concurrent_transactions\":8,\"native_execution\":false,\"live_binding\":false}\n";
    return 0;
}
