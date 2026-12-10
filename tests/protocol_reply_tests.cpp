#include "rf/protocol_reply.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace {
unsigned checks=0,calls=0,reads=0,fail_read=0;bool send_result=false;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
std::array<u8,0x2000> memory{};
constexpr u64 Base=0x10000,Manager=Base+0x100,Sender=Base+0x400,Begin=Base+0x600;
int Read(void*,u64 at,void* out,u32 size){++reads;if(reads==fail_read || at<Base || at-Base+size>memory.size())return 0;std::memcpy(out,memory.data()+at-Base,size);return 1;}
void Put(u64 at,u64 value){std::memcpy(memory.data()+at-Base,&value,8);}
bool Send(void* sender,void* peer,u32 message,const void* payload,u32 size){
    ++calls;CHECK(reinterpret_cast<u64>(sender)==Sender);CHECK(reinterpret_cast<u64>(peer)==Begin+0x40);
    CHECK(message==0x49 && size==4);const u32* indirect=nullptr;std::memcpy(&indirect,payload,8);
    CHECK(indirect && *indirect==1);
    
    std::array<u8,4> copied{};std::memcpy(copied.data(),payload,4);
    const auto address=reinterpret_cast<u64>(indirect);u32 low=0;std::memcpy(&low,copied.data(),4);
    CHECK(low==static_cast<u32>(address));return send_result;
}
}
int main(){
    std::array<u8,12> request{};
    
    
    for(u32 flags: {0u,0x4000u,0x8000u,0xc000u,0x10000u,0x14000u,0x18000u,0x1c000u})
        for(u32 settings=0;settings<4;++settings)for(u32 marker_value: {0u,rf::ProtocolRequestMarker}) {
            std::memcpy(request.data(),&marker_value,4);
            const auto d=rf::EvaluateConsumedProtocolRequest(request.data(),12,flags,(settings&1)!=0,(settings&2)!=0);
            const bool unconditional=(flags&0x4000u)!=0;
            const bool reply=!unconditional && marker_value!=rf::ProtocolRequestMarker &&
                (((settings&1)!=0 && (flags&0x8000u)!=0) || ((settings&2)!=0 && (flags&0x10000u)!=0));
            CHECK(d.drop==(unconditional || reply) && d.reply==reply);
        }
    request.fill(0);
    for(u32 flags: {0u,0x4000u,0x8000u,0x10000u,0x18000u})for(u32 settings=0;settings<4;++settings){
        const auto d=rf::EvaluateProtocolRequest(request.data(),12,flags,(settings&1)!=0,(settings&2)!=0);
        const bool expected=((settings&1) && (flags&0x8000)) || ((settings&2) && (flags&0x10000));
        CHECK(d.drop==expected && d.reply==expected);
    }
    const u32 marker=rf::ProtocolRequestMarker;std::memcpy(request.data(),&marker,4);
    CHECK(!rf::EvaluateProtocolRequest(request.data(),12,0x18000,true,true).reply);
    CHECK(!rf::EvaluateProtocolRequest(request.data(),12,0x18000,true,true).drop);
    for(u32 size: {0u,4u,11u,13u}){auto d=rf::EvaluateProtocolRequest(request.data(),size,0x18000,true,true);CHECK(d.drop && !d.reply);}
    CHECK(rf::EvaluateProtocolRequest(nullptr,12,0,true,true).drop);
    rf::OriginalProtocolReplyProvider p{Read,nullptr,Base,Base+8,Send};
    Put(Base,Manager);Put(Base+8,Sender);Put(Manager+0x18,Base+0x500);Put(Manager+0x140,Begin);Put(Manager+0x148,Begin+0x80);
    Put(Begin,Base+0x900);Put(Base+0x918,Base+0xa00);Put(Base+0xa48,7);
    Put(Begin+0x40,Base+0xb00);Put(Base+0xb18,Base+0xc00);Put(Base+0xc48,9);
    const rf::ProtocolRequestDecision blocked{true,true};
    CHECK(rf::SendOriginalProtocolReply({},9,p)==rf::ProtocolReplyAttempt::NotRequested);CHECK(!reads && !calls);
    CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::CalledFalse);CHECK(calls==1 && blocked.drop);
    send_result=true;CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::CalledTrue);CHECK(calls==2 && blocked.drop);
    CHECK(rf::SendOriginalProtocolReply(blocked,10,p)==rf::ProtocolReplyAttempt::PeerAbsent);CHECK(calls==2);
    Put(Manager+0x148,Begin);CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::PeerAbsent);
    Put(Manager+0x148,Begin+0x41);CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
    Put(Manager+0x148,Begin+17*0x40);CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
    Put(Manager+0x148,Begin+0x80);Put(Base+8,0);CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
    Put(Base+8,Sender);Put(Manager+0x18,0);CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
    Put(Manager+0x18,Base+0x500);Put(Begin,Base+0x3000);CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
    CHECK(rf::SendOriginalProtocolReply(blocked,0,p)==rf::ProtocolReplyAttempt::Unavailable);
    p.send=nullptr;CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);CHECK(calls==2);
    p.send=Send;p.read=nullptr;CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
    p.read=Read;p.manager_cell=0;CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
    p.manager_cell=Base;Put(Base,0xffff);CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
    Put(Base,Manager);Put(Base+8,0xffff);CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
    Put(Base+8,Sender);Put(Manager+0x140,0xffff);Put(Manager+0x148,0x1003f);
    CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);CHECK(calls==2);
    Put(Manager+0x140,Begin);Put(Manager+0x148,Begin+0x80);Put(Begin,Base+0x900);
    
    
    for(unsigned failure=1;failure<=11;++failure) {
        reads=0;fail_read=failure;
        CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::Unavailable);
        CHECK(reads==failure && calls==2 && blocked.drop);
    }
    fail_read=1;reads=0;
    CHECK(rf::SendOriginalProtocolReply({},9,p)==rf::ProtocolReplyAttempt::NotRequested);
    CHECK(reads==0 && calls==2);
    
    fail_read=0;reads=0;
    CHECK(rf::SendOriginalProtocolReply(blocked,9,p)==rf::ProtocolReplyAttempt::CalledTrue);
    CHECK(reads==11 && calls==3);
    
    send_result=false;
    CHECK(rf::SendProtocolReplyToCurrentPeer(reinterpret_cast<void*>(Sender),reinterpret_cast<void*>(Begin+0x40),Send)==rf::ProtocolReplyAttempt::CalledFalse);
    CHECK(calls==4 && blocked.drop);
    send_result=true;
    CHECK(rf::SendProtocolReplyToCurrentPeer(reinterpret_cast<void*>(Sender),reinterpret_cast<void*>(Begin+0x40),Send)==rf::ProtocolReplyAttempt::CalledTrue);
    CHECK(calls==5 && blocked.drop);
    std::printf("PASS protocol reply %u checks; owned calls=%u, real network calls=0\n",checks,calls);
}
