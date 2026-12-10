#pragma once
#include "rf/native_virtual_call.hpp"
namespace rf {

struct NativeLocalUserMethods {
    int (*user)()=nullptr;
    int (*pipe)()=nullptr;
    void* (*factory)(const char*,int*)=nullptr;
    GuardedRead read=nullptr;
    NativeVirtualCheck check=nullptr;
};
inline bool CopyNativeLocalUser(const NativeLocalUserMethods& m,u64& out) {
    out=0;
    if(!m.user || !m.pipe || !m.factory || !m.read)return false;
    const int user=m.user(),pipe=m.pipe();
    if(!user || !pipe)return false;
    void* client=m.factory("SteamClient020",nullptr);u64 generic=0,get_id=0,value=0;
    if(!ReadNativeVirtualTarget(m.read,m.check,client,0x60,generic))return false;
    auto get_interface=reinterpret_cast<void*(*)(void*,int,int,const char*)>(generic);
    void* selected=get_interface(client,user,pipe,"SteamUser021");
    if(!ReadNativeVirtualTarget(m.read,m.check,selected,0x10,get_id))return false;
    auto copy=reinterpret_cast<u64*(*)(void*,u64*)>(get_id);
    copy(selected,&value);
    
    if(!value || m.user()!=user || m.pipe()!=pipe)return false;
    out=value;return true;
}



inline bool CopyNativeFriendRelationship(const NativeLocalUserMethods& m,u64 identity,int& out) {
    out=-1;if(!identity || !m.user || !m.pipe || !m.factory || !m.read)return false;
    const int user=m.user(),pipe=m.pipe();if(!user || !pipe)return false;
    void* client=m.factory("SteamClient020",nullptr);u64 generic=0,query=0;
    if(!ReadNativeVirtualTarget(m.read,m.check,client,0x60,generic))return false;
    auto get_interface=reinterpret_cast<void*(*)(void*,int,int,const char*)>(generic);
    void* friends=get_interface(client,user,pipe,"SteamFriends017");
    if(!ReadNativeVirtualTarget(m.read,m.check,friends,0x28,query))return false;
    const int value=reinterpret_cast<int(*)(void*,u64)>(query)(friends,identity);
    
    if(value<0 || m.user()!=user || m.pipe()!=pipe)return false;
    out=value;return true;
}

}
