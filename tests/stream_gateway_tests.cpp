

#include "../src/source_dispatch.cpp"
#include "../src/queue_move_1_gateway.inc"
#include "../src/queue_move_2_gateway.inc"
#include "../src/queue_move_3_gateway.inc"
#include "../src/queue_move_4_gateway.inc"
#include "../src/queue_move_5_gateway.inc"
#include "../src/queue_ordinary_gateway.inc"
#include "rf/stream_diagnostics.hpp"
#include "rf/diagnostic_sampling.hpp"
#include <cstdio>

extern "C" {
std::uint64_t ProbeCommit=0, ProbeFifth=0;
std::uint64_t ProbeBatchGate=0, ProbeLookupGate=0, ProbeFragmentGate=0;
std::uint64_t ProbeInputReturn=0, ProbeRetryGate=0;
unsigned ProbeBadLength=0;
std::uint64_t ProbeCall(void*,std::uint64_t,std::uint64_t,std::uint64_t,
    std::uint64_t,std::uint64_t,std::uint64_t);
void ProbeInsert();
void ProbeWorker();
}
namespace {
constexpr DWORD ProbeException=0xe0424251;
constexpr std::uint64_t OuterReturn=0x123456789abcdef0;
constexpr std::uint64_t InputReturn=0x8877665544332211;
constexpr std::uint64_t ZeroBooleanReturn=0x8877665544332200;
std::uint64_t payload=0, context=0;
unsigned char backing[0x580]{};
unsigned scenario=0, checks=0, failures=0;
bool seen=false, forwarded=false, inner_hidden=false, retry_seen=false, scope_retired=false;
bool last_error_seen=false;
constexpr DWORD EntryError=0x51a6, ExitError=0x51a7;

void Check(bool condition,const char* what) {
    ++checks;
    if(!condition) {++failures;std::printf("FAIL mode=%u %s\n",scenario,what);}
}
void Put(void* p,std::uint64_t value) {std::memcpy(p,&value,sizeof(value));}

struct Gateway {
    unsigned char* code=nullptr;
    PRUNTIME_FUNCTION table=nullptr;
};
std::array<Gateway,6> gates{};
std::size_t gate_count=0;
void* Gate(const unsigned char* image,std::size_t bytes,unsigned worker,unsigned native,
    unsigned thunk,unsigned offset,unsigned table,unsigned count,void* target) {
    if(bytes>4096 || gate_count==gates.size())return nullptr;
    auto* p=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,
        MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    if(!p)return nullptr;
    std::memcpy(p,image,bytes);
    Put(p+worker,reinterpret_cast<std::uint64_t>(&rf::SourceQueueMoveWorker));
    Put(p+native,reinterpret_cast<std::uint64_t>(target));
    Put(p+thunk,reinterpret_cast<std::uint64_t>(p+offset));
    DWORD old=0;
    if(!VirtualProtect(p,4096,PAGE_EXECUTE_READ,&old) ||
       !FlushInstructionCache(GetCurrentProcess(),p,bytes)) {
        VirtualFree(p,0,MEM_RELEASE);return nullptr;
    }
    auto* functions=reinterpret_cast<PRUNTIME_FUNCTION>(p+table);
    if(!RtlAddFunctionTable(functions,count,reinterpret_cast<DWORD64>(p))) {
        VirtualFree(p,0,MEM_RELEASE);return nullptr;
    }
    gates[gate_count++]={p,functions};return p;
}
void ReleaseGates() {
    for(std::size_t i=gate_count;i>0;--i) {
        RtlDeleteFunctionTable(gates[i-1].table);
        VirtualFree(gates[i-1].code,0,MEM_RELEASE);
    }
    gate_count=0;
}
bool Fault(void* gate,std::uint64_t vector,std::uint64_t source) {
    __try {
        ProbeCall(gate,vector,source,0,0,0xabcdef9876543210,context);
        return false;
    } __except(GetExceptionCode()==ProbeException?
        EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH) {return true;}
}
void Seed(unsigned kind,const rf::SourcePayloadObservation& token) {
    rf::SourceDispatchCall call{};
    call.context=context;call.session=token.session_tag;call.identity=token.identity_tag;
    call.callback_stack=0x10000;
    rf::SourceDispatchFrame frame{&call,rf::current,token.observation_epoch,
        token.session_revision,token.binding_revision};
    frame.payload=token;frame.payload_stack=call.callback_stack-0xb0;rf::current=&frame;
    rf::SourceQueueCommitWorker(context+(kind==1?0x2b0:0x308),kind,
        call.callback_stack-(kind==1?0x130:0x240));
    rf::current=frame.previous;
}
std::uint64_t Batch(std::uint64_t vector,std::uint64_t,std::uint64_t begin,
    std::uint64_t end,std::uint64_t fifth) {
    ProbeFifth=fifth;
    std::memcpy(backing,reinterpret_cast<void*>(begin),static_cast<std::size_t>(end-begin));
    auto* v=reinterpret_cast<std::uint64_t*>(vector);
    v[0]=reinterpret_cast<std::uint64_t>(backing);v[1]=v[0]+end-begin;
    v[2]=v[0]+sizeof(backing);return OuterReturn;
}
std::uint64_t Lookup(std::uint64_t manager,std::uint64_t identity) {
    if(manager!=0x1122 || identity!=reinterpret_cast<std::uint64_t>(backing))return 0;
    if(scenario==1)return 0;
    if(scenario==3)*reinterpret_cast<unsigned char*>(identity)=1;
    if(scenario==4)rf::SourcePayloadReleaseWorker(payload);
    return 0x12345678aa00;
}
std::uint64_t EmptyInput(rf::SourceQueueMoveCall*) {
    rf::SourceFragmentOrigin origin{};
    inner_hidden=!rf::ReadCurrentSourceFragmentOrigin(&origin);return 0x9988;
}
std::uint64_t ZeroBooleanInput(rf::SourceQueueMoveCall*) {
    last_error_seen=GetLastError()==EntryError;
    SetLastError(ExitError);return ZeroBooleanReturn;
}
std::uint64_t Input(std::uint64_t connection,std::uint64_t kind,std::uint64_t input,
    std::uint64_t length) {
    rf::SourceFragmentOrigin origin{};
    seen=rf::ReadCurrentSourceFragmentOrigin(&origin) && origin.connection==connection &&
        origin.manager==0x1122 && origin.input==input && origin.length==length &&
        origin.transport_kind==kind && origin.payload.destination==payload;
    forwarded=connection==0x12345678aa00 && kind==(scenario==6?1u:0u) &&
        input==payload && length==(scenario==5?5u:4u);
    if(scenario==7) {
        rf::batch_current->usable=false;rf::SourceFragmentOrigin retired{};
        scope_retired=!rf::ReadCurrentSourceFragmentOrigin(&retired);
    }
    if(scenario==2)RaiseException(ProbeException,0,0,nullptr);
    if(scenario==0) {
        rf::SourceQueueMoveCall call{};
        call.kind=6;call.vector=connection;call.source=kind;call.range_begin=input;
        call.range_end=length;
        call.native_stack=rf::batch_current->call->callee_stack-0x100;
        call.thunk=reinterpret_cast<std::uint64_t>(&EmptyInput);
        const auto result=rf::SourceQueueMoveWorker(&call);
        rf::SourceFragmentOrigin again{};
        inner_hidden=inner_hidden && result==0x9988 &&
            rf::ReadCurrentSourceFragmentOrigin(&again);
    }
    return InputReturn;
}
struct Events {
    std::array<BsStreamEvent,BS_STREAM_EVENT_CAPACITY> data{};
    BsStreamReadReport read{};
    BsGameStreamReport stats{};
    BsDiagnosticSamplingValues sampling{};
};
Events ReadEvents() {
    Events result{};
    result.read.size=sizeof(result.read);result.read.version=1;
    result.stats.size=sizeof(result.stats);result.stats.version=1;
    Check(rf::SharedStreamDiagnostics().Read(result.data.data(),
        static_cast<u32>(result.data.size()),result.read),"diagnostic read");
    Check(rf::SharedStreamDiagnostics().Snapshot(result.stats),"diagnostic snapshot");
    result.sampling=rf::ReadStreamSampling();
    Check(result.stats.active_calls==0 && result.stats.active_input_bytes==0,
        "completed scopes release diagnostic activity");
    return result;
}
void CheckScenarioEvents(const Events& events,const BsDiagnosticSamplingValues& before) {
    const u32 count=scenario==1?0u:scenario==0?4u:2u;
    const auto observed=events.sampling.observed-before.observed;
    const auto normal=events.sampling.normal_published-before.normal_published;
    const auto priority=events.sampling.priority_published-before.priority_published;
    const auto omitted=events.sampling.omitted-before.omitted;
    Check(observed==count/2,"all original calls remain observed under production sampling");
    Check(events.sampling.sampler_busy==before.sampler_busy &&
        events.sampling.journal_failed==before.journal_failed,"fixture has no unaccounted diagnostic loss");
    Check((events.read.count%2)==0 && events.read.count<=count &&
        normal+priority==events.read.count/2 && normal+priority+omitted==observed,
        "published pairs plus intentional omissions explain exact original stage count");
    if(scenario==0 || scenario==1 || scenario==2)
        Check(events.read.count==count,"first nested scopes and critical unwind have actual records");
    if(scenario==2)Check(priority==1 &&
        events.sampling.priority_seen-before.priority_seen==1,"unwind bypasses ordinary sample suppression");
    else Check(priority==0 && events.sampling.priority_seen==before.priority_seen,
        "ordinary scenarios do not invent priority events");
    if(!events.read.count)return;
    if(events.read.count!=count)return;
    const auto& enter=events.data[0];
    const BsStreamEvent* exit_ptr=nullptr;
    for(u32 i=1;i<count;++i)if(events.data[i].call_id==enter.call_id &&
        events.data[i].phase!=BS_STREAM_ENTER)exit_ptr=&events.data[i];
    Check(exit_ptr!=nullptr,"outer terminal present");
    if(!exit_ptr)return;
    const auto& exit=*exit_ptr;
    Check(enter.phase==BS_STREAM_ENTER && enter.call_id!=0,"entry identity");
    Check(exit.phase==static_cast<u32>(scenario==2?BS_STREAM_UNWOUND:BS_STREAM_RETURNED),"terminal phase");
    Check(exit.call_id==enter.call_id && exit.input_bytes==enter.input_bytes &&
        exit.observation_epoch==enter.observation_epoch &&
        exit.transport_kind==enter.transport_kind && exit.thread_id==enter.thread_id &&
        exit.origin_reason==enter.origin_reason,"immutable call metadata");
    Check(enter.input_bytes==(scenario==5?5u:4u),"observed low32 input length");
    Check(enter.transport_kind==(scenario==6?1u:0u),"transport conversion");
    Check(enter.native_boolean==0 && !(enter.flags&BS_STREAM_RETURN_KNOWN),
        "entry has no return value");
    Check(exit.native_boolean==(scenario==2?0u:1u) &&
        !!(exit.flags&BS_STREAM_RETURN_KNOWN)==(scenario!=2),"only normal AL boolean exposed");
    const bool available=scenario==0 || scenario==2 || scenario==6 || scenario==7;
    Check((enter.origin_reason==BS_STREAM_ORIGIN_AVAILABLE)==available &&
        !!(enter.flags&BS_STREAM_ORIGIN_CAPTURED)==available,"captured source availability");
    Check(!!(exit.flags&BS_STREAM_ORIGIN_CURRENT_AT_EXIT)==
        (available && scenario!=2 && scenario!=7),"exit source is checked in its own scope");
    if(scenario==5)Check(enter.origin_reason==BS_STREAM_ARGUMENT_MISMATCH,
        "mismatched length reason");
    if(scenario==0) {
        const auto& inner=events.data[1];
        const BsStreamEvent* inner_exit=nullptr;
        for(u32 i=2;i<count;++i)if(events.data[i].call_id==inner.call_id &&
            events.data[i].phase==BS_STREAM_RETURNED)inner_exit=&events.data[i];
        Check(inner.call_id!=enter.call_id && inner.phase==BS_STREAM_ENTER &&
            inner.origin_reason==BS_STREAM_NO_LOOKUP && !(inner.flags&BS_STREAM_ORIGIN_CAPTURED),
            "nested empty source masks outer source");
        Check(inner_exit!=nullptr,"nested scope pairs independently");
    }
    for(u32 i=0;i<count;++i) {
        const auto& event=events.data[i];
        Check(event.reserved==0 && event.native_boolean<=1 && event.input_bytes<=5,
            "public event contains constrained values");
        Check(event.sequence>0 && (i==0 || event.sequence==events.data[i-1].sequence+1),
            "successful journal sequence");
    }
}
}
extern "C" void ProbeAfter() {}
extern "C" void ProbeRetrySeen() {
    rf::SourceQueueMoveObservation observation{};
    retry_seen=rf::ReadSourceQueueMoveObservation(&observation) &&
        observation.kind==2 && observation.active_matches==1;
}
extern "C" void ProbeBetweenInput() {if(scenario==8)backing[0]=1;}

int main() {
    {
        constexpr std::uint64_t address=0x10000;
        const auto before=rf::ReadSourceQueueAccounting();
        rf::ObserveQueueCharge(address,{address,1,before.session,32,1});
        rf::ObserveQueueCharge(address,{address,1,before.session,32,2});
        auto stats=rf::ReadSourceQueueAccounting();
        Check(stats.ordinary_count==1 && stats.ordinary_bytes==32 && stats.delayed_count==0,
            "duplicate observation does not double-charge");
        rf::RotateSourceQueueAccountingSession();
        stats=rf::ReadSourceQueueAccounting();
        Check(stats.ordinary_count==0 && stats.prior_count==1 && stats.prior_bytes==32,
            "session rotation retains outstanding old observations");
        rf::SourcePayloadReleaseWorker(address);
        rf::SourcePayloadReleaseWorker(address);
        stats=rf::ReadSourceQueueAccounting();
        Check(stats.prior_count==0 && stats.release_sites==before.release_sites+1,
            "old session release site retires exactly one observation");
        rf::ObserveQueueCharge(address,{address,2,stats.session,64,2});
        rf::ObserveQueueCharge(address,{});
        stats=rf::ReadSourceQueueAccounting();
        Check(stats.delayed_count==0 && stats.missed_events==before.missed_events+1,
            "reuse without a release observation records a gap");
    }
    namespace q=rf::queue_ordinary_gateway;namespace retry=rf::queue_move_1_gateway;
    auto* commit=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,
        MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    if(!commit)return 2;
    std::memcpy(commit,q::Image,sizeof(q::Image));
    Put(commit+q::WorkerOffset,reinterpret_cast<std::uint64_t>(&rf::SourceQueueCommitWorker));
    DWORD old=0;
    if(!VirtualProtect(commit,4096,PAGE_EXECUTE_READ,&old) ||
       !FlushInstructionCache(GetCurrentProcess(),commit,sizeof(q::Image))) {
        VirtualFree(commit,0,MEM_RELEASE);return 2;
    }
    auto* commit_table=reinterpret_cast<PRUNTIME_FUNCTION>(commit+q::FunctionTableOffset);
    if(!RtlAddFunctionTable(commit_table,1,reinterpret_cast<DWORD64>(commit))) {
        VirtualFree(commit,0,MEM_RELEASE);return 2;
    }
    gates[gate_count++]={commit,commit_table};
    ProbeCommit=reinterpret_cast<std::uint64_t>(commit);
    ProbeRetryGate=reinterpret_cast<std::uint64_t>(Gate(retry::Image,sizeof(retry::Image),
        retry::WorkerOffset,retry::NativeOffset,retry::ThunkPointerOffset,retry::ThunkOffset,
        retry::FunctionTableOffset,retry::FunctionCount,reinterpret_cast<void*>(&ProbeInsert)));
    namespace b=rf::queue_move_2_gateway;namespace w=rf::queue_move_3_gateway;
    namespace l=rf::queue_move_4_gateway;namespace f=rf::queue_move_5_gateway;
    ProbeBatchGate=reinterpret_cast<std::uint64_t>(Gate(b::Image,sizeof(b::Image),
        b::WorkerOffset,b::NativeOffset,b::ThunkPointerOffset,b::ThunkOffset,
        b::FunctionTableOffset,b::FunctionCount,reinterpret_cast<void*>(&Batch)));
    ProbeLookupGate=reinterpret_cast<std::uint64_t>(Gate(l::Image,sizeof(l::Image),
        l::WorkerOffset,l::NativeOffset,l::ThunkPointerOffset,l::ThunkOffset,
        l::FunctionTableOffset,l::FunctionCount,reinterpret_cast<void*>(&Lookup)));
    ProbeFragmentGate=reinterpret_cast<std::uint64_t>(Gate(f::Image,sizeof(f::Image),
        f::WorkerOffset,f::NativeOffset,f::ThunkPointerOffset,f::ThunkOffset,
        f::FunctionTableOffset,f::FunctionCount,reinterpret_cast<void*>(&Input)));
    auto* outer=Gate(w::Image,sizeof(w::Image),w::WorkerOffset,w::NativeOffset,
        w::ThunkPointerOffset,w::ThunkOffset,w::FunctionTableOffset,w::FunctionCount,
        reinterpret_cast<void*>(&ProbeWorker));
    if(!ProbeRetryGate || !ProbeBatchGate || !ProbeLookupGate || !ProbeFragmentGate || !outer) {
        ReleaseGates();return 2;
    }
    unsigned char ctx[0x340]{},record[0x580]{},data[4]{};
    context=reinterpret_cast<std::uint64_t>(ctx);payload=reinterpret_cast<std::uint64_t>(data);
    auto* vector=reinterpret_cast<std::uint64_t*>(ctx+0x2b0);
    for(scenario=0;scenario<9;++scenario) {
        const auto sampling_before=rf::ReadStreamSampling();
        if(!(rf::SourceDispatchObservationEpoch()&1))
            rf::StartSourceDispatchObservation(rf::SourceDispatchObservationEpoch());
        std::memset(record,0,sizeof(record));Put(record+0x48,payload);
        std::uint32_t channel=scenario==6?2u:1u,length=4,retries=3;
        std::memcpy(record+0x40,&channel,4);std::memcpy(record+0x50,&length,4);
        std::memcpy(record+0x54,&retries,4);
        vector[0]=reinterpret_cast<std::uint64_t>(record);vector[1]=vector[0]+0x58;
        vector[2]=vector[0]+sizeof(record);
        const auto birth=rf::ReservePayloadSerial();
        const auto revision=rf::BeginPayloadBirth(payload,birth);
        rf::SourcePayloadObservation token{};
        token.allocation_serial=birth;token.observation_epoch=rf::SourceDispatchObservationEpoch();
        token.session_revision=rf::session_revision.load();
        token.binding_revision=rf::binding_revision.load();token.context_tag=context;
        token.destination=payload;token.channel=channel;token.length=4;
        rf::FinishPayloadBirth(payload,birth,revision,&token);Seed(1,token);
        seen=false;forwarded=false;inner_hidden=false;retry_seen=false;scope_retired=false;
        ProbeInputReturn=0;ProbeBadLength=scenario==5?1u:0u;
        if(scenario==2)Check(Fault(outer,context,0) && seen && forwarded,"original exception propagates");
        else {
            Check(ProbeCall(outer,context,0,0,0,0,context)==OuterReturn,"full outer RAX");
            if(scenario==1)Check(!seen && !forwarded && retry_seen,"empty lookup retries unchanged");
            else {
                Check(forwarded && ProbeInputReturn==InputReturn,"original args and full fragment RAX");
                Check(scenario==0?seen && inner_hidden:scenario==6?seen:
                    scenario==7?seen && scope_retired:!seen,"source scope contract");
            }
        }
        rf::SourceFragmentOrigin expired{};
        Check(!rf::batch_current && !rf::fragment_input_current && !rf::move_current &&
            !rf::ReadCurrentSourceFragmentOrigin(&expired),"TLS restores after return/unwind");
        const auto events=ReadEvents();CheckScenarioEvents(events,sampling_before);
        std::printf("fragment_entry_mode_%u source=%u native_forwarded=%u\n",
            scenario,static_cast<unsigned>(seen),static_cast<unsigned>(forwarded));
    }
    rf::SourceQueueMoveCall call{};call.kind=6;call.range_end=0x1122334400000004;
    call.thunk=reinterpret_cast<std::uint64_t>(&ZeroBooleanInput);
    SetLastError(EntryError);
    Check(rf::SourceQueueMoveWorker(&call)==ZeroBooleanReturn,"zero AL preserves all RAX bits");
    Check(last_error_seen && GetLastError()==ExitError,"diagnostics preserve original LastError");
    auto events=ReadEvents();
    Check(events.read.count==2 && events.data[0].input_bytes==4 &&
        (events.data[0].flags&BS_STREAM_LENGTH_HIGH_BITS) &&
        events.data[0].origin_reason==BS_STREAM_NO_BATCH &&
        events.data[1].native_boolean==0 && (events.data[1].flags&BS_STREAM_RETURN_KNOWN),
        "length high bits redacted and AL zero distinct from full RAX zero");
    Check(events.sampling.priority_published>=1 && events.read.count==2 &&
        events.data[0].call_id==events.data[1].call_id,
        "high-bit-length call retains a real matched priority pair");
    const auto lost_before=events.read.lost_full;
    const auto overflow_sampling_before=events.sampling;
    for(unsigned i=0;i<BS_STREAM_EVENT_CAPACITY;++i) {
        SetLastError(EntryError);
        Check(rf::SourceQueueMoveWorker(&call)==ZeroBooleanReturn,"full journal preserves RAX");
        Check(last_error_seen && GetLastError()==ExitError,"full journal preserves LastError");
    }
    events=ReadEvents();
    Check(events.read.count==BS_STREAM_EVENT_CAPACITY && events.read.lost_full>lost_before,
        "journal overflow explicit");
    Check(events.sampling.observed-overflow_sampling_before.observed==BS_STREAM_EVENT_CAPACITY &&
        events.sampling.priority_seen-overflow_sampling_before.priority_seen==BS_STREAM_EVENT_CAPACITY &&
        events.sampling.priority_published-overflow_sampling_before.priority_published==BS_STREAM_EVENT_CAPACITY/2 &&
        events.sampling.journal_failed-overflow_sampling_before.journal_failed==BS_STREAM_EVENT_CAPACITY/2 &&
        events.sampling.omitted==overflow_sampling_before.omitted,
        "priority flood records retained pairs and real overflow separately from sampling");
    for(u32 i=0;i+1<events.read.count;i+=2)Check(
        events.data[i].phase==BS_STREAM_ENTER && events.data[i+1].phase==BS_STREAM_RETURNED &&
        events.data[i].call_id==events.data[i+1].call_id &&
        (events.data[i].flags&BS_STREAM_LENGTH_HIGH_BITS) &&
        events.data[i+1].native_boolean==0 && (events.data[i+1].flags&BS_STREAM_RETURN_KNOWN),
        "priority overflow never leaves an artificial half pair");
    Check(events.stats.unknown_exits==0 && events.stats.missed_entries==0,
        "journal loss does not leak tracked scopes");
    ReleaseGates();
    std::printf("stream gateway: %u checks, %u failures (owned substitutes, no game)\n",checks,failures);
    return failures?1:0;
}
