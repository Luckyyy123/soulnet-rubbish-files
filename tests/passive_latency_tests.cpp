#include "rf/passive_latency.hpp"
#include <cstdio>
#include <cstdlib>
using namespace rf::latency;
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
int main(){
    Estimator e;std::array<Peer,16> peers{};peers[0]={123,1,0x0100007f,27015};e.SetPeers(peers);
    CHECK(Estimator::SteamIpToEvent(0x7f000001)==peers[0].address);
    CHECK(!e.Read(peers[0],0).available);
    Event send{peers[0],42,56,1000000,true,27016},recv{peers[0],42,68,1025000,false,27016};
    CHECK(!e.Observe(send,43));CHECK(e.Observe(send,42));CHECK(e.Observe(recv,42));
    CHECK(e.Read(peers[0],recv.us).latest_ms==25 && e.Read(peers[0],recv.us).samples==1);
    CHECK(!e.Observe(recv,42));CHECK(!e.Read(peers[0],recv.us+Estimator::ExpiryUs+1).available);
    e.SetPeers(peers);CHECK(e.Read(peers[0],recv.us).samples==1);
    send.us=2000000;recv.us=2020000;recv.local_port=1;
    CHECK(e.Observe(send,42));CHECK(!e.Observe(recv,42));recv.local_port=27016;
    CHECK(e.Observe(recv,42));CHECK(e.Read(peers[0],recv.us).average_ms==23);
    ++peers[0].generation;e.SetPeers(peers);CHECK(!e.Read(peers[0],recv.us).available);
    peers[1]=peers[0];peers[1].identity=456;e.SetPeers(peers);CHECK(!e.Observe(send,42));
    peers[1]={};e.SetPeers(peers);send.us=3000000;recv.us=2999000;
    CHECK(e.Observe(send,42));CHECK(!e.Observe(recv,42));recv.us=send.us+Estimator::MaxRttUs+1;
    CHECK(!e.Observe(recv,42));CHECK(!e.Read(peers[0],recv.us).available);
    send.us=20000000;recv.us=20010000;CHECK(e.Observe(send,42));CHECK(e.Observe(recv,42));
    peers={};e.SetPeers(peers);CHECK(!e.Read(send.remote,recv.us).available);
    std::printf("PASS passive latency: %u checks; synthetic_only=true\n",checks);
}
