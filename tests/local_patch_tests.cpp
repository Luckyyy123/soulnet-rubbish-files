#include "rf/local_patch.h"
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

static unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL local_patch %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
static DWORD WINAPI Idle(void*) { return 0; }
static DWORD WINAPI Spin(void* flag) {
    auto* stop = static_cast<volatile LONG*>(flag);
    while (!InterlockedCompareExchange(stop, 0, 0)) YieldProcessor();
    return 0;
}
static CONTEXT Context(HANDLE thread) {
    CONTEXT context{}; context.ContextFlags = CONTEXT_CONTROL;
    CHECK(GetThreadContext(thread, &context)); return context;
}
static void SetRip(HANDLE thread, DWORD64 rip) {
    auto context = Context(thread); context.Rip = rip;
    CHECK(SetThreadContext(thread, &context));
}
static bool Bytes(const void* site, const unsigned char* expected, std::size_t size) {
    unsigned char actual[64]{}; SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), site, actual, size, &read) && read == size &&
           std::memcmp(actual, expected, size) == 0;
}
static DWORD Protection(void* site) {
    MEMORY_BASIC_INFORMATION memory{};
    CHECK(VirtualQuery(site, &memory, sizeof(memory)) == sizeof(memory)); return memory.Protect;
}
int main() {
    using namespace rf;
    SYSTEM_INFO system{}; GetSystemInfo(&system);
    const auto page = system.dwPageSize;
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    CHECK(memory);
    unsigned char original[8]{0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0xC3};
    unsigned char replacement[8]{0x66, 0x90, 0x66, 0x90, 0x66, 0x90, 0x90, 0xC3};
    unsigned char boundaries[8]{0, 1, 2, 3, 4, 5, 6, 7};
    std::memcpy(memory, original, 8); std::memcpy(memory + page, original, 8);
    std::memcpy(memory + page * 2, original, 8); std::memcpy(memory + page * 3, original, 8);
    DWORD old = 0; CHECK(VirtualProtect(memory, page * 4, PAGE_EXECUTE_READ, &old));
    CodePatch patches[2]{{memory, original, replacement, 8, memory + page * 2, boundaries, 8, false},
                         {memory + page, original, replacement, 8, memory + page * 3, boundaries, 8, false}};
    CHECK(!LocalPatchRecoveryRequired());
    CHECK(RecoverLocalPatchTransaction() == PatchResult::Ok);
    CHECK(ApplyLocalPatches(nullptr, 1, true) == PatchResult::Invalid);
    CHECK(ApplyLocalPatches(patches, 0, true) == PatchResult::Invalid);
    CHECK(ApplyLocalPatches(patches, LocalPatchCapacity+1, true) == PatchResult::Invalid);
    auto invalid = patches[0]; invalid.length = 65;
    CHECK(ApplyLocalPatches(&invalid, 1, true) == PatchResult::Invalid);
    invalid = patches[0]; invalid.site = memory + page - 4;
    CHECK(ApplyLocalPatches(&invalid, 1, true) == PatchResult::Invalid);
    unsigned char malformed[3]{0, 4, 4};
    invalid = patches[0]; invalid.boundaries = malformed; invalid.boundary_count = 3;
    CHECK(ApplyLocalPatches(&invalid, 1, true) == PatchResult::Invalid);
    malformed[2] = 8;
    CHECK(ApplyLocalPatches(&invalid, 1, true) == PatchResult::Invalid);
    malformed[0] = 1; malformed[2] = 7;
    CHECK(ApplyLocalPatches(&invalid, 1, true) == PatchResult::Invalid);
    invalid = patches[0]; invalid.trampoline = invalid.site;
    CHECK(ApplyLocalPatches(&invalid, 1, true) == PatchResult::Invalid);
    CodePatch overlap[2]{patches[0], patches[0]};
    CHECK(ApplyLocalPatches(overlap, 2, true) == PatchResult::Invalid);
    invalid = patches[0]; invalid.site = reinterpret_cast<unsigned char*>(&ApplyLocalPatches);
    CHECK(ApplyLocalPatches(&invalid, 1, true) == PatchResult::Invalid);
    CHECK(ApplyLocalPatches(patches, 2, true) == PatchResult::Ok);
    CHECK(LocalPatchLastOperationCommitted());
    CHECK(Bytes(memory, replacement, 8) && Bytes(memory + page, replacement, 8));
    CHECK(Protection(memory) == PAGE_EXECUTE_READ);
    CHECK(ApplyLocalPatches(patches, 2, true) == PatchResult::Conflict);
    CHECK(!LocalPatchLastOperationCommitted());
    CHECK(Bytes(memory, replacement, 8) && Bytes(memory + page, replacement, 8));
    CHECK(ApplyLocalPatches(patches, 2, false) == PatchResult::Ok);
    CHECK(Bytes(memory, original, 8) && Bytes(memory + page, original, 8));
    CHECK(ApplyLocalPatches(patches, 2, true) == PatchResult::Ok);
    CHECK(ApplyLocalPatches(patches, 2, false) == PatchResult::Ok);

    
    
    
    HANDLE worker = CreateThread(nullptr, 0, Idle, nullptr, CREATE_SUSPENDED, nullptr);
    CHECK(worker);
    const auto startup = Context(worker);
    for (unsigned offset : {0u, 1u, 3u, 7u}) {
        SetRip(worker, reinterpret_cast<DWORD64>(memory + offset));
        CHECK(ApplyLocalPatches(patches, 2, true) == PatchResult::Ok);
        CHECK(Context(worker).Rip == reinterpret_cast<DWORD64>(memory + page * 2 + offset));
        CHECK(ApplyLocalPatches(patches, 2, false) == PatchResult::Ok);
        
        CHECK(Context(worker).Rip == reinterpret_cast<DWORD64>(memory + page * 2 + offset));
    }
    unsigned char sparse[3]{0, 3, 7};
    auto limited = patches[0]; limited.boundaries = sparse; limited.boundary_count = 3;
    SetRip(worker, reinterpret_cast<DWORD64>(memory + 1));
    CHECK(ApplyLocalPatches(&limited, 1, true) == PatchResult::Conflict);
    CHECK(Bytes(memory, original, 8));
    CHECK(Context(worker).Rip == reinterpret_cast<DWORD64>(memory + 1));
    SetRip(worker, reinterpret_cast<DWORD64>(memory));
    CHECK(ApplyLocalPatches(patches, 2, true) == PatchResult::Ok);
    SetRip(worker, reinterpret_cast<DWORD64>(memory + 5));
    CHECK(ApplyLocalPatches(patches, 2, false) == PatchResult::Conflict);
    CHECK(Bytes(memory, replacement, 8));
    SetRip(worker, reinterpret_cast<DWORD64>(memory));
    CHECK(ApplyLocalPatches(patches, 2, false) == PatchResult::Ok);
    CHECK(Context(worker).Rip == reinterpret_cast<DWORD64>(memory));

    CodePatch raw{memory, original, replacement, 7, nullptr, nullptr, 0, true};
    for (unsigned offset : {0u, 3u}) {
        SetRip(worker, reinterpret_cast<DWORD64>(memory + offset));
        CHECK(ApplyLocalPatches(&raw, 1, true) == PatchResult::Ok);
        CHECK(Context(worker).Rip == reinterpret_cast<DWORD64>(memory));
        CHECK(ApplyLocalPatches(&raw, 1, false) == PatchResult::Ok);
    }
    for (unsigned offset : {0u, 5u, 6u}) {
        SetRip(worker, reinterpret_cast<DWORD64>(memory));
        CHECK(ApplyLocalPatches(&raw, 1, true) == PatchResult::Ok);
        SetRip(worker, reinterpret_cast<DWORD64>(memory + offset));
        CHECK(ApplyLocalPatches(&raw, 1, false) == PatchResult::Ok);
        CHECK(Context(worker).Rip == reinterpret_cast<DWORD64>(offset ? memory + 7 : memory));
    }
    SetRip(worker, reinterpret_cast<DWORD64>(memory + 1));
    CHECK(ApplyLocalPatches(&raw, 1, true) == PatchResult::Conflict);
    CHECK(Bytes(memory, original, 8));

#if defined(BS_LOCAL_PATCH_TESTING)
    SetRip(worker, reinterpret_cast<DWORD64>(memory + 3));
    SetLocalPatchTestFaults(2, false);
    CHECK(ApplyLocalPatches(patches, 2, true) == PatchResult::WriteFailure);
    CHECK(!LocalPatchRecoveryRequired() && !LocalPatchLastOperationCommitted());
    CHECK(Bytes(memory, original, 8) && Bytes(memory + page, original, 8));
    CHECK(Context(worker).Rip == reinterpret_cast<DWORD64>(memory + 3));
    CHECK(Protection(memory) == PAGE_EXECUTE_READ && Protection(memory + page) == PAGE_EXECUTE_READ);
    SetLocalPatchTestFaults(2, true);
    const auto failed = ApplyLocalPatches(patches, 2, true);
    
    const bool retained = LocalPatchRecoveryRequired();
    const bool committed = LocalPatchLastOperationCommitted();
    const auto refused = ApplyLocalPatches(patches, 2, true);
    const auto recovered = RecoverLocalPatchTransaction();
    CHECK(failed == PatchResult::RollbackFailure && retained && !committed);
    CHECK(refused == PatchResult::RollbackFailure && recovered == PatchResult::Ok);
    CHECK(!LocalPatchRecoveryRequired());
    CHECK(Bytes(memory, original, 8) && Bytes(memory + page, original, 8));
    CHECK(Context(worker).Rip == reinterpret_cast<DWORD64>(memory + 3));
    CHECK(Protection(memory) == PAGE_EXECUTE_READ && Protection(memory + page) == PAGE_EXECUTE_READ);
    CHECK(ApplyLocalPatches(patches, 2, true) == PatchResult::Ok);
    CHECK(ApplyLocalPatches(patches, 2, false) == PatchResult::Ok);
    volatile LONG stop = 0;
    HANDLE running = CreateThread(nullptr, 0, Spin, const_cast<LONG*>(&stop), 0, nullptr);
    CHECK(running);
    SetRip(worker, reinterpret_cast<DWORD64>(memory + 3));
    SetLocalPatchTestResumeFault(1);
    const auto partial_resume = ApplyLocalPatches(patches, 2, true);
    const bool resume_pending = LocalPatchRecoveryRequired();
    const bool operation_committed = LocalPatchLastOperationCommitted();
    const auto resume_recovered = RecoverLocalPatchTransaction();
    CHECK(partial_resume == PatchResult::RollbackFailure && resume_pending && operation_committed);
    CHECK(resume_recovered == PatchResult::Ok && !LocalPatchRecoveryRequired());
    CHECK(Bytes(memory, replacement, 8) && Bytes(memory + page, replacement, 8));
    CHECK(Context(worker).Rip == reinterpret_cast<DWORD64>(memory + page * 2 + 3));
    CHECK(ApplyLocalPatches(patches, 2, false) == PatchResult::Ok);
    InterlockedExchange(&stop, 1);
    CHECK(WaitForSingleObject(running, 5000) == WAIT_OBJECT_0);
    CHECK(CloseHandle(running));
#endif
    CHECK(SetThreadContext(worker, &startup));
    CHECK(ResumeThread(worker) == 1); 
    CHECK(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0);
    CHECK(CloseHandle(worker));
    auto* extra=static_cast<unsigned char*>(VirtualAlloc(nullptr,page*20,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));CHECK(extra);
    CodePatch ten[10]{};
    for(unsigned i=0;i<10;++i) {
        std::memcpy(extra+page*i,original,8);std::memcpy(extra+page*(i+10),original,8);
        ten[i]={extra+page*i,original,replacement,8,extra+page*(i+10),boundaries,8,false};
    }
    CHECK(VirtualProtect(extra,page*20,PAGE_EXECUTE_READ,&old));
#ifdef BS_LOCAL_PATCH_TESTING
    for(unsigned fault:{7u,8u,9u,10u}) {
        SetLocalPatchTestFaults(fault,false);
        CHECK(ApplyLocalPatches(ten,10,true)==PatchResult::WriteFailure);
        CHECK(!LocalPatchRecoveryRequired());
        for(unsigned i=0;i<10;++i)CHECK(Bytes(extra+page*i,original,8));
    }
#endif
    CHECK(ApplyLocalPatches(ten,10,true)==PatchResult::Ok);
    for(unsigned i=0;i<10;++i)CHECK(Bytes(extra+page*i,replacement,8));
    CHECK(ApplyLocalPatches(ten,10,false)==PatchResult::Ok);
    for(unsigned i=0;i<10;++i)CHECK(Bytes(extra+page*i,original,8));
    CHECK(VirtualFree(extra,0,MEM_RELEASE));
    CHECK(VirtualFree(memory, 0, MEM_RELEASE));
    std::printf("{\"suite\":\"local_patch\",\"checks\":%u,\"result\":\"PASS\",\"live_game\":false}\n", checks);
    return 0;
}
