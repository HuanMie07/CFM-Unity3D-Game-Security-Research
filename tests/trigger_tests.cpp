#include "cfm/trigger.hpp"
#include "cfm/collision.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
using namespace cfm;
namespace {
Frame Scene(){
    Frame f;f.valid=true;f.world_id=1;f.game_id=2;f.local_pawn_id=3;f.local_weapon_id=4;
    f.physics_scene=5;f.width=1000;f.height=600;f.weapon_type=WeaponType::Main;f.timestamp_ms=1000;
    f.view_projection={{1,0,0,0,0,1,0,0,0,0,.5f,-.1f,0,0,1,0}};
    Actor a;a.id=10;a.alive=a.enemy=true;a.distance=10;
    a.joints[static_cast<int>(Bone::Chest)]={{0,0,10},true};f.actors.push_back(a);return f;
}
TriggerConfig Config(){TriggerConfig c;c.enabled=true;c.fire_configured=c.activation_configured=true;return c;}
void Selection(){
    auto f=Scene();auto c=Config();assert(SelectTriggerTarget(f,c,1000));
    assert(SelectTriggerTarget(f,c,1050));assert(!SelectTriggerTarget(f,c,1051));assert(!SelectTriggerTarget(f,c,999));
    f.actors[0].joints[static_cast<int>(Bone::Chest)].world.x=1;
    assert(!SelectTriggerTarget(f,c,1000));c.radius_pixels=51;assert(SelectTriggerTarget(f,c,1000));
    f.actors[0].enemy=false;assert(!SelectTriggerTarget(f,c,1000));f.actors[0].enemy=true;
    f.actors[0].alive=false;assert(!SelectTriggerTarget(f,c,1000));f.actors[0].alive=true;
    f.actors[0].distance=301;assert(!SelectTriggerTarget(f,c,1000));f=Scene();c=Config();
    c.smoke_check=true;assert(!SelectTriggerTarget(f,c,1000));
    f.smoke=SmokeSnapshot{1,2,1000,{}};assert(SelectTriggerTarget(f,c,1000));
    f.smoke->volumes={{{0,0,5},2}};assert(!SelectTriggerTarget(f,c,1000));
    c.smoke_check=false;c.cover_check=true;assert(!SelectTriggerTarget(f,c,1000));
    auto cover=std::make_shared<CoverSnapshot>();cover->world_id=1;cover->game_id=2;cover->physics_scene=5;cover->timestamp_ms=1000;
    cover->model=CollisionScene::Build({});f.cover=cover;assert(SelectTriggerTarget(f,c,1000));
    Collider wall;wall.pose.position={0,0,5};wall.half_extents={2,2,.1f};cover->model=CollisionScene::Build({wall});
    assert(!SelectTriggerTarget(f,c,1000));
    c=Config();f=Scene();f.ballistic=BallisticSnapshot{}; // Missing/invalid ballistic data cannot move the reticle gate.
    assert(SelectTriggerTarget(f,c,1000)->center_distance==0);
}
void Continuous(){
    auto f=Scene();auto c=Config();TriggerController ctl;TriggerConditions in;in.allowed=true;
    const auto tick=[&](std::uint64_t n){f.timestamp_ms=n;return ctl.update(f,c,in,n);};
    assert(!tick(1000).down);assert(!tick(1029).down);assert(tick(1030).down);assert(tick(1200).down);
    f.actors[0].enemy=false;assert(!tick(1201).down);f.actors[0].enemy=true;
    assert(!tick(1300).down);assert(tick(1351).down);
    in.manual_fire=true;assert(!tick(1352).down);in.manual_fire=false;
    assert(!tick(1500).down);assert(tick(1530).down);
    in.allowed=false;assert(!tick(1531).down);in.allowed=true;
    assert(!tick(1700).down);assert(tick(1730).down);
    for(auto field:{&Frame::world_id,&Frame::game_id,&Frame::local_pawn_id,&Frame::local_weapon_id}){
        (f.*field)++;assert(!tick(f.timestamp_ms+1).down);assert(tick(f.timestamp_ms+151).down);
    }
    ++in.input_epoch;assert(!tick(f.timestamp_ms+1).down);
    c.confirm_ms=0;c.tap_fire=true;ctl.reset();
    assert(tick(3000).down);assert(tick(3044).down);assert(!tick(3045).down);
    assert(!tick(3194).down);assert(tick(3195).down);
    f.weapon_type=WeaponType::Melee;assert(!tick(3196).down);f.weapon_type=WeaponType::Main;
    ctl.reset();assert(tick(4000).down);assert(!ctl.update(f,c,in,4051).down);
    ctl.reset();assert(tick(5000).down);assert(!tick(4999).down);
    ctl.reset();assert(tick(6000).down);c.enabled=false;assert(!tick(6001).down);
}
void Release(){
    auto f=Scene();auto c=Config();c.release_fire=true;TriggerController ctl;TriggerConditions in;in.allowed=true;
    const auto tick=[&](std::uint64_t n){f.timestamp_ms=n;return ctl.update(f,c,in,n);};
    in.manual_held=true;assert(!tick(1000).down); // Already held on enable: do not adopt it.
    in.manual_held=false;assert(!tick(1001).down);
    in.manual_held=true;auto r=tick(1002);assert(r.down&&std::string(r.reason)=="opening-scope");
    f.actors.clear();assert(tick(1100).down); // No target while opening must not release the scope.
    f.scoped=true;assert(tick(1101).down);assert(tick(1180).down);assert(tick(1181).down);
    f.actors=Scene().actors;assert(tick(1200).down);assert(tick(1229).down);
    r=tick(1230);assert(!r.down&&std::string(r.reason)=="release-shot"&&r.target==10);
    assert(!tick(1500).down);assert(!tick(1800).down); // Never re-press in this hold cycle.
    in.manual_held=false;assert(!tick(1801).down);in.manual_held=true;assert(tick(1802).down);
    in.manual_held=false;assert(!tick(1803).down); // Early manual release mirrors immediately.
    in.manual_held=true;assert(!tick(1804).down);assert(!tick(2000).down); // Cooldown press is consumed, not delayed.
    in.manual_held=false;tick(2001);in.manual_held=true;assert(tick(2002).down);
    in.allowed=false;assert(!tick(2003).down);in.allowed=true;assert(!tick(2200).down);
    in.manual_held=false;tick(2201);in.manual_held=true;assert(tick(2202).down);
    ++in.input_epoch;assert(!tick(2203).down);assert(!tick(2500).down);
    in.manual_held=false;tick(2501);in.manual_held=true;assert(tick(2502).down);
    ++f.local_weapon_id;assert(!tick(2503).down);assert(!tick(2800).down);
    c.show_activation=false;in.manual_held=false;tick(2801);in.manual_held=true;assert(tick(2802).down);
    c.require_scope=false;c.scope_delay_ms=0;c.confirm_ms=0;ctl.reset();in.manual_held=false;tick(3100);
    in.manual_held=true;assert(tick(3101).down); // Immediate hit still issues a real DOWN before UP.
    assert(tick(3145).down);assert(!tick(3146).down);assert(!tick(3400).down);
}
void Validation(){
    auto c=Config();assert(ValidateTriggerConfig(c));assert(TriggerLayoutValid(c,1000,600));
    c.release_fire=true;assert(TriggerLayoutValid(c,1000,600));
    c.activation_position=c.fire_position;assert(!TriggerLayoutValid(c,1000,600));
    c=Config();c.fire_configured=false;assert(!TriggerLayoutValid(c,1000,600));
    c=Config();c.radius_pixels=NAN;assert(!ValidateTriggerConfig(c));
    c=Config();c.fire_position.x=1.01f;assert(!ValidateTriggerConfig(c));
    c=Config();c.tap_ms=0;assert(!ValidateTriggerConfig(c));
}
}
int main(){Selection();Continuous();Release();Validation();std::puts("trigger_tests: all checks passed");}
