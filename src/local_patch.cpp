#include "rf/local_patch.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <TlHelp32.h>
#include <cstdint>

namespace rf {
namespace {
constexpr std::size_t MaxPatches = LocalPatchCapacity, MaxBytes = 64, MaxThreads = 256;
struct PatchEntry {
    unsigned char* site = nullptr;
    unsigned char before[MaxBytes]{}, after[MaxBytes]{}, boundaries[MaxBytes]{};
    unsigned char* trampoline = nullptr;
    std::size_t length = 0, boundary_count = 0;
    DWORD original_protection = 0;
    bool raw_call = false, touched = false, protection_known = false;
};
struct ThreadEntry {
    HANDLE handle = nullptr;
    DWORD id = 0;
    CONTEXT original{};
    DWORD64 destination = 0;
    bool held = false, moved = false;
};
struct Journal {
    PatchEntry patches[MaxPatches]{};
    ThreadEntry threads[MaxThreads]{};
    std::size_t patch_count = 0, thread_count = 0;
    bool recovery = false, committed = false, resume_only = false;
};
SRWLOCK lock = SRWLOCK_INIT;
Journal journal;
volatile LONG pending_recovery = 0, last_committed = 0;
#if defined(BS_LOCAL_PATCH_TESTING)
unsigned fail_forward = 0, forward_attempt = 0;
unsigned fail_resume = 0, resume_attempt = 0;
bool fail_rollback = false;
#endif

bool Equal(const unsigned char* a, const unsigned char* b, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) if (a[i] != b[i]) return false;
    return true;
}
bool Read(const void* address, void* output, std::size_t length) {
    SIZE_T actual = 0;
    return ReadProcessMemory(GetCurrentProcess(), address, output, length, &actual) && actual == length;
}
bool Executable(DWORD protection) {
    if (protection & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    const auto low = protection & 0xff;
    return low == PAGE_EXECUTE || low == PAGE_EXECUTE_READ ||
           low == PAGE_EXECUTE_READWRITE || low == PAGE_EXECUTE_WRITECOPY;
}
bool Span(std::uintptr_t address, std::size_t length, std::uintptr_t* end) {
    
    if (!address || !length || address > UINTPTR_MAX - length) return false;
    *end = address + length; return true;
}
bool Validate(const CodePatch* input, std::size_t count, bool install) {
    if (!input || !count || count > MaxPatches) return false;
    SYSTEM_INFO system{}; GetSystemInfo(&system);
    MEMORY_BASIC_INFORMATION own{};
    if (!VirtualQuery(reinterpret_cast<const void*>(&ApplyLocalPatches), &own, sizeof(own))) return false;
    journal.patch_count = count;
    for (std::size_t i = 0; i < count; ++i) {
        CodePatch patch{};
        if (!Read(input + i, &patch, sizeof(patch)) || !patch.original || !patch.replacement ||
            !patch.length || patch.length > MaxBytes) return false;
        auto& out = journal.patches[i];
        out = PatchEntry{};
        out.site = patch.site; out.length = patch.length;
        out.trampoline = patch.trampoline; out.raw_call = patch.raw_call;
        std::uintptr_t end = 0;
        const auto address = reinterpret_cast<std::uintptr_t>(patch.site);
        if (!Span(address, patch.length, &end) ||
            address / system.dwPageSize != (end - 1) / system.dwPageSize) return false;
        MEMORY_BASIC_INFORMATION memory{};
        if (!VirtualQuery(patch.site, &memory, sizeof(memory)) || memory.State != MEM_COMMIT ||
            !Executable(memory.Protect) || memory.AllocationBase == own.AllocationBase ||
            end > reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize) return false;
        for (std::size_t j = 0; j < i; ++j) {
            const auto other = reinterpret_cast<std::uintptr_t>(journal.patches[j].site);
            if (address < other + journal.patches[j].length && other < end) return false;
        }
        if (!Read(install ? patch.original : patch.replacement, out.before, patch.length) ||
            !Read(install ? patch.replacement : patch.original, out.after, patch.length)) return false;
        if (patch.raw_call) {
            if (patch.length != 7) return false;
        } else {
            if (!patch.boundaries || !patch.boundary_count || patch.boundary_count > patch.length ||
                !Read(patch.boundaries, out.boundaries, patch.boundary_count) || out.boundaries[0] != 0) return false;
            out.boundary_count = patch.boundary_count;
            for (std::size_t j = 0; j < patch.boundary_count; ++j)
                if (out.boundaries[j] >= patch.length || (j && out.boundaries[j] <= out.boundaries[j - 1])) return false;
            if (install) {
                const auto trampoline = reinterpret_cast<std::uintptr_t>(patch.trampoline);
                std::uintptr_t trampoline_end = 0;
                MEMORY_BASIC_INFORMATION bridge{};
                if (!Span(trampoline, patch.length, &trampoline_end) ||
                    !VirtualQuery(patch.trampoline, &bridge, sizeof(bridge)) || bridge.State != MEM_COMMIT ||
                    !Executable(bridge.Protect) ||
                    trampoline_end > reinterpret_cast<std::uintptr_t>(bridge.BaseAddress) + bridge.RegionSize) return false;
                
                for (std::size_t j = 0; j < count; ++j) {
                    CodePatch other{};
                    if (!Read(input + j, &other, sizeof(other))) return false;
                    std::uintptr_t other_end = 0;
                    if (!Span(reinterpret_cast<std::uintptr_t>(other.site), other.length, &other_end)) return false;
                    if (trampoline < other_end && reinterpret_cast<std::uintptr_t>(other.site) < trampoline_end) return false;
                }
            }
        }
    }
    return true;
}
bool Inventory(DWORD* ids, std::size_t* count) {
    *count = 0;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    THREADENTRY32 entry{}; entry.dwSize = sizeof(entry);
    BOOL more = Thread32First(snapshot, &entry);
    bool okay = true;
    while (more) {
        if (entry.th32OwnerProcessID == GetCurrentProcessId() && entry.th32ThreadID != GetCurrentThreadId()) {
            if (*count == MaxThreads) { okay = false; break; }
            ids[(*count)++] = entry.th32ThreadID;
        }
        entry.dwSize = sizeof(entry); more = Thread32Next(snapshot, &entry);
    }
    if (okay && GetLastError() != ERROR_NO_MORE_FILES) okay = false;
    if (!CloseHandle(snapshot)) okay = false;
    return okay;
}
bool InventoryMatches(const DWORD* ids, std::size_t count) {
    if (count != journal.thread_count) return false;
    for (std::size_t i = 0; i < count; ++i) {
        bool found = false;
        for (std::size_t j = 0; j < journal.thread_count; ++j) found |= ids[i] == journal.threads[j].id;
        if (!found) return false;
    }
    return true;
}
bool Freeze() {
    DWORD ids[MaxThreads]{}; std::size_t count = 0;
    for (unsigned pass = 0; pass < 8; ++pass) {
        if (!Inventory(ids, &count)) return false;
        for (std::size_t i = 0; i < count; ++i) {
            bool known = false;
            for (std::size_t j = 0; j < journal.thread_count; ++j) known |= ids[i] == journal.threads[j].id;
            if (known) continue;
            if (journal.thread_count == MaxThreads) return false;
            HANDLE handle = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT |
                                       THREAD_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, ids[i]);
            if (!handle) return false;
            if (GetProcessIdOfThread(handle) != GetCurrentProcessId()) { CloseHandle(handle); return false; }
            const DWORD previous = SuspendThread(handle);
            if (previous == MAXDWORD) { CloseHandle(handle); return false; }
            auto& thread = journal.threads[journal.thread_count++];
            thread = ThreadEntry{}; thread.handle = handle; thread.id = ids[i]; thread.held = true;
            thread.original.ContextFlags = CONTEXT_CONTROL;
            if (!GetThreadContext(handle, &thread.original)) return false;
            thread.destination = thread.original.Rip;
        }
        if (Inventory(ids, &count) && InventoryMatches(ids, count)) return true;
    }
    return false;
}
bool RecheckInventory() {
    DWORD ids[MaxThreads]{}; std::size_t count = 0;
    return Inventory(ids, &count) && InventoryMatches(ids, count);
}
bool MapContexts(bool install) {
    for (std::size_t i = 0; i < journal.thread_count; ++i) {
        auto& thread = journal.threads[i];
        for (std::size_t j = 0; j < journal.patch_count; ++j) {
            const auto& patch = journal.patches[j];
            const auto site = reinterpret_cast<std::uintptr_t>(patch.site);
            if (thread.original.Rip < site || thread.original.Rip >= site + patch.length) continue;
            const auto offset = thread.original.Rip - site;
            if (patch.raw_call) {
                if (install && (offset == 0 || offset == 3)) thread.destination = site;
                else if (!install && (offset == 0 || offset == 5 || offset == 6))
                    thread.destination = offset ? site + 7 : site;
                else return false;
            } else if (install) {
                bool found = false;
                for (std::size_t n = 0; n < patch.boundary_count; ++n) found |= patch.boundaries[n] == offset;
                if (!found) return false;
                thread.destination = reinterpret_cast<std::uintptr_t>(patch.trampoline) + offset;
            } else if (offset != 0) return false;
        }
    }
    return true;
}
bool BytesMatch(bool before) {
    unsigned char bytes[MaxBytes]{};
    for (std::size_t i = 0; i < journal.patch_count; ++i) {
        const auto& patch = journal.patches[i];
        if (!Read(patch.site, bytes, patch.length) || !Equal(bytes, before ? patch.before : patch.after, patch.length)) return false;
    }
    return true;
}
bool RawWrite(PatchEntry& patch, const unsigned char* bytes, bool rollback) {
    bool injected = false;
#if defined(BS_LOCAL_PATCH_TESTING)
    if (rollback && fail_rollback) { fail_rollback = false; injected = true; }
    if (!rollback && ++forward_attempt == fail_forward) { fail_forward = 0; injected = true; }
#else
    (void)rollback;
#endif
    SIZE_T actual = 0;
    const auto requested = injected ? patch.length / 2 : patch.length;
    const bool written = WriteProcessMemory(GetCurrentProcess(), patch.site, bytes, requested, &actual) && actual == requested;
    return written && !injected;
}
bool Write(PatchEntry& patch, bool rollback) {
    DWORD old = 0;
    if (!VirtualProtect(patch.site, patch.length, PAGE_READWRITE, &old)) return false;
    if (!patch.protection_known) { patch.original_protection = old; patch.protection_known = true; }
    patch.touched = true;
    const bool written = RawWrite(patch, rollback ? patch.before : patch.after, rollback);
    DWORD ignored = 0;
    const bool protected_again = VirtualProtect(patch.site, patch.length, patch.original_protection, &ignored) != FALSE;
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), patch.site, patch.length) != FALSE;
    unsigned char actual[MaxBytes]{};
    return written && protected_again && flushed && Read(patch.site, actual, patch.length) &&
           Equal(actual, rollback ? patch.before : patch.after, patch.length);
}
bool Rollback() {
    bool okay = true;
    for (std::size_t i = journal.patch_count; i > 0; --i) {
        auto& patch = journal.patches[i - 1];
        if (patch.touched && !Write(patch, true)) okay = false;
    }
    for (std::size_t i = 0; i < journal.thread_count; ++i) {
        auto& thread = journal.threads[i];
        if (!thread.moved) continue;
        if (SetThreadContext(thread.handle, &thread.original)) thread.moved = false;
        else okay = false;
    }
    return okay && BytesMatch(true);
}
bool Resume() {
    bool okay = true;
    for (std::size_t i = 0; i < journal.thread_count; ++i) {
        auto& thread = journal.threads[i];
        if (thread.held) {
#if defined(BS_LOCAL_PATCH_TESTING)
            if (++resume_attempt == fail_resume) { fail_resume = 0; okay = false; continue; }
#endif
            if (ResumeThread(thread.handle) == MAXDWORD) { okay = false; continue; }
            thread.held = false; 
        }
        if (thread.handle) {
            if (CloseHandle(thread.handle)) thread.handle = nullptr;
            else okay = false;
        }
    }
    return okay;
}
PatchResult RetainFailure(bool resume_only) {
    journal.recovery = true; journal.resume_only = resume_only;
    InterlockedExchange(&pending_recovery, 1);
    return PatchResult::RollbackFailure;
}
PatchResult Finish(PatchResult result, bool rollback) {
    if (rollback && !Rollback()) return RetainFailure(false);
    if (!Resume()) return RetainFailure(true);
    journal.thread_count = 0;
    return result;
}
} 

PatchOperationOutcome ApplyLocalPatchesOutcome(const CodePatch* patches, std::size_t count,
    bool install, std::uint64_t operation_id) {
    if (!TryAcquireSRWLockExclusive(&lock)) {
        
        return { PatchResult::ThreadFailure, false, LocalPatchRecoveryRequired(), operation_id };
    }
    if (journal.recovery) {
        const PatchOperationOutcome outcome{ PatchResult::RollbackFailure, false, true, operation_id };
        ReleaseSRWLockExclusive(&lock);
        return outcome;
    }
    journal.thread_count = 0; journal.patch_count = 0; journal.committed = false;
    InterlockedExchange(&last_committed, 0);
#if defined(BS_LOCAL_PATCH_TESTING)
    forward_attempt = 0;
    resume_attempt = 0;
#endif
    PatchResult result = PatchResult::Invalid;
    if (Validate(patches, count, install)) {
        if (!Freeze()) result = Finish(PatchResult::ThreadFailure, false);
        else if (!RecheckInventory()) result = Finish(PatchResult::ThreadFailure, false);
        else if (!BytesMatch(true)) result = Finish(PatchResult::Conflict, false);
        else if (!MapContexts(install)) result = Finish(PatchResult::Conflict, false);
        else {
            bool okay = true;
            for (std::size_t i = 0; i < journal.thread_count; ++i) {
                auto& thread = journal.threads[i];
                if (thread.destination == thread.original.Rip) continue;
                CONTEXT context = thread.original; context.Rip = thread.destination;
                
                thread.moved = true;
                if (!SetThreadContext(thread.handle, &context)) { okay = false; break; }
            }
            if (okay && !RecheckInventory()) okay = false;
            for (std::size_t i = 0; okay && i < journal.patch_count; ++i) okay = Write(journal.patches[i], false);
            if (okay) okay = BytesMatch(false);
            if (!okay) result = Finish(PatchResult::WriteFailure, true);
            else {
                journal.committed = true; InterlockedExchange(&last_committed, 1);
                result = Finish(PatchResult::Ok, false);
            }
        }
    }
    const PatchOperationOutcome outcome{ result, journal.committed, journal.recovery, operation_id };
    ReleaseSRWLockExclusive(&lock);
    return outcome;
}
PatchResult ApplyLocalPatches(const CodePatch* patches, std::size_t count, bool install) {
    return ApplyLocalPatchesOutcome(patches, count, install, 0).result;
}

PatchResult RecoverLocalPatchTransaction() {
    if (!TryAcquireSRWLockExclusive(&lock)) return PatchResult::ThreadFailure;
    PatchResult result = PatchResult::Ok;
    if (journal.recovery) {
        if (!journal.resume_only && (!RecheckInventory() || !Rollback())) result = PatchResult::RollbackFailure;
        else if (!Resume()) { journal.resume_only = true; result = PatchResult::RollbackFailure; }
        else {
            journal.recovery = false; journal.thread_count = 0;
            InterlockedExchange(&pending_recovery, 0);
        }
    }
    ReleaseSRWLockExclusive(&lock); return result;
}
bool LocalPatchRecoveryRequired() { return InterlockedCompareExchange(&pending_recovery, 0, 0) != 0; }
bool LocalPatchLastOperationCommitted() { return InterlockedCompareExchange(&last_committed, 0, 0) != 0; }
#if defined(BS_LOCAL_PATCH_TESTING)
void SetLocalPatchTestFaults(unsigned forward_write_attempt, bool fail_one_rollback) {
    
    fail_forward = forward_write_attempt; fail_rollback = fail_one_rollback;
}
void SetLocalPatchTestResumeFault(unsigned own_resume_attempt) {
    fail_resume = own_resume_attempt;
}
bool TryAcquireLocalPatchTestLock() { return TryAcquireSRWLockExclusive(&lock) != FALSE; }
void ReleaseLocalPatchTestLock() { ReleaseSRWLockExclusive(&lock); }
#endif
} 
