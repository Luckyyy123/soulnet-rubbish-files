#pragma once
#include "rf/original_global_block_values.hpp"

namespace rf {



inline bool ParseGlobalBlockIdentityValues(std::string_view body,
        std::vector<std::uint64_t>& out) noexcept {
    if(body.size()>kGlobalBlockMaxBytes)return false;
    const auto nul=body.find('\0');
    if(nul!=std::string_view::npos)body=body.substr(0,nul);
    std::vector<std::uint64_t> values;
    try {
        std::size_t pos=0;
        while(pos<body.size()) {
            const auto nl=body.find('\n',pos);
            const auto end=nl==std::string_view::npos?body.size():nl;
            const std::string line(body.substr(pos,end-pos));
            values.push_back(static_cast<std::uint64_t>(std::strtoull(line.c_str(),nullptr,16)));
            if(nl==std::string_view::npos)break;
            pos=nl+1;
        }
        const auto key=OriginalGlobalBlockReaderKey(values.size());
        for(auto& value:values)value^=key;
    } catch(...) {return false;}
    out.swap(values);
    return true;
}

inline bool MatchGlobalBlockIdentityValues(const std::vector<std::uint64_t>& values,
        std::uint64_t identity) noexcept {
    const auto key=OriginalGlobalBlockReaderKey(values.size());
    for(const auto value:values)if((value^key)==identity)return true;
    return false;
}
} 
