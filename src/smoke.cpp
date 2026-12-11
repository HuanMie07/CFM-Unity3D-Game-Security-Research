#include "cfm/smoke.hpp"
#include <algorithm>
#include <cmath>
namespace cfm {
namespace {
bool Finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
bool Valid(const SmokeVolume& v){return Finite(v.center)&&std::isfinite(v.radius)&&v.radius>0&&v.radius<=1000;}
}
bool SmokeReady(const Frame& f,std::uint64_t now,std::uint64_t max_age){
    if(!f.valid||!f.smoke||f.smoke->world_id!=f.world_id||f.smoke->game_id!=f.game_id||
       f.smoke->timestamp_ms!=f.timestamp_ms||now<f.smoke->timestamp_ms||
       now-f.smoke->timestamp_ms>std::min<std::uint64_t>(max_age,150)||f.smoke->volumes.size()>256)return false;
    return std::all_of(f.smoke->volumes.begin(),f.smoke->volumes.end(),Valid);
}
bool SmokeOccludes(const SmokeSnapshot& smoke,Vec3 eye,Vec3 target){
    if(!Finite(eye)||!Finite(target))return true;
    const double dx=double(target.x)-eye.x,dy=double(target.y)-eye.y,dz=double(target.z)-eye.z;
    const double length=dx*dx+dy*dy+dz*dz;
    for(const auto& v:smoke.volumes){
        if(!Valid(v))return true;
        const double x=double(v.center.x)-eye.x,y=double(v.center.y)-eye.y,z=double(v.center.z)-eye.z;
        const double t=length>0?std::clamp((x*dx+y*dy+z*dz)/length,0.0,1.0):0;
        const double ex=x-t*dx,ey=y-t*dy,ez=z-t*dz;
        if(ex*ex+ey*ey+ez*ez<=double(v.radius)*v.radius)return true;
    }
    return false;
}
}
