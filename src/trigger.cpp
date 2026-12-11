#include "cfm/trigger.hpp"
#include <algorithm>
#include <cmath>
namespace cfm {
namespace {
bool Range(float f,float a,float b){return std::isfinite(f)&&f>=a&&f<=b;}
bool Position(Vec2 p){return Range(p.x,0,1)&&Range(p.y,0,1);}
}
bool ValidateTriggerConfig(const TriggerConfig& c){
    return Position(c.fire_position)&&Position(c.activation_position)&&
        Range(c.fire_button_radius,0.01f,0.15f)&&Range(c.fire_touch_radius,0.005f,0.15f)&&
        Range(c.activation_button_radius,0.01f,0.15f)&&Range(c.activation_radius,0.005f,0.15f)&&
        Range(c.radius_pixels,1,500)&&Range(c.max_distance,1,1000)&&
        c.confirm_ms>=0&&c.confirm_ms<=500&&c.interval_ms>=50&&c.interval_ms<=2000&&
        c.tap_ms>=20&&c.tap_ms<=500&&c.scope_delay_ms>=0&&c.scope_delay_ms<=1000;
}
bool TriggerLayoutValid(const TriggerConfig& c,float w,float h){
    if(!ValidateTriggerConfig(c)||!std::isfinite(w)||!std::isfinite(h)||w<1||h<1||!c.fire_configured)return false;
    if(!c.release_fire)return true;
    if(!c.activation_configured)return false;
    // Disjoint zones are essential: injected fire events must never re-arm
    // the manual activation area, even if the kernel reports them via evdev.
    return std::hypot((c.fire_position.x-c.activation_position.x)*w,
                      (c.fire_position.y-c.activation_position.y)*h)>
        (c.fire_touch_radius+c.activation_radius)*std::min(w,h)+8;
}
std::optional<Target> SelectTriggerTarget(const Frame& f,const TriggerConfig& c,std::uint64_t now){
    if(!f.valid||now<f.timestamp_ms||now-f.timestamp_ms>50)return {};
    AimConfig a;a.part=AimPart::Nearest;a.radius_pixels=c.radius_pixels;a.max_distance=c.max_distance;
    a.max_frame_age_ms=50;a.cover_check=c.cover_check;a.smoke_check=c.smoke_check;
    // Reticle trigger range stays independent from ballistic aim's reference.
    return SelectTarget(f,a,now);
}
void TriggerController::reset(){*this=TriggerController{};}
TriggerDecision TriggerController::update(const Frame& f,const TriggerConfig& c,const TriggerConditions& in,std::uint64_t now){
    const auto up=[&](const char* reason){
        if(down_)last_up_=now;
        down_=false;candidate_=candidate_since_=scope_since_=0;
        return TriggerDecision{false,0,reason};
    };
    const bool valid=c.enabled&&in.allowed&&TriggerLayoutValid(c,f.width,f.height)&&
        f.valid&&f.world_id&&f.game_id&&f.local_pawn_id&&f.local_weapon_id&&
        now>=f.timestamp_ms&&now-f.timestamp_ms<=50&&
        f.weapon_type&&(*f.weapon_type==WeaponType::Main||*f.weapon_type==WeaponType::Sidearm);
    if(!valid||now<last_now_){
        auto result=up(!c.enabled?"disabled":!in.allowed?"paused":"data-or-layout-unavailable");
        initialized_=false;wait_release_=true;previous_manual_=in.manual_held;consumed_=true;last_now_=now;
        return result;
    }
    last_now_=now;
    const bool changed=!initialized_||world_!=f.world_id||game_!=f.game_id||pawn_!=f.local_pawn_id||
        weapon_!=f.local_weapon_id||epoch_!=in.input_epoch||previous_release_mode_!=c.release_fire||previous_tap_!=c.tap_fire;
    if(changed){
        up("rearm");initialized_=true;world_=f.world_id;game_=f.game_id;pawn_=f.local_pawn_id;
        weapon_=f.local_weapon_id;epoch_=in.input_epoch;previous_release_mode_=c.release_fire;previous_tap_=c.tap_fire;
        wait_release_=true;previous_manual_=in.manual_held;consumed_=true;
    }
    if(in.manual_fire){wait_release_=true;consumed_=true;return up("manual-fire");}
    if(wait_release_){
        if(in.manual_held)return up("wait-finger-release");
        wait_release_=false;previous_manual_=false;consumed_=false;
        if(c.release_fire)return up("ready");
    }
    const bool rising=in.manual_held&&!previous_manual_;previous_manual_=in.manual_held;
    const bool cooldown=last_up_&&now-last_up_<static_cast<std::uint64_t>(c.interval_ms);
    if(c.release_fire){
        if(!in.manual_held){consumed_=false;return up("manual-release");}
        if(rising){
            consumed_=cooldown;
            if(!consumed_){down_=true;pressed_at_=now;candidate_=candidate_since_=scope_since_=0;}
        }
        if(consumed_||!down_)return up("wait-next-press");
        if(c.require_scope&&!f.scoped.value_or(false)){
            scope_since_=candidate_=candidate_since_=0;return {true,0,"opening-scope"};
        }
        if(!scope_since_)scope_since_=now;
        if(now-scope_since_<static_cast<std::uint64_t>(c.scope_delay_ms))return {true,0,"scope-settling"};
    }
    const auto target=SelectTriggerTarget(f,c,now);
    if(!target){
        candidate_=candidate_since_=0;
        if(c.release_fire)return {true,0,"holding-scope"};
        return up("no-target");
    }
    if(candidate_!=target->id){candidate_=target->id;candidate_since_=now;}
    const bool confirmed=now-candidate_since_>=static_cast<std::uint64_t>(c.confirm_ms);
    if(c.release_fire){
        // A zero-delay hit on the first press must still issue a real DOWN
        // for at least one device sampling window before the automatic UP.
        if(confirmed&&now-pressed_at_<static_cast<std::uint64_t>(c.tap_ms))return {true,target->id,"minimum-hold"};
        if(confirmed){consumed_=true;auto result=up("release-shot");result.target=target->id;return result;}
        return {true,target->id,"confirming"};
    }
    if(down_&&c.tap_fire&&now-pressed_at_>=static_cast<std::uint64_t>(c.tap_ms)){
        auto result=up("tap-release");result.target=target->id;return result;
    }
    if(!confirmed||cooldown)return {down_,target->id,confirmed?"cooldown":"confirming"};
    if(!down_){down_=true;pressed_at_=now;}
    return {true,target->id,c.tap_fire?"tap-down":"continuous-fire"};
}
}
