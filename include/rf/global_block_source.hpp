#pragma once
#include <cstdint>
namespace rf {

struct GlobalBlockSourceStatus {
    std::uint32_t state=0,error=0;
    std::uint64_t entries=0,bytes=0,revision=0;
};
inline bool CopyGlobalBlockMatch(std::uint64_t, bool& matched) noexcept {
    matched=false;
    return false;
}
inline GlobalBlockSourceStatus ReadGlobalBlockSourceStatus() noexcept { return {}; }
} 
