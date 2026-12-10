#include "../../include/rf/spatial_distance.h"




typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

typedef struct EventRule {
    u32 kind, a, b, c, flags;
} EventRule;

typedef struct PeerState {
    u64 steam_id;
    int online_id;
    u32 flags;
} PeerState;

typedef struct EventEnvironment {
    u64 host_id;
    u32 local_map_area;
    u32 session_type;
} EventEnvironment;




int event_policy(const EventRule *rules, u32 count, const u32 *packet,
                 u32 length, PeerState *peer, const EventEnvironment *env)
{
    u32 kind, b, c, f, i;
    if (length != 20) return 1;
    kind=packet[0];
    if (kind==6) return 0;
    if (kind>=58) return 1;
    b=packet[2]; c=packet[3];
    if ((0x40080300000000ULL >> kind)&1) { b=0;c=0; }
    else if ((0x200000000001000ULL >> kind)&1) c=0;
    for(i=0;i<count;i++) {
        if(rules[i].kind!=kind || rules[i].a!=packet[1] ||
           rules[i].b!=b || rules[i].c!=c) continue;
        f=rules[i].flags;
        if(f&2) return 1;
        if(f&0x20) return (f&1) ? 1 : peer->steam_id!=env->host_id;
        if(f&0x40) {
            if(env->local_map_area<55 &&
               ((0x60880000000000ULL>>env->local_map_area)&1)) return 0;
            return peer->steam_id!=env->host_id;
        }
        if(peer->online_id<0) return 1;
        if(f&0x80) {
            if(env->session_type!=12 && (peer->flags&0x800)) return 1;
            peer->flags|=0x800;
            return 0;
        }
        return (f&8) && packet[3]!=(u32)peer->online_id;
    }
    return 1;
}




int bullet_policy(const u8 *packet,u32 length,u32 stride,const u32 *denied,u32 denied_count)
{
    u32 count,i,j,id;
    if(stride!=0xd0 && stride!=0x100) return 1;
    if(length<1 || length>stride*128+1) return 1;
    count=packet[0];
    if(count>=128 || count!=(length-1)/stride) return 1;
    for(i=0;i<count;i++) {
        id=*(const u32 *)(packet+i*stride+0xa9);
        for(j=0;j<denied_count;j++) if(id==denied[j]) return 1;
    }
    return 0;
}






int effect_policy(u8 *packet,u32 length,u32 message)
{
    u32 id,i,changed=0;
    if(message==0x24) {
        if(length!=12) return 1;
        id=*(u32 *)(packet+8);
        return id==0xc12 || id==0xc14;
    }
    if(message!=0x3d || length<8 || length>=0x27fc0) return 1;
    for(i=0;i<length/8;i++) {
        id=*(u32 *)(packet+i*8+4);
        if(id==0xc12 || id==0xc14) {
            *(u32 *)(packet+i*8+4)=0xffffffff;
            changed=2;
        }
    }
    return changed;
}





typedef struct GrabEnvironment {
    u32 valid; int online_id; u32 local_sid;
    float peer_position[3],local_position[3];
} GrabEnvironment;

int grab_policy(const u8 *packet,u32 length,const GrabEnvironment *env)
{
    u32 sid;
    float second[3];
    if(length!=0x30 || !env->valid || env->online_id<0)return 1;
    sid=(env->online_id&0x7ff)|0xd000;
    if(sid==*(const u16 *)(packet+0x20)){
        if(env->local_sid!=*(const u16 *)(packet+0x22))return 0;
    }else{
        if(sid!=*(const u16 *)(packet+0x22))return 1;
        if(env->local_sid!=*(const u16 *)(packet+0x20))return 0;
    }
    for(sid=0;sid<3;++sid)second[sid]=((const float *)(packet+16))[sid];
    return rf_throw_too_far(env->peer_position,env->local_position,second);
}

int position_flags_policy(const u8 *packet,u32 length,u32 *peer_fields)
{
    if(length!=12) return 1;
    if((*(const u16 *)packet&0xf800)==0xd000) {
        peer_fields[0]=*(const u32 *)(packet+4);
        peer_fields[1]=*(const u32 *)(packet+8);
    }
    return 0;
}

int knockback_policy(u8 *packet,u32 length,u32 valid,u32 local_sid)
{
    if(length!=0x78 || !valid || *(u16 *)(packet+4)==local_sid) return 1;
    if(*(u32 *)(packet+0x10)>=2) { *(u32 *)(packet+0x10)=1;return 2; }
    return 0;
}

int kick_policy(const u8 *packet,u32 length,u32 valid,u32 local_online_id)
{
    if(length!=12 || !valid) return 1;
    return (*(const u16 *)(packet+8)&0x7ff)==local_online_id;
}

typedef struct MapEvent {u32 area,id;} MapEvent;
typedef struct MapEnvironment {u32 is_host,valid,area;} MapEnvironment;
int map_event_policy(const u8 *packet,u32 length,const MapEvent *rules,u32 count,
                     const MapEnvironment *env)
{
    u32 n,id,i;
    if(length<0x19 || *(const u16 *)packet) return 1;
    n=*(const u32 *)(packet+4);
    if(n+0x18!=length) return 1;
    if(!env->is_host) return 0;
    if(!env->valid) return 1;
    id=*(const u32 *)(packet+8);
    for(i=0;i<count;i++) if(rules[i].area==env->area && rules[i].id==id) {
        if(*(const u16 *)(packet+2)==1) return n!=8;
        if(*(const u16 *)(packet+2)==2) return n!=12;
        return 1;
    }
    return 1;
}



typedef struct DamageEnvironment {
    u32 target_exists,target_is_player,is_host,target_protected;
    u32 role_allowed,coop_state_exists,target_is_coop_npc;
} DamageEnvironment;
int npc_damage_policy(u32 length,const DamageEnvironment *env)
{
    if(length!=0xc0 || env->target_is_player || !env->target_exists) return 1;
    if(!env->is_host || !env->target_protected) return 0;
    return !env->role_allowed || !env->coop_state_exists || !env->target_is_coop_npc;
}

typedef struct RoleState {u32 flags,character_type;} RoleState;



int role_policy(const u8 *packet,u32 length,RoleState *peer,const u8 *invalid_types)
{
    u32 before,type;
    if(length!=4) return 1;
    type=*(const u32 *)packet;before=peer->character_type;
    if((peer->flags&0x40) && before!=type &&
       !((before==0 && type==8)||(before==8 && type==0))) {
        peer->flags|=0x100000;return 1;
    }
    if(type>=14 || invalid_types[type]) peer->flags|=0x100000;
    peer->flags|=0x40;peer->character_type=type;return 0;
}

typedef struct NativeStream {const u8 *cursor;int remaining;u8 error;u8 pad[3];} NativeStream;
typedef void (*NativeConstructor)(void *);
typedef void (*NativeParser)(void *,NativeStream *);
typedef void (*NativeFree)(void *,void *);
typedef struct PositionState {float xyz[3];u16 state_a,state_b;} PositionState;




int native_position_policy(const u8 *packet,u32 length,PositionState *peer,
                           NativeConstructor construct,u8 *scratch)
{
    NativeStream stream;void *allocation,*owner;NativeParser parse;
    u32 i,position,states;
    for(i=0;i<0x3000;i++)scratch[i]=0;
    construct(scratch);
    stream.cursor=packet;stream.remaining=(int)length;stream.error=0;
    parse=*(NativeParser *)(*(u8 **)(scratch+0x27e0)+0x10);
    parse(scratch+0x27e0,&stream);
    allocation=*(void **)(scratch+0x1d8);
    if(stream.remaining!=8 || stream.error || allocation) {
        if(allocation) {
            owner=*(void **)(scratch+0x1f0);
            (*(NativeFree *)(*(u8 **)owner+0x68))(owner,allocation);
        }
        return 1;
    }
    position=scratch[0x1c0]?0xf8:0x60;
    states=scratch[0x1c0]?0x128:0x88;
    for(i=0;i<3;i++)peer->xyz[i]=*(float *)(scratch+position+i*4);
    peer->state_a=*(u16 *)(scratch+states);peer->state_b=*(u16 *)(scratch+states+2);
    return 0;
}

typedef struct TargetState {u32 exists,is_player,is_protected,is_coop_npc;} TargetState;
typedef void (*ResolveTarget)(void *context,u16 sid,TargetState *target);
typedef struct NpcEnvironment {
    u32 is_host,role_allowed,coop_exists,pad;
    void *context;ResolveTarget resolve;
} NpcEnvironment;

int npc_state_policy(const u8 *packet,u32 length,const NpcEnvironment *env)
{
    u32 i;TargetState t;
    if(length>0xe0) return 1;
    if(!env->is_host) return 0;
    for(i=0;i<length/0x1c;i++) {
        env->resolve(env->context,*(const u16 *)(packet+i*0x1c),&t);
        if(t.exists && !t.is_player && t.is_protected && env->role_allowed && !env->coop_exists) return 1;
    }
    return 0;
}




int native_npc_batch_policy(const u8 *packet,u32 length,const NpcEnvironment *env,NativeParser parse)
{
    NativeStream stream;u64 scratch[43];u32 count,i,j,sid;TargetState t;
    if(length<=4) return 1;
    if(!env->is_host) return 0;
    count=*(const u32 *)packet;if(count>64) return 1;
    if(!count) return 0;
    stream.cursor=packet+4;stream.remaining=(int)(length-4);stream.error=0;
    for(i=0;i<count;i++) {
        if(stream.remaining<4) return 1;
        sid=*(const u32 *)stream.cursor;stream.cursor+=4;stream.remaining-=4;
        for(j=0;j<43;j++)scratch[j]=0;
        for(j=8;j<40;j++)scratch[j]=0xffffffffULL;
        parse(scratch,&stream);
        env->resolve(env->context,(u16)sid,&t);
        if(t.exists && !t.is_player && t.is_protected &&
           (!env->role_allowed || !env->coop_exists || !t.is_coop_npc)) return 1;
        if(i+1==count)return stream.error!=0;
    }
    return 1;
}

typedef struct ProfileState {
    u64 steam_id;
    u32 flags;int online_id;
    u8 team,max_upgrade,role,pad;
    u16 soul_level,name[17];
    u32 armour[4],weapons[6],rings[4];
    u64 last_ring_change_ms,glitch_time_seconds;
    u32 ring_changes;
} ProfileState;
typedef struct EquipmentEnvironment {
    u64 now_ms;
    u32 detect_glitches;
    u8 weapon_upgrade[6];u8 weapon_valid[6];
} EquipmentEnvironment;





int profile_policy(u8 *packet,u32 length,ProfileState *peer,const u16 *safe_name)
{
    u32 i,sum=0,changed=0,bad=0,len=0,nibble;u16 *name,*identity;
    if(length!=0x1a4 || (peer->flags&0x10))return 1;
    for(i=0x2c;i<=0x50;i+=4) {
        u32 stat=*(u32 *)(packet+i);
        if(stat>99 && !(peer->flags&0x100000)) {peer->flags|=0x100000;break;}
        sum+=stat;
    }
    if(sum-*(u32 *)(packet+0x4c)-89!=*(u32 *)(packet+0x54))peer->flags|=0x100000;
    name=(u16 *)(packet+0x5c);identity=(u16 *)(packet+0x7e);
    while(len<17 && name[len]) {if(name[len]=='<' || name[len]=='%')bad=1;len++;}
    if(!len)bad=1;
    if(bad) {
        peer->flags|=0x100000;
        for(i=0;i<17;i++) {name[i]=safe_name[i];if(!safe_name[i])break;}
        for(;i<17;i++)name[i]=0;
        changed=2;
    }
    for(i=0;i<16;i++) {
        nibble=(u32)((peer->steam_id>>((15-i)*4))&15);
        u16 ch=(u16)(nibble<10?'0'+nibble:'a'+nibble-10);
        if(identity[i]!=ch)changed=2;
        identity[i]=ch;
    }
    for(i=0;i<17;i++)peer->name[i]=name[i];
    peer->soul_level=*(u16 *)(packet+0x54);peer->max_upgrade=packet[0x194];peer->role=packet[0x58];
    peer->flags=(peer->flags&~0x810U)|0x10;
    return changed;
}

int equipment_policy(u8 *packet,u32 length,ProfileState *peer,const EquipmentEnvironment *env)
{
    u32 i,ring,changed=0;
    if(length!=0x90)return 1;
    if(!(peer->flags&0x20)) {
        peer->flags|=0x20;peer->online_id=*(int *)packet;
        if(peer->online_id<0) {peer->online_id=-1;peer->flags|=0x100000;}
        peer->team=packet[4];
    } else if(peer->team!=packet[4]) {packet[4]=peer->team;changed=2;}
    for(i=0;i<4;i++) {
        ring=*(u32 *)(packet+0x50+i*4)&0xfffffff;
        if(peer->rings[i]!=0xffffffff && peer->rings[i]!=ring && ring-0x4e3e<4) {
            if(peer->last_ring_change_ms) {
                if(env->now_ms-peer->last_ring_change_ms<3000) {
                    peer->ring_changes++;
                    if(peer->ring_changes>2 && env->detect_glitches) {
                        peer->flags|=0x80000;peer->glitch_time_seconds=env->now_ms/1000;
                    }
                } else peer->ring_changes=0;
            }
            peer->last_ring_change_ms=env->now_ms;
        }
        peer->rings[i]=ring;
    }
    for(i=0;i<4;i++)peer->armour[i]=*(u32 *)(packet+0x3c+i*4);
    if((peer->flags&0x200) && (peer->armour[1]!=0xdbf88 || peer->armour[2]!=0xdc370 || peer->armour[3]!=0xdc758))peer->flags|=0x100000;
    if((peer->flags&0x100) && peer->armour[0]!=900000)peer->flags|=0x100000;
    for(i=0;i<6;i++) {
        peer->weapons[i]=*(u32 *)(packet+12+i*4);
        if((peer->flags&0x10) && env->weapon_valid[i] && env->weapon_upgrade[i]>peer->max_upgrade)peer->flags|=0x100000;
    }
    return changed;
}

void dragon_effect_state(u32 effect,u32 batch,ProfileState *peer)
{
    if(effect!=0xe10 && effect!=0xe1a)return;
    peer->flags|=0x100;if(effect==0xe1a)peer->flags|=0x200;
    if(batch || !(peer->flags&0x20))return;
    if(effect==0xe1a && (peer->armour[1]!=0xdbf88 || peer->armour[2]!=0xdc370 || peer->armour[3]!=0xdc758))peer->flags|=0x100000;
    if(peer->armour[0]!=900000)peer->flags|=0x100000;
}

typedef struct AnimationHistory {u32 count;u16 rows[8][8];} AnimationHistory;
int native_animation_policy(const u8 *packet,u32 length,ProfileState *peer,
                            NativeConstructor construct,u8 *scratch,
                            AnimationHistory *history,const EquipmentEnvironment *env)
{
    NativeStream stream;u8 *begin,*end;void *owner;NativeParser parse;
    u32 i,j,n,rows,previous,result=1;u16 current[8];
    for(i=0;i<0x3000;i++)scratch[i]=0;
    construct(scratch);stream.cursor=packet;stream.remaining=(int)length;stream.error=0;
    parse=*(NativeParser *)(*(u8 **)(scratch+0x2608)+0x10);
    parse(scratch+0x2608,&stream);
    begin=*(u8 **)(scratch+0x10);end=*(u8 **)(scratch+0x18);
    if(stream.remaining==0 && stream.error!=1 && begin) {
        n=(u32)((end-begin)/4);
        if(history->count>1 && (peer->flags&0x20)) {
            previous=history->rows[history->count-1][0];
            if(previous==0x831 || previous==0x979 || previous==0xab9) {
                for(i=0;i<n;i++)if(*(u16 *)(begin+i*4)==0x787) {
                    peer->flags|=0x80000;
                    if(env->detect_glitches)peer->glitch_time_seconds=env->now_ms/1000;
                }
            }
        }
        
        n=(u8)n;if(n>7)n=7;
        for(i=0;i<8;i++)current[i]=i<n?*(u16 *)(begin+i*4):0;
        if(history->count<8)rows=history->count++;
        else {
            for(i=0;i<7;i++)for(j=0;j<8;j++)history->rows[i][j]=history->rows[i+1][j];
            rows=7;
        }
        for(i=0;i<8;i++)history->rows[rows][i]=current[i];
        result=0;
    }
    if(begin) {
        owner=*(void **)(scratch+0x28);
        (*(NativeFree *)(*(u8 **)owner+0x68))(owner,begin);
    }
    return result;
}



typedef struct ProtocolState {
    u32 flags,history_count;
    u64 sent_ms,last_ms,min_ms,max_ms,samples,total_ms,average_ms;
    u32 history[64];
} ProtocolState;

int protocol_request_policy(const u8 *packet,u32 length,u32 flags,
                            u32 block_flagged,u32 block_cheaters,u32 *reply_blocked)
{
    *reply_blocked=0;
    if(length!=12)return 1;
    if(*(const u32 *)packet==0x584e4b59)return 0;
    if((block_flagged && (flags&0x8000)) || (block_cheaters && (flags&0x10000))) {
        *reply_blocked=1;return 1;
    }
    return 0;
}

int protocol_response_policy(const u8 *packet,u32 length,ProtocolState *state,u64 now_ms)
{
    u64 elapsed;u32 i;
    if(length!=4)return 1;
    if(!(state->flags&0x40000))return 0;
    elapsed=now_ms-state->sent_ms;state->last_ms=elapsed;
    if(elapsed<state->min_ms)state->min_ms=elapsed;
    if(elapsed>state->max_ms)state->max_ms=elapsed;
    
    if(state->samples)state->average_ms=state->total_ms/state->samples;
    if(state->history_count<64)state->history[state->history_count++]=(u32)elapsed;
    else {
        for(i=0;i<63;i++)state->history[i]=state->history[i+1];
        state->history[63]=(u32)elapsed;
    }
    state->total_ms+=elapsed;state->samples++;state->flags&=~0x40000U;
    return 1;
}






#define DEFENSE_PEERS 16
typedef struct ConnectionState {
    u64 transport,generation;
    u32 active,character_type;
    ProfileState profile;
    PositionState position;
    u32 position_flags[2];
    AnimationHistory animation;
    ProtocolState protocol;
} ConnectionState;
typedef struct ConnectionTable {
    u64 lobby,host,epoch,last_generation;
    ConnectionState peers[DEFENSE_PEERS];
} ConnectionTable;

static void clear_bytes(void *memory,u32 size)
{
    u8 *p=(u8 *)memory;u32 i;for(i=0;i<size;i++)p[i]=0;
}

void connection_session(ConnectionTable *table,u64 lobby,u64 host,u64 epoch)
{
    if(table->lobby==lobby && table->host==host && table->epoch==epoch)return;
    clear_bytes(table,sizeof(*table));
    table->lobby=lobby;table->host=host;table->epoch=epoch;
}

int connection_find(const ConnectionTable *table,u64 steam_id,u64 transport,u64 generation)
{
    u32 i;
    for(i=0;i<DEFENSE_PEERS;i++)if(table->peers[i].active &&
        table->peers[i].profile.steam_id==steam_id && table->peers[i].transport==transport &&
        table->peers[i].generation==generation)return (int)i;
    return -1;
}

int connection_open(ConnectionTable *table,u64 steam_id,u64 transport,u64 generation)
{
    int slot=-1,existing;u32 i;ConnectionState *peer;
    if(!table->lobby || !table->host || !table->epoch || !steam_id || !transport || !generation)return -1;
    existing=connection_find(table,steam_id,transport,generation);
    if(existing>=0)return existing;
    if(generation<=table->last_generation)return -1;
    
    for(i=0;i<DEFENSE_PEERS;i++) {
        peer=&table->peers[i];
        if(peer->active && (peer->profile.steam_id==steam_id || peer->transport==transport))
            clear_bytes(peer,sizeof(*peer));
        if(!peer->active && slot<0)slot=(int)i;
    }
    if(slot<0)return -1;
    peer=&table->peers[slot];clear_bytes(peer,sizeof(*peer));
    peer->active=1;peer->transport=transport;peer->generation=generation;
    peer->profile.steam_id=steam_id;peer->profile.online_id=-1;
    for(i=0;i<4;i++)peer->profile.rings[i]=0xffffffff;
    peer->protocol.min_ms=~0ULL;table->last_generation=generation;
    return slot;
}

int connection_close(ConnectionTable *table,u64 steam_id,u64 transport,u64 generation)
{
    int slot=connection_find(table,steam_id,transport,generation);
    if(slot<0)return 0;
    clear_bytes(&table->peers[slot],sizeof(ConnectionState));return 1;
}

u32 connection_table_size(void) {return sizeof(ConnectionTable);}
u32 connection_state_size(void) {return sizeof(ConnectionState);}





typedef struct DispatchEnvironment {
    const EventRule *events;u32 event_count;
    const MapEvent *map_events;u32 map_event_count;
    const u32 *denied_bullets;u32 denied_bullet_count;
    const u8 *invalid_roles;
    const u16 *safe_name;
    NativeConstructor position_constructor,animation_constructor;
    NativeParser npc_parser;
    u8 *scratch;
    EventEnvironment event;
    MapEnvironment map;
    GrabEnvironment grab;
    DamageEnvironment damage;
    NpcEnvironment npc;
    EquipmentEnvironment equipment;
    u32 local_valid,local_sid,local_online_id,block_flagged,block_cheaters,reply_blocked;
    u32 local_online_valid;
    void *native_context; 
} DispatchEnvironment;

void native_target_resolve(void *context,u16 sid,TargetState *target);
int native_target_checked_policy(u32 message,u8 *packet,u32 length,DispatchEnvironment *env);
int native_prepare_dispatch(DispatchEnvironment *env,ConnectionState *peer,u32 message,u8 *packet,u32 length);

int defense_dispatch(ConnectionState *peer,u32 message,u8 *packet,u32 length,DispatchEnvironment *env)
{
    int result;u32 i;PeerState event_peer;RoleState role;
    if(!peer || !peer->active || !env)return 3;
    env->reply_blocked=0;
    if((!packet && length) || length>0x7fffffff)return 1;
    if((message==4 || message==0x15 || message==0x46) && env->npc.resolve==native_target_resolve)
        return native_target_checked_policy(message,packet,length,env);
    switch(message) {
    case 0x01:
        if(!env->position_constructor || !env->scratch)return 3;
        return native_position_policy(packet,length,&peer->position,env->position_constructor,env->scratch);
    case 0x04:
        if(!env->npc.resolve)return 3;
        return npc_state_policy(packet,length,&env->npc);
    case 0x08:
        if(!env->safe_name)return 3;
        return profile_policy(packet,length,&peer->profile,env->safe_name);
    case 0x0b:
        if(!env->invalid_roles)return 3;
        role.flags=peer->profile.flags;role.character_type=peer->character_type;
        result=role_policy(packet,length,&role,env->invalid_roles);
        peer->profile.flags=role.flags;peer->character_type=role.character_type;return result;
    case 0x0c:return equipment_policy(packet,length,&peer->profile,&env->equipment);
    case 0x0e:
        if(!env->events || !env->event_count)return 3;
        event_peer.steam_id=peer->profile.steam_id;event_peer.online_id=peer->profile.online_id;
        event_peer.flags=peer->profile.flags;
        result=event_policy(env->events,env->event_count,(const u32 *)packet,length,&event_peer,&env->event);
        peer->profile.flags=event_peer.flags;return result;
    case 0x12:return grab_policy(packet,length,&env->grab);
    case 0x13:return position_flags_policy(packet,length,peer->position_flags);
    case 0x14:return length!=0xb0;
    case 0x15:return npc_damage_policy(length,&env->damage);
    case 0x18:
        if(!env->animation_constructor || !env->scratch)return 3;
        return native_animation_policy(packet,length,&peer->profile,env->animation_constructor,
                                       env->scratch,&peer->animation,&env->equipment);
    case 0x1c:return knockback_policy(packet,length,env->local_valid,env->local_sid);
    case 0x1f:return kick_policy(packet,length,env->local_online_valid,env->local_online_id);
    case 0x24:
    case 0x3d:
        result=effect_policy(packet,length,message);
        if(result!=1) {
            if(message==0x24)dragon_effect_state(*(u32 *)(packet+8),0,&peer->profile);
            else for(i=0;i<length/8;i++)dragon_effect_state(*(u32 *)(packet+i*8+4),1,&peer->profile);
        }
        return result;
    case 0x27:return 1;
    case 0x31:
        if(!env->map_events || !env->map_event_count)return 3;
        return map_event_policy(packet,length,env->map_events,env->map_event_count,&env->map);
    case 0x3f:
    case 0x40:
        if(!env->denied_bullets || !env->denied_bullet_count)return 3;
        return bullet_policy(packet,length,message==0x3f?0xd0:0x100,env->denied_bullets,env->denied_bullet_count);
    case 0x46:
        if(!env->npc_parser || !env->npc.resolve)return 3;
        return native_npc_batch_policy(packet,length,&env->npc,env->npc_parser);
    case 0x48:
        return protocol_request_policy(packet,length,peer->profile.flags,env->block_flagged,
                                       env->block_cheaters,&env->reply_blocked);
    case 0x49:
        peer->protocol.flags=peer->profile.flags;
        result=protocol_response_policy(packet,length,&peer->protocol,env->equipment.now_ms);
        peer->profile.flags=peer->protocol.flags;return result;
    default:return 3;
    }
}
u32 dispatch_environment_size(void) {return sizeof(DispatchEnvironment);}




int application_message_registered(u32 message) {
    switch(message) {
    case 0x01:case 0x04:case 0x08:case 0x0b:case 0x0c:case 0x0e:
    case 0x12:case 0x13:case 0x14:case 0x15:case 0x18:case 0x1c:
    case 0x1f:case 0x24:case 0x27:case 0x31:case 0x3d:case 0x3f:
    case 0x40:case 0x46:case 0x48:case 0x49:return 1;
    default:return 0;
    }
}
int application_dispatch(ConnectionState *peer,u32 message,u8 *packet,u32 length,DispatchEnvironment *env) {
    if(!peer || !peer->active || !env)return 3;
    env->reply_blocked=0;
    if(message>=0x4e || (!packet && length) || length>0x7fffffff)return 1;
    if(!application_message_registered(message))return 0;
    if(env->native_context && !native_prepare_dispatch(env,peer,message,packet,length))return 3;
    return defense_dispatch(peer,message,packet,length,env);
}







int transport_route_policy(const u8 *wire,u32 size,u32 flags,u32 block_flagged,u32 block_cheaters) {
    u32 type,encrypted,blocked;
    if(!wire || size<2 || size>0x7fffffff || !(flags&1) || (flags&0x1000))return 1;
    type=wire[0]&7;encrypted=wire[0]&0x40;
    if(encrypted && size<7)return 1;
    blocked=(flags&0x4000) || (block_flagged && (flags&0x8000)) ||
        (block_cheaters && (flags&0x10000));
    switch(type) {
    case 0:return (!blocked && encrypted)?2:1;
    case 1:return (!blocked && encrypted)?0:1;
    case 2:return 0;
    case 3:
        if(encrypted)return 1;
        if(flags&0x4000) {
            
            if(size<8)return 1;
            if(wire[7]==0x2e || wire[7]==0x32)return 1;
        }
        return 0;
    default:return 1;
    }
}







int native_frame_header(const u8 *frame,u32 available,u32 callback_channel,u32 *message,u32 *payload_size)
{
    u32 id,length;
    *message=0;*payload_size=0;
    if(callback_channel==2)return 2;
    if(!frame || available<8 || available>0x7fffffff)return 1;
    id=*(const u32 *)frame;length=*(const u32 *)(frame+4);
    if(id>=0x4e || length!=available-8)return 1;
    *message=id;*payload_size=length;return 0;
}








typedef int (*EnvelopeSink)(void *,u8 *,u32);
typedef struct DatagramAdapter {
    ConnectionTable *table;
    DispatchEnvironment *env;
    EnvelopeSink sink;
    void *context;
    u8 *work;
    u32 capacity,slot;
    u64 lobby,host,epoch,steam_id,transport,generation;
} DatagramAdapter;
u32 datagram_adapter_size(void) {return sizeof(DatagramAdapter);}







u32 application_consumed(DatagramAdapter *a,u32 message,u8 *packet,
                         u32 received,u32 capacity,u32 *decision) {
    int slot,result;
    if(!decision)return 0;
    *decision=3;
    if(!received) {*decision=0;return 0;}
    if(!packet || received>capacity || received>0x7fffffff || message>=0x4e) {
        *decision=1;return 0;
    }
    if(!a || !a->table || !a->env)return 0;
    if(!a->lobby || !a->host || !a->epoch || a->slot>=DEFENSE_PEERS ||
       a->table->lobby!=a->lobby || a->table->host!=a->host || a->table->epoch!=a->epoch) {
        *decision=5;return 0;
    }
    slot=connection_find(a->table,a->steam_id,a->transport,a->generation);
    if(slot<0 || (u32)slot!=a->slot) {*decision=5;return 0;}
    result=application_dispatch(&a->table->peers[slot],message,packet,received,a->env);
    *decision=(u32)result;
    return (result==0 || result==2)?received:0;
}




typedef u32 (*NativeConsumeOriginal)(void *,void *,u32,u8 *,u32);
typedef DatagramAdapter *(*NativeConsumeBegin)(void *,void *,void *);
typedef void (*NativeConsumeEnd)(void *,DatagramAdapter *);
typedef struct NativeConsumeBridge {
    NativeConsumeOriginal original;
    NativeConsumeBegin begin;
    NativeConsumeEnd end;
    void *context;
} NativeConsumeBridge;
u32 native_consume_bridge_size(void) {return sizeof(NativeConsumeBridge);}
u32 native_consume_call(void *manager,void *identity,u32 message,u8 *packet,
                       u32 capacity,NativeConsumeBridge *bridge) {
    DatagramAdapter *a;u32 received,result,decision;
    NativeConsumeOriginal original;NativeConsumeBegin begin;NativeConsumeEnd end;void *context;
    if(!bridge || !packet || !manager || !identity || message>=0x4e || capacity>0x7fffffff)return 0;
    original=bridge->original;begin=bridge->begin;end=bridge->end;context=bridge->context;
    if(!original || !begin || !end)return 0;
    a=begin(context,manager,identity);
    if(!a)return 0;
    received=original(manager,identity,message,packet,capacity);
    result=application_consumed(a,message,packet,received,capacity,&decision);
    end(context,a);
    return result;
}





typedef struct NativeConsumeCleanup {
    NativeConsumeEnd end;
    void *context;
    DatagramAdapter *adapter;
} NativeConsumeCleanup;
typedef DatagramAdapter *(*NativeConsumeBeginGuarded)(void *,void *,void *,NativeConsumeCleanup *);
u32 native_consume_cleanup_size(void) {return sizeof(NativeConsumeCleanup);}
void native_consume_cleanup(NativeConsumeCleanup *state) {
    NativeConsumeEnd end;void *context;DatagramAdapter *adapter;
    if(!state)return;
    end=state->end;context=state->context;adapter=state->adapter;
    state->adapter=0;state->end=0;state->context=0;
    if(adapter && end)end(context,adapter);
}
u32 native_consume_call_guarded(void *manager,void *identity,u32 message,u8 *packet,
        u32 capacity,NativeConsumeBridge *bridge,NativeConsumeCleanup *state) {
    NativeConsumeOriginal original;NativeConsumeBeginGuarded begin;
    DatagramAdapter *adapter;u32 received,result,decision;
    if(!state || state->end || state->context || state->adapter)return 0;
    if(!bridge || !packet || !manager || !identity || message>=0x4e || capacity>0x7fffffff)return 0;
    original=bridge->original;begin=(NativeConsumeBeginGuarded)bridge->begin;
    if(!original || !begin || !bridge->end)return 0;
    state->end=bridge->end;state->context=bridge->context;
    adapter=begin(state->context,manager,identity,state);
    if(state->adapter && state->adapter!=adapter) {
        native_consume_cleanup(state);return 0;
    }
    if(adapter)state->adapter=adapter;
    if(!adapter) {native_consume_cleanup(state);return 0;}
    received=original(manager,identity,message,packet,capacity);
    result=application_consumed(adapter,message,packet,received,capacity,&decision);
    native_consume_cleanup(state);return result;
}
int datagram_adapter_feed(DatagramAdapter *a,const u8 *input,u32 size,u32 channel,u32 *decision) {
    u32 message,length,i;int result,slot;u64 source,dest;
    if(!decision)return 3;
    *decision=3;
    result=native_frame_header(input,size,channel,&message,&length);
    if(result)return result;
    if(!a || !a->table || !a->env || !a->sink)return 3;
    if(!a->lobby || !a->host || !a->epoch || a->slot>=DEFENSE_PEERS ||
       a->table->lobby!=a->lobby || a->table->host!=a->host || a->table->epoch!=a->epoch)return 5;
    slot=connection_find(a->table,a->steam_id,a->transport,a->generation);
    if(slot<0 || (u32)slot!=a->slot)return 5;
    source=(u64)input;dest=(u64)a->work;
    if(!dest || size>a->capacity || source>~0ULL-size || dest>~0ULL-size ||
       (source<dest+size && dest<source+size))return 6;
    for(i=0;i<size;i++)a->work[i]=input[i];
    result=application_dispatch(&a->table->peers[slot],message,a->work+8,length,a->env);
    *decision=result;
    if(result==1)return 0;
    if(result!=0 && result!=2)return 3;
    if(a->sink(a->context,a->work,size))return 4;
    return 0;
}







int datagram_native_acknowledge(u32 status,u32 decision) {
    if(status==0)return decision<=2;
    if(status==1 || status==5)return 1;
    return 0;
}





typedef struct DatagramTransaction {
    DatagramAdapter adapter;
    u32 size,decision,status,state;
} DatagramTransaction;
u32 datagram_transaction_size(void) {return sizeof(DatagramTransaction);}
void datagram_transaction_reset(DatagramTransaction *t) {
    if(t)clear_bytes(t,sizeof(*t));
}
static int datagram_prepare_sink(void *context,u8 *data,u32 size) {return 0;}
int datagram_transaction_retry(DatagramTransaction *t,u32 *decision) {
    DatagramAdapter *a;int slot;
    if(!decision)return 3;
    *decision=3;
    if(!t || !t->state)return 3;
    if(t->state==3)return 6;
    *decision=t->decision;
    if(t->state==2)return t->status;
    a=&t->adapter;
    if(!a->table || a->table->lobby!=a->lobby || a->table->host!=a->host ||
       a->table->epoch!=a->epoch || a->slot>=DEFENSE_PEERS) {
        t->status=5;t->state=2;return 5;
    }
    slot=connection_find(a->table,a->steam_id,a->transport,a->generation);
    if(slot<0 || (u32)slot!=a->slot) {t->status=5;t->state=2;return 5;}
    t->state=3;
    if(a->sink(a->context,a->work,t->size)) {
        t->state=1;t->status=4;return 4;
    }
    t->state=2;t->status=0;return 0;
}
int datagram_transaction_begin(DatagramTransaction *t,DatagramAdapter *a,
        const u8 *input,u32 size,u32 channel,u32 *decision) {
    DatagramAdapter prepare;int result;u32 i;
    if(!decision)return 3;
    *decision=3;
    if(!t || !a || !a->sink)return 3;
    if(t->state)return 6; 
    for(i=0;i<sizeof(DatagramAdapter);i++) {
        ((u8 *)&t->adapter)[i]=((const u8 *)a)[i];
        ((u8 *)&prepare)[i]=((const u8 *)a)[i];
    }
    t->size=size;t->decision=3;t->state=3;
    prepare.sink=datagram_prepare_sink;
    result=datagram_adapter_feed(&prepare,input,size,channel,&t->decision);
    t->status=result;*decision=t->decision;
    if(result || t->decision==1) {t->state=2;return result;}
    t->state=1;
    return datagram_transaction_retry(t,decision);
}






typedef struct DatagramBinding {
    DatagramTransaction transaction;
    u64 token,payload,epoch;
    u8 *work;
    u32 capacity,active;
} DatagramBinding;
typedef struct DatagramBindings {
    DatagramBinding *entries;
    u64 last_token,epoch;
    u32 capacity,reserved;
} DatagramBindings;
u32 datagram_binding_size(void) {return sizeof(DatagramBinding);}
u32 datagram_bindings_size(void) {return sizeof(DatagramBindings);}
static int datagram_bindings_valid(const DatagramBindings *b) {
    return b && b->entries && b->capacity && b->capacity<=1024;
}
int datagram_binding_find(DatagramBindings *b,u64 payload,u64 token) {
    u32 i;
    if(!datagram_bindings_valid(b) || !payload || !token)return -1;
    for(i=0;i<b->capacity;i++)if(b->entries[i].active &&
        b->entries[i].payload==payload && b->entries[i].token==token)return (int)i;
    return -1;
}
int datagram_binding_acquire(DatagramBindings *b,u64 payload,u8 *work,u32 capacity,u64 *token) {
    u32 i;int slot=-1;u64 start=(u64)work,end;DatagramBinding *e;
    if(!token)return -1;
    *token=0;
    if(!datagram_bindings_valid(b) || !b->epoch || !payload || !start || !capacity ||
       start>~0ULL-capacity || b->last_token==~0ULL)return -1;
    end=start+capacity;
    for(i=0;i<b->capacity;i++) {
        e=&b->entries[i];
        if(!e->active) {if(slot<0)slot=(int)i;continue;}
        if(e->payload==payload || (start<(u64)e->work+e->capacity && (u64)e->work<end))return -1;
    }
    if(slot<0)return -1;
    e=&b->entries[slot];clear_bytes(e,sizeof(*e));
    e->payload=payload;e->epoch=b->epoch;e->work=work;e->capacity=capacity;
    e->token=++b->last_token;e->active=1;*token=e->token;return slot;
}
int datagram_binding_release(DatagramBindings *b,u64 payload,u64 token) {
    int slot=datagram_binding_find(b,payload,token);
    if(slot<0 || b->entries[slot].transaction.state==3)return 0;
    clear_bytes(&b->entries[slot],sizeof(DatagramBinding));return 1;
}
int datagram_binding_begin(DatagramBindings *b,u64 payload,u64 token,
        DatagramAdapter *a,u32 size,u32 channel,u32 *decision) {
    DatagramAdapter local;DatagramBinding *e;u32 i;int slot;
    if(!decision)return 3;
    *decision=3;
    slot=datagram_binding_find(b,payload,token);
    if(slot<0)return 5;
    if(!a)return 3;
    e=&b->entries[slot];
    if(e->epoch!=b->epoch || a->epoch!=e->epoch)return 5;
    for(i=0;i<sizeof(local);i++)((u8 *)&local)[i]=((const u8 *)a)[i];
    local.work=e->work;local.capacity=e->capacity;
    return datagram_transaction_begin(&e->transaction,&local,(const u8 *)payload,size,channel,decision);
}
int datagram_binding_retry(DatagramBindings *b,u64 payload,u64 token,u32 *decision) {
    int slot;
    if(!decision)return 3;
    *decision=3;
    slot=datagram_binding_find(b,payload,token);
    if(slot<0)return 5;
    if(b->entries[slot].epoch!=b->epoch)return 5;
    return datagram_transaction_retry(&b->entries[slot].transaction,decision);
}
int datagram_bindings_clear(DatagramBindings *b) {
    u32 i;
    if(!datagram_bindings_valid(b))return 0;
    for(i=0;i<b->capacity;i++)if(b->entries[i].active && b->entries[i].transaction.state==3)return 0;
    for(i=0;i<b->capacity;i++)clear_bytes(&b->entries[i],sizeof(DatagramBinding));
    return 1; 
}
int datagram_bindings_epoch(DatagramBindings *b,u64 epoch) {
    if(!datagram_bindings_valid(b) || !epoch || epoch<=b->epoch)return 0;
    if(!datagram_bindings_clear(b))return 0;
    b->epoch=epoch;return 1;
}









typedef struct FrameStream {
    u8 header[8];
    u32 header_used,message,length,payload_used,failed,capacity;
    u8 *payload;
} FrameStream;
typedef int (*FrameConsumer)(void *,u32,u8 *,u32);
void frame_stream_reset(FrameStream *s,u8 *payload,u32 capacity)
{
    clear_bytes(s,sizeof(*s));s->payload=payload;s->capacity=capacity;
    if(!payload || !capacity || capacity>0x7fffffff)s->failed=1;
}
int frame_stream_feed(FrameStream *s,const u8 *input,u32 size,FrameConsumer consume,
                      void *context,u32 *used,u32 *frames)
{
    u32 i,n;*used=0;*frames=0;
    if(s->failed)return 1;
    if(!consume || (!input && size) || size>0x7fffffff || !s->payload ||
       !s->capacity || s->capacity>0x7fffffff || s->header_used>8 ||
       s->length>s->capacity || s->payload_used>s->length) {s->failed=1;return 1;}
    while(*used<size) {
        if(s->header_used<8) {
            n=8-s->header_used;if(n>size-*used)n=size-*used;
            for(i=0;i<n;i++)s->header[s->header_used+i]=input[*used+i];
            s->header_used+=n;*used+=n;
            if(s->header_used<8)return 0;
            s->message=*(u32 *)s->header;s->length=*(u32 *)(s->header+4);
            if(s->message>=0x4e || s->length>s->capacity) {s->failed=1;return 1;}
        }
        n=s->length-s->payload_used;if(n>size-*used)n=size-*used;
        for(i=0;i<n;i++)s->payload[s->payload_used+i]=input[*used+i];
        s->payload_used+=n;*used+=n;
        if(s->payload_used<s->length)return 0;
        if(consume(context,s->message,s->payload,s->length)) {s->failed=1;return 1;}
        (*frames)++;s->header_used=0;s->payload_used=0;s->length=0;s->message=0;
    }
    return 0;
}
u32 frame_stream_size(void) {return sizeof(FrameStream);}




typedef void *(*IdentityAcquire)(void *,void **);
typedef void (*IdentityRelease)(void **);
typedef unsigned char (*IdentitySerialize)(void *,u64 *,u64 *);
int native_identity_read(void *wrapper,IdentityAcquire acquire,
    IdentityRelease release,void *expected_vtable,u64 *steam_id) {
    void *reference=0;
    u64 value=0,size=8;
    int valid=0;
    IdentitySerialize serialize;
    if(!steam_id)return 1;
    *steam_id=0;
    if(!wrapper || !acquire || !release || !expected_vtable)return 1;
    acquire(wrapper,&reference);
    if(!reference)return 1;
    if(*(void **)reference==expected_vtable) {
        serialize=*(IdentitySerialize *)((u8 *)expected_vtable+0x10);
        if(serialize)valid=serialize(reference,&value,&size) && size==8 && value!=0;
    }
    release(&reference);
    if(!valid)return 1;
    *steam_id=value;
    return 0;
}





typedef struct NativeIdentityLease {
    void *reference;
    IdentityRelease release;
    u64 steam_id;
} NativeIdentityLease;
u32 native_identity_lease_size(void) {return sizeof(NativeIdentityLease);}



int native_identity_lease_release(NativeIdentityLease *lease);
int native_identity_lease_acquire(void *wrapper,IdentityAcquire acquire,
        IdentityRelease release,void *expected_vtable,NativeIdentityLease *lease) {
    u64 value=0,size=8;int valid=0;IdentitySerialize serialize;
    if(!lease || lease->reference || lease->release || lease->steam_id)return 1;
    if(!wrapper || !acquire || !release || !expected_vtable)return 1;
    lease->release=release;
    acquire(wrapper,&lease->reference);
    if(lease->reference && *(void **)lease->reference==expected_vtable) {
        serialize=*(IdentitySerialize *)((u8 *)expected_vtable+0x10);
        if(serialize)valid=serialize(lease->reference,&value,&size) && size==8 && value!=0;
    }
    if(!valid) {native_identity_lease_release(lease);return 1;}
    lease->steam_id=value;return 0;
}
int native_identity_lease_release(NativeIdentityLease *lease) {
    void *reference;IdentityRelease release;
    if(!lease)return 0;
    if(!lease->reference) {
        if(lease->steam_id)return 0;
        
        lease->release=0;return 1;
    }
    if(!lease->release)return 0;
    reference=lease->reference;release=lease->release;
    

    lease->reference=0;lease->release=0;lease->steam_id=0;
    release(&reference);return 1;
}





typedef struct NativeIdentityConsumeContext {
    DatagramAdapter adapter; 
    NativeIdentityLease lease;
    IdentityAcquire acquire;
    IdentityRelease release;
    void *expected_vtable;
    void *manager;
    void *wrapper;
    u32 active;
} NativeIdentityConsumeContext;
u32 native_identity_consume_context_size(void) {return sizeof(NativeIdentityConsumeContext);}
void native_identity_consume_end(void *context,DatagramAdapter *adapter) {
    NativeIdentityConsumeContext *c=(NativeIdentityConsumeContext *)context;
    if(!c || adapter!=&c->adapter || !c->active)return;
    c->active=0;
    if(c->lease.reference)native_identity_lease_release(&c->lease);
    else {c->lease.release=0;c->lease.steam_id=0;}
}
DatagramAdapter *native_identity_consume_begin(void *context,void *manager,
        void *wrapper,NativeConsumeCleanup *cleanup) {
    NativeIdentityConsumeContext *c=(NativeIdentityConsumeContext *)context;
    DatagramAdapter *a;IdentitySerialize serialize;u64 size=8,value=0;int slot;
    if(!c || !cleanup || cleanup->adapter || c->active || c->lease.reference ||
       c->lease.release || c->lease.steam_id || !c->acquire || !c->release ||
       !c->expected_vtable || !manager || !wrapper ||
       manager!=c->manager || wrapper!=c->wrapper)return 0;
    
    if(cleanup->end!=native_identity_consume_end || cleanup->context!=c)return 0;
    a=&c->adapter;
    if(!a->table || !a->env || !a->lobby || !a->host || !a->epoch ||
       a->table->lobby!=a->lobby || a->table->host!=a->host || a->table->epoch!=a->epoch)return 0;
    slot=connection_find(a->table,a->steam_id,a->transport,a->generation);
    if(slot<0 || (u32)slot!=a->slot)return 0;
    c->active=1;cleanup->adapter=a;
    c->lease.release=c->release;
    

    c->acquire(wrapper,&c->lease.reference);
    if(!c->lease.reference || *(void **)c->lease.reference!=c->expected_vtable)return 0;
    serialize=*(IdentitySerialize *)((u8 *)c->expected_vtable+0x10);
    if(!serialize || !serialize(c->lease.reference,&value,&size) || size!=8 ||
       !value || value!=a->steam_id)return 0;
    c->lease.steam_id=value;
    return a;
}





typedef int (*DefenseTryLock)(void *);
typedef void (*DefenseUnlock)(void *);
typedef struct ConnectionGuard {
    ConnectionTable *table;
    void *lock;
    DefenseTryLock try_enter;
    DefenseUnlock leave;
    void *session;
    u64 epoch;
    u32 stopped;
} ConnectionGuard;
u32 connection_guard_size(void) {return sizeof(ConnectionGuard);}
static int connection_guard_enter(ConnectionGuard *g) {
    return g && g->table && g->lock && g->try_enter && g->leave && g->try_enter(g->lock);
}
int connection_guard_session(ConnectionGuard *g,void *session,u64 lobby,u64 host,u64 epoch) {
    int result=0;
    if(!g || !epoch || (!!session != !!lobby) || (!!session != !!host))return 0;
    if(!connection_guard_enter(g))return -2;
    if(!g->stopped && (epoch>g->epoch || (epoch==g->epoch && session==g->session &&
       g->table->lobby==lobby && g->table->host==host))) {
        connection_session(g->table,lobby,host,epoch);g->session=session;g->epoch=epoch;result=1;
    }
    g->leave(g->lock);return result;
}
int connection_guard_open(ConnectionGuard *g,u64 epoch,u64 steam_id,u64 transport,u64 generation) {
    int result=-1;
    if(!connection_guard_enter(g))return -2;
    if(!g->stopped && g->session && g->epoch==epoch)
        result=connection_open(g->table,steam_id,transport,generation);
    g->leave(g->lock);return result;
}
int connection_guard_close(ConnectionGuard *g,u64 epoch,u64 steam_id,u64 transport,u64 generation) {
    int result=0;
    if(!connection_guard_enter(g))return -2;
    if(!g->stopped && g->epoch==epoch)
        result=connection_close(g->table,steam_id,transport,generation);
    g->leave(g->lock);return result;
}
int connection_guard_stop(ConnectionGuard *g) {
    if(!connection_guard_enter(g))return -2;
    g->stopped=1;g->session=0;clear_bytes(g->table,sizeof(*g->table));
    g->leave(g->lock);return 1;
}
int connection_guard_retire(ConnectionGuard *g,u64 expected_epoch,u64 next_epoch) {
    int result=0;
    if(!expected_epoch || next_epoch<=expected_epoch)return 0;
    if(!connection_guard_enter(g))return -2;
    if(!g->stopped && g->epoch==expected_epoch) {
        connection_session(g->table,0,0,next_epoch);g->session=0;g->epoch=next_epoch;result=1;
    }
    g->leave(g->lock);return result;
}

typedef void (*NativeSessionLock)(void *,u32);





typedef void (*DefenseEnter)(void *);
typedef struct ConnectionEvent {
    u64 epoch,steam_id,transport,generation,next_epoch;
    u32 kind,reserved; 
} ConnectionEvent;
#define CONNECTION_EVENTS 64
typedef struct ConnectionInbox {
    ConnectionGuard *guard;
    void *lock;
    DefenseEnter enter;
    DefenseTryLock try_enter;
    DefenseUnlock leave;
    u32 head,count,overflowed,revision;
    u64 applied,rejected;
    ConnectionEvent events[CONNECTION_EVENTS];
    u64 mutations;
} ConnectionInbox;
u32 connection_inbox_size(void) {return sizeof(ConnectionInbox);}
static int connection_inbox_valid(ConnectionInbox *q) {
    return q && q->guard && q->lock && q->lock!=q->guard->lock &&
           q->enter && q->try_enter && q->leave;
}
static int connection_event_valid(const ConnectionEvent *event) {
    if(!event || !event->epoch || event->reserved ||
       event->kind<1 || event->kind>3 ||
       (event->kind<3 && (!event->steam_id || !event->transport || !event->generation)) ||
       (event->kind==3 && event->next_epoch<=event->epoch))return 0;
    return 1;
}
int connection_inbox_push_batch(ConnectionInbox *q,const ConnectionEvent *events,u32 count) {
    u32 i,slot;ConnectionEvent *target;const ConnectionEvent *event;
    if(!connection_inbox_valid(q) || count>CONNECTION_EVENTS || (count && !events))return 0;
    for(i=0;i<count;i++)if(!connection_event_valid(&events[i]))return 0;
    if(!count)return 1;
    q->enter(q->lock);
    if(q->revision==0xffffffff) {q->overflowed=1;q->leave(q->lock);return 0;}
    q->revision++;
    if(q->count>CONNECTION_EVENTS-count) {q->overflowed=1;q->leave(q->lock);return 0;}
    for(i=0;i<count;i++) {
        event=&events[i];slot=(q->head+q->count)%CONNECTION_EVENTS;target=&q->events[slot];
        target->epoch=event->epoch;target->steam_id=event->steam_id;target->transport=event->transport;
        target->generation=event->generation;target->next_epoch=event->next_epoch;
        target->kind=event->kind;target->reserved=0;q->count++;
    }
    q->leave(q->lock);return 1;
}
int connection_inbox_push(ConnectionInbox *q,const ConnectionEvent *event) {
    return connection_inbox_push_batch(q,event,1);
}
int connection_inbox_fault(ConnectionInbox *q) {
    if(!connection_inbox_valid(q))return 0;
    q->enter(q->lock);q->overflowed=1;
    if(q->revision!=0xffffffff)q->revision++;
    q->leave(q->lock);return 0;
}
int connection_inbox_mutation_begin(ConnectionInbox *q) {
    if(!connection_inbox_valid(q))return 0;
    q->enter(q->lock);
    if(q->revision==0xffffffff || q->mutations==~0ULL) {
        q->overflowed=1;q->leave(q->lock);return 0;
    }
    q->mutations++;q->revision++;q->leave(q->lock);return 1;
}



int connection_inbox_mutation_end(ConnectionInbox *q,u32 completed) {
    if(!connection_inbox_valid(q))return 0;
    q->enter(q->lock);
    if(!q->mutations) {q->overflowed=1;q->leave(q->lock);return 0;}
    q->mutations--;
    if(!completed || q->revision==0xffffffff)q->overflowed=1;
    if(q->revision!=0xffffffff)q->revision++;
    q->leave(q->lock);return 1;
}


int connection_inbox_ready(ConnectionInbox *q) {
    int result;
    if(!connection_inbox_valid(q) || !q->try_enter(q->lock))return 0;
    result=!q->count && !q->overflowed && !q->mutations;q->leave(q->lock);return result;
}
int connection_inbox_drain(ConnectionInbox *q) {
    ConnectionGuard *g;ConnectionEvent *e;int applied,total=0;
    if(!connection_inbox_valid(q))return -1;
    if(!q->try_enter(q->lock))return -2;
    if(q->mutations) {q->leave(q->lock);return -2;}
    g=q->guard;
    if(!connection_guard_enter(g)) {q->leave(q->lock);return -2;}
    if(q->count && q->revision==0xffffffff) {
        q->overflowed=1;g->leave(g->lock);q->leave(q->lock);return -1;
    }
    if(q->count)q->revision++;
    while(q->count) {
        e=&q->events[q->head];applied=0;
        if(!g->stopped && e->epoch==g->epoch) {
            if(e->kind==1 && g->session)
                applied=connection_open(g->table,e->steam_id,e->transport,e->generation)>=0;
            else if(e->kind==2)
                applied=connection_close(g->table,e->steam_id,e->transport,e->generation);
            else if(e->kind==3) {
                connection_session(g->table,0,0,e->next_epoch);
                g->session=0;g->epoch=e->next_epoch;applied=1;
            }
        }
        

        if(e->kind==1 && e->epoch==g->epoch && !g->stopped && !applied)q->overflowed=1;
        if(applied)q->applied++;else q->rejected++;
        clear_bytes(e,sizeof(*e));q->head=(q->head+1)%CONNECTION_EVENTS;q->count--;total++;
    }
    g->leave(g->lock);q->leave(q->lock);return total;
}

typedef struct ConnectionSnapshotEntry {u64 steam_id,transport,generation;} ConnectionSnapshotEntry;
typedef struct ConnectionSnapshot {
    void *session;
    u64 lobby,host,expected_epoch,next_epoch;
    u32 revision,count;
    ConnectionSnapshotEntry entries[DEFENSE_PEERS];
} ConnectionSnapshot;
u32 connection_snapshot_size(void) {return sizeof(ConnectionSnapshot);}
int connection_inbox_revision(ConnectionInbox *q,u32 *revision) {
    if(!revision || !connection_inbox_valid(q))return 0;
    if(!q->try_enter(q->lock))return -2;
    if(q->revision==0xffffffff || q->mutations) {q->leave(q->lock);return 0;}
    *revision=q->revision;q->leave(q->lock);return 1;
}








int connection_inbox_restore(ConnectionInbox *q,const ConnectionSnapshot *s) {
    ConnectionGuard *g;u32 i,j;u64 previous=0;
    if(!connection_inbox_valid(q) || !s || s->count>DEFENSE_PEERS ||
       !s->expected_epoch || s->next_epoch<=s->expected_epoch ||
       (!!s->session!=!!s->lobby) || (!!s->session!=!!s->host) ||
       (!s->session && s->count))return 0;
    for(i=0;i<s->count;i++) {
        if(!s->entries[i].steam_id || !s->entries[i].transport || s->entries[i].generation<=previous)return 0;
        previous=s->entries[i].generation;
        for(j=0;j<i;j++)if(s->entries[j].steam_id==s->entries[i].steam_id ||
                          s->entries[j].transport==s->entries[i].transport)return 0;
    }
    if(!q->try_enter(q->lock))return -2;
    g=q->guard;
    if(!connection_guard_enter(g)) {q->leave(q->lock);return -2;}
    if(g->stopped || q->mutations || g->epoch!=s->expected_epoch || q->revision!=s->revision ||
       q->revision==0xffffffff) {g->leave(g->lock);q->leave(q->lock);return 0;}
    connection_session(g->table,s->lobby,s->host,s->next_epoch);
    for(i=0;i<s->count;i++)connection_open(g->table,s->entries[i].steam_id,
                                           s->entries[i].transport,s->entries[i].generation);
    g->session=s->session;g->epoch=s->next_epoch;
    clear_bytes(q->events,sizeof(q->events));q->head=0;q->count=0;q->overflowed=0;q->revision++;
    g->leave(g->lock);q->leave(q->lock);return 1;
}

typedef void (*NativeSessionRef)(void *);
typedef struct NativeSessionConsumeContext {
    NativeIdentityConsumeContext identity;
    ConnectionGuard *guard;
    void **source;
    NativeSessionLock source_enter;
    DefenseUnlock source_leave;
    NativeSessionRef retain;
    NativeSessionRef release;
    void *pinned;
    u32 source_locked,gate_held,active;
} NativeSessionConsumeContext;
u32 native_session_consume_context_size(void) {return sizeof(NativeSessionConsumeContext);}




void native_session_consume_end(void *context,DatagramAdapter *adapter) {
    NativeSessionConsumeContext *c=(NativeSessionConsumeContext *)context;void *session;
    if(!c || !c->active || adapter!=&c->identity.adapter)return;
    if(c->source_locked) {c->source_locked=0;c->source_leave((u8 *)c->source+8);}
    native_identity_consume_end(&c->identity,adapter);
    if(c->gate_held) {c->gate_held=0;c->guard->leave(c->guard->lock);}
    session=c->pinned;c->pinned=0;
    if(session)c->release((u8 *)session+0x58);
    c->active=0;
}
DatagramAdapter *native_session_consume_begin(void *context,void *manager,
        void *wrapper,NativeConsumeCleanup *cleanup) {
    NativeSessionConsumeContext *c=(NativeSessionConsumeContext *)context;
    NativeConsumeCleanup inner;void *session;ConnectionGuard *g;
    if(!c || !cleanup || cleanup->adapter || c->active || c->source_locked || c->gate_held ||
       c->pinned || c->identity.active || c->identity.lease.reference ||
       c->identity.lease.release || c->identity.lease.steam_id ||
       !c->source || !c->source_enter || !c->source_leave || !c->retain || !c->release ||
       cleanup->end!=native_session_consume_end || cleanup->context!=c)return 0;
    g=c->guard;
    if(!g || !g->table || !g->lock || !g->try_enter || !g->leave ||
       c->identity.adapter.table!=g->table || manager!=c->identity.manager ||
       wrapper!=c->identity.wrapper)return 0;
    c->active=1;cleanup->adapter=&c->identity.adapter;
    c->source_enter((u8 *)c->source+8,0xffffffff);c->source_locked=1;
    session=*c->source;
    if(session) {c->retain((u8 *)session+0x58);c->pinned=session;}
    c->source_locked=0;c->source_leave((u8 *)c->source+8);
    if(!session || !g->try_enter(g->lock))return 0;
    c->gate_held=1;
    if(g->stopped || g->session!=session || g->epoch!=c->identity.adapter.epoch)return 0;
    inner.end=native_identity_consume_end;inner.context=&c->identity;inner.adapter=0;
    return native_identity_consume_begin(&c->identity,manager,wrapper,&inner);
}

typedef struct NativeInboxConsumeContext {
    NativeSessionConsumeContext session;
    ConnectionInbox *inbox;
} NativeInboxConsumeContext;
u32 native_inbox_consume_context_size(void) {return sizeof(NativeInboxConsumeContext);}
void native_inbox_consume_end(void *context,DatagramAdapter *adapter) {
    NativeInboxConsumeContext *c=(NativeInboxConsumeContext *)context;
    if(c)native_session_consume_end(&c->session,adapter);
}
DatagramAdapter *native_inbox_consume_begin(void *context,void *manager,void *wrapper,
        NativeConsumeCleanup *cleanup) {
    NativeInboxConsumeContext *c=(NativeInboxConsumeContext *)context;NativeConsumeCleanup inner;
    if(!c || !cleanup || cleanup->adapter || c->session.active ||
       cleanup->end!=native_inbox_consume_end || cleanup->context!=c ||
       !c->inbox || c->inbox->guard!=c->session.guard || !connection_inbox_ready(c->inbox))return 0;
    cleanup->adapter=&c->session.identity.adapter;
    inner.end=native_session_consume_end;inner.context=&c->session;inner.adapter=0;
    return native_session_consume_begin(&c->session,manager,wrapper,&inner);
}



u32 native_inbox_consume_call_guarded(void *manager,void *identity,u32 message,u8 *packet,
        u32 capacity,NativeConsumeBridge *bridge,NativeConsumeCleanup *state) {
    NativeInboxConsumeContext *c;DatagramAdapter *adapter;NativeConsumeOriginal original;
    u32 received,result=0,decision;
    if(!state || state->end || state->context || state->adapter)return 0;
    if(!bridge || !packet || !manager || !identity || message>=0x4e || capacity>0x7fffffff ||
       !bridge->original || (NativeConsumeBeginGuarded)bridge->begin!=native_inbox_consume_begin ||
       bridge->end!=native_inbox_consume_end)return 0;
    c=(NativeInboxConsumeContext *)bridge->context;original=bridge->original;
    state->end=native_inbox_consume_end;state->context=c;
    adapter=native_inbox_consume_begin(c,manager,identity,state);
    if(!adapter) {native_consume_cleanup(state);return 0;}
    received=original(manager,identity,message,packet,capacity);
    if(connection_inbox_ready(c->inbox)) {
        result=application_consumed(adapter,message,packet,received,capacity,&decision);
        if(!connection_inbox_ready(c->inbox))result=0;
    }
    native_consume_cleanup(state);return result;
}






typedef struct FilteredStream {
    FrameStream frame;
    ConnectionTable *table;
    ConnectionState *peer;
    DispatchEnvironment *env;
    FrameConsumer sink;
    void *context;
    u64 steam_id,transport,generation;
    u64 lobby,host,epoch;
    u32 allowed,dropped,modified,unavailable,sink_errors;
} FilteredStream;

static int filtered_stream_current(const FilteredStream *s) {
    return s->table && s->table->lobby==s->lobby && s->table->host==s->host &&
        s->table->epoch==s->epoch && s->peer && s->peer->active && s->peer->profile.steam_id==s->steam_id &&
        s->peer->transport==s->transport && s->peer->generation==s->generation;
}
void filtered_stream_reset(FilteredStream *s,ConnectionTable *table,u32 slot,
    DispatchEnvironment *env,u8 *payload,u32 capacity,FrameConsumer sink,void *context) {
    ConnectionState *peer;
    clear_bytes(s,sizeof(*s));frame_stream_reset(&s->frame,payload,capacity);
    if(!table || slot>=DEFENSE_PEERS || !env || !sink) {s->frame.failed=1;return;}
    peer=&table->peers[slot];
    s->table=table;s->peer=peer;s->env=env;s->sink=sink;s->context=context;
    if(!peer->active || !table->lobby || !table->host || !table->epoch) {s->frame.failed=1;return;}
    s->lobby=table->lobby;s->host=table->host;s->epoch=table->epoch;
    s->steam_id=peer->profile.steam_id;s->transport=peer->transport;s->generation=peer->generation;
}
static int filtered_stream_consume(void *context,u32 message,u8 *payload,u32 length) {
    FilteredStream *s=(FilteredStream *)context;
    int result;
    if(!filtered_stream_current(s))return 1;
    result=application_dispatch(s->peer,message,payload,length,s->env);
    if(result==1) {s->dropped++;return 0;}
    if(result!=0 && result!=2) {s->unavailable++;return 1;}
    if(s->sink(s->context,message,payload,length)) {s->sink_errors++;return 1;}
    if(result==2)s->modified++;else s->allowed++;
    return 0;
}
int filtered_stream_feed(FilteredStream *s,const u8 *input,u32 size,u32 *used,u32 *frames) {
    if(!filtered_stream_current(s))s->frame.failed=1;
    return frame_stream_feed(&s->frame,input,size,filtered_stream_consume,s,used,frames);
}
u32 filtered_stream_size(void) {return sizeof(FilteredStream);}






typedef int (*GuardedRead)(void *,u64,void *,u32);
typedef struct LocalSnapshot {
    u32 available,local_sid,area,online_id,session_type;
    float position[3];
} LocalSnapshot;
static int read_at(GuardedRead read,void *context,u64 address,u32 offset,void *out,u32 size) {
    if(!address || address>~0ULL-offset-size)return 0;
    return read(context,address+offset,out,size)!=0;
}
typedef struct NativeConnectionRow {u64 node,connection,steam_id;} NativeConnectionRow;
typedef struct NativeConnectionSnapshot {
    u64 head,count;
    NativeConnectionRow rows[DEFENSE_PEERS];
} NativeConnectionSnapshot;
u32 native_connection_snapshot_size(void) {return sizeof(NativeConnectionSnapshot);}
typedef struct NativeTrackedConnection {u64 node,connection,steam_id,generation;} NativeTrackedConnection;
typedef struct NativeConnectionTracker {
    u64 epoch,last_generation;
    u32 count,reserved;
    NativeTrackedConnection rows[DEFENSE_PEERS];
} NativeConnectionTracker;
u32 native_connection_tracker_size(void) {return sizeof(NativeConnectionTracker);}




int native_connection_tracker_init(NativeConnectionTracker *t,u64 epoch,u64 generation_floor) {
    if(!t || !epoch || epoch<=t->epoch || generation_floor<t->last_generation)return 0;
    clear_bytes(t,sizeof(*t));t->epoch=epoch;t->last_generation=generation_floor;return 1;
}
static int native_row_equal(const NativeTrackedConnection *a,const NativeConnectionRow *b) {
    return a->node==b->node && a->connection==b->connection && a->steam_id==b->steam_id;
}
int native_connection_tracker_publish(NativeConnectionTracker *t,ConnectionInbox *inbox,
        const NativeConnectionSnapshot *snapshot,u64 epoch) {
    ConnectionEvent events[DEFENSE_PEERS*2];u64 generations[DEFENSE_PEERS],next;
    u32 i,j,n=0;int found;
    if(!t || !inbox || !snapshot || !epoch || t->epoch!=epoch || !snapshot->head ||
       t->count>DEFENSE_PEERS || snapshot->count>DEFENSE_PEERS)return connection_inbox_fault(inbox);
    for(i=0;i<(u32)snapshot->count;i++) {
        if(!snapshot->rows[i].node || !snapshot->rows[i].connection || !snapshot->rows[i].steam_id)return connection_inbox_fault(inbox);
        for(j=0;j<i;j++)if(snapshot->rows[j].node==snapshot->rows[i].node ||
            snapshot->rows[j].connection==snapshot->rows[i].connection ||
            snapshot->rows[j].steam_id==snapshot->rows[i].steam_id)return connection_inbox_fault(inbox);
    }
    next=t->last_generation;
    for(i=0;i<t->count;i++) {
        found=0;
        for(j=0;j<(u32)snapshot->count;j++)if(native_row_equal(&t->rows[i],&snapshot->rows[j]))found=1;
        if(!found) {
            events[n].epoch=epoch;events[n].steam_id=t->rows[i].steam_id;
            events[n].transport=t->rows[i].connection;events[n].generation=t->rows[i].generation;
            events[n].next_epoch=0;events[n].kind=2;events[n].reserved=0;n++;
        }
    }
    for(i=0;i<(u32)snapshot->count;i++) {
        found=-1;
        for(j=0;j<t->count;j++)if(native_row_equal(&t->rows[j],&snapshot->rows[i]))found=(int)j;
        if(found>=0)generations[i]=t->rows[found].generation;
        else {
            if(next==~0ULL)return connection_inbox_fault(inbox);
            generations[i]=++next;events[n].epoch=epoch;events[n].steam_id=snapshot->rows[i].steam_id;
            events[n].transport=snapshot->rows[i].connection;events[n].generation=next;
            events[n].next_epoch=0;events[n].kind=1;events[n].reserved=0;n++;
        }
    }
    

    if(!connection_inbox_push_batch(inbox,events,n))return 0;
    clear_bytes(t->rows,sizeof(t->rows));t->count=(u32)snapshot->count;t->last_generation=next;
    for(i=0;i<t->count;i++) {
        t->rows[i].node=snapshot->rows[i].node;t->rows[i].connection=snapshot->rows[i].connection;
        t->rows[i].steam_id=snapshot->rows[i].steam_id;t->rows[i].generation=generations[i];
    }
    return 1;
}



int native_connection_snapshot(GuardedRead read,void *context,u64 manager,
        u64 backing_vtable,u64 identity_vtable,NativeConnectionSnapshot *out) {
    u64 head,count,node,previous,next,back,connection,backing,identity,vt,sid;
    u64 saved_backing[DEFENSE_PEERS],saved_identity[DEFENSE_PEERS];u32 pass,i,j;
    if(!out)return 0;clear_bytes(out,sizeof(*out));
    if(!read || !manager || !backing_vtable || !identity_vtable)return 0;
    for(pass=0;pass<2;pass++) {
        if(!read_at(read,context,manager,0x48,&head,8) || !head ||
           !read_at(read,context,manager,0x50,&count,8) || count>DEFENSE_PEERS ||
           !read_at(read,context,head,0,&node,8))goto invalid;
        if(pass && (head!=out->head || count!=out->count))goto invalid;
        previous=head;
        for(i=0;i<(u32)count;i++) {
            if(!node || node==head || !read_at(read,context,node,8,&back,8) || back!=previous ||
               !read_at(read,context,node,0,&next,8) ||
               !read_at(read,context,node,16,&connection,8) || !connection ||
               !read_at(read,context,connection,8,&backing,8) || !backing ||
               !read_at(read,context,backing,0,&vt,8) || vt!=backing_vtable ||
               !read_at(read,context,backing,0x18,&identity,8) || !identity ||
               !read_at(read,context,identity,0,&vt,8) || vt!=identity_vtable ||
               !read_at(read,context,identity,0x48,&sid,8) || !sid)goto invalid;
            for(j=0;j<i;j++)if(out->rows[j].node==node || out->rows[j].connection==connection ||
                                out->rows[j].steam_id==sid)goto invalid;
            if(pass) {
                if(out->rows[i].node!=node || out->rows[i].connection!=connection ||
                   out->rows[i].steam_id!=sid || saved_backing[i]!=backing || saved_identity[i]!=identity)goto invalid;
            } else {
                out->rows[i].node=node;out->rows[i].connection=connection;out->rows[i].steam_id=sid;
                saved_backing[i]=backing;saved_identity[i]=identity;
            }
            previous=node;node=next;
        }
        if(node!=head || !read_at(read,context,head,8,&back,8) || back!=previous)goto invalid;
        out->head=head;out->count=count;
    }
    return 1;
invalid:
    clear_bytes(out,sizeof(*out));return 0;
}
u32 native_local_snapshot(GuardedRead read,void *context,u64 world_global,
    u64 game_data_global,LocalSnapshot *out) {
    u64 world=0,player=0,modules=0,transform=0,game=0,data=0;
    u64 check_world=0,check_player=0,check_game=0,check_data=0;
    u16 sid=0;u8 session_type=0;u32 area=0,online=0,flags=0;
    float position[3];
    if(!out)return 0;
    clear_bytes(out,sizeof(*out));if(!read)return 0;
    if(read_at(read,context,world_global,0,&world,8) &&
       read_at(read,context,world,0x80,&player,8) && player) {
        if(read_at(read,context,player,0x78,&sid,2) &&
           read_at(read,context,player,0x1fe0,&area,4))flags|=1;
        if(read_at(read,context,player,0x1f90,&modules,8) &&
           read_at(read,context,modules,0x68,&transform,8) &&
           read_at(read,context,transform,0x80,position,12))flags|=4;
        if(!read_at(read,context,world_global,0,&check_world,8) || check_world!=world ||
           !read_at(read,context,world,0x80,&check_player,8) || check_player!=player)flags=0;
        if(flags&4) {
            u64 check_modules=0,check_transform=0;
            if(!read_at(read,context,player,0x1f90,&check_modules,8) || check_modules!=modules ||
               !read_at(read,context,modules,0x68,&check_transform,8) || check_transform!=transform)flags&=~4U;
        }
    }
    if(read_at(read,context,game_data_global,0,&game,8) &&
       read_at(read,context,game,0x10,&data,8) && data) {
        if(read_at(read,context,data,0x10,&online,4))flags|=2;
        if(read_at(read,context,data,0xfc,&session_type,1))flags|=8;
        if(!read_at(read,context,game_data_global,0,&check_game,8) || check_game!=game ||
           !read_at(read,context,game,0x10,&check_data,8) || check_data!=data)flags&=~10U;
    }
    if(flags&1) {out->local_sid=sid;out->area=area>>24;}
    if(flags&2)out->online_id=online;
    if(flags&4) {out->position[0]=position[0];out->position[1]=position[1];out->position[2]=position[2];}
    if(flags&8)out->session_type=session_type;
    out->available=flags;return flags;
}
u32 local_snapshot_size(void) {return sizeof(LocalSnapshot);}






typedef struct ActorSnapshot {
    u32 available,exists,is_player,npc_id;
    u64 actor,world,container;
} ActorSnapshot;
static int actor_observe(GuardedRead read,void *context,u64 global,u16 sid,ActorSnapshot *out) {
    u64 world=0,descriptor=0,table=0,actor=0,data=0,entries=0;
    u32 player_type=0,online=0,count=0,i,kind=sid>>11,index=sid&0x7ff;
    clear_bytes(out,sizeof(*out));
    if(sid==0xffff) {out->available=1;return 1;}
    if(!read_at(read,context,global,0,&world,8))return 0;
    out->world=world;
    if(!world) {out->available=1;return 1;}
    if(!read_at(read,context,world,8,&descriptor,8) || !descriptor ||
       !read_at(read,context,descriptor,0x18,&player_type,4))return 0;
    if(kind==player_type) {
        if(!read_at(read,context,world,0x40,&table,8))return 0;
        out->container=table;
        if(table)for(i=0;i<6;i++) {
            if(!read_at(read,context,table,i*0x38,&actor,8))return 0;
            if(!actor)continue;
            if(!read_at(read,context,actor,0x1fa0,&data,8))return 0;
            if(!data)continue;
            if(!read_at(read,context,data,0x10,&online,4))return 0;
            if(online==index) {out->actor=actor;out->exists=1;out->is_player=1;break;}
        }
    } else {
        if(!read_at(read,context,world,0x518+kind*8,&table,8))return 0;
        out->container=table;
        if(table) {
            if(!read_at(read,context,table,0,&count,4))return 0;
            if(index<count) {
                if(!read_at(read,context,table,8,&entries,8) || !entries ||
                   !read_at(read,context,entries,index*0x38,&actor,8))return 0;
                if(actor) {
                    if(!read_at(read,context,actor,8,&out->npc_id,4))return 0;
                    out->actor=actor;out->exists=1;
                }
            }
        }
    }
    out->available=1;return 1;
}
u32 native_actor_snapshot(GuardedRead read,void *context,u64 world_global,u32 sid,ActorSnapshot *out) {
    ActorSnapshot first,second;
    if(!out)return 0;
    clear_bytes(out,sizeof(*out));
    if(!read || sid>0xffff || !actor_observe(read,context,world_global,(u16)sid,&first) ||
       !actor_observe(read,context,world_global,(u16)sid,&second))return 0;
    if(first.exists!=second.exists || first.is_player!=second.is_player ||
       first.npc_id!=second.npc_id || first.actor!=second.actor ||
       first.world!=second.world || first.container!=second.container)return 0;
    out->available=1;out->exists=first.exists;out->is_player=first.is_player;
    out->npc_id=first.npc_id;out->actor=first.actor;
    out->world=first.world;out->container=first.container;return 1;
}
u32 actor_snapshot_size(void) {return sizeof(ActorSnapshot);}








typedef struct NativeQueueRecord {
    u64 payload,identity;
    u32 channel,size,retries,queue_kind;
} NativeQueueRecord;
u32 native_queue_record_size(void) {return sizeof(NativeQueueRecord);}
int native_queue_snapshot(GuardedRead read,void *context,u64 sprj,
                         NativeQueueRecord *out,u32 capacity,u32 *count) {
    u64 heads[6],check[3],fields[3],start,end,limit,record;
    u32 kind,stride,offset,n,total=0,i,j;
    if(!count)return 0;
    *count=0;
    if(!read || !out || !sprj || !capacity || capacity>4096)return 0;
    for(kind=0;kind<2;kind++) {
        offset=kind?0x308:0x2b0;stride=kind?0x68:0x58;
        if(!read_at(read,context,sprj,offset,&heads[kind*3],24))return 0;
        start=heads[kind*3];end=heads[kind*3+1];limit=heads[kind*3+2];
        if(!start) {if(end || limit)return 0;continue;}
        if(end<start || limit<end || (end-start)%stride)return 0;
        if((end-start)/stride>capacity-total)return 0;
        n=(u32)((end-start)/stride);
        for(i=0;i<n;i++) {
            record=start+(u64)i*stride;
            if(!read_at(read,context,record,0x40,fields,24) || !fields[1] ||
               (u32)fields[0]>7 || (u32)fields[2]>0x7fffffff)return 0;
            for(j=0;j<total;j++)if(out[j].payload==fields[1])return 0;
            out[total].payload=fields[1];out[total].identity=record;
            out[total].channel=(u32)fields[0];out[total].size=(u32)fields[2];
            out[total].retries=(u32)(fields[2]>>32);out[total].queue_kind=kind;
            total++;
        }
    }
    for(kind=0;kind<2;kind++) {
        if(!read_at(read,context,sprj,kind?0x308:0x2b0,check,24))return 0;
        for(j=0;j<3;j++)if(check[j]!=heads[kind*3+j])return 0;
    }
    *count=total;return 1;
}




int native_queue_appended(const NativeQueueRecord *before,u32 before_count,
                          const NativeQueueRecord *after,u32 after_count,
                          NativeQueueRecord *created) {
    u32 i,j,k,found,new_count=0;const NativeQueueRecord *candidate=0;
    if(!created)return -1;
    clear_bytes(created,sizeof(*created));
    if(before_count>4096 || after_count>4096 || (before_count && !before) ||
       (after_count && !after) || after_count<before_count || after_count>before_count+1)return -1;
    for(i=0;i<before_count;i++) {
        if(!before[i].payload)return -1;
        for(k=0;k<i;k++)if(before[k].payload==before[i].payload)return -1;
        found=0;
        for(j=0;j<after_count;j++)if(before[i].payload==after[j].payload) {
            if(before[i].channel!=after[j].channel || before[i].size!=after[j].size ||
               before[i].retries!=after[j].retries || before[i].queue_kind!=after[j].queue_kind)return -1;
            found++;
        }
        if(found!=1)return -1;
    }
    for(i=0;i<after_count;i++) {
        if(!after[i].payload || !after[i].identity || after[i].channel>7 ||
           after[i].size>0x7fffffff || after[i].queue_kind>1)return -1;
        for(k=0;k<i;k++)if(after[k].payload==after[i].payload)return -1;
        found=0;for(j=0;j<before_count;j++)if(after[i].payload==before[j].payload)found=1;
        if(!found) {
            if(++new_count>1)return -1;
            candidate=&after[i];
        }
    }
    if(new_count) {
        for(i=0;i<sizeof(*created);i++)((u8 *)created)[i]=((const u8 *)candidate)[i];
        return 1;
    }
    return 0;
}





typedef struct NativeTargetContext {
    GuardedRead read;void *read_context;
    u64 world_global,coop_global,expected_coop;
    const u32 *protected_ids;
    u32 protected_count,failed,ready,pad;
} NativeTargetContext;
u32 native_target_context_size(void) {return sizeof(NativeTargetContext);}
int native_npc_prepare(NpcEnvironment *env,NativeTargetContext *context,
        u64 local_steam,u64 host_steam,u32 role,const u8 *permissions,u32 permission_count) {
    u64 coop=0,check=0;
    if(env)clear_bytes(env,sizeof(*env));
    if(!context)return 0;
    context->ready=0;context->failed=0;context->expected_coop=0;
    if(!env || !context->read || !context->world_global || !context->coop_global ||
       !context->protected_ids || !context->protected_count ||
       !local_steam || !host_steam || !permissions || permission_count!=22)return 0;
    if(!read_at(context->read,context->read_context,context->coop_global,0,&coop,8) ||
       !read_at(context->read,context->read_context,context->coop_global,0,&check,8) || coop!=check)return 0;
    context->expected_coop=coop;context->ready=1;
    env->is_host=local_steam==host_steam;
    env->role_allowed=role<permission_count && permissions[role]!=0;
    env->coop_exists=coop!=0;env->context=context;env->resolve=native_target_resolve;
    return 1;
}
void native_target_resolve(void *opaque,u16 sid,TargetState *target) {
    NativeTargetContext *context=(NativeTargetContext *)opaque;
    ActorSnapshot actor;u64 coop=0,check=0;u32 i,id,match=0;
    if(!target)return;
    clear_bytes(target,sizeof(*target));
    if(!context)return;
    if(!context->ready || !context->read || !context->protected_ids ||
       !native_actor_snapshot(context->read,context->read_context,context->world_global,sid,&actor)) {
        context->failed=1;return;
    }
    target->exists=actor.exists;target->is_player=actor.is_player;
    if(!actor.exists || actor.is_player)return;
    for(i=0;i<context->protected_count;i++)if(context->protected_ids[i]==actor.npc_id) {
        target->is_protected=1;break;
    }
    if(!target->is_protected)return;
    if(!read_at(context->read,context->read_context,context->coop_global,0,&coop,8) ||
       coop!=context->expected_coop) {context->failed=1;return;}
    if(coop) {
        for(i=0;i<3;i++) {
            if(!read_at(context->read,context->read_context,coop,0x1afc+i*0x98,&id,4)) {
                context->failed=1;return;
            }
            if(id==actor.npc_id)match=1;
        }
        if(!read_at(context->read,context->read_context,context->coop_global,0,&check,8) || check!=coop) {
            context->failed=1;return;
        }
    }
    target->is_coop_npc=match;
}
int native_target_checked_policy(u32 message,u8 *packet,u32 length,DispatchEnvironment *env) {
    NativeTargetContext *context;TargetState target;DamageEnvironment damage;int result;
    if(!env || !env->npc.context || env->npc.resolve!=native_target_resolve)return 3;
    context=(NativeTargetContext *)env->npc.context;
    if(!context->ready)return 3;
    context->failed=0;
    if(message==4)result=npc_state_policy(packet,length,&env->npc);
    else if(message==0x46) {
        if(!env->npc_parser)return 3;
        result=native_npc_batch_policy(packet,length,&env->npc,env->npc_parser);
    } else if(message==0x15) {
        if(length!=0xc0 || !packet)return 1;
        native_target_resolve(context,*(u16 *)packet,&target);
        damage.target_exists=target.exists;damage.target_is_player=target.is_player;
        damage.is_host=env->npc.is_host;damage.target_protected=target.is_protected;
        damage.role_allowed=env->npc.role_allowed;damage.coop_state_exists=env->npc.coop_exists;
        damage.target_is_coop_npc=target.is_coop_npc;
        result=npc_damage_policy(length,&damage);
    } else return 3;
    return context->failed?3:result;
}

typedef void (*NativeWeaponLookup)(void *,int);
typedef struct NativeEquipmentContext {
    GuardedRead read;void *read_context;
    NativeWeaponLookup lookup;u64 param_global;
} NativeEquipmentContext;





int native_equipment_prepare(const u8 *packet,u32 length,const ProfileState *peer,
        EquipmentEnvironment *env,const NativeEquipmentContext *context) {
    u64 manager=0,check=0,result[6];u32 i;u8 upgrade[6],valid[6];
    if(!env)return 0;
    for(i=0;i<6;i++) {env->weapon_upgrade[i]=0;env->weapon_valid[i]=0;upgrade[i]=0;valid[i]=0;}
    if(!peer || !packet || length!=0x90)return 0;
    if(!(peer->flags&0x10))return 1;
    if(!context || !context->read || !context->lookup ||
       !read_at(context->read,context->read_context,context->param_global,0,&manager,8) || !manager)return 0;
    for(i=0;i<6;i++) {
        result[0]=0xffffffffULL;result[1]=0;result[2]=0xffffffffULL;
        result[3]=0xffffffffULL;result[4]=0;result[5]=0xffffffffULL;
        context->lookup(result,*(int *)(packet+12+i*4));
        if(result[1] && result[4]) {
            if(!read_at(context->read,context->read_context,result[4],0x57,&upgrade[i],1))return 0;
            valid[i]=1;
        }
    }
    if(!read_at(context->read,context->read_context,context->param_global,0,&check,8) || check!=manager)return 0;
    for(i=0;i<6;i++) {env->weapon_upgrade[i]=upgrade[i];env->weapon_valid[i]=valid[i];}
    return 1;
}

typedef u64 (*NativeClock)(void);
typedef struct NativeDispatchContext {
    NativeTargetContext target;
    NativeEquipmentContext equipment;
    u64 game_data_global,local_steam,host_steam;
    NativeClock clock;
    const u8 *role_permissions;
    u32 role_permission_count,pad;
} NativeDispatchContext;
u32 native_dispatch_context_size(void) {return sizeof(NativeDispatchContext);}





int native_prepare_dispatch(DispatchEnvironment *env,ConnectionState *peer,u32 message,u8 *packet,u32 length) {
    NativeDispatchContext *context;LocalSnapshot local;u32 flags,i;
    if(!env || !peer || !env->native_context)return 0;
    context=(NativeDispatchContext *)env->native_context;
    if(message==0xc || message==0x18 || message==0x49) {
        if(!context->clock)return 0;
        env->equipment.now_ms=context->clock();
    }
    if(message==0xc) {
        if(length!=0x90)return 1; 
        return native_equipment_prepare(packet,length,&peer->profile,&env->equipment,&context->equipment);
    }
    if(message==4 || message==0x15 || message==0x46) {
        return native_npc_prepare(&env->npc,&context->target,context->local_steam,context->host_steam,
                                 peer->profile.role,context->role_permissions,context->role_permission_count);
    }
    if(message!=0xe && message!=0x12 && message!=0x1c && message!=0x1f && message!=0x31)return 1;
    env->local_valid=0;env->local_online_valid=0;env->local_sid=0;env->local_online_id=0;
    clear_bytes(&env->event,sizeof(env->event));clear_bytes(&env->map,sizeof(env->map));
    clear_bytes(&env->grab,sizeof(env->grab));
    if((message==0xe || message==0x31) && (!context->local_steam || !context->host_steam))return 0;
    flags=native_local_snapshot(context->target.read,context->target.read_context,
        context->target.world_global,context->game_data_global,&local);
    env->local_valid=(flags&1)!=0;env->local_sid=local.local_sid;
    env->local_online_valid=(flags&2)!=0;env->local_online_id=local.online_id;
    env->event.host_id=context->host_steam;env->event.local_map_area=local.area;
    env->event.session_type=local.session_type;
    env->map.is_host=context->local_steam==context->host_steam;
    env->map.valid=env->local_valid;env->map.area=local.area;
    env->grab.valid=(flags&5)==5;env->grab.online_id=peer->profile.online_id;
    env->grab.local_sid=local.local_sid;
    for(i=0;i<3;i++) {env->grab.peer_position[i]=peer->position.xyz[i];env->grab.local_position[i]=local.position[i];}
    if(message==0xe)return (flags&9)==9;
    if(message==0x12)return (flags&5)==5;
    if(message==0x1c)return (flags&1)!=0;
    if(message==0x1f)return (flags&2)!=0;
    return !env->map.is_host || (flags&1)!=0;
}




typedef u32 (*NativeThreadId)(void);
typedef struct NativeLifecycleContext {
    void *original;
    void *manager;
    ConnectionInbox *inbox;
    NativeConnectionTracker *tracker;
    GuardedRead read;
    void *read_context;
    u64 backing_vtable,identity_vtable,epoch;
    u32 kind,owner_thread;
    NativeThreadId current_thread;
} NativeLifecycleContext;
typedef struct NativeLifecycleLease {
    NativeLifecycleContext *context;
    u32 active,completed;
} NativeLifecycleLease;
u32 native_lifecycle_context_size(void) {return sizeof(NativeLifecycleContext);}
void native_lifecycle_end(void *context,DatagramAdapter *opaque) {
    NativeLifecycleLease *lease=(NativeLifecycleLease *)opaque;
    NativeLifecycleContext *c=(NativeLifecycleContext *)context;
    if(!lease || lease->context!=c || !lease->active)return;
    lease->active=0;connection_inbox_mutation_end(c->inbox,lease->completed);
}
static int native_lifecycle_observe(NativeLifecycleContext *c,NativeConnectionSnapshot *snapshot) {
    return native_connection_snapshot(c->read,c->read_context,(u64)c->manager,
        c->backing_vtable,c->identity_vtable,snapshot);
}
static int native_lifecycle_publish(NativeLifecycleContext *c,NativeConnectionSnapshot *snapshot) {
    return native_connection_tracker_publish(c->tracker,c->inbox,snapshot,c->epoch);
}
u32 native_lifecycle_call_guarded(void *manager,void *identity,u64 unused2,u64 unused3,
        u64 unused4,NativeLifecycleContext *c,NativeConsumeCleanup *state) {
    NativeLifecycleLease *lease;NativeConnectionSnapshot snapshot;
    u64 backing,object,vt,sid;u32 i,j,ok=0;
    if(!c || !c->original || c->kind<1 || c->kind>3)return 0;
    if(!state || state->end || state->context || state->adapter)goto original_only;
    

    if(manager!=c->manager || !c->inbox || !c->tracker || !c->read ||
       !c->current_thread || !c->owner_thread || c->current_thread()!=c->owner_thread ||
       (c->kind!=3 && !identity))goto original_only;
    lease=(NativeLifecycleLease *)((u8 *)state+sizeof(*state));
    lease->context=c;lease->active=0;lease->completed=0;
    state->end=native_lifecycle_end;state->context=c;state->adapter=(DatagramAdapter *)lease;
    if(!connection_inbox_mutation_begin(c->inbox))goto invoke_original;
    lease->active=1;
    if(!native_lifecycle_observe(c,&snapshot) || !native_lifecycle_publish(c,&snapshot))goto invoke_original;
    if(c->kind==3) {
        snapshot.count=0;
        if(!native_lifecycle_publish(c,&snapshot))goto invoke_original;
    } else if(c->kind==2) {
        if(!read_at(c->read,c->read_context,(u64)identity,0,&backing,8) ||
           !read_at(c->read,c->read_context,backing,0,&vt,8) || vt!=c->backing_vtable ||
           !read_at(c->read,c->read_context,backing,0x18,&object,8) ||
           !read_at(c->read,c->read_context,object,0,&vt,8) || vt!=c->identity_vtable ||
           !read_at(c->read,c->read_context,object,0x48,&sid,8) || !sid)goto invoke_original;
        j=0;
        for(i=0;i<(u32)snapshot.count;i++)if(snapshot.rows[i].steam_id!=sid) {
            snapshot.rows[j].node=snapshot.rows[i].node;
            snapshot.rows[j].connection=snapshot.rows[i].connection;
            snapshot.rows[j].steam_id=snapshot.rows[i].steam_id;j++;
        }
        snapshot.count=j;
        if(!native_lifecycle_publish(c,&snapshot))goto invoke_original;
    }
    ok=1;
invoke_original:
    if(c->kind==3)((void (*)(void *))c->original)(manager);
    else ((void (*)(void *,void *))c->original)(manager,identity);
    if(ok && native_lifecycle_observe(c,&snapshot) && native_lifecycle_publish(c,&snapshot))lease->completed=1;
    native_consume_cleanup(state);return lease->completed;
original_only:
    connection_inbox_fault(c->inbox);
    if(c->kind==3)((void (*)(void *))c->original)(manager);
    else ((void (*)(void *,void *))c->original)(manager,identity);
    return 0;
}





typedef struct FixedBasicConfig {
    NativeConsumeOriginal original;
    const u32 *denied_bullets;
    u32 denied_bullet_count;
    volatile u32 enabled;
} FixedBasicConfig;
u32 fixed_basic_consume(void *manager,void *identity,u32 message,u8 *packet,
                        u32 capacity,FixedBasicConfig *config) {
    u32 received;int decision=0;
    if(!config || !config->original)return 0;
    received=config->original(manager,identity,message,packet,capacity);
    if(!config->enabled || !received)return received;
    if(!packet || received>capacity || received>0x7fffffff)return 0;
    switch(message) {
    case 0x14:decision=received!=0xb0;break;
    case 0x24:case 0x3d:decision=effect_policy(packet,received,message);break;
    case 0x27:decision=1;break;
    case 0x3f:case 0x40:
        if(!config->denied_bullets || config->denied_bullet_count!=13)return 0;
        decision=bullet_policy(packet,received,message==0x3f?0xd0:0x100,
                               config->denied_bullets,config->denied_bullet_count);break;
    default:break; 
    }
    return decision==1?0:received;
}





typedef struct FixedExperimental {
    FixedBasicConfig basic;
    GuardedRead read;
    void (*enter)(void *);
    void (*leave)(void *);
    u64 gate,base;
    volatile u64 revision;
    u64 session,generation,seen,dropped,modified,unavailable;
    DispatchEnvironment env;
    NativeDispatchContext native;
    ConnectionTable table;
    u8 scratch[0x3000];
    u64 ingress_seen,ingress_dropped,ingress_stream,ingress_forwarded;
} FixedExperimental;
typedef struct FixedExperimentalLifecycle {
    void *original;
    FixedExperimental *runtime;
    u32 kind;
} FixedExperimentalLifecycle;
u32 fixed_experimental_size(void) {return sizeof(FixedExperimental);}
u32 fixed_experimental_status_offset(void) {return (u32)(u64)&((FixedExperimental *)0)->seen;}
u32 fixed_experimental_ingress_status_offset(void) {return (u32)(u64)&((FixedExperimental *)0)->ingress_seen;}
u32 fixed_experimental_initialize(FixedExperimental *c,const u64 *v) {
    if(!c || !v || !v[0] || !v[1] || !v[2] || !v[3] || !v[4] || !v[5] ||
       !v[6] || v[7]!=133 || !v[8] || v[9]!=623 || !v[10] || v[11]!=13 ||
       !v[12] || !v[13] || !v[14] || v[15]!=22 || !v[16] || !v[17])return 0;
    clear_bytes(c,sizeof(*c));
    c->basic.original=(NativeConsumeOriginal)v[0];c->basic.denied_bullets=(const u32 *)v[10];
    c->basic.denied_bullet_count=13;c->read=(GuardedRead)v[1];
    c->enter=(void (*)(void *))v[2];c->leave=(void (*)(void *))v[3];c->base=v[5];c->revision=1;
    c->env.events=(const EventRule *)v[6];c->env.event_count=(u32)v[7];
    c->env.map_events=(const MapEvent *)v[8];c->env.map_event_count=(u32)v[9];
    c->env.denied_bullets=(const u32 *)v[10];c->env.denied_bullet_count=13;
    c->env.invalid_roles=(const u8 *)v[12];c->env.safe_name=(const u16 *)v[13];
    c->env.position_constructor=(NativeConstructor)(c->base+0x776010);
    c->env.animation_constructor=(NativeConstructor)(c->base+0x7764e0);
    c->env.npc_parser=(NativeParser)(c->base+0x786870);c->env.scratch=c->scratch;
    c->env.native_context=&c->native;
    c->native.target.read=c->read;c->native.target.world_global=c->base+0x477fdb8;
    c->native.target.coop_global=c->base+0x475ac00;
    c->native.target.protected_ids=(const u32 *)v[16];c->native.target.protected_count=(u32)v[17];
    c->native.equipment.read=c->read;c->native.equipment.lookup=(NativeWeaponLookup)(c->base+0xe41670);
    c->native.equipment.param_global=c->base+0x4798108;
    c->native.game_data_global=c->base+0x47572b8;c->native.clock=(NativeClock)v[4];
    c->native.role_permissions=(const u8 *)v[14];c->native.role_permission_count=22;
    return sizeof(*c);
}
static int fixed_experimental_identity(FixedExperimental *c,u64 wrapper,u64 *sid) {
    u64 backing=0,identity=0,again=0;
    *sid=0;
    if(!read_at(c->read,0,wrapper,0,&backing,8) || !backing ||
       !read_at(c->read,0,backing,0x18,&identity,8) || !identity ||
       !read_at(c->read,0,identity,0x48,sid,8) || !*sid ||
       !read_at(c->read,0,wrapper,0,&again,8) || again!=backing ||
       !read_at(c->read,0,backing,0x18,&again,8) || again!=identity)return 0;
    return 1;
}
static int fixed_experimental_session(FixedExperimental *c,u64 *session,u64 *lobby,u64 *host,u64 *local) {
    u64 sprj=0,singleton=0,begin=0,end=0,member=0,id=0,again=0,owner=0;u32 i,owners=0;u8 flag;
    *session=0;*lobby=0;*host=0;*local=0;
    if(!read_at(c->read,0,c->base+0x4796260,0,&sprj,8) || !sprj ||
       !read_at(c->read,0,sprj,0x18,session,8) || !*session ||
       !read_at(c->read,0,*session,0x3f8,lobby,8) || !*lobby ||
       !read_at(c->read,0,*session,0x68,&begin,8) ||
       !read_at(c->read,0,*session,0x70,&end,8) || end<begin || (end-begin)%8 || (end-begin)/8>16 ||
       !read_at(c->read,0,c->base+0x4930d70,0,&singleton,8) || !singleton ||
       !fixed_experimental_identity(c,singleton+0x18,local))return 0;
    for(i=0;i<(end-begin)/8;i++) {
        if(!read_at(c->read,0,begin,i*8,&member,8) || !member ||
           !read_at(c->read,0,member,0xad,&flag,1))return 0;
        if(flag) {
            if(!fixed_experimental_identity(c,member+0x68,&id) ||
               !read_at(c->read,0,member,0xc8,&again,8) || again!=id)return 0;
            owner=id;owners++;
        }
    }
    if(owners!=1 || !read_at(c->read,0,*session,0x68,&again,8) || again!=begin ||
       !read_at(c->read,0,*session,0x70,&again,8) || again!=end ||
       !read_at(c->read,0,*session,0x3f8,&again,8) || again!=*lobby ||
       !read_at(c->read,0,sprj,0x18,&again,8) || again!=*session)return 0;
    *host=owner;return 1;
}
void fixed_experimental_end(void *context,DatagramAdapter *unused) {
    FixedExperimental *c=(FixedExperimental *)context;
    if(c)c->leave(&c->gate);
}

u32 fixed_experimental_consume(void *manager,void *identity,u32 message,u8 *packet,u32 capacity,
        FixedExperimental *c,NativeConsumeCleanup *state) {
    u32 received,i,result;int slot=-1,decision;u64 revision,sid,session,lobby,host,local;
    u64 check_session,check_lobby,check_host,check_local;
    if(!c || !state || !c->basic.original)return 0;
    revision=c->revision;
    received=c->basic.original(manager,identity,message,packet,capacity);
    if(!c->basic.enabled || !received)return received;
    if(!packet || received>capacity || received>0x7fffffff)return 0;
    c->enter(&c->gate);
    state->end=fixed_experimental_end;state->context=c;state->adapter=(DatagramAdapter *)c;
    c->seen++;result=received;
    if(revision!=c->revision) {c->dropped++;result=0;goto done;}
    if(!fixed_experimental_identity(c,(u64)identity,&sid) ||
       !fixed_experimental_session(c,&session,&lobby,&host,&local))goto unavailable;
    if(c->session!=session || c->table.lobby!=lobby || c->table.host!=host) {
        c->session=session;connection_session(&c->table,lobby,host,++c->revision);
    }
    c->native.local_steam=local;c->native.host_steam=host;
    for(i=0;i<DEFENSE_PEERS;i++)if(c->table.peers[i].active && c->table.peers[i].profile.steam_id==sid) {slot=(int)i;break;}
    if(slot<0)slot=connection_open(&c->table,sid,sid,++c->generation);
    if(slot<0)goto unavailable;
    decision=application_dispatch(&c->table.peers[slot],message,packet,received,&c->env);
    if(decision==3)goto unavailable;
    if(!fixed_experimental_session(c,&check_session,&check_lobby,&check_host,&check_local) ||
       check_session!=session || check_lobby!=lobby || check_host!=host || check_local!=local) {
        c->dropped++;result=0;goto done;
    }
    if(decision==1) {c->dropped++;result=0;}
    else if(decision==2)c->modified++;
    goto done;
unavailable:
    

    c->unavailable++;decision=0;
    if(message==0x14)decision=received!=0xb0;
    else if(message==0x27)decision=1;
    else if(message==0x24 || message==0x3d)decision=effect_policy(packet,received,message);
    else if(message==0x3f || message==0x40)decision=bullet_policy(packet,received,
        message==0x3f?0xd0:0x100,c->basic.denied_bullets,13);
    if(decision==1) {c->dropped++;result=0;}else if(decision==2)c->modified++;
done:
    native_consume_cleanup(state);return result;
}

u32 fixed_experimental_lifecycle(void *manager,void *identity,u32 a,void *b,u32 d,
        FixedExperimentalLifecycle *l,NativeConsumeCleanup *unused) {
    


    FixedExperimental *c;u64 sid=0;u32 i;
    if(!l || !l->original || !l->runtime)return 0;
    c=l->runtime;c->enter(&c->gate);c->revision++;
    if(l->kind==3 || (l->kind==2 && !fixed_experimental_identity(c,(u64)identity,&sid))) {
        connection_session(&c->table,0,0,c->revision);c->session=0;
    } else if(l->kind==2) {
        for(i=0;i<DEFENSE_PEERS;i++)if(c->table.peers[i].active && c->table.peers[i].profile.steam_id==sid)
            clear_bytes(&c->table.peers[i],sizeof(ConnectionState));
    }
    c->leave(&c->gate);
    if(l->kind==3)((void (*)(void *))l->original)(manager);
    else ((void (*)(void *,void *))l->original)(manager,identity);
    return 0;
}






typedef void (*FixedIngressOriginal)(void *,void *,u32,const u8 *,u32);

u32 fixed_experimental_ingress(void *manager,void *identity,u32 channel,const u8 *frame,u32 length,
        FixedExperimentalLifecycle *binding,NativeConsumeCleanup *unused) {
    FixedExperimental *c;u32 message=0,payload=0;int decision;
    if(!binding || !binding->runtime || !binding->original)return 0;
    c=binding->runtime;
    if(!c->basic.enabled) {
        ((FixedIngressOriginal)binding->original)(manager,identity,channel,frame,length);return 0;
    }
    if(channel>7 || (!frame && length) || length>0x7fffffff)decision=1;
    else decision=native_frame_header(frame,length,channel,&message,&payload);
    

    c->enter(&c->gate);c->ingress_seen++;
    if(decision==1)c->ingress_dropped++;
    else {c->ingress_forwarded++;if(decision==2)c->ingress_stream++;}
    c->leave(&c->gate);
    
    if(decision!=1)((FixedIngressOriginal)binding->original)(manager,identity,channel,frame,length);
    return decision==1;
}






u32 transport_receive_bounds(const u8 *wire,u32 received,u32 capacity) {
    u32 kind,encrypted;
    if(!wire || !received || received>capacity || received>0x7fffffff)return 1;
    kind=wire[0]&7;encrypted=wire[0]&0x40;
    if(kind>3)return 1;
    if(encrypted && (kind>1 || received<7))return 1;
    return 0;
}





typedef u8 (*FixedRawReceive)(void *,u8 *,u32,u32 *,u64 *,u32);

u32 fixed_raw_receive(void *object,u8 *wire,u32 capacity,u32 *received,
        u64 *sender,u32 channel,FixedExperimental *c) {
    u8 result=((FixedRawReceive)(*(u64 **)object)[2])
        (object,wire,capacity,received,sender,channel);
    if(!result || !c->basic.enabled)return result;
    if(!received || transport_receive_bounds(wire,*received,capacity)) {
        if(received)*received=0;
        return 0;
    }
    return result;
}
