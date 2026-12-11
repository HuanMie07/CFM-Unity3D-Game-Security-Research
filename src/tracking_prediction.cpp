#include "cfm/tracking.hpp"
#include "cfm/collision.hpp"
#include "cfm/smoke.hpp"
#include <algorithm>
#include <cmath>

namespace cfm {
namespace {
bool Finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
double Length(Vec3 v){return std::hypot(double(v.x),double(v.y),double(v.z));}
Vec3 Difference(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
}
void TrackingPredictor::reset(){history_.clear();session_={};frame_ms_=evaluation_ms_=0;}
void TrackingPredictor::observe(const Frame& frame,std::uint64_t now){
    if(!frame.valid||frame.observer_or_replay||!frame.timestamp_ms||now<frame.timestamp_ms||
       now-frame.timestamp_ms>50||frame.actors.size()>256){reset();return;}
    const std::array<std::uint64_t,4> session{frame.world_id,frame.game_id,
        frame.local_actor_id?frame.local_actor_id:frame.local_pawn_id,frame.local_weapon_id};
    if(session!=session_||frame.timestamp_ms<frame_ms_){reset();session_=session;}
    if(frame.timestamp_ms==frame_ms_)return;
    frame_ms_=frame.timestamp_ms;evaluation_ms_=now;
    for(const auto& actor:frame.actors){
        if(!actor.id||IsLocalActor(frame,actor)||!actor.alive||!actor.enemy||
           actor.pose_identity_invalid||!actor.motion)continue;
        const auto& sample=*actor.motion;
        if(!Finite(sample.position)||!sample.timestamp_ms||now<sample.timestamp_ms||
           now-sample.timestamp_ms>150)continue;
        auto [it,inserted]=history_.try_emplace(actor.id);
        auto& h=it->second;h.seen_frame=frame_ms_;
        const auto baseline=[&](const char* stage){
            h={sample,actor.network_id,frame_ms_,{},0,0,stage};
        };
        if(inserted||h.network_id!=actor.network_id||h.sample.identity!=sample.identity||
           h.sample.source!=sample.source){baseline("warming");continue;}
        const auto movement=Difference(sample.position,h.sample.position);
        if(sample.sequence==h.sample.sequence){
            if(Length(movement)>0.000001||sample.timestamp_ms<h.sample.timestamp_ms)
                baseline("discontinuity");
            continue; // Re-reading one packet/waypoint is not new motion.
        }
        if(sample.timestamp_ms<=h.sample.timestamp_ms){baseline("discontinuity");continue;}
        const double dt=sample.timestamp_ms-h.sample.timestamp_ms;
        if(dt<8||dt>150){baseline("warming");continue;}
        const double distance=Length(movement);
        const Vec3 velocity{float(movement.x*1000/dt),float(movement.y*1000/dt),float(movement.z*1000/dt)};
        const double speed=Length(velocity),old_speed=Length(h.velocity);
        if(!std::isfinite(speed)||speed>25||distance>3){baseline("discontinuity");continue;}
        const double dot=double(velocity.x)*h.velocity.x+double(velocity.y)*h.velocity.y+double(velocity.z)*h.velocity.z;
        // Do not coast in the previous direction through a stop or sharp turn.
        if(speed<=0.05){h.velocity={};h.intervals=2;h.stage="stationary";}
        else if(!h.intervals||old_speed<=0.05||dot<0.5*speed*old_speed){
            h.velocity=velocity;h.intervals=1;h.stage="warming";
        }else{
            h.velocity={h.velocity.x*.35f+velocity.x*.65f,h.velocity.y*.35f+velocity.y*.65f,
                        h.velocity.z*.35f+velocity.z*.65f};
            h.intervals=std::min(2u,h.intervals+1);h.stage="ready";
        }
        h.interval_ms=h.interval_ms?(.5*h.interval_ms+.5*dt):dt;
        h.sample=sample;
    }
    for(auto it=history_.begin();it!=history_.end();)
        if(it->second.seen_frame!=frame_ms_)it=history_.erase(it);else ++it;
}
bool TrackingPredictor::apply(const Frame& frame,const TrackingConfig& config,
                              TrackingSolution& solution,TrackingPredictionStatus& status)const{
    status={};if(!config.prediction_enabled)return true;
    status.stage="unavailable";
    const auto found=history_.find(solution.target.id);
    if(frame.timestamp_ms!=frame_ms_||found==history_.end())return true;
    const auto& h=found->second;status.intervals=h.intervals;status.stage=h.stage;
    if(evaluation_ms_<h.sample.timestamp_ms||evaluation_ms_-h.sample.timestamp_ms>150){status.stage="unavailable";return true;}
    if(h.intervals<2)return true;
    status.speed=Length(h.velocity);
    if(status.speed<=0.05){status.stage="stationary";return true;}
    // The verified path is hitscan. Compensate observed sample age and half
    // its update interval, not an invented projectile speed or network RTT.
    // evaluation_ms_ is frozen per input frame: rendering it at 165 Hz must
    // not manufacture 165 new directions or renew the coordinate timestamp.
    status.lead_ms=std::clamp(double(evaluation_ms_-h.sample.timestamp_ms)+h.interval_ms*.5+
                              std::clamp(config.prediction_adjust_ms,-50,50),0.0,150.0);
    if(status.lead_ms==0){status.stage="zero-lead";return true;}
    status.lead_ms=std::min(status.lead_ms,2000.0/status.speed); // At most 2 world units.
    const float seconds=static_cast<float>(status.lead_ms*.001);
    const Vec3 point{solution.target.world.x+h.velocity.x*seconds,
                     solution.target.world.y+h.velocity.y*seconds,
                     solution.target.world.z+h.velocity.z*seconds};
    const auto reject=[&](const char* stage){status.stage=stage;return false;};
    const Vec3 delta=Difference(point,solution.origin);
    const double length=Length(delta);
    if(!Finite(point)||!std::isfinite(length)||length<.1)return reject("invalid-point");
    const auto screen=Project(frame.view_projection,point,frame.width,frame.height);
    if(!screen||screen->x<0||screen->x>frame.width||screen->y<0||screen->y>frame.height||
       std::hypot(screen->x-frame.width*.5f,screen->y-frame.height*.5f)>config.range_pixels||
       length>config.max_distance)return reject("outside-range");
    if(config.cover_check&&(!frame.cover||!frame.cover->model||
       frame.cover->model->raycast(solution.origin,point).state!=Occlusion::Clear))return reject("cover");
    if(config.smoke_check&&(!frame.smoke||SmokeOccludes(*frame.smoke,solution.origin,point)))return reject("smoke");
    solution.target.world=point;solution.target.screen=*screen;
    solution.target.center_distance=std::hypot(screen->x-frame.width*.5f,screen->y-frame.height*.5f);
    solution.direction={float(delta.x/length),float(delta.y/length),float(delta.z/length)};
    status.applied=true;status.stage="applied";
    return true; // Original coordinate/snapshot expiry is deliberately unchanged.
}
} // namespace cfm
