#include "rf/owned_snapshot_registry.hpp"
#include <algorithm>
#include <limits>
#include <utility>

namespace rf::handoff {
namespace {
constexpr u64 Maximum = (std::numeric_limits<u64>::max)();
bool IdentityValid(const PeerIdentity& v) noexcept { return v.steam_id && v.transport; }
}
void Transaction::Reset() noexcept {
    instance_.reset(); session_={}; key_={}; revision_=0; message_=0;
    sealed_=false; has_facts_=false; candidate_={}; facts_={};
    original_.clear(); bytes_.clear();
}
Transaction::Transaction(Transaction&& other) noexcept { *this=std::move(other); }
Transaction& Transaction::operator=(Transaction&& other) noexcept {
    if(this==&other) return *this;
    instance_=std::move(other.instance_); session_=other.session_; key_=other.key_;
    revision_=other.revision_; message_=other.message_; sealed_=other.sealed_;
    has_facts_=other.has_facts_; candidate_=other.candidate_; facts_=other.facts_;
    original_=std::move(other.original_); bytes_=std::move(other.bytes_);
    other.Reset(); return *this;
}
Registry::Registry() : instance_(std::make_shared<const RegistryInstance>()) {}
Status Registry::ReadyLocked() const noexcept {
    if(stopped_) return Status::Stopped;
    if(exhausted_) return Status::Exhausted;
    return available_ ? Status::Ok : Status::Unavailable;
}
void Registry::ClearLocked() noexcept { available_=false; peers_={}; }
bool Registry::AdvanceLocked() noexcept {
    
    if(revision_==Maximum) { exhausted_=true; ClearLocked(); return false; }
    ++revision_; return true;
}
ConnectionState Registry::InitialPeer(const PeerIdentity& id, u64 generation) noexcept {
    ConnectionState peer{};
    peer.active=1; peer.transport=id.transport; peer.generation=generation;
    peer.profile.steam_id=id.steam_id; peer.profile.online_id=-1;
    for(auto& ring:peer.profile.rings) ring=0xffffffffu;
    peer.protocol.min_ms=Maximum;
    return peer;
}
int Registry::FindLocked(const BsPeerKey& key) const noexcept {
    if(!key.epoch || key.epoch!=session_.epoch) return -1;
    for(u32 i=0;i<DEFENSE_PEERS;++i) {
        const auto& p=peers_[i];
        if(p.active && p.profile.steam_id==key.steam_id &&
           p.transport==key.transport && p.generation==key.generation) return static_cast<int>(i);
    }
    return -1;
}
Status Registry::ReplaceSession(const SessionValue& value, const PeerIdentity* ids, u32 count) {
    if(!value.epoch || !value.lobby || !value.host || !value.local_identity ||
       count>DEFENSE_PEERS || (count && !ids)) return Status::Invalid;
    std::array<PeerIdentity, DEFENSE_PEERS> copied{};
    for(u32 i=0;i<count;++i) {
        copied[i]=ids[i];
        if(!IdentityValid(copied[i])) return Status::Invalid;
        for(u32 j=0;j<i;++j)
            if(copied[i].steam_id==copied[j].steam_id || copied[i].transport==copied[j].transport)
                return Status::Invalid;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if(stopped_) return Status::Stopped;
    if(exhausted_) return Status::Exhausted;
    if(value.epoch<=session_.epoch) return Status::Stale;
    if(static_cast<u64>(count)>Maximum-last_generation_) {
        exhausted_=true; ClearLocked(); return Status::Exhausted;
    }
    if(!AdvanceLocked()) return Status::Exhausted;
    peers_={}; session_=value;
    for(u32 i=0;i<count;++i) peers_[i]=InitialPeer(copied[i],++last_generation_);
    available_=true; return Status::Ok;
}
Status Registry::OpenPeer(const PeerIdentity& id, PeerHandle& out) {
    out={};
    if(!IdentityValid(id)) return Status::Invalid;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto ready=ReadyLocked(); if(ready!=Status::Ok) return ready;
    int slot=-1;
    for(u32 i=0;i<DEFENSE_PEERS;++i)
        if(!peers_[i].active || peers_[i].profile.steam_id==id.steam_id || peers_[i].transport==id.transport) {
            slot=static_cast<int>(i); break;
        }
    if(slot<0) return Status::Full;
    if(last_generation_==Maximum) { exhausted_=true; ClearLocked(); return Status::Exhausted; }
    if(!AdvanceLocked()) return Status::Exhausted;
    for(auto& p:peers_)
        if(p.active && (p.profile.steam_id==id.steam_id || p.transport==id.transport)) p={};
    peers_[static_cast<std::size_t>(slot)]=InitialPeer(id,++last_generation_);
    out=PeerHandle(instance_,{session_.epoch,id.steam_id,id.transport,last_generation_}); return Status::Ok;
}
Status Registry::ClosePeer(const PeerHandle& handle) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto status=MatchLocked(handle); if(status!=Status::Ok) return status;
    const int slot=FindLocked(handle.key_);
    if(!AdvanceLocked()) return Status::Exhausted;
    peers_[static_cast<std::size_t>(slot)]={}; return Status::Ok;
}
Status Registry::FindPeer(const PeerIdentity& id, PeerHandle& out) const {
    out={};
    std::lock_guard<std::mutex> lock(mutex_);
    const auto ready=ReadyLocked(); if(ready!=Status::Ok) return ready;
    for(const auto& p:peers_)
        if(p.active && p.profile.steam_id==id.steam_id && p.transport==id.transport) {
            out=PeerHandle(instance_,{session_.epoch,id.steam_id,id.transport,p.generation}); return Status::Ok;
        }
    return Status::Stale;
}
Status Registry::CopyPeer(const PeerHandle& handle, ConnectionState& out) const {
    out={};
    std::lock_guard<std::mutex> lock(mutex_);
    const auto status=MatchLocked(handle); if(status!=Status::Ok) return status;
    const int slot=FindLocked(handle.key_);
    out=peers_[static_cast<std::size_t>(slot)]; return Status::Ok;
}
void Registry::Invalidate() {
    std::lock_guard<std::mutex> lock(mutex_);
    ClearLocked(); AdvanceLocked();
}
void Registry::Stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    stopped_=true; ClearLocked(); AdvanceLocked();
}
Status Registry::MatchLocked(const PeerHandle& handle) const noexcept {
    if(handle.instance_!=instance_) return Status::WrongRegistry;
    const auto ready=ReadyLocked(); if(ready!=Status::Ok) return ready;
    return FindLocked(handle.key_)>=0 ? Status::Ok : Status::Stale;
}
Status Registry::MatchLocked(const Transaction& tx) const noexcept {
    if(tx.instance_!=instance_) return Status::WrongRegistry;
    const auto ready=ReadyLocked(); if(ready!=Status::Ok) return ready;
    if(tx.revision_!=revision_ || tx.session_.epoch!=session_.epoch || FindLocked(tx.key_)<0)
        return Status::Stale;
    return Status::Ok;
}
Status Registry::Begin(const PeerHandle& handle, u32 message, const u8* bytes,
                       u32 length, Transaction& out) const {
    if(length>MaxPayload || (length && !bytes)) { out.Reset(); return Status::Invalid; }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto status=MatchLocked(handle); if(status!=Status::Ok) { out.Reset(); return status; }
    const int slot=FindLocked(handle.key_);
    try {
        Transaction result;
        if(length) result.original_.assign(bytes,bytes+length);
        result.bytes_=result.original_;
        result.instance_=instance_; result.session_=session_; result.key_=handle.key_;
        result.revision_=revision_; result.message_=message;
        result.candidate_=peers_[static_cast<std::size_t>(slot)];
        out=std::move(result); return Status::Ok;
    } catch(const std::bad_alloc&) { out.Reset(); return Status::AllocationFailure; }
}
Status Registry::SealFacts(Transaction& tx, const BsDefenseFacts* facts) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto status=MatchLocked(tx);
    if(status==Status::Ok && (tx.sealed_ || !rf::DefenseFactsValid(facts) ||
       (facts && (facts->available&(BS_FACT_EVENT|BS_FACT_EVENT_HOST|BS_FACT_NPC_HOST_ROLE)) && facts->host_id!=session_.host))) status=Status::Invalid;
    if(status!=Status::Ok) { tx.Reset(); return status; }
    tx.has_facts_=facts!=nullptr; tx.facts_=facts ? *facts : BsDefenseFacts{};
    tx.sealed_=true; return Status::Ok;
}

Status Registry::Commit(Transaction& tx, int decision, Publication& out) {
    out={};
    std::lock_guard<std::mutex> lock(mutex_);
    auto status=MatchLocked(tx);
    if(status==Status::Ok && (!tx.sealed_ || decision<BS_ALLOW || decision>BS_UNCOVERED ||
       tx.candidate_.active!=1 || tx.candidate_.profile.steam_id!=tx.key_.steam_id ||
       tx.candidate_.transport!=tx.key_.transport || tx.candidate_.generation!=tx.key_.generation))
        status=Status::Invalid;
    if(status!=Status::Ok) { tx.Reset(); return status; }
    if(!AdvanceLocked()) { tx.Reset(); return Status::Exhausted; }
    const int slot=FindLocked(tx.key_);
    peers_[static_cast<std::size_t>(slot)]=tx.candidate_;
    out.key=tx.key_; out.message=tx.message_; out.decision=decision;
    if(decision==BS_ALLOW || decision==BS_MODIFY) {
        if(tx.bytes_!=tx.original_) out.decision=BS_MODIFY;
        out.bytes=std::move(tx.bytes_);
    }
    tx.Reset(); return Status::Ok;
}
} 
