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
#include <initializer_list>

#ifndef BS_GAME_TESTING
#error This isolated test requires a current-process synthetic image.
#endif
#ifdef BS_GAME_CONTROL_TESTING
#error Actual preparation and registered unwind tables are required.
#endif

namespace fixture {
#include "../src/game_tables.inc"
}
namespace {
constexpr u32 ImageSize = 0x56F4000, Timestamp = 0x639C4DDD, RawRva = 0x19954F5;
constexpr u8 RawOriginal[]{0x48, 0x8B, 0xC8, 0x41, 0xFF, 0x52, 0x10};
constexpr std::size_t Page = 4096, StackBytes = Page * 4;
unsigned checks = 0, unwind_cases = 0;
u8* image = nullptr;
u8* stack = nullptr;
DWORD64 entry_rsp = 0;

[[noreturn]] void Fail(const char* expression) {
    constexpr char prefix[] = "FAIL native_unwind: ";
    DWORD written = 0;
    HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
    WriteFile(output, prefix, static_cast<DWORD>(sizeof(prefix) - 1), &written, nullptr);
    WriteFile(output, expression, static_cast<DWORD>(std::strlen(expression)), &written, nullptr);
    WriteFile(output, "\r\n", 2, &written, nullptr);
    TerminateProcess(GetCurrentProcess(), 1);
    for (;;) {}
}
#define CHECK(expression) do { ++checks; if (!(expression)) Fail(#expression); } while (0)


__declspec(noinline) void CallerReturnMarker() {}

bool InStack(DWORD64 address, std::size_t length) {
    const auto low = reinterpret_cast<DWORD64>(stack);
    return address >= low && length <= StackBytes && address - low <= StackBytes - length;
}
void Store(DWORD64 address, DWORD64 value) {
    CHECK(InStack(address, sizeof(value)));
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(value));
}
DWORD64 Load(DWORD64 address) {
    CHECK(InStack(address, sizeof(DWORD64)));
    DWORD64 value = 0;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value));
    return value;
}
void CreateFixtures() {
    image = static_cast<u8*>(VirtualAlloc(nullptr, ImageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(image != nullptr);
    IMAGE_DOS_HEADER dos{};
    dos.e_magic = IMAGE_DOS_SIGNATURE; dos.e_lfanew = 0x100;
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
    CHECK(FlushInstructionCache(GetCurrentProcess(), image, ImageSize));
    CHECK(BsGameTestUseImage(image) == 1);

    
    auto* reservation = static_cast<u8*>(VirtualAlloc(nullptr, StackBytes + Page * 2,
                                                     MEM_RESERVE, PAGE_NOACCESS));
    CHECK(reservation != nullptr);
    stack = static_cast<u8*>(VirtualAlloc(reservation + Page, StackBytes, MEM_COMMIT, PAGE_READWRITE));
    CHECK(stack == reservation + Page);
    entry_rsp = reinterpret_cast<DWORD64>(stack + Page * 2 + 8);
    CHECK((entry_rsp & 15) == 8 && InStack(entry_rsp - 256, 1024));
}

using XmmBank = std::array<M128A, 10>;
XmmBank NonvolatileXmm(const CONTEXT& context) {
    return {{context.Xmm6, context.Xmm7, context.Xmm8, context.Xmm9, context.Xmm10,
             context.Xmm11, context.Xmm12, context.Xmm13, context.Xmm14, context.Xmm15}};
}
CONTEXT CallerContext() {
    CONTEXT context{};
    context.ContextFlags = CONTEXT_FULL;
    context.SegCs = 0x33; context.SegSs = 0x2B; context.EFlags = 0x202;
    context.Rip = reinterpret_cast<DWORD64>(&CallerReturnMarker);
    context.Rsp = entry_rsp + 8;
    context.Rbx = 0x1111222233334444ull; context.Rbp = 0x2222333344445555ull;
    context.Rsi = 0x3333444455556666ull; context.Rdi = 0x4444555566667777ull;
    context.R12 = 0x5555666677778888ull; context.R13 = 0x6666777788889999ull;
    context.R14 = 0x777788889999AAAAull; context.R15 = 0x88889999AAAABBBBull;
    context.Rax = 0x12345678;
    context.Rcx = entry_rsp + 0x100; 
    Store(context.Rcx + 0x48, 0x1020304050607080ull);
    const std::array<M128A*, 10> xmm{{&context.Xmm6, &context.Xmm7, &context.Xmm8,
        &context.Xmm9, &context.Xmm10, &context.Xmm11, &context.Xmm12,
        &context.Xmm13, &context.Xmm14, &context.Xmm15}};
    for (std::size_t i = 0; i < xmm.size(); ++i) {
        xmm[i]->Low = 0x9000000000000000ull + i;
        xmm[i]->High = static_cast<LONGLONG>(0x6000000000000000ull + i);
    }
    return context;
}

bool Bytes(const u8* code, u32 length, std::initializer_list<u8> expected) {
    return length == expected.size() && std::memcmp(code, expected.begin(), length) == 0;
}
void Push(CONTEXT& context, DWORD64 value) {
    CHECK(InStack(context.Rsp, 8) && context.Rsp >= reinterpret_cast<DWORD64>(stack) + 8);
    context.Rsp -= 8;
    Store(context.Rsp, value);
}
void Allocate(CONTEXT& context, DWORD64 size) {
    CHECK(context.Rsp >= reinterpret_cast<DWORD64>(stack) + size);
    context.Rsp -= size;
    CHECK(InStack(context.Rsp, 8));
}
void ModelInstruction(CONTEXT& context, const u8* code, u32 length) {
    
    
    if (Bytes(code, length, {0x48,0x89,0x5C,0x24,0x08})) Store(context.Rsp + 8, context.Rbx);
    else if (Bytes(code, length, {0x48,0x89,0x6C,0x24,0x10})) Store(context.Rsp + 16, context.Rbp);
    else if (Bytes(code, length, {0x48,0x89,0x74,0x24,0x18})) Store(context.Rsp + 24, context.Rsi);
    else if (Bytes(code, length, {0x48,0x89,0x5C,0x24,0x18})) Store(context.Rsp + 24, context.Rbx);
    else if (Bytes(code, length, {0x48,0x89,0x6C,0x24,0x20})) Store(context.Rsp + 32, context.Rbp);
    else if (Bytes(code, length, {0x40,0x57}) || Bytes(code, length, {0x57})) Push(context, context.Rdi);
    else if (Bytes(code, length, {0x41,0x56})) Push(context, context.R14);
    else if (Bytes(code, length, {0x41,0x57})) Push(context, context.R15);
    else if (Bytes(code, length, {0x48,0x83,0xEC,0x30})) Allocate(context, 0x30);
    else if (Bytes(code, length, {0x48,0x83,0xEC,0x20})) Allocate(context, 0x20);
    else if (Bytes(code, length, {0x48,0x81,0xEC,0x90,0,0,0})) Allocate(context, 0x90);
    else if (Bytes(code, length, {0x48,0xC7,0x44,0x24,0x20,0xFE,0xFF,0xFF,0xFF}))
        Store(context.Rsp + 0x20, static_cast<DWORD64>(-2ll));
    else if (Bytes(code, length, {0x48,0x8B,0x41,0x48})) context.Rax = Load(context.Rcx + 0x48);
    else if (Bytes(code, length, {0x48,0x8B,0xC4})) context.Rax = context.Rsp;
    else Fail("unknown prologue instruction; model must be reviewed before running");
}

struct UnwindOutput {
    PVOID handler_data = nullptr;
    DWORD64 establisher_frame = 0;
    KNONVOLATILE_CONTEXT_POINTERS pointers{};
    PEXCEPTION_ROUTINE handler = nullptr;
    DWORD exception = 0;
};
bool UnwindGuarded(DWORD64 image_base, DWORD64 pc, PRUNTIME_FUNCTION table,
                   CONTEXT* context, UnwindOutput* output) {
    __try {
        output->handler = RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, pc, table,
            context, &output->handler_data, &output->establisher_frame, &output->pointers);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        output->exception = GetExceptionCode();
        return false;
    }
}
void CheckCaller(const CONTEXT& actual, const CONTEXT& caller) {
    CHECK(actual.Rip == caller.Rip && actual.Rsp == caller.Rsp && InStack(actual.Rsp, 8));
    CHECK(actual.Rbx == caller.Rbx && actual.Rbp == caller.Rbp && actual.Rsi == caller.Rsi && actual.Rdi == caller.Rdi);
    CHECK(actual.R12 == caller.R12 && actual.R13 == caller.R13 && actual.R14 == caller.R14 && actual.R15 == caller.R15);
    const auto actual_xmm = NonvolatileXmm(actual), caller_xmm = NonvolatileXmm(caller);
    CHECK(std::memcmp(actual_xmm.data(), caller_xmm.data(), sizeof(actual_xmm)) == 0);
}
void CheckFullSavePointers(std::size_t index, const KNONVOLATILE_CONTEXT_POINTERS& pointers) {
    const auto at = [](DWORD64 address) { return reinterpret_cast<PDWORD64>(address); };
    switch (index) {
    case 0:
        CHECK(pointers.Rbx == at(entry_rsp + 8) && pointers.Rbp == at(entry_rsp + 16) &&
              pointers.Rsi == at(entry_rsp + 24)); break;
    case 1: CHECK(pointers.Rdi == at(entry_rsp - 8)); break;
    case 2:
        CHECK(pointers.Rbx == at(entry_rsp + 24) && pointers.Rbp == at(entry_rsp + 32) &&
              pointers.R14 == at(entry_rsp - 8)); break;
    case 3: CHECK(pointers.Rbx == at(entry_rsp + 24) && pointers.Rdi == at(entry_rsp - 8)); break;
    case 4:
        CHECK(pointers.Rdi == at(entry_rsp - 8) && pointers.R14 == at(entry_rsp - 16) &&
              pointers.R15 == at(entry_rsp - 24)); break;
    default: Fail("unexpected hook model index");
    }
}
void TestBoundary(std::size_t hook_index, u8* trampoline, u32 offset) {
    const auto& hook = fixture::game_hooks[hook_index];
    std::memset(stack, 0xCD, StackBytes);
    const auto caller = CallerContext();
    Store(entry_rsp, caller.Rip);
    CONTEXT current = caller;
    current.Rsp = entry_rsp;
    for (u32 i = 0; i < hook.boundary_count; ++i) {
        const u32 begin = hook.boundaries[i];
        const u32 end = i + 1 < hook.boundary_count ? hook.boundaries[i + 1] : hook.size;
        CHECK(begin < end && end <= hook.size && end - begin <= 15);
        if (end <= offset) ModelInstruction(current, hook.original + begin, end - begin);
    }
    CHECK(InStack(current.Rsp, 8));
    current.Rip = reinterpret_cast<DWORD64>(trampoline + offset);
    DWORD64 registered_base = 0;
    auto* function = RtlLookupFunctionEntry(current.Rip, &registered_base, nullptr);
    CHECK(function == reinterpret_cast<PRUNTIME_FUNCTION>(trampoline + hook.table_offset));
    CHECK(registered_base == reinterpret_cast<DWORD64>(trampoline));
    CHECK(function->BeginAddress <= offset && offset < function->EndAddress);
    UnwindOutput output{};
    const bool success = UnwindGuarded(registered_base, current.Rip, function, &current, &output);
    if (!success) std::fprintf(stderr, "Windows unwind API raised 0x%08lX\n", output.exception);
    CHECK(success && output.exception == 0 && output.handler == nullptr);
    CHECK(InStack(output.establisher_frame, 8));
    for (const auto* pointer : output.pointers.IntegerContext)
        if (pointer) CHECK(InStack(reinterpret_cast<DWORD64>(pointer), sizeof(DWORD64)));
    CheckCaller(current, caller);
    if (offset == hook.size) CheckFullSavePointers(hook_index, output.pointers);
    ++unwind_cases;
}
u8* PreparedArena() {
    CHECK(image[RawRva] == 0xE8);
    std::int32_t relative = 0;
    std::memcpy(&relative, image + RawRva + 1, sizeof(relative));
    auto* raw = reinterpret_cast<u8*>(reinterpret_cast<std::intptr_t>(image + RawRva + 5) + relative);
    u32 cursor = 0;
    for (const auto& hook : fixture::game_hooks) cursor = (cursor + hook.image_size + 15) & ~15u;
    auto* arena = raw - cursor;
    MEMORY_BASIC_INFORMATION memory{};
    CHECK(VirtualQuery(raw, &memory, sizeof(memory)) == sizeof(memory));
    CHECK(memory.AllocationBase == arena && memory.Type == MEM_PRIVATE && memory.State == MEM_COMMIT &&
          memory.Protect == PAGE_EXECUTE_READ && memory.RegionSize == 0x10000);
    return arena;
}
void CheckReport(u32 state, u32 enabled, u32 hooks) {
    BsGameReport report{};
    report.size = sizeof(report);
    CHECK(BsGameProbe(&report) == 1);
    CHECK(report.state == state && report.enabled == enabled && report.hook_count == hooks && report.live_validated == 0);
    CHECK(report.seen == 0 && report.ingress_seen == 0);
}
} 

int main() {
    CreateFixtures();
    CHECK(BsGameInstall() == 1);
    CHECK(!rf::LocalPatchRecoveryRequired() && rf::LocalPatchLastOperationCommitted());
    CheckReport(BS_GAME_INSTALLED, 1, 32);
    auto* arena = PreparedArena();
    u32 cursor = 0;
    for (std::size_t i = 0; i < 5; ++i) {
        const auto& hook = fixture::game_hooks[i];
        CHECK(hook.boundary_count > 0 && hook.boundaries[0] == 0 && hook.size <= 64);
        CHECK(std::memcmp(arena + cursor, hook.original, hook.size) == 0);
        for (u32 boundary = 0; boundary < hook.boundary_count; ++boundary)
            TestBoundary(i, arena + cursor, hook.boundaries[boundary]);
        TestBoundary(i, arena + cursor, hook.size); 
        cursor = (cursor + hook.image_size + 15) & ~15u;
    }
    CHECK(unwind_cases == 24);
    CHECK(BsGameStop() == 1);
    CHECK(!rf::LocalPatchRecoveryRequired());
    CheckReport(BS_GAME_STOPPED, 0, 0);
    for (const auto& probe : fixture::game_probes) CHECK(std::memcmp(image + probe.rva, probe.bytes, probe.size) == 0);
    CHECK(std::memcmp(image + RawRva, RawOriginal, sizeof(RawOriginal)) == 0);
    
    
    std::printf("{\"suite\":\"native_unwind\",\"result\":\"PASS\",\"checks\":%u,"
        "\"trampolines\":5,\"modeled_boundary_states\":%u,\"stack_bytes\":%zu,"
        "\"windows_virtual_unwind_executed\":true,\"synthetic_code_executed\":false,"
        "\"game_accessed\":false,\"raw_gateway_unwind_tested\":false,"
        "\"real_exception_chain_verified\":false,\"live_validated\":false}\n", checks, unwind_cases, StackBytes);
    return 0;
}

