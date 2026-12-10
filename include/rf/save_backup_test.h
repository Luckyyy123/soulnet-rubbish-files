#pragma once
#ifndef BS_SAVE_BACKUP_TESTING
#error Save backup fault injection belongs only in the isolated test executable.
#endif
namespace rf {
enum class SaveBackupTestFault { None, WriteAfterFirstChunk, Flush, Commit };
void SetSaveBackupTestFault(SaveBackupTestFault) noexcept;
} 
