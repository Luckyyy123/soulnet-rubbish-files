#include "rf/runtime_files.hpp"
#include "rf/builtin_settings.hpp"
#include "rf/diagnostic_trace.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <cstdio>
#include <cstring>
namespace rf {
namespace {
constexpr LONGLONG DailyLogLimit=32ll*1024*1024;
constexpr std::size_t LimitMarkerReserve=512,LimitTailBytes=1536,BlankLineBytes=256,MessageBytes=800;
SRWLOCK log_write_gate=SRWLOCK_INIT;
struct LogWriteScope {
    ~LogWriteScope() noexcept {ReleaseSRWLockExclusive(&log_write_gate);}
};
struct LogFile {
    HANDLE value;
    ~LogFile() noexcept {CloseHandle(value);}
};
void WriteLimitTail(HANDLE file,std::size_t remaining,const SYSTEMTIME& now) noexcept {
    char marker[LimitMarkerReserve]{};
    const int encoded=std::snprintf(marker,sizeof(marker),u8"[%04u-%02u-%02u %02u:%02u:%02u.%03u] [Event] [info] [Log] BS_LOG_LIMIT_V1 已达到当日日志容量上限；后续记录可能缺失，请按观察不完整处理。\r\n",
        now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds);
    
    
    if(encoded<=0 || static_cast<std::size_t>(encoded)>=sizeof(marker) ||
       remaining>LimitTailBytes || remaining<static_cast<std::size_t>(encoded)+2)return;
    char tail[LimitTailBytes]{};std::size_t used=0;
    tail[used++]='\r';tail[used++]='\n';
    std::memcpy(tail+used,marker,static_cast<std::size_t>(encoded));used+=static_cast<std::size_t>(encoded);
    while(used<remaining) {
        const auto rest=remaining-used;const auto count=rest<BlankLineBytes?rest:BlankLineBytes;
        if(count==1)tail[used]='\n';
        else {std::memset(tail+used,' ',count-2);tail[used+count-2]='\r';tail[used+count-1]='\n';}
        used+=count;
    }
    DWORD written=0;
    const BOOL okay=WriteFile(file,tail,static_cast<DWORD>(used),&written,nullptr);
    if(!okay || written!=static_cast<DWORD>(used))
        diagnostic::RecordFileFailure(diagnostic::FileFailure::LimitTail,okay?ERROR_WRITE_FAULT:GetLastError());
}
template<std::size_t Capacity>
void SessionLabel(char (&output)[Capacity],const char* input) noexcept {
    static_assert(Capacity>0,"Session labels must have a terminator");
    std::size_t used=0;
    if(input)for(;used+1<Capacity && input[used];++used) {
        const auto byte=static_cast<unsigned char>(input[used]);
        
        output[used]=byte<0x20 || byte==0x7f?' ':input[used];
    }
    output[used]='\0';
}
bool ResourceNameAllowed(const std::wstring& text,const wchar_t* extension) {
    if(text.empty() || text.size()>240 || text.find_first_of(L"\\/:*?<>|\"")!=std::wstring::npos)return false;
    const std::filesystem::path name(text);
    if(name.has_parent_path() || name.has_root_path() || name.filename()!=name ||
       _wcsicmp(name.extension().c_str(),extension)!=0)return false;
    const auto base=text.substr(0,text.find(L'.'));
    for(const auto* device:{L"CON",L"PRN",L"AUX",L"NUL",L"CONIN$",L"CONOUT$"})
        if(_wcsicmp(base.c_str(),device)==0)return false;
    if(base.size()==4 && (_wcsnicmp(base.c_str(),L"COM",3)==0 || _wcsnicmp(base.c_str(),L"LPT",3)==0) &&
       base[3]>=L'1' && base[3]<=L'9')return false;
    return true;
}
}

RuntimeFiles RuntimeFiles::Load(const std::filesystem::path& dll) {
    RuntimeFiles out;
    out.root=dll.parent_path()/L"垃圾软件";
    out.logs=out.root/L"Logs";out.resources=out.root/L"Resources";
    std::error_code ec;
    std::filesystem::create_directories(out.logs,ec);
    if(ec)out.diagnostic+=L"Cannot create Logs; ";
    ec.clear();std::filesystem::create_directories(out.resources,ec);
    if(ec)out.diagnostic+=L"Cannot create Resources; ";
    ConfigDocument doc;
    
    out.loaded=doc.Load(out.root/L"垃圾文件.ini");
    if(!out.loaded)out.diagnostic+=L"INI absent or invalid: retaining built-in presentation/sound defaults; ";
    out.preferences=DecodePreferences(doc);
    if(auto chord=doc.Get(L"MOD",L"BorderlessHotkey"))out.borderless_chord=ParseBorderlessChord(*chord);
    
    constexpr const wchar_t* enabled_keys[]={L"Toggle_Banner_Hotkey_Enabled",L"Toggle_PlayerDisplay_Hotkey_Enabled",
        L"Toggle_EventLog_Hotkey_Enabled",L"Toggle_NetStats_Hotkey_Enabled"};
    for(std::size_t i=0;i<out.display_hotkeys.size();++i)
        out.display_hotkeys[i]=i<2 && doc.GetBoolean(L"MOD",enabled_keys[i],true)?out.preferences.values.hotkeys[i]:0;
    out.kick_hotkey=doc.GetBoolean(L"MOD",L"Kick_Flagged_Players_Hotkey_Enabled",true)?out.preferences.values.hotkeys[4]:0;
    if(out.loaded && !out.preferences.values.display.font.empty()) {
        const auto& text=out.preferences.values.display.font;
        const std::filesystem::path name(text);
        if(ResourceNameAllowed(text,L".ttf")) {
            std::error_code file_ec,parent_ec;
            auto path=std::filesystem::weakly_canonical(out.resources/name,file_ec);
            const auto parent=std::filesystem::weakly_canonical(out.resources,parent_ec);
            if(!file_ec && !parent_ec && path.parent_path()==parent && std::filesystem::is_regular_file(path,ec) && !ec)out.font_file=path;
            else {
                wchar_t windows[32768]{};const auto count=GetWindowsDirectoryW(windows,32768);
                if(count && count<32768) {
                    path=std::filesystem::path(windows)/L"Fonts"/name;
                    ec.clear();if(std::filesystem::is_regular_file(path,ec) && !ec)out.font_file=path;
                }
            }
        }
        if(out.font_file.empty())out.diagnostic+=L"Font not found or invalid filename; retaining built-in font; ";
    }
    out.sounds.enabled_mask=settings::NotificationMask;
    if(out.loaded) {
        out.sounds.enabled_mask=0;
        for(std::size_t i=0;i<3;++i) {
            const auto& pref=out.preferences.values.notifications[i];
            if(pref.enabled)out.sounds.enabled_mask|=1u<<(6u+static_cast<unsigned>(i));
            if(pref.sound.empty())continue;
            const std::filesystem::path name(pref.sound);
            
            if(!ResourceNameAllowed(pref.sound,L".wav")) {
                out.diagnostic+=L"Rejected sound filename; ";continue;
            }
            const auto file=out.resources/name;
            ec.clear();const auto canonical=std::filesystem::weakly_canonical(file,ec);
            if(ec)continue;
            const auto parent=std::filesystem::weakly_canonical(out.resources,ec);
            if(ec || canonical.parent_path()!=parent) {out.diagnostic+=L"Sound escapes Resources; ";continue;}
            out.sounds.files[i]=file.wstring();
        }
    }
    return out;
}
void RuntimeFiles::Event(const char* message) const noexcept {(void)TryEvent(message);}
bool RuntimeFiles::TryEvent(const char* message) const noexcept {
    diagnostic::PreserveLastError error;
    try {
        
        
        if(TryAcquireSRWLockExclusive(&log_write_gate)==FALSE){diagnostic::RecordFileFailure(diagnostic::FileFailure::GateBusy,ERROR_BUSY);return false;}
        LogWriteScope write_scope;
        SYSTEMTIME now{};GetLocalTime(&now);
        wchar_t name[64]{};
        swprintf_s(name,L"rfLog_%04u-%02u-%02u.txt",now.wYear,now.wMonth,now.wDay);
        const auto path=logs/name;
        const HANDLE file=CreateFileW(path.c_str(),FILE_APPEND_DATA|FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE){diagnostic::RecordFileFailure(diagnostic::FileFailure::Open,GetLastError());return false;}
        LogFile close{file};
        std::size_t message_length=0;
        if(message)while(message_length<=MessageBytes && message[message_length])++message_length;
        const bool truncated=message_length>MessageBytes;
        LARGE_INTEGER size{};char line[1024]{};
        const int n=std::snprintf(line,sizeof(line),"[%04u-%02u-%02u %02u:%02u:%02u.%03u] [Event] [info] [Log] %.*s\r\n",
            now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,now.wMilliseconds,static_cast<int>(MessageBytes),message?message:"");
        if(n<=0 || static_cast<std::size_t>(n)>=sizeof(line)) {
            diagnostic::RecordFileFailure(diagnostic::FileFailure::SizeOrFormat,ERROR_INSUFFICIENT_BUFFER);return false;
        }
        if(!GetFileSizeEx(file,&size)) {
            diagnostic::RecordFileFailure(diagnostic::FileFailure::SizeOrFormat,GetLastError());return false;
        }
        if(size.QuadPart<0) {diagnostic::RecordFileFailure(diagnostic::FileFailure::SizeOrFormat,ERROR_FILE_INVALID);return false;}
        if(size.QuadPart>=DailyLogLimit) {
            diagnostic::RecordFileFailure(diagnostic::FileFailure::Capacity,ERROR_DISK_FULL);return false;
        }
        const auto remaining=static_cast<std::size_t>(DailyLogLimit-size.QuadPart);
        if(remaining<LimitMarkerReserve || static_cast<std::size_t>(n)>remaining-LimitMarkerReserve) {
            WriteLimitTail(file,remaining,now);diagnostic::RecordFileFailure(diagnostic::FileFailure::Capacity,ERROR_DISK_FULL);return false;
        }
        DWORD written=0;
        const BOOL okay=WriteFile(file,line,static_cast<DWORD>(n),&written,nullptr);
        if(okay && written==static_cast<DWORD>(n)) {
            if(truncated)diagnostic::RecordFileFailure(diagnostic::FileFailure::SizeOrFormat,ERROR_INSUFFICIENT_BUFFER);
            return !truncated;
        }
        diagnostic::RecordFileFailure(diagnostic::FileFailure::Write,okay?ERROR_WRITE_FAULT:GetLastError());return false;
    } catch(...) {diagnostic::RecordFileFailure(diagnostic::FileFailure::Exception,ERROR_UNHANDLED_EXCEPTION);return false;}
}
bool RuntimeFiles::WriteTestSessionHeader(const char* build_id,const char* modules) const noexcept {
    char build[128]{},compiled_modules[256]{},line[512]{};
    bool complete=true;
    const auto emit=[&](const char* message) noexcept {if(!TryEvent(message))complete=false;};
    SessionLabel(build,build_id);SessionLabel(compiled_modules,modules);
    emit(u8"========== 自动测试记录开始 ==========");
    auto length=std::snprintf(line,sizeof(line),u8"构建标识：%s",build[0]?build:u8"未提供");
    if(length>0 && static_cast<std::size_t>(length)<sizeof(line))emit(line);
    else {complete=false;emit(u8"构建标识：格式化失败");}
    length=std::snprintf(line,sizeof(line),u8"编译模块：%s",compiled_modules[0]?compiled_modules:u8"未提供");
    if(length>0 && static_cast<std::size_t>(length)<sizeof(line))emit(line);
    else {complete=false;emit(u8"编译模块：格式化失败");}
    emit(u8"编译模块仅表示本构建包含的模块；实际安装结果另见运行摘要，不代表全部已启用。");
    emit(u8"问题发生时间：（可不填）");
    emit(u8"当时在做什么/看到什么：（可不填）");
    emit(u8"预期与实际：（可不填）");
    emit(u8"普通玩家只需在测试结束后复制本日期 TXT；无需运行脚本或 Cheat Engine（CE）。");
    emit(u8"========== 测试单结束，后续为自动运行记录 ==========");
    return complete;
}
}
