#include "cfm/ballistic.hpp"
#include <algorithm>
#include <cmath>
namespace cfm {
std::optional<Vec3> InstantFireDirection(const std::array<float,4>& q,Vec2 punch){
    constexpr double rad=0.017453292519943295;
    if(!std::all_of(q.begin(),q.end(),[](float v){return std::isfinite(v);})||
       !std::isfinite(punch.x)||!std::isfinite(punch.y)||std::abs(punch.x)>45||std::abs(punch.y)>45)return {};
    double x=q[0],y=q[1],z=q[2],w=q[3];
    const double norm=x*x+y*y+z*z+w*w;
    if(norm<0.98||norm>1.02)return {};
    const double scale=1/std::sqrt(norm);x*=scale;y*=scale;z*=scale;w*=scale;
    const double sin_pitch=2*(w*x-y*z);
    // Euler yaw is undefined at the pole. Do not invent a direction there.
    if(std::abs(sin_pitch)>0.99999)return {};
    const double pitch=std::asin(std::clamp(sin_pitch,-1.0,1.0))-punch.x*rad;
    const double yaw=std::atan2(2*(w*y+x*z),1-2*(x*x+y*y))+punch.y*rad;
    return Vec3{float(std::sin(yaw)*std::cos(pitch)),float(-std::sin(pitch)),
                float(std::cos(yaw)*std::cos(pitch))};
}
bool FireComponentReady(const Frame& f,std::uint64_t now,std::uint64_t max_age){
    if(!f.valid||!f.ballistic||!f.local_pawn_id||!f.local_weapon_id||
       f.ballistic->world_id!=f.world_id||f.ballistic->game_id!=f.game_id||
       f.ballistic->pawn_id!=f.local_pawn_id||f.ballistic->weapon_id!=f.local_weapon_id||
       !f.ballistic->component_id||f.ballistic->timestamp_ms!=f.timestamp_ms||now<f.timestamp_ms||
       now-f.timestamp_ms>std::min<std::uint64_t>(50,max_age))return false;
    return true;
}
bool BallisticReady(const Frame& f,std::uint64_t now,std::uint64_t max_age){
    if(!FireComponentReady(f,now,max_age)||!f.ballistic->direction_valid)return false;
    const auto d=f.ballistic->direction;
    const double norm=double(d.x)*d.x+double(d.y)*d.y+double(d.z)*d.z;
    return std::isfinite(norm)&&std::abs(norm-1)<0.001;
}
std::optional<Vec2> AimReference(const Frame& f,const AimConfig& a,std::uint64_t now){
    if(!std::isfinite(f.width)||!std::isfinite(f.height)||f.width<=0||f.height<=0)return {};
    if(!a.ballistic_aim)return Vec2{f.width*0.5f,f.height*0.5f};
    if(!f.firing)return {};
    if(!*f.firing)return Vec2{f.width*0.5f,f.height*0.5f};
    if(!BallisticReady(f,now,a.max_frame_age_ms))return {};
    const auto d=f.ballistic->direction;const auto& m=f.view_projection.v;
    // A direction has homogeneous w=0: camera translation must not shift it.
    const double x=double(m[0])*d.x+double(m[1])*d.y+double(m[2])*d.z;
    const double y=double(m[4])*d.x+double(m[5])*d.y+double(m[6])*d.z;
    const double w=double(m[12])*d.x+double(m[13])*d.y+double(m[14])*d.z;
    if(!std::isfinite(w)||w<=0.0001)return {};
    Vec2 p{float((x/w+1)*f.width*0.5),float((1-y/w)*f.height*0.5)};
    if(!std::isfinite(p.x)||!std::isfinite(p.y)||p.x<0||p.x>f.width||p.y<0||p.y>f.height)return {};
    return p;
}
}
