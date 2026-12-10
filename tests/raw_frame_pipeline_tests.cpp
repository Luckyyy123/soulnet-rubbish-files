#include "rf/raw_frame_pipeline.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL pipeline %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
struct Fixture {bool encrypt=false,fail=false,bad_length=false;unsigned calls=0;u64 member=0;};
std::int32_t Transform(void* object,u8* out,u32 capacity,const u8* in,u64 length,const u8* nonce,u64 nonce_size) {
    auto& f=*static_cast<Fixture*>(object);++f.calls;CHECK(nonce_size==16);u64 member=0;std::memcpy(&member,nonce+8,8);CHECK(member==f.member);
    CHECK(capacity==length+(f.encrypt?16:0));
    
    for(u32 i=0;i<length;++i)out[i]=in[i]^0x5a;
    if(f.encrypt)for(u32 i=static_cast<u32>(length);i<capacity;++i)out[i]=0xee;
    if(f.bad_length)out[8]^=1;
    return f.fail?-1:3;
}
}
int main(){
    using namespace rf::wire;using S=FramePipelineStatus;
    std::array<u32,256> table{};for(u32 i=0;i<256;++i){u32 v=i;for(unsigned b=0;b<8;++b)v=(v>>1)^((v&1)?0xedb88320u:0);table[i]=v;}
    for(u32 n=0;n<=96;++n){
        std::vector<u8> plain(12+n);const u32 message=0x3d;std::memcpy(plain.data()+4,&message,4);std::memcpy(plain.data()+8,&n,4);
        for(u32 i=0;i<n;++i)plain[12+i]=static_cast<u8>(i);
        std::vector<u8> wire(3+plain.size());wire[0]=0x40;wire[1]=0x34;wire[2]=0x12;for(u32 i=0;i<plain.size();++i)wire[3+i]=plain[i]^0x5a;
        Fixture dec{false,false,false,0,0x12345678},enc{true,false,false,0,0x12345678};OriginalFrameTransaction transaction;
        std::vector<u8> output{1,2};CHECK(transaction.Reencode({&enc,Transform},nullptr,0,table,output)==S::NotDecoded);
        CHECK(transaction.Decode({&dec,Transform},wire.data(),static_cast<u32>(wire.size()),1000,1000,dec.member)==S::Ok);
        CHECK(transaction.decoded());CHECK(transaction.message()==message);CHECK(transaction.payload_size()==n);
        CHECK(std::memcmp(transaction.payload(),plain.data()+12,n)==0);
        std::vector<u8> edited(n,0xab);CHECK(transaction.Reencode({&enc,Transform},edited.data(),n,table,output)==S::Ok);
        CHECK(output.size()==wire.size());CHECK(std::memcmp(output.data(),wire.data(),3)==0);
        std::vector<u8> rebuilt;CHECK(RebuildOriginalPlainFrame(plain.data(),static_cast<u32>(plain.size()),edited.data(),n,table,rebuilt)==PlainFrameStatus::Ok);
        for(u32 i=0;i<rebuilt.size();++i)CHECK(output[3+i]==static_cast<u8>(rebuilt[i]^0x5a));
        const auto saved=output;enc.fail=true;CHECK(transaction.Reencode({&enc,Transform},edited.data(),n,table,output)==S::CipherFailure);CHECK(output==saved);enc.fail=false;
        CHECK(transaction.Reencode({&enc,Transform},edited.data(),n+1,table,output)==S::InvalidFrame);CHECK(output==saved);
        dec.bad_length=true;CHECK(transaction.Decode({&dec,Transform},wire.data(),static_cast<u32>(wire.size()),1000,1000,dec.member)==S::InvalidFrame);
        CHECK(!transaction.decoded());CHECK(transaction.payload()==nullptr);CHECK(transaction.message()==0);
        CHECK(transaction.Reencode({&enc,Transform},edited.data(),n,table,output)==S::NotDecoded);CHECK(output==saved);
    }
    OriginalFrameTransaction t;CHECK(t.Decode({},nullptr,0,0,0,0)==S::InvalidFrame);
    std::printf("original_frame_pipeline: %u checks PASS (owned reversible fixture only)\n",checks);
}
