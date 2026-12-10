#pragma once
#include <cstddef>
#include <cstdint>

namespace rf {

inline constexpr std::size_t LocalPatchCapacity = 32;
struct CodePatch {
    unsigned char* site;
    const unsigned char* original;
    const unsigned char* replacement;
    std::size_t length;
    unsigned char* trampoline;
    const unsigned char* boundaries;
    std::size_t boundary_count;
    bool raw_call;
};
enum class PatchResult { Ok, Conflict, Invalid, ThreadFailure, WriteFailure, RollbackFailure };
struct PatchOperationOutcome {
    PatchResult result;
    bool committed, recovery_pending;
    std::uint64_t operation_id;
};









PatchResult ApplyLocalPatches(const CodePatch*, std::size_t count, bool install);






PatchOperationOutcome ApplyLocalPatchesOutcome(const CodePatch*, std::size_t count,
    bool install, std::uint64_t operation_id);




PatchResult RecoverLocalPatchTransaction();
bool LocalPatchRecoveryRequired();



bool LocalPatchLastOperationCommitted();

#if defined(BS_LOCAL_PATCH_TESTING)


void SetLocalPatchTestFaults(unsigned forward_write_attempt, bool fail_one_rollback);
void SetLocalPatchTestResumeFault(unsigned own_resume_attempt);


bool TryAcquireLocalPatchTestLock();
void ReleaseLocalPatchTestLock();
#endif
} 
