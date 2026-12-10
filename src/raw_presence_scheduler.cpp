#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/raw_presence_scheduler.hpp"
#include "rf/ct_supplement.h"
#include <atomic>
#include <limits>
namespace rf {
namespace {

RawPresenceScheduler scheduler;

std::atomic<u64> active_until{0};
bool Read(GuardedRead read,void* context,u64 base,u64 offset,void* out,u32 size) noexcept {
    if(!read || !base || offset>(std::numeric_limits<u64>::max)()-base)return false;
    const u64 address=base+offset;
    if(size>(std::numeric_limits<u64>::max)()-address)return false;
    return read(context,address,out,size)!=0;
}
PresenceState Sample(GuardedRead read,void* context,u64 base) noexcept {
    u64 world=0,table=0,self=0;
    if(!Read(read,context,base,SupplementWorldRva,&world,8))return PresenceState::Unavailable;
    
    if(!world)return PresenceState::Absent;
    if(!Read(read,context,world,0x40,&table,8))return PresenceState::Unavailable;
    if(!table)return PresenceState::Absent;
    if(!Read(read,context,table,0,&self,8))return PresenceState::Unavailable;
    if(!self)return PresenceState::Absent;
    bool unavailable=false;
    for(u64 i=1;i<=5;++i) {
        u64 actor=0,data=0;u32 hp=0;
        if(!Read(read,context,table,i*0x38,&actor,8)){unavailable=true;continue;}
        if(!actor)continue;
        if(!Read(read,context,actor,0x1fa0,&data,8) || !data ||
           !Read(read,context,data,0x18,&hp,4)){unavailable=true;continue;}
        
        
        u64 w=0,t=0,s=0,a=0,d=0;
        if(!Read(read,context,base,SupplementWorldRva,&w,8) || w!=world ||
           !Read(read,context,world,0x40,&t,8) || t!=table ||
           !Read(read,context,table,0,&s,8) || s!=self ||
           !Read(read,context,table,i*0x38,&a,8) || a!=actor ||
           !Read(read,context,actor,0x1fa0,&d,8) || d!=data)return PresenceState::Unavailable;
        return PresenceState::Present;
    }
    return unavailable?PresenceState::Unavailable:PresenceState::Absent;
}
}
PresenceState RawPresenceScheduler::Poll(u64 now,GuardedRead read,void* context,u64 base) noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if(sampled_ && base==base_ && now>=sampled_at_ && now-sampled_at_<SupplementPollMs)return state_;
    state_=Sample(read,context,base);base_=base;sampled_at_=now;sampled_=true;
    return state_;
}
bool RawPresenceScheduler::Active(u64 now) const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return sampled_ && state_==PresenceState::Present && now>=sampled_at_ && now-sampled_at_<SupplementFreshMs;
}
void RawPresenceScheduler::Reset() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    sampled_=false;state_=PresenceState::Unavailable;base_=0;sampled_at_=0;
}

void PollRawSupplement(GuardedRead read,void* context,u64 base) noexcept {
    const auto now=GetTickCount64();
    const bool was=active_until.load(std::memory_order_acquire)>now;
    const bool present=scheduler.Poll(now,read,context,base)==PresenceState::Present;
    if(was!=present)ResetCtLoop();
    active_until.store(present?now+SupplementFreshMs:0,std::memory_order_release);
}
bool RawSupplementActive() noexcept {return active_until.load(std::memory_order_acquire)>GetTickCount64();}
void ResetRawSupplement() noexcept {active_until.store(0,std::memory_order_release);ResetCtLoop();scheduler.Reset();}
}
