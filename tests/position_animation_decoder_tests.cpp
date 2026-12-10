#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "rf/position_animation_decoder.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
using Bytes = std::vector<std::uint8_t>;
using namespace rf::wire;
unsigned checks{};
void Check(bool value) { ++checks; if (!value) { std::fprintf(stderr, "check %u failed\n", checks); std::abort(); } }
void U16(Bytes& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value));
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
}
void U32(Bytes& bytes, std::uint32_t value) {
    U16(bytes, static_cast<std::uint16_t>(value));
    U16(bytes, static_cast<std::uint16_t>(value >> 16));
}
void Variables(Bytes& bytes, std::uint8_t mask, std::uint8_t count) {
    bytes.push_back(mask);
    constexpr std::size_t widths[]{1,2,4,4,16};
    for (unsigned field = 0; field < 5; ++field) if ((mask & (1u << field)) != 0) {
        bytes.push_back(count);
        for (unsigned i = 0; i < count; ++i) {
            bytes.insert(bytes.end(), widths[field], static_cast<std::uint8_t>(i));
            U16(bytes, static_cast<std::uint16_t>(i));
        }
    }
}
void Branch(Bytes& bytes, bool second, std::uint8_t mask) {
    bytes.push_back(mask);
    if ((mask & 1u) != 0) {
        U32(bytes, second ? 0x80000000u : 0x7fc01234u);
        U32(bytes, second ? 0x7f800000u : 0x00000000u);
        U32(bytes, second ? 0xff800000u : 0x3f800000u);
        bytes.insert(bytes.end(), second ? 16u : 4u, 0);
    }
    if ((mask & 2u) != 0) {
        bytes.insert(bytes.end(), 8, 0);
        U16(bytes, second ? 0xabcd : 0x1234);
        U16(bytes, second ? 0xef01 : 0x5678);
        bytes.insert(bytes.end(), 8, 0);
    }
}
Bytes Position(std::uint16_t mask, std::uint8_t selector, std::uint8_t inner = 3,
               std::uint8_t vector_count = 0, std::uint8_t table_count = 1) {
    Bytes bytes;
    U16(bytes, mask);
    if ((mask & 1u) != 0) { bytes.push_back(vector_count); for (unsigned i=0;i<vector_count;++i) U32(bytes, i); }
    if ((mask & 2u) != 0) Variables(bytes, 31, table_count);
    if ((mask & 4u) != 0) Branch(bytes, false, inner);
    if ((mask & 8u) != 0) Branch(bytes, true, inner);
    if ((mask & 16u) != 0) { bytes.push_back(inner); if ((inner&1u)!=0) bytes.insert(bytes.end(),16,0); if ((inner&2u)!=0) U32(bytes,0); }
    if ((mask & 32u) != 0) bytes.push_back(0);
    if ((mask & 64u) != 0) bytes.push_back(selector);
    if ((mask & 128u) != 0) bytes.push_back(0);
    if ((mask & 256u) != 0) bytes.push_back(0);
    if ((mask & 512u) != 0) U32(bytes,0);
    bytes.insert(bytes.end(),8,0xa5);
    return bytes;
}
Bytes Animation(std::uint8_t mask, std::uint8_t count, std::uint8_t table_mask = 31,
                std::uint8_t table_count = 1) {
    Bytes bytes{mask};
    if ((mask & 1u) != 0) { bytes.push_back(count); for (unsigned i=0;i<count;++i) U32(bytes,0xbeef0100u+i); }
    if ((mask & 2u) != 0) Variables(bytes,table_mask,table_count);
    if ((mask & 4u) != 0) bytes.push_back(0);
    if ((mask & 8u) != 0) bytes.push_back(0);
    if ((mask & 16u) != 0) U32(bytes,0);
    return bytes;
}
void TestPositionMasks() {
    for (unsigned mask=0;mask<1024;++mask) for (std::uint8_t selector : {std::uint8_t{0},std::uint8_t{255}}) {
        auto bytes=Position(static_cast<std::uint16_t>(mask),selector);
        PositionPacket packet{};
        Check(DecodePosition(bytes.data(),bytes.size(),packet)==DecodeStatus::Complete);
        const bool second=(mask&64u)!=0 && selector!=0;
        const bool present=(mask&(second ? 8u : 4u))!=0;
        Check(PositionAllowed(packet)==!present); 
        Check(packet.value.xyz_bits[0]==(present ? (second ? 0x80000000u : 0x7fc01234u) : 0u));
        Check(packet.value.state_a==(present ? (second ? 0xabcdu : 0x1234u) : 1u));
        Check(packet.value.state_b==(present ? (second ? 0xef01u : 0x5678u) : 0u));
    }
    for (std::uint8_t inner : {std::uint8_t{0},std::uint8_t{1},std::uint8_t{2},std::uint8_t{255}}) {
        auto bytes=Position(0xffff,255,inner,0,255); PositionPacket packet{};
        Check(DecodePosition(bytes.data(),bytes.size(),packet)==DecodeStatus::Complete);
        Check(packet.value.xyz_bits[0]==((inner&1u)!=0 ? 0x80000000u : 0u));
        Check(packet.value.state_a==((inner&2u)!=0 ? 0xabcdu : 1u));
    }
    auto vector=Position(1,0,0,1); PositionPacket packet{};
    Check(DecodePosition(vector.data(),vector.size(),packet)==DecodeStatus::Complete);
    Check(!PositionAllowed(packet));
    Check(DecodePosition(nullptr,0,packet)==DecodeStatus::Malformed);
    Check(DecodePosition(nullptr,1,packet)==DecodeStatus::Malformed);
}
void TestExtendedPositionScalar() {
    for(const auto bits : {0u,0x80000000u,0x3f800000u,0x7f7fffffu,0x7f800000u,0xff800000u,0x7fc00001u}) {
        Bytes bytes;
        U16(bytes,0x10);
        bytes.push_back(1);
        U32(bytes,0x7fc00000u); 
        U32(bytes,bits);
        U32(bytes,0xffffffffu);
        U32(bytes,0);
        bytes.insert(bytes.end(),8,0);
        PositionPacket packet{};
        Check(DecodePosition(bytes.data(),bytes.size(),packet)==DecodeStatus::Complete);
        Check(packet.extended_scalar_bits==bits);
        Check(PositionAllowed(packet)==((bits&0x7f800000u)!=0x7f800000u));
    }
}
void TestAnimationMasks() {
    for (unsigned mask=0;mask<256;++mask) for (std::uint8_t count : {std::uint8_t{0},std::uint8_t{1},std::uint8_t{7},std::uint8_t{255}}) {
        auto bytes=Animation(static_cast<std::uint8_t>(mask),count); AnimationPacket packet{};
        Check(DecodeAnimation(bytes.data(),bytes.size(),packet)==DecodeStatus::Complete);
        const unsigned expected=(mask&1u)!=0 ? count : 0;
        Check(packet.count==expected);
        Check(AnimationAllowed(packet)==(expected!=0));
        if (expected!=0) Check(packet.values[expected-1]==0xbeef0100u+expected-1);
    }
    for (unsigned mask=0;mask<256;++mask) {
        auto bytes=Animation(31,255,static_cast<std::uint8_t>(mask),255); AnimationPacket packet{};
        Check(DecodeAnimation(bytes.data(),bytes.size(),packet)==DecodeStatus::Complete);
        Check(packet.count==255);
    }
    AnimationPacket packet{};
    Check(DecodeAnimation(nullptr,0,packet)==DecodeStatus::Malformed);
    Check(DecodeAnimation(nullptr,1,packet)==DecodeStatus::Malformed);
}
void GuardedPrefixes(const Bytes& bytes, bool position) {
    SYSTEM_INFO info{}; GetSystemInfo(&info);
    const auto page=static_cast<std::size_t>(info.dwPageSize);
    const auto readable=(bytes.size()+page-1)/page*page;
    auto* memory=static_cast<std::uint8_t*>(VirtualAlloc(nullptr,readable+page,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    Check(memory!=nullptr); DWORD old{};
    Check(VirtualProtect(memory+readable,page,PAGE_NOACCESS,&old)!=0);
    for (std::size_t size=0;size<=bytes.size();++size) {
        auto* input=memory+readable-size;
        if (size!=0) std::memcpy(input,bytes.data(),size);
        if (position) {
            PositionPacket output{};output.selector=93; output.value.xyz_bits[0]=12345;
            const auto status=DecodePosition(input,size,output);
            Check((status==DecodeStatus::Complete)==(size==bytes.size()));
            if (status==DecodeStatus::Malformed) Check(output.selector==93 && output.value.xyz_bits[0]==12345);
        } else {
            AnimationPacket output{};output.count=93;output.values[0]=12345;
            const auto status=DecodeAnimation(input,size,output);
            Check((status==DecodeStatus::Complete)==(size==bytes.size()));
            if (status==DecodeStatus::Malformed) Check(output.count==93 && output.values[0]==12345);
        }
    }
    Check(VirtualFree(memory,0,MEM_RELEASE)!=0);
}
} 
int main() {
    TestPositionMasks();TestExtendedPositionScalar();TestAnimationMasks();
    GuardedPrefixes(Position(1023,255),true);
    GuardedPrefixes(Animation(31,7),false);
    GuardedPrefixes(Animation(31,255,31,255),false);
    std::printf("{\"suite\":\"position_animation_decoder\",\"result\":\"PASS\",\"assertions\":%u,\"own_code_only\":true,\"guard_page\":true,\"live_game\":false,\"original_binary_executed\":false}\n",checks);
}
