#pragma once
#include "rf/ui_snapshot.h"
namespace rf {

class UiSnapshotCache final {
public:
    const BsUiSnapshot* Select(const BsUiSnapshot* current,bool invalidated,u64 now) noexcept {
        if(invalidated){valid_=false;return nullptr;}
        if(current){value_=*current;last_=now;valid_=true;return &value_;}
        if(valid_ && now>=last_ && now-last_<=GraceMs)return &value_;
        valid_=false;return nullptr;
    }
    static constexpr u64 GraceMs=500;
private:
    BsUiSnapshot value_{};u64 last_=0;bool valid_=false;
};
}
