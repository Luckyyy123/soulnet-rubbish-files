#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
using u8 = unsigned char;
using u32 = unsigned int;
namespace fixed_data {
#include "../src/game_tables.inc"
}
namespace {
constexpr std::size_t Page = 4096, StackSize = Page * 4;
constexpr u32 offsets[]{0,5,9,12,17,22,26,30,40,45,50,60,62,63,67};
unsigned checks = 0, cases = 0, call_frames = 0;
u8* code = nullptr;
u8* stack = nullptr;
DWORD64 entry_rsp = 0, return_site = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL raw_unwind %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
bool InStack(DWORD64 address, std::size_t size) {
    const auto low = reinterpret_cast<DWORD64>(stack);
    return address >= low && size <= StackSize && address - low <= StackSize - size;
}
template<class T> void Store(DWORD64 address, T value) {
    CHECK(InStack(address, sizeof(value)));
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(value));
}
template<class T> T Load(DWORD64 address) {
    CHECK(InStack(address, sizeof(T))); T value{};
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value)); return value;
}
bool Unwind(DWORD64 pc, PRUNTIME_FUNCTION table, CONTEXT* context, DWORD* exception) {
    PVOID data = nullptr; DWORD64 establisher = 0; KNONVOLATILE_CONTEXT_POINTERS pointers{};
    __try {
        const auto handler = RtlVirtualUnwind(UNW_FLAG_NHANDLER, reinterpret_cast<DWORD64>(code), pc,
            table, context, &data, &establisher, &pointers);
        if (handler || !InStack(establisher, 8)) return false;
        for (const auto* pointer : pointers.IntegerContext) if (pointer) return false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *exception = GetExceptionCode(); return false;
    }
}
CONTEXT Caller() {
    CONTEXT c{}; c.ContextFlags = CONTEXT_FULL;
    c.SegCs = 0x33; c.SegSs = 0x2B; c.EFlags = 0x202;
    c.Rbx = 0x1111222233334444ull; c.Rbp = 0x2222333344445555ull;
    c.Rsi = 0x3333444455556666ull; c.Rdi = 0x4444555566667777ull;
    c.R12 = 0x5555666677778888ull; c.R13 = 0x6666777788889999ull;
    c.R14 = 0x777788889999AAAAull; c.R15 = 0x88889999AAAABBBBull;
    M128A* const xmm[]{ &c.Xmm6, &c.Xmm7, &c.Xmm8, &c.Xmm9, &c.Xmm10,
        &c.Xmm11, &c.Xmm12, &c.Xmm13, &c.Xmm14, &c.Xmm15 };
    for (std::size_t i = 0; i < sizeof(xmm) / sizeof(xmm[0]); ++i) {
        xmm[i]->Low = 0x3333444455556666ull + i;
        xmm[i]->High = static_cast<LONGLONG>(0x5555666677778888ull + i);
    }
    c.Rax = entry_rsp + 0x100; c.Rdx = entry_rsp + 0x200;
    c.R8 = 512; c.R9 = entry_rsp + 0x300;
    c.Rsp = entry_rsp; return c;
}
bool SameNonvolatileXmm(const CONTEXT& a, const CONTEXT& b) {
    const M128A actual[]{a.Xmm6,a.Xmm7,a.Xmm8,a.Xmm9,a.Xmm10,a.Xmm11,a.Xmm12,a.Xmm13,a.Xmm14,a.Xmm15};
    const M128A expected[]{b.Xmm6,b.Xmm7,b.Xmm8,b.Xmm9,b.Xmm10,b.Xmm11,b.Xmm12,b.Xmm13,b.Xmm14,b.Xmm15};
    return std::memcmp(actual, expected, sizeof(actual)) == 0;
}
void Instruction(u32 offset, std::initializer_list<u8> bytes) {
    CHECK(offset <= 68 && bytes.size() <= 68 - offset);
    CHECK(std::memcmp(code + offset, bytes.begin(), bytes.size()) == 0);
}
void CheckInstructionStream() {
    
    
    Instruction(0, {0x48,0x83,0x04,0x24,0x02});
    Instruction(5, {0x48,0x83,0xEC,0x48});
    Instruction(9, {0x48,0x8B,0xC8});
    Instruction(12, {0x48,0x8B,0x44,0x24,0x70});
    Instruction(17, {0x48,0x89,0x44,0x24,0x20});
    Instruction(22, {0x8B,0x44,0x24,0x78});
    Instruction(26, {0x89,0x44,0x24,0x28});
    Instruction(30, {0x48,0xB8});
    Instruction(40, {0x48,0x89,0x44,0x24,0x30});
    Instruction(45, {0x48,0x89,0x7C,0x24,0x38});
    Instruction(50, {0x48,0xB8});
    Instruction(60, {0xFF,0xD0});
    Instruction(62, {0x90});
    Instruction(63, {0x48,0x83,0xC4,0x48});
    Instruction(67, {0xC3});
    DWORD64 context_immediate = 0, worker_immediate = 0;
    std::memcpy(&context_immediate, code + fixed_data::raw_context_offset, 8);
    std::memcpy(&worker_immediate, code + fixed_data::raw_worker_offset, 8);
    CHECK(context_immediate == 2 && worker_immediate == 1);
}
void CallFrame(const CONTEXT& c) {
    CHECK(c.Rsp == entry_rsp - 0x48 && (c.Rsp & 15) == 0);
    CHECK(InStack(c.Rsp, 0x48)); 
    CHECK(c.Rcx == entry_rsp + 0x100 && c.Rdx == entry_rsp + 0x200 && c.R8 == 512 && c.R9 == entry_rsp + 0x300);
    CHECK(Load<DWORD64>(c.Rsp + 0x20) == entry_rsp + 0x400);
    CHECK(Load<u32>(c.Rsp + 0x28) == 0x13579BDFu);
    CHECK(Load<DWORD64>(c.Rsp + 0x30) == 2); 
    CHECK(Load<DWORD64>(c.Rsp + 0x38) == c.Rdi); 
    const auto worker_entry_rsp = c.Rsp - 8;
    CHECK((worker_entry_rsp & 15) == 8);
    CHECK(Load<DWORD64>(worker_entry_rsp + 0x28) == entry_rsp + 0x400 &&
        Load<u32>(worker_entry_rsp + 0x30) == 0x13579BDFu && Load<DWORD64>(worker_entry_rsp + 0x38) == 2);
    CHECK(Load<DWORD64>(worker_entry_rsp + 0x40) == c.Rdi);
    ++call_frames;
}
void Model(CONTEXT& c, u32 at) {
    
    
    
    switch (at) {
    case 0: Store<DWORD64>(c.Rsp, Load<DWORD64>(c.Rsp) + 2); break;
    case 5: c.Rsp -= 0x48; CHECK(InStack(c.Rsp, 0x48)); break;
    case 9: c.Rcx = c.Rax; break;
    case 12: c.Rax = Load<DWORD64>(c.Rsp + 0x70); break;
    case 17: Store<DWORD64>(c.Rsp + 0x20, c.Rax); break;
    case 22: c.Rax = Load<u32>(c.Rsp + 0x78); break;
    case 26: Store<u32>(c.Rsp + 0x28, static_cast<u32>(c.Rax)); break;
    case 30: c.Rax = 2; break;
    case 40: Store<DWORD64>(c.Rsp + 0x30, c.Rax); break;
    case 45: Store<DWORD64>(c.Rsp + 0x38, c.Rdi); break;
    case 50: c.Rax = 1; break;
    case 60:
        CallFrame(c);
        Store<DWORD64>(c.Rsp - 8, reinterpret_cast<DWORD64>(code + 62));
        
        c.Rax = 0x87654321u;
        break;
    case 62: break;
    case 63: c.Rsp += 0x48; break;
    default: CHECK(false);
    }
}
void Boundary(PRUNTIME_FUNCTION table, u32 offset) {
    std::memset(stack, 0xCD, StackSize);
    const auto caller = Caller(); CONTEXT current = caller;
    Store<DWORD64>(entry_rsp, return_site + 5);
    Store<DWORD64>(entry_rsp + 0x28, entry_rsp + 0x400);
    Store<DWORD64>(entry_rsp + 0x30, 0xFEDCBA9813579BDFull);
    for (unsigned i = 0; i + 1 < sizeof(offsets) / sizeof(offsets[0]); ++i)
        if (offsets[i + 1] <= offset) Model(current, offsets[i]);
    if (offset == 60) CallFrame(current);
    if (offset >= 62) CHECK(current.Rax == 0x87654321u);
    current.Rip = reinterpret_cast<DWORD64>(code + offset);
    DWORD64 found_base = 0;
    CHECK(RtlLookupFunctionEntry(current.Rip, &found_base, nullptr) == table);
    CHECK(found_base == reinterpret_cast<DWORD64>(code));
    DWORD exception = 0;
    CHECK(Unwind(current.Rip, table, &current, &exception) && exception == 0);
    CHECK(current.Rsp == entry_rsp + 8);
    CHECK(current.Rip == return_site + (offset >= 5 ? 7 : 5));
    CHECK(current.Rbx == caller.Rbx && current.Rbp == caller.Rbp && current.Rsi == caller.Rsi &&
        current.Rdi == caller.Rdi && current.R12 == caller.R12 && current.R13 == caller.R13 &&
        current.R14 == caller.R14 && current.R15 == caller.R15);
    CHECK(SameNonvolatileXmm(current, caller));
    ++cases;
}
}
int main() {
    code = static_cast<u8*>(VirtualAlloc(nullptr, Page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(code != nullptr);
    std::memcpy(code, fixed_data::raw_gateway, sizeof(fixed_data::raw_gateway));
    const auto* data = code + 68;
    auto* table = reinterpret_cast<PRUNTIME_FUNCTION>(code + fixed_data::raw_table_offset);
    CHECK(sizeof(fixed_data::raw_gateway) == 88 && fixed_data::raw_context_offset == 32 &&
        fixed_data::raw_worker_offset == 52 && fixed_data::raw_table_offset == 76);
    CHECK(table->BeginAddress == 0 && table->EndAddress == 68 && table->UnwindData == 68);
    CHECK(data[0] == 1 && data[1] == 9 && data[2] == 1 && data[3] == 0 && data[4] == 9 && data[5] == 0x82);
    CHECK(((data[5] >> 4) * 8 + 8) == 0x48 && (data[5] & 15) == 2);
    CheckInstructionStream();
    auto* reservation = static_cast<u8*>(VirtualAlloc(nullptr, StackSize + Page * 2, MEM_RESERVE, PAGE_NOACCESS));
    CHECK(reservation != nullptr);
    stack = static_cast<u8*>(VirtualAlloc(reservation + Page, StackSize, MEM_COMMIT, PAGE_READWRITE));
    CHECK(stack == reservation + Page);
    entry_rsp = reinterpret_cast<DWORD64>(stack + Page * 2 + 8);
    return_site = reinterpret_cast<DWORD64>(code + 256);
    CHECK((entry_rsp & 15) == 8);
    CHECK(RtlAddFunctionTable(table, 1, reinterpret_cast<DWORD64>(code)));
    for (const auto offset : offsets) Boundary(table, offset);
    CHECK(cases == 15 && call_frames == 4);
    DWORD64 unused = 0;
    CHECK(RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(code + 68), &unused, nullptr) == nullptr);
    CHECK(RtlDeleteFunctionTable(table));
    MEMORY_BASIC_INFORMATION protection{};
    CHECK(VirtualQuery(code, &protection, sizeof(protection)) == sizeof(protection) && protection.Protect == PAGE_READWRITE);
    CHECK(VirtualFree(reservation, 0, MEM_RELEASE));
    CHECK(VirtualFree(code, 0, MEM_RELEASE));
    std::printf("{\"suite\":\"native_raw_unwind\",\"result\":\"PASS\",\"checks\":%u,\"boundary_cases\":%u,"
        "\"modeled_call_frames\":%u,\"virtual_unwind_executed\":true,\"code_data_executable\":false,"
        "\"generated_code_executed\":false,\"game_accessed\":false,"
        "\"raw_entry_frame_unwind_tested\":false,\"real_exception_chain_verified\":false,"
        "\"incoming_stack_alignment_assumed_abi\":true,\"live_validated\":false}\n", checks, cases, call_frames);
    return 0;
}
