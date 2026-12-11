#include "cfm/tracking.hpp"
#include "cfm/collision.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdio>

using namespace cfm;
namespace {
bool Near(double a,double b,double eps=.0001){return std::abs(a-b)<eps;}
Frame Scene(std::uint64_t time,float x,std::uint64_t age=30){
    Frame f;f.valid=true;f.timestamp_ms=time;f.world_id=1;f.game_id=2;
    f.local_pawn_id=f.local_actor_id=3;f.local_weapon_id=4;f.weapon_type=WeaponType::Main;f.physics_scene=11;
    f.width=f.height=1000;f.horizontal_fov=90;
    f.view_projection.v={1,0,0,0,0,1,0,0,0,0,-1.002f,-.2002f,0,0,-1,0};
    f.ballistic=BallisticSnapshot{1,2,time,3,4,5,{0,0,-1},{}};
    Actor actor;actor.id=6;actor.alive=actor.enemy=true;actor.distance=std::hypot(x,10.f);
    actor.network_id=7;actor.coordinate_timestamp_ms=time-age;
    actor.joints[static_cast<int>(Bone::Chest)]={{x,0,-10},true};
    actor.drawing_root=Vec3{x,0,-10};
    actor.motion=MotionSample{{x,0,-10},time-age,time,{8,9,10},MotionSource::Udp};
    f.actors.push_back(actor);return f;
}
TrackingConfig Config(){
    TrackingConfig c;c.enabled=c.prediction_enabled=true;c.cover_check=c.smoke_check=false;
    c.part=AimPart::Abdomen;c.range_pixels=400;return c;
}
void Warm(TrackingPredictor& p){
    for(unsigned i=0;i<3;++i){const auto f=Scene(1000+i*20,i*.2f);p.observe(f,f.timestamp_ms+5);}
}
TrackingSolution Apply(TrackingPredictor& p,const Frame& f,TrackingConfig c,TrackingPredictionStatus& d,bool expected=true){
    TrackingSolveDiagnostics solve;
    auto s=SolveTracking(f,c,f.timestamp_ms+5,&solve);
    if(!s)std::fprintf(stderr,"base solve rejected: %s time=%llu range=%g cover=%d smoke=%d\n",solve.gate,
        static_cast<unsigned long long>(f.timestamp_ms),c.range_pixels,c.cover_check,c.smoke_check);
    assert(s);
    const auto expiry=s->expires_ms;
    assert(p.apply(f,c,*s,d)==expected);assert(s->expires_ms==expiry);return *s;
}
void LinearAndTiming(){
    TrackingPredictor p;auto c=Config();TrackingPredictionStatus d;
    auto f=Scene(1000,0);p.observe(f,1005);auto s=Apply(p,f,c,d);
    assert(!d.applied&&std::strcmp(d.stage,"warming")==0&&Near(s.target.world.x,0));
    f=Scene(1020,.2f);p.observe(f,1025);Apply(p,f,c,d);assert(!d.applied&&d.intervals==1);
    f=Scene(1040,.4f);p.observe(f,1045);s=Apply(p,f,c,d);
    assert(d.applied&&d.intervals==2&&Near(d.speed,10)&&Near(d.lead_ms,45));
    assert(Near(s.target.world.x,.85)&&s.target.screen.x>520&&s.direction.x>0);
    assert(Near(f.actors[0].joints[static_cast<int>(Bone::Chest)].world.x,.4));
    const auto initial=s.direction;
    p.observe(f,1055);s=Apply(p,f,c,d);
    assert(Near(d.lead_ms,45)&&s.direction.x==initial.x&&s.direction.z==initial.z);
    c.prediction_adjust_ms=50;s=Apply(p,f,c,d);assert(Near(d.lead_ms,95)&&Near(s.target.world.x,1.35));
    c.prediction_adjust_ms=-50;s=Apply(p,f,c,d);assert(!d.applied&&Near(s.target.world.x,.4));
    c.prediction_enabled=false;s=Apply(p,f,c,d);assert(!d.applied&&std::strcmp(d.stage,"disabled")==0);
    assert(!SolveTracking(f,c,1091)); // Prediction never renews the 50 ms local lease.
    f.actors[0].coordinate_timestamp_ms=800;assert(!SolveTracking(f,c,1045));
    // Each coordinate mode supplies explicit motion, never an animated joint.
    for(auto source:{MotionSource::Local,MotionSource::Recovered,MotionSource::Udp}){
        p.reset();c=Config();
        for(unsigned i=0;i<3;++i){
            f=Scene(2000+i*20,i*.2f);f.actors[0].motion->source=source;
            if(source!=MotionSource::Udp){f.actors[0].network_id=0;f.actors[0].coordinate_timestamp_ms=0;}
            p.observe(f,f.timestamp_ms+5);
        }
        s=Apply(p,f,c,d);assert(d.applied&&Near(s.target.world.x,.85));
    }
}
void StopsAndLifetimes(){
    TrackingPredictor p;auto c=Config();TrackingPredictionStatus d;Warm(p);
    auto f=Scene(1060,.4f);p.observe(f,1065);Apply(p,f,c,d);
    assert(!d.applied&&std::strcmp(d.stage,"stationary")==0);
    p.reset();Warm(p);f=Scene(1060,.2f);p.observe(f,1065);Apply(p,f,c,d);
    assert(!d.applied&&d.intervals==1); // Reverse direction cannot retain old lead.
    for(unsigned mode=0;mode<10;++mode){
        p.reset();Warm(p);f=Scene(1060,.6f);
        switch(mode){
        case 0:++f.world_id;f.ballistic->world_id=f.world_id;break;
        case 1:++f.game_id;f.ballistic->game_id=f.game_id;break;
        case 2:++f.local_weapon_id;f.ballistic->weapon_id=f.local_weapon_id;break;
        case 3:++f.actors[0].network_id;break;
        case 4:++f.actors[0].motion->identity[2];break;
        case 5:f.actors[0].motion->source=MotionSource::Recovered;break;
        case 6:f.actors[0].motion.reset();break;
        case 7:f.actors[0].motion->position.x=100;break;
        case 8:f.actors[0].motion->timestamp_ms=1066;break;
        case 9:f.actors[0].motion->position.x=NAN;break;
        }
        p.observe(f,1065);Apply(p,f,c,d);assert(!d.applied);
    }
    for(unsigned mode=0;mode<5;++mode){
        p.reset();Warm(p);f=Scene(1060,.6f);
        if(mode==0)f.actors[0].alive=false;
        if(mode==1)f.actors.clear();
        if(mode==2)f.actors[0].pose_identity_invalid=true;
        if(mode==3)f.observer_or_replay=true;
        if(mode==4)f.valid=false;
        p.observe(f,1065);f=Scene(1080,.8f);p.observe(f,1085);Apply(p,f,c,d);assert(!d.applied);
    }
    // Re-reading the same UDP packet on a newer frame cannot manufacture a stop.
    p.reset();Warm(p);f=Scene(1060,.4f);f.actors[0].motion=Scene(1040,.4f).actors[0].motion;
    p.observe(f,1065);Apply(p,f,c,d);assert(d.applied&&Near(d.speed,10)&&Near(d.lead_ms,65));
    // A changed coordinate with the same token is not a coherent new sample.
    f=Scene(1080,.6f);f.actors[0].motion->sequence=1040;p.observe(f,1085);
    Apply(p,f,c,d);assert(!d.applied&&std::strcmp(d.stage,"discontinuity")==0);
    p.reset();Warm(p);f=Scene(1300,1);p.observe(f,1305);Apply(p,f,c,d);assert(!d.applied);
}
void BoundsAndFilters(){
    TrackingPredictor p;auto c=Config();TrackingPredictionStatus d;
    for(unsigned i=0;i<3;++i){auto f=Scene(1000+i*20,i*.4f,130);p.observe(f,f.timestamp_ms+5);}
    auto f=Scene(1040,.8f,130);c.prediction_adjust_ms=50;
    auto s=Apply(p,f,c,d);assert(d.applied&&Near(d.speed,20)&&Near(d.lead_ms,100));
    assert(Near(s.target.world.x,2.8)); // 2-unit displacement cap.
    p.reset();Warm(p);f=Scene(1040,.4f);c=Config();
    c.range_pixels=30;Apply(p,f,c,d,false);assert(std::strcmp(d.stage,"outside-range")==0);
    c.range_pixels=15;assert(!SolveTracking(f,c,1045)); // Original target must be in range too.
    c=Config();c.cover_check=true;
    auto cover=std::make_shared<CoverSnapshot>();cover->world_id=1;cover->game_id=2;
    cover->physics_scene=f.physics_scene;
    cover->timestamp_ms=f.timestamp_ms;
    Collider wall;wall.id=1;wall.pose.position={.425f,0,-5};wall.half_extents={.05f,1,.02f};
    cover->model=CollisionScene::Build({wall});f.cover=cover;
    Apply(p,f,c,d,false);assert(std::strcmp(d.stage,"cover")==0);
    c.cover_check=false;c.smoke_check=true;f.smoke=SmokeSnapshot{1,2,f.timestamp_ms,{{{.425f,0,-5},.06f}}};
    Apply(p,f,c,d,false);assert(std::strcmp(d.stage,"smoke")==0);
    c.smoke_check=false;s=Apply(p,f,c,d);assert(d.applied&&CanReuseTrackingDirection(f,c,s,s.direction));
}
}
int main(){LinearAndTiming();StopsAndLifetimes();BoundsAndFilters();std::puts("tracking_prediction_tests: all checks passed");}
