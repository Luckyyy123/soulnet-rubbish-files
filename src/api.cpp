#define BS_BUILD_DLL
#include "rf/api.h"
#include "rf/receive_event_journal.h"
#include "rf/defense_kernel.h"
#include <array>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <vector>
#include "static_tables.inc"

struct Module { std::string name; BsModuleFilter callback{}; void *user{}; };
struct BsContext {
    std::recursive_mutex mutex;
    ConnectionTable table{};
    std::vector<Module> modules;
    BsStats stats{};
    bool dispatching{};
};
static int find(BsContext *c, const BsPeerKey *key) {
    
    if (!key || !key->epoch || key->epoch != c->table.epoch) return -1;
    return connection_find(&c->table,key->steam_id,key->transport,key->generation);
}
static void fill_constants(DispatchEnvironment &env) {
    if (!env.events) {env.events=rf_events;env.event_count=133;}
    if (!env.map_events) {env.map_events=rf_map_events;env.map_event_count=623;}
    if (!env.denied_bullets) {env.denied_bullets=rf_denied_bullets;env.denied_bullet_count=13;}
    if (!env.invalid_roles) env.invalid_roles=rf_invalid_roles;
    if (!env.safe_name) env.safe_name=rf_safe_name;
}
u32 BsApiVersion(void) {return 1;}
const char *BsBuildInfo(void) {
    return "rf API 1; independent C core; 22 validators; "
#ifdef BS_WITH_GAME_ADAPTER
           "game_adapter=experimental-fixed-build; "
#else
           "game_adapter=disabled; "
#endif
           "native_policy=cpp-bounded; live_validated=false; full_equivalence=false";
}
BsContext *BsCreate(void) {try {return new BsContext;} catch (...) {return nullptr;}}
void BsDestroy(BsContext *c) {delete c;}
int BsBeginSession(BsContext *c,u64 lobby,u64 host,u64 epoch) {
    if (!c || !lobby || !host || !epoch) return 0;
    std::lock_guard<std::recursive_mutex> lock(c->mutex);
    if (c->dispatching) return 0;
    
    if (epoch<c->table.epoch || (epoch==c->table.epoch &&
        (lobby!=c->table.lobby || host!=c->table.host))) return 0;
    connection_session(&c->table,lobby,host,epoch);
    return 1;
}
int BsOpenPeer(BsContext *c,const BsPeerKey *key) {
    if (!c || !key) return 0;
    std::lock_guard<std::recursive_mutex> lock(c->mutex);
    if (c->dispatching || key->epoch!=c->table.epoch) return 0;
    return connection_open(&c->table,key->steam_id,key->transport,key->generation)>=0;
}
int BsClosePeer(BsContext *c,const BsPeerKey *key) {
    if (!c || !key) return 0;
    std::lock_guard<std::recursive_mutex> lock(c->mutex);
    if (c->dispatching || find(c,key)<0) return 0;
    return connection_close(&c->table,key->steam_id,key->transport,key->generation);
}
void BsDefaultEnvironment(DispatchEnvironment *env) {
    if (env) {std::memset(env,0,sizeof(*env));fill_constants(*env);}
}
int BsMessageRegistered(u32 msg) {return application_message_registered(msg);}
int BsCopyPeer(BsContext *c,const BsPeerKey *key,ConnectionState *out) {
    if (!c || !out) return 0;
    std::lock_guard<std::recursive_mutex> lock(c->mutex);
    const int slot=find(c,key);if(slot<0)return 0;
    *out=c->table.peers[slot];return 1;
}
int BsRegisterModule(BsContext *c,const char *name,BsModuleFilter filter,void *user) {
    if (!c || !name || !*name || std::strlen(name)>63 || !filter) return 0;
    try {
        std::lock_guard<std::recursive_mutex> lock(c->mutex);
        if (c->dispatching || c->modules.size()>=16) return 0;
        for (const auto &m:c->modules) if(m.name==name)return 0;
        c->modules.push_back({name,filter,user});return 1;
    } catch (...) {return 0;}
}
int BsUnregisterModule(BsContext *c,const char *name) {
    if (!c || !name) return 0;
    std::lock_guard<std::recursive_mutex> lock(c->mutex);
    if (c->dispatching) return 0;
    for(auto i=c->modules.begin();i!=c->modules.end();++i)
        if(i->name==name){c->modules.erase(i);return 1;}
    return 0;
}
int BsGetStats(BsContext *c,BsStats *out) {
    if (!c || !out) return 0;
    std::lock_guard<std::recursive_mutex> lock(c->mutex);*out=c->stats;return 1;
}
static int inspect_impl(BsContext *c,const BsPeerKey *key,u32 msg,u8 *packet,u32 length,
              const DispatchEnvironment *provided,const BsDefenseFacts *facts,bool rewritten) {
    if (!c) return BS_ERROR;
    std::lock_guard<std::recursive_mutex> lock(c->mutex);
    if(c->dispatching)return BS_ERROR;
    ++c->stats.inspected;
    auto finish=[&](int result){
        switch(result){case BS_ALLOW:++c->stats.allowed;break;
        case BS_DROP:++c->stats.dropped;break;case BS_MODIFY:++c->stats.modified;break;
        case BS_UNCOVERED:++c->stats.uncovered;break;default:++c->stats.errors;break;}
        rf::PublishReceiveEvent(BS_RECEIVE_INSPECT,static_cast<u32>(result),msg,0,length,length,
            result==BS_ALLOW || result==BS_MODIFY?length:0,
            BS_RECEIVE_POLICY_RESULT|BS_RECEIVE_INPUT_KNOWN|BS_RECEIVE_OUTPUT_KNOWN,
            static_cast<u32>(result),c->table.epoch);
        return result;
    };
    const int slot=find(c,key);
    if(slot<0)return finish(BS_UNCOVERED);
    if((length && !packet) || length>1024u*1024u)return finish(BS_DROP);
    if(rewritten && !rf::DefenseFactsValid(facts))return finish(BS_ERROR);
    struct DispatchScope {bool &flag;DispatchScope(bool &f):flag(f){flag=true;}
                          ~DispatchScope(){flag=false;}} scope(c->dispatching);
    try {
        
        std::vector<u8> work(length ? length:1,0);
        if(length)std::memcpy(work.data(),packet,length);
        DispatchEnvironment env{};if(provided)env=*provided;fill_constants(env);
        ConnectionState candidate=c->table.peers[slot];
        int result=rewritten?rf::InspectDefensePayload(&candidate,msg,work.data(),length,facts):
            application_dispatch(&candidate,msg,work.data(),length,&env);
        if(result<BS_ALLOW || result>BS_UNCOVERED)return finish(BS_ERROR);
        if(result==BS_ALLOW || result==BS_MODIFY) {
            for(const auto &m:c->modules) {
                const int r=m.callback(m.user,msg,work.data(),length);
                if(r==BS_DROP || r==BS_UNCOVERED){result=r;break;}
                if(r==BS_MODIFY)result=BS_MODIFY;
                else if(r!=BS_ALLOW)return finish(BS_ERROR);
            }
        }
        
        c->table.peers[slot]=candidate;
        if((result==BS_ALLOW || result==BS_MODIFY) && length) {
            if(std::memcmp(packet,work.data(),length)!=0)result=BS_MODIFY;
            std::memcpy(packet,work.data(),length);
        }
        return finish(result);
    } catch (...) {return finish(BS_ERROR);}
}
int BsInspect(BsContext *c,const BsPeerKey *key,u32 msg,u8 *packet,u32 length,const DispatchEnvironment *env) {
    return inspect_impl(c,key,msg,packet,length,env,nullptr,false);
}

int BsInspectDefense(BsContext *c,const BsPeerKey *key,u32 msg,u8 *packet,u32 length,const BsDefenseFacts *facts) {
    return inspect_impl(c,key,msg,packet,length,nullptr,facts,true);
}



#include "rf/game.h"

int BsApplyExtensions(BsContext *c,u32 message,u8 *packet,u32 length) {
    if(!c || (length && !packet) || length>1024u*1024u)return BS_ERROR;
    std::lock_guard<std::recursive_mutex> lock(c->mutex);
    if(c->dispatching)return BS_ERROR;
    auto finish=[&](int result){
        rf::PublishReceiveEvent(BS_RECEIVE_EXTENSIONS,static_cast<u32>(result),message,0,length,length,
            result==BS_ALLOW || result==BS_MODIFY?length:0,
            BS_RECEIVE_POLICY_RESULT|BS_RECEIVE_INPUT_KNOWN|BS_RECEIVE_OUTPUT_KNOWN,
            static_cast<u32>(result));
        return result;
    };
    struct Scope {bool &flag;Scope(bool &f):flag(f){flag=true;}~Scope(){flag=false;}} scope(c->dispatching);
    try {
        std::vector<u8> work(length?length:1,0);
        if(length)std::memcpy(work.data(),packet,length);
        int result=BS_ALLOW;
        for(const auto &module:c->modules){
            const int current=module.callback(module.user,message,work.data(),length);
            if(current==BS_DROP || current==BS_UNCOVERED)return finish(current);
            if(current==BS_MODIFY)result=BS_MODIFY;
            else if(current!=BS_ALLOW)return finish(BS_ERROR);
        }
        if(length){
            if(std::memcmp(work.data(),packet,length)!=0)result=BS_MODIFY;
            std::memcpy(packet,work.data(),length);
        }
        return finish(result);
    }catch(...){return finish(BS_ERROR);}
}
