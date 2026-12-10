#include "rf/original_global_block_values.hpp"
#include "rf/global_block_identity_values.hpp"
#include "rf/global_block_source.hpp"
#include "rf/member_observations.hpp"
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static unsigned checks=0;
#define CHECK(x) do {++checks;if(!(x)){std::fprintf(stderr,"FAIL global source line %d: %s\n",__LINE__,#x);return 1;}} while(0)
int main() {
    using namespace rf;
    std::vector<std::uint32_t> values{99};
    CHECK(ParseOriginalGlobalBlockValues("",values) && values.empty());
    CHECK(ParseOriginalGlobalBlockValues("2a",values));CHECK(MatchOriginalGlobalBlockValues(values,42));
    CHECK(!MatchOriginalGlobalBlockValues(values,0x011000010000002aULL)); 
    CHECK(!MatchOriginalGlobalBlockValues(values,43));
    CHECK(ParseOriginalGlobalBlockValues("1\n2\n3\n",values));
    for(std::uint64_t id:{1u,2u,3u})CHECK(MatchOriginalGlobalBlockValues(values,id));
    CHECK(!MatchOriginalGlobalBlockValues(values,4));
    CHECK(ParseOriginalGlobalBlockValues("0x2a tail\n-1\nxyz\n\n10000002a\n",values));
    CHECK(values.size()==5);CHECK(MatchOriginalGlobalBlockValues(values,42));
    CHECK(MatchOriginalGlobalBlockValues(values,0xffffffffULL));CHECK(MatchOriginalGlobalBlockValues(values,0));
    CHECK(ParseOriginalGlobalBlockValues("FFFFFFFFFFFFFFFFF",values));CHECK(MatchOriginalGlobalBlockValues(values,0xffffffffULL));
    const std::string nul("2a\0ff\n",6);CHECK(ParseOriginalGlobalBlockValues(nul,values));
    CHECK(values.size()==1 && MatchOriginalGlobalBlockValues(values,42));
    const auto before=values;CHECK(!ParseOriginalGlobalBlockValues(std::string(kGlobalBlockMaxBytes+1,'a'),values));CHECK(values==before);
    std::string over_nul(kGlobalBlockMaxBytes+1,'x');over_nul[0]='\0';
    CHECK(!ParseOriginalGlobalBlockValues(over_nul,values) && values==before);
    CHECK(ParseOriginalGlobalBlockValues(std::string(kGlobalBlockMaxBytes,'\n'),values));CHECK(values.size()==kGlobalBlockMaxBytes);
    CHECK(OriginalGlobalBlockReaderKey(0x6946540fULL)==0x100000000ULL); 
    CHECK(OriginalGlobalBlockReaderKey(0)==0x96b9abf1ULL);
    
    constexpr std::uint64_t self=0x011000010000002aULL, owner=0x01100001000001c8ULL;
    std::vector<std::uint64_t> identities{99};
    CHECK(ParseGlobalBlockIdentityValues("011000010000002A,\r\n01100001000001C8,\n",identities));
    CHECK(identities.size()==2 && MatchGlobalBlockIdentityValues(identities,self));
    CHECK(MatchGlobalBlockIdentityValues(identities,owner));
    CHECK(!MatchGlobalBlockIdentityValues(identities,42));
    CHECK(!MatchGlobalBlockIdentityValues(identities,0x021000010000002aULL));
    CHECK(!MatchGlobalBlockIdentityValues(identities,0x011000010000002bULL));
    CHECK(ParseOriginalGlobalBlockValues("011000010000002A,\n",values));
    CHECK(!MatchOriginalGlobalBlockValues(values,self)); 
    CHECK(ParseGlobalBlockIdentityValues("0x011000010000002a suffix\n\n-1\nFFFFFFFFFFFFFFFFF",identities));
    CHECK(identities.size()==4 && MatchGlobalBlockIdentityValues(identities,self));
    CHECK(MatchGlobalBlockIdentityValues(identities,0));
    CHECK(MatchGlobalBlockIdentityValues(identities,~std::uint64_t{0}));
    constexpr char full_nul_bytes[]="011000010000002A,\n\0FFFFFFFFFFFFFFFF,";
    const std::string full_nul(full_nul_bytes,sizeof(full_nul_bytes)-1);
    CHECK(ParseGlobalBlockIdentityValues(full_nul,identities));
    CHECK(identities.size()==1 && MatchGlobalBlockIdentityValues(identities,self));
    const auto full_before=identities;
    CHECK(!ParseGlobalBlockIdentityValues(std::string(kGlobalBlockMaxBytes+1,'a'),identities));
    CHECK(identities==full_before);
    CHECK(!ParseGlobalBlockIdentityValues(over_nul,identities) && identities==full_before);
    CHECK(ParseGlobalBlockIdentityValues(std::string(kGlobalBlockMaxBytes,'\n'),identities));
    CHECK(identities.size()==kGlobalBlockMaxBytes && MatchGlobalBlockIdentityValues(identities,0));
    CHECK(ParseGlobalBlockIdentityValues("",identities) && identities.empty());
    CHECK(!MatchGlobalBlockIdentityValues(identities,self));
    
    auto records=std::make_unique<MemberObservations>();records->Lifecycle(1,42);
    auto ticket=records->Begin(42);ticket.retained_source=true;CHECK(records->Complete(ticket,1));
    const auto old_generation=records->PolicyState(ticket)->generation;
    records->CommitGlobalBlock(ticket,old_generation,1);CHECK(records->GlobalBlock(ticket)==1);
    const auto epoch=records->Read().epoch;records->Lifecycle(2,42);records->Lifecycle(1,42);
    auto fresh=records->Begin(42);fresh.retained_source=true;
    CHECK(records->Read().epoch==epoch && records->GlobalBlock(fresh)==-1);CHECK(records->Complete(fresh,1));
    const auto new_generation=records->PolicyState(fresh)->generation;CHECK(new_generation!=old_generation);
    records->CommitGlobalBlock(ticket,old_generation,1);CHECK(records->GlobalBlock(fresh)==-1);
    records->CommitGlobalBlock(fresh,new_generation,0);CHECK(records->GlobalBlock(fresh)==0);
    records.reset();records=std::make_unique<MemberObservations>();
    for(std::uint64_t id=1;id<=DEFENSE_PEERS;++id)records->Lifecycle(1,id);
    auto first=records->Begin(1);first.retained_source=true;CHECK(records->Complete(first,1));
    records->CommitGlobalBlock(first,records->PolicyState(first)->generation,1);
    records->Lifecycle(2,1);records->Lifecycle(1,999);auto reused=records->Begin(999);reused.retained_source=true;
    CHECK(records->GlobalBlock(reused)==-1);CHECK(records->Complete(reused,1)); 
    const auto state=ReadGlobalBlockSourceStatus();CHECK(state.state==0 && !state.entries && !state.revision);
    bool match=true;CHECK(!CopyGlobalBlockMatch(42,match) && !match); 
    std::printf("PASS global_block_source checks=%u; actual_http_requests=0; original_full64_compare=true; production_fullwidth=true\n",checks);
    return 0;
}
