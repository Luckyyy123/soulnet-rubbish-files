#pragma once





















#include <cstddef>
#include <cstdint>
#include <cstdlib>   
#include <new>       
#include <string>
#include <string_view>
#include <vector>

namespace rf {



inline constexpr std::size_t kGlobalBlockMaxBytes = 0x30e0;








constexpr std::uint64_t OriginalGlobalBlockReaderKey(std::uint64_t count) noexcept {
    return count + 0x96b9abf1ULL;
}












inline bool ParseOriginalGlobalBlockValues(std::string_view body,
                                           std::vector<std::uint32_t>& out) noexcept {
    
    if (body.size() > kGlobalBlockMaxBytes) return false;
    
    const std::size_t nul = body.find('\0');
    if (nul != std::string_view::npos) {
        body = body.substr(0, nul);
    }


    std::vector<std::uint32_t> temp;
    try {
        
        
        std::size_t pos = 0;
        while (pos < body.size()) {
            const std::size_t nl = body.find('\n', pos);
            const std::size_t end = (nl == std::string_view::npos) ? body.size() : nl;

            
            const std::string line(body.substr(pos, end - pos));

            
            const unsigned long long raw = std::strtoull(line.c_str(), nullptr, 16);
            temp.push_back(static_cast<std::uint32_t>(raw));

            if (nl == std::string_view::npos) {
                break;              
            }
            pos = nl + 1;           
        }

        
        
        const std::uint32_t enc_key =
            static_cast<std::uint32_t>(OriginalGlobalBlockReaderKey(temp.size()));
        for (std::uint32_t& v : temp) {
            v ^= enc_key;
        }
    } catch (...) {
        return false;               
    }

    
    out.swap(temp);
    return true;
}










inline bool MatchOriginalGlobalBlockValues(const std::vector<std::uint32_t>& encoded,
                                           std::uint64_t identity) noexcept {
    const std::uint64_t key = OriginalGlobalBlockReaderKey(encoded.size());
    for (const std::uint32_t v : encoded) {
        if ((static_cast<std::uint64_t>(v) ^ key) == identity) {
            return true;
        }
    }
    return false;
}

}  
