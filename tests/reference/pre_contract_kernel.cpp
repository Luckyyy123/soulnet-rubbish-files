// Frozen pre-contract source, 2026-10-29; original SHA256 a654677460861cea7e3d4d1d59928235f54eeb1a23d2bdf62077b10fddea7d6a.
// Test oracle only. Do not update to match production fixes.
/* C++17; defense_kernel.cpp; Windows x64, independent bounded policy kernel. */
#include "rf/defense_kernel.h"
#include "rf/npc_batch_parser.h"
#include "rf/position_animation_decoder.h"
#include "rf/protocol_reply.hpp"
#include "rf/ce_stat_detector.hpp"
#include "rf/item_packet_guard.hpp"
#include <cmath>
#include <array>
#include <cstring>
#include "static_tables.inc"
static_assert(sizeof(BsDefenseFacts)==1456,"Windows x64 value snapshot ABI 1");

namespace rf {
namespace {
constexpr u32 MaxPayload=1024*1024;
// 额外入站策略：禁止远端触发此Anri事件路由；不改本地事件执行或其他31同步。
constexpr u32 BlockedRemoteAnriEvent=13705644;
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
    if(effect==3610 && (peer.armour[1]!=0xdbf88 || peer.armour[2]!=0xdc370 || peer.armour[3]!=0xdc758))peer.flags|=0x100000;
    if(peer.armour[0]!=900000)peer.flags|=0x100000;
}
int Bullet(Packet& packet,u32 length,u32 stride,ConnectionState* peer) noexcept {
    if(length<1 || length>stride*128+1)return BS_DROP;
    const u32 count=packet.Load<u8>(0);
    // 当前魂3 984130仅在解码器耗尽全部字节后应用子弹列表；982ED0
    // 每条3F记录固定D0字节。40对应100字节记录，原版64DC0同样按此步长。
    // 整除会放过不足一条的尾部，甚至把零条+尾部误认成合法空列表。
    // 先核精确总长，再读弹丸ID；格式异常只丢包，不据此标记成员作弊。
    if(count>=128 || length!=1+count*stride)return BS_DROP;
    for(u32 i=0;i<count;++i) {
        const auto id=packet.Load<u32>(i*stride+0xa9);
        for(const auto denied:rf_denied_bullets)if(id==denied) {
            // 原版64B00/64DC0：只有有效列表命中禁止弹丸才标记；格式拒绝不等于作弊。
            if(peer && peer->active)peer->profile.flags|=0x100000;
            return BS_DROP;
        }
    }
    return BS_ALLOW;
}
int Profile(Packet& packet,u32 length,ProfileState& peer,const u8* bytes) noexcept {
    if(length!=0x1a4 || (peer.flags&0x10))return BS_DROP;
    bool changed=false;
    // 排除字段即使很大也不应触发暗改标记；只读当前已校验长度的自有包。
    const auto verdict=stats::Inspect(bytes,length).verdict;
    if(verdict==stats::Verdict::LevelMismatch || verdict==stats::Verdict::AttributeOutOfRange)peer.flags|=0x100000;
    u32 length_name=0;bool bad=false;
    while(length_name<17) {
        const auto ch=packet.Load<u16>(0x5c+length_name*2);
        if(!ch)break;
        if(ch=='<' || ch=='%')bad=true;
        ++length_name;
    }
    if(!length_name)bad=true;
    if(bad) {
        peer.flags|=0x100000;bool ended=false;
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
// 原版621F1..623B7：首次装备包先登记发送方在线号/+4外观位，再访问装备参数。
// 这里只复制已校验长度的本包值；不能拿本机GameDataMan在线号替代发送方。
bool EquipmentIdentity(Packet& packet,ProfileState& peer) noexcept {
    if(!(peer.flags&0x20)) {
        peer.flags|=0x20;peer.online_id=packet.Load<int>(0);
        if(peer.online_id<0){peer.online_id=-1;peer.flags|=0x100000;}
        peer.team=packet.Load<u8>(4);
    }
    // 原版622系前置回写只依赖首次包缓存，不依赖戒指时钟或武器参数。
    // +4是外观位字节，不能混同CT的actor+74阵营类型；只恢复该字节。
    if(peer.team!=packet.Load<u8>(4)){packet.Store<u8>(4,peer.team);return true;}
    return false;
}
// 原版621A0的护甲判定与缓存：四槽值来自已校验的0x90字节包，
// 与武器参数表和戒指时钟无关。参数读取失败不能遮掉龙形态穿甲检查，
// 也不能在已登记0C身份后继续保留默认护甲供Dragon误判。
// 只记录/标记原版异常，不丢包、不踢人、不改变外观位字段。
void EquipmentArmour(Packet& packet,ProfileState& peer) noexcept {
    for(u32 i=0;i<4;++i)peer.armour[i]=packet.Load<u32>(0x3c+i*4);
    if((peer.flags&0x200) && (peer.armour[1]!=0xdbf88 || peer.armour[2]!=0xdc370 || peer.armour[3]!=0xdc758))peer.flags|=0x100000;
    if((peer.flags&0x100) && peer.armour[0]!=900000)peer.flags|=0x100000;
}
// 只要求有效的戒指时钟/设置；武器参数读失败不应停掉原版宠爱切换检测。
// 缓存必须在本轮四槽全部比较完后写入，不能先覆盖再计算变化。
void EquipmentRings(Packet& packet,ProfileState& peer,const EquipmentEnvironment& env) noexcept {
    // 原版623C0先屏蔽四槽高位，计时只比较旧缓存；62A85最后整体写回缓存。
    std::array<u32,4> rings{};
    for(u32 i=0;i<4;++i)rings[i]=packet.Load<u32>(0x50+i*4)&0xfffffff;
    for(u32 i=0;i<4;++i) {
        const auto ring=rings[i];
        if(peer.rings[i]!=0xffffffff && peer.rings[i]!=ring && ring-0x4e3e<4) {
            if(peer.last_ring_change_ms) {
                if(env.now_ms-peer.last_ring_change_ms<3000) {
                    ++peer.ring_changes;
                    // 与原版相同：已有标记也更新时间戳；3000ms恰好到界则走重置。
                    if(peer.ring_changes>2 && env.detect_glitches){peer.flags|=0x80000;peer.glitch_time_seconds=env.now_ms/1000;}
                } else peer.ring_changes=0;
            }
            peer.last_ring_change_ms=env.now_ms;
        }
    }
    std::memcpy(peer.rings,rings.data(),sizeof(peer.rings));
}
// 原版621A0逐槽比较强化级；只使用已确认存在强化行的槽，不把读失败当等级0。
// 包内武器ID缓存不代表参数有效；无08资料时仍不判强化异常。
void EquipmentWeapons(Packet& packet,ProfileState& peer,const EquipmentEnvironment& env) noexcept {
    for(u32 i=0;i<6;++i) {
        peer.weapons[i]=packet.Load<u32>(12+i*4);
        if((peer.flags&0x10) && env.weapon_valid[i] && env.weapon_upgrade[i]>peer.max_upgrade)peer.flags|=0x100000;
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
    // 原版62DC0的这些分支同时置成员100000；未知命令/缺facts/格式错误不补标记。
    const auto cheating=[&]() {if(peer)peer->flags|=0x100000;return BS_DROP;};
    for(const auto& rule:rf_events) {
        if(rule.kind!=kind || rule.a!=a || rule.b!=b || rule.c!=c)continue;
        const auto flags=rule.flags;
        if(flags&2)return cheating();
        if((flags&0x20) && (flags&1))return BS_DROP;
        if(!peer)return BS_UNCOVERED;
        if(flags&0x20) {
            if(!Has(facts,BS_FACT_EVENT) && !Has(facts,BS_FACT_EVENT_HOST))return BS_UNCOVERED;
            return peer->steam_id!=facts->host_id?cheating():BS_ALLOW;
        }
        if(flags&0x40) {
            // 原版63093/63096：区域缺失仍比较发送方与火主，命中直接放行。
            // 这是两个独立豁免；缺地图不能遮掉已经确认的火主来源。
            if((Has(facts,BS_FACT_EVENT) || Has(facts,BS_FACT_EVENT_HOST)) && peer->steam_id==facts->host_id)return BS_ALLOW;
            if(!Has(facts,BS_FACT_EVENT) && !Has(facts,BS_FACT_EVENT_MAP))return BS_UNCOVERED;
            if(facts->local_map_area<55 && ((0x60880000000000ULL>>facts->local_map_area)&1))return BS_ALLOW;
            if(!Has(facts,BS_FACT_EVENT) && !Has(facts,BS_FACT_EVENT_HOST))return BS_UNCOVERED;
            return peer->steam_id==facts->host_id?BS_ALLOW:cheating();
        }
        if(peer->online_id<0)return BS_DROP;
        if(flags&0x80) {
            if(!Has(facts,BS_FACT_EVENT) && !Has(facts,BS_FACT_EVENT_SESSION_TYPE))return BS_UNCOVERED;
            if(facts->session_type!=12 && (peer->flags&0x800))return cheating();
            peer->flags|=0x800;return BS_ALLOW;
        }
        return (flags&8) && packet.Load<u32>(12)!=static_cast<u32>(peer->online_id)?cheating():BS_ALLOW;
    }
    return BS_DROP;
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
    // 比较NaN时“差值>3”为false，不能用它证明距离正常。
    // 只在双方SID确实对应本机交互后核坐标，不收紧无关目标的原有提前放行。
    for(u32 i=0;i<3;++i) {
        if(!std::isfinite(env.peer_position[i]) || !std::isfinite(env.local_position[i]))return BS_UNCOVERED;
        if(!std::isfinite(packet.Load<float>(peer_offset+i*4)) ||
           !std::isfinite(packet.Load<float>(local_offset+i*4)))return BS_DROP;
    }
    for(u32 i=0;i<3;++i)if(std::fabs(packet.Load<float>(peer_offset+i*4)-env.peer_position[i])>3)return BS_DROP;
    for(u32 i=0;i<3;++i)if(std::fabs(env.peer_position[i]-env.local_position[i])>3)return BS_DROP;
    for(u32 i=0;i<2;++i)if(std::fabs(packet.Load<float>(local_offset+i*4)-env.local_position[i])>3)return BS_DROP;
    return std::fabs(packet.Load<float>(local_offset+8)-env.local_position[2])<=3?BS_ALLOW:BS_DROP;
}
int Position(const u8* bytes,u32 length,ConnectionState* peer) noexcept {
    wire::PositionPacket decoded{};
    if(wire::DecodePosition(bytes,length,decoded)!=wire::DecodeStatus::Complete ||
       !wire::PositionAllowed(decoded))return BS_DROP;
    // Byte validation remains useful before native peer ownership is available.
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
    // 格式与非空列表检查只依赖本包字节；缺少成员或动态来源时也必须执行。
    // 原版64536..64698：历史入库独立于644C8设置/644D1时钟分支。
    // callback 4F85E先置标记，wrapper 644C8/644D1才查设置/取时间。
    // 缺时钟仍执行包内历史判定；不伪造时刻或通知，结果继续UNCOVERED。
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
    if(message==items::Message)return true;
    switch(message) {
    case 1:case 4:case 8:case 0xb:case 0xc:case 0xe:case 0x12:case 0x13:case 0x14:case 0x15:case 0x18:
    case 0x1c:case 0x1f:case 0x24:case 0x27:case 0x31:case 0x3d:case 0x3f:case 0x40:case 0x46:case 0x48:case 0x49:return true;
    default:return false;
    }
}
int InspectDefensePayload(ConnectionState* peer,u32 message,u8* bytes,u32 length,const BsDefenseFacts* facts) noexcept {
    if(!DefenseFactsValid(facts))return BS_ERROR;
    if((length && !bytes) || length>MaxPayload || message>=0x4e)return BS_DROP;
    Packet packet(bytes,length);int result=BS_UNCOVERED;
    // 不使用CT的全拦2C，也不运行独立ID/数量猜测筛选。
    // 拾取请求核对只在consume业务边界执行；raw到达时请求可能尚未发布。
    if(message==items::Message)
        // 仅拒绝已由当前游戏确认的短头/子命令长度错误；不恢复ID/数量猜测或全拦。
        return items::KnownStructureValid(bytes,length)?BS_UNCOVERED:BS_DROP;
    switch(message) {
    // 原版64750/64890的拒绝只读本机/世界事实，不读取发送方成员状态。
    // 成员尚未建立不能跳过这些已取得独立来源的保护；缺来源仍是UNCOVERED。
    case 0x1f:
        if(length!=12)return BS_DROP;
        if(!Has(facts,BS_FACT_LOCAL_ONLINE))return BS_UNCOVERED;
        if(!facts->local_online_valid)return BS_DROP;
        return (static_cast<u32>(packet.Load<u16>(8))&0x7ff)==facts->local_online_id?BS_DROP:BS_ALLOW;
    case 0x31:
        // 格式检查在来源判断前，保留此前不依赖成员/facts的共同下界。
        if(length<0x19 || packet.Load<u16>(0) || packet.Load<u32>(4)!=length-0x18)return BS_DROP;
        // 按规范化路由ID拒绝，不依赖主客身份、地图读取或样本的其他参数。
        // 这是额外加固，不冒充原版的区域白名单；不据此给发送者置作弊标记。
        if(packet.Load<u32>(8)==BlockedRemoteAnriEvent)return BS_DROP;
        if(!Has(facts,BS_FACT_MAP))return BS_UNCOVERED;
        if(!facts->map.is_host)return BS_ALLOW;
        if(!facts->map.valid)return BS_DROP;
        for(const auto& rule:rf_map_events)if(rule.area==facts->map.area && rule.id==packet.Load<u32>(8)) {
            const auto mode=packet.Load<u16>(2);const auto n=packet.Load<u32>(4);
            return (mode==1 && n==8)||(mode==2 && n==12)?BS_ALLOW:BS_DROP;
        }
        return BS_DROP;
    case 1:return Position(bytes,length,peer);
    case 0x18:return Animation(bytes,length,peer,facts);
    case 0x46: {
        // 独立防护：结构安全不依赖成员发布或主机判定；缺facts仍拒绝畸形列表。
        // 权限判断复用既有值策略，不能把格式合法冒充目标权限已覆盖。
        npc::NpcBatch batch{};
        if(npc::DecodeNpcBatch(bytes,length,batch).status!=npc::ParseStatus::Ok)return BS_DROP;
        return npc::InspectNpcBatchValues(bytes,length,facts);
    }
    case 0x1c:
        if(length!=0x78)return BS_DROP;
        if(Has(facts,BS_FACT_LOCAL_ACTOR) &&
           (!facts->local_valid || packet.Load<u16>(4)==facts->local_sid))return BS_DROP;
        // 数量上限只依赖包内字段；即使本机角色尚未发布，也不向下游传递超量值。
        if(packet.Load<u32>(0x10)>=2){packet.Store<u32>(0x10,1);return BS_MODIFY;}
        return Has(facts,BS_FACT_LOCAL_ACTOR)?BS_ALLOW:BS_UNCOVERED;
    case 0xe:result=Event(packet,length,peer && peer->active?&peer->profile:nullptr,facts);break;
    case 0x14:return length==0xb0?BS_ALLOW:BS_DROP;
    case 0x27:return BS_DROP;
    case 0x3f:case 0x40:result=Bullet(packet,length,message==0x3f?0xd0:0x100,peer);break;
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
        // Fixed wire sizes do not require a native peer or dynamic facts.
        if(((message==0xb || message==0x49) && length!=4) ||
           ((message==0x13 || message==0x48) && length!=12) ||
           (message==8 && length!=0x1a4) || (message==0xc && length!=0x90) ||
           (message==0x12 && length!=0x30) || (message==0x1c && length!=0x78) ||
           (message==0x15 && length!=0xc0) || (message==4 && length>0xe0) ||
           (message==0x46 && length<=4))return BS_DROP;
        // 原版4F5B0对FFFF直接返回空，63E50随后拒绝；不依赖世界/火主来源。
        // 哨兵不等于作弊，不设置成员标记，也不触碰正常14伤害与12处决规则。
        if(message==0x15 && packet.Load<u16>(0)==0xffff)return BS_DROP;
        // 原版63B20在发送方在线号/历史坐标之前拒绝本机空角色、空变换。
        // 此终止事实不需要成员位置；有效对象仍走下面原有SID/距离检查。
        if(message==0x12 && Has(facts,BS_FACT_GRAB) && !facts->grab.valid)return BS_DROP;
        if(!peer || !peer->active)return BS_UNCOVERED;
        switch(message) {
        case 8:result=Profile(packet,length,peer->profile,bytes);break;
        case 0xb: {
            if(length!=4)return BS_DROP;
            const auto type=packet.Load<u32>(0),before=peer->character_type;
            if((peer->profile.flags&0x40) && before!=type && !((before==0 && type==8)||(before==8 && type==0))) {
                peer->profile.flags|=0x100000;return BS_DROP;
            }
            if(type>=14 || rf_invalid_roles[type])peer->profile.flags|=0x100000;
            peer->profile.flags|=0x40;peer->character_type=type;result=BS_ALLOW;break;
        }
        case 0xc:
            if(Has(facts,BS_FACT_EQUIPMENT))result=Equipment(packet,length,peer->profile,facts->equipment);
            else {
                // 0E依赖这段包内前置状态，不依赖武器参数查询成功。
                // 护甲判定只需本包；戒指额外要求独立时钟/设置事实。
                // 部分武器只比较已核准槽；外观位缓存/回写独立执行。
                // 只有实际回写才返回MODIFY；未改包仍UNCOVERED，不冒充完整装备覆盖。
                if(EquipmentIdentity(packet,peer->profile))result=BS_MODIFY;
                EquipmentArmour(packet,peer->profile);
                if(Has(facts,BS_FACT_EQUIPMENT_TIMING))
                    EquipmentRings(packet,peer->profile,facts->equipment);
                if(Has(facts,BS_FACT_WEAPON_UPGRADES))
                    EquipmentWeapons(packet,peer->profile,facts->equipment);
            }
            break;
        case 0x12:
            // 原版63B78..63BAC及63CD3：同成员已发布的在线号必须有效，
            // 且处决双方至少一方属于发送者。这些终止拒绝不依赖位置来源。
            // 未见0C不能拿默认-1拒绝；匹配只进入原有距离检查，不新增放行。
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
            // 原版5F414..424先比较本机/火主ID。已确认非火主时不读NPC目标；
            // role权限为零或原版context+18单元非零时也不会拒绝。其余火主
            // 路径仍需完整NPC事实，不能用空集合假装查无目标；仅用于04。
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
             // 原版63ECF/64128：玩家目标，或火主保护NPC的角色权限违规，
             // 都将成员+1A的bit10置位，即100000；其他拒绝不能一概标记。
             if(length==0xc0 && d.target_exists && (d.target_is_player || (d.is_host && d.target_protected && !d.role_allowed)))
                 peer->profile.flags|=0x100000;
             result=length!=0xc0 || d.target_is_player || !d.target_exists ||
                (d.is_host && d.target_protected && (!d.role_allowed || !d.coop_state_exists || !d.target_is_coop_npc))?BS_DROP:BS_ALLOW;}
            break;
        case 0x48:
            if(length!=12)return BS_DROP;
            // 原DLL磁盘6537B/65386在设置关或位未命中时直达65486，返回0；
            // 只有屏蔽分支才落到65481置返回1。旧65330反编译稿的goto不可靠，
            // 不能据此把所有非magic包改为拒绝。发送器保留在protocol_reply.hpp；
            // 本值内核不调用游戏方法；真实49由运行时的当次consume范围另行发送，
            // 不能用此函数单独通过来证明发送已执行或原生provider已保活。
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
    // Stop can disable the runtime while this callback waits for the gate.
    // Retained runtime storage permits the original result to pass through.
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
        // No identity/session/object reads or native parser calls. A future
        // owned snapshot binding must explicitly establish peer prerequisites.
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
