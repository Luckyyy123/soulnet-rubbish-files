#define BS_BUILD_DLL
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/game.h"
#include <cstdint>
#include <cstring>
#include <iostream>
#include <iterator>
#include <algorithm>
#include <stdexcept>

#ifndef BS_GAME_TESTING
#error This isolated test requires BS_GAME_TESTING and must not enter the runtime DLL.
#endif

namespace fixtures {


#include "../src/game_tables.inc"
}
namespace {
constexpr u32 image_size = 0x56F4000, timestamp = 0x639C4DDD, raw_rva = 0x19954F5;
constexpr u8 raw_original[]{ 0x48, 0x8B, 0xC8, 0x41, 0xFF, 0x52, 0x10 };
unsigned checks = 0;
void Check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}
struct SyntheticImage {
    u8* base = nullptr;
    SyntheticImage() {
        
        base = static_cast<u8*>(VirtualAlloc(nullptr, image_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!base) throw std::runtime_error("synthetic image allocation failed");
        IMAGE_DOS_HEADER dos{};
        dos.e_magic = IMAGE_DOS_SIGNATURE; dos.e_lfanew = 0x100;
        std::memcpy(base, &dos, sizeof(dos));
        IMAGE_NT_HEADERS64 nt{};
        nt.Signature = IMAGE_NT_SIGNATURE;
        nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
        nt.FileHeader.TimeDateStamp = timestamp;
        nt.FileHeader.SizeOfOptionalHeader = sizeof(nt.OptionalHeader);
        nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
        nt.OptionalHeader.SizeOfImage = image_size;
        std::memcpy(base + dos.e_lfanew, &nt, sizeof(nt));
        for (const auto& probe : fixtures::game_probes) {
            if (probe.rva > image_size || probe.size > image_size - probe.rva)
                throw std::runtime_error("fixed probe exceeds synthetic image");
            std::memcpy(base + probe.rva, probe.bytes, probe.size);
        }
        std::memcpy(base + raw_rva, raw_original, sizeof(raw_original));
    }
    ~SyntheticImage() {
        
        
        BsGameTestUseImage(nullptr);
        if (base) VirtualFree(base, 0, MEM_RELEASE);
    }
    SyntheticImage(const SyntheticImage&) = delete;
    SyntheticImage& operator=(const SyntheticImage&) = delete;
};
std::uint64_t Fingerprint(const SyntheticImage& image) {
    std::uint64_t hash = 14695981039346656037ull;
    for (u32 i = 0; i < image_size; ++i) {
        hash ^= image.base[i]; hash *= 1099511628211ull;
    }
    return hash;
}
BsGameReport Probe(int expected_result) {
    BsGameReport report;
    std::memset(&report, 0xCC, sizeof(report));
    report.size = sizeof(report);
    Check(BsGameProbe(&report) == expected_result, "native probe return value");
    Check(report.size == sizeof(report) && report.version == 1, "native probe replaces report header");
    Check(report.enabled == 0 && report.hook_count == 0 && report.live_validated == 0,
        "probe never claims running hooks or live validation");
    Check(report.seen == 0 && report.dropped == 0 && report.modified == 0 && report.unavailable == 0 &&
        report.ingress_seen == 0 && report.ingress_dropped == 0,
        "native no-runtime report clears every sentinel counter");
    return report;
}
void RefusedInstallOnly(SyntheticImage& image, u32 known_bad_rva,
    const u8* original, u32 length) {
    
    
    
    Check(std::memcmp(image.base + known_bad_rva, original, length) != 0,
        "install test guard requires a preexisting synthetic mismatch");
    const auto refused = Probe(0);
    Check(refused.failed_rva == known_bad_rva, "native refusal identifies exact synthetic conflict RVA");
    const auto before = Fingerprint(image);
    Check(BsGameInstall() == 0, "actual native install refuses before preparation");
    Check(Fingerprint(image) == before, "refused install leaves entire synthetic image unchanged");
    Check(BsGameExtensions() == nullptr, "refusal creates no extension runtime");
    Check(BsGameTestUseImage(image.base) == 1, "refusal leaves adapter unprepared");
    const auto after = Probe(0);
    Check(after.state == BS_GAME_CONFLICT && after.failed_rva == known_bad_rva,
        "native refusal reports conflict state and RVA");
}
}

int main() {
    try {
        SyntheticImage image;
        Check(BsGameTestUseImage(image.base) == 1, "select current-process synthetic image");
        MEMORY_BASIC_INFORMATION info{};
        Check(VirtualQuery(image.base, &info, sizeof(info)) == sizeof(info) && info.Protect == PAGE_READWRITE,
            "synthetic image remains nonexecutable data");
        Check(BsGameProbe(nullptr) == 0, "native probe rejects null output");
        BsGameReport invalid{};
        invalid.size = sizeof(invalid) - 1;
        Check(BsGameProbe(&invalid) == 0, "native probe rejects unsupported report size");
        auto report = Probe(1); 
        Check(report.state == BS_GAME_COLD && report.failed_rva == 0 && report.system_error == 0 &&
            report.game_base == reinterpret_cast<u64>(image.base), "matching synthetic probe returns cold state");

        const auto& consume = fixtures::game_probes[0];
        image.base[consume.rva] ^= 1; 
        RefusedInstallOnly(image, consume.rva, consume.bytes, consume.size);
        std::memcpy(image.base + consume.rva, consume.bytes, consume.size);
        report = Probe(1); 
        Check(report.failed_rva == 0 && report.state == BS_GAME_CONFLICT,
            "matching probe clears RVA without claiming installation or changing prior state");

        image.base[raw_rva + 3] ^= 1;
        RefusedInstallOnly(image, raw_rva, raw_original, sizeof(raw_original));
        std::memcpy(image.base + raw_rva, raw_original, sizeof(raw_original));
        report = Probe(1);
        Check(report.failed_rva == 0, "restored raw test data clears previous native RVA");
        const auto selected=std::find_if(std::begin(fixtures::game_probes),std::end(fixtures::game_probes),
            [](const auto& item){return std::strcmp(item.name,"raw_caller_session")==0;});
        Check(selected!=std::end(fixtures::game_probes),"caller-session probe exists by name");
        const auto& caller=*selected;
        Check(std::strcmp(caller.name,"raw_caller_session")==0, "caller-session provenance probe is present");
        image.base[caller.rva] ^= 1;
        RefusedInstallOnly(image, caller.rva, caller.bytes, caller.size);
        std::memcpy(image.base+caller.rva,caller.bytes,caller.size);
        report=Probe(1);
        Check(report.failed_rva==0, "restored caller-session setup clears refusal");
        for(const auto& probe:fixtures::game_probes)if(std::strncmp(probe.name,"ct_",3)==0) {
            image.base[probe.rva]^=1;
            RefusedInstallOnly(image,probe.rva,probe.bytes,probe.size);
            std::memcpy(image.base+probe.rva,probe.bytes,probe.size);
            report=Probe(1);Check(report.failed_rva==0,"restored supplemental signature clears refusal");
        }
        const auto before_stop = Fingerprint(image);
        Check(BsGameStop() == 1, "actual native never-installed stop succeeds");
        Check(Fingerprint(image) == before_stop, "never-installed stop leaves synthetic data unchanged");
        report = Probe(1);
        Check(report.state == BS_GAME_STOPPED && report.failed_rva == 0, "actual native empty stop reports stopped");
        Check(BsGameStop() == 1 && BsGameExtensions() == nullptr, "repeat empty stop remains without runtime");
        Check(VirtualQuery(image.base, &info, sizeof(info)) == sizeof(info) && info.Protect == PAGE_READWRITE,
            "native refusal and empty stop never publish executable fixture memory");
        std::cout << "{\"suite\":\"native_probe\",\"result\":\"PASS\",\"checks\":" << checks
            << ",\"synthetic_current_process_only\":true,\"game_accessed\":false,"
            << "\"native_entrypoints_executed\":true,\"native_patch_transactions_executed\":false,"
            << "\"prepare_executed\":false,\"successful_install_attempted\":false,\"live_validated\":false}\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "{\"suite\":\"native_probe\",\"result\":\"FAIL\",\"checks\":" << checks
            << "}: " << e.what() << '\n';
        return 1;
    }
}
