#include "rf/contract_replay.hpp"
#include "rf/message_contracts.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <vector>
namespace {
constexpr std::size_t CaseFileBytes=4u*1024u*1024u;
bool Unsigned(std::string_view token,u64& value) {
    if(token.empty())return false;
    const auto r=std::from_chars(token.data(),token.data()+token.size(),value);
    return r.ec==std::errc{}&&r.ptr==token.data()+token.size();
}
std::string_view Trim(std::string_view s){while(!s.empty()&&(s.front()==' '||s.front()=='\t'))s.remove_prefix(1);while(!s.empty()&&(s.back()==' '||s.back()=='\t'||s.back()=='\r'))s.remove_suffix(1);return s;}
std::string_view Token(std::string_view& s){s=Trim(s);const auto n=s.find_first_of(" \t");const auto value=s.substr(0,n);if(n==std::string_view::npos)s={};else s.remove_prefix(n+1);return value;}
bool Values(std::string_view text,std::size_t count,std::array<u32,5>& values){for(std::size_t i=0;i<count;++i){u64 value=0;if(!Unsigned(Token(text),value)||value>(std::numeric_limits<u32>::max)())return false;values[i]=static_cast<u32>(value);}return Trim(text).empty();}
int Hex(char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;}
struct Case {
    u32 message=0,expected_decision=0,expected_reason=0,expected_flags=0;
    bool have_facts=false;BsDefenseFacts facts{};ConnectionState peer{};std::vector<u8> payload;
};
bool ParseCase(const std::filesystem::path& path,Case& out,std::string& error){
    std::error_code ec;const auto length=std::filesystem::file_size(path,ec);
    if(ec||length>CaseFileBytes){error="cannot read case or file exceeds 4 MiB";return false;}
    std::ifstream input(path,std::ios::binary);if(!input){error="cannot open case";return false;}
    std::string bytes(static_cast<std::size_t>(length),'\0');input.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    if(input.gcount()!=static_cast<std::streamsize>(bytes.size())||input.peek()!=std::char_traits<char>::eof()){error="case changed during bounded read";return false;}
    std::string_view all(bytes);if(all.substr(0,3)=="\xef\xbb\xbf")all.remove_prefix(3);
    bool header=false,message=false,payload=false,facts=false,peer=false,expect=false,map=false,npc=false,host=false;
    u64 line_number=0;
    while(!all.empty()){
        ++line_number;const auto end=all.find('\n');auto line=Trim(all.substr(0,end));if(end==std::string_view::npos)all={};else all.remove_prefix(end+1);
        if(line.empty()||line.front()=='#')continue;
        auto fail=[&](const char* why){error="line "+std::to_string(line_number)+": "+why;return false;};
        if(!header){if(line!="BS_CONTRACT_CASE_V1")return fail("missing version header");header=true;continue;}
        const auto key=Token(line);std::array<u32,5> v{};
        if(key=="message") {if(message||!Values(line,1,v))return fail("invalid or duplicate message");out.message=v[0];message=true;}
        else if(key=="payload") {
            if(payload)return fail("duplicate payload");const auto hex=Token(line);if(!Trim(line).empty()||hex.empty())return fail("invalid payload token");
            if(hex!="-") {if(hex.size()%2||hex.size()/2>BS_CONTRACT_MAX_PAYLOAD)return fail("payload must be bounded hex");out.payload.resize(hex.size()/2);for(std::size_t i=0;i<out.payload.size();++i){const int a=Hex(hex[i*2]),b=Hex(hex[i*2+1]);if(a<0||b<0)return fail("invalid payload hex");out.payload[i]=static_cast<u8>((a<<4)|b);}}
            payload=true;
        }
        else if(key=="facts") {if(facts)return fail("duplicate facts");if(Trim(line)=="none")out.have_facts=false;else {if(!Values(line,1,v))return fail("invalid facts mask");out.have_facts=true;out.facts.available=v[0];}facts=true;}
        else if(key=="map") {if(map||!Values(line,3,v)||v[0]>1||v[1]>1)return fail("invalid or duplicate map");out.facts.map={v[0],v[1],v[2]};map=true;}
        else if(key=="npc") {if(npc||!Values(line,3,v)||v[0]>1||v[1]>1||v[2]>1)return fail("invalid or duplicate npc");out.facts.npc_is_host=v[0];out.facts.npc_role_allowed=v[1];out.facts.npc_coop_exists=v[2];npc=true;}
        else if(key=="host") {if(host||!Unsigned(Trim(line),out.facts.host_id))return fail("invalid or duplicate host");host=true;}
        else if(key=="target") {if(out.facts.target_count==64||!Values(line,5,v)||v[1]>1||v[2]>1||v[3]>1||v[4]>1)return fail("invalid or excessive target");auto& t=out.facts.targets[out.facts.target_count++];t.sid=v[0];t.state={v[1],v[2],v[3],v[4]};}
        else if(key=="peer") {if(peer||!Values(line,2,v)||v[0]>1)return fail("invalid or duplicate peer");out.peer.active=v[0];out.peer.profile.flags=v[1];peer=true;}
        else if(key=="expect") {if(expect||!Values(line,3,v)||v[0]>BS_ERROR||v[1]>=BS_CONTRACT_REASON_COUNT)return fail("invalid or duplicate expectation");out.expected_decision=v[0];out.expected_reason=v[1];out.expected_flags=v[2];expect=true;}
        else return fail("unknown command");
    }
    if(!header||!message||!payload||!facts||!peer||!expect){error="required header/message/payload/facts/peer/expect absent";return false;}
    if(!out.have_facts&&(map||npc||host||out.facts.target_count)){error="fact values supplied with facts none";return false;}
    out.facts.size=sizeof(out.facts);out.facts.version=1;return true;
}
int ReplayLog(const std::filesystem::path& path,std::ostream& output){
    std::ifstream input(path,std::ios::binary);if(!input){std::cerr<<"Cannot open input.\n";return 2;}
    rf::ContractReplay replay;std::array<char,4096> buffer{};
    while(input){input.read(buffer.data(),static_cast<std::streamsize>(buffer.size()));const auto n=input.gcount();if(n>0&&!replay.Feed({buffer.data(),static_cast<std::size_t>(n)}))break;}
    if(input.bad()){std::cerr<<"Input read failed.\n";return 2;}replay.Finish();const auto& r=replay.Report();
    output<<"{\n  \"scope\":\"provided_contract_diagnostic_records_only\",\n  \"status\":\""<<rf::ContractReplayStatusName(r.status)<<"\",\n"
        <<"  \"first_issue\":\""<<r.first_issue<<"\",\n  \"first_issue_line\":"<<r.first_issue_line<<",\n  \"file_bytes\":"<<r.file_bytes
        <<",\n  \"lines\":"<<r.lines<<",\n  \"runs\":"<<r.runs<<",\n  \"reports\":"<<r.reports<<",\n  \"events\":"<<r.events
        <<",\n  \"incomplete_signals\":"<<r.incomplete_signals<<",\n  \"diagnostic_violations\":"<<r.diagnostic_violations
        <<",\n  \"syntax_errors\":"<<r.syntax_errors<<",\n  \"missing_events\":"<<r.missing_events<<",\n  \"decisions\":[";
    for(std::size_t i=0;i<r.decisions.size();++i){if(i)output<<',';output<<r.decisions[i];}output<<"],\n  \"reasons\":[";
    for(std::size_t i=0;i<r.reasons.size();++i){if(i)output<<',';output<<r.reasons[i];}output<<"]\n}\n";
    return r.status==rf::ContractReplayStatus::Complete||r.status==rf::ContractReplayStatus::Incomplete?0:1;
}
int RunCase(const std::filesystem::path& path,std::ostream& output){
    Case c;std::string error;if(!ParseCase(path,c,error)){std::cerr<<"Case parse failed: "<<error<<'\n';return 2;}
    const auto before=c.payload;const auto peer_before=c.peer;BsContractDecision d{};
    if(!rf::TryInspectMessageContract(&c.peer,c.message,c.payload.empty()?nullptr:c.payload.data(),static_cast<u32>(c.payload.size()),c.have_facts?&c.facts:nullptr,d)){std::cerr<<"Case is outside the explained pilot contracts.\n";return 2;}
    auto permitted=peer_before;permitted.profile.flags=c.peer.profile.flags;
    const bool bytes_unchanged=before==c.payload,other_state_unchanged=std::memcmp(&permitted,&c.peer,sizeof(c.peer))==0;
    const bool match=d.decision==c.expected_decision&&d.reason==c.expected_reason&&c.peer.profile.flags==c.expected_flags&&bytes_unchanged&&other_state_unchanged;
    output<<"{\n  \"scope\":\"owned_case_values_only\",\n  \"status\":\""<<(match?"pass":"expectation_mismatch")<<"\",\n"
        <<"  \"message\":"<<c.message<<",\n  \"input_bytes\":"<<c.payload.size()<<",\n  \"decision\":"<<d.decision<<",\n  \"reason\":"<<d.reason
        <<",\n  \"reason_name\":\""<<rf::ContractReasonName(d.reason)<<"\",\n  \"checks\":"<<d.checks<<",\n  \"passed\":"<<d.passed
        <<",\n  \"missing_facts\":"<<d.missing_facts<<",\n  \"flags\":"<<d.flags<<",\n  \"available_facts\":"<<d.available_facts
        <<",\n  \"format_status\":"<<d.format_status<<",\n  \"profile_flags\":"<<c.peer.profile.flags<<",\n  \"payload_unchanged\":"<<(bytes_unchanged?"true":"false")
        <<",\n  \"other_peer_state_unchanged\":"<<(other_state_unchanged?"true":"false")<<",\n  \"expected_match\":"<<(match?"true":"false")<<"\n}\n";
    return match?0:1;
}
int RunCatalog(const std::filesystem::path& destination,bool save){
    std::ofstream file;if(save){file.open(destination,std::ios::binary|std::ios::trunc);if(!file){std::cerr<<"Cannot open catalog output.\n";return 2;}}
    auto& out=save?static_cast<std::ostream&>(file):std::cout;
    const auto count=rf::MessageContractCount();std::size_t explained=0;
    for(std::size_t i=0;i<count;++i){const auto* c=rf::MessageContractAt(i);if(!c)return 2;if(c->coverage==BS_CONTRACT_EXPLAINED)++explained;}
    out<<"{\n  \"scope\":\"compiled_message_contract_catalog\",\n  \"revision\":"<<BS_CONTRACT_REVISION<<",\n  \"count\":"<<count<<",\n  \"explained\":"<<explained<<",\n  \"legacy_only\":"<<count-explained<<",\n  \"contracts\":[\n";
    for(std::size_t i=0;i<count;++i){const auto& c=*rf::MessageContractAt(i);if(i)out<<",\n";out<<"    {\"message\":"<<c.message<<",\"revision\":"<<c.revision<<",\"coverage\":"<<c.coverage<<",\"coverage_name\":\""<<(c.coverage==BS_CONTRACT_EXPLAINED?"explained":"legacy_only")<<"\",\"family\":"<<c.family<<",\"format\":"<<c.format<<",\"scope\":"<<c.scope<<",\"min_bytes\":"<<c.min_bytes<<",\"max_bytes\":"<<c.max_bytes<<",\"potential_facts\":"<<c.potential_facts<<",\"missing_policy\":"<<c.missing_policy<<",\"state_effects\":"<<c.state_effects<<'}';}
    out<<"\n  ]\n}\n";out.flush();if(!out){std::cerr<<"Catalog write failed.\n";return 2;}return 0;
}
int Run(const std::string& mode,const std::filesystem::path& input,const std::filesystem::path& destination,bool save){
    if(mode!="--log"&&mode!="--case"){std::cerr<<"Mode must be --log or --case.\n";return 2;}
    std::ofstream file;if(save){std::error_code ec;if(std::filesystem::equivalent(input,destination,ec)){std::cerr<<"Output aliases input.\n";return 2;}file.open(destination,std::ios::binary|std::ios::trunc);if(!file){std::cerr<<"Cannot open output.\n";return 2;}}
    auto& out=save?static_cast<std::ostream&>(file):std::cout;
    const auto result=mode=="--log"?ReplayLog(input,out):RunCase(input,out);out.flush();if(!out){std::cerr<<"Output write failed.\n";return 2;}return result;
}
}
#ifdef _WIN32
int wmain(int argc,wchar_t* argv[]){try{if(argc>=2&&std::wstring_view(argv[1])==L"--catalog"){if(argc>3)return 2;return RunCatalog(argc==3?std::filesystem::path(argv[2]):std::filesystem::path{},argc==3);}if(argc<3||argc>4){std::cerr<<"Usage: rf_contract_replay --log|--case input [output.json], or --catalog [output.json]\n";return 2;}const std::wstring mode(argv[1]);return Run(mode==L"--log"?"--log":mode==L"--case"?"--case":"",argv[2],argc==4?std::filesystem::path(argv[3]):std::filesystem::path{},argc==4);}catch(const std::exception&){std::cerr<<"File/path operation failed.\n";return 2;}}
#else
int main(int argc,char* argv[]){try{if(argc>=2&&std::string_view(argv[1])=="--catalog"){if(argc>3)return 2;return RunCatalog(argc==3?std::filesystem::path(argv[2]):std::filesystem::path{},argc==3);}if(argc<3||argc>4)return 2;return Run(argv[1],argv[2],argc==4?std::filesystem::path(argv[3]):std::filesystem::path{},argc==4);}catch(const std::exception&){return 2;}}
#endif
