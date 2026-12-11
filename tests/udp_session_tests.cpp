#include "cfm/udp_live.hpp"
#include <cassert>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <filesystem>
#include <cstdlib>
#include <unistd.h>
using U=std::uint64_t;
namespace {
constexpr U base=0x10000000,slot=0x100000,type=0x110000,fields=0x120000,
    online=0x130000,handler=0x140000,client=0x150000,socket=0x160000,array=0x170000;
struct Memory {
    std::map<U,std::uint8_t> bytes;
    void put(U at,const void* p,std::size_t n){const auto* b=static_cast<const std::uint8_t*>(p);for(std::size_t i=0;i<n;++i)bytes[at+i]=b[i];}
    template<class T>void put(U at,T v){put(at,&v,sizeof(v));}
    void text(U at,const char* s){put(at,s,std::strlen(s)+1);}
    bool read(U at,void* out,std::size_t n)const{auto* b=static_cast<std::uint8_t*>(out);for(std::size_t i=0;i<n;++i){auto found=bytes.find(at+i);if(found==bytes.end())return false;b[i]=found->second;}return true;}
    void object(U at,U klass,const char* name,const char* space){
        put(at,klass);put(klass+0x10,klass+0x200);put(klass+0x18,klass+0x300);text(klass+0x200,name);text(klass+0x300,space);
    }
    Memory(){
        std::ifstream in(CFM_UDP_GETTER,std::ios::binary);std::array<std::uint8_t,160> code{};in.read(reinterpret_cast<char*>(code.data()),code.size());assert(in);
        put(base+0x3f17b3c,code);put(base+0xc850ac8,slot);put(slot,type);
        object(online,type,"WNOnlineSubSystem","WNGameBase");put(type+0xa0,fields);put(fields,online);
        object(handler,0x180000,"GameServerHandler","WNNetWork");put(online+0x20,handler);
        object(client,0x190000,"GameNetClient","WNNetWork");put(handler+0x50,client);
        object(socket,0x1a0000,"KcpSocket","WNNetWork");put(client+0x28,socket);
        put(client+0x24,std::uint8_t(1));put(client+0x10,std::uint32_t(7));put(client+0x18,U(42));put(client+0xd8,std::uint16_t(9000));
        put(socket+0x40,std::uint32_t(7));put(socket+0x58,std::uint8_t(1));put(socket+0x70,std::uint8_t(1));
        put(socket+0x68,array);put(array+0x18,U(16));cfm::udp::Key key{};for(unsigned i=0;i<16;++i)key[i]=i;put(array+0x20,key);
    }
};
}
int main(){
    using namespace cfm;using namespace cfm::udp;
    Memory m;unsigned calls=0;
    MemoryRead read=[&](U a,void* p,std::size_t n){++calls;return m.read(a,p,n);};
    Session session;State state;SessionReadStatus detail;
    assert(ReadSession(read,base,session,state,&detail));const auto total=calls;
    assert(state==State::Ready&&session.room==7&&session.local_id==42&&session.server_port==9000);
    assert(detail.stage==SessionStage::Ready&&detail.pass==2);
    const SessionStage invalid_stages[]={SessionStage::LayoutMismatch,SessionStage::OnlineType,
        SessionStage::Disconnected,SessionStage::RoomMismatch,SessionStage::Stopped,
        SessionStage::EncryptionDisabled,SessionStage::KeyLength,SessionStage::EmptyKey,
        SessionStage::LocalId,SessionStage::Port,SessionStage::Handler,SessionStage::Client,SessionStage::Socket};
    for(unsigned bad=0;bad<std::size(invalid_stages);++bad){
        m=Memory{};
        if(bad==0)m.put(base+0x3f17b3c,std::uint8_t(0));
        if(bad==1)m.text(type+0x300,"WrongSpace");
        if(bad==2)m.put(client+0x24,std::uint8_t(0));
        if(bad==3)m.put(socket+0x40,std::uint32_t(8));
        if(bad==4)m.put(socket+0x58,std::uint8_t(0));
        if(bad==5)m.put(socket+0x70,std::uint8_t(0));
        if(bad==6)m.put(array+0x18,U(17));
        if(bad==7)m.put(array+0x20,Key{});
        if(bad==8)m.put(client+0x18,U(UINT32_MAX)+1);
        if(bad==9)m.put(client+0xd8,std::uint16_t(0));
        if(bad==10)m.text(0x180300,"WrongSpace");
        if(bad==11)m.text(0x190300,"WrongSpace");
        if(bad==12)m.text(0x1a0300,"WrongSpace");
        session.local_id=99;session.key.fill(0xff);
        assert(!ReadSession(read,base,session,state,&detail)&&session==Session{});
        assert(detail.stage==invalid_stages[bad]&&detail.pass==(bad?1u:0u));
        assert(state==(bad?State::SessionUnavailable:State::LayoutMismatch));
    }
    m=Memory{};unsigned key_reads=0;
    MemoryRead changing=[&](U a,void* p,std::size_t n){bool ok=m.read(a,p,n);if(a==array+0x20&&++key_reads==1)m.put(array+0x20,std::uint8_t(88));return ok;};
    assert(!ReadSession(changing,base,session,state,&detail)&&session==Session{});
    assert(detail.stage==SessionStage::Changed&&detail.pass==2&&state==State::SessionUnavailable);
    std::vector<SessionStage> stages{SessionStage::LayoutRead};
    const std::vector<std::pair<SessionStage,unsigned>> groups={
        {SessionStage::OnlineType,6},{SessionStage::StaticFields,1},{SessionStage::OnlineInstance,6},
        {SessionStage::Handler,6},{SessionStage::Client,6},{SessionStage::ConnectionRead,1},
        {SessionStage::ClientRoom,1},{SessionStage::LocalId,1},{SessionStage::Port,1},
        {SessionStage::Socket,6},{SessionStage::Room,1},{SessionStage::RunningRead,1},
        {SessionStage::EncryptionRead,1},{SessionStage::KeyArray,1},{SessionStage::KeyLength,1},{SessionStage::KeyRead,1}};
    for(unsigned pass=0;pass<2;++pass)for(const auto& group:groups)stages.insert(stages.end(),group.second,group.first);
    assert(stages.size()==total);
    for(unsigned fail=1;fail<=total;++fail){
        m=Memory{};calls=0;
        MemoryRead broken=[&](U a,void* p,std::size_t n){if(++calls==fail){std::memset(p,0xa5,n);return false;}return m.read(a,p,n);};
        session.local_id=99;session.key.fill(0xff);
        assert(!ReadSession(broken,base,session,state,&detail)&&session==Session{});
        assert(detail.stage==stages[fail-1]);
        const unsigned pass=fail==1?0:(fail<=1+(total-1)/2?1:2);
        assert(detail.pass==pass);
    }
    m=Memory{};assert(ReadSession(read,base,session,state,&detail));
    assert(detail.stage==SessionStage::Ready&&detail.pass==2&&state==State::Ready);
    assert(ReadSession(read,base,session,state)); // Existing callers need no diagnostic argument.
    for(unsigned i=0;i<static_cast<unsigned>(SessionStage::Count);++i)
        assert(std::string(SessionStageName(static_cast<SessionStage>(i)))!="unknown");
    assert(std::string(SessionStageName(SessionStage::Count))=="unknown");

    char temp[]="/tmp/cfm-udp-session-XXXXXX";const auto* root=::mkdtemp(temp);assert(root);
    const auto directory=std::filesystem::path(root)/"1234";std::filesystem::create_directory(directory);
    std::string stat="1234 (fixture) S";for(int i=4;i<22;++i)stat+=" 0";stat+=" 123 0\n";
    {std::ofstream file(directory/"stat");file<<stat;}
    {std::ofstream file(directory/"cmdline",std::ios::binary);file<<"fixture.game";file.put('\0');}
    auto identity=ProcessIdentityGate::Capture(1234,"fixture.game",root);assert(identity);
    {
        LiveSource source(read,base,identity);
        m.put(client+0x24,std::uint8_t(0));
        assert(!source.Begin(0x200000,0x300000));
        auto stats=source.Stats();assert(stats.state==State::SessionUnavailable);
        assert(stats.session_stage==SessionStage::Disconnected&&stats.session_pass==1&&stats.session_failures==1);
        assert(!source.End());assert(source.Stats().session_stage==SessionStage::Disconnected);
        assert(!source.Begin(0x200000,0x300000));assert(source.Stats().session_failures==2);
        source.Reset();stats=source.Stats();
        assert(stats.state==State::Waiting&&stats.session_stage==SessionStage::NotChecked&&stats.session_pass==0);
        assert(stats.session_failures==2);
        assert(!source.Begin(0,0));assert(source.Stats().session_failures==2);
        std::filesystem::remove(directory/"stat");
        assert(!source.Begin(0x200000,0x300000));assert(source.Stats().state==State::ProcessLost);
        assert(!source.End());assert(source.Stats().state==State::ProcessLost);
    }
    identity.reset();std::filesystem::remove_all(root);
    std::cout<<"UDP session: diagnostic stages/passes, namespace, key race, reset and "<<total<<" read failures passed\n";
}
