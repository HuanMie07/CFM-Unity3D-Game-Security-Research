#include "cfm/core.hpp"
#include "cfm/ballistic.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>

using namespace cfm;
namespace {
float Length(Vec2 v){return std::hypot(v.x,v.y);}
struct Rig {
    Frame frame=DemoFrame(1000,600,1000);
    AimConfig aim;
    Vec2 output{};
    int writes=0,stops=0;
    bool fail_write=false,fail_stop=false;
    AimController controller{[this](float x,float y,bool on){
        output={x,y};
        if(on){++writes;return !fail_write;}
        ++stops;assert(x==0&&y==0);return !fail_stop;
    }};
    Rig(){
        frame.actors.resize(1);frame.world_id=10;frame.game_id=20;
        frame.local_pawn_id=30;frame.local_weapon_id=40;
        aim.enabled=true;aim.curve_aim=true;aim.part=AimPart::Abdomen;aim.radius_pixels=1000;
        place(250,0);
    }
    void place(float dx,float dy){
        auto& actor=frame.actors[0];
        const Vec3 point{dx*2/frame.width,-dy*2/frame.height,0};
        for(auto& joint:actor.joints)joint={point,true};
        actor.joints[static_cast<std::size_t>(Bone::Neck)].world.y+=0.04f;
        actor.joints[static_cast<std::size_t>(Bone::Head)].world.y+=0.08f;
    }
    void tick(std::uint64_t step=6){
        frame.timestamp_ms+=step;assert(controller.update(frame,aim,frame.timestamp_ms));
    }
    GyroOutput straight(){
        const auto t=SelectTarget(frame,aim,frame.timestamp_ms);
        const auto ref=AimReference(frame,aim,frame.timestamp_ms);assert(t&&ref);
        return ProjectedReferenceToGyro(t->screen.x,t->screen.y,ref->x,ref->y,
            frame.width,frame.height,frame.horizontal_fov,aim.gyro);
    }
    void fresh_bend(){
        const float angle=std::abs(controller.curve_angle_radians());
        assert(angle>=0.2199f&&angle<=0.4001f);
    }
};

void UnchangedAndBounded(){
    Rig r;
    for(int rotation=0;rotation<4;++rotation)for(int flags=0;flags<16;++flags)
    for(float fov:{30.f,75.f,103.f,150.f})for(Vec2 point:{Vec2{240,80},Vec2{-200,-60},Vec2{0,190}}){
        auto& g=r.aim.gyro;g.rotation=rotation;g.auto_orientation=flags&1;
        g.invert_x=flags&2;g.invert_y=flags&4;g.swap_xy=flags&8;
        g.sensitivity=175;g.multiplier=1.7f;
        r.frame.horizontal_fov=fov;r.place(point.x,point.y);
        r.aim.curve_aim=false;r.tick();const auto direct=r.straight();
        assert(r.output.x==direct.x&&r.output.y==direct.y&&r.controller.curve_angle_radians()==0);
        r.aim.curve_aim=true;r.tick();r.fresh_bend();
        const float norm=std::hypot(direct.x,direct.y);
        const float dot=r.output.x*direct.x+r.output.y*direct.y;
        assert(Length(r.output)<=norm+0.0001f&&dot>0.68f*norm*norm);
        assert(std::abs(r.output.x*direct.y-r.output.y*direct.x)>0.1f*norm*norm);
        const auto previous=r.output;const float angle=r.controller.curve_angle_radians();
        r.tick();assert(previous.x==r.output.x&&previous.y==r.output.y&&angle==r.controller.curve_angle_radians());
    }
}

void SmoothAndSettled(){
    Rig r;r.place(300,0);r.tick();float previous=r.controller.curve_angle_radians();
    for(int distance=299;distance>=0;--distance){
        r.place(static_cast<float>(distance),0);r.tick();
        const float angle=r.controller.curve_angle_radians();
        assert(std::isfinite(angle)&&std::abs(angle)<=0.6f&&std::abs(angle-previous)<0.025f);
        if(distance<=4)assert(angle==0);
        previous=angle;
    }
    assert(r.output.x==0&&r.output.y==0);
    for(int i=0;i<400;++i){
        r.place(20*std::sin(i*0.1f),15*std::cos(i*0.1f));r.tick();const auto direct=r.straight();
        assert(r.controller.curve_angle_radians()==0&&direct.x==r.output.x&&direct.y==r.output.y);
    }
    r.place(65,0);r.tick();r.fresh_bend(); // New approach after a substantial displacement.
    std::vector<float> initial_angles;
    for(int i=0;i<20;++i){
        assert(r.controller.stop());assert(r.controller.curve_angle_radians()==0);
        r.place(250,0);r.tick();r.fresh_bend();initial_angles.push_back(r.controller.curve_angle_radians());
    }
    const auto bounds=std::minmax_element(initial_angles.begin(),initial_angles.end());
    assert(*bounds.second-*bounds.first>0.01f);
}

void ContextAndStops(){
    for(int change=0;change<11;++change){
        Rig r;r.place(300,0);r.tick();r.place(40,0);r.tick();
        assert(std::abs(r.controller.curve_angle_radians())<0.16f);
        switch(change){
        case 0:++r.frame.world_id;break;
        case 1:++r.frame.game_id;break;
        case 2:++r.frame.local_pawn_id;break;
        case 3:++r.frame.local_weapon_id;break;
        case 4:++r.frame.actors[0].id;break;
        case 5:r.frame.weapon_type=WeaponType::Sidearm;break;
        case 6:r.aim.part=AimPart::Chest;break;
        case 7:r.frame.width=1200;break;
        case 8:r.frame.height=800;break;
        case 9:r.frame.timestamp_ms-=100;break;
        case 10:r.frame.timestamp_ms+=r.aim.max_frame_age_ms+1;break;
        }
        r.place(150,0);r.tick();r.fresh_bend();
    }
    for(int gate=0;gate<13;++gate){
        Rig r;r.tick();r.fresh_bend();
        switch(gate){
        case 0:r.aim.enabled=false;break;
        case 1:r.frame.valid=false;break;
        case 2:r.frame.actors[0].alive=false;break;
        case 3:r.frame.weapon_type=WeaponType::Melee;break;
        case 4:r.frame.horizontal_fov=NAN;break;
        case 5:r.aim.trigger=AimTrigger::Fire;r.frame.firing=false;break;
        case 6:r.aim.trigger=AimTrigger::Scope;r.frame.scoped=false;break;
        case 7:r.aim.smoke_check=true;break;
        case 8:r.aim.cover_check=true;break;
        case 9:r.aim.radius_pixels=10;break;
        case 10:r.aim.ballistic_aim=true;break;
        case 11:assert(r.controller.update(r.frame,r.aim,r.frame.timestamp_ms+151));break;
        case 12:assert(r.controller.update(r.frame,r.aim,r.frame.timestamp_ms-1));break;
        }
        if(gate<11)r.tick();
        assert(!r.controller.target()&&r.controller.curve_angle_radians()==0&&r.stops==1);
    }
    Rig r;r.tick();r.aim.curve_aim=false;r.tick();
    assert(r.controller.curve_angle_radians()==0&&r.output.x==r.straight().x&&r.output.y==r.straight().y);
    r.aim.curve_aim=true;r.tick();r.fresh_bend();
    r.fail_write=r.fail_stop=true;
    assert(!r.controller.update(r.frame,r.aim,r.frame.timestamp_ms));
    assert(r.controller.curve_angle_radians()==0&&!r.controller.target()&&r.stops==1);
    r.fail_stop=false;assert(r.controller.stop()&&r.stops==2);
    r.fail_write=false;r.tick();r.fresh_bend();
    r.aim.trigger=AimTrigger::Fire;r.frame.firing=true;r.frame.fire_pulse=1;r.tick();
    const auto writes=r.writes;r.tick();assert(r.writes==writes&&r.controller.curve_angle_radians()==0);
}

void BallisticReference(){
    Rig r;r.aim.ballistic_aim=true;r.frame.firing=true;
    r.frame.view_projection.v={1,0,0,0,0,5.f/3,0,0,0,0,0.5f,-0.1f,0,0,1,0};
    r.frame.ballistic=BallisticSnapshot{10,20,r.frame.timestamp_ms,30,40,50,{0,0,1},{}};
    r.frame.actors[0].joints[static_cast<std::size_t>(Bone::Chest)].world={4,0,10};
    assert(r.controller.update(r.frame,r.aim,r.frame.timestamp_ms));r.fresh_bend();
    // A change between firing-cone and centre references starts a new curve.
    r.frame.actors[0].joints[static_cast<std::size_t>(Bone::Chest)].world={0.8f,0,10};
    assert(r.controller.update(r.frame,r.aim,r.frame.timestamp_ms));
    assert(std::abs(r.controller.curve_angle_radians())<0.223f);
    r.frame.firing=false;
    r.frame.actors[0].joints[static_cast<std::size_t>(Bone::Chest)].world={4,0,10};
    assert(r.controller.update(r.frame,r.aim,r.frame.timestamp_ms));r.fresh_bend();
    r.frame.firing=true;r.frame.ballistic.reset();r.tick();
    assert(!r.controller.target()&&r.controller.curve_angle_radians()==0);
}

// Synthetic closed-loop camera response, not a measurement of a device.
// Each output is fed back into the next angular error; target selection and
// projection still go through the production AimController on every step.
void Simulations(const char* trace_path){
    std::ofstream trace;if(trace_path){trace.open(trace_path);assert(trace);trace<<"run,step,x_degrees,y_degrees,error_degrees\n";}
    int runs=0;
    for(float fov:{40.f,75.f,103.f,150.f})for(int fps:{30,60,120,165,240})
    for(float speed:{10.f,40.f,200.f})for(float gain:{0.25f,0.8f,1.8f}){
        Rig r;r.frame.horizontal_fov=fov;r.aim.gyro.aim_speed=speed;
        const Vec2 start{fov*0.15f,0};Vec2 error=start;
        float max_side=0;int step=0;
        for(;step<6000&&Length(error)>0.001f;++step){
            // Inverse of ProjectedReferenceToGyro for a centre reference.
            const float focal=500/std::tan(fov*0.0087266f);
            const float dx=std::tan(error.x/57.29578f)*focal;
            const float dy=-std::tan(error.y/57.29578f)*std::hypot(focal,dx);
            r.place(dx,dy);r.tick(static_cast<std::uint64_t>(1000/fps));
            const auto previous=Length(error);
            const float divisor=GyroFovDivisor(fov);
            error.x-=r.output.x*divisor*gain;
            error.y+=r.output.y*divisor*gain; // Default orientation reverses pitch.
            assert(std::isfinite(Length(error))&&Length(error)<=previous+0.0001f);
            max_side=std::max(max_side,std::abs(error.y));
        }
        assert(step<6000&&Length(error)<=0.001f&&max_side>0.001f);++runs;
    }
    if(trace){
        Rig r;r.aim.gyro.aim_speed=40;
        for(int run=0;run<12;++run){
            r.controller.stop();Vec2 error{20,0};
            trace<<run<<",0,0,0,20\n";
            for(int step=1;step<1000&&Length(error)>0.001f;++step){
                const float focal=500/std::tan(90*0.0087266f);
                const float dx=std::tan(error.x/57.29578f)*focal;
                const float dy=-std::tan(error.y/57.29578f)*std::hypot(focal,dx);
                r.place(dx,dy);r.tick();
                error.x-=r.output.x*2.5f*0.4f;error.y+=r.output.y*2.5f*0.4f;
                trace<<run<<','<<step<<','<<20-error.x<<','<<-error.y<<','<<Length(error)<<'\n';
            }
            assert(Length(error)<=0.001f);
        }
    }
    std::printf("curve_aim_tests: %d closed-loop simulations converged\n",runs);
}
}
int main(int argc,char** argv){
    UnchangedAndBounded();SmoothAndSettled();ContextAndStops();BallisticReference();
    Simulations(argc==2?argv[1]:nullptr);
    std::puts("curve_aim_tests: all checks passed");
}
