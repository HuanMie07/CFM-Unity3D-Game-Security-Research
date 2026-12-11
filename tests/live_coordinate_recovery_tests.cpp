#include "../src/live_coordinate_recovery.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>

namespace {
constexpr std::uint64_t base=0x10000000,pawn=0x20000,root=0x30000,mesh=0x40000,
    module=0x50000,metadata=0x60000,klass=0x70000,statics=0x80000,
    world=0x90000,game=0xa0000;
std::map<std::uint64_t,std::uint8_t> memory;
template<class T> void Put(std::uint64_t address,const T& value) {
    const auto* bytes=reinterpret_cast<const std::uint8_t*>(&value);
    for(std::size_t i=0;i<sizeof(T);++i)memory[address+i]=bytes[i];
}
bool Read(std::uint64_t address,void* output,std::size_t size) {
    auto* bytes=static_cast<std::uint8_t*>(output);
    for(std::size_t i=0;i<size;++i) {
        const auto it=memory.find(address+i);
        if(it==memory.end())return false;
        bytes[i]=it->second;
    }
    return true;
}
void Baseline() {
    memory.clear();
    Put(pawn+0x3f8,std::uint8_t{1});Put(pawn+0x18,root);Put(pawn+0x468,mesh);
    Put(pawn+0xe48,module);Put(module+0x38,pawn);
    Put(module+0xa8,std::array<std::uint8_t,0x30>{});
    Put(module+0xac,std::uint32_t{91});Put(module+0xc0,std::uint8_t{1});
    Put(module+0xc4,cfm::Vec3{5,6,7});Put(module+0xd0,12.5f);Put(module+0xd4,std::uint32_t{89});
    Put(base+0xc649310,metadata);Put(metadata,klass);Put(klass+0xa0,statics);
    Put(statics+0xa,std::uint8_t{1});
}
cfm::MovementAnchor Anchor() {
    Baseline();cfm::MovementAnchor anchor;
    assert(cfm::ReadMovementAnchor(Read,base,pawn,anchor));return anchor;
}
void Failure(const cfm::MemoryRead& read=Read,std::uint64_t actual_base=base,std::uint64_t actual_pawn=pawn) {
    cfm::MovementAnchor out;out.pawn=pawn;out.waypoint={1,2,3};out.feature=1;
    assert(!cfm::ReadMovementAnchor(read,actual_base,actual_pawn,out));
    assert(out==cfm::MovementAnchor{});
}
void Advance(cfm::MovementAnchor& anchor) {
    anchor.rec_time+=0.05f;anchor.waypoint_server_time+=2;anchor.server_time+=3;
}
void ReaderChecks() {
    const auto expected=Anchor();
    assert(expected.pawn==pawn&&expected.root==root&&expected.mesh==mesh&&
           expected.module==module&&expected.owner==pawn&&expected.alive==1&&
           expected.feature==1&&expected.has_waypoint==1&&expected.rec_time==12.5f&&
           expected.server_time==91&&expected.waypoint_server_time==89&&
           expected.waypoint.x==5&&expected.waypoint.y==6&&expected.waypoint.z==7);
    assert((expected.feature_route==std::array<std::uint64_t,3>{metadata,klass,statics}));
    cfm::MovementAnchor same;
    assert(cfm::ReadMovementAnchor(Read,base,pawn,same)&&same==expected);
    auto changed=expected;changed.raw_state[8]=1;assert(!(changed==expected));
    changed=expected;changed.root+=8;assert(!(changed==expected));
    changed=expected;changed.feature_route[0]+=8;assert(!(changed==expected));
    changed=expected;changed.waypoint.x+=1;assert(!(changed==expected));
    Baseline();Put(module+0x38,pawn+8);Failure();
    for(std::uint8_t flag:{0,2,255}) {
        Baseline();Put(statics+0xa,flag);Failure();
        Baseline();Put(module+0xc0,flag);Failure();
        Baseline();Put(pawn+0x3f8,flag);Failure();
    }
    for(const auto invalid:{std::uint64_t{0},std::uint64_t{0xfff8},std::uint64_t{0x10001},std::uint64_t{1}<<48}) {
        Baseline();Failure(Read,invalid,pawn);Failure(Read,base,invalid);
        for(const auto address:{pawn+0x18,pawn+0x468,pawn+0xe48,base+0xc649310,metadata,klass+0xa0}) {
            Baseline();Put(address,invalid);Failure();
        }
    }
    for(const float invalid:{-1.0f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
        Baseline();Put(module+0xd0,invalid);Failure();
    }
    for(std::size_t i=0;i<3;++i) {
        Baseline();Put(module+0xc4+i*4,std::numeric_limits<float>::quiet_NaN());Failure();
    }
    Baseline();Failure({});
    std::size_t total_reads=0;
    assert(cfm::ReadMovementAnchor([&](auto address,void* output,auto size) {
        ++total_reads;return Read(address,output,size);
    },base,pawn,same));
    for(std::size_t fail_at=1;fail_at<=total_reads;++fail_at) {
        std::size_t calls=0;
        Failure([&](auto address,void* output,auto size) {
            if(++calls==fail_at) {std::memset(output,0xff,size);return false;}
            return Read(address,output,size);
        });
    }
}
void ForwardTransitionChecks() {
    const auto before=Anchor();auto after=before;
    const auto distance=[](auto& a,float value){std::memcpy(a.raw_state.data()+8,&value,4);};
    assert(!cfm::IsForwardMovementAnchor(before,after));
    Advance(after);distance(after,0.1425f);
    assert(cfm::IsForwardMovementAnchor(before,after));
    after=before;distance(after,0.125f);
    assert(cfm::IsForwardMovementAnchor(before,after)); // Auxiliary write precedes clocks.
    after.waypoint.x+=1;
    assert(!cfm::IsForwardMovementAnchor(before,after)); // No new coordinate token.
    for(float bad:{-0.1f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){
        after=before;Advance(after);distance(after,bad);
        assert(!cfm::IsForwardMovementAnchor(before,after));
        auto invalid_before=before;distance(invalid_before,bad);distance(after,0.1f);
        assert(!cfm::IsForwardMovementAnchor(invalid_before,after));
    }
    // Every still-unclassified state byte remains a hard boundary.
    for(std::size_t i=0;i<before.raw_state.size();++i){
        if((i>=4&&i<12)||i==0x18||i>=0x1c)continue;
        after=before;Advance(after);after.raw_state[i]^=1;
        assert(!cfm::IsForwardMovementAnchor(before,after));
    }
    for(unsigned field=0;field<10;++field){
        after=before;Advance(after);distance(after,0.1f);
        switch(field){
        case 0:after.root+=8;break;case 1:after.mesh+=8;break;
        case 2:after.module+=8;break;case 3:after.owner+=8;break;
        case 4:after.feature_route[0]+=8;break;case 5:after.feature=0;break;
        case 6:after.alive=0;break;case 7:after.has_waypoint=0;break;
        case 8:after.rec_time=before.rec_time-1;break;
        case 9:after.waypoint_server_time=before.waypoint_server_time-1;break;
        }
        assert(!cfm::IsForwardMovementAnchor(before,after));
    }
    // Accepting auxiliary transitions does not manufacture two-clock progress.
    cfm::MovementAnchorTracker tracker;
    assert(!tracker.Accept(world,game,before));
    after=before;distance(after,0.25f);
    assert(cfm::IsForwardMovementAnchor(before,after)&&!tracker.Accept(world,game,after));
    Advance(after);assert(tracker.Accept(world,game,after));
    distance(after,0.1f);assert(tracker.Accept(world,game,after));
    // Captured live queue-tail regressions: the independently accepted
    // waypoint token and XYZ are unchanged. This is not a new lifetime.
    for(const auto clocks:{std::array<std::uint32_t,2>{171580,171573},
                           std::array<std::uint32_t,2>{172025,172014}}){
        auto queue_before=Anchor();queue_before.server_time=clocks[0];
        queue_before.waypoint_server_time=clocks[0];
        std::memcpy(queue_before.raw_state.data()+4,&queue_before.server_time,4);
        std::memcpy(queue_before.raw_state.data()+0x2c,&queue_before.waypoint_server_time,4);
        auto queue_after=queue_before;queue_after.server_time=clocks[1];
        std::memcpy(queue_after.raw_state.data()+4,&queue_after.server_time,4);
        assert(!(queue_before==queue_after)); // Cannot publish a mixed collection.
        assert(cfm::IsForwardMovementAnchor(queue_before,queue_after));
        cfm::MovementAnchorTracker fresh;
        assert(!fresh.Accept(world,game,queue_before));
        assert(!fresh.Accept(world,game,queue_after)); // No invented two-clock progress.
        Advance(queue_after);assert(fresh.Accept(world,game,queue_after));
        queue_after.server_time-=20;
        assert(fresh.Accept(world,game,queue_after)); // Accepted waypoint remains accepted.
        queue_after.rec_time-=1;
        assert(!fresh.Accept(world,game,queue_after)); // Real waypoint rollback still resets.
    }
}
void TrackerChecks() {
    auto anchor=Anchor();cfm::MovementAnchorTracker tracker;
    assert(!tracker.Accept(world,game,anchor));
    assert(!tracker.Accept(world,game,anchor));
    // A receive-time-only update cannot inherit any earlier accepted token.
    anchor.rec_time+=0.05f;
    assert(!tracker.Accept(world,game,anchor));assert(!tracker.Accept(world,game,anchor));
    anchor.waypoint_server_time+=1;
    assert(tracker.Accept(world,game,anchor));
    for(int i=0;i<100;++i)assert(tracker.Accept(world,game,anchor));
    Advance(anchor);assert(tracker.Accept(world,game,anchor)); // A stationary actor still advances time.
    anchor.waypoint_server_time+=1;
    assert(!tracker.Accept(world,game,anchor));assert(!tracker.Accept(world,game,anchor));
    anchor.rec_time+=0.05f;assert(tracker.Accept(world,game,anchor));

    // Each generation/lifecycle change needs a fresh pair of observations.
    anchor.module+=8;assert(!tracker.Accept(world,game,anchor));
    Advance(anchor);assert(tracker.Accept(world,game,anchor));
    anchor.root+=8;assert(!tracker.Accept(world,game,anchor));
    Advance(anchor);assert(tracker.Accept(world,game,anchor));
    anchor.mesh+=8;assert(!tracker.Accept(world,game,anchor));
    Advance(anchor);assert(tracker.Accept(world,game,anchor));
    anchor.feature_route[0]+=8;assert(!tracker.Accept(world,game,anchor));
    Advance(anchor);assert(tracker.Accept(world,game,anchor));
    assert(!tracker.Accept(world+8,game,anchor));
    Advance(anchor);assert(tracker.Accept(world+8,game,anchor));
    assert(!tracker.Accept(world+8,game+8,anchor));
    Advance(anchor);assert(tracker.Accept(world+8,game+8,anchor));
    anchor.alive=0;assert(!tracker.Accept(world+8,game+8,anchor));
    anchor.alive=1;assert(!tracker.Accept(world+8,game+8,anchor));
    Advance(anchor);assert(tracker.Accept(world+8,game+8,anchor));
    for(int invalid=0;invalid<3;++invalid) {
        auto bad=anchor;
        if(invalid==0)bad.feature=0;
        if(invalid==1)bad.has_waypoint=0;
        if(invalid==2)bad.owner+=8;
        assert(!tracker.Accept(world+8,game+8,bad));
        assert(!tracker.Accept(world+8,game+8,anchor));
        Advance(anchor);assert(tracker.Accept(world+8,game+8,anchor));
    }
    tracker.Invalidate(anchor.pawn);assert(!tracker.Accept(world+8,game+8,anchor));
    Advance(anchor);assert(tracker.Accept(world+8,game+8,anchor));

    for(int field=0;field<2;++field) {
        if(field==0)anchor.rec_time-=1;
        if(field==1)anchor.waypoint_server_time-=5;
        assert(!tracker.Accept(world+8,game+8,anchor));
        assert(!tracker.Accept(world+8,game+8,anchor));
        Advance(anchor);assert(tracker.Accept(world+8,game+8,anchor));
    }
    anchor.server_time-=5;assert(tracker.Accept(world+8,game+8,anchor));
    anchor.waypoint.x+=10;
    assert(!tracker.Accept(world+8,game+8,anchor));assert(!tracker.Accept(world+8,game+8,anchor));
    Advance(anchor);assert(tracker.Accept(world+8,game+8,anchor));
    assert(!tracker.Accept(0,game,anchor));assert(!tracker.Accept(world+8,game+8,anchor));
    Advance(anchor);assert(tracker.Accept(world+8,game+8,anchor));
    tracker.Clear();assert(!tracker.Accept(world+8,game+8,anchor));
    // Another pawn never receives a token proved for the first pawn.
    auto other=anchor;other.pawn+=8;other.owner=other.pawn;
    assert(!tracker.Accept(world+8,game+8,other));
    Advance(other);assert(tracker.Accept(world+8,game+8,other));
    assert(!tracker.Accept(world+8,game+8,anchor));
}
bool Near(float a,float b) { return std::abs(a-b)<0.0001f; }
void ReanchorChecks() {
    const auto anchor=Anchor();const cfm::Vec3 raw_root{200,300,400};
    const auto head=static_cast<std::size_t>(cfm::Bone::Head);
    const auto pelvis=static_cast<std::size_t>(cfm::Bone::Pelvis);
    std::array<cfm::Joint,cfm::kBoneCount> raw{},out{},shifted{};
    raw[head]={{200,301.8f,400},true};raw[pelvis]={{200.2f,300.9f,400.1f},true};
    raw[2]={{std::numeric_limits<float>::quiet_NaN(),0,0},false};
    assert(cfm::ReanchorPose(anchor,raw_root,raw,out));
    assert(out[head].valid&&Near(out[head].world.x,5)&&Near(out[head].world.y,7.8f)&&Near(out[head].world.z,7));
    assert(out[pelvis].valid&&Near(out[pelvis].world.x,5.2f)&&Near(out[pelvis].world.y,6.9f));
    for(std::size_t i=0;i<out.size();++i)if(i!=head&&i!=pelvis)assert(!out[i].valid);
    // Arbitrary shared translation of raw root and joints cancels completely.
    shifted=raw;
    for(auto& joint:shifted)if(joint.valid) {
        joint.world.x+=11;joint.world.y-=8;joint.world.z+=4;
    }
    std::array<cfm::Joint,cfm::kBoneCount> moved;
    assert(cfm::ReanchorPose(anchor,{211,292,404},shifted,moved));
    for(std::size_t i=0;i<out.size();++i) {
        assert(out[i].valid==moved[i].valid);
        if(out[i].valid)assert(Near(out[i].world.x,moved[i].world.x)&&
                              Near(out[i].world.y,moved[i].world.y)&&Near(out[i].world.z,moved[i].world.z));
    }
    assert(cfm::ReanchorPose(anchor,raw_root,raw,raw)); // In-place use still commits atomically.
    assert(Near(raw[head].world.y,7.8f));
    shifted.back()={{std::numeric_limits<float>::quiet_NaN(),0,0},true};
    assert(!cfm::ReanchorPose(anchor,raw_root,shifted,out));
    for(const auto& joint:out)assert(!joint.valid);
    shifted={};shifted[0]={{std::numeric_limits<float>::max(),0,0},true};
    assert(!cfm::ReanchorPose(anchor,{-std::numeric_limits<float>::max(),0,0},shifted,out));
    for(const auto& joint:out)assert(!joint.valid);
    auto bad=anchor;bad.owner+=8;assert(!cfm::ReanchorPose(bad,raw_root,shifted,out));
}
} // namespace
int main() {
    ReaderChecks();ForwardTransitionChecks();TrackerChecks();ReanchorChecks();
    std::cout<<"live_coordinate_recovery_tests: all checks passed\n";
}
