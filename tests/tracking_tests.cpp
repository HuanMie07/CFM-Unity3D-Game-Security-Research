#include "cfm/tracking.hpp"
#include "cfm/collision.hpp"
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

namespace {
using U=std::uint64_t;
constexpr U base=0x100000,component=0x800000,type=0x900000,weapon=0x700000,pawn=0x600000;
U Now(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
struct State {
    std::mutex mutex;
    paradise_hwbp_config config{};
    std::array<paradise_hwbp_record,2> records{};
    int removes=0,sets=0,gyro=0,live_vector_mutations=0;
    bool fail_record=false,fail_record_read=false;unsigned record_delay_ms=0;
    std::map<U,U> memory;
    State(){
        memory={{component,type},{component+0x10,weapon},{component+0x28,pawn},
                {type+0x450,base+0x41a61d4},{type+0x460,base+0x41a7884}};
        for(auto [rva,code]:std::array<std::pair<U,U>,10>{{
            {0x41a657c,0xf9400a80},{0x41a658c,0xf9400288},
            {0x41a65ac,0x4eaa1d43},{0x41a65b0,0x4ea91d24},{0x41a65b4,0x4ea81d05},
            {0x41a78d0,0xaa0003f4},{0x41a78d4,0x2d1013e3},{0x41a78d8,0xbd008be5},
            {0x41a79ac,0xf9400a95},{0x4195278,0xd63f0120}}})memory[base+rva]=code;
    }
};
class Api:public cfm::ParadiseApi {
public:
    State& s;int pid=0;
    explicit Api(State& state):s(state){}
    void initialize(int p)override{pid=p;}
    U module_base(const char*)override{return base;}
    U get_main_thread_elf0(int)override{return 0;}
    U get_thread_tpidr_el0(int)override{return 0;}
    bool gyro(float,float,bool)override{std::lock_guard<std::mutex> l(s.mutex);++s.gyro;return true;}
    bool read(U address,void* out,std::size_t size)override{
        std::lock_guard<std::mutex> l(s.mutex);
        if(address==base&&size==64){
            auto* p=static_cast<unsigned char*>(out);std::memset(p,0,64);
            p[0]=0x7f;p[1]='E';p[2]='L';p[3]='F';p[4]=2;p[5]=p[6]=1;
            p[16]=3;p[18]=183;p[52]=64;return true;
        }
        auto it=s.memory.find(address);if(it==s.memory.end()||size>8)return false;
        std::memcpy(out,&it->second,size);return true;
    }
    bool hwbp_set(const paradise_hwbp_point_config* p,std::size_t n)override{
        std::lock_guard<std::mutex> l(s.mutex);assert(!s.config.point_count&&n==1);
        s.config.tgid=pid;s.config.point_count=n;s.config.points[0]=*p;s.records={};++s.sets;return true;
    }
    bool hwbp_remove()override{
        std::lock_guard<std::mutex> l(s.mutex);assert(s.config.tgid==pid);
        s.config={};s.records={};++s.removes;return true;
    }
    bool hwbp_get_config(paradise_hwbp_config* c)override{
        std::lock_guard<std::mutex> l(s.mutex);*c=s.config;return true;
    }
    bool hwbp_get_records(std::uint32_t p,std::uint32_t start,paradise_hwbp_record* r,
                         std::uint32_t cap,std::uint32_t* n)override{
        std::lock_guard<std::mutex> l(s.mutex);if(p||start||cap<2)return false;
        if(s.fail_record_read)return false;
        *n=2;std::memcpy(r,s.records.data(),sizeof(s.records));return true;
    }
    bool hwbp_set_record(std::uint32_t p,std::uint32_t i,const paradise_hwbp_record* r)override{
        std::lock_guard<std::mutex> l(s.mutex);if(p||i>=2||s.fail_record)return false;
        if(s.record_delay_ms)std::this_thread::sleep_for(std::chrono::milliseconds(s.record_delay_ms));
        if(i==0&&PARADISE_BP_GET_MASK(&s.records[0],PARADISE_REG_Q8)==PARADISE_BP_OP_WRITE&&
           (s.records[0].q8!=r->q8||s.records[0].q9!=r->q9||s.records[0].q10!=r->q10))
            ++s.live_vector_mutations;
        s.records[i]=*r;return true;
    }
};
cfm::Frame Frame(){
    cfm::Frame f;f.timestamp_ms=Now();f.valid=true;f.width=f.height=1000;f.horizontal_fov=90;
    f.world_id=1;f.game_id=2;f.physics_scene=3;f.local_pawn_id=pawn;f.local_weapon_id=weapon;f.weapon_type=cfm::WeaponType::Main;
    f.view_projection.v={1,0,0,0,0,1,0,0,0,0,-1.002f,-.2002f,0,0,-1,0};
    f.ballistic=cfm::BallisticSnapshot{1,2,f.timestamp_ms,pawn,weapon,component,{0,0,-1},{}};
    cfm::Actor a;a.id=44;a.alive=a.enemy=true;a.distance=10;
    a.joints[static_cast<int>(cfm::Bone::Head)]={{1,1,-10},true};
    a.joints[static_cast<int>(cfm::Bone::Neck)]={{1,.8f,-10},true};
    a.joints[static_cast<int>(cfm::Bone::Chest)]={{1,.3f,-10},true};
    a.joints[static_cast<int>(cfm::Bone::Pelvis)]={{1,-.2f,-10},true};f.actors.push_back(a);return f;
}
void Shot(State& s){
    std::lock_guard<std::mutex> l(s.mutex);
    auto& a=s.records[0];auto& b=s.records[1];++a.hit_count;++b.hit_count;
    a.x20=b.x20=component;b.q3=a.q10;b.q4=a.q9;b.q5=a.q8;
}
cfm::Collider Box(cfm::Vec3 position,cfm::Vec3 half){
    cfm::Collider c;c.id=1;c.pose.position=position;c.half_extents=half;return c;
}
std::shared_ptr<cfm::CoverSnapshot> Cover(cfm::Frame& f,std::vector<cfm::Collider> colliders={}){
    auto cover=std::make_shared<cfm::CoverSnapshot>();
    cover->world_id=f.world_id;cover->game_id=f.game_id;cover->physics_scene=f.physics_scene;
    cover->timestamp_ms=f.timestamp_ms;cover->model=cfm::CollisionScene::Build(std::move(colliders));
    assert(cover->model);f.cover=cover;return cover;
}
void ClearVisibility(cfm::Frame& f){
    Cover(f);f.smoke=cfm::SmokeSnapshot{f.world_id,f.game_id,f.timestamp_ms,{}};
}
void ActivationSelection(){
    using Trigger=cfm::AimTrigger;
    cfm::TrackingConfig c;c.enabled=true;assert(c.activation==Trigger::Always);
    const std::array<std::optional<bool>,3> states{{std::nullopt,false,true}};
    for(auto weapon_type:{cfm::WeaponType::Main,cfm::WeaponType::Sidearm})
    for(auto activation:{Trigger::Always,Trigger::Fire,Trigger::Scope,Trigger::ScopeOrFire})
    for(auto firing:states)for(auto scoped:states){
        auto f=Frame();ClearVisibility(f);f.weapon_type=weapon_type;f.firing=firing;f.scoped=scoped;
        c.activation=activation;
        const bool expected=activation==Trigger::Always||
            ((activation==Trigger::Fire||activation==Trigger::ScopeOrFire)&&firing.value_or(false))||
            ((activation==Trigger::Scope||activation==Trigger::ScopeOrFire)&&scoped.value_or(false));
        cfm::TrackingSolveDiagnostics d;
        const auto solution=cfm::SolveTracking(f,c,f.timestamp_ms,&d);
        assert(bool(solution)==expected&&d.activation_ready==expected);
        assert(expected==cfm::AimTriggered(f,activation));
        assert(std::strcmp(d.gate,expected?"ready":"activation")==0);
    }
    auto f=Frame();ClearVisibility(f);f.firing=f.scoped=true;
    cfm::TrackingSolveDiagnostics d;
    const auto rejected=[&](cfm::Frame bad,U now,const char* gate){
        assert(!cfm::SolveTracking(bad,c,now,&d)&&std::strcmp(d.gate,gate)==0);
    };
    for(auto activation:{Trigger::Always,Trigger::Fire,Trigger::Scope,Trigger::ScopeOrFire}){
        c.activation=activation;
        auto bad=f;bad.weapon_type=cfm::WeaponType::Melee;rejected(bad,f.timestamp_ms,"weapon");
        bad=f;bad.valid=false;rejected(bad,f.timestamp_ms,"frame-invalid");
        bad=f;bad.observer_or_replay=true;rejected(bad,f.timestamp_ms,"observer-or-replay");
        bad=f;bad.ballistic.reset();rejected(bad,f.timestamp_ms,"ballistic");
        rejected(f,f.timestamp_ms+51,"frame-stale");
        rejected(f,f.timestamp_ms-1,"frame-future");
        bad=f;bad.cover.reset();rejected(bad,f.timestamp_ms,"cover-unavailable");
        bad=f;bad.smoke.reset();rejected(bad,f.timestamp_ms,"smoke-unavailable");
    }
    for(int invalid:{-1,4}){
        c.activation=static_cast<Trigger>(invalid);rejected(f,f.timestamp_ms,"configuration");
    }
    c.activation=Trigger::Fire;f.firing.reset();f.fire_pulse=1;
    rejected(f,f.timestamp_ms,"activation"); // Same state semantics as aim, not a latched pulse.
}
void ActivationRuntime(){
    using Trigger=cfm::AimTrigger;
    State state;cfm::SelectedDriver driver(cfm::SelectedDriverKind::Paradise,[&]{return std::make_unique<Api>(state);});
    assert(driver.attach(321));cfm::BulletTrackingRuntime runtime(driver);
    cfm::MemoryRead read=[&](U a,void* out,std::size_t size){return driver.read(a,out,size);};
    cfm::TrackingConfig c;c.enabled=true;
    const auto step=[&](Trigger activation,std::optional<bool> firing,std::optional<bool> scoped,bool expected){
        c.activation=activation;auto f=Frame();ClearVisibility(f);f.firing=firing;f.scoped=scoped;
        runtime.update(c,f,Now(),true,321,base,read);
        const auto status=runtime.status();
        assert(status.armed==expected&&status.active==expected&&bool(status.target)==expected);
        assert(status.selection.activation_ready==expected);
        assert(std::strcmp(status.selection.gate,expected?"ready":"activation")==0);
        std::lock_guard<std::mutex> l(state.mutex);
        assert(state.config.point_count==(expected?1u:0u));
        if(expected)for(unsigned r=0;r<PARADISE_REG_COUNT;++r)
            if(PARADISE_BP_GET_MASK(&state.records[0],r)==PARADISE_BP_OP_WRITE)
                assert(r==PARADISE_REG_Q8||r==PARADISE_REG_Q9||r==PARADISE_REG_Q10);
    };
    step(Trigger::Always,std::nullopt,std::nullopt,true);
    step(Trigger::Fire,false,false,false); // A mode change withdraws the old direction immediately.
    step(Trigger::Fire,std::nullopt,true,false);
    step(Trigger::Fire,true,std::nullopt,true);
    step(Trigger::Fire,std::nullopt,false,false);
    step(Trigger::Scope,true,false,false);
    step(Trigger::Scope,false,true,true);
    step(Trigger::Scope,false,std::nullopt,false);
    // Scope -> release-fire -> idle, without disabling tracking or resetting the runtime.
    step(Trigger::ScopeOrFire,false,true,true);
    step(Trigger::ScopeOrFire,true,false,true);
    step(Trigger::ScopeOrFire,false,false,false);
    step(Trigger::ScopeOrFire,std::nullopt,true,true);
    step(Trigger::ScopeOrFire,true,std::nullopt,true);
    step(Trigger::ScopeOrFire,std::nullopt,std::nullopt,false);
    step(Trigger::Always,false,false,true);
    for(int invalid:{-1,4}){
        c.activation=static_cast<Trigger>(invalid);auto f=Frame();ClearVisibility(f);
        runtime.update(c,f,Now(),true,321,base,read);
        assert(!runtime.status().armed&&std::strcmp(runtime.status().selection.gate,"configuration")==0);
    }
    // Waiting for activation must not disable the motion history needed by the first eligible frame.
    runtime.reset();c.activation=Trigger::Fire;c.prediction_enabled=true;c.range_pixels=400;
    cfm::Frame f;
    for(unsigned i=0;i<3;++i){
        if(i)std::this_thread::sleep_for(std::chrono::milliseconds(20));
        f=Frame();ClearVisibility(f);f.firing=false;
        for(auto& joint:f.actors[0].joints)if(joint.valid)joint.world.x+=i*.2f;
        f.actors[0].motion=cfm::MotionSample{{1+i*.2f,0,-10},f.timestamp_ms-30,f.timestamp_ms,
            {11,22,33},cfm::MotionSource::Udp};
        runtime.update(c,f,Now(),true,321,base,read);
        assert(!runtime.status().armed&&std::strcmp(runtime.status().selection.gate,"activation")==0);
    }
    f.firing=true;runtime.update(c,f,Now(),true,321,base,read);
    assert(runtime.status().active&&runtime.status().prediction.applied&&runtime.status().prediction.intervals>=2);
    f.firing=false;runtime.update(c,f,Now(),true,321,base,read);assert(!runtime.status().armed);
    runtime.reset();
    {std::lock_guard<std::mutex> l(state.mutex);assert(state.gyro==0&&state.live_vector_mutations==0);}
}
void VisibilitySelection(){
    cfm::TrackingConfig c;assert(c.cover_check&&c.smoke_check&&c.hold_ms==150&&c.priority==cfm::AimPriority::Crosshair);
    c.enabled=true;auto f=Frame();ClearVisibility(f);cfm::TrackingSolveDiagnostics d;
    const auto solve=[&]{return cfm::SolveTracking(f,c,f.timestamp_ms,&d);};
    const auto gate=[&](const char* expected){assert(std::strcmp(d.gate,expected)==0);};
    assert(solve());assert(d.cover_ready&&d.smoke_ready&&!d.cover_fallback&&std::strcmp(d.point_name,"chest")==0);
    f.cover.reset();assert(!solve());gate("cover-unavailable");
    ClearVisibility(f);f.smoke.reset();assert(!solve());gate("smoke-unavailable");
    for(int failure=0;failure<7;++failure){
        ClearVisibility(f);auto cover=Cover(f);
        switch(failure){
        case 0:++cover->world_id;break;
        case 1:++cover->game_id;break;
        case 2:++cover->physics_scene;break;
        case 3:cover->timestamp_ms=f.timestamp_ms-151;break;
        case 4:cover->timestamp_ms=f.timestamp_ms+1;break;
        case 5:cover->error="read failed";break;
        case 6:cover->model.reset();break;
        }
        assert(!solve());gate("cover-unavailable");
    }
    for(int failure=0;failure<6;++failure){
        ClearVisibility(f);
        switch(failure){
        case 0:++f.smoke->world_id;break;
        case 1:++f.smoke->game_id;break;
        case 2:--f.smoke->timestamp_ms;break;
        case 3:++f.smoke->timestamp_ms;break;
        case 4:f.smoke->volumes={{{0,0,-5},NAN}};break;
        case 5:f.smoke->volumes.resize(257,{{0,0,-5},1});break;
        }
        assert(!solve());gate("smoke-unavailable");
    }
    ClearVisibility(f);Cover(f,{Box({0,0,-5},{5,5,.05f})});
    for(auto part:{cfm::AimPart::Head,cfm::AimPart::Chest,cfm::AimPart::Abdomen,cfm::AimPart::Nearest}){
        c.part=part;assert(!solve());gate("target-filtered");
    }
    c.cover_check=false;assert(solve()); // Explicit off restores the old wall behaviour.
    c.cover_check=true;c.part=cfm::AimPart::Chest;
    Cover(f,{Box({0,-5,-5},{5,5.45f,.01f})}); // Only the head is exposed above this low wall.
    auto s=solve();assert(s&&s->target.cover_fallback&&std::strcmp(s->target.point_name,"head")==0);
    assert(d.cover_fallback&&std::strcmp(d.point_name,"head")==0);
    assert(f.cover->model->raycast(s->origin,s->target.world).state==cfm::Occlusion::Clear);
    // Smoke applies to fallback body samples too, not just the preferred part.
    f.smoke->volumes={{{.5f,.6f,-5},1}};assert(!solve());gate("target-filtered");
    c.smoke_check=false;assert(solve());c.smoke_check=true;
    // A hand may be exposed while the selected head and torso are hidden.
    f=Frame();ClearVisibility(f);c.part=cfm::AimPart::Head;
    f.actors[0].joints[static_cast<int>(cfm::Bone::RightHand)]={{3,0,-10},true};
    Cover(f,{Box({-2,0,-5},{2.6f,5,.01f})});
    s=solve();assert(s&&s->target.cover_fallback&&s->target.world.x>1.2f);
    assert(f.cover->model->raycast(s->origin,s->target.world).state==cfm::Occlusion::Clear);
    // Even a segment whose endpoints are covered can have an exposed middle.
    f.actors[0].joints={};
    f.actors[0].joints[static_cast<int>(cfm::Bone::RightForearm)]={{-1,0,-10},true};
    f.actors[0].joints[static_cast<int>(cfm::Bone::RightHand)]={{1,0,-10},true};
    Cover(f,{Box({-2.6f,0,-5},{2.5f,5,.01f}),Box({2.6f,0,-5},{2.5f,5,.01f})});
    s=solve();assert(s&&std::abs(s->target.world.x)<.0001f);
    // Smoke behind the camera or target cannot veto the finite shot segment.
    f=Frame();ClearVisibility(f);c.part=cfm::AimPart::Chest;
    for(const auto center:{cfm::Vec3{0,0,3},cfm::Vec3{1,0,-14}}){
        f.smoke->volumes={{center,1}};assert(solve());
    }
    for(const auto center:{cfm::Vec3{.5f,0,-5},cfm::Vec3{1,0,-10},cfm::Vec3{0,0,0}}){
        f.smoke->volumes={{center,2}};assert(!solve());gate("target-filtered");
    }
    ClearVisibility(f);auto cover=Cover(f);cover->timestamp_ms=f.timestamp_ms-149;
    s=solve();assert(s&&s->expires_ms==f.timestamp_ms+1);
    cover->timestamp_ms=f.timestamp_ms-150;assert(!solve());gate("lease-expired");
    ClearVisibility(f);s=solve();assert(s&&s->expires_ms==f.timestamp_ms+50); // Local sample limit is not raised to 150.
    f.actors[0].network_id=7;f.actors[0].coordinate_timestamp_ms=f.timestamp_ms-149;
    s=solve();assert(s&&s->expires_ms==f.timestamp_ms+1);
    f.actors[0].coordinate_timestamp_ms=f.timestamp_ms-151;assert(!solve());gate("target-stale");
}
void PrioritySelection(){
    cfm::TrackingConfig c;c.enabled=true;auto f=Frame();ClearVisibility(f);
    auto other=f.actors[0];other.id=55;other.distance=5;
    for(auto& j:other.joints)if(j.valid)j.world.x+=3;
    f.actors.push_back(other);
    const auto solve=[&]{return cfm::SolveTracking(f,c,f.timestamp_ms);};
    assert(solve()->target.id==44);c.priority=cfm::AimPriority::Distance;assert(solve()->target.id==55);
    c.range_pixels=100;assert(solve()->target.id==44);c.range_pixels=220;
    c.max_distance=4;assert(!solve());c.max_distance=300;
    // The closer target is behind cover. Distance priority must pick the farther clear one.
    Cover(f,{Box({2,0,-5},{.5f,5,.01f})});assert(solve()->target.id==44);
    Cover(f);f.smoke->volumes={{{2,0,-5},1}};assert(solve()->target.id==44);
    for(int failure=0;failure<3;++failure){
        f.smoke->volumes.clear();f.actors[1]=other;
        if(failure==0)f.actors[1].enemy=false;
        if(failure==1)f.actors[1].alive=false;
        if(failure==2){f.actors[1].network_id=7;f.actors[1].coordinate_timestamp_ms=f.timestamp_ms-151;}
        assert(solve()->target.id==44);
    }
    f.actors[1]=other;f.actors[1].distance=f.actors[0].distance;
    assert(solve()->target.id==44); // World-distance tie uses crosshair error.
    f.actors[1].joints=f.actors[0].joints;f.actors[1].id=33;
    assert(solve()->target.id==33); // Final tie uses actor identity, not roster order.
}
void LocalTargetExclusion(){
    cfm::TrackingConfig c;c.enabled=true;c.priority=cfm::AimPriority::Distance;
    auto f=Frame();ClearVisibility(f);f.free_for_all=true;
    auto self=f.actors[0];self.id=pawn;self.distance=0;f.actors.insert(f.actors.begin(),self);
    f.local_actor_id=pawn;
    cfm::TrackingSolveDiagnostics d;
    auto result=cfm::SolveTracking(f,c,f.timestamp_ms,&d);
    assert(result&&result->target.id==44&&d.eligible_targets==1&&d.fresh_targets==1);
    f.actors.resize(1);result=cfm::SolveTracking(f,c,f.timestamp_ms,&d);
    assert(!result&&d.eligible_targets==0&&std::strcmp(d.gate,"no-eligible-target")==0);
}
void VisibilityRuntime(){
    State state;cfm::SelectedDriver driver(cfm::SelectedDriverKind::Paradise,[&]{return std::make_unique<Api>(state);});
    assert(driver.attach(321));
    cfm::MemoryRead read=[&](U a,void* out,std::size_t size){return driver.read(a,out,size);};
    cfm::BulletTrackingRuntime runtime(driver);cfm::TrackingConfig c;c.enabled=true;
    auto f=Frame();const auto update=[&]{runtime.update(c,f,Now(),true,321,base,read);};
    const auto clear=[&]{f=Frame();ClearVisibility(f);update();assert(runtime.status().armed&&runtime.status().active);};
    for(int failure=0;failure<6;++failure){
        clear();
        switch(failure){
        case 0:Cover(f,{Box({0,0,-5},{5,5,.1f})});break;
        case 1:f.smoke->volumes={{{.5f,0,-5},3}};break;
        case 2:f.cover.reset();break;
        case 3:f.smoke.reset();break;
        case 4:++f.physics_scene;break;
        case 5:Cover(f)->timestamp_ms=f.timestamp_ms-151;break;
        }
        update();const auto status=runtime.status();
        assert(!status.armed&&!status.active&&!status.target&&std::strcmp(status.selection.point_name,"none")==0);
        {std::lock_guard<std::mutex> l(state.mutex);assert(!state.config.point_count);}
    }
    // Enabling a filter withdraws an already active unfiltered direction.
    c.cover_check=c.smoke_check=false;f=Frame();update();assert(runtime.status().active);
    c.cover_check=true;update();assert(!runtime.status().armed);
    c.smoke_check=true;clear();Cover(f)->timestamp_ms=f.timestamp_ms-120;update();
    std::this_thread::sleep_for(std::chrono::milliseconds(65));
    assert(!runtime.status().armed&&runtime.status().lease_timeouts>0);
    clear();runtime.reset();
    {std::lock_guard<std::mutex> l(state.mutex);assert(state.gyro==0&&state.live_vector_mutations==0);}
}
void PublicationExpiry(){
    State state;cfm::SelectedDriver driver(cfm::SelectedDriverKind::Paradise,[&]{return std::make_unique<Api>(state);});
    assert(driver.attach(321));
    cfm::MemoryRead read=[&](U a,void* out,std::size_t size){return driver.read(a,out,size);};
    cfm::BulletTrackingRuntime runtime(driver);cfm::TrackingConfig c;c.enabled=true;c.probability_percent=100;c.hold_ms=150;
    auto update=[&]{auto f=Frame();ClearVisibility(f);runtime.update(c,f,Now(),true,321,base,read);};
    state.record_delay_ms=60;update();
    auto status=runtime.status();
    assert(!status.armed&&!status.active&&status.publish_expired==1&&status.publish_failures==0);
    assert(status.publish_attempts==1&&std::strcmp(status.runtime_gate,"publish-expired")==0);
    assert(status.max_publish_ms>=100&&status.selection_counts.back()==1);
    {std::lock_guard<std::mutex> l(state.mutex);state.record_delay_ms=0;assert(!state.config.point_count);}
    // No 500 ms driver cooldown for an otherwise successful but stale publish.
    update();status=runtime.status();assert(status.armed&&status.active&&status.publish_attempts==2&&status.retry_waits==0);
    for(unsigned i=0;i<5;++i){Shot(state);update();}
    status=runtime.status();assert(status.accepted==5&&status.rejected==0&&status.verified==5);
    runtime.reset();
    {std::lock_guard<std::mutex> l(state.mutex);state.fail_record=true;}
    update();status=runtime.status();assert(!status.armed&&status.publish_failures==1&&status.publish_expired==0);
    {std::lock_guard<std::mutex> l(state.mutex);state.fail_record=false;}
    update();status=runtime.status();assert(!status.armed&&status.retry_waits==1&&status.publish_attempts==1);
    assert(std::strcmp(status.runtime_gate,"retry-wait")==0);
    {std::lock_guard<std::mutex> l(state.mutex);assert(state.gyro==0&&state.live_vector_mutations==0);}
}
void ReleaseFireAndRecordRecovery(){
    State state;cfm::SelectedDriver driver(cfm::SelectedDriverKind::Paradise,[&]{return std::make_unique<Api>(state);});
    assert(driver.attach(321));cfm::BulletTrackingRuntime runtime(driver);
    cfm::MemoryRead read=[&](U a,void* out,std::size_t size){return driver.read(a,out,size);};
    cfm::TrackingConfig c;c.enabled=true;c.probability_percent=100;c.hold_ms=150;
    auto f=Frame();const auto update=[&]{runtime.update(c,f,Now(),true,321,base,read);};
    const auto fresh=[&]{f=Frame();ClearVisibility(f);};
    // Release-to-fire and moving recoil do not invalidate the stable local
    // firing component. No gyro fallback or fake direction is introduced.
    for(unsigned shot=0;shot<20;++shot){
        fresh();f.firing=true;f.scoped=true;update();assert(runtime.status().active);
        fresh();f.firing=false;f.scoped=false;f.ballistic->direction_valid=false;f.ballistic->direction={};
        update();auto s=runtime.status();assert(s.active&&s.selection.fire_component_ready&&!s.selection.ballistic_direction_ready);
        Shot(state);update();assert(runtime.status().accepted==shot+1&&runtime.status().verified==shot+1);
    }
    assert(runtime.status().binding_only_updates==40);
    {std::lock_guard<std::mutex> l(state.mutex);assert(state.sets==1&&state.removes==0);state.fail_record_read=true;}
    fresh();update();auto s=runtime.status();assert(!s.armed&&!s.supported&&s.record_failures==1&&s.record_failure_streak==1);
    assert(std::strcmp(s.last_record_failure,"read")==0);
    {std::lock_guard<std::mutex> l(state.mutex);state.fail_record_read=false;}
    update();assert(!runtime.status().armed&&runtime.status().retry_waits>0);
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    update();assert(!runtime.status().armed); // The failed frame cannot re-arm even after the delay.
    fresh();update();assert(runtime.status().active&&runtime.status().supported);
    Shot(state);update();assert(runtime.status().record_failure_streak==0);
    {std::lock_guard<std::mutex> l(state.mutex);++state.records[0].hit_count;state.records[0].x20=component+8;}
    fresh();update();assert(!runtime.status().armed&&std::strcmp(runtime.status().last_record_failure,"component")==0);
    // Freshness alone is insufficient: re-check the native path after a record failure.
    {std::lock_guard<std::mutex> l(state.mutex);++state.memory[type+0x450];}
    std::this_thread::sleep_for(std::chrono::milliseconds(25));fresh();update();assert(!runtime.status().armed&&!runtime.status().supported);
    for(unsigned n=1;n<=8;++n){const unsigned expected[]={20,40,80,160,320,500,500,500};assert(cfm::TrackingRecordRetryDelay(n)==expected[n-1]);}
    assert(cfm::TrackingRecordRetryDelay(UINT32_MAX)==500);
    {std::lock_guard<std::mutex> l(state.mutex);assert(state.gyro==0&&state.live_vector_mutations==0);}
}
void DirectionContinuity(){
    cfm::TrackingConfig c;c.enabled=true;auto f=Frame();ClearVisibility(f);
    auto s=cfm::SolveTracking(f,c,f.timestamp_ms);assert(s);
    const auto unit=[](cfm::Vec3 v){const float n=std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z);return cfm::Vec3{v.x/n,v.y/n,v.z/n};};
    const auto small=unit({s->direction.x+0.0001f,s->direction.y,s->direction.z});
    assert(cfm::CanReuseTrackingDirection(f,c,*s,small));
    assert(!cfm::CanReuseTrackingDirection(f,c,*s,{0,0,0}));
    assert(!cfm::CanReuseTrackingDirection(f,c,*s,{NAN,0,0}));
    assert(!cfm::CanReuseTrackingDirection(f,c,*s,unit({s->direction.x+0.001f,s->direction.y,s->direction.z})));
    // A sub-pixel offset at long range can still be too large in the world.
    auto distant=*s;distant.target.world={s->target.world.x*100,s->target.world.y*100,s->target.world.z*100};
    assert(!cfm::CanReuseTrackingDirection(f,c,distant,small));
    // At very close range the screen bound is stricter than the world bound.
    auto near=*s;near.target.world={s->target.world.x*.01f,s->target.world.y*.01f,s->target.world.z*.01f};
    assert(!cfm::CanReuseTrackingDirection(f,c,near,unit({s->direction.x+0.001f,s->direction.y,s->direction.z})));
    // The retained ray, rather than merely the desired ray, must be clear.
    const float t=-5/small.z;
    const cfm::Vec3 obstacle{small.x*t,small.y*t,-5};
    Cover(f,{Box(obstacle,{.0001f,1,.0001f})});
    assert(f.cover->model->raycast(s->origin,s->target.world).state==cfm::Occlusion::Clear);
    assert(!cfm::CanReuseTrackingDirection(f,c,*s,small));
    Cover(f);f.smoke->volumes={{obstacle,.0001f}};
    assert(!cfm::CanReuseTrackingDirection(f,c,*s,small));
    f.smoke->volumes.clear();assert(cfm::CanReuseTrackingDirection(f,c,*s,small));

    State state;cfm::SelectedDriver driver(cfm::SelectedDriverKind::Paradise,[&]{return std::make_unique<Api>(state);});
    assert(driver.attach(321));cfm::BulletTrackingRuntime runtime(driver);
    cfm::MemoryRead read=[&](U a,void* out,std::size_t n){return driver.read(a,out,n);};
    for(unsigned i=0;i<20;++i){
        f=Frame();ClearVisibility(f);
        for(auto& joint:f.actors[0].joints)if(joint.valid)joint.world.x+=float(i)*.001f;
        runtime.update(c,f,Now(),true,321,base,read);assert(runtime.status().active);
        Shot(state);runtime.update(c,f,Now(),true,321,base,read);
    }
    auto status=runtime.status();assert(status.accepted==20&&status.verified==20&&status.direction_updates_avoided>0);
    {std::lock_guard<std::mutex> l(state.mutex);assert(state.sets>1&&state.sets<10&&state.live_vector_mutations==0&&state.gyro==0);}
    // Filter changes still revoke the retained ray, rather than extending it.
    f=Frame();ClearVisibility(f);Cover(f,{Box({0,0,-5},{5,5,.1f})});
    runtime.update(c,f,Now(),true,321,base,read);assert(!runtime.status().armed);
}
}
void PredictionRuntime(){
    State state;cfm::SelectedDriver driver(cfm::SelectedDriverKind::Paradise,[&]{return std::make_unique<Api>(state);});
    assert(driver.attach(321));
    cfm::MemoryRead read=[&](U a,void* out,std::size_t size){return driver.read(a,out,size);};
    cfm::BulletTrackingRuntime runtime(driver);cfm::TrackingConfig c;c.enabled=c.prediction_enabled=true;
    c.range_pixels=400;cfm::Frame f;
    for(unsigned i=0;i<3;++i){
        if(i)std::this_thread::sleep_for(std::chrono::milliseconds(20));
        f=Frame();ClearVisibility(f);
        for(auto& joint:f.actors[0].joints)if(joint.valid)joint.world.x+=i*.2f;
        f.actors[0].motion=cfm::MotionSample{{1+i*.2f,0,-10},f.timestamp_ms-30,f.timestamp_ms,
            {11,22,33},cfm::MotionSource::Udp};
        runtime.update(c,f,Now(),true,321,base,read);
        assert(runtime.status().active&&runtime.status().prediction.applied==(i==2));
    }
    const int sets=state.sets;
    runtime.update(c,f,Now(),true,321,base,read);assert(state.sets==sets);
    Shot(state);runtime.update(c,f,Now(),true,321,base,read);
    assert(runtime.status().verified==1&&runtime.status().prediction.applied);
    c.prediction_enabled=false;runtime.update(c,f,Now(),true,321,base,read);
    assert(runtime.status().active&&!runtime.status().prediction.applied);
    c.prediction_enabled=true;runtime.update(c,f,Now(),true,321,base,read);
    assert(runtime.status().active&&!runtime.status().prediction.applied); // Rebuild, never reuse disabled history.
    f.ballistic.reset();runtime.update(c,f,Now(),true,321,base,read);
    assert(!runtime.status().armed&&!runtime.status().prediction.applied);
    runtime.reset();assert(state.gyro==0&&state.live_vector_mutations==0);
}
int main(){
    ActivationSelection();ActivationRuntime();
    PredictionRuntime();
    VisibilitySelection();PrioritySelection();LocalTargetExclusion();VisibilityRuntime();PublicationExpiry();ReleaseFireAndRecordRecovery();DirectionContinuity();
    cfm::TrackingConfig c;c.enabled=true;c.part=cfm::AimPart::Chest;
    c.cover_check=c.smoke_check=false; // Preserve the original unfiltered-path regressions explicitly.
    auto f=Frame();const auto solved=cfm::SolveTracking(f,c,Now());assert(solved&&solved->target.id==44);
    assert(solved->direction.x>0&&solved->direction.z<0&&solved->origin.x==0);
    assert(std::abs(solved->direction.x*solved->direction.x+solved->direction.y*solved->direction.y+
                    solved->direction.z*solved->direction.z-1)<.00001);
    auto bad=f;bad.observer_or_replay=true;assert(!cfm::SolveTracking(bad,c,Now()));
    bad=f;bad.weapon_type=cfm::WeaponType::Melee;assert(!cfm::SolveTracking(bad,c,Now()));
    bad=f;bad.ballistic->weapon_id++;assert(!cfm::SolveTracking(bad,c,Now()));
    assert(!cfm::SolveTracking(f,c,f.timestamp_ms+51));
    assert(!cfm::SolveTracking(f,c,f.timestamp_ms-1));
    bad=f;bad.actors[0].network_id=7;bad.actors[0].coordinate_timestamp_ms=f.timestamp_ms-200;
    bad.actors[0].coordinate_visual_grace_ms=5000;assert(!cfm::SolveTracking(bad,c,Now()));
    c.enabled=false;assert(!cfm::SolveTracking(f,c,Now()));c.enabled=true;
    c.trigger=cfm::TrackingTrigger::FirePulse;assert(!cfm::SolveTracking(f,c,Now()));
    c.trigger=cfm::TrackingTrigger::CpuHardwareBreakpoint;

    cfm::TrackingSolveDiagnostics diagnostic;
    const auto gate=[&](const char* expected){assert(std::strcmp(diagnostic.gate,expected)==0);};
    assert(cfm::SolveTracking(f,c,f.timestamp_ms,&diagnostic));gate("ready");
    assert(diagnostic.eligible_targets==1&&diagnostic.fresh_targets==1&&!diagnostic.has_coordinate_age);
    bad=f;bad.valid=false;assert(!cfm::SolveTracking(bad,c,f.timestamp_ms,&diagnostic));gate("frame-invalid");
    bad=f;bad.ballistic.reset();assert(!cfm::SolveTracking(bad,c,f.timestamp_ms,&diagnostic));gate("ballistic");
    assert(!cfm::SolveTracking(f,c,f.timestamp_ms+51,&diagnostic));gate("frame-stale");
    assert(!cfm::SolveTracking(f,c,f.timestamp_ms-1,&diagnostic));gate("frame-future");
    bad=f;bad.actors.clear();assert(!cfm::SolveTracking(bad,c,f.timestamp_ms,&diagnostic));gate("no-eligible-target");
    bad=f;bad.actors[0].joints={};assert(!cfm::SolveTracking(bad,c,f.timestamp_ms,&diagnostic));gate("target-geometry");
    bad=f;bad.actors[0].network_id=7;bad.actors[0].coordinate_timestamp_ms=f.timestamp_ms-151;
    c.hold_ms=150;assert(!cfm::SolveTracking(bad,c,f.timestamp_ms,&diagnostic));gate("target-stale");
    assert(diagnostic.eligible_targets==1&&diagnostic.fresh_targets==0&&diagnostic.newest_coordinate_age_ms==151);
    bad.actors[0].coordinate_timestamp_ms=f.timestamp_ms-100;
    assert(cfm::SolveTracking(bad,c,f.timestamp_ms,&diagnostic));gate("ready");
    assert(diagnostic.fresh_targets==1&&diagnostic.newest_coordinate_age_ms==100);
    c.hold_ms=50;

    State state;
    cfm::SelectedDriver driver(cfm::SelectedDriverKind::Paradise,[&]{return std::make_unique<Api>(state);});
    assert(driver.attach(321));
    cfm::MemoryRead read=[&](U a,void* out,std::size_t size){return driver.read(a,out,size);};
    cfm::BulletTrackingRuntime runtime(driver);
    auto update=[&]{f=Frame();runtime.update(c,f,Now(),true,321,base,read);};
    update();assert(runtime.status().armed&&runtime.status().active&&runtime.status().target==44);
    {
        std::lock_guard<std::mutex> l(state.mutex);
        assert(state.config.points[0].address==component+0x10&&state.config.points[0].type==PARADISE_HWBP_READ);
        for(unsigned r=0;r<PARADISE_REG_COUNT;++r){
            const auto op=PARADISE_BP_GET_MASK(&state.records[0],r);
            if(op==PARADISE_BP_OP_WRITE)assert(r==PARADISE_REG_Q8||r==PARADISE_REG_Q9||r==PARADISE_REG_Q10);
        }
    }
    Shot(state);update();assert(runtime.status().hits==1&&runtime.status().accepted==1&&runtime.status().verified==1);
    f=Frame();f.actors[0].joints[static_cast<int>(cfm::Bone::Chest)].world.x=2;
    runtime.update(c,f,Now(),true,321,base,read);assert(runtime.status().active);
    {std::lock_guard<std::mutex> l(state.mutex);assert(state.sets==2&&state.removes==1&&state.live_vector_mutations==0&&state.gyro==0);}
    runtime.update(c,f,Now(),false,321,base,read);assert(!runtime.status().armed);
    c.probability_percent=0;update();assert(runtime.status().armed&&!runtime.status().active);
    Shot(state);update();assert(runtime.status().rejected==1);
    c.probability_percent=100;update();assert(runtime.status().active);
    std::this_thread::sleep_for(std::chrono::milliseconds(90));
    assert(!runtime.status().armed&&runtime.status().lease_timeouts>=1);
    update();assert(runtime.status().active);c.enabled=false;update();assert(!runtime.status().armed);
    c.enabled=true;update();f.valid=false;runtime.update(c,f,Now(),true,321,base,read);assert(!runtime.status().armed);
    // A new match may replace all local objects without changing the PID.
    f=Frame();f.world_id=3;f.game_id=4;f.local_pawn_id=pawn+0x1000;f.local_weapon_id=weapon+0x1000;
    f.ballistic->world_id=f.world_id;f.ballistic->game_id=f.game_id;
    f.ballistic->pawn_id=f.local_pawn_id;f.ballistic->weapon_id=f.local_weapon_id;
    f.ballistic->component_id=component+0x1000;
    {std::lock_guard<std::mutex> l(state.mutex);
        state.memory[component+0x1000]=type;state.memory[component+0x1010]=f.local_weapon_id;
        state.memory[component+0x1028]=f.local_pawn_id;}
    runtime.update(c,f,Now(),true,321,base,read);
    assert(runtime.status().armed&&runtime.status().watch_address==component+0x1010);
    f.observer_or_replay=true;runtime.update(c,f,Now(),true,321,base,read);assert(!runtime.status().armed);
    f.observer_or_replay=false;f.timestamp_ms=Now();f.ballistic->timestamp_ms=f.timestamp_ms;
    runtime.update(c,f,Now(),true,321,base,read);
    assert(runtime.status().armed&&runtime.status().watch_address==component+0x1010);
    update();assert(runtime.status().armed&&runtime.status().watch_address==component+0x10);
    runtime.reset();
    {std::lock_guard<std::mutex> l(state.mutex);state.memory[type+0x450]++;}
    update();assert(!runtime.status().armed&&!runtime.status().supported);
    runtime.reset();{std::lock_guard<std::mutex> l(state.mutex);state.memory[type+0x450]--;state.fail_record=true;}
    update();assert(!runtime.status().armed);{std::lock_guard<std::mutex> l(state.mutex);assert(!state.config.point_count);state.fail_record=false;}
    runtime.reset();update();assert(runtime.status().armed);
    int previous_removes=0;
    {std::lock_guard<std::mutex> l(state.mutex);previous_removes=state.removes;state.config.tgid=999;state.config.points[0].address=0xaa0000;}
    runtime.reset();runtime.reset();
    {std::lock_guard<std::mutex> l(state.mutex);assert(state.removes==previous_removes&&state.config.tgid==999&&state.config.point_count==1);}
    update();assert(!runtime.status().active); // Foreign table is never replaced.
    {std::lock_guard<std::mutex> l(state.mutex);assert(state.gyro==0&&state.live_vector_mutations==0);}
}
