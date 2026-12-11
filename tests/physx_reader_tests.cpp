#include "cfm/physx_reader.hpp"
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

namespace {
using namespace cfm;
constexpr std::uint64_t unity=0x10000000,il2cpp=0x20000000,scene=0x30000000,
    roster=0x30100000,actor=0x30200000,shape=0x30300000,slot=0x30400000,
    klass=0x30500000,fields=0x30600000,name=0x30700000,mesh=0x30800000,
    vertices=0x30900000,indices=0x30a00000,stream=0x30b00000,polygons=0x30c00000;
struct Memory {
    std::map<std::uint64_t,std::vector<unsigned char>> blocks;
    std::uint64_t fail_address=0;
    std::function<void(std::uint64_t,std::size_t)> after_read;
    void block(std::uint64_t p,std::size_t n){blocks[p].resize(n);}
    template<class T>void put(std::uint64_t p,T value){
        auto it=blocks.upper_bound(p);assert(it!=blocks.begin());--it;
        const auto offset=p-it->first;assert(offset+sizeof(T)<=it->second.size());
        std::memcpy(it->second.data()+offset,&value,sizeof(value));
    }
    bool read(std::uint64_t p,void* out,std::size_t n){
        if(p==fail_address)return false;
        auto it=blocks.upper_bound(p);if(it==blocks.begin())return false;--it;
        const auto offset=p-it->first;if(offset+n>it->second.size())return false;
        std::memcpy(out,it->second.data()+offset,n);if(after_read)after_read(p,n);return true;
    }
    MemoryRead reader(){return [this](auto p,void* out,auto n){return read(p,out,n);};}
    Memory(){
        block(unity+0x143a8b8,8);put(unity+0x143a8b8,scene);
        block(il2cpp+0xc8acdf0,8);put(il2cpp+0xc8acdf0,slot);
        block(slot,8);put(slot,klass);block(klass,0xa8);put(klass+0x10,name);put(klass+0xa0,fields);
        block(name,8);std::memcpy(blocks[name].data(),"Layers",7);
        block(fields,26*4);put<std::int32_t>(fields+2*4,12);put<std::int32_t>(fields+5*4,14);
        put<std::int32_t>(fields+6*4,17);put<std::int32_t>(fields+7*4,18);put<std::int32_t>(fields+25*4,28);
        block(scene,0x1608);put(scene,unity+0x129d600);put(scene+0x15f8,roster);
        put<std::uint32_t>(scene+0x1600,1);put<std::uint32_t>(scene+0x1604,1);
        block(roster,16);put(roster,actor);block(actor,0x170);
        put(actor,unity+0x129f0e0);put<std::uint16_t>(actor+8,6);
        put(actor+0x28,shape);put<std::uint16_t>(actor+0x30,1);put(actor+0x90,Pose{{},{0,0,5}});
        block(shape,0xc8);put(shape,unity+0x129da20);put<std::uint16_t>(shape+8,7);
        put<std::uint32_t>(shape+0x50,12);put(shape+0x70,Pose{});put<std::uint8_t>(shape+0x90,2);
        box(shape+0x98);block(stream,0x200);
    }
    void box(std::uint64_t p){put<std::uint32_t>(p,3);put(p+4,Vec3{1,1,0.5f});}
    void triangle(bool small){
        put<std::uint32_t>(shape+0x98,5);put(shape+0x9c,Vec3{1,1,1});put(shape+0xa8,Quaternion{});
        put(shape+0xc0,mesh);block(mesh,0xf0);put(mesh,unity+0x12a3a30);put<std::uint16_t>(mesh+8,3);
        put<std::uint32_t>(mesh+0x20,3);put<std::uint32_t>(mesh+0x24,1);
        put(mesh+0x28,vertices);put(mesh+0x30,indices);put<std::uint8_t>(mesh+0xe0,small?2:0);
        block(vertices,36);put(vertices,Vec3{-1,-1,0});put(vertices+12,Vec3{1,-1,0});put(vertices+24,Vec3{0,1,0});
        block(indices,small?6:12);
        for(int i=0;i<3;++i)if(small)put<std::uint16_t>(indices+i*2,i);else put<std::uint32_t>(indices+i*4,i);
    }
    void convex(){
        put<std::uint32_t>(shape+0x98,4);put(shape+0x9c,Vec3{1,1,1});put(shape+0xa8,Quaternion{});
        put(shape+0xb8,mesh);block(mesh,0xf0);put(mesh,unity+0x12a3210);put<std::uint16_t>(mesh+8,2);
        put<std::uint16_t>(mesh+0x44,6);put<std::uint8_t>(mesh+0x46,4);put<std::uint8_t>(mesh+0x47,4);
        put(mesh+0x48,polygons);block(polygons,164);
        for(int face=0;face<4;++face){put<std::uint16_t>(polygons+face*20+0x10,face*3);
            put<std::uint8_t>(polygons+face*20+0x12,3);}
        const Vec3 v[]={{-1,-1,0},{1,-1,0},{0,1,0},{0,0,2}};
        for(int i=0;i<4;++i)put(polygons+80+i*12,v[i]);
        const std::uint8_t ix[]={0,2,1,0,1,3,1,2,3,2,0,3};
        for(int i=0;i<12;++i)put<std::uint8_t>(polygons+152+i,ix[i]);
    }
};
void ValidModels(){
    Memory mem;PhysxReader reader(mem.reader(),unity,il2cpp);
    auto snap=reader.read(1,2,100);assert(snap->error.empty()&&snap->model&&snap->physics_scene==scene);
    assert(snap->fresh(1,2,scene,101)&&snap->model->collider_count()==1);
    assert(snap->model->raycast({},{0,0,10}).state==Occlusion::Blocked);
    const auto repeated=reader.read(1,2,110);assert(repeated->model==snap->model);
    mem.put(actor+0x90,Pose{{},{2,0,5}});
    auto moved=reader.read(1,2,120);assert(moved->model&&moved->model!=snap->model);
    assert(moved->model->raycast({},{0,0,10}).state==Occlusion::Clear);
    assert(snap->model->raycast({},{0,0,10}).state==Occlusion::Blocked); // immutable published snapshot
    mem.put(actor+0x90,Pose{{},{0,0,5}});
    for(bool small:{false,true}){
        mem.triangle(small);auto tri=reader.read(1,2,130);assert(tri->model&&tri->model->triangle_count()==1);
        assert(tri->model->raycast({},{0,0,10}).state==Occlusion::Blocked);
        mem.put(vertices,Vec3{4,-1,0});mem.put(vertices+12,Vec3{6,-1,0});mem.put(vertices+24,Vec3{5,1,0});
        auto refit=reader.read(1,2,140);assert(refit->model&&refit->model!=tri->model);
        assert(refit->model->raycast({},{0,0,10}).state==Occlusion::Clear);
    }
    mem.convex();auto convex=reader.read(1,2,150);assert(convex->model&&convex->model->triangle_count()==4);
    assert(convex->model->raycast({},{0,0,10}).state==Occlusion::Blocked);
}
void BufferedAndDynamic(){
    Memory mem;mem.put<std::uint32_t>(actor+0x58,0x40);mem.put(actor+0x60,stream);
    mem.put(stream+0xb0,Pose{{},{0,0,5}});mem.put(actor+0x90,Pose{{},{0,0,100}});
    PhysxReader reader(mem.reader(),unity,il2cpp);auto snap=reader.read(1,2,100);assert(snap->model);
    assert(snap->model->raycast({},{0,0,10}).state==Occlusion::Blocked);
    // Buffered shape geometry, local pose and flags override inline values.
    mem.put<std::uint32_t>(shape+0x38,0x45);mem.put(shape+0x40,stream);
    mem.put(stream,Pose{{},{0,0,2}});mem.put<std::uint8_t>(stream+0x34,2);mem.box(stream+0x38);
    mem.put<std::uint8_t>(shape+0x90,4);snap=reader.read(1,2,110);assert(snap->model);
    assert(std::abs(snap->model->raycast({},{0,0,10}).fraction-0.65f)<0.001f);
    mem.put(actor,unity+0x129eb00);mem.put<std::uint16_t>(actor+8,5);
    mem.put<std::uint32_t>(actor+0x16c,0);mem.put(actor+0xb0,Pose{{},{0,0,1}});
    mem.put(actor+0x130,Pose{{},{0,0,6}});snap=reader.read(1,2,120);assert(snap->model);
    assert(std::abs(snap->model->raycast({},{0,0,10}).fraction-0.65f)<0.001f);
    mem.put<std::uint32_t>(actor+0x16c,0x200);mem.put(stream+0xd0,Pose{{},{0,0,2}});
    snap=reader.read(1,2,130);assert(snap->model);
    assert(std::abs(snap->model->raycast({},{0,0,10}).fraction-0.55f)<0.001f);
}
void Failures(){
    Memory mem;PhysxReader reader(mem.reader(),unity,il2cpp);assert(reader.read(1,2,100)->model);
    const auto failed=[&](){const auto s=reader.read(1,2,110);assert(!s->model&&!s->error.empty());};
    mem.fail_address=shape;failed();mem.fail_address=0;
    mem.put<std::uint32_t>(shape+0x98,6);failed(); // unsupported heightfield must never be clear
    mem.box(shape+0x98);mem.put<std::uint8_t>(shape+0x90,6);failed(); // all trigger/loading geometry
    mem.put<std::uint8_t>(shape+0x90,2);mem.put<std::uint32_t>(shape+0x50,1);failed();
    mem.put<std::uint32_t>(shape+0x50,12);mem.put<std::uint32_t>(scene+0x1600,20001);failed();
    mem.put<std::uint32_t>(scene+0x1600,1);mem.triangle(true);mem.put<std::uint16_t>(indices,3);failed();
    mem.put<std::uint16_t>(indices,0);mem.put(vertices,Vec3{NAN,0,0});failed();
    mem.put(vertices,Vec3{-1,-1,0});
    mem.after_read=[&](std::uint64_t p,std::size_t){if(p==shape)mem.put<std::uint32_t>(shape+0x38,1);};
    failed();mem.after_read={};mem.put<std::uint32_t>(shape+0x38,0);
    mem.after_read=[&](std::uint64_t p,std::size_t){if(p==roster)mem.put(roster,actor+0x10000);};
    failed();mem.after_read={};mem.put(roster,actor);
    assert(reader.read(3,4,120)->model);assert(!reader.read(0,4,130)->model);
}
void MultipleShapes(){
    Memory mem;constexpr auto second=shape+0x1000,shape_list=shape+0x2000;
    mem.block(second,0xc8);mem.blocks[second]=mem.blocks[shape];
    mem.put<std::uint32_t>(second+0x50,1);mem.put(second+0x70,Pose{{0,0,0,0},{}}); // irrelevant invalid pose
    mem.block(shape_list,16);mem.put(shape_list,shape);mem.put(shape_list+8,second);
    mem.put(actor+0x28,shape_list);mem.put<std::uint16_t>(actor+0x30,2);
    PhysxReader reader(mem.reader(),unity,il2cpp);auto snapshot=reader.read(1,2,100);
    assert(snapshot->model&&snapshot->model->collider_count()==1);
}
template<class Predicate>void WaitFor(Predicate ready){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(!ready()){
        assert(std::chrono::steady_clock::now()<deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
Frame SamplerFrame(){Frame frame;frame.valid=true;frame.world_id=1;frame.game_id=2;return frame;}
void SamplerWithoutGate(){
    Memory memory;CoverSampler sampler(memory.reader(),unity,il2cpp);
    const auto frame=SamplerFrame();sampler.request(frame,true);
    CoverSampler::Stats stats;
    WaitFor([&]{const auto snapshot=sampler.snapshot(stats);return snapshot&&snapshot->model;});
    assert(stats.attempts&&stats.successes);
    sampler.request(frame,false);assert(!sampler.snapshot(stats));sampler.stop();
}
void SamplerRejectsBeforeRead(){
    Memory memory;std::atomic<unsigned> reads{0},checks{0};std::atomic<bool> allowed{false};
    CoverSampler sampler([&](auto p,void* out,auto n){++reads;return memory.read(p,out,n);},
        unity,il2cpp,[&]{const bool result=allowed.load();++checks;return result;});
    const auto frame=SamplerFrame();sampler.request(frame,true);
    WaitFor([&]{return checks.load()!=0;});
    allowed.store(true);
    for(int index=0;index<4;++index){sampler.request(frame,false);sampler.request(frame,true);}
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CoverSampler::Stats stats;assert(!sampler.snapshot(stats));
    assert(!reads.load()&&checks.load()==1&&!stats.attempts&&!stats.successes);sampler.stop();
}
void SamplerRejectsBeforePublish(){
    Memory memory;std::atomic<unsigned> reads{0},checks{0};
    std::mutex mutex;std::condition_variable wake;bool at_postcheck=false,release=false;
    CoverSampler sampler([&](auto p,void* out,auto n){++reads;return memory.read(p,out,n);},
        unity,il2cpp,[&]{
            const auto count=++checks;
            if(count!=4)return true;
            std::unique_lock<std::mutex> lock(mutex);at_postcheck=true;wake.notify_all();
            wake.wait(lock,[&]{return release;});return false;
        });
    const auto frame=SamplerFrame();sampler.request(frame,true);
    CoverSampler::Stats stats;
    WaitFor([&]{const auto snapshot=sampler.snapshot(stats);return snapshot&&snapshot->model;});
    {
        std::unique_lock<std::mutex> lock(mutex);
        assert(wake.wait_for(lock,std::chrono::seconds(2),[&]{return at_postcheck;}));
        assert(sampler.snapshot(stats)&&stats.attempts==1&&stats.successes==1);
        release=true;wake.notify_all();
    }
    WaitFor([&]{return !sampler.snapshot(stats);});
    assert(stats.attempts==2&&stats.successes==1);
    const auto stopped_reads=reads.load();
    for(int index=0;index<4;++index){sampler.request(frame,false);sampler.request(frame,true);}
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    assert(!sampler.snapshot(stats)&&stats.attempts==2&&stats.successes==1);
    assert(reads.load()==stopped_reads&&checks.load()==4);sampler.stop();
}
}
int main(){
    ValidModels();BufferedAndDynamic();Failures();MultipleShapes();SamplerWithoutGate();
    SamplerRejectsBeforeRead();SamplerRejectsBeforePublish();
    std::puts("physx_reader_tests: all checks passed");
}
