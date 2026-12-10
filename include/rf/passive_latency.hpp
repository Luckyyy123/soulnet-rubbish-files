#pragma once
#include <array>
#include <cstdint>
namespace rf::latency {


using Tick=std::uint64_t;
struct Peer {std::uint64_t identity=0,generation=0;std::uint32_t address=0;std::uint16_t port=0;};
struct Event {Peer remote{};std::uint32_t pid=0,size=0;Tick us=0;bool send=false;std::uint16_t local_port=0;};
struct Reading {bool available=false;std::uint64_t latest_ms=0,average_ms=0,samples=0;};
class Estimator final {
public:
    static constexpr std::size_t Capacity=16,Window=10;
    static constexpr Tick WarmupUs=10000000,MaxRttUs=10000000,ExpiryUs=15000000;
    static constexpr std::uint32_t SendSize=56,ReceiveSize=68;
    void SetPeers(const std::array<Peer,Capacity>& peers) noexcept {
        std::array<Row,Capacity> next{};
        for(std::size_t i=0;i<Capacity;++i) {
            const auto& p=peers[i];if(!p.identity || !p.generation || !p.address || !p.port)continue;
            bool ambiguous=false;
            for(std::size_t j=0;j<Capacity;++j)if(i!=j && peers[j].identity &&
               p.address==peers[j].address && p.port==peers[j].port)ambiguous=true;
            if(ambiguous)continue;
            for(const auto& old:rows_)if(Same(old.peer,p)){next[i]=old;break;}
            next[i].peer=p;
        }
        rows_=next;
    }
    bool Observe(const Event& e,std::uint32_t game_pid) noexcept {
        if(!game_pid || e.pid!=game_pid || e.size!=(e.send?SendSize:ReceiveSize))return false;
        for(auto& r:rows_)if(r.peer.identity && r.peer.address==e.remote.address && r.peer.port==e.remote.port) {
            if(e.send) {
                if(!r.started){r.started=true;r.first=e.us;}
                if(r.pending && e.us<r.sent)return false;
                if(!r.pending || e.us-r.sent>MaxRttUs || (e.us>=r.first && e.us-r.first<WarmupUs)) {
                    r.sent=e.us;r.pending=true;r.pending_pid=e.pid;r.local_port=e.local_port;
                }
                return true;
            }
            if(!r.pending || e.pid!=r.pending_pid || e.local_port!=r.local_port || e.us<r.sent)return false;
            const auto elapsed=e.us-r.sent;r.pending=false;
            if(elapsed>MaxRttUs)return false;
            r.values[r.cursor++%Window]=elapsed;r.count=(r.count<Window?r.count+1:Window);
            r.latest=elapsed;r.last=e.us;++r.samples;return true;
        }
        return false;
    }
    Reading Read(const Peer& p,Tick now) const noexcept {
        for(const auto& r:rows_)if(Same(r.peer,p) && r.samples && now>=r.last && now-r.last<=ExpiryUs) {
            Tick sum=0;for(std::size_t i=0;i<r.count;++i)sum+=r.values[i];
            return {true,(r.latest+500)/1000,(sum/r.count+500)/1000,r.samples};
        }
        return {};
    }
    static constexpr std::uint32_t SteamIpToEvent(std::uint32_t n) noexcept {
        return (n>>24)|((n>>8)&0xff00u)|((n<<8)&0xff0000u)|(n<<24);
    }
private:
    struct Row {Peer peer{};std::array<Tick,Window> values{};Tick first=0,sent=0,last=0,latest=0;
        std::size_t cursor=0,count=0;std::uint64_t samples=0;std::uint32_t pending_pid=0;bool started=false,pending=false;std::uint16_t local_port=0;};
    static bool Same(const Peer& a,const Peer& b) noexcept {
        return a.identity && a.identity==b.identity && a.generation==b.generation && a.address==b.address && a.port==b.port;
    }
    std::array<Row,Capacity> rows_{};
};
}
