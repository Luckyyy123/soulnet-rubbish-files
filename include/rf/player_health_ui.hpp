#pragma once
#include <array>
#include <cstdint>
namespace rf::health_ui {
struct Player {
    std::uint32_t slot=0,covenant=0,level=0;
    int hp=0,max_hp=0;
    bool covenant_known=false;
    std::array<wchar_t,18> name{};
};
struct Snapshot {std::uint32_t count=0;std::array<Player,5> players{};};
struct Report {std::uint32_t installed=0,error=0;};
inline const wchar_t* CovenantName(std::uint32_t value) noexcept {
    static const wchar_t* const names[]={L"无誓约",L"暗月之剑",L"太阳战士",L"积累者",L"教堂之枪",
        L"罗莎莉亚的指头",L"法兰守卫",L"吞噬神明的守护人",L"青教",L"青之守护者"};
    return value<10?names[value]:L"未知誓约";
}

Snapshot Sample() noexcept;
Report InitializeNickname() noexcept;
Report InitializeCaptions() noexcept;
Report ReadReport() noexcept;
void Enable(bool) noexcept;
void SetStreamerMode(bool) noexcept;
}
