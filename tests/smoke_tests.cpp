#include "cfm/smoke.hpp"
#include "cfm/collision.hpp"
#include "cfm/reader.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace cfm;
namespace {
Frame Scene(){
    auto f=DemoFrame(1000,600,100);f.actors.resize(1);
    f.world_id=10;f.game_id=20;f.physics_scene=30;
    f.view_projection={{1,0,0,0,0,1,0,0,0,0,0.5f,-0.1f,0,0,1,0}};
    for(auto& j:f.actors[0].joints)j.world={0,j.world.y*5,10};
    f.actors[0].drawing_root=Vec3{0,f.actors[0].drawing_root->y*5,10};
    f.smoke=SmokeSnapshot{10,20,100,{}};return f;
}
void Geometry(){
    SmokeSnapshot s;assert(!SmokeOccludes(s,{},{0,0,10}));
    s.volumes={{{0,0,5},1}};
    assert(SmokeOccludes(s,{},{0,0,10}));
    assert(SmokeOccludes(s,{0,0,5},{0,0,10})); // camera in smoke
    assert(SmokeOccludes(s,{},{0,0,5})); // target in smoke
    assert(SmokeOccludes(s,{1,0,0},{1,0,10})); // tangent
    assert(!SmokeOccludes(s,{1.01f,0,0},{1.01f,0,10}));
    assert(!SmokeOccludes(s,{},{0,0,3})); // behind target
    assert(!SmokeOccludes(s,{0,0,7},{0,0,10})); // behind camera
    assert(!SmokeOccludes(s,{},{0,0,0}));
    assert(SmokeOccludes(s,{0,0,5},{0,0,5}));
    assert(SmokeOccludes(s,{NAN,0,0},{0,0,10}));
    for(float bad:{0.f,-1.f,1001.f,float(NAN),float(INFINITY)}){
        s.volumes[0].radius=bad;assert(SmokeOccludes(s,{},{0,0,10}));
    }
    s.volumes={{{100,0,5},1},{{0,0,7},1}};assert(SmokeOccludes(s,{},{0,0,10}));
}
void Freshness(){
    auto f=Scene();assert(SmokeReady(f,100)&&SmokeReady(f,250));
    assert(!SmokeReady(f,99)&&!SmokeReady(f,251)&&!SmokeReady(f,151,50));
    assert(!SmokeReady(f,251,999));
    for(auto member:{&Frame::world_id,&Frame::game_id,&Frame::timestamp_ms}){
        auto bad=f;++(bad.*member);assert(!SmokeReady(bad,101));
    }
    auto bad=f;bad.valid=false;assert(!SmokeReady(bad,101));
    bad=f;bad.smoke.reset();assert(!SmokeReady(bad,101));
    bad=f;bad.smoke->volumes.resize(257,{{0,0,5},1});assert(!SmokeReady(bad,101));
    for(float radius:{0.f,-1.f,1001.f,float(NAN),float(INFINITY)}){
        bad=f;bad.smoke->volumes={{{0,0,5},radius}};assert(!SmokeReady(bad,101));
    }
    bad=f;bad.smoke->volumes={{{0,NAN,5},1}};assert(!SmokeReady(bad,101));
}
void Selection(){
    auto f=Scene();AimConfig aim;aim.enabled=true;aim.radius_pixels=1000;
    const auto original=SelectTarget(f,aim,101);assert(original);
    f.smoke.reset();assert(SelectTarget(f,aim,101));
    aim.smoke_check=true;assert(!SelectTarget(f,aim,101));
    f=Scene();assert(SelectTarget(f,aim,101)->id==original->id);
    f.smoke->volumes={{{0,0,5},3}};
    for(auto part:{AimPart::Head,AimPart::Chest,AimPart::Abdomen,AimPart::Nearest}){
        aim.part=part;assert(!SelectTarget(f,aim,101));
    }
    auto other=f.actors[0];other.id=2;
    for(auto& j:other.joints)j.world.x=8;
    other.drawing_root->x=8;
    f.actors.push_back(other);
    for(auto priority:{AimPriority::Crosshair,AimPriority::Distance}){
        aim.priority=priority;assert(SelectTarget(f,aim,101)->id==2);
    }
    // Both filters apply to every fallback candidate, not just the first part.
    auto cover=std::make_shared<CoverSnapshot>();cover->world_id=10;cover->game_id=20;
    cover->physics_scene=30;cover->timestamp_ms=100;
    Collider c;c.pose.position={4,0,5};c.half_extents={1,5,0.1f};
    cover->model=CollisionScene::Build({c});f.cover=cover;aim.cover_check=true;
    assert(!SelectTarget(f,aim,101));aim.smoke_check=false;
    assert(SelectTarget(f,aim,101)->id==1);
    // Smoke is irrelevant to drawing and the toggle does not change old filters.
    const auto drawn=BuildDrawing(f,{});assert(!drawn.boxes.empty());
    f.smoke.reset();assert(BuildDrawing(f,{}).boxes.size()==drawn.boxes.size());
    aim.cover_check=false;aim.smoke_check=true;
    assert(!SelectTarget(f,aim,101));
    f=Scene();f.view_projection={};assert(!SelectTarget(f,aim,101));
}
void Stops(){
    auto f=Scene();AimConfig a;a.enabled=true;a.smoke_check=true;a.radius_pixels=1000;
    int writes=0,stops=0;AimController control([&](float,float,bool on){on?++writes:++stops;return true;});
    assert(control.update(f,a,101)&&writes==1);
    f.smoke->volumes={{{0,0,5},3}};
    assert(control.update(f,a,102)&&stops==1&&!control.target());
    assert(control.update(f,a,103)&&stops==1&&writes==1);
    f.smoke->volumes.clear();assert(control.update(f,a,104)&&writes==2);
    f.smoke.reset();assert(control.update(f,a,105)&&stops==2);
    f=Scene();assert(control.update(f,a,106)&&writes==3);
    assert(control.update(f,a,251)&&stops==3);
    a.smoke_check=false;f.timestamp_ms=251;assert(control.update(f,a,251)&&writes==4);
}
void ReaderIsolation(){
    SceneProvider p;int smoke_calls=0;bool success=true,mismatch=false;
    p.scene=[](Frame& f){f=Scene();f.actors.clear();return true;};
    p.position=[](std::uint64_t,Vec3&){return false;};
    p.camera=[](Matrix4& m,float& fov){m=Scene().view_projection;fov=90;return true;};
    p.smoke=[&](const Frame& f,SmokeSnapshot& s){
        ++smoke_calls;s={f.world_id,f.game_id+(mismatch?1:0),f.timestamp_ms,{}};return success;
    };
    GameReader reader({},p);Frame f;
    assert(reader.read(f,1000,600,100)&&!f.smoke&&smoke_calls==0);
    assert(reader.read(f,1000,600,100,false,true)&&f.smoke&&smoke_calls==1);
    assert(reader.refresh_camera(f,1000,600,1000));
    assert(f.timestamp_ms==100&&f.smoke->timestamp_ms==100&&!SmokeReady(f,1000));
    success=false;
    assert(reader.read(f,1000,600,110,false,true)&&f.valid&&!f.smoke);
    success=true;mismatch=true;
    assert(reader.read(f,1000,600,120,false,true)&&f.valid&&!f.smoke);
    assert(reader.read(f,1000,600,130)&&!f.smoke&&smoke_calls==3);
}
}
int main(){Geometry();Freshness();Selection();Stops();ReaderIsolation();std::puts("smoke_tests: all checks passed");}
