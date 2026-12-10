#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <winioctl.h>
#include "rf/file_fingerprint.hpp"
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

namespace {
unsigned checks=0;
#define CHECK(x) do {++checks;if(!(x)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#x<<" Windows="<<GetLastError()<<'\n';return 1;}} while(0)
bool Clear(const std::array<char,65>& text) {for(auto c:text)if(c)return false;return true;}
bool Write(const std::filesystem::path& path,const std::string& content) {
    std::ofstream f(path,std::ios::binary|std::ios::trunc);f.write(content.data(),static_cast<std::streamsize>(content.size()));return !!f;
}
std::string Read(const std::filesystem::path& path) {
    std::ifstream f(path,std::ios::binary);return {(std::istreambuf_iterator<char>(f)),{}};
}
int Run(const std::filesystem::path& parent) {
    const auto folder=parent/(L"中文指纹_"+std::to_wstring(GetCurrentProcessId())+L"_"+std::to_wstring(GetTickCount64()));
    CHECK(std::filesystem::create_directories(folder));
    const auto empty=folder/L"空文件.bin",abc=folder/L"指纹_abc.dll";
    CHECK(Write(empty,""));CHECK(Write(abc,"abc"));
    std::array<char,65> output;output.fill('x');
    constexpr DWORD Sentinel=0x61725384;
    SetLastError(Sentinel);CHECK(rf::FingerprintFileSha256(empty,output));CHECK(GetLastError()==Sentinel);
    CHECK(std::string(output.data())=="e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(output[64]==0 && std::filesystem::file_size(empty)==0);
    WIN32_FILE_ATTRIBUTE_DATA before{},after{};
    CHECK(GetFileAttributesExW(abc.c_str(),GetFileExInfoStandard,&before));
    SetLastError(Sentinel);CHECK(rf::FingerprintFileSha256(abc,output));CHECK(GetLastError()==Sentinel);
    CHECK(std::string(output.data())=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(GetFileAttributesExW(abc.c_str(),GetFileExInfoStandard,&after));
    CHECK(Read(abc)=="abc" && before.nFileSizeHigh==after.nFileSizeHigh && before.nFileSizeLow==after.nFileSizeLow &&
        !CompareFileTime(&before.ftLastWriteTime,&after.ftLastWriteTime));
    for(const auto& path:{folder/L"不存在.dll",folder,std::filesystem::path{}}) {
        output.fill('x');SetLastError(Sentinel);CHECK(!rf::FingerprintFileSha256(path,output));
        CHECK(GetLastError()==Sentinel && Clear(output));
    }
    
    const HANDLE writer=CreateFileW(abc.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(writer!=INVALID_HANDLE_VALUE);output.fill('x');SetLastError(Sentinel);
    const bool accepted=rf::FingerprintFileSha256(abc,output);const auto error=GetLastError();
    CHECK(CloseHandle(writer));CHECK(!accepted && error==Sentinel && Clear(output));
    const auto oversized=folder/L"超上限稀疏文件.bin";
    const HANDLE sparse=CreateFileW(oversized.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    CHECK(sparse!=INVALID_HANDLE_VALUE);DWORD returned=0;
    CHECK(DeviceIoControl(sparse,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&returned,nullptr));
    LARGE_INTEGER extent{};extent.QuadPart=static_cast<LONGLONG>(rf::FingerprintMaxFileBytes+1);
    CHECK(SetFilePointerEx(sparse,extent,nullptr,FILE_BEGIN) && SetEndOfFile(sparse));CHECK(CloseHandle(sparse));
    output.fill('x');SetLastError(Sentinel);CHECK(!rf::FingerprintFileSha256(oversized,output));
    CHECK(GetLastError()==Sentinel && Clear(output));
    CHECK(std::filesystem::file_size(oversized)==rf::FingerprintMaxFileBytes+1);
    
    const auto multiple=folder/L"跨64KiB.bin";const std::string content(65539,'x');CHECK(Write(multiple,content));
    SetLastError(Sentinel);CHECK(rf::FingerprintFileSha256(multiple,output));CHECK(GetLastError()==Sentinel);
    CHECK(std::string(output.data())=="0626d65104ad461351336410544800d99a0ff0f345b8cb45bd76baffa18efdf2");CHECK(Read(multiple)==content);
    std::cout<<"file SHA256: "<<checks<<" checks PASS (owned local files, CNG)\n";return 0;
}
}
int wmain(int argc,wchar_t* argv[]) {
    try {if(argc!=2)return 2;return Run(argv[1]);}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
}
