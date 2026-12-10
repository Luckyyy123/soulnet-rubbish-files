#pragma once
#include "rf/core.h"
namespace rf {


struct PersonaMethods {
    void* (*friends_interface)(void*)=nullptr;
    const char* (*name)(void*,u64)=nullptr;
    GuardedRead read=nullptr;
    void* context=nullptr;
};
inline bool CopyPersonaUtf8(const PersonaMethods& methods,u64 identity,char (&out)[512]) {
    out[0]=0;
    if(!identity || !methods.friends_interface || !methods.name || !methods.read)return false;
    void* service=methods.friends_interface(methods.context);if(!service)return false;
    const char* name=methods.name(service,identity);if(!name)return false;
    for(u32 i=0;i<sizeof(out);++i) {
        char ch=0;
        if(!methods.read(methods.context,reinterpret_cast<u64>(name)+i,&ch,1)){out[0]=0;return false;}
        out[i]=ch;if(!ch)return i>0;
    }
    out[0]=0;return false; 
}
}
