#include "rf/raw_receive_chain.hpp"
#include "rf/raw_presence_scheduler.hpp"
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <thread>
#include <stdexcept>
namespace {
std::atomic<unsigned> checks{0};
#define CHECK(x) do {++checks;if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}} while(0)
using rf::handoff::Status;
struct Codec final:rf::RawWireCodec {
    rf::RawCodecContext selected{};
    u64 expected_epoch=1,expected_lobby=2,expected_host=3;
    bool fail_encode=false,throw_decode=false;u32 message=0x3d;unsigned decodes=0,encodes=0;
    bool Decode(const rf::RawCodecContext& context,const u8* p,u32 n,u32,rf::RawDecoded& out) override {
        selected=context;
        CHECK(context.session.epoch==expected_epoch && context.session.lobby==expected_lobby && context.session.host==expected_host && context.session.local_identity==4);
        if(throw_decode)throw std::runtime_error("owned fixture decode failure");
        ++decodes;if(n!=9)return false;
        out.message=message;out.payload.assign(p+1,p+n);return true;
    }
    bool Encode(const rf::RawCodecContext& context,const u8*,u32,const rf::RawDecoded&,const std::vector<u8>& p,std::vector<u8>& out) noexcept override {
        CHECK(context.peer.steam_id==selected.peer.steam_id && context.peer.transport==selected.peer.transport &&
              context.caller_session_tag==selected.caller_session_tag);
        ++encodes;if(fail_encode)return false;
        out.assign(1,0x40);out.insert(out.end(),p.begin(),p.end());return true;
    }
};
u8 Original(void*,u8*,u32,u32*,u64*,u32){return 1;}
void IngressPolicy() {
    using rf::RawIngressStatus;
    std::array<u8,rf::CtStrictRawWireLimit+1> bytes{};
    CHECK(rf::CheckRawIngress(nullptr,8,7)==RawIngressStatus::InvalidBounds);
    CHECK(rf::CheckRawIngress(bytes.data(),8,9)==RawIngressStatus::InvalidBounds);
    CHECK(rf::CheckRawIngress(bytes.data(),8,0)==RawIngressStatus::InvalidBounds);
    CHECK(rf::CheckRawIngress(bytes.data(),static_cast<u32>(bytes.size()),rf::CtStrictRawWireLimit,{rf::CtStrictRawWireLimit,true})==RawIngressStatus::Ok);
    CHECK(rf::CheckRawIngress(bytes.data(),static_cast<u32>(bytes.size()),rf::CtStrictRawWireLimit+1,{rf::CtStrictRawWireLimit,true})==RawIngressStatus::OverLimit);
    CHECK(rf::CheckRawIngress(bytes.data(),8,7,{0,true})==RawIngressStatus::InvalidPolicy);
    CHECK(rf::CheckRawIngress(bytes.data(),8,7,{rf::handoff::MaxPayload+1,true})==RawIngressStatus::InvalidPolicy);
    CHECK(rf::CheckRawIngress(bytes.data(),static_cast<u32>(bytes.size()),rf::CtStrictRawWireLimit+1)==RawIngressStatus::Ok);
    constexpr u8 prefix[]{0x4e,0x58,0x52,0x56,0x05,0x84,0x0f};
    std::memcpy(bytes.data(),prefix,sizeof(prefix));
    for(u32 n=1;n<7;++n)CHECK(rf::CheckRawIngress(bytes.data(),n,n)==RawIngressStatus::Ok);
    CHECK(rf::CheckRawIngress(bytes.data(),7,7)==RawIngressStatus::DeniedPrefix);
    CHECK(rf::CheckRawIngress(bytes.data(),8,8)==RawIngressStatus::DeniedPrefix);
    CHECK(rf::CheckRawIngress(bytes.data(),7,7,{rf::DefaultRawWireLimit,false})==RawIngressStatus::Ok);
    for(u32 i=0;i<7;++i) {
        bytes[i]^=1;
        CHECK(rf::CheckRawIngress(bytes.data(),7,7)==RawIngressStatus::Ok);
        bytes[i]^=1;
    }
}
struct PresenceFixture {
    std::map<u64,u64> cells;
    unsigned reads=0;
    static constexpr u64 Base=0x100000,World=0x200000,Table=0x300000,Actor=0x400000,Data=0x500000;
    PresenceFixture() {
        cells[Base+rf::SupplementWorldRva]=World;cells[World+0x40]=Table;cells[Table]=0x600000;
        for(u64 i=1;i<=5;++i)cells[Table+i*0x38]=0;
        cells[Actor+0x1fa0]=Data;cells[Data+0x18]=0;
    }
    static int Read(void* context,u64 address,void* out,u32 size) {
        auto& f=*static_cast<PresenceFixture*>(context);++f.reads;
        const auto at=f.cells.find(address);
        if(at==f.cells.end() || size>8)return 0;
        std::memcpy(out,&at->second,size);return 1;
    }
};
void FixturePresence(bool present) {
    rf::ResetRawSupplement();PresenceFixture fixture;
    if(present)fixture.cells[PresenceFixture::Table+0x38]=PresenceFixture::Actor;
    rf::PollRawSupplement(&PresenceFixture::Read,&fixture,PresenceFixture::Base);
    CHECK(rf::RawSupplementActive()==present);
}
void PresenceSchedulerTests() {
    rf::RawPresenceScheduler scheduler;PresenceFixture f;
    CHECK(!scheduler.Active(0));
    CHECK(scheduler.Poll(0,&PresenceFixture::Read,&f,PresenceFixture::Base)==rf::PresenceState::Absent);
    f.cells[PresenceFixture::Table+0x38]=PresenceFixture::Actor;
    const auto reads=f.reads;
    CHECK(scheduler.Poll(499,&PresenceFixture::Read,&f,PresenceFixture::Base)==rf::PresenceState::Absent && f.reads==reads);
    CHECK(scheduler.Poll(500,&PresenceFixture::Read,&f,PresenceFixture::Base)==rf::PresenceState::Present);
    CHECK(scheduler.Active(500)); 
    CHECK(scheduler.Active(1499) && !scheduler.Active(1500));
    f.cells[PresenceFixture::Table+0x38]=0;
    CHECK(scheduler.Poll(1000,&PresenceFixture::Read,&f,PresenceFixture::Base)==rf::PresenceState::Absent);
    CHECK(!scheduler.Active(1000));
    f.cells[PresenceFixture::Table+0x38]=PresenceFixture::Actor;
    f.cells.erase(PresenceFixture::Data+0x18);
    CHECK(scheduler.Poll(1500,&PresenceFixture::Read,&f,PresenceFixture::Base)==rf::PresenceState::Unavailable);
    CHECK(!scheduler.Active(1500));
    f.cells[PresenceFixture::Data+0x18]=1;f.cells[PresenceFixture::Table]=0;
    CHECK(scheduler.Poll(2000,&PresenceFixture::Read,&f,PresenceFixture::Base)==rf::PresenceState::Absent);
    scheduler.Reset();CHECK(!scheduler.Active(2000));
}
int object;
std::shared_ptr<rf::RawReceiveChain> Make(const std::shared_ptr<Codec>& codec) {
    auto chain=std::make_shared<rf::RawReceiveChain>(rf::RawBinding{&object,&Original,9,std::make_shared<int>(4),codec});
    const rf::handoff::PeerIdentity peers[]{{77,9},{88,10}};
    CHECK(chain->ReplaceSession({1,2,3,4},peers,2)==Status::Ok);
    CHECK(rf::PublishRawChain(chain));return chain;
}
std::array<u8,16> Wire() {std::array<u8,16>w{};w[0]=0x40;u32 id=0xc12;std::memcpy(w.data()+5,&id,4);return w;}
rf::RawCall* Acquire(u64 tag=0){bool required=false;auto* c=rf::AcquireRawCall(&object,&required,tag);CHECK(required && c);return c;}
}
int main(){
    PresenceSchedulerTests();IngressPolicy();
    {
        auto pending_codec=std::make_shared<Codec>();
        auto pending=std::make_shared<rf::RawReceiveChain>(rf::RawBinding{
            &object,&Original,9,std::make_shared<int>(4),pending_codec});
        CHECK(pending->valid());
        CHECK(!rf::PublishRawChain(pending));
        bool required=true;
        CHECK(!rf::AcquireRawCall(&object,&required) && !required);
        CHECK(pending->ReplaceSession({1,2,0,4},nullptr,0)==Status::Invalid);
        CHECK(!rf::PublishRawChain(pending));
        CHECK(pending->ReplaceSession({1,2,3,4},nullptr,0)==Status::Ok);
        CHECK(pending->InvalidateSession(1,2)==Status::Ok);
        CHECK(!rf::PublishRawChain(pending));
        CHECK(pending->ReplaceSession({2,2,3,4},nullptr,0)==Status::Ok);
        CHECK(rf::PublishRawChain(pending));
        CHECK(rf::StopPublishedRawChain(0));
        CHECK(!rf::PublishRawChain(pending));
        CHECK(pending_codec->decodes==0 && pending_codec->encodes==0);
    }
    FixturePresence(true);
    auto codec=std::make_shared<Codec>();auto chain=Make(codec);
    
    
    for(u8 header:{u8{0},u8{1},u8{2},u8{3},u8{4},u8{7},u8{0x42}}) {
        auto control=Wire();control[0]=header;const auto before=control;
        u32 n=header==0x42?6u:2u;u64 source=77;auto* ticket=Acquire();
        const auto decodes=codec->decodes,encodes=codec->encodes;
        const bool allowed=header==2 || header==3;
        CHECK(rf::InspectRawCall(ticket,control.data(),16,&n,&source,0,1)==(allowed?1u:0u));
        CHECK(n==(allowed?2u:0u) && control==before);
        CHECK(rf::RawCallDecision(ticket)==static_cast<u32>(allowed?BS_ALLOW:BS_DROP));
        CHECK(codec->decodes==decodes && codec->encodes==encodes);
        rf::ReleaseRawCall(ticket);
    }
    {
        auto control=Wire();control[0]=2;u32 n=1;u64 source=77;auto* ticket=Acquire();
        CHECK(rf::InspectRawCall(ticket,control.data(),16,&n,&source,0,1)==0 && n==0);
        rf::ReleaseRawCall(ticket);
        n=2;source=99;ticket=Acquire();
        CHECK(rf::InspectRawCall(ticket,control.data(),16,&n,&source,0,1)==0 && n==0);
        rf::ReleaseRawCall(ticket);
    }
    {
        
        
        std::array<u8,rf::CtStrictRawWireLimit+1> denied{};denied[0]=0x40;
        for(unsigned mode=0;mode<2;++mode) {
            if(mode) {const u8 prefix[]{0x4e,0x58,0x52,0x56,0x05,0x84,0x0f};
                std::memcpy(denied.data(),prefix,sizeof(prefix));}
            const auto before=denied;
            const auto decodes=codec->decodes,encodes=codec->encodes;
            for(unsigned repeat=0;repeat<64;++repeat) {
                u32 n=mode?7u:static_cast<u32>(denied.size());u64 source=77;auto* ticket=Acquire();
                CHECK(rf::InspectRawCall(ticket,denied.data(),static_cast<u32>(denied.size()),&n,&source,0,1)==0 && n==0);
                CHECK(rf::RawCallDecision(ticket)==BS_DROP && denied==before);
                rf::ReleaseRawCall(ticket);
            }
            CHECK(codec->decodes==decodes && codec->encodes==encodes);
        }
    }
    CHECK(rf::StopPublishedRawChain(0));FixturePresence(false);chain=Make(codec);
    { std::array<u8,rf::CtStrictRawWireLimit+1> control{};control[0]=2;
      u32 n=static_cast<u32>(control.size());u64 source=77;auto* ticket=Acquire();
      CHECK(rf::InspectRawCall(ticket,control.data(),n,&n,&source,0,1)==1 && n==control.size());
      rf::ReleaseRawCall(ticket); }
    auto wire=Wire();u32 length=9;u64 sender=77;auto* call=Acquire(0x1122334455667788ull);
    CHECK(rf::RawCallOriginal(call)==&Original);
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==1);
    u32 rewritten=0;std::memcpy(&rewritten,wire.data()+5,4);CHECK(rewritten==0xffffffffu && codec->encodes==1);
    CHECK(!chain->StopAndDrain(0)); 
    rf::ReleaseRawCall(call);
    CHECK(codec->selected.peer.steam_id==77 && codec->selected.peer.transport==9);
    CHECK(codec->selected.caller_session_tag==0x1122334455667788ull);
    wire=Wire();length=9;sender=88;call=Acquire(0x8877665544332211ull);
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==1);
    CHECK(codec->selected.peer.steam_id==88 && codec->selected.peer.transport==10);
    CHECK(codec->selected.caller_session_tag==0x8877665544332211ull);
    rf::ReleaseRawCall(call);sender=77;
    wire=Wire();const auto original=wire;codec->fail_encode=true;length=9;call=Acquire();
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==0 && length==0 && wire==original);
    rf::ReleaseRawCall(call);codec->fail_encode=false;
    codec->throw_decode=true;wire=Wire();length=9;call=Acquire();
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==0 && length==0);
    rf::ReleaseRawCall(call);codec->throw_decode=false;
    call=Acquire();const auto decode_count=codec->decodes;
    CHECK(rf::InspectRawCall(call,nullptr,0,nullptr,nullptr,0,0)==0 && codec->decodes==decode_count);
    rf::ReleaseRawCall(call);
    
    call=Acquire();auto future=std::async(std::launch::async,[&]{
        rf::handoff::PeerHandle h;CHECK(chain->OpenPeer(1,2,{77,9},h)==Status::Ok);
        CHECK(chain->ClosePeer(h)==Status::Ok);CHECK(chain->OpenPeer(1,2,{77,9},h)==Status::Ok);
    });future.get();length=9;wire=Wire();
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==0 && length==0 && codec->decodes==decode_count);
    rf::ReleaseRawCall(call);
    
    std::promise<void> entered,finish;auto finish_signal=finish.get_future();
    std::thread receiver([&]{auto* ticket=Acquire();entered.set_value();finish_signal.wait();
        u32 n=9;u64 s=77;auto w=Wire();CHECK(rf::InspectRawCall(ticket,w.data(),16,&n,&s,0,1)==0 && n==0);rf::ReleaseRawCall(ticket);});
    entered.get_future().wait();CHECK(!rf::StopPublishedRawChain(0));
    bool required_during_drain=false;
    CHECK(!rf::AcquireRawCall(&object,&required_during_drain) && required_during_drain);
    CHECK(!rf::PublishRawChain(chain));
    const std::weak_ptr<Codec> retained=codec;auto terminal=chain;
    chain.reset();codec.reset();CHECK(!retained.expired());
    finish.set_value();receiver.join();CHECK(rf::StopPublishedRawChain(50));
    CHECK(!rf::PublishRawChain(terminal)); 
    terminal.reset();CHECK(retained.expired());
    
    codec=std::make_shared<Codec>();chain=Make(codec);call=Acquire();wire=Wire();length=9;sender=99;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==0 && length==0);rf::ReleaseRawCall(call);
    call=Acquire();wire=Wire();length=9;sender=77;
    CHECK(rf::InspectRawCall(call,wire.data(),8,&length,&sender,0,1)==0 && length==0);rf::ReleaseRawCall(call);
    codec->message=0x12;call=Acquire();wire=Wire();length=9;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==0 && length==0);rf::ReleaseRawCall(call);
    CHECK(rf::StopPublishedRawChain(0));
    
    
    codec=std::make_shared<Codec>();chain=Make(codec);call=Acquire();
    CHECK(chain->InvalidateSession(1,2)==Status::Unavailable); 
    auto wrong_leave=std::async(std::launch::async,[&]{
        CHECK(rf::InvalidatePublishedRawSession(chain,1,0)==Status::Invalid);
        CHECK(rf::InvalidatePublishedRawSession(chain,1,999)==Status::Stale);
    });wrong_leave.get();
    wire=Wire();length=9;sender=77;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==1);
    rf::ReleaseRawCall(call);call=Acquire();
    auto leave=std::async(std::launch::async,[&]{return rf::InvalidatePublishedRawSession(chain,1,2);});
    CHECK(leave.get()==Status::Ok);
    wire=Wire();length=9;sender=77;const auto before_leave=codec->decodes;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==0 && length==0);
    rf::ReleaseRawCall(call);
    rf::handoff::PeerHandle absent;
    CHECK(chain->OpenPeer(1,2,{77,9},absent)==Status::Unavailable);
    const rf::handoff::PeerIdentity returning[]{{77,9}};
    CHECK(chain->ReplaceSession({1,2,3,4},returning,1)==Status::Stale);
    call=Acquire();CHECK(rf::RawCallOriginal(call)==&Original);
    wire=Wire();length=9;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==0 && length==0 && codec->decodes==before_leave);
    rf::ReleaseRawCall(call);
    CHECK(chain->ReplaceSession({2,3,3,4},returning,1)==Status::Ok);
    codec->expected_epoch=2;codec->expected_lobby=3;call=Acquire();wire=Wire();length=9;
    auto late_leave=std::async(std::launch::async,[&]{
        CHECK(rf::InvalidatePublishedRawSession(chain,1,3)==Status::Stale); 
        auto unrelated=std::make_shared<rf::RawReceiveChain>(rf::RawBinding{&object,&Original,9,std::make_shared<int>(4),codec});
        CHECK(rf::InvalidatePublishedRawSession(unrelated,2,3)==Status::Stale);
        return rf::InvalidatePublishedRawSession(chain,1,2);
    });
    CHECK(late_leave.get()==Status::Stale);
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==1 && codec->selected.session.epoch==2);
    rf::ReleaseRawCall(call);CHECK(rf::StopPublishedRawChain(0));
    CHECK(chain->InvalidateSession(2,3)==Status::Stopped);
    CHECK(rf::InvalidatePublishedRawSession(chain,2,3)==Status::Unavailable);
    
    
    codec=std::make_shared<Codec>();chain=Make(codec);call=Acquire();
    const auto before_migration=codec->decodes;
    auto migrate=std::async(std::launch::async,[&]{
        CHECK(chain->ReplaceSession({1,2,88,4},returning,1)==Status::Stale);
        return chain->ReplaceSession({2,2,88,4},returning,1);
    });
    CHECK(migrate.get()==Status::Ok);
    wire=Wire();const auto before_migration_wire=wire;length=9;sender=77;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==0 && length==0);
    CHECK(codec->decodes==before_migration && wire==before_migration_wire);
    rf::ReleaseRawCall(call);
    codec->expected_epoch=2;codec->expected_host=88;call=Acquire();wire=Wire();length=9;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==1);
    CHECK(codec->selected.session.host==88 && codec->selected.session.lobby==2);
    rf::ReleaseRawCall(call);
    
    CHECK(rf::InvalidatePublishedRawSession(chain,1,2)==Status::Stale);
    call=Acquire();wire=Wire();length=9;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==1);
    rf::ReleaseRawCall(call);CHECK(rf::StopPublishedRawChain(0));
    
    
    
    codec=std::make_shared<Codec>();chain=Make(codec);
    rf::handoff::PeerHandle preceding;
    CHECK(chain->OpenPeer(1,2,{77,9},preceding)==Status::Ok);
    call=Acquire();const auto before_reincarnation=codec->decodes;
    auto reincarnate=std::async(std::launch::async,[&]{
        CHECK(chain->ReplaceSession({2,2,3,4},returning,1)==Status::Ok);
        return chain->ClosePeer(preceding);
    });
    CHECK(reincarnate.get()==Status::Stale);
    wire=Wire();length=9;sender=77;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==0 && length==0);
    CHECK(codec->decodes==before_reincarnation);
    rf::ReleaseRawCall(call);
    CHECK(rf::InvalidatePublishedRawSession(chain,1,2)==Status::Stale);
    codec->expected_epoch=2;call=Acquire();wire=Wire();length=9;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==1);
    CHECK(codec->selected.peer.epoch==2 &&
          codec->selected.peer.generation!=preceding.key().generation);
    rf::ReleaseRawCall(call);
    
    
    call=Acquire();
    auto late_join=std::async(std::launch::async,[&]{
        auto output=preceding;
        CHECK(chain->OpenPeer(1,2,{77,9},output)==Status::Stale && !output.valid());
        output=preceding;
        CHECK(chain->OpenPeer(2,99,{77,9},output)==Status::Stale && !output.valid());
        output=preceding;
        CHECK(chain->OpenPeer(0,2,{77,9},output)==Status::Invalid && !output.valid());
        output=preceding;
        CHECK(chain->OpenPeer(2,0,{77,9},output)==Status::Invalid && !output.valid());
    });
    late_join.get();wire=Wire();length=9;
    CHECK(rf::InspectRawCall(call,wire.data(),16,&length,&sender,0,1)==1);
    rf::ReleaseRawCall(call);
    rf::handoff::PeerHandle joined;
    CHECK(chain->OpenPeer(2,2,{77,9},joined)==Status::Ok && joined.key().epoch==2);
    CHECK(joined.key().generation>preceding.key().generation);
    CHECK(chain->ClosePeer(preceding)==Status::Stale);
    CHECK(rf::StopPublishedRawChain(0));
    CHECK(chain->OpenPeer(2,2,{77,9},joined)==Status::Stopped && !joined.valid());
    std::printf("owned_raw_receive_chain PASS checks=%u native_crypto=false game_accessed=false\n",checks.load());
}
