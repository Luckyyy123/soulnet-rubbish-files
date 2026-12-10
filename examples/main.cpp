#include "rf/defense_kernel.h"
#include <cstdio>
static int audit(void *user,u32,u8 *,u32) {++*static_cast<u64 *>(user);return BS_ALLOW;}
int main() {
    std::puts(BsBuildInfo());
    BsContext *c=BsCreate();if(!c)return 1;
    BsPeerKey peer{1,11,22,1};u64 count=0;
    if(!BsBeginSession(c,101,11,1) || !BsOpenPeer(c,&peer) ||
       !BsRegisterModule(c,"example.audit-counter",audit,&count)){BsDestroy(c);return 1;}
    u8 packet[0xb0]{};
    const int result=BsInspectDefense(c,&peer,0x14,packet,sizeof(packet),nullptr);
    std::printf("Offline fixture: decision=%d, module_calls=%llu\n",result,count);
    BsDestroy(c);return result==BS_ALLOW && count==1 ? 0:1;
}
