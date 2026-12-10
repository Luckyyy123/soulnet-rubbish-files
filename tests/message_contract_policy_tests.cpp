#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/message_contracts.hpp"
#include "rf/contract_event_validation.hpp"
#include "rf/npc_batch_parser.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace rf {
int FrozenInspectDefensePayload(ConnectionState*,u32,u8*,u32,const BsDefenseFacts*) noexcept;
bool FrozenDefenseMessageRegistered(u32) noexcept;
namespace npc {int FrozenInspectNpcBatchValues(const std::uint8_t*,std::size_t,const BsDefenseFacts*) noexcept;}
}
namespace tables {
#include "../src/static_tables.inc"
}
namespace {
u64 checks=0,cases=0,guarded=0;
[[noreturn]] void Fail(const char* expression,int line,u32 message=0,u32 length=0) {
    std::fprintf(stderr,"FAIL contract policy line=%d msg=%x bytes=%u %s\n",line,message,length,expression);ExitProcess(1);
}
#define CHECK(x) do{++checks;if(!(x))Fail(#x,__LINE__);}while(0)
constexpr u32 Pilot[]{0x31,0x3f,0x40,0x46};
BsDefenseFacts Facts() {
    BsDefenseFacts facts{};facts.size=sizeof(facts);facts.version=1;facts.host_id=1;
    facts.map={1,1,30};facts.npc_is_host=1;facts.npc_role_allowed=1;facts.npc_coop_exists=1;
    return facts;
}
ConnectionState Peer(u32 active=1,u32 flags=0) {
    ConnectionState peer{};peer.active=active;peer.profile.flags=flags;peer.profile.steam_id=0x123456789abcdef0;
    peer.profile.online_id=7;peer.transport=23;peer.generation=11;return peer;
}
template<class T>void Store(std::vector<u8>& bytes,std::size_t at,T value) {
    CHECK(at<=bytes.size() && sizeof(value)<=bytes.size()-at);std::memcpy(bytes.data()+at,&value,sizeof(value));
}
template<class T>void Append(std::vector<u8>& bytes,T value) {
    const auto at=bytes.size();bytes.resize(at+sizeof(value));Store(bytes,at,value);
}
std::vector<u8> Event(u32 id,u16 mode,u32 body) {
    std::vector<u8> bytes(0x18+body);Store(bytes,2,mode);Store(bytes,4,body);Store(bytes,8,id);return bytes;
}
std::vector<u8> Bullet(u32 message,u32 count,u32 id=10000) {
    const u32 stride=message==0x3f?0xd0:0x100;std::vector<u8> bytes(1+count*stride);
    bytes[0]=static_cast<u8>(count);
    for(u32 i=0;i<count;++i)Store(bytes,i*stride+0xa9,id);
    return bytes;
}
std::vector<u8> Npc(u32 count,u8 packed=0,u8 opaque=0) {
    std::vector<u8> bytes;Append(bytes,count);
    for(u32 i=0;i<count;++i) {
        Append(bytes,u32{0x10203040+i});Append(bytes,packed);
        for(u32 j=0;j<packed;++j)Append(bytes,static_cast<u16>(0xc001u+j));
        Append(bytes,opaque);for(u32 j=0;j<opaque;++j)Append(bytes,u64{0x0123456789abcdef}+j);
        Append(bytes,u8{0});Append(bytes,u8{0});
        for(unsigned j=0;j<5;++j)Append(bytes,u32{0});
    }
    return bytes;
}
BsContractDecision Differential(u32 message,const std::vector<u8>& input,const BsDefenseFacts* facts,
    int peer_mode=2,bool null_buffer=false,u32 supplied_length=0xffffffff,u32 flags=0) {
    ++cases;const auto length=supplied_length==0xffffffff?static_cast<u32>(input.size()):supplied_length;
    auto old_bytes=input,new_bytes=input,routed_bytes=input;
    auto old_peer=Peer(peer_mode==1?0u:1u,flags),new_peer=old_peer,routed_peer=old_peer;
    auto* old_target=peer_mode?&old_peer:nullptr;auto* new_target=peer_mode?&new_peer:nullptr;
    auto* routed_target=peer_mode?&routed_peer:nullptr;
    const auto old=rf::FrozenInspectDefensePayload(old_target,message,null_buffer?nullptr:old_bytes.data(),length,facts);
    BsContractDecision detail{};
    CHECK(rf::TryInspectMessageContract(new_target,message,null_buffer?nullptr:new_bytes.data(),length,facts,detail));
    const auto routed=rf::InspectDefensePayload(routed_target,message,null_buffer?nullptr:routed_bytes.data(),length,facts);
    if(detail.decision!=static_cast<u32>(old) || routed!=old || old_bytes!=new_bytes || old_bytes!=routed_bytes ||
        std::memcmp(&old_peer,&new_peer,sizeof(old_peer)) || std::memcmp(&old_peer,&routed_peer,sizeof(old_peer)))
        Fail("frozen decision / bytes / full owned state parity",__LINE__,message,length);
    CHECK(detail.size==sizeof(detail) && detail.version==1 && detail.reserved==0);
    BsContractEvent observed{};observed.message=message;observed.input_bytes=length;
    observed.decision=detail.decision;observed.reason=detail.reason;observed.checks=detail.checks;observed.passed=detail.passed;
    observed.missing_facts=detail.missing_facts;observed.flags=detail.flags;observed.available_facts=detail.available_facts;
    observed.format_status=detail.format_status;observed.contract_revision=detail.contract_revision;
    CHECK(rf::ValidateContractEventV1(observed)==rf::ContractEventIssue::None);

    CHECK(detail.contract_revision==BS_CONTRACT_REVISION && detail.reason>0 && detail.reason<BS_CONTRACT_REASON_COUNT);
    CHECK((detail.passed&~detail.checks)==0 && (detail.flags&BS_CONTRACT_EXISTING_POLICY));
    CHECK(detail.missing_facts==0 || detail.decision==BS_UNCOVERED);
    return detail;
}
void Catalog() {
    CHECK(sizeof(BsMessageContract)==64 && sizeof(BsContractDecision)==48 && sizeof(BsContractEvent)==64);
    CHECK(rf::MessageContractCount()==23 && !rf::MessageContractAt(23));
    u32 explained=0;
    for(std::size_t i=0;i<rf::MessageContractCount();++i) {
        const auto* contract=rf::MessageContractAt(i);CHECK(contract && contract==rf::FindMessageContract(contract->message));
        CHECK(contract->size==sizeof(*contract) && contract->version==1 && contract->revision==1);
        CHECK(contract->max_bytes<=BS_CONTRACT_MAX_PAYLOAD && contract->min_bytes<=contract->max_bytes);
        CHECK(contract->reserved[0]==0 && contract->reserved[1]==0 && contract->reserved[2]==0);
        if(i)CHECK(rf::MessageContractAt(i-1)->message<contract->message);
        if(contract->coverage==BS_CONTRACT_EXPLAINED)++explained;
        else CHECK(contract->format==BS_CONTRACT_LEGACY_FORMAT && contract->state_effects==BS_CONTRACT_STATE_EFFECT_UNSPECIFIED);
    }
    CHECK(explained==4);
    CHECK(rf::FindMessageContract(0x3f)->missing_policy==BS_CONTRACT_NO_FACTS_REQUIRED &&
        rf::FindMessageContract(0x40)->missing_policy==BS_CONTRACT_NO_FACTS_REQUIRED);
    for(u32 message=0;message<256;++message) {
        CHECK((rf::FindMessageContract(message)!=nullptr)==rf::FrozenDefenseMessageRegistered(message));
        CHECK(rf::DefenseMessageRegistered(message)==rf::FrozenDefenseMessageRegistered(message));
        bool pilot=false;for(auto value:Pilot)pilot=pilot || value==message;
        if(!pilot) {
            BsContractDecision output{};std::memset(&output,0xA5,sizeof(output));const auto before=output;
            std::vector<u8> bytes(8);auto peer=Peer();const auto old_peer=peer;
            CHECK(!rf::TryInspectMessageContract(&peer,message,bytes.data(),static_cast<u32>(bytes.size()),nullptr,output));
            CHECK(!std::memcmp(&before,&output,sizeof(output)) && !std::memcmp(&peer,&old_peer,sizeof(peer)));
        }
    }
    CHECK(std::strcmp(rf::ContractReasonName(BS_CONTRACT_PROTECTED_NPC),"protected_npc")==0);
    CHECK(std::strcmp(rf::ContractReasonName(0xffffffff),"unknown")==0);
}
void GlobalBoundaries() {
    std::vector<u8> one(1);auto facts=Facts();facts.version=2;
    for(auto message:Pilot) {
        CHECK(Differential(message,one,&facts,0,true,BS_CONTRACT_MAX_PAYLOAD+1).reason==BS_CONTRACT_INVALID_FACTS);
        CHECK(Differential(message,one,nullptr,0,true,1).reason==BS_CONTRACT_INVALID_BUFFER);
        CHECK(Differential(message,one,nullptr,0,false,BS_CONTRACT_MAX_PAYLOAD+1).reason==BS_CONTRACT_BAD_LENGTH);
        Differential(message,{},nullptr,0,true,0);
    }
    auto oversized=std::vector<u8>(BS_CONTRACT_MAX_PAYLOAD+1);
    for(auto message:Pilot)Differential(message,oversized,nullptr);
}
void Events() {
    auto facts=Facts();facts.available=BS_FACT_MAP;
    for(const auto& rule:tables::rf_map_events)for(const u16 mode:{u16{1},u16{2}}) {
        auto bytes=Event(rule.id,mode,mode==1?8u:12u);facts.map={1,1,rule.area};
        for(int peer=0;peer<3;++peer) {
            CHECK(Differential(0x31,bytes,&facts,peer).decision==BS_ALLOW);
            CHECK(Differential(0x31,bytes,nullptr,peer).reason==BS_CONTRACT_MISSING_MAP);
        }
        facts.map.is_host=0;CHECK(Differential(0x31,bytes,&facts).reason==BS_CONTRACT_NON_HOST);
        facts.map={1,0,rule.area};CHECK(Differential(0x31,bytes,&facts).reason==BS_CONTRACT_INVALID_MAP);
    }
    auto bytes=Event(123456,u16{1},8);facts.map={1,1,255};
    CHECK(Differential(0x31,bytes,&facts).reason==BS_CONTRACT_MAP_ROUTE_UNKNOWN);
    auto blocked=Event(13705644,u16{1},8);
    for(int peer=0;peer<3;++peer)CHECK(Differential(0x31,blocked,nullptr,peer).reason==BS_CONTRACT_BLOCKED_EVENT);
    Store(bytes,0,u16{1});CHECK(Differential(0x31,bytes,nullptr).reason==BS_CONTRACT_BAD_MARKER);
    Store(bytes,0,u16{0});Store(bytes,4,u32{7});CHECK(Differential(0x31,bytes,nullptr).reason==BS_CONTRACT_BAD_DECLARED_LENGTH);
    const auto first=tables::rf_map_events[0];bytes=Event(first.id,u16{3},8);facts.map={1,1,first.area};
    CHECK(Differential(0x31,bytes,&facts).reason==BS_CONTRACT_MAP_MODE_MISMATCH);
}
void Bullets() {
    
    
    using Address=std::uintptr_t;
    struct Table {
        std::vector<u8> holder=std::vector<u8>(128),file=std::vector<u8>(128),storage=std::vector<u8>(544);
        void Mount(std::vector<u8>& repo,unsigned kind,int key){
            Store(repo,0x68+kind*0x48,1u);
            Store(repo,0x70+kind*0x48,reinterpret_cast<Address>(holder.data()));
            Store(holder,0x68,reinterpret_cast<Address>(file.data()));
            Store(file,0x68,reinterpret_cast<Address>(storage.data()+16));
            Store(storage,0,512u);Store(storage,16+10,u16{1});
            Store(storage,16+0x2d,u8{4});Store(storage,16+0x2e,u8{2});
            Store(storage,16+0x48,Address{128});
            Store(storage,528,key);Store(storage,532,0);
        }
    };
    std::vector<u8> repo(1200);Table bullet,attack,magic;
    bullet.Mount(repo,11,11200000);attack.Mount(repo,8,77);magic.Mount(repo,14,1200000);
    Store(bullet.storage,144,77);Store(magic.storage,144+0x70,11200000);
    Address root=reinterpret_cast<Address>(repo.data());
    const auto inspect=[&](u32 message,int spell){
        auto bytes=Bullet(message,2,11200000);const u32 stride=message==0x3f?0xd0:0x100;
        Store(bytes,0xa1,1200000);Store(bytes,stride+0xa1,spell);
        auto peer=Peer();BsContractDecision result{};
        CHECK(rf::TryInspectMessageContract(&peer,message,bytes.data(),static_cast<u32>(bytes.size()),nullptr,result,reinterpret_cast<Address>(&root)));
        CHECK(peer.profile.flags==0);return result.reason;
    };
    CHECK(inspect(0x3f,1200000)==BS_CONTRACT_ALLOWED);
    CHECK(inspect(0x3f,-1)==BS_CONTRACT_RF_SPELL_BULLET);
    CHECK(inspect(0x40,-1)==BS_CONTRACT_ALLOWED);
    Store(magic.storage,144+0x70,-1);
    CHECK(inspect(0x3f,1200000)==BS_CONTRACT_RF_SPELL_BULLET);
    Store(magic.storage,144+0x64,11200000);
    CHECK(inspect(0x3f,1200000)==BS_CONTRACT_ALLOWED);
    Store(bullet.storage,144,78);
    CHECK(inspect(0x3f,1200000)==BS_CONTRACT_RF_SPELL_BULLET);
    Store(repo,0x68+8*0x48,0u);
    CHECK(inspect(0x3f,1200000)==BS_CONTRACT_ALLOWED);
    root=0;CHECK(inspect(0x3f,1200000)==BS_CONTRACT_ALLOWED);
    for(const u32 message:{u32{0x3f},u32{0x40}}) {
        for(u32 count=0;count<=129;++count) {
            auto bytes=Bullet(message,count);
            for(int peer=0;peer<3;++peer)Differential(message,bytes,nullptr,peer);
            bytes.push_back(0);Differential(message,bytes,nullptr);
            bytes.pop_back();if(!bytes.empty()){bytes.pop_back();Differential(message,bytes,nullptr);}
        }
        for(auto denied:tables::rf_denied_bullets)for(int peer=0;peer<3;++peer) {
            const auto result=Differential(message,Bullet(message,1,denied),nullptr,peer);
            CHECK(result.reason==BS_CONTRACT_DENIED_BULLET);
            CHECK(((result.flags&BS_CONTRACT_PEER_FLAG_CHANGED)!=0)==(peer==2));
            const auto marked=Differential(message,Bullet(message,1,denied),nullptr,peer,false,0xffffffff,0x100000);
            CHECK(!(marked.flags&BS_CONTRACT_PEER_FLAG_CHANGED));
        }
    }
}
void Npcs() {
    auto bytes=Npc(1);auto facts=Facts();
    const auto missing=Differential(0x46,bytes,nullptr);
    CHECK(missing.reason==BS_CONTRACT_MISSING_NPC_ROLE && missing.missing_facts==(BS_FACT_NPC|BS_FACT_NPC_HOST_ROLE) &&
        (missing.flags&BS_CONTRACT_REQUIRE_ANY));
    facts.available=BS_FACT_NPC_HOST_ROLE;facts.npc_is_host=1;
    const auto targets=Differential(0x46,bytes,&facts);
    CHECK(targets.reason==BS_CONTRACT_MISSING_NPC_TARGETS && targets.missing_facts==BS_FACT_NPC && !(targets.flags&BS_CONTRACT_REQUIRE_ANY));
    facts.npc_is_host=0;CHECK(Differential(0x46,bytes,&facts).reason==BS_CONTRACT_NON_HOST);
    facts=Facts();facts.available=BS_FACT_NPC;facts.target_count=1;facts.targets[0].sid=0x3040;
    for(u32 bits=0;bits<64;++bits) {
        auto& state=facts.targets[0].state;state.exists=(bits>>0)&1;state.is_player=(bits>>1)&1;
        state.is_protected=(bits>>2)&1;facts.npc_role_allowed=(bits>>3)&1;
        facts.npc_coop_exists=(bits>>4)&1;state.is_coop_npc=(bits>>5)&1;
        for(int peer=0;peer<3;++peer)Differential(0x46,bytes,&facts,peer);
    }
    auto maximum=Npc(64,16,32);facts=Facts();facts.available=BS_FACT_NPC;
    CHECK(Differential(0x46,maximum,&facts).decision==BS_ALLOW);
    auto row=Npc(1,16,32);
    for(std::size_t length=0;length<row.size();++length) {
        auto prefix=std::vector<u8>(row.begin(),row.begin()+length);
        CHECK(Differential(0x46,prefix,&facts).reason==BS_CONTRACT_NPC_STRUCTURE_INVALID);
        Differential(0x46,prefix,nullptr);
        facts.npc_is_host=0;Differential(0x46,prefix,&facts);facts.npc_is_host=1;
    }
    for(auto malformed:{Npc(65),Npc(1,17,0),Npc(1,0,33)})
        CHECK(Differential(0x46,malformed,&facts).reason==BS_CONTRACT_NPC_STRUCTURE_INVALID);
    bytes.push_back(0xA5);CHECK(Differential(0x46,bytes,&facts).flags&BS_CONTRACT_TRAILING_BYTES);
    std::vector<u8> trailing(BS_CONTRACT_MAX_PAYLOAD);CHECK(Differential(0x46,trailing,&facts).flags&BS_CONTRACT_TRAILING_BYTES);
    
    
    for(const u32 available:{u32{0},u32{BS_FACT_NPC},u32{BS_FACT_NPC_HOST_ROLE}})
        for(u32 host=0;host<=1;++host)for(std::size_t length=0;length<row.size();++length) {
            facts.available=available;facts.npc_is_host=host;
            const auto old=rf::npc::FrozenInspectNpcBatchValues(row.data(),length,&facts);
            const auto current=rf::npc::InspectNpcBatchValues(row.data(),length,&facts);
            BsContractDecision trace{};
            CHECK(old==current && old==rf::npc::InspectNpcBatchValuesDetailed(row.data(),length,&facts,&trace));
            CHECK(trace.decision==static_cast<u32>(old));
        }
}
void Randomized() {
    u32 seed=0x91a2b3c4;const auto next=[&]() {seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    auto facts=Facts();
    for(auto message:Pilot)for(u32 length=0;length<512;++length) {
        std::vector<u8> bytes(length);for(auto& byte:bytes)byte=static_cast<u8>(next());
        for(u32 mode=0;mode<4;++mode) {
            facts.available=mode==0?0u:mode==1?u32{BS_FACT_MAP}:mode==2?u32{BS_FACT_NPC}:u32{BS_FACT_NPC_HOST_ROLE};
            facts.npc_is_host=next()&1;facts.map.is_host=next()&1;facts.map.valid=next()&1;
            Differential(message,bytes,mode?&facts:nullptr,static_cast<int>(next()%3));
        }
    }
}
void GuardPages() {
    SYSTEM_INFO info{};GetSystemInfo(&info);const auto page=static_cast<std::size_t>(info.dwPageSize);
    auto* allocation=static_cast<u8*>(VirtualAlloc(nullptr,page*2,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));CHECK(allocation);
    DWORD old=0;CHECK(VirtualProtect(allocation+page,page,PAGE_NOACCESS,&old));
    auto facts=Facts();facts.available=BS_FACT_MAP|BS_FACT_NPC;
    for(auto message:Pilot)for(u32 length=0;length<320;++length) {
        auto* edge=allocation+page-length;std::memset(edge,0,length);
        auto frozen=Peer(),current=frozen;BsContractDecision trace{};
        const auto expected=rf::FrozenInspectDefensePayload(&frozen,message,edge,length,&facts);
        CHECK(rf::TryInspectMessageContract(&current,message,edge,length,&facts,trace));
        CHECK(trace.decision==static_cast<u32>(expected) && !std::memcmp(&frozen,&current,sizeof(frozen)));++guarded;
    }
    CHECK(VirtualFree(allocation,0,MEM_RELEASE));
}
}
int main() {
    Catalog();GlobalBoundaries();Events();Bullets();Npcs();Randomized();GuardPages();
    std::printf("message contracts: %llu checks, %llu frozen differential cases, %llu guard-page cases PASS (offline)\n",checks,cases,guarded);
    return 0;
}
