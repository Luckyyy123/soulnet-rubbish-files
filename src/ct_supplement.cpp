#include "rf/ct_supplement.h"
#include <atomic>
namespace rf {
namespace {std::atomic<u32> successes{0};}

bool CtCopyAdmitted(bool active,const void* destination,const void* source,u64 count) noexcept {
    if(!active)return true;
    const auto d=reinterpret_cast<u64>(destination),s=reinterpret_cast<u64>(source);
    return count && d>=CtCopyMinimumAddress && s>=CtCopyMinimumAddress &&
           d<CtCopyAddressLimit && s<CtCopyAddressLimit;
}


bool CtLoopContinue(bool active,u8 available) noexcept {
    
    if(!active){successes.store(0,std::memory_order_relaxed);return available!=0;}
    
    if(!available)return false;
    auto previous=successes.load(std::memory_order_relaxed);
    for(;;) {
        const u32 next=previous==3?0:previous+1;
        if(successes.compare_exchange_weak(previous,next,std::memory_order_relaxed))return next!=0;
    }
}
void ResetCtLoop() noexcept {successes.store(0,std::memory_order_relaxed);}
}
