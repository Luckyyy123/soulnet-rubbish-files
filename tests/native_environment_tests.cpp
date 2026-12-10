#include "rf/core.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>



namespace {
unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL native_environment line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
constexpr u64 Base = 0x100000, WorldGlobal = Base + 0x100, CoopGlobal = Base + 0x108;
constexpr u64 GameGlobal = Base + 0x110, ParamGlobal = Base + 0x118, World = Base + 0x1000;
constexpr u64 Descriptor = Base + 0x2000, PlayerTable = Base + 0x2100, Catalog = Base + 0x2200;
constexpr u64 Entries = Base + 0x2300, Npc = Base + 0x3000, Player = Base + 0x4000;
constexpr u64 Modules = Base + 0x7000, Transform = Base + 0x7100, Game = Base + 0x7400;
constexpr u64 Data = Base + 0x7500, PlayerData = Base + 0x7800, Coop = Base + 0x8000;
constexpr u64 Manager = Base + 0xA000, Row = Base + 0xA100;
struct Memory {
    std::array<u8, 0x10000> bytes{};
    u64 fail = 0, change = 0, alternate = 0;
    unsigned change_reads = 0, reads = 0;
    template<class T> void Put(u64 address, const T& value) {
        CHECK(address >= Base && sizeof(T) <= bytes.size() && address - Base <= bytes.size() - sizeof(T));
        std::memcpy(bytes.data() + address - Base, &value, sizeof(T));
    }
    void ClearFaults() { fail = change = alternate = 0; change_reads = 0; }
    static int Read(void* opaque, u64 address, void* output, u32 size) {
        auto& m = *static_cast<Memory*>(opaque); ++m.reads;
        if (address == m.fail || address < Base || size > m.bytes.size() || address - Base > m.bytes.size() - size) return 0;
        if (address == m.change && ++m.change_reads > 1) {
            if (size > sizeof(m.alternate)) return 0;
            std::memcpy(output, &m.alternate, size); return 1;
        }
        std::memcpy(output, m.bytes.data() + address - Base, size); return 1;
    }
};
template<class T> void Put(void* memory, unsigned offset, const T& value) {
    std::memcpy(static_cast<u8*>(memory) + offset, &value, sizeof(T));
}
u64 now_ms = 123000;
unsigned clock_calls = 0, lookup_calls = 0, constructor_calls = 0, parser_calls = 0, free_calls = 0;
std::array<int, 6> lookup_ids{};
u64 Clock() { ++clock_calls; return now_ms; }
void Lookup(void* destination, int id) {
    CHECK(lookup_calls < lookup_ids.size()); lookup_ids[lookup_calls++] = id;
    CHECK(id >= 1000 && id < 1006);
    const std::array<u64, 6> result{0, Manager, 0, 0, Row + static_cast<u64>(id - 1000) * 0x100, 123};
    std::memcpy(destination, result.data(), sizeof(result));
}

std::array<float, 3> parsed_xyz{1, 2, 3};
bool long_position = false, position_failure = false, animation_failure = false;
u32 animation_id = 0x831;
std::array<u32, 2> animation_rows{};
u8 allocation_token = 0;
struct Owner { u64* vtable; } owner{};
void Free(void* actual_owner, void* allocation) {
    CHECK(actual_owner == &owner);
    CHECK(allocation == &allocation_token || allocation == animation_rows.data()); ++free_calls;
}
void PositionParse(void* object, NativeStream* stream) {
    ++parser_calls;
    auto* scratch = static_cast<u8*>(object) - 0x27E0;
    Put(scratch, 0x1C0, static_cast<u8>(long_position));
    const unsigned position = long_position ? 0xF8 : 0x60, states = long_position ? 0x128 : 0x88;
    std::memcpy(scratch + position, parsed_xyz.data(), sizeof(parsed_xyz));
    Put(scratch, states, static_cast<u16>(11)); Put(scratch, states + 2, static_cast<u16>(22));
    stream->remaining = 8;
    if (position_failure) {
        stream->error = 1;
        Put(scratch, 0x1D8, static_cast<void*>(&allocation_token));
        Put(scratch, 0x1F0, static_cast<void*>(&owner));
    }
}
void AnimationParse(void* object, NativeStream* stream) {
    ++parser_calls;
    auto* scratch = static_cast<u8*>(object) - 0x2608;
    animation_rows[0] = animation_id; animation_rows[1] = 0;
    Put(scratch, 0x10, animation_rows.data()); Put(scratch, 0x18, animation_rows.data() + 1);
    Put(scratch, 0x28, static_cast<void*>(&owner));
    stream->remaining = animation_failure ? 1 : 0;
}
std::array<u64, 3> position_vtable{0, 0, reinterpret_cast<u64>(&PositionParse)};
std::array<u64, 3> animation_vtable{0, 0, reinterpret_cast<u64>(&AnimationParse)};
std::array<u64, 14> owner_vtable{};
void PositionConstructor(void* scratch) { ++constructor_calls; Put(scratch, 0x27E0, position_vtable.data()); }
void AnimationConstructor(void* scratch) { ++constructor_calls; Put(scratch, 0x2608, animation_vtable.data()); }
unsigned batch_calls = 0;
void BatchParser(void*, NativeStream* stream) {
    ++batch_calls;
    CHECK(stream->remaining >= 4); stream->cursor += 4; stream->remaining -= 4;
}

struct Fixture {
    Memory memory;
    DispatchEnvironment env{};
    NativeDispatchContext context{};
    ConnectionState peer{};
    std::array<u8, 0x3000> scratch{};
    std::array<u8, 22> permissions{};
    std::array<u8, 14> invalid_roles{};
    std::array<u32, 1> protected_ids{2000};
    Fixture() {
        memory.Put(WorldGlobal, World); memory.Put(CoopGlobal, Coop); memory.Put(GameGlobal, Game);
        memory.Put(ParamGlobal, Manager); memory.Put(World + 8, Descriptor);
        memory.Put(Descriptor + 0x18, static_cast<u32>(26)); memory.Put(World + 0x40, PlayerTable);
        memory.Put(World + 0x80, Player); memory.Put(PlayerTable, Player);
        memory.Put(World + 0x518, Catalog); memory.Put(Catalog, static_cast<u32>(2));
        memory.Put(Catalog + 8, Entries); memory.Put(Entries + 0x38, Npc);
        memory.Put(Npc + 8, static_cast<u32>(2000));
        memory.Put(Player + 0x1FA0, PlayerData); memory.Put(PlayerData + 0x10, static_cast<u32>(7));
        memory.Put(Player + 0x78, static_cast<u16>(0xD007)); memory.Put(Player + 0x1FE0, 33u << 24);
        memory.Put(Player + 0x1F90, Modules); memory.Put(Modules + 0x68, Transform);
        const std::array<float, 3> xyz{1, 2, 3}; memory.Put(Transform + 0x80, xyz);
        memory.Put(Game + 0x10, Data); memory.Put(Data + 0x10, static_cast<u32>(7));
        memory.Put(Data + 0xFC, static_cast<u8>(12));
        for (u32 i = 0; i < 3; ++i) memory.Put(Coop + 0x1AFC + i * 0x98, i == 1 ? 2000u : 3000u);
        for (u32 i = 0; i < 6; ++i) memory.Put(Row + i * 0x100 + 0x57, static_cast<u8>(i));
        permissions[0] = 1;
        context.target.read = &Memory::Read; context.target.read_context = &memory;
        context.target.world_global = WorldGlobal; context.target.coop_global = CoopGlobal;
        context.target.protected_ids = protected_ids.data(); context.target.protected_count = 1;
        context.equipment = {&Memory::Read, &memory, &Lookup, ParamGlobal};
        context.game_data_global = GameGlobal; context.local_steam = context.host_steam = 111;
        context.clock = &Clock; context.role_permissions = permissions.data(); context.role_permission_count = 22;
        env.native_context = &context; env.position_constructor = &PositionConstructor;
        env.animation_constructor = &AnimationConstructor; env.npc_parser = &BatchParser;
        env.scratch = scratch.data(); env.equipment.detect_glitches = 1; env.invalid_roles = invalid_roles.data();
        peer.active = 1; peer.profile.steam_id = 222; peer.profile.online_id = 8;
        owner_vtable[13] = reinterpret_cast<u64>(&Free); owner.vtable = owner_vtable.data();
    }
    int Dispatch(u32 message, void* packet, u32 length) {
        return application_dispatch(&peer, message, static_cast<u8*>(packet), length, &env);
    }
};

void PositionAndLocal() {
    Fixture f;
    std::array<u8, 16> input{};
    parsed_xyz = {1, 2, 3}; long_position = false; position_failure = false;
    const auto constructors = constructor_calls, parsers = parser_calls;
    CHECK(f.Dispatch(1, input.data(), static_cast<u32>(input.size())) == 0);
    CHECK(constructor_calls == constructors + 1 && parser_calls == parsers + 1);
    CHECK(f.peer.position.xyz[0] == 1 && f.peer.position.xyz[2] == 3);
    CHECK(f.peer.position.state_a == 11 && f.peer.position.state_b == 22);
    long_position = true; parsed_xyz = {2, 2, 3};
    CHECK(f.Dispatch(1, input.data(), static_cast<u32>(input.size())) == 0);
    CHECK(f.peer.position.xyz[0] == 2);
    const auto saved = f.peer.position; const auto frees = free_calls;
    position_failure = true; parsed_xyz = {99, 99, 99};
    CHECK(f.Dispatch(1, input.data(), static_cast<u32>(input.size())) == 1);
    CHECK(free_calls == frees + 1 && std::memcmp(&saved, &f.peer.position, sizeof(saved)) == 0);
    position_failure = false;
    std::array<u8, 0x30> grab{};
    std::memcpy(grab.data(), f.peer.position.xyz, 12);
    const std::array<float, 3> local{1, 2, 3}; std::memcpy(grab.data() + 16, local.data(), 12);
    Put(grab.data(), 0x20, static_cast<u16>(0xD008)); Put(grab.data(), 0x22, static_cast<u16>(0xD007));
    CHECK(f.Dispatch(0x12, grab.data(), static_cast<u32>(grab.size())) == 0);
    CHECK(f.env.grab.valid == 1 && f.env.grab.peer_position[0] == 2 && f.env.grab.local_position[0] == 1);
    const std::array<float, 3> far{20, 2, 3}; f.memory.Put(Transform + 0x80, far);
    CHECK(f.Dispatch(0x12, grab.data(), static_cast<u32>(grab.size())) == 1);
    CHECK(f.env.grab.local_position[0] == 20);
    f.memory.fail = Transform + 0x80;
    CHECK(f.Dispatch(0x12, grab.data(), static_cast<u32>(grab.size())) == 3);
    CHECK(f.env.grab.valid == 0 && f.env.grab.local_position[0] == 0);
    CHECK(std::memcmp(&saved, &f.peer.position, sizeof(saved)) == 0);
    f.memory.ClearFaults(); f.memory.change = WorldGlobal; f.memory.alternate = World + 0x100;
    LocalSnapshot snapshot{};
    CHECK(native_local_snapshot(&Memory::Read, &f.memory, WorldGlobal, GameGlobal, &snapshot) == 10);
    CHECK(snapshot.local_sid == 0 && snapshot.position[0] == 0 && snapshot.online_id == 7 && snapshot.session_type == 12);
    f.memory.ClearFaults();
    std::array<u8, 12> kick{}; Put(kick.data(), 8, static_cast<u16>(8));
    CHECK(f.Dispatch(0x1F, kick.data(), static_cast<u32>(kick.size())) == 0);
    CHECK(f.env.local_online_valid == 1 && f.env.local_online_id == 7);
    f.memory.fail = Data + 0x10;
    CHECK(f.Dispatch(0x1F, kick.data(), static_cast<u32>(kick.size())) == 3);
    CHECK(f.env.local_online_valid == 0 && f.env.local_online_id == 0);
}

void TargetsAndRoles() {
    Fixture f;
    std::array<u8, 0xC0> damage{}; Put(damage.data(), 0, static_cast<u16>(1));
    CHECK(f.Dispatch(0x15, damage.data(), static_cast<u32>(damage.size())) == 0);
    CHECK(f.context.target.ready == 1 && f.context.target.failed == 0 && f.env.npc.coop_exists == 1);
    TargetState target{}; native_target_resolve(&f.context.target, 1, &target);
    CHECK(target.exists && !target.is_player && target.is_protected && target.is_coop_npc);
    native_target_resolve(&f.context.target, 0xD007, &target);
    CHECK(target.exists && target.is_player && !target.is_protected);
    f.memory.Put(Coop + 0x1B94, static_cast<u32>(3000));
    CHECK(f.Dispatch(0x15, damage.data(), static_cast<u32>(damage.size())) == 1);
    CHECK(f.context.target.failed == 0); 
    f.memory.fail = Npc + 8;
    CHECK(f.Dispatch(0x15, damage.data(), static_cast<u32>(damage.size())) == 3);
    CHECK(f.context.target.failed == 1);
    f.memory.ClearFaults(); f.memory.change = Npc + 8; f.memory.alternate = 3000;
    CHECK(f.Dispatch(0x15, damage.data(), static_cast<u32>(damage.size())) == 3);
    CHECK(f.context.target.failed == 1);
    f.memory.ClearFaults(); f.memory.change = CoopGlobal; f.memory.alternate = Coop + 0x100;
    CHECK(f.Dispatch(0x15, damage.data(), static_cast<u32>(damage.size())) == 3);
    CHECK(f.context.target.ready == 0 && f.env.npc.resolve == nullptr);
    f.memory.ClearFaults(); f.memory.Put(Coop + 0x1B94, static_cast<u32>(2000));
    f.peer.profile.role = 1;
    CHECK(f.Dispatch(0x15, damage.data(), static_cast<u32>(damage.size())) == 1);
    CHECK(f.env.npc.role_allowed == 0);
    f.peer.profile.role = 0;
    CHECK(f.Dispatch(0x15, damage.data(), static_cast<u32>(damage.size())) == 0);
    
    u32 type = 0; CHECK(f.Dispatch(0xB, &type, sizeof(type)) == 0);
    type = 8; CHECK(f.Dispatch(0xB, &type, sizeof(type)) == 0);
    CHECK(f.peer.character_type == 8 && f.peer.profile.role == 0);
    type = 2; CHECK(f.Dispatch(0xB, &type, sizeof(type)) == 1);
    CHECK(f.peer.character_type == 8 && (f.peer.profile.flags & 0x100000) != 0);
    f.context.host_steam = 0;
    CHECK(f.Dispatch(0x15, damage.data(), static_cast<u32>(damage.size())) == 3);
    CHECK(f.env.npc.resolve == nullptr && f.context.target.ready == 0);
}

void NpcBatch() {
    Fixture f;
    std::array<u32, 3> batch{1, 1, 0};
    const auto calls = batch_calls;
    CHECK(f.Dispatch(0x46, batch.data(), sizeof(batch)) == 0);
    CHECK(batch_calls == calls + 1 && f.context.target.failed == 0);
    f.memory.Put(Coop + 0x1B94, static_cast<u32>(3000));
    CHECK(f.Dispatch(0x46, batch.data(), sizeof(batch)) == 1);
    f.memory.fail = Coop + 0x1AFC;
    CHECK(f.Dispatch(0x46, batch.data(), sizeof(batch)) == 3);
    CHECK(f.context.target.failed == 1);
    f.memory.ClearFaults(); f.memory.Put(CoopGlobal, static_cast<u64>(0));
    std::array<u8, 0x1C> state{}; Put(state.data(), 0, static_cast<u16>(1));
    CHECK(f.Dispatch(4, state.data(), static_cast<u32>(state.size())) == 1);
    CHECK(f.env.npc.coop_exists == 0);
    f.context.host_steam = 333;
    CHECK(f.Dispatch(4, state.data(), static_cast<u32>(state.size())) == 0);
    CHECK(f.env.npc.is_host == 0);
}

void Equipment() {
    Fixture f;
    f.peer.profile.flags = 0x10; f.peer.profile.max_upgrade = 5;
    std::array<u8, 0x90> equipment{};
    Put(equipment.data(), 0, static_cast<u32>(8));
    for (u32 i = 0; i < 6; ++i) Put(equipment.data(), 12 + i * 4, 1000 + i);
    lookup_calls = clock_calls = 0;
    CHECK(f.Dispatch(0xC, equipment.data(), static_cast<u32>(equipment.size())) == 0);
    CHECK(lookup_calls == 6 && clock_calls == 1 && f.env.equipment.now_ms == now_ms);
    for (u32 i = 0; i < 6; ++i) {
        CHECK(lookup_ids[i] == static_cast<int>(1000 + i));
        CHECK(f.env.equipment.weapon_valid[i] == 1 && f.env.equipment.weapon_upgrade[i] == i);
        CHECK(f.peer.profile.weapons[i] == 1000 + i);
    }
    const auto profile = f.peer.profile;
    f.memory.fail = Row + 2 * 0x100 + 0x57; lookup_calls = 0;
    CHECK(f.Dispatch(0xC, equipment.data(), static_cast<u32>(equipment.size())) == 3);
    CHECK(lookup_calls == 3 && std::memcmp(&profile, &f.peer.profile, sizeof(profile)) == 0);
    for (u32 i = 0; i < 6; ++i) CHECK(f.env.equipment.weapon_valid[i] == 0 && f.env.equipment.weapon_upgrade[i] == 0);
    f.memory.ClearFaults(); f.memory.change = ParamGlobal; f.memory.alternate = Manager + 8; lookup_calls = 0;
    CHECK(f.Dispatch(0xC, equipment.data(), static_cast<u32>(equipment.size())) == 3);
    CHECK(lookup_calls == 6 && std::memcmp(&profile, &f.peer.profile, sizeof(profile)) == 0);
    for (u32 i = 0; i < 6; ++i) CHECK(f.env.equipment.weapon_valid[i] == 0);
    f.memory.ClearFaults(); f.memory.Put(Row + 5 * 0x100 + 0x57, static_cast<u8>(6)); lookup_calls = 0;
    CHECK(f.Dispatch(0xC, equipment.data(), static_cast<u32>(equipment.size())) == 0);
    CHECK((f.peer.profile.flags & 0x100000) != 0 && f.env.equipment.weapon_upgrade[5] == 6);
}

void Animation() {
    Fixture f; f.peer.profile.flags = 0x20;
    std::array<u8, 16> input{};
    animation_failure = false; animation_id = 0x831;
    const auto frees = free_calls;
    CHECK(f.Dispatch(0x18, input.data(), static_cast<u32>(input.size())) == 0);
    CHECK(f.Dispatch(0x18, input.data(), static_cast<u32>(input.size())) == 0);
    CHECK(f.peer.animation.count == 2 && f.peer.animation.rows[1][0] == 0x831);
    animation_id = 0x787;
    CHECK(f.Dispatch(0x18, input.data(), static_cast<u32>(input.size())) == 0);
    CHECK(f.peer.animation.count == 3 && f.peer.animation.rows[2][0] == 0x787);
    CHECK((f.peer.profile.flags & 0x80000) != 0 && f.peer.profile.glitch_time_seconds == now_ms / 1000);
    CHECK(free_calls == frees + 3);
    const auto history = f.peer.animation;
    const auto profile = f.peer.profile;
    animation_failure = true;
    CHECK(f.Dispatch(0x18, input.data(), static_cast<u32>(input.size())) == 1);
    CHECK(free_calls == frees + 4);
    CHECK(std::memcmp(&history, &f.peer.animation, sizeof(history)) == 0 &&
        std::memcmp(&profile, &f.peer.profile, sizeof(profile)) == 0);
    f.context.clock = nullptr;
    const auto calls = constructor_calls;
    CHECK(f.Dispatch(0x18, input.data(), static_cast<u32>(input.size())) == 3);
    CHECK(constructor_calls == calls);
}
}

int main() {
    PositionAndLocal(); TargetsAndRoles(); NpcBatch(); Equipment(); Animation();
    std::printf("{\"suite\":\"native_environment\",\"result\":\"PASS\",\"checks\":%u,"
        "\"nonempty_world_and_target\":true,\"real_c_adapter_and_dispatch_executed\":true,"
        "\"read_failure_and_transition_checked\":true,\"equipment_atomic_preparation_checked\":true,"
        "\"position_to_grab_connected\":true,\"animation_history_and_cleanup_checked\":true,"
        "\"constructors_parsers_lookup_clock\":\"compiled_cpp_stubs\","
        "\"game_functions_executed\":false,\"game_accessed\":false,\"network_used\":false,"
        "\"lifetime_or_concurrency_proven\":false,\"live_validated\":false}\n", checks);
    return 0;
}
