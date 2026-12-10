#include "rf/ini_reload.hpp"
#include "rf/preference_policy.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <algorithm>
namespace {
void Check(bool ok,const char* text) {if(!ok)throw std::runtime_error(text);}
std::string Read(const std::filesystem::path& path) {
    std::ifstream input(path,std::ios::binary);
    Check(static_cast<bool>(input),"open daily log fixture");
    return {(std::istreambuf_iterator<char>(input)),{}};
}
std::string Tail(const std::filesystem::path& path,std::uintmax_t offset) {
    std::ifstream input(path,std::ios::binary);
    Check(static_cast<bool>(input),"open daily log tail fixture");
    input.seekg(static_cast<std::streamoff>(offset));
    return {(std::istreambuf_iterator<char>(input)),{}};
}
std::size_t Occurrences(const std::string& text,const std::string& token) {
    std::size_t count=0,offset=0;
    while((offset=text.find(token,offset))!=std::string::npos){++count;offset+=token.size();}
    return count;
}
}
int main() {
    Check(rf::DefaultPolicyFlags==6,"missing INI uses notify-only for locally blocked owners");
    constexpr rf::PolicyControlSettings expected[]={{2,4},{2,4},{2,6},{2,6},{3,4},{3,4},{3,6},{3,6}};
    for(unsigned i=0;i<8;++i) {
        const auto actual=rf::SettingsForPolicy(i);
        Check(actual.animation==expected[i].animation && actual.raw==expected[i].raw,"eight policy combinations preserve base flags and independent settings");
    }
    const auto fixture=std::filesystem::temp_directory_path()/
        (L"rf_runtime_files_"+std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(GetTickCount64()));
    try {
        std::filesystem::create_directories(fixture);
        auto files=rf::RuntimeFiles::Load(fixture/L"dinput8.dll");
        Check(!files.loaded && files.sounds.enabled_mask==(1u<<8),"missing INI retains built-in mask");
        Check(std::filesystem::is_directory(files.logs) && std::filesystem::is_directory(files.resources),"layout created");
        Check(!std::filesystem::exists(files.root/L"垃圾文件.ini"),"load does not invent or overwrite INI");
        Check(files.kick_hotkey==116,"missing INI enables original F5 binding");
        rf::ConfigDocument doc;
        doc.Set(L"MOD",L"StartUpBeep",L"0");doc.Set(L"MOD",L"CheaterBeepSound",L"notice.wav");
        doc.Set(L"DISPLAY",L"DisplayBanner",L"0");
        Check(doc.Save(files.root/L"垃圾文件.ini"),"save fixture INI");
        doc.Set(L"MOD",L"Kick_Flagged_Players_Hotkey",L"117");
        Check(doc.Save(files.root/L"垃圾文件.ini"),"save custom kick key");
        Check(rf::RuntimeFiles::Load(fixture/L"dinput8.dll").kick_hotkey==117,"custom kick binding read");
        doc.Set(L"MOD",L"Kick_Flagged_Players_Hotkey_Enabled",L"0");
        Check(doc.Save(files.root/L"垃圾文件.ini"),"disable kick key");
        Check(rf::RuntimeFiles::Load(fixture/L"dinput8.dll").kick_hotkey==0,"kick disable independent of display");
        doc.Set(L"MOD",L"Kick_Flagged_Players_Hotkey_Enabled",L"1");
        doc.Set(L"MOD",L"Kick_Flagged_Players_Hotkey",L"0");
        Check(doc.Save(files.root/L"垃圾文件.ini"),"zero kick key");
        Check(rf::RuntimeFiles::Load(fixture/L"dinput8.dll").kick_hotkey==0,"zero kick key disables action");
        {
            
            const auto dll=fixture/L"reload"/L"dinput8.dll";auto reload_files=rf::RuntimeFiles::Load(dll);
            const auto ini=reload_files.root/L"垃圾文件.ini";
            rf::IniReload watch(dll);int applied=0;
            auto apply=[&](const rf::RuntimeFiles&){++applied;return true;};
            {std::ofstream output(ini);output<<"[DISPLAY]\nStreamerMode=1\nDisplayHealth=on\n";}
            watch.poll(1000,reload_files,apply);Check(applied==0,"wait for stable save");
            watch.poll(2000,reload_files,apply);Check(applied==1 && reload_files.preferences.values.display.streamer_mode && reload_files.preferences.values.display.health_enabled,"reload health");
            {std::ofstream output(ini);output<<"[DISPLAY]\nStreamerMode=invalid\nDisplayHealth=off\n";}
            watch.poll(3000,reload_files,apply);watch.poll(4000,reload_files,apply);
            Check(applied==1 && reload_files.preferences.values.display.streamer_mode && reload_files.preferences.values.display.health_enabled,"retain last valid settings");
            Check(doc.Save(ini),"restore fixture");
            watch.poll(5000,reload_files,apply);watch.poll(6000,reload_files,apply);
            Check(applied==2 && !reload_files.preferences.values.display.streamer_mode,"recover after corrected save");
        }
        const auto ini_before=std::filesystem::file_size(files.root/L"垃圾文件.ini");
        files=rf::RuntimeFiles::Load(fixture/L"dinput8.dll");
        Check(files.loaded && !(files.sounds.enabled_mask&(1u<<6)),"sound disable read");
        Check(files.sounds.files[2]==(files.resources/L"notice.wav").wstring(),"resource path is DLL-relative");
        Check(!(files.preferences.values.display.flags&1u),"display option read");
        Check(std::filesystem::file_size(files.root/L"垃圾文件.ini")==ini_before,"INI preserved");
        constexpr const wchar_t* enabled_keys[]={L"Toggle_Banner_Hotkey_Enabled",L"Toggle_PlayerDisplay_Hotkey_Enabled",
            L"Toggle_EventLog_Hotkey_Enabled",L"Toggle_NetStats_Hotkey_Enabled"};
        const auto original_visibility=files.preferences.values.display.flags;
        for(unsigned mask=0;mask<16;++mask) {
            for(unsigned i=0;i<4;++i)doc.Set(L"MOD",enabled_keys[i],(mask&(1u<<i))?L"1":L"0");
            Check(doc.Save(files.root/L"垃圾文件.ini"),"save independent hotkey switches");
            const auto configured=rf::RuntimeFiles::Load(fixture/L"dinput8.dll");
            for(unsigned i=0;i<4;++i) {
                Check(configured.display_hotkeys[i]==((i<2 && (mask&(1u<<i)))?112u+i:0u),"16 combinations independently enable or disable key bindings");
                Check(configured.preferences.values.hotkeys[i]==112u+i,"disabling does not erase the configured key code");
            }
            Check(configured.preferences.values.display.flags==original_visibility,"hotkey switches do not change visibility");
        }
        {std::ofstream font_fixture(files.resources/L"local.ttf",std::ios::binary);font_fixture<<"fixture resource only";}
        doc.Set(L"DISPLAY",L"BannerFont",L"local.ttf");
        Check(doc.Save(files.root/L"垃圾文件.ini"),"save local font name fixture");
        const auto font_files=rf::RuntimeFiles::Load(fixture/L"dinput8.dll");
        if(font_files.font_file!=files.resources/L"local.ttf")
            std::wcout<<L"Resolved font: "<<font_files.font_file<<L"; fixture path: "<<(files.resources/L"local.ttf")<<L'\n';
        Check(!font_files.font_file.empty() && std::filesystem::equivalent(font_files.font_file,files.resources/L"local.ttf"),"resolve the same Resources font file without using CWD");
        doc.Set(L"DISPLAY",L"BannerFont",L"../outside.ttf");
        Check(doc.Save(files.root/L"垃圾文件.ini"),"save invalid font name fixture");
        Check(rf::RuntimeFiles::Load(fixture/L"dinput8.dll").font_file.empty(),"reject font path traversal");
        doc.Set(L"DISPLAY",L"BannerFont",L"");
        Check(doc.Save(files.root/L"垃圾文件.ini"),"restore fixture font name");
        doc.Set(L"MOD",L"CheaterBeepSound",L"../escape.wav");
        Check(doc.Save(files.root/L"垃圾文件.ini"),"save traversal fixture");
        files=rf::RuntimeFiles::Load(fixture/L"dinput8.dll");
        Check(files.sounds.files[2].empty(),"reject traversal");
        doc.Set(L"MOD",L"CheaterBeepSound",L"C:\\outside.wav");
        Check(doc.Save(files.root/L"垃圾文件.ini"),"save absolute fixture");
        Check(rf::RuntimeFiles::Load(fixture/L"dinput8.dll").sounds.files[2].empty(),"reject absolute resource");
        for(const auto* bad:{L"sub/notice.wav",L"con.wav",L"nul.wav",L"COM1.wav",L"notice?.wav",L"notice.wav."}) {
            doc.Set(L"MOD",L"CheaterBeepSound",bad);
            Check(doc.Save(files.root/L"垃圾文件.ini"),"save invalid filename fixture");
            Check(rf::RuntimeFiles::Load(fixture/L"dinput8.dll").sounds.files[2].empty(),"reject invalid sound filename");
        }
        const auto log_ini_before=std::filesystem::file_size(files.root/L"垃圾文件.ini");
        Check(files.WriteTestSessionHeader("fixture-build-a","self-contracts,copydog-bridge"),"all initial header lines written");
        Check(files.TryEvent("fixture first event"),"TryEvent reports complete original message");files.Event("fixture second event");
        Check(!files.TryEvent(std::string(2048,'x').c_str()),"bounded truncation does not claim original-message success");
        std::filesystem::path log;
        unsigned log_count=0;
        for(const auto& item:std::filesystem::directory_iterator(files.logs)){log=item.path();++log_count;}
        Check(!log.empty(),"daily log created");
        Check(log_count==1 && log.filename().wstring().find(L"rfLog_")==0 && log.extension()==L".txt","one existing date TXT contains both log and test form");
        auto text=Read(log);
        Check(text.find("fixture first event")!=std::string::npos && text.find("fixture second event")!=std::string::npos,"log appends both events");
        Check(text.find(u8"自动测试记录开始")!=std::string::npos && text.find(u8"构建标识：fixture-build-a")!=std::string::npos &&
            text.find(u8"编译模块：self-contracts,copydog-bridge")!=std::string::npos,"Chinese test header and bounded metadata share the original log");
        Check(text.find(u8"实际安装结果另见运行摘要，不代表全部已启用")!=std::string::npos,"compiled labels do not claim runtime installation");
        Check(text.find(u8"问题发生时间：（可不填）")!=std::string::npos && text.find(u8"当时在做什么/看到什么：（可不填）")!=std::string::npos &&
            text.find(u8"预期与实际：（可不填）")!=std::string::npos,"minimum optional human test fields present");
        Check(text.find(u8"无需运行脚本或 Cheat Engine（CE）")!=std::string::npos,"players only need this date TXT");
        Check(std::count(text.begin(),text.end(),'\n')==12,"nine session-header rows plus three legacy event rows");
        Check(files.WriteTestSessionHeader(nullptr,nullptr),"null labels still produce a complete header");
        const std::string long_build(4096,'a'),long_modules(4096,'b');
        Check(files.WriteTestSessionHeader(long_build.c_str(),long_modules.c_str()),"long labels remain complete bounded rows");
        Check(files.WriteTestSessionHeader("build\r\nrow\tend","module\r\nrow\tend"),"sanitized labels remain complete rows");
        text=Read(log);
        Check(Occurrences(text,u8"自动测试记录开始")==4 && std::count(text.begin(),text.end(),'\n')==39,"repeated sessions append exactly nine bounded rows without extra files");
        Check(text.find(u8"构建标识：未提供")!=std::string::npos && text.find(u8"编译模块：未提供")!=std::string::npos,"null metadata receives explicit labels");
        Check(text.find(u8"构建标识："+std::string(127,'a'))!=std::string::npos && text.find(std::string(128,'a'))==std::string::npos &&
            text.find(u8"编译模块："+std::string(255,'b'))!=std::string::npos && text.find(std::string(256,'b'))==std::string::npos,"metadata truncation is bounded before formatting");
        Check(text.find(u8"构建标识：build  row end")!=std::string::npos && text.find(u8"编译模块：module  row end")!=std::string::npos,"metadata controls cannot introduce log lines");
        std::size_t line_start=0;
        for(std::size_t end=0;(end=text.find('\n',line_start))!=std::string::npos;line_start=end+1)
            Check(end-line_start<1024 && text[line_start]=='[',"old timestamp prefix and bounded line size retained");
        log_count=0;for(const auto& item:std::filesystem::directory_iterator(files.logs)){Check(item.path()==log,"no separate test-form file");++log_count;}
        Check(log_count==1 && std::filesystem::file_size(files.root/L"垃圾文件.ini")==log_ini_before,"test form does not replace INI or create another log");
        auto missing=files;missing.logs=fixture/L"missing_logs";
        Check(!missing.TryEvent("missing directory") && !missing.WriteTestSessionHeader("missing","directory"),"missing log directory reports write/header failure");
        Check(!std::filesystem::exists(missing.logs) && Read(log)==text,"failure does not invent another log directory or modify existing log");
        auto blocked=files;blocked.logs=files.root/L"垃圾文件.ini";
        Check(!blocked.TryEvent("not a writable directory") && !blocked.WriteTestSessionHeader("blocked","directory"),"unusable log directory reports write/header failure");
        const HANDLE deny_write=CreateFileW(log.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        Check(deny_write!=INVALID_HANDLE_VALUE,"create temporarily unwritable daily log fixture");
        const bool write_failed=!files.TryEvent("sharing prevents append");
        const bool header_failed=!files.WriteTestSessionHeader("temporarily-locked","directory");
        CloseHandle(deny_write);
        Check(write_failed && header_failed && Read(log)==text,"unwritable daily log returns false without claiming header success");
        missing.logs=files.logs;
        Check(missing.TryEvent("write recovered") && missing.WriteTestSessionHeader("recovered","directory"),"restored log path reports complete message and header success");
        text=Read(log);Check(std::count(text.begin(),text.end(),'\n')==49,"recovery adds one message and all nine header rows");
        constexpr std::uintmax_t LogLimit=32ull*1024*1024,TailSpace=1000;
        std::filesystem::resize_file(log,LogLimit-TailSpace);
        Check(!files.TryEvent(std::string(2048,'x').c_str()),"writing only the limit marker is not original-message success");
        Check(std::filesystem::file_size(log)==LogLimit,"visible capacity tail fills but never exceeds 32 MiB");
        const auto limit_tail=Tail(log,LogLimit-TailSpace);
        Check(limit_tail.size()==TailSpace && Occurrences(limit_tail,"BS_LOG_LIMIT_V1")==1 &&
            limit_tail.find(u8"已达到当日日志容量上限")!=std::string::npos,"capacity tail contains exactly one visible marker and Chinese explanation");
        line_start=0;
        for(std::size_t end=0;(end=limit_tail.find('\n',line_start))!=std::string::npos;line_start=end+1)
            Check(end-line_start<=256,"capacity filler uses bounded blank lines for replay parsers");
        Check(!files.TryEvent("full log retains its existing byte limit") && !files.WriteTestSessionHeader("full-log","bounded-write"),"full log returns failure for message and header");
        files.Event("legacy void Event keeps its signature");
        Check(std::filesystem::file_size(log)==LogLimit && Tail(log,LogLimit-TailSpace)==limit_tail,"retries neither grow the file nor repeat the limit marker");
        std::filesystem::resize_file(log,0);std::filesystem::resize_file(log,LogLimit);
        const auto legacy_tail=Tail(log,LogLimit-512);
        Check(!files.TryEvent("already full legacy file") && !files.WriteTestSessionHeader("legacy-full","preserve-history"),"already full legacy logs report failure");
        Check(std::filesystem::file_size(log)==LogLimit && Tail(log,LogLimit-512)==legacy_tail,"already full legacy tail is preserved without overwrite");
        {std::ofstream bad(files.root/L"垃圾文件.ini",std::ios::binary);bad.put(static_cast<char>(0xff));}
        files=rf::RuntimeFiles::Load(fixture/L"dinput8.dll");
        Check(!files.loaded && files.sounds.enabled_mask==(1u<<8),"invalid encoding retains built-in defaults");
        std::filesystem::remove_all(fixture);
        std::cout<<"runtime layout/config/resource/log contracts passed (offline fixture only)\n";return 0;
    } catch(const std::exception& error) {
        std::error_code ec;std::filesystem::remove_all(fixture,ec);
        std::cerr<<error.what()<<'\n';return 1;
    }
}
