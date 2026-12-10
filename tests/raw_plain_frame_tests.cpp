#include "rf/raw_plain_frame.hpp"
#include "rf/raw_receive_chain.hpp"
#include "rf/raw_presence_scheduler.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL raw_plain_frame %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
using rf::wire::PlainFrameStatus;
std::array<u32,256> FixtureTable() {
    std::array<u32,256> table{};
    for(u32 i=0;i<256;++i){u32 v=i;for(unsigned b=0;b<8;++b)v=(v>>1)^((v&1)?0xedb88320u:0);table[i]=v;}
    return table;
}
u32 BitReference(const u8* bytes,u32 n) {
    u32 v=0xffffffffu;for(u32 i=0;i<n;++i){v^=bytes[i];for(unsigned j=0;j<8;++j)v=(v>>1)^((v&1)?0xedb88320u:0);}
    return ~v;
}
std::vector<u8> Frame(u32 message,u32 n) {
    std::vector<u8> out(12+n);std::memcpy(out.data()+4,&message,4);std::memcpy(out.data()+8,&n,4);return out;
}
struct EnvelopeCodec final:rf::RawWireCodec {
    std::array<u32,256> table=FixtureTable();unsigned decodes=0,encodes=0;
    bool Decode(const rf::RawCodecContext&,const u8* wire,u32 n,u32,rf::RawDecoded& out) override {
        ++decodes;if(n<3)return false;rf::wire::OriginalPlainFrame frame;
        
        
        if(rf::wire::ParseOriginalPlainFrame(wire+3,n-3,frame)!=PlainFrameStatus::Ok)return false;
        out.message=frame.message;out.payload.assign(frame.payload,frame.payload+frame.payload_size);return true;
    }
    bool Encode(const rf::RawCodecContext&,const u8* wire,u32 n,const rf::RawDecoded&,const std::vector<u8>& payload,std::vector<u8>& out) override {
        ++encodes;std::vector<u8> rebuilt;
        if(rf::wire::RebuildOriginalPlainFrame(wire+3,n-3,payload.data(),static_cast<u32>(payload.size()),table,rebuilt)!=PlainFrameStatus::Ok)return false;
        std::vector<u8> result(wire,wire+3);result.insert(result.end(),rebuilt.begin(),rebuilt.end());out.swap(result);return true;
    }
};
u8 Original(void*,u8*,u32,u32*,u64*,u32){return 1;}
}
int main() {
    const auto table=FixtureTable();
    const u8 known[]{'1','2','3','4','5','6','7','8','9'};
    u32 digest=0;
    CHECK(rf::wire::OriginalFrameChecksum(known,9,table,digest)==PlainFrameStatus::Ok && digest==0xcbf43926u);
    CHECK(rf::wire::OriginalFrameChecksum(nullptr,0,table,digest)==PlainFrameStatus::Ok && digest==0);
    digest=9;CHECK(rf::wire::OriginalFrameChecksum(nullptr,1,table,digest)==PlainFrameStatus::InvalidBounds && digest==0);
    for(u32 n=0;n<129;++n) {
        auto plain=Frame(0x3d,n);for(u32 i=0;i<n;++i)plain[12+i]=static_cast<u8>(i*31+n);
        rf::wire::OriginalPlainFrame parsed{};
        CHECK(rf::wire::ParseOriginalPlainFrame(plain.data(),static_cast<u32>(plain.size()),parsed)==PlainFrameStatus::Ok);
        CHECK(parsed.message==0x3d && parsed.payload_size==n && parsed.payload==plain.data()+12);
        std::vector<u8> rebuilt{8,9};
        CHECK(rf::wire::RebuildOriginalPlainFrame(plain.data(),static_cast<u32>(plain.size()),plain.data()+12,n,table,rebuilt)==PlainFrameStatus::Ok);
        u32 crc=0;std::memcpy(&crc,rebuilt.data(),4);
        CHECK(crc==BitReference(rebuilt.data()+4,static_cast<u32>(rebuilt.size())-4));
        CHECK(std::memcmp(rebuilt.data()+4,plain.data()+4,plain.size()-4)==0);
        const auto before=rebuilt;
        CHECK(rf::wire::RebuildOriginalPlainFrame(plain.data(),static_cast<u32>(plain.size()),nullptr,n+1,table,rebuilt)==PlainFrameStatus::SizeChanged);
        CHECK(rebuilt==before);
        if(n){CHECK(rf::wire::RebuildOriginalPlainFrame(plain.data(),static_cast<u32>(plain.size()),nullptr,n,table,rebuilt)==PlainFrameStatus::InvalidBounds);CHECK(rebuilt==before);}
        plain[8]^=1;parsed.message=9;
        CHECK(rf::wire::ParseOriginalPlainFrame(plain.data(),static_cast<u32>(plain.size()),parsed)==PlainFrameStatus::LengthMismatch);
        CHECK(!parsed.payload && parsed.message==0 && parsed.payload_size==0);
    }
    rf::wire::OriginalPlainFrame missing{};auto small=Frame(1,0);
    for(u32 n=0;n<12;++n)CHECK(rf::wire::ParseOriginalPlainFrame(small.data(),n,missing)==PlainFrameStatus::InvalidBounds);
    auto codec=std::make_shared<EnvelopeCodec>();int object=0;
    auto chain=std::make_shared<rf::RawReceiveChain>(rf::RawBinding{&object,&Original,1,std::make_shared<int>(1),codec});
    const rf::handoff::PeerIdentity identity{77,9};
    CHECK(chain->ReplaceSession({1,2,3,4},&identity,1)==rf::handoff::Status::Ok);CHECK(rf::PublishRawChain(chain));
    auto plain=Frame(0x3d,8);u32 denied=0xc12;std::memcpy(plain.data()+16,&denied,4);
    std::vector<u8> wire{0x40,0x12,0x34};wire.insert(wire.end(),plain.begin(),plain.end());const auto before=wire;
    u32 received=static_cast<u32>(wire.size());u64 sender=77;bool required=false;
    auto* call=rf::AcquireRawCall(&object,&required);CHECK(call && required);
    CHECK(rf::InspectRawCall(call,wire.data(),received,&received,&sender,0,1)==1);
    CHECK(rf::RawCallDecision(call)==BS_MODIFY);rf::ReleaseRawCall(call);
    CHECK(codec->decodes==1 && codec->encodes==1 && received==wire.size());
    CHECK(std::memcmp(wire.data(),before.data(),3)==0);
    u32 changed=0,crc=0;std::memcpy(&changed,wire.data()+19,4);std::memcpy(&crc,wire.data()+3,4);
    CHECK(changed==0xffffffffu && crc==BitReference(wire.data()+7,received-7));
    CHECK(rf::StopPublishedRawChain(0));
    std::printf("original_plain_frame PASS checks=%u native_crypto=false identity_transform_fixture=true game_accessed=false\n",checks);
}
