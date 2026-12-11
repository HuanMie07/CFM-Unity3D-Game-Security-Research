#include "cfm/udp_live.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_set>
#include <dirent.h>
#include <unistd.h>
#if defined(__linux__) || defined(__ANDROID__)
#include <arpa/inet.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <sys/socket.h>
#include <time.h>
#endif

namespace cfm::udp {
namespace {
using U=std::uint64_t;
U Now(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
bool Ptr(U p){return p>=0x10000&&p<(U{1}<<48)&&!(p&7);}
template<class T>bool Read(const MemoryRead& r,U p,std::size_t off,T& value){
    value={};return r&&Ptr(p)&&off<(U{1}<<48)-p&&sizeof(T)<=(U{1}<<48)-p-off&&r(p+off,&value,sizeof(value));
}
bool TextIs(const MemoryRead& read,U p,const char* expected){
    const auto size=std::strlen(expected)+1;std::array<char,32> text{};
    return size<=text.size()&&p>=0x10000&&p<(U{1}<<48)-size&&read(p,text.data(),size)&&!std::memcmp(text.data(),expected,size);
}
bool ClassIs(const MemoryRead& read,U type,const char* name,const char* space){
    U n=0,ns=0;return Read(read,type,0x10,n)&&Read(read,type,0x18,ns)&&TextIs(read,n,name)&&TextIs(read,ns,space);
}
bool ObjectIs(const MemoryRead& read,U object,const char* name,const char* space){U type=0;return Read(read,object,0,type)&&ClassIs(read,type,name,space);}
bool Layout(const MemoryRead& read,U base,SessionStage& stage){
    stage=SessionStage::LayoutRead;
    std::array<std::uint8_t,160> bytes{};if(!Read(read,base,0x3f17b3c,bytes))return false;
    stage=SessionStage::LayoutMismatch;
    U hash=14695981039346656037ULL;for(auto b:bytes)hash=(hash^b)*1099511628211ULL;
    return hash==0x27768abf83c07351ULL; // live 1.0.580.880 get_Instance, before any key read
}
bool Once(const MemoryRead& read,U base,Session& s,SessionStage& stage){
    U slot=0,type=0,fields=0,length=0;std::uint8_t running=0,encrypted=0,connected=0;
    std::uint32_t client_room=0;
    stage=SessionStage::OnlineType;
    if(!Read(read,base,0xc850ac8,slot)||!Read(read,slot,0,type)||!ClassIs(read,type,"WNOnlineSubSystem","WNGameBase"))return false;
    stage=SessionStage::StaticFields;if(!Read(read,type,0xa0,fields))return false;
    stage=SessionStage::OnlineInstance;if(!Read(read,fields,0,s.online)||!ObjectIs(read,s.online,"WNOnlineSubSystem","WNGameBase"))return false;
    stage=SessionStage::Handler;if(!Read(read,s.online,0x20,s.handler)||!ObjectIs(read,s.handler,"GameServerHandler","WNNetWork"))return false;
    stage=SessionStage::Client;if(!Read(read,s.handler,0x50,s.client)||!ObjectIs(read,s.client,"GameNetClient","WNNetWork"))return false;
    stage=SessionStage::ConnectionRead;if(!Read(read,s.client,0x24,connected))return false;
    stage=SessionStage::Disconnected;if(connected!=1)return false;
    stage=SessionStage::ClientRoom;if(!Read(read,s.client,0x10,client_room))return false;
    stage=SessionStage::LocalId;if(!Read(read,s.client,0x18,s.local_id)||!s.local_id||s.local_id>UINT32_MAX)return false;
    stage=SessionStage::Port;if(!Read(read,s.client,0xd8,s.server_port)||!s.server_port)return false;
    stage=SessionStage::Socket;if(!Read(read,s.client,0x28,s.socket)||!ObjectIs(read,s.socket,"KcpSocket","WNNetWork"))return false;
    stage=SessionStage::Room;if(!Read(read,s.socket,0x40,s.room))return false;
    stage=SessionStage::RoomMismatch;if(!s.room||s.room!=client_room)return false;
    stage=SessionStage::RunningRead;if(!Read(read,s.socket,0x58,running))return false;
    stage=SessionStage::Stopped;if(running!=1)return false;
    stage=SessionStage::EncryptionRead;if(!Read(read,s.socket,0x70,encrypted))return false;
    stage=SessionStage::EncryptionDisabled;if(encrypted!=1)return false;
    stage=SessionStage::KeyArray;if(!Read(read,s.socket,0x68,s.array))return false;
    stage=SessionStage::KeyLength;if(!Read(read,s.array,0x18,length)||length!=16)return false;
    stage=SessionStage::KeyRead;if(!Read(read,s.array,0x20,s.key))return false;
    stage=SessionStage::EmptyKey;
    return std::any_of(s.key.begin(),s.key.end(),[](auto b){return b!=0;});
}
struct Flow {
    std::uint32_t local=0,remote=0;std::uint16_t local_port=0,remote_port=0;U inode=0;
    bool operator==(const Flow& b)const{return local==b.local&&remote==b.remote&&local_port==b.local_port&&remote_port==b.remote_port&&inode==b.inode;}
};
bool Endpoint(const std::string& value,std::uint32_t& addr,std::uint16_t& port){
    if(value.size()!=13||value[8]!=':')return false;
    try{std::size_t used=0;const auto a=std::stoul(value.substr(0,8),&used,16);if(used!=8||a>UINT32_MAX)return false;
        const auto p=std::stoul(value.substr(9),&used,16);if(used!=4||p>65535||!p)return false;
        // /proc/net is native-endian. The supported Android target is LE ARM64.
        const auto n=static_cast<std::uint32_t>(a);addr=((n&0xff)<<24)|((n&0xff00)<<8)|((n>>8)&0xff00)|(n>>24);
        port=static_cast<std::uint16_t>(p);return true;
    }catch(...){return false;}
}
bool FindFlow(pid_t pid,std::uint16_t port,Flow& out){
    const std::string directory="/proc/"+std::to_string(pid);
    std::ifstream status(directory+"/status");std::string line;unsigned uid=UINT32_MAX;
    while(std::getline(status,line))if(line.rfind("Uid:",0)==0){std::istringstream in(line.substr(4));in>>uid;break;}
    if(uid==UINT32_MAX)return false;
    DIR* dir=opendir((directory+"/fd").c_str());if(!dir)return false;
    std::unordered_set<U> inodes;unsigned count=0;bool bounded=true;
    while(auto* entry=readdir(dir)){
        if(entry->d_name[0]=='.')continue;if(++count>8192){bounded=false;break;}
        std::array<char,128> link{};const auto n=readlink((directory+"/fd/"+entry->d_name).c_str(),link.data(),link.size()-1);
        if(n<=0)continue;U inode=0;unsigned long long value=0;int consumed=0;
        if(std::sscanf(link.data(),"socket:[%llu]%n",&value,&consumed)==1&&consumed==n){inode=value;inodes.insert(inode);}
    }
    closedir(dir);if(!bounded||inodes.empty())return false;
    std::ifstream udp(directory+"/net/udp");if(!udp)return false;
    std::getline(udp,line);unsigned matches=0;count=0;
    while(std::getline(udp,line)){
        if(++count>16384)return false;
        std::istringstream in(line);std::string index,local,remote,state,queues,timer,retransmits;unsigned owner=0;U timeout=0,inode=0;
        if(!(in>>index>>local>>remote>>state>>queues>>timer>>retransmits>>owner>>timeout>>inode))continue;
        if(state!="01"||owner!=uid||!inodes.count(inode))continue;
        Flow f;f.inode=inode;
        if(!Endpoint(local,f.local,f.local_port)||!Endpoint(remote,f.remote,f.remote_port)||f.remote_port!=port||
           !f.local||!f.remote||(f.remote>>24)==127)continue;
        out=f;++matches;
    }
    return matches==1;
}

class Capture {
    int fd_=-1;
public:
    ~Capture(){Close();}
    void Close(){if(fd_>=0)close(fd_);fd_=-1;}
    bool Open(const Flow& f,int& error){
        Close();error=0;
#if defined(__linux__) || defined(__ANDROID__)
        // Protocol 0 receives nothing until the exact-flow filter is installed.
        fd_=socket(AF_PACKET,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
        if(fd_<0){error=errno;return false;}
        std::vector<sock_filter> b;
        auto stmt=[&](unsigned short code,std::uint32_t k){b.push_back({code,0,0,k});};
        auto eq=[&](std::uint32_t k){b.push_back({BPF_JMP|BPF_JEQ|BPF_K,0,255,k});};
        stmt(BPF_LD|BPF_B|BPF_ABS,0);stmt(BPF_ALU|BPF_AND|BPF_K,0xf0);eq(0x40);
        stmt(BPF_LD|BPF_B|BPF_ABS,9);eq(17);
        stmt(BPF_LD|BPF_H|BPF_ABS,6);b.push_back({BPF_JMP|BPF_JSET|BPF_K,255,0,0x3fff});
        stmt(BPF_LD|BPF_W|BPF_ABS,12);eq(f.remote);
        stmt(BPF_LD|BPF_W|BPF_ABS,16);eq(f.local);
        stmt(BPF_LDX|BPF_B|BPF_MSH,0);stmt(BPF_LD|BPF_H|BPF_IND,0);eq(f.remote_port);
        stmt(BPF_LD|BPF_H|BPF_IND,2);eq(f.local_port);
        stmt(BPF_LD|BPF_B|BPF_IND,8);eq(0x44);
        stmt(BPF_RET|BPF_K,65535);stmt(BPF_RET|BPF_K,0);
        for(std::size_t i=0;i<b.size();++i){if(b[i].jt==255)b[i].jt=static_cast<unsigned char>(b.size()-i-2);if(b[i].jf==255)b[i].jf=static_cast<unsigned char>(b.size()-i-2);}
        sock_fprog program{static_cast<unsigned short>(b.size()),b.data()};int yes=1;
        sockaddr_ll address{};address.sll_family=AF_PACKET;address.sll_protocol=htons(ETH_P_IP);
        if(setsockopt(fd_,SOL_SOCKET,SO_ATTACH_FILTER,&program,sizeof(program))||
           setsockopt(fd_,SOL_SOCKET,SO_TIMESTAMPNS,&yes,sizeof(yes))||
           bind(fd_,reinterpret_cast<sockaddr*>(&address),sizeof(address))){error=errno;Close();return false;}
        return true;
#else
        (void)f;error=ENOTSUP;return false;
#endif
    }
    // 1 packet, 0 drained, -1 failed, 2 truncated/stale. The kernel receive
    // timestamp, not dequeue time, determines age. No queued packet is renewed.
    int Read(const Flow& flow,std::vector<std::uint8_t>& payload,U& arrival,int& error){
        payload.clear();arrival=0;error=0;
#if defined(__linux__) || defined(__ANDROID__)
        if(fd_<0){error=EBADF;return -1;}
        std::array<std::uint8_t,65536> bytes{};alignas(cmsghdr) std::array<std::uint8_t,256> control{};
        iovec io{bytes.data(),bytes.size()};msghdr message{};message.msg_iov=&io;message.msg_iovlen=1;
        message.msg_control=control.data();message.msg_controllen=control.size();
        const auto n=recvmsg(fd_,&message,MSG_DONTWAIT);
        if(n<0){if(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR)return 0;error=errno;return -1;}
        if(n<28||message.msg_flags&(MSG_TRUNC|MSG_CTRUNC))return 2;
        timespec stamp{};bool stamped=false;
        for(auto* c=CMSG_FIRSTHDR(&message);c;c=CMSG_NXTHDR(&message,c))
            if(c->cmsg_level==SOL_SOCKET&&c->cmsg_type==SCM_TIMESTAMPNS&&c->cmsg_len>=CMSG_LEN(sizeof(stamp))){std::memcpy(&stamp,CMSG_DATA(c),sizeof(stamp));stamped=true;}
        timespec wall{};clock_gettime(CLOCK_REALTIME,&wall);const U now=Now();
        if(!stamped||stamp.tv_nsec<0||stamp.tv_nsec>=1000000000)return 2;
        const auto age=(std::int64_t(wall.tv_sec)-stamp.tv_sec)*1000000000LL+wall.tv_nsec-stamp.tv_nsec;
        // The receive timestamp is authoritative, but a short scheduler or
        // binder delay must not discard an otherwise valid packet before the
        // scene sampler can consume it.  Ordering in PositionStore still
        // prevents an older packet from replacing a newer one.
        if(age<0||age>static_cast<std::int64_t>(kCapturePacketMaxAgeMs)*1000000LL||
           U(age/1000000)>now)return 2;
        arrival=now-U(age/1000000);
        const auto u16=[&](std::size_t i){return unsigned(bytes[i])*256+bytes[i+1];};
        const auto u32=[&](std::size_t i){return (std::uint32_t(u16(i))<<16)|u16(i+2);};
        const std::size_t ihl=(bytes[0]&15)*4;
        if(bytes[0]>>4!=4||ihl<20||ihl+8>std::size_t(n)||bytes[9]!=17||
           (u16(6)&0x3fff)||u32(12)!=flow.remote||u32(16)!=flow.local||
           u16(ihl)!=flow.remote_port||u16(ihl+2)!=flow.local_port)return 2;
        const auto size=u16(ihl+4),ip_size=u16(2);
        if(size<8||ihl+size!=ip_size||ip_size>std::size_t(n))return 2;
        payload.assign(bytes.begin()+static_cast<std::ptrdiff_t>(ihl+8),bytes.begin()+static_cast<std::ptrdiff_t>(ihl+size));
        return 1;
#else
        (void)flow;error=ENOTSUP;return -1;
#endif
    }
};
}
bool Session::operator==(const Session& b)const{
    return online==b.online&&handler==b.handler&&client==b.client&&socket==b.socket&&array==b.array&&
        local_id==b.local_id&&room==b.room&&server_port==b.server_port&&key==b.key;
}
bool ReadSession(const MemoryRead& read,U base,Session& out,State& state,SessionReadStatus* status){
    SessionReadStatus local;auto& d=status?*status:local;d={};
    out={};state=State::LayoutMismatch;if(!Layout(read,base,d.stage))return false;
    Session before,after;state=State::SessionUnavailable;
    d.pass=1;if(!Once(read,base,before,d.stage))return false;
    d.pass=2;if(!Once(read,base,after,d.stage))return false;
    d.stage=SessionStage::Changed;if(!(before==after))return false;
    out=before;state=State::Ready;d.stage=SessionStage::Ready;return true;
}
const char* StateName(State state){switch(state){
case State::Waiting:return "等待 UDP 会话";case State::Ready:return "UDP 坐标接收正常";
case State::ProcessLost:return "游戏进程已变化";case State::LayoutMismatch:return "游戏网络布局未匹配";
case State::SessionUnavailable:return "当前对局会话尚未就绪";case State::FlowUnavailable:return "未找到已验证的 IPv4 游戏 UDP 连接";
case State::CaptureUnavailable:return "系统未开放 UDP 只读收包能力";case State::NoCoordinates:return "等待新鲜 UDP 人物坐标";
}return "未知 UDP 状态";}
struct LiveSource::Impl {
    MemoryRead read;U base=0,world=0,game=0,last_flow_check=0;
    std::shared_ptr<ProcessIdentityGate> identity;
    Session session;Flow flow;bool active=false;Capture capture;PositionStore store;
    std::unordered_set<std::uint32_t> removed_ids;
    std::atomic<std::uint64_t> render_delay_ms{0};
    // A session getter can briefly report disconnected while the game swaps
    // cameras, replays, or camps.  Keep the verified capture and store for a
    // bounded interval instead of clearing them on the first failed read.
    U last_good_session_ms=0;
    mutable std::mutex mutex;Statistics statistics;
    void Publish(const Statistics& s){std::lock_guard<std::mutex> lock(mutex);statistics=s;}
    Statistics Stats()const{std::lock_guard<std::mutex> lock(mutex);return statistics;}
    void Reset(){capture.Close();store.Clear();session={};flow={};active=false;last_flow_check=0;
        last_good_session_ms=0;world=game=0;removed_ids.clear();}
    bool InTransitionGrace(U now,U expected_world,U expected_game)const{
        return active&&world==expected_world&&game==expected_game&&last_good_session_ms&&
               now>=last_good_session_ms&&now-last_good_session_ms<=kSessionTransitionGraceMs;
    }
};
LiveSource::LiveSource(MemoryRead read,U base,std::shared_ptr<ProcessIdentityGate> identity):impl_(std::make_unique<Impl>()){
    impl_->read=std::move(read);impl_->base=base;impl_->identity=std::move(identity);
}
LiveSource::~LiveSource()=default;
void LiveSource::Reset(){impl_->Reset();auto s=impl_->Stats();s.state=State::Waiting;s.last_position_ms=0;
    s.session_stage=SessionStage::NotChecked;s.session_pass=0;impl_->Publish(s);}
Statistics LiveSource::Stats()const{return impl_->Stats();}
bool LiveSource::Begin(U world,U game){
    auto& i=*impl_;auto s=i.Stats();
    const auto now=Now();
    const auto fail=[&](State state,int error=0){
        if(state==State::ProcessLost||state==State::Waiting){s.session_stage=SessionStage::NotChecked;s.session_pass=0;}
        // Process loss and a verified world/game change are hard boundaries.
        // For the remaining transport states, retain the already verified
        // capture only while the same scene is inside the bounded transition
        // grace interval.  Returning true lets Scene/EndScene keep the last
        // complete actor frame; no timestamp is renewed by this path.
        const bool transient=state==State::SessionUnavailable||state==State::FlowUnavailable||
            state==State::CaptureUnavailable||state==State::NoCoordinates;
        if(transient&&i.InTransitionGrace(now,world,game)){
            s.state=state;s.system_error=error;i.Publish(s);return true;
        }
        i.Reset();s.state=state;s.system_error=error;s.last_position_ms=0;i.Publish(s);return false;
    };
    if(!i.identity||!i.identity->Check())return fail(State::ProcessLost);
    Session current;State error;
    if(!Ptr(world)||!Ptr(game))return fail(State::Waiting);
    SessionReadStatus detail;
    const auto session_read=[&](Session& out){
        const bool ok=ReadSession(i.read,i.base,out,error,&detail);
        s.session_stage=detail.stage;s.session_pass=detail.pass;
        if(!ok)++s.session_failures;
        return ok;
    };
    if(!session_read(current))return fail(error);
    const bool changed=!i.active||!(current==i.session)||i.world!=world||i.game!=game;
    Flow flow=i.flow;
    if(changed||now<i.last_flow_check||now-i.last_flow_check>=250){
        if(!FindFlow(i.identity->identity().pid,current.server_port,flow))return fail(State::FlowUnavailable);
        i.last_flow_check=now;
    }
    if(changed||!(flow==i.flow)){
        i.Reset();int system_error=0;if(!i.capture.Open(flow,system_error))return fail(State::CaptureUnavailable,system_error);
        i.flow=flow;i.session=current;i.world=world;i.game=game;i.last_flow_check=now;i.active=true;
        i.last_good_session_ms=now;
        ++s.epoch;s.last_position_ms=0;s.system_error=0;
    }
    std::vector<std::uint8_t> payload;
    for(unsigned n=0;n<256;++n){
        U received=0;int system_error=0;const int result=i.capture.Read(i.flow,payload,received,system_error);
        if(result<0)return fail(State::CaptureUnavailable,system_error);
        if(result==0)break;if(result==2){++s.stale_packets;continue;}
        ++s.datagrams;Decoded decoded;DecodeError decode_error;
        if(!DecodeD(payload.data(),payload.size(),i.session.key,decoded,decode_error)){++s.errors;continue;}
        ++s.decoded;s.position_records+=decoded.positions.size();
        std::unordered_set<std::uint32_t> removed;
        for(const auto& event:decoded.events){
            i.store.Erase(event.id);
            if(event.removed){removed.insert(event.id);i.removed_ids.insert(event.id);}
        }
        // A removal must never be undone by an older position bundled into
        // the same datagram. Wait for a later verified actor packet instead.
        for(const auto& position:decoded.positions)if(!removed.count(position.id)&&i.store.Ingest(position,received)){
            i.removed_ids.erase(position.id);
            ++s.accepted_records;s.last_position_ms=std::max(s.last_position_ms,received);
        }
    }
    if(!i.identity->Check())return fail(State::ProcessLost);
    Session after;if(!session_read(after))return fail(error);
    if(!(after==i.session)){s.session_stage=SessionStage::Changed;++s.session_failures;return fail(State::SessionUnavailable);}
    const auto end=Now();
    if(s.last_position_ms&&end>=s.last_position_ms&&end-s.last_position_ms<=kLiveCoordinateGraceMs){
        s.state=State::Ready;i.last_good_session_ms=end;
    }else s.state=State::NoCoordinates;
    i.Publish(s);return true;
}
std::optional<Sample> LiveSource::Lookup(std::uint32_t id)const{
    if(!impl_->active)return std::nullopt;
    const auto now=Now();
    const auto delay=impl_->render_delay_ms.load(std::memory_order_relaxed);
    if(const auto fresh=impl_->store.Get(id,now,kLiveCoordinateGraceMs,delay))return fresh;
    // Some server snapshots contain only changed positions. If the last
    // verified sample says the actor is stationary, retain it for a bounded
    // visual interval instead of producing a periodic zero-person blink.
    const auto stationary=impl_->store.Get(id,now,kStationaryVisualGraceMs,delay);
    if(stationary&&Stationary(*stationary))return stationary;
    return std::nullopt;
}
bool LiveSource::IsRemoved(std::uint32_t id)const{
    return impl_->removed_ids.count(id)!=0;
}
void LiveSource::SetRenderDelayMs(std::uint64_t delay_ms){
    impl_->render_delay_ms.store(std::min<std::uint64_t>(delay_ms,300),std::memory_order_relaxed);
}
bool LiveSource::End(){
    auto& i=*impl_;
    if(!i.active)return false; // Keep the failure published by Begin().
    if(!i.identity||!i.identity->Check()){
        Reset();auto s=i.Stats();s.state=State::ProcessLost;i.Publish(s);return false;
    }
    Session after;State error;SessionReadStatus detail;auto s=i.Stats();
    const bool read_ok=ReadSession(i.read,i.base,after,error,&detail);
    s.session_stage=detail.stage;s.session_pass=detail.pass;
    if(!read_ok){
        ++s.session_failures;
        const auto now=Now();
        if(i.InTransitionGrace(now,i.world,i.game)){
            s.state=error;s.system_error=0;i.Publish(s);return true;
        }
        i.Reset();s.state=error;s.system_error=0;s.last_position_ms=0;i.Publish(s);return false;
    }
    if(!(after==i.session)){
        i.Reset();s.state=State::SessionUnavailable;s.session_stage=SessionStage::Changed;
        ++s.session_failures;s.system_error=0;s.last_position_ms=0;i.Publish(s);return false;
    }
    i.last_good_session_ms=Now();i.Publish(s);return true;
}
} // namespace cfm::udp
