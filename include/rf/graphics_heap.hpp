#pragma once
#include <Windows.h>
#include <cstring>
#include <cwchar>

namespace rf::graphics {



inline void ConfigureSystemSharedHeap() noexcept {
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return;
    const wchar_t* slash = std::wcsrchr(path, L'\\');
    if (_wcsicmp(slash ? slash + 1 : path, L"DarkSoulsIII.exe") != 0) return;

    auto* base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    if (!base) return;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x1000) return;
    constexpr DWORD supportedGameStamp = 0x639c4ddd;
    constexpr DWORD supportedGameImageSize = 0x56f4000;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt->FileHeader.TimeDateStamp != supportedGameStamp ||
        nt->OptionalHeader.SizeOfImage != supportedGameImageSize) return;

    constexpr wchar_t name[] = L"GFX_SystemShared";
    constexpr auto nameRva = 0x29a4100;
    constexpr auto nameTableEntry = 0x465d0f8;
    constexpr auto pcBudgetEntry = 0x465d188;
    const void* mappedName{};
    std::memcpy(&mappedName, base + nameTableEntry, sizeof(mappedName));
    if (mappedName != base + nameRva || std::memcmp(mappedName, name, sizeof(name)) != 0) return;

    auto* budget = reinterpret_cast<volatile LONG64*>(base + pcBudgetEntry);
    MEMORY_BASIC_INFORMATION page{};
    if (!VirtualQuery(base + pcBudgetEntry, &page, sizeof(page)) ||
        page.AllocationBase != base || page.State != MEM_COMMIT ||
        (page.Protect != PAGE_READWRITE && page.Protect != PAGE_WRITECOPY)) return;
    constexpr LONG64 MiB = 1024 * 1024;
    InterlockedCompareExchange64(budget, 4 * MiB, MiB);
}
}
