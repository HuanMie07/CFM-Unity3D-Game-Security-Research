#include "cfm/udp_coordinates.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <zlib.h>

namespace cfm::udp {
void Wipe(void* p,std::size_t size)noexcept{
    auto* bytes=static_cast<volatile std::uint8_t*>(p);while(size--)*bytes++=0;
}
namespace {
constexpr std::size_t kMaximumDatagram=65535,kMaximumPlaintext=1048576,kCapacity=64;
constexpr std::uint64_t kHistoryWindowMs=1000;
constexpr std::size_t kHistoryPerId=256;
struct Cursor {
    const std::uint8_t* p;std::size_t n,at=0;bool valid=true;
    const std::uint8_t* Take(std::size_t size){
        if(!valid||size>n-at){valid=false;return nullptr;}
        auto* out=p+at;at+=size;return out;
    }
    std::uint32_t Uint(unsigned size){
        if(!size||size>4){valid=false;return 0;}
        auto* b=Take(size);if(!b)return 0;std::uint32_t v=0;
        for(unsigned i=0;i<size;++i)v|=std::uint32_t(b[i])<<(8*i);return v;
    }
    std::int32_t Sint(unsigned size){
        const std::uint32_t u=Uint(size);if(!valid)return 0;
        const auto v=(u&(std::uint32_t{1}<<(size*8-1)))?
            std::int64_t(u)-(std::int64_t{1}<<(size*8)):std::int64_t(u);
        return static_cast<std::int32_t>(v);
    }
    bool End()const{return valid&&at==n;}
};
std::uint32_t Big(const std::uint8_t* p){
    return (std::uint32_t(p[0])<<24)|(std::uint32_t(p[1])<<16)|(std::uint32_t(p[2])<<8)|p[3];
}
void PutBig(std::uint8_t* p,std::uint32_t v){for(int i=3;i>=0;--i){p[i]=v&255;v>>=8;}}
bool Finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
bool Bounded(Vec3 p){return Finite(p)&&std::abs(p.x)<=100000&&std::abs(p.y)<=100000&&std::abs(p.z)<=100000;}
bool Decrypt(const std::uint8_t* data,std::size_t n,const Key& key,std::vector<std::uint8_t>& out){
    if(n<8||n%8)return false;
    out.resize(n);std::array<std::uint8_t,8> previous_d{},previous_c{},d{},block{};
    std::array<std::uint32_t,4> k{};for(unsigned i=0;i<4;++i)k[i]=Big(key.data()+i*4);
    for(std::size_t offset=0;offset<n;offset+=8){
        for(unsigned i=0;i<8;++i)block[i]=data[offset+i]^previous_d[i];
        std::uint32_t x=Big(block.data()),y=Big(block.data()+4),sum=0xe3779b90;
        for(unsigned round=0;round<16;++round){
            y-=((x<<4)+k[2])^(x+sum)^((x>>5)+k[3]);
            x-=((y<<4)+k[0])^(y+sum)^((y>>5)+k[1]);sum-=0x9e3779b9;
        }
        PutBig(d.data(),x);PutBig(d.data()+4,y);
        for(unsigned i=0;i<8;++i)out[offset+i]=d[i]^previous_c[i];
        previous_d=d;std::copy_n(data+offset,8,previous_c.begin());
    }
    Wipe(k.data(),sizeof(k));Wipe(d.data(),d.size());Wipe(block.data(),block.size());
    Wipe(previous_d.data(),previous_d.size());Wipe(previous_c.data(),previous_c.size());
    const auto skip=std::size_t(out[0]&7)+1;
    if(skip>=out.size()){Wipe(out.data(),out.size());out.clear();return false;}
    const auto remaining=out.size()-skip;
    std::memmove(out.data(),out.data()+skip,remaining);Wipe(out.data()+remaining,skip);
    out.resize(remaining);return true;
}
bool Inflate(std::vector<std::uint8_t>& data){
    std::size_t capacity=std::max<std::size_t>(65536,data.size()*8);
    if(data.empty()||capacity>kMaximumPlaintext)return false;
    while(capacity*2<=kMaximumPlaintext)capacity*=2;
    std::vector<std::uint8_t> output(capacity+1);
    z_stream z{};z.next_in=data.data();z.avail_in=static_cast<uInt>(data.size());
    z.next_out=output.data();z.avail_out=static_cast<uInt>(output.size());
    if(inflateInit(&z)!=Z_OK)return false;
    const int code=inflate(&z,Z_FINISH);const auto size=z.total_out;inflateEnd(&z);
    const bool ok=code==Z_STREAM_END&&size<=capacity;
    if(ok){output.resize(size);Wipe(data.data(),data.size());data.swap(output);}
    Wipe(output.data(),output.size());return ok;
}
bool Positions(Cursor& r,Decoded& decoded){
    const auto count=r.Uint(1),sequence=r.Uint(4);r.Uint(4);const auto tick=r.Uint(4);
    if(!r.valid||count>kCapacity||decoded.positions.size()+count>kCapacity)return false;
    for(unsigned index=0;index<count;++index){
        Position p;p.sequence=sequence;p.tick=tick;p.flags=static_cast<std::uint16_t>(r.Uint(2));
        std::array<std::int32_t,3> xyz{},vel{};
        if(p.flags&1){
            p.id=r.Uint(((p.flags>>1)&3)+1);
            for(unsigned i=0;i<3;++i)xyz[i]=r.Sint(((p.flags>>(3+2*i))&3)+1);
            for(auto& v:vel)v=r.Sint(2);
            r.Take(3);if(p.flags&0x200)r.Take(1);if(p.flags&0x400)r.Take(2);
            if(p.flags&0x800)r.Take(1);if(p.flags&0x1000)r.Take(2);r.Take(p.flags&0x2000?2:1);
        }else{
            p.id=r.Uint(4);for(auto& v:xyz)v=r.Sint(4);for(auto& v:vel)v=r.Sint(2);r.Take(12);
        }
        if(!r.valid||!p.id)return false;
        p.xyz={float(xyz[0])*0.0001f,float(xyz[1])*0.0001f,float(xyz[2])*0.0001f};
        p.velocity={float(vel[0])*0.01f,float(vel[1])*0.01f,float(vel[2])*0.01f};
        if(!Bounded(p.xyz))return false;decoded.positions.push_back(p);
    }
    return r.End();
}
bool Events(Cursor& r,std::uint32_t kind,unsigned depth,Decoded& out){
    if(depth>3)return false;
    if(kind==6||kind==7){
        const auto id=r.Uint(4);r.Uint(1);
        if(kind==6){r.Take(32+47);const auto extra=r.Uint(1);r.Take(extra);}
        if(!id||!r.End()||out.events.size()>=kCapacity)return false;
        out.events.push_back({id,kind==7});return true;
    }
    if(kind==48||kind==522){
        const auto count=r.Uint(1);
        for(unsigned i=0;i<count&&r.valid;++i){
            const auto size=r.Uint(2);auto* start=r.Take(size);
            if(!start||size<2)return false;Cursor sub{start,size};const auto next=sub.Uint(2);
            if(!Events(sub,next,depth+1,out))return false;
        }
        return r.End();
    }
    return r.valid; // Unknown event bodies are ignored, never stored as text.
}
bool Plain(const std::vector<std::uint8_t>& data,Decoded& out){
    Cursor r{data.data(),data.size()};const auto kind=r.Uint(2);if(!r.valid)return false;
    ++out.messages;
    if(kind==518)return Positions(r,out);
    if(kind==6||kind==7||kind==48||kind==522)return Events(r,kind,0,out);
    return true;
}
bool Later(std::uint32_t a,std::uint32_t b){const auto delta=a-b;return delta&&delta<0x80000000U;}
}
const char* ErrorName(DecodeError e){switch(e){
case DecodeError::None:return "none";case DecodeError::Envelope:return "envelope";
case DecodeError::Cipher:return "cipher";case DecodeError::Compression:return "compression";
case DecodeError::Message:return "message";case DecodeError::Capacity:return "capacity";}
return "unknown";}
bool DecodeD(const std::uint8_t* data,std::size_t size,const Key& key,Decoded& out,DecodeError& error){
    out={};error=DecodeError::Envelope;
    if(!data||size<22||size>kMaximumDatagram)return false;
    Decoded candidate;std::size_t at=0;
    const auto frame=[&](const std::uint8_t* p,std::size_t n){
        error=DecodeError::Cipher;if(n<10||(n-2)%8)return false;
        std::vector<std::uint8_t> plain;
        if(!Decrypt(p+2,n-2,key,plain))return false;
        bool ok=true;
        if(p[0]&1){error=DecodeError::Compression;ok=Inflate(plain);}
        if(ok){error=DecodeError::Message;ok=Plain(plain,candidate);}
        Wipe(plain.data(),plain.size());return ok;
    };
    while(at<size){
        error=DecodeError::Envelope;if(size-at<22||data[at]!=0x44)return false;
        const auto* h=data+at;const auto mode=h[1];
        const std::size_t body=std::size_t(h[3])|(std::size_t(h[4])<<8)|(std::size_t(h[5])<<16);
        if(body>size-at-22||++candidate.envelopes>256)return false;
        // A known empty D ACK has mode 2. Unknown nonempty modes cannot be
        // silently classified as successfully decoded coordinate traffic.
        if(mode>2||(mode==2&&body))return false;
        if(body&&mode==0){if(!frame(h+22,body))return false;}
        if(body&&mode==1){
            Cursor r{h+22,body};unsigned frames=0;
            while(r.at<r.n){
                const auto n=r.Uint(2);auto* p=r.Take(n);
                if(!p||n<10||++frames>256){error=DecodeError::Envelope;return false;}
                if(!frame(p,n))return false;
            }
        }
        at+=22+body;
    }
    out=std::move(candidate);error=DecodeError::None;return true;
}
void PositionStore::Clear(){records_.clear();}
void PositionStore::Erase(std::uint32_t id){records_.erase(id);}
bool PositionStore::Ingest(const Position& p,std::uint64_t received){
    if(!p.id||!received||!Bounded(p.xyz)||!Finite(p.velocity))return false;
    const auto old=records_.find(p.id);
    if(old==records_.end()&&records_.size()>=256)return false;
    auto& history=records_[p.id];
    if(!history.empty()){
        const auto& prior=history.back();
        if(received<prior.received_ms||!Later(p.sequence,prior.position.sequence))return false;
        if(p.tick!=prior.position.tick&&!Later(p.tick,prior.position.tick))return false;
    }
    history.push_back({p,received});
    while(history.size()>kHistoryPerId)history.pop_front();
    while(history.size()>1&&received>history.front().received_ms&&
          received-history.front().received_ms>kHistoryWindowMs)history.pop_front();
    return true;
}
std::optional<Sample> PositionStore::Get(std::uint32_t id,std::uint64_t now,std::uint64_t age,
                                         std::uint64_t render_delay_ms)const{
    const auto found=records_.find(id);if(found==records_.end()||!now||found->second.empty())return std::nullopt;
    const auto& history=found->second;
    const auto& latest=history.back();
    if(now<latest.received_ms)return std::nullopt;
    const auto delay=std::min<std::uint64_t>(render_delay_ms,300);
    const auto target=now>delay?now-delay:0;
    const Sample* selected=nullptr;
    if(!delay){
        selected=&latest;
    }else{
        // Walk newest-to-oldest and choose the newest sample at or before the
        // requested render time.  If the bounded history has not filled far
        // enough yet, use the newest available sample rather than blanking a
        // just-started actor; freshness below still applies.
        for(auto it=history.rbegin();it!=history.rend();++it)
            if(it->received_ms<=target){selected=&*it;break;}
        if(!selected)selected=&latest;
    }
    if(now<selected->received_ms||now-selected->received_ms>
       std::min<std::uint64_t>(age,500))return std::nullopt;
    return *selected;
}
bool AtNetworkRoot(Vec3 network,Vec3 root,const std::array<Joint,kBoneCount>& joints,
                   std::array<Joint,kBoneCount>& out){
    out={};if(!Bounded(network)||!Finite(root))return false;
    std::array<Joint,kBoneCount> candidate{};bool any=false;
    for(std::size_t i=0;i<joints.size();++i)if(joints[i].valid){
        const auto v=joints[i].world;const Vec3 delta{v.x-root.x,v.y-root.y,v.z-root.z};
        if(!Finite(delta)||std::hypot(delta.x,delta.y,delta.z)>5.0f)return false;
        const Vec3 result{network.x+delta.x,network.y+delta.y,network.z+delta.z};
        if(!Bounded(result))return false;candidate[i]={result,true};any=true;
    }
    if(any)out=candidate;return any;
}
} // namespace cfm::udp
