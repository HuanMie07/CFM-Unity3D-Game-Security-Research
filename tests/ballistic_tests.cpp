#include "cfm/ballistic.hpp"
#include "cfm/reader.hpp"
#include "cfm/collision.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace cfm;
namespace {
constexpr double rad=0.017453292519943295;
bool Near(float a,float b){return std::abs(a-b)<0.001f;}
std::array<float,4> Q(double pitch,double yaw){
    double x=pitch*rad/2,y=yaw*rad/2;
    return {float(std::sin(x)*std::cos(y)),float(std::cos(x)*std::sin(y)),
            float(-std::sin(x)*std::sin(y)),float(std::cos(x)*std::cos(y))};
}
Matrix4 Camera(double pitch=0,double yaw=0){
    const double x=pitch*rad,y=yaw*rad;
    const Vec3 right{float(std::cos(y)),0,float(-std::sin(y))},
        up{float(std::sin(y)*std::sin(x)),float(std::cos(x)),float(std::cos(y)*std::sin(x))},
        forward{float(std::sin(y)*std::cos(x)),float(-std::sin(x)),float(std::cos(y)*std::cos(x))};
    return {{right.x,right.y,right.z,0,up.x*5/3,up.y*5/3,up.z*5/3,0,
             forward.x*0.5f,forward.y*0.5f,forward.z*0.5f,-0.1f,forward.x,forward.y,forward.z,0}};
}
Frame Scene(){
    Frame f;f.valid=true;f.width=1000;f.height=600;f.horizontal_fov=90;
    f.world_id=10;f.game_id=20;f.timestamp_ms=100;f.local_pawn_id=30;f.local_weapon_id=40;
    f.weapon_type=WeaponType::Main;f.firing=true;f.view_projection=Camera();
    f.ballistic=BallisticSnapshot{10,20,100,30,40,50,{0,0,1},{0,0}};
    Actor a;a.id=1;a.alive=true;a.enemy=true;a.distance=10;
    a.joints[static_cast<std::size_t>(Bone::Chest)]={{0,0,10},true};f.actors={a};return f;
}
void Math(){
    auto zero=InstantFireDirection(Q(0,0),{});assert(zero&&Near(zero->x,0)&&Near(zero->y,0)&&Near(zero->z,1));
    auto up=InstantFireDirection(Q(0,0),{10,5});assert(up&&up->x>0&&up->y>0&&up->z>0);
    for(double pitch:{-75.,0.,70.})for(double yaw:{-170.,0.,179.}){
        auto q=Q(pitch,yaw);const auto a=InstantFireDirection(q,{4.3f,1});assert(a);
        for(float& v:q)v=-v;
        const auto b=InstantFireDirection(q,{4.3f,1});assert(b&&Near(a->x,b->x)&&Near(a->y,b->y)&&Near(a->z,b->z));
        const auto expected=InstantFireDirection(Q(pitch-4.3,yaw+1),{});
        assert(expected&&Near(a->x,expected->x)&&Near(a->y,expected->y)&&Near(a->z,expected->z));
    }
    assert(!InstantFireDirection({0,0,0,0},{}));assert(!InstantFireDirection({0,NAN,0,1},{}));
    assert(!InstantFireDirection(Q(90,0),{}));assert(!InstantFireDirection(Q(0,0),{46,0}));
    assert(!InstantFireDirection(Q(0,0),{0,NAN}));
    auto f=Scene();AimConfig a;a.ballistic_aim=true;
    // Observed rifle: 4.3 deg punch, camera follows 70%, so the cone is 1.29 deg above the reticle.
    f.view_projection=Camera(-4.3*0.7,0);f.ballistic->direction=*InstantFireDirection(Q(0,0),{4.3f,0});
    auto p=AimReference(f,a,101);assert(p&&Near(p->x,500));
    assert(std::abs(p->y-float(300-500*std::tan(1.29*rad)))<0.002f);
    f.view_projection.v[3]=100;f.view_projection.v[7]=-200;f.view_projection.v[15]=800;
    auto moved=AimReference(f,a,101);assert(moved&&Near(moved->x,p->x)&&Near(moved->y,p->y)); // w=0 direction
    f=Scene();f.ballistic->direction={0,0,-1};assert(!AimReference(f,a,101));
    f.ballistic->direction={0,0,1};f.view_projection.v[0]=NAN;assert(!AimReference(f,a,101));
}
void State(){
    auto f=Scene();AimConfig a;a.ballistic_aim=true;
    assert(BallisticReady(f,150)&&!BallisticReady(f,151)&&!BallisticReady(f,99));
    assert(FireComponentReady(f,150)&&!FireComponentReady(f,151)&&!FireComponentReady(f,99));
    for(auto field:{&Frame::world_id,&Frame::game_id,&Frame::timestamp_ms,&Frame::local_pawn_id,&Frame::local_weapon_id}){
        auto bad=f;++(bad.*field);assert(!BallisticReady(bad,101)&&!FireComponentReady(bad,101));
    }
    f.ballistic->direction_valid=false;
    assert(FireComponentReady(f,101)&&!BallisticReady(f,101)&&!AimReference(f,a,101));
    f.ballistic.reset();assert(!AimReference(f,a,101));
    f.firing=false;assert(AimReference(f,a,101));
    f.firing.reset();assert(!AimReference(f,a,101));
    a.ballistic_aim=false;assert(AimReference(f,a,101));
}
void TargetAndStops(){
    auto f=Scene();AimConfig a;a.enabled=true;a.ballistic_aim=true;a.part=AimPart::Abdomen;a.radius_pixels=1000;
    f.ballistic->direction=*InstantFireDirection(Q(0,0),{4.3f,1});
    auto& point=f.actors[0].joints[static_cast<std::size_t>(Bone::Chest)].world;
    auto d=f.ballistic->direction;point={d.x*10,d.y*10,d.z*10};
    auto t=SelectTarget(f,a,101);assert(t&&Near(t->center_distance,0));
    int writes=0,stops=0;float last_x=0,last_y=0;
    AimController control([&](float x,float y,bool on){if(on){++writes;last_x=x;last_y=y;}else ++stops;return true;});
    assert(control.update(f,a,101)&&writes==1&&Near(last_x,0)&&Near(last_y,0));
    a.ballistic_aim=false;assert(control.update(f,a,102)&&writes==2&&(std::abs(last_x)>0.1f||std::abs(last_y)>0.1f));
    a.ballistic_aim=true;point={0,0,10};assert(control.update(f,a,103)&&writes==3&&last_y>0); // down correction
    f.ballistic.reset();assert(control.update(f,a,104)&&stops==1&&!control.target());
    f.firing=false;assert(control.update(f,a,105)&&writes==4&&Near(last_x,0)&&Near(last_y,0));
    f.firing.reset();assert(control.update(f,a,106)&&stops==2);
    f=Scene();assert(control.update(f,a,107)&&writes==5);
    assert(control.update(f,a,151)&&stops==3);
    f=Scene();a.smoke_check=true;assert(!SelectTarget(f,a,101));
    f.smoke=SmokeSnapshot{10,20,100,{}};assert(SelectTarget(f,a,101));
    f.smoke->volumes={{{0,0,5},3}};assert(!SelectTarget(f,a,101)); // cannot bypass smoke
    a.smoke_check=false;a.cover_check=true;assert(!SelectTarget(f,a,101)); // cannot bypass cover
    // Radius and nearest priority follow the actual cone only while firing.
    a.cover_check=false;f=Scene();f.ballistic->direction=*InstantFireDirection(Q(0,0),{0,10});
    auto other=f.actors[0];other.id=2;other.joints[static_cast<std::size_t>(Bone::Chest)].world={float(10*std::tan(10*rad)),0,10};
    f.actors.push_back(other);a.radius_pixels=5;assert(SelectTarget(f,a,101)->id==2);
    f.firing=false;assert(SelectTarget(f,a,102)->id==1);
}
void Reader(){
    SceneProvider p;int calls=0;bool valid=true;
    p.scene=[](Frame& f){f=Scene();f.actors.clear();return true;};
    p.position=[](std::uint64_t,Vec3&){return false;};
    // GameReader intentionally clears provider scene metadata before opt-in callbacks.
    p.ballistic=[&](const Frame& f,BallisticSnapshot& b){++calls;b={f.world_id,f.game_id,f.timestamp_ms,30,40,50,{0,0,1},{}};return valid;};
    GameReader reader({},p);Frame f;
    assert(reader.read(f,1000,600,100)&&!f.ballistic&&calls==0);
    assert(reader.read(f,1000,600,100,false,false,true)&&BallisticReady(f,101)&&calls==1);
    valid=false;assert(reader.read(f,1000,600,105,false,false,true)&&f.valid&&!f.ballistic&&calls==2);
    p.ballistic=[](const Frame& f,BallisticSnapshot& b){
        b={f.world_id,f.game_id,f.timestamp_ms,30,40,50,{},{}};b.direction_valid=false;return true;
    };
    GameReader binding_reader({},p);
    assert(binding_reader.read(f,1000,600,110,false,false,true)&&FireComponentReady(f,111)&&!BallisticReady(f,111));
}
}
int main(){Math();State();TargetAndStops();Reader();std::puts("ballistic_tests: all checks passed");}
