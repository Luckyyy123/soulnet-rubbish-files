#include "rf/spatial_distance.h"

#include "rf/defense_kernel.h"
#include "rf/message_contracts.hpp"
#include "rf/contract_journal.hpp"
#include "rf/npc_batch_parser.h"
#include "rf/position_animation_decoder.h"
#include "rf/protocol_reply.hpp"
#include "rf/ce_stat_detector.hpp"
#include "rf/cheat_reasons.hpp"
#include "rf/item_packet_guard.hpp"
#include <cmath>
#include <array>
#include <cstring>
#include "static_tables.inc"
static_assert(sizeof(BsDefenseFacts)==1456,"Windows x64 value snapshot ABI 1");

namespace rf {
namespace {
constexpr u32 MaxPayload=1024*1024;

class Packet {
public:
    Packet(u8* data,u32 length):data_(data),length_(length){}
    template<class T> T Load(u32 at) noexcept {
        T value{};
        
        if(at>length_ || sizeof(T)>length_-at) valid_=false;
        else std::memcpy(&value,data_+at,sizeof(T));
        return value;
    }
    template<class T> void Store(u32 at,T value) noexcept {
        
        if(at>length_ || sizeof(T)>length_-at) valid_=false;
        else std::memcpy(data_+at,&value,sizeof(T));
    }
    bool Valid() const noexcept {return valid_;}
private:
    u8* data_;u32 length_;bool valid_=true;
};
bool Has(const BsDefenseFacts* facts,u32 mask) noexcept {return facts && (facts->available&mask)==mask;}
void Dragon(u32 effect,bool batch,ProfileState& peer) noexcept {
    if(effect!=3600 && effect!=3610)return;
    peer.flags|=0x100;if(effect==3610)peer.flags|=0x200;
    if(batch || !(peer.flags&0x20))return;
    if(effect==3610 && (peer.armour[1]!=0xdbf88 || peer.armour[2]!=0xdc370 || peer.armour[3]!=0xdc758))MarkCheating(peer,BS_CHEAT_DRAGON_ARMOUR);
    if(peer.armour[0]!=900000)MarkCheating(peer,BS_CHEAT_DRAGON_ARMOUR);
}

int Profile(Packet& packet,u32 length,ProfileState& peer,const u8* bytes) noexcept {
    if(length!=0x1a4 || (peer.flags&0x10))return BS_DROP;
    bool changed=false;
    
    const auto verdict=stats::Inspect(bytes,length).verdict;
    if(verdict==stats::Verdict::LevelMismatch)MarkCheating(peer,BS_CHEAT_LEVEL_MISMATCH);
    else if(verdict==stats::Verdict::AttributeOutOfRange)MarkCheating(peer,BS_CHEAT_ATTRIBUTE_RANGE);
    u32 length_name=0;bool bad=false;
    while(length_name<17) {
        const auto ch=packet.Load<u16>(0x5c+length_name*2);
        if(!ch)break;
        if(ch=='<' || ch=='%')bad=true;
        ++length_name;
    }
    if(!length_name)bad=true;
    if(bad) {
        MarkCheating(peer,length_name?BS_CHEAT_UNSAFE_NAME:BS_CHEAT_EMPTY_NAME);bool ended=false;
        for(u32 i=0;i<17;++i) {
            const u16 ch=ended?0:rf_safe_name[i];
            packet.Store<u16>(0x5c+i*2,ch);if(!ch)ended=true;
        }
        changed=true;
    }
    for(u32 i=0;i<16;++i) {
        const auto nibble=static_cast<u32>((peer.steam_id>>((15-i)*4))&15);
        const auto ch=static_cast<u16>(nibble<10?'0'+nibble:'a'+nibble-10);
        if(packet.Load<u16>(0x7e+i*2)!=ch)changed=true;
        packet.Store<u16>(0x7e+i*2,ch);
    }
    for(u32 i=0;i<17;++i)peer.name[i]=packet.Load<u16>(0x5c+i*2);
    peer.soul_level=packet.Load<u16>(0x54);peer.max_upgrade=packet.Load<u8>(0x194);peer.role=packet.Load<u8>(0x58);
    peer.flags=(peer.flags&~0x810U)|0x10;
    return changed?BS_MODIFY:BS_ALLOW;
}


bool EquipmentIdentity(Packet& packet,ProfileState& peer) noexcept {
    if(!(peer.flags&0x20)) {
        peer.flags|=0x20;peer.online_id=packet.Load<int>(0);
        if(peer.online_id<0){peer.online_id=-1;MarkCheating(peer,BS_CHEAT_INVALID_ONLINE_ID);}
        peer.team=packet.Load<u8>(4);
    }
    
    // Payload+0x4 stores appearance bits. Actor+0x74 stores faction.
    if(peer.team!=packet.Load<u8>(4)){packet.Store<u8>(4,peer.team);return true;}
    return false;
}




void EquipmentArmour(Packet& packet,ProfileState& peer) noexcept {
    for(u32 i=0;i<4;++i)peer.armour[i]=packet.Load<u32>(0x3c+i*4);
    if((peer.flags&0x200) && (peer.armour[1]!=0xdbf88 || peer.armour[2]!=0xdc370 || peer.armour[3]!=0xdc758))MarkCheating(peer,BS_CHEAT_DRAGON_ARMOUR);
    if((peer.flags&0x100) && peer.armour[0]!=900000)MarkCheating(peer,BS_CHEAT_DRAGON_ARMOUR);
}


void EquipmentRings(Packet& packet,ProfileState& peer,const EquipmentEnvironment& env) noexcept {
    
    std::array<u32,4> rings{};
    for(u32 i=0;i<4;++i)rings[i]=packet.Load<u32>(0x50+i*4)&0xfffffff;
    for(u32 i=0;i<4;++i) {
        const auto ring=rings[i];
        if(peer.rings[i]!=0xffffffff && peer.rings[i]!=ring && ring-0x4e3e<4) {
            if(peer.last_ring_change_ms) {
                if(env.now_ms-peer.last_ring_change_ms<3000) {
                    ++peer.ring_changes;
                    
                    if(peer.ring_changes>2 && env.detect_glitches){peer.flags|=0x80000;peer.glitch_time_seconds=env.now_ms/1000;}
                } else peer.ring_changes=0;
            }
            peer.last_ring_change_ms=env.now_ms;
        }
    }
    std::memcpy(peer.rings,rings.data(),sizeof(peer.rings));
}


void EquipmentWeapons(Packet& packet,ProfileState& peer,const EquipmentEnvironment& env) noexcept {
    for(u32 i=0;i<6;++i) {
        peer.weapons[i]=packet.Load<u32>(12+i*4);
        if((peer.flags&0x10) && env.weapon_valid[i] && env.weapon_upgrade[i]>peer.max_upgrade)MarkCheating(peer,BS_CHEAT_WEAPON_UPGRADE);
    }
}
int Equipment(Packet& packet,u32 length,ProfileState& peer,const EquipmentEnvironment& env) noexcept {
    if(length!=0x90)return BS_DROP;
    const bool changed=EquipmentIdentity(packet,peer);
    EquipmentRings(packet,peer,env);
    EquipmentArmour(packet,peer);
    EquipmentWeapons(packet,peer,env);
    return changed?BS_MODIFY:BS_ALLOW;
}

int Event(Packet& packet,u32 length,ProfileState* peer,const BsDefenseFacts* facts) noexcept {
    if(length!=20)return BS_DROP;
    const auto kind=packet.Load<u32>(0);
    if(kind==6)return BS_ALLOW;
    if(kind>=58)return BS_DROP;
    const auto a=packet.Load<u32>(4);
    auto b=packet.Load<u32>(8),c=packet.Load<u32>(12);
    if((0x40080300000000ULL>>kind)&1){b=0;c=0;}
    else if((0x200000000001000ULL>>kind)&1)c=0;
    
    const auto cheating=[&](BsCheatReason reason) {if(peer)MarkCheating(*peer,reason);return BS_DROP;};
    for(const auto& rule:rf_events) {
        if(rule.kind!=kind || rule.a!=a || rule.b!=b || rule.c!=c)continue;
        const auto flags=rule.flags;
        if(flags&2)return cheating(BS_CHEAT_FORBIDDEN_EVENT);
        if((flags&0x20) && (flags&1))return BS_DROP;
        if(!peer)return BS_UNCOVERED;
        if(flags&0x20) {
            if(!Has(facts,BS_FACT_EVENT) && !Has(facts,BS_FACT_EVENT_HOST))return BS_UNCOVERED;
            return peer->steam_id!=facts->host_id?cheating(BS_CHEAT_EVENT_HOST_ONLY):BS_ALLOW;
        }
        if(flags&0x40) {
            
            
            if((Has(facts,BS_FACT_EVENT) || Has(facts,BS_FACT_EVENT_HOST)) && peer->steam_id==facts->host_id)return BS_ALLOW;
            if(!Has(facts,BS_FACT_EVENT) && !Has(facts,BS_FACT_EVENT_MAP))return BS_UNCOVERED;
            if(facts->local_map_area<55 && ((0x60880000000000ULL>>facts->local_map_area)&1))return BS_ALLOW;
            if(!Has(facts,BS_FACT_EVENT) && !Has(facts,BS_FACT_EVENT_HOST))return BS_UNCOVERED;
            return peer->steam_id==facts->host_id?BS_ALLOW:cheating(BS_CHEAT_EVENT_PERMISSION);
        }
        if(peer->online_id<0)return BS_DROP;
        if(flags&0x80) {
            if(!Has(facts,BS_FACT_EVENT) && !Has(facts,BS_FACT_EVENT_SESSION_TYPE))return BS_UNCOVERED;
            if(facts->session_type!=12 && (peer->flags&0x800))return cheating(BS_CHEAT_DUPLICATE_DEATH);
            peer->flags|=0x800;return BS_ALLOW;
        }
        return (flags&8) && packet.Load<u32>(12)!=static_cast<u32>(peer->online_id)?cheating(BS_CHEAT_EVENT_NETWORK_ID):BS_ALLOW;
    }
    return BS_DROP;
}

bool GrabTransformsFinite(Packet& packet) noexcept {
    for(u32 offset=0;offset<32;offset+=sizeof(u32))
        if((packet.Load<u32>(offset)&0x7f800000u)==0x7f800000u)return false;
    return true;
}
int Grab(Packet& packet,u32 length,const GrabEnvironment& env) noexcept {
    if(length!=0x30 || !env.valid || env.online_id<0)return BS_DROP;
    const u32 sid=(env.online_id&0x7ff)|0xd000;
    u32 peer_offset=0,local_offset=16;
    if(sid==packet.Load<u16>(0x20)) {
        if(env.local_sid!=packet.Load<u16>(0x22))return BS_ALLOW;
    } else {
        if(sid!=packet.Load<u16>(0x22))return BS_DROP;
        if(env.local_sid!=packet.Load<u16>(0x20))return BS_ALLOW;
        peer_offset=16;local_offset=0;
    }
    
    if(!wire::ValidSpatialBits(packet.Load<u32>(12)) || !wire::ValidSpatialBits(packet.Load<u32>(28)))return BS_DROP;
    
    
    for(u32 i=0;i<3;++i) {
        if(!std::isfinite(env.peer_position[i]) || !std::isfinite(env.local_position[i]))return BS_UNCOVERED;
        if(!wire::ValidSpatialBits(packet.Load<u32>(peer_offset+i*4)) ||
           !wire::ValidSpatialBits(packet.Load<u32>(local_offset+i*4)))return BS_DROP;
    }
    
    const float second[]{packet.Load<float>(16),packet.Load<float>(20),packet.Load<float>(24)};
    return rf_throw_too_far(env.peer_position,env.local_position,second)?BS_DROP:BS_ALLOW;
}
int Position(const u8* bytes,u32 length,ConnectionState* peer) noexcept {
    wire::PositionPacket decoded{};
    if(wire::DecodePosition(bytes,length,decoded)!=wire::DecodeStatus::Complete ||
       !wire::PositionAllowed(decoded))return BS_DROP;
    
    if(!peer || !peer->active)return BS_UNCOVERED;
    static_assert(sizeof(peer->position.xyz)==sizeof(decoded.value.xyz_bits));
    std::memcpy(peer->position.xyz,decoded.value.xyz_bits.data(),sizeof(peer->position.xyz));
    peer->position.state_a=decoded.value.state_a;
    peer->position.state_b=decoded.value.state_b;
    return BS_ALLOW;
}

int Animation(const u8* bytes,u32 length,ConnectionState* selected,const BsDefenseFacts* facts) noexcept {
    wire::AnimationPacket decoded{};
    if(wire::DecodeAnimation(bytes,length,decoded)!=wire::DecodeStatus::Complete ||
       !wire::AnimationAllowed(decoded))return BS_DROP;
    
    
    
    
    if(!selected || !selected->active)return BS_UNCOVERED;
    const bool have_timing=Has(facts,BS_FACT_EQUIPMENT);
    auto& peer=*selected;
    auto& history=peer.animation;
    if(history.count>8)return BS_ERROR;
    if(history.count>1 && (peer.profile.flags&0x20)) {
        const auto previous=history.rows[history.count-1][0];
        if(previous==0x831 || previous==0x979 || previous==0xab9) {
            for(u32 i=0;i<decoded.count;++i)if(static_cast<u16>(decoded.values[i])==0x787) {
                peer.profile.flags|=0x80000;
                if(have_timing && facts->equipment.detect_glitches)
                    peer.profile.glitch_time_seconds=facts->equipment.now_ms/1000;
                break;
            }
        }
    }
    u16 row[8]{};
    const u32 retained=decoded.count<7?decoded.count:7;
    for(u32 i=0;i<retained;++i)row[i]=static_cast<u16>(decoded.values[i]);
    if(history.count==8) {
        for(u32 i=0;i<7;++i)std::memcpy(history.rows[i],history.rows[i+1],sizeof(row));
    } else ++history.count;
    std::memcpy(history.rows[history.count-1],row,sizeof(row));
    return have_timing?BS_ALLOW:BS_UNCOVERED;
}
void EndNative(void* context,DatagramAdapter*) {
    auto* runtime=static_cast<FixedExperimental*>(context);runtime->leave(&runtime->gate);
}
}
bool DefenseFactsValid(const BsDefenseFacts* facts) noexcept {
    if(!facts)return true;
    if(facts->size!=sizeof(*facts) || facts->version!=1 || facts->reserved || (facts->available&~static_cast<u32>(BS_FACT_SUPPORTED_MASK)) || facts->target_count>64)return false;
    if((facts->available&BS_FACT_EVENT) && (facts->local_map_area>255 || facts->session_type>255))return false;
    if((facts->available&BS_FACT_EVENT_MAP) && facts->local_map_area>255)return false;
    if((facts->available&BS_FACT_EVENT_SESSION_TYPE) && facts->session_type>255)return false;
    if((facts->available&BS_FACT_EVENT_HOST) && !facts->host_id)return false;
    if((facts->available&BS_FACT_NPC_HOST_ROLE) && (!facts->host_id || facts->npc_is_host>1))return false;
    if((facts->available&BS_FACT_NPC_ROLE_PERMISSION) && facts->npc_role_allowed>1)return false;
    if((facts->available&BS_FACT_NPC_NATIVE_GATE) && facts->npc_coop_exists>1)return false;
    if(facts->available&BS_FACT_NPC)
        for(u32 i=0;i<facts->target_count;++i)for(u32 j=0;j<i;++j)if(facts->targets[i].sid==facts->targets[j].sid)return false;
    return true;
}
bool DefenseMessageRegistered(u32 message) noexcept {
    return FindMessageContract(message)!=nullptr;
}

int InspectDefensePayload(ConnectionState* peer,u32 message,u8* bytes,u32 length,const BsDefenseFacts* facts) noexcept {
    BsContractDecision contract{};
    
    if(TryInspectMessageContract(peer,message,bytes,length,facts,contract)) {
        PublishContractDecision(message,length,contract);
        return static_cast<int>(contract.decision);
    }
    if(!DefenseFactsValid(facts))return BS_ERROR;
    if((length && !bytes) || length>MaxPayload || message>=0x4e)return BS_DROP;
    Packet packet(bytes,length);int result=BS_UNCOVERED;
    
    
    if(message==items::Message)
        
        return items::KnownStructureValid(bytes,length)?BS_UNCOVERED:BS_DROP;
    switch(message) {
    
    
    case 0x1f:
        if(length!=12)return BS_DROP;
        if(!Has(facts,BS_FACT_LOCAL_ONLINE))return BS_UNCOVERED;
        if(!facts->local_online_valid)return BS_DROP;
        return (static_cast<u32>(packet.Load<u16>(8))&0x7ff)==facts->local_online_id?BS_DROP:BS_ALLOW;
    case 1:return Position(bytes,length,peer);
    case 0x18:return Animation(bytes,length,peer,facts);
    
    case 0x1c:
        if(length!=0x78)return BS_DROP;
        if(Has(facts,BS_FACT_LOCAL_ACTOR) &&
           (!facts->local_valid || packet.Load<u16>(4)==facts->local_sid))return BS_DROP;
        
        if(packet.Load<u32>(0x10)>=2){packet.Store<u32>(0x10,1);return BS_MODIFY;}
        return Has(facts,BS_FACT_LOCAL_ACTOR)?BS_ALLOW:BS_UNCOVERED;
    case 0xe:result=Event(packet,length,peer && peer->active?&peer->profile:nullptr,facts);break;
    
    case 0x14:return InspectReportedHit(peer,bytes,length);
    case 0x27:return BS_DROP;
    
    case 0x24:
        if(length!=12)return BS_DROP;
        {const auto id=packet.Load<u32>(8);if(id==0xc12 || id==0xc14)return BS_DROP;
         if(peer && peer->active)Dragon(id,false,peer->profile);result=BS_ALLOW;}
        break;
    
    case 0x3d:
        if(length<8 || length>=0x27fc0)return BS_DROP;
        result=BS_ALLOW;
        for(u32 i=0;i<length/8;++i) {
            auto id=packet.Load<u32>(i*8+4);
            if(id==0xc12 || id==0xc14){id=0xffffffff;packet.Store<u32>(i*8+4,id);result=BS_MODIFY;}
            if(peer && peer->active)Dragon(id,true,peer->profile);
        }
        break;
    default:
        
        if(!DefenseMessageRegistered(message))return BS_ALLOW;
        
        if(((message==0xb || message==0x49) && length!=4) ||
           ((message==0x13 || message==0x48) && length!=12) ||
           (message==8 && length!=0x1a4) || (message==0xc && length!=0x90) ||
           (message==0x12 && length!=0x30) || (message==0x1c && length!=0x78) ||
           (message==0x15 && length!=0xc0) || (message==4 && length>0xe0) ||
           (message==0x46 && length<=4))return BS_DROP;
        
        
        if(message==0x15 && packet.Load<u16>(0)==0xffff)return BS_DROP;
        
        
        if(message==0x12 && (!GrabTransformsFinite(packet) ||
           (Has(facts,BS_FACT_GRAB) && !facts->grab.valid)))return BS_DROP;
        if(!peer || !peer->active)return BS_UNCOVERED;
        switch(message) {
        case 8:result=Profile(packet,length,peer->profile,bytes);break;
        case 0xb: {
            if(length!=4)return BS_DROP;
            const auto type=packet.Load<u32>(0),before=peer->character_type;
            if((peer->profile.flags&0x40) && before!=type && !((before==0 && type==8)||(before==8 && type==0))) {
                MarkCheating(peer->profile,BS_CHEAT_ROLE_CHANGE);return BS_DROP;
            }
            if(type>=14 || rf_invalid_roles[type])MarkCheating(peer->profile,BS_CHEAT_ILLEGAL_ROLE);
            peer->profile.flags|=0x40;peer->character_type=type;result=BS_ALLOW;break;
        }
        case 0xc:
            if(Has(facts,BS_FACT_EQUIPMENT))result=Equipment(packet,length,peer->profile,facts->equipment);
            else {
                
                
                
                
                if(EquipmentIdentity(packet,peer->profile))result=BS_MODIFY;
                EquipmentArmour(packet,peer->profile);
                if(Has(facts,BS_FACT_EQUIPMENT_TIMING))
                    EquipmentRings(packet,peer->profile,facts->equipment);
                if(Has(facts,BS_FACT_WEAPON_UPGRADES))
                    EquipmentWeapons(packet,peer->profile,facts->equipment);
            }
            break;
        case 0x12:
            
            
            
            if(peer->profile.flags&0x20) {
                if(peer->profile.online_id<0)return BS_DROP;
                const auto sid=(static_cast<u32>(peer->profile.online_id)&0x7ffu)|0xd000u;
                if(packet.Load<u16>(0x20)!=sid && packet.Load<u16>(0x22)!=sid)return BS_DROP;
            }
            if(Has(facts,BS_FACT_GRAB))result=Grab(packet,length,facts->grab);
            break;
        case 0x13:
            if(length!=12)return BS_DROP;
            if((packet.Load<u16>(0)&0xf800)==0xd000){peer->position_flags[0]=packet.Load<u32>(4);peer->position_flags[1]=packet.Load<u32>(8);}
            result=BS_ALLOW;break;
        case 4:
            
            
            
            if(!Has(facts,BS_FACT_NPC)) {
                if(Has(facts,BS_FACT_NPC_HOST_ROLE) &&
                   (!facts->npc_is_host || (Has(facts,BS_FACT_NPC_ROLE_PERMISSION) && !facts->npc_role_allowed) ||
                    (Has(facts,BS_FACT_NPC_NATIVE_GATE) && facts->npc_coop_exists)))result=BS_ALLOW;
                break;
            }
            if(length>0xe0)return BS_DROP;
            result=BS_ALLOW;
            if(facts->npc_is_host)for(u32 i=0;i<length/0x1c;++i) {
                const auto sid=packet.Load<u16>(i*0x1c);
                for(u32 j=0;j<facts->target_count;++j)if(facts->targets[j].sid==sid) {
                    const auto& t=facts->targets[j].state;
                    if(t.exists && !t.is_player && t.is_protected && facts->npc_role_allowed && !facts->npc_coop_exists)result=BS_DROP;
                }
            }
            break;
        case 0x15:
            
            if(!Has(facts,BS_FACT_DAMAGE))break;
            {const auto& d=facts->damage;
             
             
             if(length==0xc0 && d.target_exists && (d.target_is_player || (d.is_host && d.target_protected && !d.role_allowed)))
                 MarkCheating(peer->profile,d.target_is_player?BS_CHEAT_PLAYER_DAMAGE_CHANNEL:BS_CHEAT_PROTECTED_NPC);
             result=length!=0xc0 || d.target_is_player || !d.target_exists ||
                (d.is_host && d.target_protected && (!d.role_allowed || !d.coop_state_exists || !d.target_is_coop_npc))?BS_DROP:BS_ALLOW;}
            break;
        case 0x48:
            if(length!=12)return BS_DROP;
            
            
            
            
            
            if(packet.Load<u32>(0)==0x584e4b59 || !(peer->profile.flags&0x18000)) {
                result=BS_ALLOW;break;
            }
            if(!Has(facts,BS_FACT_BLOCK_SETTINGS))break;
            result=EvaluateProtocolRequest(bytes,length,peer->profile.flags,
                facts->block_flagged!=0,facts->block_cheaters!=0).drop?BS_DROP:BS_ALLOW;
            break;
        case 0x49: {
            if(length!=4)return BS_DROP;
            if(!(peer->profile.flags&0x40000))return BS_ALLOW;
            if(!Has(facts,BS_FACT_CLOCK))break;
            auto& state=peer->protocol;
            if(state.history_count>64)return BS_ERROR;
            const u64 elapsed=facts->equipment.now_ms-state.sent_ms;
            state.flags=peer->profile.flags;state.last_ms=elapsed;
            if(elapsed<state.min_ms)state.min_ms=elapsed;if(elapsed>state.max_ms)state.max_ms=elapsed;
            if(state.samples)state.average_ms=state.total_ms/state.samples;
            if(state.history_count==64){for(u32 i=0;i<63;++i)state.history[i]=state.history[i+1];state.history[63]=static_cast<u32>(elapsed);}
            else state.history[state.history_count++]=static_cast<u32>(elapsed);
            state.total_ms+=elapsed;++state.samples;state.flags&=~0x40000U;peer->profile.flags=state.flags;result=BS_DROP;break;
        }
        default:break;
        }
        break;
    }
    
    return packet.Valid()?result:BS_DROP;
}
u32 ConsumeRewrittenDefense(void* manager,void* identity,u32 message,u8* packet,u32 capacity,
    FixedExperimental* runtime,NativeConsumeCleanup* cleanup,NativeDefenseResult* observation,
    const std::atomic<u64>* generation,u64 expected_generation) {
    if(!runtime || !cleanup || !observation || !runtime->basic.original)return 0;
    *observation={};const auto revision=runtime->revision;
    const u32 received=runtime->basic.original(manager,identity,message,packet,capacity);
    observation->original_bytes=received;observation->returned_bytes=received;
    if(!runtime->basic.enabled || !received || (generation &&
       (!RoutingGenerationActive(expected_generation) || generation->load(std::memory_order_acquire)!=expected_generation)))return received;
    observation->policy_ran=true;
    if(!packet || received>capacity || received>MaxPayload) {
        observation->decision=BS_DROP;observation->returned_bytes=0;return 0;
    }
    runtime->enter(&runtime->gate);
    
    
    if(!runtime->basic.enabled || (generation &&
       (!RoutingGenerationActive(expected_generation) || generation->load(std::memory_order_acquire)!=expected_generation))) {
        observation->policy_ran=false;
        runtime->leave(&runtime->gate);
        return received;
    }
    cleanup->end=EndNative;cleanup->context=runtime;cleanup->adapter=reinterpret_cast<DatagramAdapter*>(runtime);
    ++runtime->seen;
    if(revision!=runtime->revision){observation->decision=BS_DROP;++runtime->dropped;observation->returned_bytes=0;}
    else {
        
        
        ++runtime->unavailable;
        
        observation->decision=InspectDefensePayload(nullptr,message,packet,received,nullptr);
        if(observation->decision==BS_DROP || observation->decision==BS_ERROR){++runtime->dropped;observation->returned_bytes=0;}
        else if(observation->decision==BS_MODIFY)++runtime->modified;
    }
    cleanup->end=nullptr;cleanup->context=nullptr;cleanup->adapter=nullptr;
    runtime->leave(&runtime->gate);
    return observation->returned_bytes;
}
}
