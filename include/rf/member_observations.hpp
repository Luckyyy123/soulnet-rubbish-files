#pragma once
#include "rf/core.h"
#include "rf/critical_damage.hpp"
#include "rf/cheat_reasons.h"
#include <array>
#include <limits>
namespace rf {
enum PeerPhaseFlags : u32 {
    kPhaseConnected     = 1u<<0,
    kPhaseHandshakeDone = 1u<<1,
    kPhasePlayerReady   = 1u<<2,
    kPhaseDisconnecting = 1u<<3,
};



class MemberObservations final {
public:
    
    
    struct Ticket { u64 identity=0, epoch=0, revision=0;bool retained_source=false;const MemberObservations* owner=nullptr;u64 member_generation=0; };
    
    struct BurstWindow {
        u64 start=0;
        unsigned count=0;
        bool Exceeded(u64 now,unsigned limit) noexcept {
            constexpr u64 WindowMs=512;
            if(!count || now-start>=WindowMs){start=now;count=1;return false;}
            if(count>=limit)return true;
            ++count;return false;
        }
    };
    struct Row { u64 identity=0,generation=0,deliveries=0;bool pending=false,active=false,closed=false,joined=false;ConnectionState policy{};int relationship=-1,global_block=-1;u64 auth_owner=0;bool position_observed=false;u32 native_phases=0,auth_log_reason=0;u32 light_detail=0;u64 cheat_reasons=0,light_until_ms=0,display_generation=0;BurstWindow hits{},bullet_messages{};critical::Evidence critical_damage{}; };
    
    bool HitBurstExceeded(const Ticket& t,u64 generation,u64 now) noexcept {
        if(!PolicyState(t))return false;
        auto* row=Find(t.identity);
        if(row->generation!=generation)return false;
        return row->hits.Exceeded(now,17);
    }
    bool BulletBurstExceeded(const Ticket& t,u64 generation,u64 now) noexcept {
        if(!PolicyState(t))return false;
        auto* row=Find(t.identity);
        
        return row->generation==generation && row->bullet_messages.Exceeded(now,6);
    }
    bool HasPosition(const Ticket& t) const noexcept {
        const auto* row=FindValue(t.identity);
        return t.owner==this && t.retained_source && Current(t) &&
            row && !row->closed && row->position_observed;
    }
    critical::Evidence* CriticalEvidence(const Ticket& t) noexcept {
        return PolicyState(t)?&Find(t.identity)->critical_damage:nullptr;
    }
    void MarkPosition(const Ticket& t) noexcept {
        if(PolicyState(t))Find(t.identity)->position_observed=true;
    }
    struct Report {
        u64 epoch=1,revision=0,additions=0,removals=0,clears=0;
        u64 matched=0,unavailable=0,stale=0,full=0;
        u32 active=0,pending=0;
    };
    Ticket Begin(u64 id) const noexcept {return {id,report_.epoch,report_.revision,false,this};}
    
    
    bool BindRetainedRow(Ticket& t) const noexcept {
        if(t.owner!=this || !t.retained_source || !t.identity || !t.epoch || t.member_generation ||
           t.epoch!=report_.epoch || t.revision!=report_.revision)return false;
        const auto* row=FindValue(t.identity);
        if(!row || !row->joined || row->closed || !row->generation)return false;
        t.member_generation=row->generation;return true;
    }
    
    
    
    bool ObserveRetainedDelivery(const Ticket& t) noexcept {
        if(t.owner!=this || !t.retained_source || !t.identity || !t.epoch ||
           !Current(t))return false;
        if(const auto* existing=FindValue(t.identity))return existing->joined && !existing->closed;
        auto* row=Empty();if(!row){++report_.full;return false;}
        BeginJoined(*row,t.identity);
        return true;
    }
    void Lifecycle(u32 kind,u64 id) noexcept {
        
        
        if(kind==1 && id) {
            const auto* existing=FindValue(id);
            if(existing && !existing->closed && existing->joined){++report_.additions;return;}
        }
        Advance();
        if(kind==3){++report_.clears;NewEpoch();return;}
        if(kind==1)++report_.additions;else if(kind==2)++report_.removals;else return;
        if(!id){rows_={};++report_.unavailable;return;}
        auto* row=Find(id);
        
        if(row && kind==2){Close(*row);return;}
        if(!row)row=Empty();
        
        if(!row && kind==1)for(auto& candidate:rows_)if(candidate.closed){row=&candidate;break;}
        if(!row){++report_.full;return;}
        
        
        if(kind==1)BeginJoined(*row,id);
        else {
            *row={};
            row->identity=id;
            Close(*row);
        }
    }
    bool Complete(const Ticket& t,u32 delivered) noexcept {
        
        if(t.owner!=this)return false;
        if(!delivered)return false;
        if(!t.identity || !t.epoch){++report_.unavailable;return false;}
        if(!Current(t)){++report_.stale;return false;}
        auto* row=Find(t.identity);
        
        if(row && row->closed){++report_.stale;return false;}
        
        if(t.retained_source && (!row || !row->joined)){++report_.unavailable;return false;}
        if(!row){row=Empty();if(!row){++report_.full;return false;}
            BeginObservation(*row,t.identity);}
        if(!row->generation){++report_.unavailable;return false;}
        if(t.retained_source && !row->policy.active) {
            row->policy={};row->policy.active=1;row->policy.generation=row->generation;
            row->policy.profile.steam_id=t.identity;row->policy.profile.online_id=-1;
            
            
            row->policy.profile.flags=InitialFlags(*row);
            for(auto& ring:row->policy.profile.rings)ring=0xffffffffu;
            row->policy.protocol.min_ms=(std::numeric_limits<u64>::max)();
            
        }
        Activate(*row);++row->deliveries;++report_.matched;return true;
    }
    ConnectionState* PolicyState(const Ticket& t) noexcept {
        if(t.owner!=this || !t.retained_source || !Current(t))return nullptr;
        auto* row=Find(t.identity);
        return row && row->joined && row->active && !row->closed && row->policy.active &&
            row->policy.generation==row->generation?&row->policy:nullptr;
    }
    
    
    
    void PairDisplayRow(u64 id,const MemberObservations& raw) noexcept {
        auto* row=Find(id);const auto* target=raw.FindValue(id);
        if(row && row->joined && !row->closed && !row->display_generation &&
           target && target->joined && !target->closed)row->display_generation=target->generation;
    }
    void NoteLightMismatch(const Ticket& t,u64 generation,u64 now,u32 detail) noexcept {
        if(auto* state=PolicyState(t);state && state->generation==generation){auto* row=Find(t.identity);row->light_detail=detail;row->light_until_ms=now+10000;}
    }
    u64 CommitCheatReasons(const Ticket& t,u64 generation,u64 reasons) noexcept {
        const auto* state=PolicyState(t);
        if(!state || state->generation!=generation || !(state->profile.flags&0x100000u))return 0;
        auto* row=Find(t.identity);
        const u64 selected=reasons&((u64{1}<<BS_CHEAT_REASON_COUNT)-1);
        const auto added=selected&~row->cheat_reasons;
        row->cheat_reasons|=selected;return added;
    }
    
    bool CopyPolicyCandidate(const Ticket& t,ConnectionState& out) const noexcept {
        if(t.owner!=this || !t.retained_source || !Current(t))return false;
        const auto* row=FindValue(t.identity);
        if(!row || !row->joined || row->closed || !row->generation)return false;
        if(row->policy.active){out=row->policy;return out.generation==row->generation;}
        out={};out.active=1;out.generation=row->generation;
        out.profile.steam_id=t.identity;out.profile.online_id=-1;
        
        
        out.profile.flags=InitialFlags(*row);
        for(auto& ring:out.profile.rings)ring=0xffffffffu;
        out.protocol.min_ms=(std::numeric_limits<u64>::max)();return true;
    }
    
    
    void ObserveNativeDequeue(const Ticket& t) noexcept {
        if(t.member_generation && Current(t))Find(t.identity)->native_phases|=kPhaseConnected;
    }
    u32 NativePhases(const Ticket& t) const noexcept {
        if(t.owner!=this || !t.retained_source || !t.epoch || !t.member_generation)return 0;
        
        
        if(!Current(t))return kPhaseDisconnecting;
        return FindValue(t.identity)->native_phases;
    }
    bool Retired(const Ticket& t) const noexcept {
        if(t.owner!=this)return true;
        if(!t.retained_source)return false;
        if(!t.epoch || !Current(t))return true;
        const auto* row=FindValue(t.identity);return row && row->closed;
    }
    void RejectedCompletion(const Ticket& t) noexcept {
        if(t.owner!=this)return;
        if(Retired(t) || !Current(t))++report_.stale;
    }
    void Reset() noexcept {Advance();NewEpoch();}
    Report Read() const noexcept {auto r=report_;for(const auto& row:rows_){if(row.active)++r.active;if(row.pending)++r.pending;}return r;}
    int Relationship(const Ticket& t) const noexcept {
        const auto* row=FindValue(t.identity);
        return t.owner==this && t.retained_source && Current(t) && row && row->joined && !row->closed?row->relationship:-1;
    }
    void CommitRelationship(const Ticket& t,u64 generation,int value) noexcept {
        if(value<0 || !PolicyState(t))return;
        auto* row=Find(t.identity);
        if(row->generation==generation && row->relationship<0)row->relationship=value;
    }
    int GlobalBlock(const Ticket& t) const noexcept {
        const auto* row=FindValue(t.identity);
        return t.owner==this && t.retained_source && Current(t) && row && row->joined && !row->closed?row->global_block:-1;
    }
    void CommitGlobalBlock(const Ticket& t,u64 generation,int value) noexcept {
        if(value<0 || !PolicyState(t))return;
        auto* row=Find(t.identity);
        if(row->generation==generation && row->global_block<0)row->global_block=value;
    }
    
    
    bool CommitPendingBlockValues(const Ticket& t,u64 generation,int relationship,int global) noexcept {
        if(t.owner!=this || !t.retained_source || !Current(t) || !generation)return false;
        auto* row=Find(t.identity);
        if(!row || !row->joined || row->closed || !row->pending || row->active || row->policy.active || row->generation!=generation)return false;
        if(relationship>=0 && row->relationship<0)row->relationship=relationship;
        if(global>=0 && row->global_block<0)row->global_block=global;
        return true;
    }
    
    
    bool RefreshBlockValues(const Ticket& t,u64 generation,u64 owner,int relationship,int owner_relationship,
                            int global,int owner_global) noexcept {
        if(t.owner!=this || !t.retained_source || !Current(t) || !generation)return false;
        auto* row=Find(t.identity);
        if(!row || !row->joined || row->closed || row->generation!=generation || row->auth_owner!=owner)return false;
        if(relationship>=0)row->relationship=relationship;
        if(global>=0)row->global_block=global;
        if(!row->active || !row->policy.active || row->policy.generation!=generation)return true;
        auto& flags=row->policy.profile.flags;
        
        if(relationship>=0)flags=(flags&~0x4000u)|((static_cast<u32>(relationship)-5u<2u)?0x4000u:0u);
        if(owner && (flags&4u)) {
            if(owner==t.identity)flags&=~0x8000u;
            else if(owner_relationship>=0)
                flags=(flags&~0x8000u)|((static_cast<u32>(owner_relationship)-5u<2u)?0x8000u:0u);
        }
        
        if((relationship>=0 && static_cast<u32>(relationship)-5u>=2u && global==1) ||
           (owner && owner!=t.identity && (flags&4u) && owner_relationship>=0 &&
            static_cast<u32>(owner_relationship)-5u>=2u && owner_global==1))flags|=0x10000u;
        return true;
    }
    u64 CurrentAuthGeneration(u64 identity) const noexcept {
        const auto* row=FindValue(identity);
        return row && row->joined && row->active && !row->closed && row->policy.active?row->generation:0;
    }
    bool ObserveLobbyMember(u64 identity,bool initial_snapshot=true) noexcept {
        if(!identity)return false;
        
        
        Lifecycle(1,identity);auto* row=Find(identity);
        if(!row || !row->joined || row->closed || !row->generation)return false;
        if(!row->policy.active) {
            row->policy={};row->policy.active=1;row->policy.generation=row->generation;
            row->policy.profile.steam_id=identity;row->policy.profile.online_id=-1;
            row->policy.profile.flags=InitialFlags(*row);
            for(auto& ring:row->policy.profile.rings)ring=0xffffffffu;
            row->policy.protocol.min_ms=(std::numeric_limits<u64>::max)();
        }
        
        if(initial_snapshot)row->policy.profile.flags|=2u;
        Activate(*row);
        
        return true;
    }
    bool RemoveLobbyMember(u64 identity) noexcept {
        const auto* current=FindValue(identity);
        
        if(!current || !current->active || !current->policy.active ||
           !(current->policy.profile.flags&OriginalActiveFlag))return false;
        Lifecycle(2,identity);
        if(auto* row=Find(identity)) {
            row->auth_owner=0;row->auth_log_reason=0;row->relationship=-1;row->global_block=-1;
        }
        return true;
    }
    bool ApplyAuthResponse(u64 identity,u64 generation,int response,u64 owner,int owner_relationship,int owner_global) noexcept {
        if(response==6 || !generation || CurrentAuthGeneration(identity)!=generation)return false;
        auto* row=Find(identity);
        
        if(response!=0){row->policy.profile.flags|=8;return true;}
        row->auth_owner=owner;row->policy.profile.flags|=4;
        
        row->auth_log_reason=0;
        if(owner!=identity && owner_relationship>=0) {
            if(static_cast<u32>(owner_relationship)-5u<2u) {row->policy.profile.flags|=0x8000;row->auth_log_reason=1;}
            else if(owner_global==1) {row->policy.profile.flags|=0x10000;row->auth_log_reason=2;}
        }
        return true;
    }
    
    
    
    void ExpireGlitching(u64 now_seconds) noexcept {
        for(auto& row:rows_) {
            auto& profile=row.policy.profile;
            if(row.joined && !row.closed && row.policy.active &&
               (profile.flags&0x80001u)==0x80001u &&
               now_seconds-profile.glitch_time_seconds>10u)profile.flags&=~0x80000u;
        }
    }
    template<class Visitor> void VisitJoined(Visitor visit) const noexcept {
        for(u32 i=0;i<rows_.size();++i) {
            const auto& row=rows_[i];
            if(row.identity && row.joined && !row.closed)visit(i+1,row);
        }
    }
    const Row* FindValue(u64 id) const noexcept {for(const auto& r:rows_)if(id && r.identity==id)return &r;return nullptr;}
private:
    void BeginObservation(Row& row,u64 id) noexcept {
        row={};
        row.identity=id;
        row.generation=NextGeneration();
    }
    void BeginJoined(Row& row,u64 id) noexcept {
        BeginObservation(row,id);
        row.joined=true;
        row.pending=true;
    }
    static void Activate(Row& row) noexcept {
        row.pending=false;
        row.active=true;
    }
    static void Close(Row& row) noexcept {
        row.pending=false;
        row.active=false;
        row.closed=true;
        row.joined=false;
        row.policy={};
        row.critical_damage={};row.cheat_reasons=0;row.light_until_ms=0;
    }
    bool Current(const Ticket& t) const noexcept {
        if(t.owner!=this || !t.epoch || t.epoch!=report_.epoch)return false;
        if(!t.member_generation)return t.revision==report_.revision;
        
        
        if(!t.retained_source)return false;
        const auto* row=FindValue(t.identity);
        return row && row->joined && !row->closed && row->generation==t.member_generation;
    }
    static constexpr u32 OriginalActiveFlag=1u;
    static u32 InitialFlags(const Row& row) noexcept {
        
        
        if(row.relationship>=0 && static_cast<u32>(row.relationship)-5u<2u)return OriginalActiveFlag|0x4000u;
        return OriginalActiveFlag|((row.relationship>=0 && row.global_block==1)?0x10000u:0u);
    }
    Row* Find(u64 id) noexcept {for(auto& r:rows_)if(r.identity==id)return &r;return nullptr;}
    Row* Empty() noexcept {for(auto& r:rows_)if(!r.identity)return &r;return nullptr;}
    u64 NextGeneration() noexcept {if(generation_==(std::numeric_limits<u64>::max)())return 0;return ++generation_;}
    void Advance() noexcept {if(report_.revision==(std::numeric_limits<u64>::max)())NewEpoch();else ++report_.revision;}
    void NewEpoch() noexcept {rows_={};report_.revision=0;if(report_.epoch && report_.epoch!=(std::numeric_limits<u64>::max)())++report_.epoch;else report_.epoch=0;}
    std::array<Row,DEFENSE_PEERS> rows_{};Report report_{};u64 generation_=0;
};
}
