#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "rf/raw_value_crypto.hpp"
#include "rf/raw_plain_frame.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
namespace {
#include "../src/native_decrypt_crc.inc"
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL raw_value_crypto: %s\n",#x);std::exit(1);}}while(0)
using namespace rf::wire;
u32 Crc(const u8* p,u32 n){u32 c=0xffffffff;for(u32 i=0;i<n;++i){c^=p[i];for(unsigned b=0;b<8;++b)c=(c>>1)^((c&1)?0xedb88320u:0u);}return ~c;}
std::vector<u8> Frame(u32 message,u32 size){std::vector<u8> p(size+12);std::memcpy(p.data()+4,&message,4);std::memcpy(p.data()+8,&size,4);return p;}
void Seal(std::vector<u8>& p){const auto crc=Crc(p.data()+4,static_cast<u32>(p.size()-4));std::memcpy(p.data(),&crc,4);}
int Read(void*,u64 at,void* to,u32 n){__try{std::memcpy(to,reinterpret_cast<void*>(at),n);return 1;}__except(EXCEPTION_EXECUTE_HANDLER){return 0;}}
}
int main(){
    CHECK(PrepareRawValueCrypto() && RawValueCryptoReady());
    const CipherValue16 key{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    CipherValue16 nonce{0,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
    const CipherValue16 known{0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
    std::array<u8,32> zero{};std::vector<u8> encrypted,decoded;
    CHECK(TransformCtrnwValues(key,nonce,zero.data(),16,encrypted));CHECK(std::memcmp(encrypted.data(),known.data(),16)==0);
    nonce[0]=0xff;nonce[1]=0;CHECK(TransformCtrnwValues(key,nonce,zero.data(),32,encrypted));
    auto second=nonce;second[0]=0;second[1]=1;std::vector<u8> expected;CHECK(TransformCtrnwValues(key,second,zero.data(),16,expected));
    CHECK(std::memcmp(encrypted.data()+16,expected.data(),16)==0); 
    nonce[0]=nonce[1]=0xff;CHECK(TransformCtrnwValues(key,nonce,zero.data(),16,encrypted));
    const auto retained=encrypted;CHECK(!TransformCtrnwValues(key,nonce,zero.data(),17,encrypted) && encrypted==retained);
    nonce[0]=nonce[1]=0;
    for(u32 size:{1u,15u,16u,17u,1232u,65536u,1024u*1024u}){
        std::vector<u8> input(size,0x39);CHECK(TransformCtrnwValues(key,nonce,input.data(),size,encrypted));
        CHECK(TransformCtrnwValues(key,nonce,encrypted.data(),size,decoded) && decoded==input);
    }
    for(auto message:{0x14u,0x27u,0x3du,0x18u}){
        auto plain=Frame(message,message==0x14?0xb0u:(message==0x3d?8u:(message==0x18?6u:4u)));
        if(message==0x18){plain[12]=1;plain[13]=1;}
        if(message==0x3d){const u32 id=0xc12;std::memcpy(plain.data()+16,&id,4);}Seal(plain);
        CHECK(TransformCtrnwValues(key,nonce,plain.data(),static_cast<u32>(plain.size()),encrypted));
        const auto before=encrypted;std::vector<u8> replacement{0xa5};
        const auto decision=InspectRawCipherValues(key,nonce,encrypted.data(),static_cast<u32>(encrypted.size()),native_decrypt_crc,replacement);
        const auto wanted=message==0x14?RawValueDecision::Pass:(message==0x27?RawValueDecision::Drop:(message==0x3d?RawValueDecision::Rewrite:RawValueDecision::Uncovered));
        CHECK(decision==wanted && encrypted==before);
        if(message==0x3d){
            CHECK(replacement.size()==encrypted.size() && replacement!=encrypted);
            CHECK(TransformCtrnwValues(key,nonce,replacement.data(),static_cast<u32>(replacement.size()),decoded));
            u32 id=0,crc=0;std::memcpy(&id,decoded.data()+16,4);std::memcpy(&crc,decoded.data(),4);
            CHECK(id==0xffffffffu && crc==Crc(decoded.data()+4,static_cast<u32>(decoded.size()-4)));
        }else CHECK(replacement.empty());
    }
    
    BsDefenseFacts animation_facts{};animation_facts.size=sizeof(animation_facts);animation_facts.version=1;
    animation_facts.available=BS_FACT_EQUIPMENT;animation_facts.equipment.now_ms=123456;
    animation_facts.equipment.detect_glitches=1;
    for(u32 message:{0x18u,0xcu}) {
        auto frame=Frame(message,message==0x18?6u:0x90u);
        if(message==0x18){frame[12]=1;frame[13]=1;}
        Seal(frame);CHECK(TransformCtrnwValues(key,nonce,frame.data(),static_cast<u32>(frame.size()),encrypted));
        const auto before=encrypted;ConnectionState candidate{};candidate.active=1;
        std::vector<u8> replacement;
        CHECK(InspectRawCipherValues(key,nonce,encrypted.data(),static_cast<u32>(encrypted.size()),native_decrypt_crc,replacement,&candidate,&animation_facts,u64{1}<<0x18)==
            (message==0x18?RawValueDecision::Pass:RawValueDecision::Uncovered));
        CHECK(encrypted==before && replacement.empty() && candidate.animation.count==(message==0x18?1u:0u));
        if(message==0xc)CHECK((candidate.profile.flags&0x20) && candidate.profile.online_id==0);
    }
    auto bad=Frame(0x14,0xb0);Seal(bad);bad[0]^=1;CHECK(TransformCtrnwValues(key,nonce,bad.data(),static_cast<u32>(bad.size()),encrypted));
    std::vector<u8> replacement;CHECK(InspectRawCipherValues(key,nonce,encrypted.data(),static_cast<u32>(encrypted.size()),native_decrypt_crc,replacement)==RawValueDecision::Unavailable && replacement.empty());
    std::array<bool,8> parallel_ok{};std::array<std::thread,8> threads;
    for(size_t i=0;i<threads.size();++i)threads[i]=std::thread([&,i]{
        std::vector<u8> a,b;std::array<u8,33> input{};input.fill(static_cast<u8>(i+1));
        parallel_ok[i]=TransformCtrnwValues(key,nonce,input.data(),33,a) && TransformCtrnwValues(key,nonce,a.data(),33,b) && std::memcmp(b.data(),input.data(),33)==0;
    });
    for(auto& thread:threads)thread.join();for(bool ok:parallel_ok)CHECK(ok);
    constexpr u64 base=0x140000000ull;
    CipherValue16 owned{};std::array<u64,3> provider{base+0x3a28240,reinterpret_cast<u64>(key.data()),16};
    std::array<u64,1> mode{base+0x3a85fe8};
    std::array<u64,3> algorithm{base+0x3a861c0,reinterpret_cast<u64>(provider.data()),reinterpret_cast<u64>(mode.data())};
    std::array<u64,2> wrapper{base+0x3a85c78,reinterpret_cast<u64>(algorithm.data())};
    CHECK(CopyCurrentCipherKey(&Read,nullptr,base,wrapper.data(),owned) && owned==key);
    provider[2]=0;CHECK(!CopyCurrentCipherKey(&Read,nullptr,base,wrapper.data(),owned) && owned==CipherValue16{});
    provider[2]=16;mode[0]=0;CHECK(!CopyCurrentCipherKey(&Read,nullptr,base,wrapper.data(),owned));
    CHECK(!CopyCurrentCipherKey(&Read,nullptr,base,reinterpret_cast<void*>(1),owned));
    std::printf("{\"suite\":\"raw_value_crypto\",\"checks\":%u,\"result\":\"PASS\",\"nist_aes128_block\":true,\"ctrnw_little_endian_low16\":true,\"roundtrip_limit_checked\":true,\"peer_facts_uncovered\":true,\"game_accessed\":false,\"live_validated\":false}\n",checks);
}
