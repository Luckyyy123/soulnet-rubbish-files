#define WIN32_LEAN_AND_MEAN
#define DIRECTINPUT_VERSION 0x0800
#include <Windows.h>
#include <dinput.h>
#include <cstring>
#include <cstdio>
template<class T>T Resolve(HMODULE module,const char* name){const auto raw=GetProcAddress(module,name);T result{};std::memcpy(&result,&raw,sizeof(result));return result;}
int wmain(int argc,wchar_t** argv){
    if(argc!=2)return 1;const auto module=LoadLibraryW(argv[1]);if(!module)return 2;
    using Create=HRESULT(WINAPI*)(HINSTANCE,DWORD,REFIID,LPVOID*,LPUNKNOWN);const auto create=Resolve<Create>(module,"DirectInput8Create");
    if(!create)return 3;
    IDirectInput8W* input=nullptr;const auto result=create(GetModuleHandleW(nullptr),DIRECTINPUT_VERSION,IID_IDirectInput8W,reinterpret_cast<void**>(&input),nullptr);
    if(FAILED(result)||!input)return 4;input->Release();
    std::puts("PASS production proxy forwarding; no game process used");return 0;
}
