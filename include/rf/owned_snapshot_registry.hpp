#pragma once
#include "rf/defense_kernel.h"
#include <array>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>





namespace rf::handoff {
constexpr u32 MaxPayload = 1024u * 1024u;
enum class Status { Ok, Invalid, Unavailable, Stale, WrongRegistry, Full,
                    Stopped, Exhausted, AllocationFailure };
struct SessionValue { u64 epoch=0, lobby=0, host=0, local_identity=0; };
struct PeerIdentity { u64 steam_id=0, transport=0; };
struct RegistryInstance final {};

class Registry;



class PeerHandle final {
public:
    PeerHandle() = default;
    PeerHandle(const PeerHandle&) = default;
    PeerHandle& operator=(const PeerHandle&) = default;
    PeerHandle(PeerHandle&& other) noexcept
        : instance_(std::move(other.instance_)), key_(other.key_) { other.key_={}; }
    PeerHandle& operator=(PeerHandle&& other) noexcept {
        if(this!=&other) { instance_=std::move(other.instance_); key_=other.key_; other.key_={}; }
        return *this;
    }
    bool valid() const noexcept { return static_cast<bool>(instance_); }
    const BsPeerKey& key() const noexcept { return key_; }
private:
    friend class Registry;
    PeerHandle(const std::shared_ptr<const RegistryInstance>& instance, const BsPeerKey& key) noexcept
        : instance_(instance), key_(key) {}
    std::shared_ptr<const RegistryInstance> instance_;
    BsPeerKey key_{};
};

class Transaction final {
public:
    Transaction() = default;
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    Transaction(Transaction&&) noexcept;
    Transaction& operator=(Transaction&&) noexcept;
    bool valid() const noexcept { return static_cast<bool>(instance_); }
    bool sealed() const noexcept { return valid() && sealed_; }
    u32 message() const noexcept { return message_; }
    u32 length() const noexcept { return static_cast<u32>(bytes_.size()); }
    const SessionValue& session() const noexcept { return session_; }
    const BsPeerKey& key() const noexcept { return key_; }
    ConnectionState& candidate() noexcept { return candidate_; }
    u8* bytes() noexcept { return bytes_.empty() ? nullptr : bytes_.data(); }
    const BsDefenseFacts* facts() const noexcept { return has_facts_ ? &facts_ : nullptr; }
    void Reset() noexcept;
private:
    friend class Registry;
    std::shared_ptr<const RegistryInstance> instance_;
    SessionValue session_{};
    BsPeerKey key_{};
    u64 revision_=0;
    u32 message_=0;
    bool sealed_=false, has_facts_=false;
    ConnectionState candidate_{};
    BsDefenseFacts facts_{};
    std::vector<u8> original_, bytes_;
};

struct Publication {
    BsPeerKey key{};
    u32 message=0;
    int decision=BS_ERROR;
    std::vector<u8> bytes;
};






class Registry final {
public:
    Registry();
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;
    
    
    Status ReplaceSession(const SessionValue&, const PeerIdentity*, u32 count);
    
    
    Status OpenPeer(const PeerIdentity&, PeerHandle&);
    Status ClosePeer(const PeerHandle&);
    Status FindPeer(const PeerIdentity&, PeerHandle&) const;
    Status CopyPeer(const PeerHandle&, ConnectionState&) const;
    
    
    void Invalidate();
    void Stop(); 

    
    
    Status Begin(const PeerHandle&, u32 message, const u8*, u32 length, Transaction&) const;
    
    
    
    Status SealFacts(Transaction&, const BsDefenseFacts*) const;
    
    
    
    
    
    
    Status Commit(Transaction&, int decision, Publication&);
private:
    Status ReadyLocked() const noexcept;
    Status MatchLocked(const PeerHandle&) const noexcept;
    Status MatchLocked(const Transaction&) const noexcept;
    int FindLocked(const BsPeerKey&) const noexcept;
    bool AdvanceLocked() noexcept;
    void ClearLocked() noexcept;
    static ConnectionState InitialPeer(const PeerIdentity&, u64 generation) noexcept;
    std::shared_ptr<const RegistryInstance> instance_;
    mutable std::mutex mutex_;
    SessionValue session_{};
    std::array<ConnectionState, DEFENSE_PEERS> peers_{};
    u64 revision_=0, last_generation_=0;
    bool available_=false, stopped_=false, exhausted_=false;
};
} 
