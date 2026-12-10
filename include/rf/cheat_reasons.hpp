#pragma once
#include "rf/cheat_reasons.h"
#include "rf/defense_kernel.h"
#include <cstdint>

namespace rf {
struct CheatReasonTrace { u64 reasons=0; unsigned light_detail=0; bool suspect_light=false; };
inline constexpr u64 CheatReasonMaskAll=(u64{1}<<BS_CHEAT_REASON_COUNT)-1;
inline constexpr u64 CheatReasonBit(BsCheatReason reason) noexcept {
    const auto index=static_cast<u32>(reason);
    return index<BS_CHEAT_REASON_COUNT?u64{1}<<index:0;
}



class CheatReasonScope final {
public:
    CheatReasonScope(ProfileState*,CheatReasonTrace*) noexcept;
    ~CheatReasonScope() noexcept;
    CheatReasonScope(const CheatReasonScope&)=delete;
    CheatReasonScope& operator=(const CheatReasonScope&)=delete;
private:
    ProfileState* profile_;
    CheatReasonTrace* trace_;
    CheatReasonScope* previous_;
    friend int InspectReportedHit(ConnectionState*,const u8*,u32,std::uintptr_t) noexcept;
    friend void MarkCheating(ProfileState&,BsCheatReason) noexcept;
};
void MarkCheating(ProfileState&,BsCheatReason) noexcept;
int InspectReportedHit(ConnectionState*,const u8*,u32,std::uintptr_t repository_slot=0) noexcept;



int InspectDefensePayloadExplained(ConnectionState*,u32,u8*,u32,
    const BsDefenseFacts*,CheatReasonTrace*) noexcept;
}
