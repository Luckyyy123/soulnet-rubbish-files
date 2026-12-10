#include "rf/cheat_reasons.hpp"
#include "rf/rf_hit_rules.hpp"
#include "rf/rf_bullet_effects.hpp"
#include <cstring>

namespace rf {
namespace {
thread_local CheatReasonScope* current_scope=nullptr;
#if defined(_MSC_VER) && defined(_WIN32)



__declspec(noinline) int InspectWithScopeRestore(ConnectionState* peer,u32 message,u8* bytes,u32 length,
    const BsDefenseFacts* facts,CheatReasonScope* previous) noexcept {
    __try {return InspectDefensePayload(peer,message,bytes,length,facts);}
    __finally {current_scope=previous;}
}
#endif
}
CheatReasonScope::CheatReasonScope(ProfileState* profile,CheatReasonTrace* trace) noexcept
    :profile_(profile),trace_(trace),previous_(current_scope) {current_scope=this;}
CheatReasonScope::~CheatReasonScope() noexcept {current_scope=previous_;}
void MarkCheating(ProfileState& profile,BsCheatReason reason) noexcept {
    profile.flags|=0x100000;
    
    
    if(current_scope && current_scope->profile_==&profile && current_scope->trace_)
        current_scope->trace_->reasons|=CheatReasonBit(reason);
}

int InspectReportedHit(ConnectionState* peer,const u8* bytes,u32 length,std::uintptr_t repository_slot) noexcept {
    if(length!=0xb0 || !bytes)return BS_DROP;
    if(!peer || !peer->active)return BS_ALLOW; 
    int behavior,attack,weapon;
    std::memcpy(&behavior,bytes+64,4);std::memcpy(&attack,bytes+68,4);std::memcpy(&weapon,bytes+112,4);
    unsigned detail=0;
    const auto result=rf_hit::Check(behavior,attack,weapon,&detail);
    if(result==rf_hit::Result::SuspectLight){if(current_scope && current_scope->profile_==&peer->profile && current_scope->trace_){current_scope->trace_->light_detail=detail;current_scope->trace_->suspect_light=true;}}
    else if(result!=rf_hit::Result::Pass){
        const auto reason=result==rf_hit::Result::Spell?BS_CHEAT_SPELL_WEAPON:
            result==rf_hit::Result::Bow?BS_CHEAT_BOW_WEAPON:BS_CHEAT_SKILL_WEAPON;
        MarkCheating(peer->profile,reason);
        return BS_DROP;
    }
    
    
    if((bytes[0x3b]&2u)!=0){
        rf::BulletHitEffects effects{};
        std::memcpy(effects.data(),bytes+0x4c,sizeof(effects));
        if(rf::LoadedBulletEffectsMismatch(repository_slot?repository_slot:rf::CurrentRepositorySlot(),attack,effects))
            return BS_DROP;
    }
    return BS_ALLOW;
}
int InspectDefensePayloadExplained(ConnectionState* peer,u32 message,u8* bytes,u32 length,
    const BsDefenseFacts* facts,CheatReasonTrace* trace) noexcept {
    if(trace)*trace={};
#if defined(_MSC_VER) && defined(_WIN32)
    auto* const previous=current_scope;
#endif
    CheatReasonScope scope(peer?&peer->profile:nullptr,trace);
#if defined(_MSC_VER) && defined(_WIN32)
    return InspectWithScopeRestore(peer,message,bytes,length,facts,previous);
#else
    return InspectDefensePayload(peer,message,bytes,length,facts);
#endif
}
}
