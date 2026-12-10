#include "rf/file_fingerprint.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <bcrypt.h>
#include <algorithm>

namespace rf {
namespace {
struct LastErrorGuard {
    DWORD saved=GetLastError();
    ~LastErrorGuard() noexcept {SetLastError(saved);}
};
struct File {
    HANDLE value=INVALID_HANDLE_VALUE;
    ~File() noexcept {if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
struct Algorithm {
    BCRYPT_ALG_HANDLE value=nullptr;
    ~Algorithm() noexcept {if(value)(void)BCryptCloseAlgorithmProvider(value,0);}
};
struct Hash {
    BCRYPT_HASH_HANDLE value=nullptr;
    ~Hash() noexcept {if(value)(void)BCryptDestroyHash(value);}
};
}

bool FingerprintFileSha256(const std::filesystem::path& path,std::array<char,65>& output) noexcept {
    LastErrorGuard error;output.fill(0);
    try {
        File file;
        file.value=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
            OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        
        if(file.value==INVALID_HANDLE_VALUE || GetFileType(file.value)!=FILE_TYPE_DISK)return false;
        BY_HANDLE_FILE_INFORMATION attributes{};LARGE_INTEGER initial_size{};
        if(!GetFileInformationByHandle(file.value,&attributes) || (attributes.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ||
            !GetFileSizeEx(file.value,&initial_size) || initial_size.QuadPart<0 ||
            static_cast<std::uint64_t>(initial_size.QuadPart)>FingerprintMaxFileBytes)return false;
        Algorithm algorithm;
        if(!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm.value,BCRYPT_SHA256_ALGORITHM,MS_PRIMITIVE_PROVIDER,0)))return false;
        ULONG digest_length=0,property_bytes=0;
        if(!BCRYPT_SUCCESS(BCryptGetProperty(algorithm.value,BCRYPT_HASH_LENGTH,
            reinterpret_cast<PUCHAR>(&digest_length),sizeof(digest_length),&property_bytes,0)) ||
            property_bytes!=sizeof(digest_length) || digest_length!=32)return false;
        Hash hash;
        
        
        if(!BCRYPT_SUCCESS(BCryptCreateHash(algorithm.value,&hash.value,nullptr,0,nullptr,0,0)))return false;
        std::array<UCHAR,FingerprintReadBlockBytes> block{};
        auto remaining=static_cast<std::uint64_t>(initial_size.QuadPart);
        while(remaining) {
            const auto requested=static_cast<DWORD>((std::min)(remaining,static_cast<std::uint64_t>(block.size())));
            DWORD read=0;
            
            
            if(!ReadFile(file.value,block.data(),requested,&read,nullptr) || read!=requested)return false;
            if(!BCRYPT_SUCCESS(BCryptHashData(hash.value,block.data(),read,0)))return false;
            remaining-=read;
        }
        DWORD extra=0;LARGE_INTEGER final_size{};
        if(!ReadFile(file.value,block.data(),1,&extra,nullptr) || extra ||
            !GetFileSizeEx(file.value,&final_size) || final_size.QuadPart!=initial_size.QuadPart)return false;
        std::array<UCHAR,32> digest{};
        if(!BCRYPT_SUCCESS(BCryptFinishHash(hash.value,digest.data(),static_cast<ULONG>(digest.size()),0)))return false;
        constexpr char Hex[]="0123456789abcdef";
        std::array<char,65> result{};
        for(std::size_t i=0;i<digest.size();++i) {
            result[i*2]=Hex[digest[i]>>4];result[i*2+1]=Hex[digest[i]&15];
        }
        output=result;return true;
    } catch(...) {output.fill(0);return false;}
}
}
