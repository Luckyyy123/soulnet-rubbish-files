#include "rf/raw_receive_chain.hpp"
#include "rf/raw_presence_scheduler.hpp"
#include <cstring>
#include <new>

namespace rf {
namespace {
std::mutex publication;
std::shared_ptr<RawReceiveChain> published, retiring;
std::atomic<bool> has_chain{false};
thread_local RawCall* current=nullptr;
constexpr u32 MaxCalls=64;
}
struct RawCall { std::shared_ptr<RawReceiveChain> chain; u64 membership;u64 caller_session_tag;u32 decision=BS_UNCOVERED; };
RawIngressStatus CheckRawIngress(const u8* wire,u32 capacity,u32 length,
        const RawIngressPolicy& policy) noexcept {
    if(policy.max_wire_bytes<2 || policy.max_wire_bytes>handoff::MaxPayload)
        return RawIngressStatus::InvalidPolicy;
    if(!wire || !length || length>capacity || length>handoff::MaxPayload)
        return RawIngressStatus::InvalidBounds;
    
    if(length>policy.max_wire_bytes)return RawIngressStatus::OverLimit;
    
    constexpr u8 DeniedCtPrefix[]{0x4e,0x58,0x52,0x56,0x05,0x84,0x0f};
    if(policy.reject_ct_prefix && length>=sizeof(DeniedCtPrefix) &&
       std::memcmp(wire,DeniedCtPrefix,sizeof(DeniedCtPrefix))==0)
        return RawIngressStatus::DeniedPrefix;
    return RawIngressStatus::Ok;
}
RawReceiveChain::RawReceiveChain(RawBinding b):binding_(std::move(b)) {}
bool RawReceiveChain::valid() const noexcept {
    return !stopped_.load() && binding_.object && binding_.original && binding_.binding_generation && binding_.owner && binding_.codec;
}
handoff::Status RawReceiveChain::Changed(handoff::Status status) {
    if(status!=handoff::Status::Ok)return status;
    const u64 before=membership_.load();
    if(before==~u64{0}){stopped_.store(true);registry_.Stop();return handoff::Status::Exhausted;}
    membership_.store(before+1);return status;
}
handoff::Status RawReceiveChain::ReplaceSession(const handoff::SessionValue& s,
        const handoff::PeerIdentity* peers,u32 count) {
    if(current)return handoff::Status::Unavailable;
    std::lock_guard<std::mutex> lock(records_);
    if(stopped_.load())return handoff::Status::Stopped;
    if(count>DEFENSE_PEERS || (count && !peers))return handoff::Status::Invalid;
    const auto result=Changed(registry_.ReplaceSession(s,peers,count));
    if(result==handoff::Status::Ok){session_=s;members_={};for(u32 i=0;i<count;++i)members_[i]=peers[i];}
    return result;
}
handoff::Status RawReceiveChain::InvalidateSession(u64 expected_epoch,u64 expected_lobby) {
    if(current)return handoff::Status::Unavailable;
    std::lock_guard<std::mutex> lock(records_);
    if(stopped_.load())return handoff::Status::Stopped;
    if(!expected_epoch || !expected_lobby)return handoff::Status::Invalid;
    if(session_.epoch!=expected_epoch || session_.lobby!=expected_lobby)return handoff::Status::Stale;
    registry_.Invalidate();
    session_={};members_={};
    return Changed(handoff::Status::Ok);
}
handoff::Status RawReceiveChain::OpenPeer(u64 expected_epoch,u64 expected_lobby,
        const handoff::PeerIdentity& p,handoff::PeerHandle& h) {
    h={};
    if(current)return handoff::Status::Unavailable;
    std::lock_guard<std::mutex> lock(records_);
    if(stopped_.load())return handoff::Status::Stopped;
    if(!expected_epoch || !expected_lobby)return handoff::Status::Invalid;
    if(!session_.epoch)return handoff::Status::Unavailable;
    if(session_.epoch!=expected_epoch || session_.lobby!=expected_lobby)return handoff::Status::Stale;
    const auto result=Changed(registry_.OpenPeer(p,h));
    if(result==handoff::Status::Ok){
        for(auto& member:members_)if(member.steam_id==p.steam_id || member.transport==p.transport)member={};
        for(auto& member:members_)if(!member.steam_id){member=p;break;}
    }
    return result;
}
handoff::Status RawReceiveChain::ClosePeer(const handoff::PeerHandle& h) {
    if(current)return handoff::Status::Unavailable;
    std::lock_guard<std::mutex> lock(records_);
    const auto result=Changed(registry_.ClosePeer(h));
    if(result==handoff::Status::Ok)for(auto& member:members_)
        if(member.steam_id==h.key().steam_id && member.transport==h.key().transport)member={};
    return result;
}
bool RawReceiveChain::StopAndDrain(u32 timeout_ms) {
    if(current)return false;
    { std::lock_guard<std::mutex> lock(admission_); stopped_.store(true); }
    std::unique_lock<std::mutex> lock(admission_);
    if(!drained_.wait_for(lock,std::chrono::milliseconds(timeout_ms),[this]{return active_==0;}))return false;
    lock.unlock();
    { std::lock_guard<std::mutex> records(records_); registry_.Stop(); }
    return true;
}
bool PublishRawChain(const std::shared_ptr<RawReceiveChain>& chain) {
    if(current || !chain || !chain->valid())return false;
    std::lock_guard<std::mutex> lock(publication);
    if(published || retiring)return false;
    std::lock_guard<std::mutex> records(chain->records_);
    std::lock_guard<std::mutex> admission(chain->admission_);
    if(!chain->valid() || !chain->session_.epoch)return false;
    published=chain;has_chain.store(true,std::memory_order_release);return true;
}
bool StopPublishedRawChain(u32 timeout_ms) {
    if(current)return false;
    std::shared_ptr<RawReceiveChain> chain;
    { std::lock_guard<std::mutex> lock(publication);
      if(published)retiring=std::move(published); chain=retiring; }
    if(!chain)return true;
    if(!chain->StopAndDrain(timeout_ms))return false;
    { std::lock_guard<std::mutex> lock(publication);if(retiring==chain){retiring.reset();has_chain.store(false,std::memory_order_release);} }
    return true;
}
handoff::Status InvalidatePublishedRawSession(const std::shared_ptr<RawReceiveChain>& expected,
        u64 expected_epoch,u64 expected_lobby) {
    if(current)return handoff::Status::Unavailable;
    if(!expected || !expected_epoch || !expected_lobby)return handoff::Status::Invalid;
    std::shared_ptr<RawReceiveChain> chain;
    { std::lock_guard<std::mutex> lock(publication);
      if(published && published!=expected)return handoff::Status::Stale;
      chain=published; }
    return chain ? chain->InvalidateSession(expected_epoch,expected_lobby) : handoff::Status::Unavailable;
}
RawCall* AcquireRawCall(void* object,bool* required,u64 caller_session_tag) noexcept {
    if(!required)return nullptr;
    *required=false;
    if(current){*required=true;return nullptr;}
    if(!has_chain.load(std::memory_order_acquire))return nullptr;
    *required=true;
    try {
        std::lock_guard<std::mutex> lock(publication);
        
        
        if(retiring && retiring->binding_.object==object)return nullptr;
        const auto& chain=published;
        if(!chain || chain->binding_.object!=object){*required=false;return nullptr;}
        std::lock_guard<std::mutex> admission(chain->admission_);
        if(chain->stopped_.load() || chain->active_==MaxCalls)return nullptr;
        auto* call=new(std::nothrow) RawCall{chain,chain->membership_.load(),caller_session_tag};
        if(!call)return nullptr;
        ++chain->active_;current=call;return call;
    } catch(...) {return nullptr;}
}
FixedRawReceive RawCallOriginal(const RawCall* call) noexcept {
    return call?call->chain->binding_.original:nullptr;
}
u32 RawCallDecision(const RawCall* call) noexcept {return call?call->decision:static_cast<u32>(BS_UNCOVERED);}
void ReleaseRawCall(RawCall* call) noexcept {
    if(!call)return;
    const auto chain=call->chain;
    { std::lock_guard<std::mutex> lock(chain->admission_);--chain->active_;chain->drained_.notify_all(); }
    current=nullptr;delete call;
}

u32 InspectRawCall(RawCall* call,u8* wire,u32 capacity,u32* received,u64* sender,u32 channel,u32 result) noexcept {
    if(!call || !result)return result;
    const auto chain=call->chain;
    
    
    
    auto reject=[received,call]() noexcept {call->decision=BS_DROP;if(received)*received=0;return 0u;};
    try {
        std::lock_guard<std::mutex> lock(chain->records_);
        if(chain->stopped_.load() || call->membership!=chain->membership_.load())return reject();
        const RawIngressPolicy ingress=RawSupplementActive()?
            RawIngressPolicy{CtStrictRawWireLimit,true}:RawIngressPolicy{handoff::MaxPayload,false};
        if(!received || !sender || CheckRawIngress(wire,capacity,*received,ingress)!=
           RawIngressStatus::Ok)return reject();
        handoff::PeerIdentity identity{};
        for(const auto& member:chain->members_)if(member.steam_id==*sender){identity=member;break;}
        handoff::PeerHandle peer;
        if(chain->registry_.FindPeer(identity,peer)!=handoff::Status::Ok)return reject();
        
        ConnectionState record{};
        if(chain->registry_.CopyPeer(peer,record)!=handoff::Status::Ok ||
           (record.profile.flags&0x1000) || *received<2)return reject();
        const u8 header=wire[0];
        const u8 kind=header&7;
        const bool encrypted=(header&0x40)!=0;
        if(kind>3 || (encrypted && *received<7))return reject();
        
        if(!encrypted) {
            
            
            if(kind<2)return reject();
            if(kind==3 && (record.profile.flags&0x4000)) {
                if(*received<=7)return reject();
                const u8 marker=static_cast<u8>(wire[7]-0x2e);
                if((marker&0xfb)==0)return reject();
            }
            std::lock_guard<std::mutex> publication_lock(chain->admission_);
            if(chain->stopped_.load())return reject();
            call->decision=BS_ALLOW;
            return result;
        }
        RawDecoded decoded;
        const RawCodecContext context{chain->session_,peer.key(),call->caller_session_tag};
        if(!chain->binding_.codec->Decode(context,wire,*received,channel,decoded) || decoded.payload.size()>handoff::MaxPayload)return reject();
        handoff::Transaction tx;
        if(chain->registry_.Begin(peer,decoded.message,decoded.payload.data(),static_cast<u32>(decoded.payload.size()),tx)!=handoff::Status::Ok ||
           chain->registry_.SealFacts(tx,decoded.has_facts?&decoded.facts:nullptr)!=handoff::Status::Ok)return reject();
        
        const int decision=InspectDefensePayload(&tx.candidate(),tx.message(),tx.bytes(),tx.length(),tx.facts());
        handoff::Publication output;
        
        if(chain->registry_.Commit(tx,decision,output)!=handoff::Status::Ok ||
           (output.decision!=BS_ALLOW && output.decision!=BS_MODIFY))return reject();
        std::vector<u8> encoded;
        if(output.decision==BS_MODIFY) {
            if(!chain->binding_.codec->Encode(context,wire,*received,decoded,output.bytes,encoded) || encoded.empty() ||
               encoded.size()>capacity || encoded.size()>ingress.max_wire_bytes ||
               encoded.size()>handoff::MaxPayload)return reject();
        }
        std::lock_guard<std::mutex> publication_lock(chain->admission_);
        if(chain->stopped_.load())return reject();
        
        if(output.decision==BS_MODIFY){std::memcpy(wire,encoded.data(),encoded.size());*received=static_cast<u32>(encoded.size());}
        call->decision=static_cast<u32>(output.decision);
        return result;
    } catch(...) {return reject();}
}
}
