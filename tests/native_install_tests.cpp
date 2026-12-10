#define BS_BUILD_DLL
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game.h"
#include "rf/local_patch.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

#ifndef BS_GAME_TESTING
#error This isolated executable requires BS_GAME_TESTING for its own synthetic image.
#endif
#ifdef BS_GAME_CONTROL_TESTING
#error This test must exercise actual preparation and patch transactions, not the control seam.
#endif
#ifdef BS_LOCAL_PATCH_TESTING
#error This test must exercise the unfaulted production patch transaction.
#endif

namespace fixture {


#include "../src/game_tables.inc"
#include "../src/ct_gateway_templates.inc"
#include "../src/native_decrypt_gateway.inc"
}
namespace {
constexpr u32 ImageSize = 0x56F4000, Timestamp = 0x639C4DDD, RawRva = 0x19954F5;
constexpr std::size_t ArenaSize = 0x10000;
constexpr u8 RawOriginal[]{0x48, 0x8B, 0xC8, 0x41, 0xFF, 0x52, 0x10};
unsigned checks = 0;
u8* image = nullptr; 

[[noreturn]] void Fail(const char* expression) {
    
    
    constexpr char prefix[] = "FAIL native_install: ";
    DWORD written = 0;
    HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
    WriteFile(output, prefix, static_cast<DWORD>(sizeof(prefix) - 1), &written, nullptr);
    WriteFile(output, expression, static_cast<DWORD>(std::strlen(expression)), &written, nullptr);
    WriteFile(output, "\r\n", 2, &written, nullptr);
    TerminateProcess(GetCurrentProcess(), 1);
    for (;;) {}
}
#define CHECK(expression) do { ++checks; if (!(expression)) Fail(#expression); } while (0)

void CreateImage() {
    image = static_cast<u8*>(VirtualAlloc(nullptr, ImageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(image != nullptr);
    IMAGE_DOS_HEADER dos{};
    dos.e_magic = IMAGE_DOS_SIGNATURE;
    dos.e_lfanew = 0x100;
    std::memcpy(image, &dos, sizeof(dos));
    IMAGE_NT_HEADERS64 nt{};
    nt.Signature = IMAGE_NT_SIGNATURE;
    nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    nt.FileHeader.TimeDateStamp = Timestamp;
    nt.FileHeader.SizeOfOptionalHeader = sizeof(nt.OptionalHeader);
    nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    nt.OptionalHeader.SizeOfImage = ImageSize;
    std::memcpy(image + dos.e_lfanew, &nt, sizeof(nt));
    for (const auto& probe : fixture::game_probes) {
        CHECK(probe.rva <= ImageSize && probe.size <= ImageSize - probe.rva);
        std::memcpy(image + probe.rva, probe.bytes, probe.size);
    }
    std::memcpy(image + RawRva, RawOriginal, sizeof(RawOriginal));
    DWORD previous = 0;
    CHECK(VirtualProtect(image, ImageSize, PAGE_EXECUTE_READ, &previous));
    CHECK(previous == PAGE_READWRITE);
    CHECK(FlushInstructionCache(GetCurrentProcess(), image, ImageSize));
    
    
    CHECK(BsGameTestUseImage(image) == 1);
}

MEMORY_BASIC_INFORMATION Region(const void* pointer) {
    MEMORY_BASIC_INFORMATION region{};
    CHECK(VirtualQuery(pointer, &region, sizeof(region)) == sizeof(region));
    return region;
}
void CheckImageProtection() {
    const auto first = Region(image);
    CHECK(first.AllocationBase == image && first.Protect == PAGE_EXECUTE_READ && first.State == MEM_COMMIT);
    for (const auto& probe : fixture::game_probes) CHECK(Region(image + probe.rva).Protect == PAGE_EXECUTE_READ);
    CHECK(Region(image + RawRva).Protect == PAGE_EXECUTE_READ);
}
void CheckOriginalSignatures() {
    unsigned count = 0;
    for (const auto& probe : fixture::game_probes) {
        CHECK(std::memcmp(image + probe.rva, probe.bytes, probe.size) == 0);
        ++count;
    }
    CHECK(std::memcmp(image + RawRva, RawOriginal, sizeof(RawOriginal)) == 0);
    CHECK(count + 1 == 54);
}
std::uint64_t Fingerprint() {
    std::uint64_t value = 14695981039346656037ull;
    for (u32 i = 0; i < ImageSize; ++i) { value ^= image[i]; value *= 1099511628211ull; }
    return value;
}
BsGameReport Probe(u32 state, u32 enabled, u32 hook_count) {
    BsGameReport report;
    std::memset(&report, 0xA5, sizeof(report));
    report.size = sizeof(report);
    CHECK(BsGameProbe(&report) == 1);
    CHECK(report.size == sizeof(report) && report.version == 1);
    CHECK(report.state == state && report.enabled == enabled && report.hook_count == hook_count);
    CHECK(report.live_validated == 0 && report.failed_rva == 0 && report.system_error == 0);
    CHECK(report.game_base == reinterpret_cast<u64>(image));
    CHECK(report.seen == 0 && report.dropped == 0 && report.modified == 0 && report.unavailable == 0 &&
          report.ingress_seen == 0 && report.ingress_dropped == 0);
    return report;
}
using PatchBytes = std::array<std::array<u8, 64>, 10>;
PatchBytes CapturePatches() {
    PatchBytes bytes{};
    for (std::size_t i = 0; i < 5; ++i)
        std::memcpy(bytes[i].data(), image + fixture::game_hooks[i].rva, fixture::game_hooks[i].size);
    std::memcpy(bytes[5].data(), image + RawRva, sizeof(RawOriginal));
    unsigned at=6;
    for(const auto& probe:fixture::game_probes)if(std::strncmp(probe.name,"ct_",3)==0)
        std::memcpy(bytes[at++].data(),image+probe.rva,probe.size);
    std::memcpy(bytes[9].data(),image+fixture::NativeDecryptRva,sizeof(fixture::native_decrypt_site));
    CHECK(at==9);
    return bytes;
}
void CheckInstalledSpans() {
    for (const auto& hook : fixture::game_hooks) {
        const auto* site = image + hook.rva;
        CHECK(std::memcmp(site, hook.original, hook.size) != 0);
        CHECK(site[0] == 0xFF && site[1] == 0x25);
        CHECK(site[2] == 0 && site[3] == 0 && site[4] == 0 && site[5] == 0);
        u64 destination = 0;
        std::memcpy(&destination, site + 6, sizeof(destination));
        const auto worker = Region(reinterpret_cast<const void*>(destination));
        CHECK(destination != 0 && worker.AllocationBase == GetModuleHandleW(nullptr) && worker.Type == MEM_IMAGE);
        for (u32 i = 14; i < hook.size; ++i) CHECK(site[i] == 0x90);
    }
    CHECK(std::memcmp(image + RawRva, RawOriginal, sizeof(RawOriginal)) != 0);
    CHECK(image[RawRva] == 0xE8 && image[RawRva + 5] == 0x90 && image[RawRva + 6] == 0x90);
    
    for (const auto& probe : fixture::game_probes) {
        u32 skip = 0;
        for (const auto& hook : fixture::game_hooks) if (hook.rva == probe.rva) skip = hook.size;
        if(std::strncmp(probe.name,"ct_",3)==0 || std::strcmp(probe.name,"native_decrypt")==0 || std::strcmp(probe.name,"source_dispatch")==0 || std::strcmp(probe.name,"source_binding")==0 || std::strcmp(probe.name,"source_binding_clear")==0 || std::strcmp(probe.name,"session_revoke")==0 || std::strcmp(probe.name,"session_assignment")==0 || std::strcmp(probe.name,"payload_origin")==0 || std::strncmp(probe.name,"lifecycle_",10)==0 || std::strcmp(probe.name,"source_dequeue")==0 || std::strcmp(probe.name,"source_selection")==0 || std::strcmp(probe.name,"queue_ordinary")==0 || std::strcmp(probe.name,"queue_delayed")==0 || std::strncmp(probe.name,"payload_free_",13)==0 || std::strncmp(probe.name,"queue_move_",11)==0) {
            CHECK(image[probe.rva]==0xe8);
            for(u32 i=5;i<probe.size;++i)CHECK(image[probe.rva+i]==0x90);
            skip=probe.size;
        }
        CHECK(skip <= probe.size);
        CHECK(std::memcmp(image + probe.rva + skip, probe.bytes + skip, probe.size - skip) == 0);
    }
}
struct ArenaEvidence {
    u8* arena = nullptr;
    u8* raw = nullptr;
    std::array<PRUNTIME_FUNCTION, 10> tables{};
};
void CheckUnwindMetadata(u8* entry, u32 table_offset, PRUNTIME_FUNCTION expected = nullptr) {
    DWORD64 registered_base = 0;
    auto* table = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(entry), &registered_base, nullptr);
    CHECK(table != nullptr && registered_base == reinterpret_cast<DWORD64>(entry));
    CHECK(table == reinterpret_cast<PRUNTIME_FUNCTION>(entry + table_offset));
    if (expected) CHECK(table == expected);
    CHECK(table->BeginAddress == 0 && table->EndAddress > table->BeginAddress);
    CHECK(table->UnwindData < ArenaSize);
    
}
ArenaEvidence CheckOwnedArena() {
    std::int32_t relative = 0;
    std::memcpy(&relative, image + RawRva + 1, sizeof(relative));
    auto* raw = reinterpret_cast<u8*>(reinterpret_cast<std::intptr_t>(image + RawRva + 5) + relative);
    u32 raw_offset = 0;
    for (const auto& hook : fixture::game_hooks) raw_offset = (raw_offset + hook.image_size + 15) & ~15u;
    auto* arena = raw - raw_offset;
    const auto memory = Region(raw);
    CHECK(memory.AllocationBase == arena && memory.BaseAddress == arena);
    CHECK(memory.State == MEM_COMMIT && memory.Type == MEM_PRIVATE && memory.Protect == PAGE_EXECUTE_READ);
    CHECK(memory.RegionSize == ArenaSize && arena != image);
    CHECK(reinterpret_cast<std::uintptr_t>(arena) >= reinterpret_cast<std::uintptr_t>(image) + ImageSize);
    CHECK(reinterpret_cast<std::uintptr_t>(arena) < reinterpret_cast<std::uintptr_t>(image) + 0x70000000ull);
    ArenaEvidence evidence{arena, raw, {}};
    u32 offset = 0;
    for (std::size_t i = 0; i < 5; ++i) {
        const auto& hook = fixture::game_hooks[i];
        auto* entry = arena + offset;
        CheckUnwindMetadata(entry, hook.table_offset);
        evidence.tables[i] = reinterpret_cast<PRUNTIME_FUNCTION>(entry + hook.table_offset);
        CHECK(std::memcmp(entry, hook.original, hook.size) == 0);
        offset = (offset + hook.image_size + 15) & ~15u;
    }
    CheckUnwindMetadata(raw, fixture::raw_table_offset);
    evidence.tables[5] = reinterpret_cast<PRUNTIME_FUNCTION>(raw + fixture::raw_table_offset);
    const u32 offsets[]={fixture::ct_drain_table_offset,fixture::ct_yield_table_offset,fixture::ct_copy_table_offset};
    unsigned at=0;
    for(const auto& probe:fixture::game_probes)if(std::strncmp(probe.name,"ct_",3)==0) {
        int32_t rel=0;std::memcpy(&rel,image+probe.rva+1,4);
        auto* entry=image+probe.rva+5+rel;CheckUnwindMetadata(entry,offsets[at]);
        evidence.tables[6+at]=reinterpret_cast<PRUNTIME_FUNCTION>(entry+offsets[at]);++at;
    }
    CHECK(at==3);
    int32_t decrypt_rel=0;std::memcpy(&decrypt_rel,image+fixture::NativeDecryptRva+1,4);
    auto* decrypt=image+fixture::NativeDecryptRva+5+decrypt_rel;
    CheckUnwindMetadata(decrypt,fixture::native_decrypt_table_offset);
    evidence.tables[9]=reinterpret_cast<PRUNTIME_FUNCTION>(decrypt+fixture::native_decrypt_table_offset);
    CHECK(decrypt[0]==0x48 && decrypt[1]==0x83 && decrypt[2]==0xec && decrypt[3]==0x68);
    return evidence;
}
void CheckRetainedArena(const ArenaEvidence& evidence) {
    const auto region = Region(evidence.arena);
    CHECK(region.AllocationBase == evidence.arena && region.Protect == PAGE_EXECUTE_READ);
    u32 offset = 0;
    for (std::size_t i = 0; i < 5; ++i) {
        const auto& hook = fixture::game_hooks[i];
        CheckUnwindMetadata(evidence.arena + offset, hook.table_offset, evidence.tables[i]);
        offset = (offset + hook.image_size + 15) & ~15u;
    }
    CheckUnwindMetadata(evidence.raw, fixture::raw_table_offset, evidence.tables[5]);
    const u32 offsets[]={fixture::ct_drain_table_offset,fixture::ct_yield_table_offset,fixture::ct_copy_table_offset};
    for(unsigned i=0;i<3;++i)CheckUnwindMetadata(reinterpret_cast<u8*>(evidence.tables[6+i])-offsets[i],offsets[i],evidence.tables[6+i]);
    CheckUnwindMetadata(reinterpret_cast<u8*>(evidence.tables[9])-fixture::native_decrypt_table_offset,fixture::native_decrypt_table_offset,evidence.tables[9]);
}
void CommittedWithoutRecovery() {
    CHECK(rf::LocalPatchLastOperationCommitted());
    CHECK(!rf::LocalPatchRecoveryRequired());
}
void SetSyntheticOwnedByte(std::size_t hook_index, u32 offset, u8 value) {
    
    
    CHECK(hook_index < 5);
    const auto& hook = fixture::game_hooks[hook_index];
    CHECK(offset < hook.size);
    auto* location = image + hook.rva + offset;
    DWORD previous = 0, replaced = 0;
    CHECK(VirtualProtect(location, 1, PAGE_READWRITE, &previous));
    CHECK(previous == PAGE_EXECUTE_READ);
    *location = value;
    CHECK(VirtualProtect(location, 1, previous, &replaced));
    CHECK(replaced == PAGE_READWRITE);
    CHECK(FlushInstructionCache(GetCurrentProcess(), location, 1));
}
void ProbeSyntheticConflict() {
    BsGameReport report;
    std::memset(&report, 0xA5, sizeof(report));
    report.size = sizeof(report);
    CHECK(BsGameProbe(&report) == 0);
    CHECK(report.size == sizeof(report) && report.version == 1);
    CHECK(report.state == BS_GAME_CONFLICT && report.enabled == 0 && report.hook_count == 32);
    CHECK(report.live_validated == 0 && report.game_base == reinterpret_cast<u64>(image));
    
    
}
void CheckStartOwnershipRefusal(const PatchBytes& owned, std::uint64_t installed_fingerprint) {
    constexpr std::size_t hook_index = 0;
    const u32 offset = fixture::game_hooks[hook_index].size - 1;
    const u8 changed = static_cast<u8>(owned[hook_index][offset] ^ 1u);
    SetSyntheticOwnedByte(hook_index, offset, changed);
    const auto conflicted = CapturePatches();
    const auto fingerprint = Fingerprint();
    CHECK(conflicted != owned);
    CHECK(BsGameInstall() == 0);
    CHECK(!rf::LocalPatchRecoveryRequired());
    ProbeSyntheticConflict();
    CHECK(CapturePatches() == conflicted && Fingerprint() == fingerprint);
    CheckImageProtection();

    SetSyntheticOwnedByte(hook_index, offset, owned[hook_index][offset]);
    CHECK(CapturePatches() == owned && Fingerprint() == installed_fingerprint);
    
    
    Probe(BS_GAME_CONFLICT, 0, 32);
    CHECK(BsGameInstall() == 1);
    Probe(BS_GAME_INSTALLED, 1, 32);
    CHECK(CapturePatches() == owned && Fingerprint() == installed_fingerprint);
}
void CheckStopOwnershipRefusal(const PatchBytes& owned, std::uint64_t installed_fingerprint) {
    constexpr std::size_t hook_index = 2;
    const u32 offset = fixture::game_hooks[hook_index].size - 1;
    const u8 changed = static_cast<u8>(owned[hook_index][offset] ^ 1u);
    SetSyntheticOwnedByte(hook_index, offset, changed);
    const auto conflicted = CapturePatches();
    const auto fingerprint = Fingerprint();
    CHECK(conflicted != owned);
    CHECK(BsGameStop() == 0); 
    CHECK(!rf::LocalPatchLastOperationCommitted() && !rf::LocalPatchRecoveryRequired());
    ProbeSyntheticConflict();
    const auto after = CapturePatches();
    CHECK(after == conflicted && Fingerprint() == fingerprint);
    CHECK(after[hook_index][offset] == changed);
    for (std::size_t i = 0; i < after.size(); ++i)
        if (i != hook_index) CHECK(after[i] == owned[i]);
    CheckImageProtection();

    SetSyntheticOwnedByte(hook_index, offset, owned[hook_index][offset]);
    CHECK(CapturePatches() == owned && Fingerprint() == installed_fingerprint);
    Probe(BS_GAME_CONFLICT, 0, 32);
    
}
} 

int main() {
    CreateImage();
    CHECK(!rf::LocalPatchRecoveryRequired());
    CheckImageProtection();
    CheckOriginalSignatures();
    const auto original_fingerprint = Fingerprint();
    Probe(BS_GAME_COLD, 0, 0);
    CHECK(BsGameExtensions() == nullptr);

    CHECK(BsGameInstall() == 1); 
    CommittedWithoutRecovery();
    Probe(BS_GAME_INSTALLED, 1, 32);
    CheckInstalledSpans();
    CheckImageProtection();
    const auto arena = CheckOwnedArena();
    const auto installed_bytes = CapturePatches();
    const auto installed_fingerprint = Fingerprint();
    CHECK(installed_fingerprint != original_fingerprint);
    auto* registry = BsGameExtensions();
    CHECK(registry != nullptr);
    CHECK(BsGameTestUseImage(nullptr) == 0); 

    CHECK(BsGameInstall() == 1); 
    Probe(BS_GAME_INSTALLED, 1, 32);
    CHECK(CapturePatches() == installed_bytes && Fingerprint() == installed_fingerprint);
    CHECK(BsGameExtensions() == registry);

    CheckStartOwnershipRefusal(installed_bytes, installed_fingerprint);
    CHECK(BsGameExtensions() == registry);
    CheckStopOwnershipRefusal(installed_bytes, installed_fingerprint);
    CHECK(BsGameExtensions() == registry);

    CHECK(BsGameStop() == 1); 
    CommittedWithoutRecovery();
    Probe(BS_GAME_STOPPED, 0, 0);
    CheckOriginalSignatures();
    CHECK(Fingerprint() == original_fingerprint);
    CheckImageProtection();
    CheckRetainedArena(arena);
    CHECK(BsGameExtensions() == registry);
    CHECK(BsGameStop() == 1); 
    Probe(BS_GAME_STOPPED, 0, 0);
    CHECK(Fingerprint() == original_fingerprint);

    CHECK(BsGameInstall() == 1); 
    CommittedWithoutRecovery();
    Probe(BS_GAME_INSTALLED, 1, 32);
    CheckInstalledSpans();
    CHECK(CapturePatches() == installed_bytes && Fingerprint() == installed_fingerprint);
    CHECK(BsGameExtensions() == registry);
    CheckRetainedArena(arena);
    CHECK(BsGameStop() == 1);
    CommittedWithoutRecovery();
    Probe(BS_GAME_STOPPED, 0, 0);
    CheckOriginalSignatures();
    CHECK(Fingerprint() == original_fingerprint);
    CheckImageProtection();
    CheckRetainedArena(arena);
    BsStats stats{};
    CHECK(BsGetStats(registry, &stats) == 1);
    CHECK(stats.inspected == 0 && stats.allowed == 0 && stats.dropped == 0 && stats.modified == 0 &&
          stats.uncovered == 0 && stats.errors == 0);

    
    
    std::printf("{\"suite\":\"native_install\",\"result\":\"PASS\",\"checks\":%u,"
        "\"synthetic_current_process_only\":true,\"game_accessed\":false,"
        "\"real_prepare_executed\":true,\"real_patch_transactions_executed\":true,"
        "\"successful_install_transactions\":2,\"successful_stop_transactions\":2,"
        "\"simulated_owner_conflicts\":2,\"refused_stop_transactions\":1,"
        "\"actual_third_party_installation_evidence\":false,"
        "\"probe_trampoline_or_worker_executed\":false,\"unwind_metadata_only\":true,"
        "\"resources_retained_until_exit\":true,\"live_validated\":false}\n", checks);
    return 0;
}
