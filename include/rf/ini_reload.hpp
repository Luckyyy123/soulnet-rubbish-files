#pragma once
#include "rf/runtime_files.hpp"
#include <optional>

namespace rf {

class IniReload {
    struct Stamp {
        std::filesystem::file_time_type time;
        std::uintmax_t bytes;
        bool operator==(const Stamp& x) const noexcept {return time==x.time && bytes==x.bytes;}
    };
    std::filesystem::path dll_,ini_;
    std::optional<Stamp> accepted_,observed_,reported_;
    unsigned long long next_=0;
    std::optional<Stamp> stamp() const {
        std::error_code ec;
        auto time=std::filesystem::last_write_time(ini_,ec);
        if(ec)return {};
        auto size=std::filesystem::file_size(ini_,ec);
        if(ec || !size || size>ConfigDocument::max_file_bytes)return {};
        return Stamp{time,size};
    }
public:
    explicit IniReload(const std::filesystem::path& dll):dll_(dll),ini_(dll.parent_path()/L"垃圾软件"/L"垃圾文件.ini"),accepted_(stamp()) {}
    
    template<class Apply> void poll(unsigned long long now,RuntimeFiles& current,Apply apply) {
        if(now<next_)return;
        next_=now+1000;
        auto s=stamp();
        if(!s){observed_.reset();return;}
        if(s==accepted_)return;
        if(!(s==observed_)){observed_=s;return;}
        auto candidate=RuntimeFiles::Load(dll_);
        if(!(s==stamp())){observed_.reset();return;}
        auto& d=candidate.preferences.diagnostics;
        if(!candidate.loaded || d.read==d.missing || d.invalid || d.out_of_range || d.narrowed ||
           !apply(candidate)){
            if(!(s==reported_))current.Event("INI reload rejected or busy; previous settings retained.");
            reported_=s;return;
        }
        current=std::move(candidate);
        accepted_=s;reported_.reset();
        current.Event("INI reloaded.");
    }
};
}
