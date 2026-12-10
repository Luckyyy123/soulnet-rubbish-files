#pragma once
#include <array>
#include <string>
#include <cstdint>
namespace rf {
struct NotificationSoundSettings {
    std::uint32_t enabled_mask=0;
    std::array<std::wstring,4> files; 
};
enum class NotificationSoundResult { Muted, FileRequested, BeepRequested, Failed, Unavailable };
struct NotificationSoundBackend {
    void* context=nullptr;
    int (*file)(void*,const wchar_t*,std::uint32_t)=nullptr;
    int (*beep)(void*,std::uint32_t)=nullptr;
};


inline NotificationSoundResult DispatchNotificationSound(std::uint32_t tag,const NotificationSoundSettings& settings,
        const NotificationSoundBackend& backend) noexcept {
    if(!(settings.enabled_mask&(1u<<(tag&31u))))return NotificationSoundResult::Muted;
    if(tag>=6 && tag<=9 && !settings.files[tag-6].empty()) {
        if(!backend.file)return NotificationSoundResult::Unavailable;
        constexpr std::uint32_t AsyncFilename=0x20001;
        return backend.file(backend.context,settings.files[tag-6].c_str(),AsyncFilename)?NotificationSoundResult::FileRequested:NotificationSoundResult::Failed;
    }
    if(!backend.beep)return NotificationSoundResult::Unavailable;
    const std::uint32_t kind=tag==6 || tag==7?0x40u:(tag==8 || tag==9?0x10u:0u);
    return backend.beep(backend.context,kind)?NotificationSoundResult::BeepRequested:NotificationSoundResult::Failed;
}
}
