




#include "rf/core.h"
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <array>
#include <cstring>
#include <iostream>
#include <mutex>
#include <stdexcept>

namespace {
unsigned checks = 0;
void Check(bool ok, const char* what) {
    ++checks;
    if (!ok) throw std::runtime_error(what);
}
template<class T> u64 Address(T* p) { return reinterpret_cast<u64>(p); }
void Put(void* p, u64 value, u32 bytes = 8) { std::memcpy(p, &value, bytes); }
template<size_t N> void Q(std::array<u8, N>& object, size_t offset, u64 value) {
    Put(object.data() + offset, value);
}
struct Identity {
    std::array<u8, 8> wrapper{};
    std::array<u8, 0x20> backing{};
    std::array<u8, 0x50> leaf{};
    explicit Identity(u64 sid) {
        Q(wrapper, 0, Address(backing.data()));
        Q(backing, 0x18, Address(leaf.data()));
        Q(leaf, 0x48, sid);
    }
};
struct Fixture;
Fixture* current = nullptr;
int Read(void*, u64, void*, u32);
void Enter(void*);
void Leave(void*);
u32 Original(void*, void*, u32, u8*, u32);
void OriginalLife(void*, void*);
void OriginalClear(void*);

struct Fixture {
    static constexpr u64 base = 0x100000000ULL;
    
    
    static constexpr u64 sender_id = 303, owner_id = 101, local_id = owner_id;
    FixedExperimental runtime{};
    Identity sender{sender_id}, owner{owner_id}, local{local_id}, alternate{sender_id};
    std::array<u8, 0x20> sprj{}, other_sprj{}, singleton{};
    std::array<u8, 0x400> session{}, other_session{};
    std::array<u8, 0xd0> member{}, second_member{}, replacement_member{};
    std::array<u64, 17> members{};
    std::array<u8, 0xb0> packet{};
    void* expected_life_argument=nullptr;
    struct Region { u64 address; u32 size; } regions[24]{};
    u32 region_count = 0, original_calls = 0, life_calls = 0, enters = 0, leaves = 0;
    u32 original_size = 0xb0, depth = 0, reads = 0;
    u64 sprj_pointer = 0, singleton_pointer = 0;
    u64 watch = 0, change = 0;
    void* change_target = nullptr;
    u32 watch_nth = 0, watch_hits = 0, change_bytes = 8;
    bool original_changes_revision = false;

    template<size_t N> void Add(std::array<u8, N>& object) {
        regions[region_count++] = {Address(object.data()), static_cast<u32>(N)};
    }
    void AddIdentity(Identity& id) { Add(id.wrapper); Add(id.backing); Add(id.leaf); }
    Fixture() {
        current = this;
        AddIdentity(sender); AddIdentity(owner); AddIdentity(local); AddIdentity(alternate);
        Add(sprj); Add(other_sprj); Add(singleton); Add(session); Add(other_session);
        Add(member); Add(second_member); Add(replacement_member); Add(packet);
        regions[region_count++] = {Address(members.data()), static_cast<u32>(sizeof(members))};
        sprj_pointer = Address(sprj.data()); singleton_pointer = Address(singleton.data());
        Q(sprj, 0x18, Address(session.data()));
        Q(other_sprj, 0x18, Address(session.data()));
        Q(singleton, 0x18, Address(local.backing.data()));
        Q(session, 0x3f8, 77); Q(session, 0x68, Address(members.data()));
        Q(session, 0x70, Address(members.data()) + 16);
        other_session = session;
        members[0] = Address(member.data()); members[1] = Address(second_member.data());
        member[0xad] = 1;
        Q(member, 0x68, Address(owner.backing.data())); Q(member, 0xc8, owner_id);
        Q(second_member, 0x68, Address(sender.backing.data())); Q(second_member, 0xc8, sender_id);
        runtime.read = Read; runtime.enter = Enter; runtime.leave = Leave;
        runtime.base = base; runtime.revision = 1;
        runtime.basic.original = Original; runtime.basic.enabled = 1;
        
        
    }
    ~Fixture() { current = nullptr; }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    void Mutate(u64 address, u32 nth, void* target, u64 value, u32 bytes = 8) {
        watch = address; watch_nth = nth; watch_hits = 0;
        change_target = target; change = value; change_bytes = bytes;
    }
    u32 Consume(u32 message = 0x14, void* identity = nullptr) {
        NativeConsumeCleanup cleanup{};
        const u32 result = fixed_experimental_consume(nullptr,
            identity ? identity : sender.wrapper.data(), message, packet.data(),
            static_cast<u32>(packet.size()), &runtime, &cleanup);
        Check(depth == 0 && enters == leaves, "balanced owned serialization stubs");
        Check(!cleanup.end && !cleanup.context && !cleanup.adapter, "fresh completed cleanup");
        Check(!runtime.env.native_context && !runtime.env.position_constructor &&
            !runtime.env.animation_constructor && !runtime.env.npc_parser,
            "no native helper wiring");
        return result;
    }
    ConnectionState* Peer() {
        for (auto& peer : runtime.table.peers) if (peer.active) return &peer;
        return nullptr;
    }
    void Life(u32 kind, void* identity = nullptr) {
        FixedExperimentalLifecycle binding{};
        binding.runtime = &runtime; binding.kind = kind;
        binding.original = kind == 3 ? reinterpret_cast<void*>(OriginalClear) :
            reinterpret_cast<void*>(OriginalLife);
        void* argument=identity ? identity : sender.wrapper.data();
        expected_life_argument=argument;
        fixed_experimental_lifecycle(nullptr, argument,0, nullptr, 0, &binding, nullptr);
        Check(depth == 0 && enters == leaves, "lifecycle leaves serialization stub");
    }
};
int Read(void*, u64 address, void* out, u32 size) {
    auto& f = *current; ++f.reads;
    const void* source = nullptr;
    if (address == Fixture::base + 0x4796260 && size == 8) source = &f.sprj_pointer;
    else if (address == Fixture::base + 0x4930d70 && size == 8) source = &f.singleton_pointer;
    else for (u32 i = 0; i < f.region_count; ++i) {
        const auto& r = f.regions[i];
        if (address >= r.address && address - r.address <= r.size &&
            size <= r.size - (address - r.address)) {
            source = reinterpret_cast<const void*>(address); break;
        }
    }
    if (!source) return 0;
    std::memcpy(out, source, size);
    
    
    if (address == f.watch && ++f.watch_hits == f.watch_nth)
        Put(f.change_target, f.change, f.change_bytes);
    return 1;
}
void Enter(void*) { ++current->enters; ++current->depth; }
void Leave(void*) { ++current->leaves; --current->depth; }
u32 Original(void*, void*, u32, u8*, u32) {
    ++current->original_calls;
    if (current->original_changes_revision) ++current->runtime.revision;
    return current->original_size;
}
void OriginalLife(void*, void* argument) {
    Check(argument==current->expected_life_argument,"original receives unchanged event/wrapper argument");
    ++current->life_calls;
}
void OriginalClear(void*) { ++current->life_calls; }

void ValidAndInvalid() {
    {
        Fixture f;
        Check(fixed_experimental_size() == sizeof(FixedExperimental), "real core ABI size");
        Check(f.Consume() == 0xb0, "valid nonnull identity and session");
        auto* peer = f.Peer();
        Check(peer && peer->profile.steam_id == Fixture::sender_id, "sender ID from terminal leaf");
        Check(peer->transport == Fixture::sender_id && peer->generation == 1, "current SID transport model");
        Check(f.runtime.table.lobby == 77 && f.runtime.table.host == Fixture::owner_id,
            "owner flag and matching member ID select host");
        Check(f.runtime.native.local_steam == Fixture::local_id && f.runtime.unavailable == 0,
            "local singleton identity read");
        Check(f.Consume() == 0xb0 && peer->generation == 1 && f.runtime.generation == 1,
            "same SID reuses generation");
        Check(f.original_calls == 2 && f.runtime.seen == 2, "one original call per consume");
    }
    for (unsigned mode = 0; mode < 21; ++mode) {
        Fixture f;
        switch (mode) {
        case 0: Q(f.sender.wrapper, 0, 0); break;
        case 1: Q(f.sender.wrapper, 0, 0x777); break;
        case 2: Q(f.sender.backing, 0x18, 0); break;
        case 3: Q(f.sender.backing, 0x18, 0x777); break;
        case 4: Q(f.sender.leaf, 0x48, 0); break;
        case 5: f.sprj_pointer = 0; break;
        case 6: Q(f.sprj, 0x18, 0); break;
        case 7: Q(f.session, 0x3f8, 0); break;
        case 8: Q(f.session, 0x70, Address(f.members.data()) - 8); break;
        case 9: Q(f.session, 0x70, Address(f.members.data()) + 9); break;
        case 10: Q(f.session, 0x70, Address(f.members.data()) + 17 * 8); break;
        case 11: f.singleton_pointer = 0; break;
        case 12: Q(f.singleton, 0x18, 0); break;
        case 13: Q(f.local.leaf, 0x48, 0); break;
        case 14: f.members[0] = 0; break;
        case 15: f.members[0] = 0x777; break;
        case 16: f.member[0xad] = 0; break;
        case 17: f.second_member[0xad] = 1; break;
        case 18: Q(f.member, 0xc8, 999); break;
        case 19: Q(f.member, 0x68, 0); break;
        case 20: Q(f.session, 0x70, Address(f.members.data())); break;
        }
        Check(f.Consume() == 0xb0, "unavailable uses context-free fixed-length allow");
        Check(f.runtime.unavailable == 1 && f.runtime.seen == 1 && !f.Peer(),
            "malformed prerequisite does not create peer");
        Check(f.original_calls == 1 && f.runtime.dropped == 0, "single original and unavailable counters");
        Check(f.Consume(0x27) == 0 && f.runtime.dropped == 1 && f.runtime.unavailable == 2,
            "unavailable still enforces context-free reject");
    }
    {
        Fixture f;
        f.member[0xad] = 2;
        Check(f.Consume() == 0xb0 && f.runtime.table.host == Fixture::owner_id,
            "current implementation accepts any nonzero owner flag");
    }
}

void ReadConsistency() {
    for (unsigned mode = 0; mode < 5; ++mode) {
        Fixture f;
        if (mode == 0) f.Mutate(Address(f.sender.wrapper.data()), 1,
            f.sender.wrapper.data(), Address(f.alternate.backing.data()));
        if (mode == 1) f.Mutate(Address(f.sender.backing.data()) + 0x18, 1,
            f.sender.backing.data() + 0x18, Address(f.alternate.leaf.data()));
        if (mode == 2) f.Mutate(Address(f.session.data()) + 0x3f8, 1,
            f.session.data() + 0x3f8, 78);
        if (mode == 3) f.Mutate(Address(f.session.data()) + 0x70, 1,
            f.session.data() + 0x70, Address(f.members.data()) + 8);
        if (mode == 4) f.Mutate(Address(f.sprj.data()) + 0x18, 1,
            f.sprj.data() + 0x18, Address(f.other_session.data()));
        Check(f.Consume() == 0xb0 && f.runtime.unavailable == 1 && !f.Peer(),
            "initial re-read mismatch falls back before peer creation");
    }
    {
        Fixture f;
        f.Mutate(Address(f.sender.leaf.data()) + 0x48, 1, f.sender.leaf.data() + 0x48, 999);
        Check(f.Consume() == 0xb0 && f.runtime.unavailable == 0, "terminal sender SID is not reread");
        Check(f.Peer() && f.Peer()->profile.steam_id == Fixture::sender_id && f.watch_hits == 1,
            "characterize accepted earlier terminal SID sample");
    }
    {
        Fixture f;
        f.Mutate(Address(f.session.data()) + 0x3f8, 2, f.session.data() + 0x3f8, 78);
        Check(f.Consume() == 0 && f.runtime.dropped == 1 && f.runtime.unavailable == 0,
            "second session snapshot detects lobby change");
        Check(f.Peer() && f.runtime.table.lobby == 77, "post-check does not roll back peer creation");
    }
    {
        Fixture f;
        f.Mutate(Address(f.local.leaf.data()) + 0x48, 1, f.local.leaf.data() + 0x48, 999);
        Check(f.Consume() == 0 && f.runtime.dropped == 1, "second session snapshot checks local SID");
    }
    {
        Fixture f;
        f.Mutate(Fixture::base + 0x4796260, 1, &f.sprj_pointer, Address(f.other_sprj.data()));
        Check(f.Consume() == 0xb0 && f.runtime.unavailable == 0 && f.watch_hits == 2,
            "changed manager with equal session tuple is accepted across snapshots");
    }
    {
        Fixture f;
        
        
        f.Mutate(Address(f.members.data()) + 8, 1, &f.members[1], Address(f.replacement_member.data()));
        Q(f.second_member, 0xc8, 999);
        Q(f.second_member, 0x68, 0);
        Check(f.Consume() == 0xb0 && f.runtime.unavailable == 0,
            "non-owner identity and member ID are not validated");
        Check(f.members[1] == Address(f.replacement_member.data()) && f.watch_hits == 2,
            "changed vector element with stable endpoints and same tuple is accepted");
    }
    {
        Fixture f;
        Q(f.sender.leaf, 0x48, 999);
        Check(f.Consume() == 0xb0 && f.Peer()->profile.steam_id == 999,
            "sender need not be a member of sampled session vector");
    }
    {
        Fixture f;
        f.original_changes_revision = true;
        Check(f.Consume() == 0 && f.runtime.dropped == 1 && f.runtime.unavailable == 0 && f.reads == 0,
            "revision change during original is rejected before identity reads");
    }
    {
        Fixture f;
        f.original_size = 12;
        Put(f.packet.data(), 0xd000, 2); Put(f.packet.data() + 4, 123, 4); Put(f.packet.data() + 8, 456, 4);
        f.Mutate(Address(f.session.data()) + 0x3f8, 2, f.session.data() + 0x3f8, 78);
        Check(f.Consume(0x13) == 0 && f.runtime.dropped == 1, "post-dispatch session mismatch drops");
        Check(f.Peer() && f.Peer()->position_flags[0] == 123 && f.Peer()->position_flags[1] == 456,
            "characterize stateful policy mutation retained after post-check drop");
    }
}

void SessionAndGeneration() {
    for (unsigned mode = 0; mode < 3; ++mode) {
        Fixture f;
        Check(f.Consume() == 0xb0, "initial peer before session transition");
        const u64 epoch = f.runtime.table.epoch;
        f.Peer()->position_flags[0] = 55;
        if (mode == 0) Q(f.session, 0x3f8, 78);
        if (mode == 1) Q(f.sprj, 0x18, Address(f.other_session.data()));
        if (mode == 2) { Q(f.owner.leaf, 0x48, 404); Q(f.member, 0xc8, 404); }
        Check(f.Consume() == 0xb0, "new session tuple accepted");
        Check(f.runtime.table.epoch > epoch && f.Peer()->generation == 2 &&
            f.Peer()->position_flags[0] == 0, "session pointer/lobby/host transition clears history");
    }
    {
        Fixture f;
        Check(f.Consume() == 0xb0, "initial peer before local transition");
        const u64 epoch = f.runtime.table.epoch;
        f.Peer()->position_flags[0] = 55;
        Q(f.local.leaf, 0x48, 404);
        Check(f.Consume() == 0xb0 && f.runtime.native.local_steam == 404, "local identity transition updates environment");
        Check(f.runtime.table.epoch == epoch && f.Peer()->generation == 1 && f.Peer()->position_flags[0] == 55,
            "characterize local-only transition preserves peer history");
    }
    {
        Fixture f;
        Check(f.Consume() == 0xb0, "initial peer before same-SID backing replacement");
        f.Peer()->position_flags[0] = 55;
        Q(f.sender.wrapper, 0, Address(f.alternate.backing.data()));
        Check(f.Consume() == 0xb0 && f.Peer()->generation == 1 && f.Peer()->position_flags[0] == 55,
            "same SID with a new backing reuses history without lifecycle removal");
        const u64 revision = f.runtime.revision;
        f.Life(1);
        Check(f.runtime.revision == revision + 1 && f.Peer(), "create lifecycle bumps revision without generation");
        f.Life(2);
        Check(!f.Peer() && f.life_calls == 2, "remove lifecycle clears matching SID");
        Check(f.Consume() == 0xb0 && f.Peer()->generation == 2 && !f.Peer()->position_flags[0],
            "new consume after observed removal creates fresh generation");
        f.Life(2, reinterpret_cast<void*>(0x777));
        Check(!f.Peer() && f.runtime.session == 0 && f.runtime.table.lobby == 0,
            "unreadable remove identity invalidates entire tracked session");
        Check(f.Consume() == 0xb0, "session can be resampled after invalidation");
        f.Life(3);
        Check(!f.Peer() && !f.runtime.session && !f.runtime.table.lobby && f.life_calls == 4,
            "clear lifecycle invalidates session and calls owned original once");
    }
}
}
void RemoveWrapperContract() {
    Fixture f;
    Check(f.Consume()==0xb0,"peer before wrapper removal");
    f.runtime.table.peers[1]=f.runtime.table.peers[0];
    f.runtime.table.peers[1].profile.steam_id=999;
    f.Life(2);
    Check(!f.runtime.table.peers[0].active && f.runtime.table.peers[1].active,
        "actual 0x78B2E0 wrapper argument removes matching SID only");
    Check(f.runtime.session!=0,"valid wrapper removal does not invalidate entire session");
    f.Life(2,reinterpret_cast<void*>(~u64{0}-15));
    Check(f.runtime.session==0,"unreadable wrapper invalidates bookkeeping safely");
}
namespace lease_fixture {
struct Identity { void** vtable; u64 value=909; };
unsigned mode=0,refs=1,releases=0;
Identity* object=nullptr;
void* Acquire(void*,void** output) {
    if(mode==2)RaiseException(0xE0425301,0,0,nullptr);
    if(mode==3){*output=nullptr;return output;}
    ++refs;*output=object;
    if(mode==1)RaiseException(0xE0425301,0,0,nullptr);
    return output;
}
void Release(void** reference) {Check(*reference==object,"release exact retained identity");--refs;++releases;*reference=nullptr;}
unsigned char Serialize(void*,u64* value,u64* size) {
    if(mode==0)RaiseException(0xE0425301,0,0,nullptr);
    *value=mode==7?0:object->value;*size=mode==4?7:8;return 1;
}
u32 Invoke(Identity* identity,void* vtable,NativeIdentityLease* lease,int* result) {
    __try {*result=native_identity_lease_acquire(identity,Acquire,Release,vtable,lease);return 0;}
    __except(GetExceptionCode()==0xE0425301?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH){return GetExceptionCode();}
}
void Cases() {
    std::array<void*,3> vtable{nullptr,nullptr,reinterpret_cast<void*>(&Serialize)};
    Identity identity{vtable.data()};object=&identity;
    for(const unsigned which : std::array<unsigned,8>{0,1,2,3,4,6,7,8}){
        mode=which;identity.vtable=mode==6?nullptr:vtable.data();
        vtable[2]=mode==8?nullptr:reinterpret_cast<void*>(&Serialize);
        refs=1;releases=0;NativeIdentityLease lease{};bool threw=false;int result=-1;
        const u32 error=Invoke(&identity,vtable.data(),&lease,&result);
        Check(error==0 || error==0xE0425301,"only owned identity SEH captured");threw=error!=0;
        if(mode<=1){
            Check(threw && lease.reference==&identity && lease.release==Release,
                "retained identity published for cleanup before fallible work");
        }else if(mode==2){Check(threw && !lease.reference,"pre-publication failure has no identity");}
        else {Check(!threw && result!=0 && !lease.reference && !lease.release,
            "empty or invalid serialization cleans normal failure");}
        Check(native_identity_lease_release(&lease)==1,"caller can clean every failure phase");
        Check(!lease.reference && !lease.release && !lease.steam_id,"released lease is empty");
        Check(refs==1 && releases==(mode==2||mode==3?0u:1u),"identity reference balance");
        Check(native_identity_lease_release(&lease)==1,"cleanup is idempotent");
    }
    mode=5;identity.vtable=vtable.data();vtable[2]=reinterpret_cast<void*>(&Serialize);
    refs=1;releases=0;NativeIdentityLease lease{};
    Check(native_identity_lease_acquire(&identity,Acquire,Release,vtable.data(),&lease)==0 && lease.steam_id==909,
        "valid typed identity retained");
    Check(native_identity_lease_acquire(&identity,Acquire,Release,vtable.data(),&lease)!=0 && refs==2,
        "active lease cannot be overwritten");
    Check(native_identity_lease_release(&lease)==1 && refs==1 && releases==1,"valid identity released once");
    object=nullptr;
}
}
namespace replacement_fixture {
struct Identity { void** vtable; u64 value; unsigned refs=1; };
struct Backing { std::mutex mutex; Identity* identity=nullptr; };
Backing* backing=nullptr;
Identity* next=nullptr;
bool replace_during_serialize=false;
void Replace(Identity* identity) {
    std::lock_guard<std::mutex> lock(backing->mutex);
    if(identity)++identity->refs;
    if(backing->identity) {
        Check(backing->identity->refs>0,"backing owns a live reference");
        --backing->identity->refs;
    }
    backing->identity=identity;
}
void* Acquire(void* opaque,void** output) {
    auto& source=*static_cast<Backing*>(opaque);
    std::lock_guard<std::mutex> lock(source.mutex);
    if(source.identity)++source.identity->refs;
    *output=source.identity;return output;
}
void Release(void** reference) {
    auto* identity=static_cast<Identity*>(*reference);
    Check(identity && identity->refs>0,"release retained replacement identity");
    --identity->refs;*reference=nullptr;
}
unsigned char Serialize(void* opaque,u64* value,u64* size) {
    auto* identity=static_cast<Identity*>(opaque);
    if(replace_during_serialize){replace_during_serialize=false;Replace(next);}
    Check(identity->refs>0,"selected identity survives backing replacement");
    *value=identity->value;*size=8;return 1;
}
void Cases() {
    
    
    for(const u64 replacement_id:{909ULL,808ULL}) {
        std::array<void*,3> vtable{nullptr,nullptr,reinterpret_cast<void*>(&Serialize)};
        Identity old{vtable.data(),909},replacement{vtable.data(),replacement_id};
        Backing source;source.identity=&old;backing=&source;next=&replacement;
        replace_during_serialize=true;NativeIdentityLease lease{};
        Check(native_identity_lease_acquire(&source,Acquire,Release,vtable.data(),&lease)==0,
            "lease survives identity slot replacement during serialization");
        Check(lease.reference==&old && lease.steam_id==909 && old.refs==1,
            "lease keeps selected object and value after old backing reference drops");
        Check(source.identity==&replacement && replacement.refs==2,
            "backing now owns replacement independently of selected lease");
        Check(native_identity_lease_release(&lease)==1 && old.refs==0,
            "old identity reaches zero only after selected lease cleanup");
        Check(native_identity_lease_acquire(&source,Acquire,Release,vtable.data(),&lease)==0 &&
            lease.reference==&replacement && lease.steam_id==replacement_id,
            "next acquisition observes replacement even when identity values match");
        Check(native_identity_lease_release(&lease)==1 && replacement.refs==2,
            "replacement lease releases its own reference");
        Replace(nullptr);
        Check(replacement.refs==1,"backing cleanup preserves caller replacement reference");
        backing=nullptr;next=nullptr;
    }
}
}
int main() {
    try {
        ValidAndInvalid(); ReadConsistency(); SessionAndGeneration(); RemoveWrapperContract(); lease_fixture::Cases(); replacement_fixture::Cases();
        std::cout << "{\"suite\":\"native_identity_session_contracts\",\"result\":\"PASS\",\"checks\":"
            << checks << ",\"real_preserved_core\":true,\"objects\":\"test_owned\","
            "\"guarded_read\":\"whitelist_stub\",\"native_environment_wired\":false,"
            "\"game_accessed\":false,\"native_helpers_executed\":false,"
            "\"original_dll_executed\":false,\"live_identity_lifetime_verified\":false}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "{\"result\":\"FAIL\",\"checks\":" << checks << ",\"error\":\"" << error.what() << "\"}\n";
        return 1;
    }
}
