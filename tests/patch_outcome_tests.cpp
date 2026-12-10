#include "rf/local_patch.h"
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>

#ifndef BS_LOCAL_PATCH_TESTING
#error This isolated synthetic test requires BS_LOCAL_PATCH_TESTING.
#endif

static_assert(std::is_standard_layout<rf::PatchOperationOutcome>::value &&
    std::is_trivial<rf::PatchOperationOutcome>::value, "outcome must remain fixed POD");
namespace {
unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL patch_outcome %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
struct LockControl { volatile LONG ready = 0, release = 0, acquired = 0; };
DWORD WINAPI HoldTestLock(void* context) {
    auto& control = *static_cast<LockControl*>(context);
    const bool acquired = rf::TryAcquireLocalPatchTestLock();
    InterlockedExchange(&control.acquired, acquired ? 1 : 0);
    InterlockedExchange(&control.ready, 1);
    while (!InterlockedCompareExchange(&control.release, 0, 0)) YieldProcessor();
    if (acquired) rf::ReleaseLocalPatchTestLock();
    return 0;
}
DWORD WINAPI Spin(void* context) {
    auto* stop = static_cast<volatile LONG*>(context);
    while (!InterlockedCompareExchange(stop, 0, 0)) YieldProcessor();
    return 0;
}
bool Equal(const unsigned char* address, const unsigned char* expected) {
    return std::memcmp(address, expected, 8) == 0;
}
void Outcome(const rf::PatchOperationOutcome& out, rf::PatchResult result,
    bool committed, bool recovery_pending, std::uint64_t id) {
    CHECK(out.result == result);
    CHECK(out.committed == committed);
    CHECK(out.recovery_pending == recovery_pending);
    CHECK(out.operation_id == id);
}
}
int main() {
    using namespace rf;
    SYSTEM_INFO info{}; GetSystemInfo(&info);
    const auto page = info.dwPageSize;
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 4,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(memory != nullptr);
    
    const unsigned char original[]{ 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0xC3 };
    const unsigned char replacement[]{ 0x66, 0x90, 0x66, 0x90, 0x66, 0x90, 0x90, 0xC3 };
    const unsigned char boundaries[]{ 0, 1, 2, 3, 4, 5, 6, 7 };
    for (unsigned i = 0; i < 4; ++i) std::memcpy(memory + page * i, original, sizeof(original));
    DWORD prior = 0;
    CHECK(VirtualProtect(memory, page * 4, PAGE_EXECUTE_READ, &prior));
    CodePatch patches[]{
        { memory, original, replacement, 8, memory + page * 2, boundaries, 8, false },
        { memory + page, original, replacement, 8, memory + page * 3, boundaries, 8, false }
    };
    CHECK(!LocalPatchRecoveryRequired());
    auto out = ApplyLocalPatchesOutcome(patches, 2, true, 101);
    Outcome(out, PatchResult::Ok, true, false, 101);
    CHECK(LocalPatchLastOperationCommitted());
    CHECK(Equal(memory, replacement) && Equal(memory + page, replacement));

    LockControl lock_control;
    HANDLE holder = CreateThread(nullptr, 0, HoldTestLock, &lock_control, 0, nullptr);
    CHECK(holder != nullptr);
    const auto deadline = GetTickCount64() + 5000;
    while (!InterlockedCompareExchange(&lock_control.ready, 0, 0) && GetTickCount64() < deadline) Sleep(0);
    const bool ready = InterlockedCompareExchange(&lock_control.ready, 0, 0) != 0;
    const bool locked = InterlockedCompareExchange(&lock_control.acquired, 0, 0) != 0;
    if (!ready || !locked) {
        InterlockedExchange(&lock_control.release, 1);
        WaitForSingleObject(holder, 5000);
        CloseHandle(holder);
        CHECK(ready && locked); 
    }
    
    const auto busy = ApplyLocalPatchesOutcome(patches, 2, false, 102);
    const auto legacy_busy = ApplyLocalPatches(patches, 2, false);
    const bool legacy_commit_after_busy = LocalPatchLastOperationCommitted();
    InterlockedExchange(&lock_control.release, 1);
    CHECK(WaitForSingleObject(holder, 5000) == WAIT_OBJECT_0);
    CHECK(CloseHandle(holder));
    CHECK(ready && locked);
    Outcome(busy, PatchResult::ThreadFailure, false, false, 102);
    CHECK(legacy_busy == PatchResult::ThreadFailure && legacy_commit_after_busy);
    CHECK(Equal(memory, replacement) && Equal(memory + page, replacement));
    out = ApplyLocalPatchesOutcome(patches, 2, false, 103);
    Outcome(out, PatchResult::Ok, true, false, 103);

    
    
    
    volatile LONG stop = 0;
    HANDLE worker = CreateThread(nullptr, 0, Spin, const_cast<LONG*>(&stop), 0, nullptr);
    CHECK(worker != nullptr);
    SetLocalPatchTestResumeFault(1);
    const auto committed_pending = ApplyLocalPatchesOutcome(patches, 2, true, 104);
    const auto refused_pending = ApplyLocalPatchesOutcome(patches, 2, false, 105);
    const auto legacy_pending = ApplyLocalPatches(patches, 2, false);
    const bool old_committed_while_pending = LocalPatchLastOperationCommitted();
    const auto recovered_commit = RecoverLocalPatchTransaction();
    
    if (LocalPatchRecoveryRequired()) { TerminateProcess(GetCurrentProcess(), 90); return 90; }
    Outcome(committed_pending, PatchResult::RollbackFailure, true, true, 104);
    Outcome(refused_pending, PatchResult::RollbackFailure, false, true, 105);
    CHECK(legacy_pending == PatchResult::RollbackFailure && old_committed_while_pending);
    CHECK(recovered_commit == PatchResult::Ok && !LocalPatchRecoveryRequired());
    CHECK(Equal(memory, replacement) && Equal(memory + page, replacement));
    
    CHECK(committed_pending.committed && committed_pending.recovery_pending &&
        !refused_pending.committed && refused_pending.recovery_pending);
    out = ApplyLocalPatchesOutcome(patches, 2, false, 106);
    Outcome(out, PatchResult::Ok, true, false, 106);
    InterlockedExchange(&stop, 1);
    CHECK(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0);
    CHECK(CloseHandle(worker));

    SetLocalPatchTestFaults(2, true);
    const auto uncommitted_pending = ApplyLocalPatchesOutcome(patches, 2, true, 107);
    const auto refused_uncommitted = ApplyLocalPatchesOutcome(patches, 2, true, 108);
    const auto recovered_rollback = RecoverLocalPatchTransaction();
    if (LocalPatchRecoveryRequired()) { TerminateProcess(GetCurrentProcess(), 91); return 91; }
    Outcome(uncommitted_pending, PatchResult::RollbackFailure, false, true, 107);
    Outcome(refused_uncommitted, PatchResult::RollbackFailure, false, true, 108);
    CHECK(recovered_rollback == PatchResult::Ok && !LocalPatchRecoveryRequired());
    CHECK(!LocalPatchLastOperationCommitted());
    CHECK(Equal(memory, original) && Equal(memory + page, original));

    SetLocalPatchTestFaults(2, false);
    out = ApplyLocalPatchesOutcome(patches, 2, true, 109);
    if (LocalPatchRecoveryRequired()) { TerminateProcess(GetCurrentProcess(), 92); return 92; }
    Outcome(out, PatchResult::WriteFailure, false, false, 109);
    CHECK(Equal(memory, original) && Equal(memory + page, original));
    out = ApplyLocalPatchesOutcome(patches, 2, true, 110);
    Outcome(out, PatchResult::Ok, true, false, 110);
    out = ApplyLocalPatchesOutcome(patches, 2, true, 111);
    Outcome(out, PatchResult::Conflict, false, false, 111);
    CHECK(!LocalPatchLastOperationCommitted());
    out = ApplyLocalPatchesOutcome(patches, 2, false, 112);
    Outcome(out, PatchResult::Ok, true, false, 112);
    out = ApplyLocalPatchesOutcome(nullptr, 1, true, 113);
    Outcome(out, PatchResult::Invalid, false, false, 113);
    CHECK(!LocalPatchLastOperationCommitted());
    CHECK(Equal(memory, original) && Equal(memory + page, original));
    CHECK(VirtualFree(memory, 0, MEM_RELEASE));
    std::printf("{\"suite\":\"patch_outcome\",\"checks\":%u,\"result\":\"PASS\","
        "\"synthetic_current_process_only\":true,\"game_accessed\":false}\n", checks);
    return 0;
}
