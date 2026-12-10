#include "rf/raw_cipher_call.hpp"
#include "rf/owned_snapshot_registry.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
namespace {
unsigned checks=0;
#define CHECK(x) do {++checks;if(!(x)){std::fprintf(stderr,"FAIL cipher call %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
struct Fixture {const u8* input=nullptr;u32 capacity=0;u64 length=0;std::array<u8,16> nonce{};std::int32_t status=0;unsigned calls=0;bool raises=false;};
std::int32_t Mock(void* object,u8* output,u32 capacity,const u8* input,u64 length,const u8* nonce,u64 nonce_size) {
    auto& f=*static_cast<Fixture*>(object);++f.calls;
    CHECK(input==f.input);CHECK(capacity==f.capacity);CHECK(length==f.length);CHECK(nonce_size==16);
    CHECK(std::memcmp(nonce,f.nonce.data(),16)==0);
    for(u32 i=0;i<capacity;++i)CHECK(output[i]==0);
    output[0]=0xa5;if(f.raises)throw std::runtime_error("own fixture");return f.status;
}
}
int main() {
    using namespace rf::wire;using S=CipherCallStatus;
    const u64 member=0x8877665544332211ull;
    const auto nonce=OriginalCipherNonce(0xabcd,member);
    const std::array<u8,16> expected{0,0,0xcd,0xab,0,0,0,0,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88};CHECK(nonce==expected);
    std::array<u8,23> wire{};wire[1]=0xcd;wire[2]=0xab;
    Fixture f{wire.data()+3,20,20,nonce};OriginalCipherCall call{&f,Mock};std::vector<u8> out{9,8};
    CHECK(DecryptOriginalRange(call,wire.data(),23,21,21,member,out)==S::Ok);CHECK(out.size()==20);CHECK(out[0]==0xa5);
    for(u32 i=1;i<out.size();++i)CHECK(out[i]==0);
    const auto saved=out;const unsigned calls=f.calls;
    CHECK(DecryptOriginalRange(call,wire.data(),23,20,21,member,out)==S::InvalidBounds);
    CHECK(DecryptOriginalRange(call,wire.data(),23,21,20,member,out)==S::InvalidBounds);
    CHECK(DecryptOriginalRange(call,wire.data(),6,21,21,member,out)==S::InvalidBounds);
    CHECK(DecryptOriginalRange(call,nullptr,23,21,21,member,out)==S::InvalidBounds);
    CHECK(f.calls==calls);CHECK(out==saved);
    f.status=-1;CHECK(DecryptOriginalRange(call,wire.data(),23,21,21,member,out)==S::CipherFailure);CHECK(out==saved);
    f.status=7;CHECK(DecryptOriginalRange(call,wire.data(),23,21,21,member,out)==S::Ok);CHECK(out.size()==20);
    f.raises=true;CHECK(DecryptOriginalRange(call,wire.data(),23,21,21,member,out)==S::CipherFailure);CHECK(out==saved);f.raises=false;
    CHECK(DecryptOriginalRange({},wire.data(),23,21,21,member,out)==S::Unavailable);CHECK(out==saved);
    std::array<u8,17> plain{};const u32 payload=5;std::memcpy(plain.data()+8,&payload,4);
    f.input=plain.data();f.capacity=33;f.length=17;
    CHECK(EncryptOriginalRange(call,plain.data(),17,0xabcd,member,out)==S::Ok);CHECK(out.size()==33);
    const auto encrypted=out;f.status=-99;
    CHECK(EncryptOriginalRange(call,plain.data(),17,0xabcd,member,out)==S::CipherFailure);CHECK(out==encrypted);
    plain[8]=6;const unsigned before=f.calls;
    CHECK(EncryptOriginalRange(call,plain.data(),17,0xabcd,member,out)==S::InvalidBounds);CHECK(f.calls==before);CHECK(out==encrypted);
    CHECK(EncryptOriginalRange(call,nullptr,17,0xabcd,member,out)==S::InvalidBounds);
    std::printf("original_cipher_call: %u checks PASS (owned mock only)\n",checks);
}
