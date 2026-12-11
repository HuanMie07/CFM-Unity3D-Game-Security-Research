#include "cfm/udp_coordinates.hpp"
#include "json.hpp"
#include <cassert>
#include <cmath>
#include <fstream>
#include <iostream>
using namespace cfm;
using namespace cfm::udp;
int main(){
    std::ifstream input(CFM_UDP_FIXTURE);assert(input);nlohmann::json cases;input>>cases;
    Key key{};for(unsigned i=0;i<key.size();++i)key[i]=i;
    for(const auto& item:cases){
        const auto bytes=item.at("payload").get<std::vector<std::uint8_t>>();Decoded out;DecodeError error;
        const bool ok=DecodeD(bytes.data(),bytes.size(),key,out,error);
        if(ok!=item.at("valid").get<bool>()){std::cerr<<"fixture: "<<item.at("name")<<" error="<<ErrorName(error)<<'\n';assert(false);}
        if(!ok){assert(out.positions.empty()&&out.events.empty()&&out.envelopes==0);continue;}
        assert(error==DecodeError::None);
        assert(out.positions.size()==item.at("positions").size());
        for(std::size_t i=0;i<out.positions.size();++i){
            const auto& actual=out.positions[i];const auto& expected=item.at("positions")[i];
            assert(actual.id==expected.at("id").get<std::uint32_t>());
            assert(actual.sequence==expected.at("sequence").get<std::uint32_t>());
            assert(actual.tick==expected.at("tick").get<std::uint32_t>());
            const std::array<float,6> values{actual.xyz.x,actual.xyz.y,actual.xyz.z,actual.velocity.x,actual.velocity.y,actual.velocity.z};
            for(std::size_t j=0;j<values.size();++j)assert(values[j]==expected.at("values")[j].get<float>());
        }
        assert(out.events.size()==item.at("events").size());
        for(std::size_t i=0;i<out.events.size();++i){assert(out.events[i].id==item.at("events")[i][0].get<unsigned>());assert(out.events[i].removed==item.at("events")[i][1].get<bool>());}
    }
    Decoded output;DecodeError error;assert(!DecodeD(nullptr,1,key,output,error));
    PositionStore store;Position p;p.id=1;p.sequence=0xfffffffe;p.tick=0xfffffffe;p.xyz={1,2,3};
    assert(store.Ingest(p,1000));assert(!store.Ingest(p,1001));
    assert(store.Get(1,1150));assert(!store.Get(1,1151));assert(!store.Get(1,999));
    p.sequence=0xffffffff;p.tick=0xffffffff;assert(store.Ingest(p,1010));
    p.sequence=0;p.tick=0;assert(store.Ingest(p,1020));
    p.sequence=1;p.tick=1;assert(store.Ingest(p,1030));
    p.xyz={2,2,2};p.sequence=2;p.tick=2;assert(store.Ingest(p,1100));
    p.xyz={3,3,3};p.sequence=3;p.tick=3;assert(store.Ingest(p,1200));
    const auto delayed=store.Get(1,1250,350,100);assert(delayed&&delayed->received_ms==1100&&delayed->position.xyz.x==2);
    // A delay larger than the retained history falls back to a fresh sample;
    // it must never return a coordinate older than the normal age bound.
    const auto warmup=store.Get(1,1250,350,300);assert(warmup&&warmup->received_ms==1200);
    // The live source uses a bounded 350 ms transport grace while the
    // standalone store keeps its strict 150 ms default.  Verify the caller
    // can opt into that grace without changing serial ordering semantics.
    assert(store.Get(1,1350,350));assert(!store.Get(1,1551,350));
    p.sequence=0xfffffffe;p.tick=0xfffffffe;assert(!store.Ingest(p,2000)); // old even after TTL
    p.sequence=2;p.tick=2;assert(!store.Ingest(p,1029));
    p.sequence=2;p.tick=0;assert(!store.Ingest(p,1031));
    store.Erase(1);assert(!store.Get(1,1031));assert(store.Ingest(p,1031));store.Clear();assert(!store.Get(1,1032));
    Sample stationary{p,1031};
    assert(Stationary(stationary)&&VisualGraceMs(stationary)==kStationaryVisualGraceMs);
    stationary.position.velocity={0.01f,-0.02f,327.67f};
    assert(Stationary(stationary)&&VisualGraceMs(stationary)==kStationaryVisualGraceMs);
    stationary.position.velocity={-327.68f,0,327.67f};
    assert(Stationary(stationary)&&VisualGraceMs(stationary)==kStationaryVisualGraceMs);
    stationary.position.velocity={1,0,0};
    assert(!Stationary(stationary)&&VisualGraceMs(stationary)==350);
    p.id=0;assert(!store.Ingest(p,1032));
    std::array<Joint,kBoneCount> pose{},result{};pose[0]={{100,101,99},true};
    assert(AtNetworkRoot({1,2,3},{100,100,100},pose,result));
    assert(result[0].world.x==1&&result[0].world.y==3&&result[0].world.z==2);
    pose[1]={{100,120,100},true};assert(!AtNetworkRoot({1,2,3},{100,100,100},pose,result));
    for(const auto& j:result)assert(!j.valid);
    std::cout<<"UDP fixtures="<<cases.size()<<"; ordering, TTL, session reset, translation: passed\n";
}
