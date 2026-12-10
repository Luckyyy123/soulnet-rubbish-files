#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/steam_auth_source.hpp"
#include "native_image_guard.hpp"
#include <atomic>
#include <cstring>
namespace rf {
namespace {
std::atomic<std::uint32_t> auth_state{0},auth_error{0};
std::atomic<std::uint64_t> auth_callbacks{0};
std::atomic<SteamAuthSink> auth_sink{nullptr};
struct Callback;
struct CallbackVtable {
    void (*run)(Callback*,const void*);
    void (*run_info)(Callback*,const void*,bool,std::uint64_t);
    int (*size)(Callback*);
};
struct Callback {const CallbackVtable* vtable;std::uint8_t flags=0,padding[3]{};std::int32_t id=0;};
static_assert(sizeof(Callback)==16 && offsetof(Callback,flags)==8 && offsetof(Callback,id)==12);
void Dispatch(const void* payload) noexcept {
    auth_callbacks.fetch_add(1,std::memory_order_relaxed);
    SteamAuthResponse value{};
    
    __try {if(!payload)return;std::memcpy(&value,payload,sizeof(value));}
    __except(EXCEPTION_EXECUTE_HANDLER){return;}
    if(auto sink=auth_sink.load(std::memory_order_acquire))sink(value);
}
void Run(Callback*,const void* payload){Dispatch(payload);}
void RunInfo(Callback*,const void* payload,bool,std::uint64_t){Dispatch(payload);}
int Size(Callback*){return sizeof(SteamAuthResponse);}
const CallbackVtable table{&Run,&RunInfo,&Size};
Callback callback{&table};
void Failed(DWORD error) noexcept {
    auth_error.store(error?error:ERROR_INVALID_DATA,std::memory_order_relaxed);
    auth_state.store(2,std::memory_order_release);
}
}

void StartSteamAuthSource(SteamAuthSink sink) noexcept {
    if(!sink)return;
    std::uint32_t expected=0;
    if(!auth_state.compare_exchange_strong(expected,3,std::memory_order_acq_rel))return;
    HMODULE self=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&StartSteamAuthSource),&self)){Failed(GetLastError());return;}
    const auto steam=GetModuleHandleW(L"steam_api64.dll");
    if(!steam){Failed(ERROR_MOD_NOT_FOUND);return;}
    using Register=void (*)(void*,int);
    const auto registration=native_guard::steam_export<Register>(steam,"SteamAPI_RegisterCallback");
    if(!registration){Failed(ERROR_PROC_NOT_FOUND);return;}
    auth_sink.store(sink,std::memory_order_release);
    
    
    
    
    registration(&callback,143);
    auth_state.store(1,std::memory_order_release);
}
SteamAuthSourceStatus ReadSteamAuthSourceStatus() noexcept {
    return {auth_state.load(std::memory_order_acquire),auth_error.load(std::memory_order_relaxed),auth_callbacks.load(std::memory_order_relaxed)};
}
}
