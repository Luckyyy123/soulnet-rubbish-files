#pragma once
#include "rf/defense_kernel.h"
#include <cstring>
#include <exception>
#include <initializer_list>
#include <vector>


namespace fixture {
using Bytes=std::vector<u8>;
template<class T> void Put(Bytes& bytes,std::size_t at,T value) {
    if(at>bytes.size() || sizeof(T)>bytes.size()-at)std::terminate();
    std::memcpy(bytes.data()+at,&value,sizeof(T));
}
inline Bytes Position() {
    Bytes bytes(48,0);bytes[0]=0x44;bytes[2]=3;
    Put<float>(bytes,3,1.25f);Put<float>(bytes,7,-2.5f);Put<float>(bytes,11,3.75f);
    Put<u16>(bytes,27,0x1234);Put<u16>(bytes,29,0x5678);
    return bytes;
}
inline Bytes Animation(std::initializer_list<u32> values) {
    Bytes bytes(2+values.size()*4,0);bytes[0]=1;bytes[1]=static_cast<u8>(values.size());
    std::size_t at=2;for(auto value:values){Put(bytes,at,value);at+=4;}return bytes;
}
inline Bytes Npc() {
    Bytes bytes(32,0);Put<u32>(bytes,0,1);Put<u32>(bytes,4,0x1234d001);return bytes;
}
inline BsDefenseFacts Facts() {
    BsDefenseFacts facts{};facts.size=sizeof(facts);facts.version=1;
    facts.available=BS_FACT_EQUIPMENT|BS_FACT_NPC;
    facts.equipment.now_ms=123456;facts.equipment.detect_glitches=1;
    facts.npc_is_host=1;facts.target_count=1;facts.targets[0].sid=0xd001;
    facts.targets[0].state={1,0,1,0};return facts;
}
}
