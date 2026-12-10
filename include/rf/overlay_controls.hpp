#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
namespace rf {
inline std::uint32_t PremultipliedTextPixel(std::uint32_t rgb,std::uint32_t color,std::uint8_t opacity) noexcept {
    const auto channel=[&](unsigned shift){return (color>>shift)&255u;};
    
    const auto coverage=(std::max)({rgb&255u,(rgb>>8)&255u,(rgb>>16)&255u});
    const unsigned alpha=coverage*opacity/255u;
    return (channel(0)*alpha/255u)|((channel(8)*alpha/255u)<<8)|((channel(16)*alpha/255u)<<16)|(alpha<<24);
}
}
