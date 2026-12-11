#include "cfm/core.hpp"
#include "cfm/smoke.hpp"
#include "cfm/ballistic.hpp"
#include "cfm/collision.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <utility>

namespace cfm {
namespace {
constexpr std::size_t Idx(Bone b) { return static_cast<std::size_t>(b); }
// Display convention over semantic joints, not a claim about Transform parents.
constexpr std::array<std::pair<Bone, Bone>, 18> edges{{
    // The user wants the short head-to-neck stroke hidden. Neck remains the
    // animated anchor for the clavicles, spine and head-ring placement.
    {Bone::Neck, Bone::Chest}, {Bone::Chest, Bone::Pelvis},
    // The live tree proves b_LeftClav/b_RightClav are children of b_Neck.
    // Do not connect the upper arms directly to the waist/spine.
    {Bone::Neck, Bone::LeftShoulder}, {Bone::LeftShoulder, Bone::LeftUpperArm},
    {Bone::LeftUpperArm, Bone::LeftForearm}, {Bone::LeftForearm, Bone::LeftHand},
    {Bone::Neck, Bone::RightShoulder}, {Bone::RightShoulder, Bone::RightUpperArm},
    {Bone::RightUpperArm, Bone::RightForearm}, {Bone::RightForearm, Bone::RightHand},
    {Bone::Pelvis, Bone::LeftThigh}, {Bone::LeftThigh, Bone::LeftCalf},
    {Bone::LeftCalf, Bone::LeftFoot}, {Bone::Pelvis, Bone::RightThigh},
    {Bone::RightThigh, Bone::RightCalf}, {Bone::RightCalf, Bone::RightFoot},
    {Bone::LeftFoot, Bone::LeftToes}, {Bone::RightFoot, Bone::RightToes}
}};
bool Finite(Vec2 p) { return std::isfinite(p.x) && std::isfinite(p.y); }
bool Viewport(float w, float h) {
    return std::isfinite(w) && std::isfinite(h) && w > 0 && h > 0;
}
bool InViewport(Vec2 p, float w, float h) {
    return Finite(p) && p.x >= 0 && p.y >= 0 && p.x <= w && p.y <= h;
}
float ScreenDistance(Vec2 a, Vec2 b) {
    return std::hypot(a.x-b.x,a.y-b.y);
}
std::optional<Vec2> ProjectJoint(const Frame& frame,const Actor& actor,Bone bone) {
    const auto& joint=actor.joints[Idx(bone)];
    if (!joint.valid) return {};
    return Project(frame.view_projection,joint.world,frame.width,frame.height);
}
HeadMarker MakeHeadMarker(Vec2 head,const std::optional<Vec2>& neck,
                          const std::optional<Vec2>& chest) {
    float radius=4.0f;
    if (neck) radius=ScreenDistance(head,*neck)*0.55f;
    else if (chest) radius=ScreenDistance(head,*chest)*0.22f;
    // Enlarge only the head ring; body joints retain their measured positions.
    radius=std::clamp(radius,3.0f,18.0f)*1.25f;
    Vec2 direction{0,-1};
    const auto& anchor=neck?neck:chest;
    if (anchor) {
        const float distance=ScreenDistance(head,*anchor);
        if (distance>0.001f)
            direction={(head.x-anchor->x)/distance,(head.y-anchor->y)/distance};
    }
    // b_Head is at the skull base. Both drawing and head targeting use the
    // ring centre beyond it, away from the neck and clear of the spine stroke.
    const float offset=radius+1.5f;
    return {{head.x+direction.x*offset,head.y+direction.y*offset},radius};
}
std::optional<Vec2> AimPoint(const Frame& frame,const Actor& actor,AimPart part) {
    switch (part) {
    case AimPart::Head: {
        const auto head=ProjectJoint(frame,actor,Bone::Head);
        if (!head) return {};
        return MakeHeadMarker(*head,ProjectJoint(frame,actor,Bone::Neck),
                              ProjectJoint(frame,actor,Bone::Chest)).center;
    }
    case AimPart::Chest: {
        // The verified tree has b_Spine -> b_Neck, with no separate chest
        // joint. b_Spine is the old low target: place the upper chest 65%
        // along the animated torso in world space, then project it once.
        const auto& spine=actor.joints[Idx(Bone::Chest)];
        const auto& neck=actor.joints[Idx(Bone::Neck)];
        if (!spine.valid || !neck.valid) return {};
        const Vec3 delta{neck.world.x-spine.world.x,neck.world.y-spine.world.y,
                         neck.world.z-spine.world.z};
        if (delta.x*delta.x+delta.y*delta.y+delta.z*delta.z<=0.00000001f) return {};
        constexpr float upper_chest=0.65f;
        const Vec3 chest{spine.world.x+delta.x*upper_chest,
                         spine.world.y+delta.y*upper_chest,
                         spine.world.z+delta.z*upper_chest};
        return Project(frame.view_projection,chest,frame.width,frame.height);
    }
    case AimPart::Abdomen:
        return ProjectJoint(frame,actor,Bone::Chest);
    case AimPart::Nearest:
        return {};
    }
    return {};
}
std::optional<Vec3> AimWorldPoint(const Frame& frame,const Actor& actor,AimPart part,Vec2 screen){
    if(part==AimPart::Nearest)return {};
    const auto& spine=actor.joints[Idx(Bone::Chest)];
    if(part==AimPart::Head){
        const auto& head=actor.joints[Idx(Bone::Head)];
        return head.valid?UnprojectAtDepth(frame.view_projection,screen,head.world,frame.width,frame.height):std::nullopt;
    }
    if(!spine.valid)return {};
    if(part==AimPart::Abdomen)return spine.world;
    const auto& neck=actor.joints[Idx(Bone::Neck)];if(!neck.valid)return {};
    return Vec3{spine.world.x+(neck.world.x-spine.world.x)*0.65f,
                spine.world.y+(neck.world.y-spine.world.y)*0.65f,
                spine.world.z+(neck.world.z-spine.world.z)*0.65f};
}
std::optional<Target> ActorTarget(const Frame& frame,const Actor& actor,const AimConfig& config,
                                const std::optional<Vec3>& eye,Vec2 reference){
    const bool nearest=config.part==AimPart::Nearest;
    std::optional<Target> best;
    const auto candidate=[&](Vec2 screen,const std::optional<Vec3>& world,const char* name,bool fallback)
        ->std::optional<Target>{
        if(!InViewport(screen,frame.width,frame.height))return {};
        const float distance=ScreenDistance(screen,reference);
        if(distance>config.radius_pixels)return {};
        // A farther point cannot win, so avoid an unnecessary PhysX query.
        if(best&&distance>=best->center_distance)return {};
        if(config.smoke_check&&(!world||!eye||SmokeOccludes(*frame.smoke,*eye,*world)))return {};
        if(config.cover_check&&(!world||!eye||frame.cover->model->raycast(*eye,*world).state!=Occlusion::Clear))return {};
        return Target{actor.id,screen,distance,world.value_or(Vec3{}),name,fallback};
    };
    const auto selected=AimPoint(frame,actor,config.part);
    if(selected){
        const auto target=candidate(*selected,AimWorldPoint(frame,actor,config.part,*selected),AimPartName(config.part),false);
        if(target)return target;
    }
    if(!config.cover_check&&!nearest)return {};
    const auto keep=[&](const std::optional<Target>& t){
        if(t&&(!best||t->center_distance<best->center_distance))best=t;
    };
    // Fixed parts retain priority. Nearest ranks every eligible body sample,
    // applying the same visibility filter only when cover checking is enabled.
    for(auto part:{AimPart::Head,AimPart::Chest,AimPart::Abdomen})if(part!=config.part){
        const auto point=AimPoint(frame,actor,part);
        if(point)keep(candidate(*point,AimWorldPoint(frame,actor,part,*point),AimPartName(part),!nearest));
    }
    static constexpr std::array<const char*,kBoneCount> names{{
        "head","neck","abdomen","pelvis","left-shoulder","left-upper-arm","left-elbow","left-hand",
        "right-shoulder","right-upper-arm","right-elbow","right-hand","left-thigh","left-knee","left-ankle",
        "right-thigh","right-knee","right-ankle","left-toes","right-toes"
    }};
    const auto world_candidate=[&](Vec3 p,const char* name){
        const auto projected=Project(frame.view_projection,p,frame.width,frame.height);
        if(projected)keep(candidate(*projected,p,name,!nearest));
    };
    for(std::size_t i=Idx(Bone::Pelvis);i<kBoneCount;++i)if(actor.joints[i].valid)
        world_candidate(actor.joints[i].world,names[i]);
    // A short exposed section can lie between two obstructed joints.
    for(const auto& edge:edges){
        const auto& a=actor.joints[Idx(edge.first)];const auto& b=actor.joints[Idx(edge.second)];
        if(!a.valid||!b.valid)continue;
        for(float t:{0.25f,0.5f,0.75f})
            world_candidate({a.world.x+(b.world.x-a.world.x)*t,a.world.y+(b.world.y-a.world.y)*t,
                             a.world.z+(b.world.z-a.world.z)*t},names[Idx(edge.second)]);
    }
    return best;
}
bool DrawActor(const Frame& frame,const Actor& actor,const DrawConfig& config) {
    return !IsLocalActor(frame,actor) && actor.alive && (actor.enemy || config.free_for_all);
}
std::optional<Rect> BodyBox(const Frame& frame,const Actor& actor) {
    if (!actor.drawing_root) return {};
    // Fixed standing-size envelope in this game's world units, not metres
    // inferred from a real-world human. The previous 1.9-unit box appeared
    // roughly twice the model height in the live screenshot. Never fit it to animated
    // head/hand/foot extrema: crouching and walking must not resize it.
    constexpr float height_world=0.95f, width_to_height=0.5f;
    const auto root=*actor.drawing_root;
    const auto ground=Project(frame.view_projection,root,frame.width,frame.height);
    if (!ground) return {};
    const auto& m=frame.view_projection.v;
    const double depth=double(m[12])*root.x+double(m[13])*root.y+
                       double(m[14])*root.z+m[15];
    // The vertical projection-row norm is the focal scale in world units.
    // Using it rather than head-to-foot screen distance also keeps the box
    // upright and nonzero when looking steeply down/up or rolling the camera.
    const double focal=std::hypot(double(m[4]),double(m[5]),double(m[6]));
    if (!std::isfinite(depth)||depth<=0.0001||!std::isfinite(focal)||focal<=0) return {};
    const float height=static_cast<float>(height_world*focal*frame.height*0.5/depth);
    const float width=height*width_to_height;
    if (!std::isfinite(height)||height<=1||width<=1) return {};
    // Pin the bottom centre to the projected root itself. Projecting an
    // elevated 3-D centre and then subtracting billboard half-height causes
    // a separate bottom/centre drift when the view pitches or the depth varies.
    const Rect bounds{{ground->x-width*0.5f,ground->y-height},
                      {ground->x+width*0.5f,ground->y}};
    if (!Finite(bounds.min)||!Finite(bounds.max)||bounds.min.x>frame.width||
        bounds.min.y>frame.height||bounds.max.x<0||bounds.max.y<0) return {};
    // Keep the full rectangle: the renderer clips it to the viewport without
    // changing its proportions or the labels' distance-dependent font size.
    return bounds;
}
}

const char* FactionSelectionName(FactionSelection selection) {
    switch (selection) {
    case FactionSelection::Opposite: return "opposite";
    case FactionSelection::Defender: return "defender";
    case FactionSelection::Infiltrator: return "infiltrator";
    }
    return "unknown";
}

std::int32_t FactionCamp(FactionSelection selection) {
    switch (selection) {
    case FactionSelection::Defender: return 1;
    case FactionSelection::Infiltrator: return 2;
    case FactionSelection::Opposite: break;
    }
    return 0;
}

AimWeaponProfile AimConfig::ProfileFor(WeaponType type) noexcept {
    switch (type) {
    case WeaponType::Sidearm: return AimWeaponProfile::Sidearm;
    case WeaponType::Melee: return AimWeaponProfile::Melee;
    case WeaponType::Main:
    case WeaponType::None:
    case WeaponType::Throwable:
    case WeaponType::Special:
    case WeaponType::Tactical:
        return AimWeaponProfile::Main;
    }
    return AimWeaponProfile::Main;
}

const char* AimConfig::WeaponProfileName(AimWeaponProfile profile) noexcept {
    switch (profile) {
    case AimWeaponProfile::Main: return "main";
    case AimWeaponProfile::Sidearm: return "sidearm";
    case AimWeaponProfile::Melee: return "melee";
    }
    return "main";
}

const char* AimWeaponProfileName(AimWeaponProfile profile) {
    return AimConfig::WeaponProfileName(profile);
}

AimWeaponConfig AimConfig::WeaponProfile(AimWeaponProfile profile) const {
    const auto index=static_cast<std::size_t>(profile);
    if (weapon_profiles_initialized && index<weapon_profiles.size())
        return weapon_profiles[index];
    return {part,trigger,priority,cover_check,smoke_check,ballistic_aim,curve_aim,
            radius_pixels,max_distance,max_frame_age_ms,gyro};
}

AimWeaponConfig& AimConfig::EditWeaponProfile(AimWeaponProfile profile) {
    InitializeWeaponProfiles();
    auto index=static_cast<std::size_t>(profile);
    if(index>=weapon_profiles.size())index=static_cast<std::size_t>(AimWeaponProfile::Main);
    return weapon_profiles[index];
}

void AimConfig::InitializeWeaponProfiles() {
    if (weapon_profiles_initialized) return;
    const AimWeaponConfig legacy{part,trigger,priority,cover_check,smoke_check,
        ballistic_aim,curve_aim,radius_pixels,max_distance,max_frame_age_ms,gyro};
    weapon_profiles.fill(legacy);
    weapon_profiles_initialized=true;
}

void AimConfig::SyncLegacyFromMainProfile() {
    const auto p=WeaponProfile(AimWeaponProfile::Main);
    part=p.part;
    trigger=p.trigger;
    priority=p.priority;
    cover_check=p.cover_check;
    smoke_check=p.smoke_check;
    ballistic_aim=p.ballistic_aim;
    curve_aim=p.curve_aim;
    radius_pixels=p.radius_pixels;
    max_distance=p.max_distance;
    max_frame_age_ms=p.max_frame_age_ms;
    gyro=p.gyro;
}

AimConfig AimConfig::ForWeapon(std::optional<WeaponType> type) const {
    AimConfig out=*this;
    // A missing/unknown weapon read is treated as the primary profile. This
    // keeps a transient inventory read from silently switching back to stale
    // legacy fields while the new per-weapon settings are active.
    const auto profile=WeaponProfile(type?ProfileFor(*type):AimWeaponProfile::Main);
    out.part=profile.part;
    out.trigger=profile.trigger;
    out.priority=profile.priority;
    out.cover_check=profile.cover_check;
    out.smoke_check=profile.smoke_check;
    out.ballistic_aim=profile.ballistic_aim;
    out.curve_aim=profile.curve_aim;
    out.radius_pixels=profile.radius_pixels;
    out.max_distance=profile.max_distance;
    out.max_frame_age_ms=profile.max_frame_age_ms;
    out.gyro=profile.gyro;
    return out;
}

bool ActorMatchesFaction(const Actor& actor, std::int32_t local_camp,
                         bool free_for_all, FactionSelection selection,
                         bool provider_enemy) {
    if (free_for_all) return actor.alive;
    switch (selection) {
    case FactionSelection::Defender:
        return actor.alive && actor.camp == 1;
    case FactionSelection::Infiltrator:
        return actor.alive && actor.camp == 2;
    case FactionSelection::Opposite:
        if (local_camp > 0 && local_camp <= 6 && local_camp != 3) {
            return actor.alive && actor.camp > 0 && actor.camp <= 6 &&
                   actor.camp != 3 && actor.camp != local_camp;
        }
        return actor.alive && provider_enemy;
    }
    return false;
}

std::optional<Vec2> Project(const Matrix4& matrix, Vec3 p, float width, float height) {
    if (!Viewport(width, height) || !std::isfinite(p.x) || !std::isfinite(p.y) ||
        !std::isfinite(p.z)) return {};
    const auto& m = matrix.v;
    const float x = m[0]*p.x + m[1]*p.y + m[2]*p.z + m[3];
    const float y = m[4]*p.x + m[5]*p.y + m[6]*p.z + m[7];
    const float z = m[8]*p.x + m[9]*p.y + m[10]*p.z + m[11];
    const float w = m[12]*p.x + m[13]*p.y + m[14]*p.z + m[15];
    // OpenGL clip depth [-w,+w], including the near/far planes.
    if (!std::isfinite(w) || !std::isfinite(z) || w <= 0.0001f || z < -w || z > w)
        return {};
    Vec2 out{(x/w + 1)*width*0.5f, (1-y/w)*height*0.5f};
    return Finite(out) ? std::optional<Vec2>(out) : std::nullopt;
}

bool ClipSegment(Segment& s, float width, float height) {
    if (!Viewport(width, height) || !Finite(s.from) || !Finite(s.to)) return false;
    const double dx = static_cast<double>(s.to.x)-s.from.x;
    const double dy = static_cast<double>(s.to.y)-s.from.y;
    double lo = 0, hi = 1;
    const std::array<double,4> p{{-dx, dx, -dy, dy}};
    const std::array<double,4> q{{s.from.x, width-s.from.x, s.from.y, height-s.from.y}};
    for (std::size_t i=0; i<4; ++i) {
        if (std::abs(p[i]) < 1e-12) { if (q[i]<0) return false; continue; }
        const double r=q[i]/p[i];
        if (p[i]<0) lo=std::max(lo,r); else hi=std::min(hi,r);
        if (lo>hi) return false;
    }
    const Vec2 origin=s.from;
    s.from={static_cast<float>(origin.x+lo*dx),static_cast<float>(origin.y+lo*dy)};
    s.to={static_cast<float>(origin.x+hi*dx),static_cast<float>(origin.y+hi*dy)};
    return true;
}

Drawing BuildDrawing(const Frame& frame, const DrawConfig& config) {
    Drawing result;
    if (!frame.valid || !Viewport(frame.width, frame.height)) return result;
    for (const auto& actor: frame.actors) {
        if (!DrawActor(frame,actor,config)) continue;
        std::array<std::optional<Vec2>,kBoneCount> points;
        for (std::size_t i=0;i<kBoneCount;++i) {
            // Project every joint with this frame's camera. Smoothing screen
            // coordinates delays camera motion and bends a rigid skeleton;
            // stale screen points also survive after an actor goes behind us.
            if (actor.joints[i].valid)
                points[i]=Project(frame.view_projection,actor.joints[i].world,
                                  frame.width,frame.height);
        }
        const auto& head=points[Idx(Bone::Head)];
        std::optional<HeadMarker> marker;
        if (head) marker=MakeHeadMarker(*head,points[Idx(Bone::Neck)],points[Idx(Bone::Chest)]);
        if (config.skeleton) for (const auto& edge: edges) {
            const auto& a=points[Idx(edge.first)]; const auto& b=points[Idx(edge.second)];
            if (!a || !b) continue;
            Segment line{*a,*b};
            if (ClipSegment(line,frame.width,frame.height)) result.skeleton.push_back(line);
        }
        const auto count=std::count_if(points.begin(),points.end(),[](const auto& p){return p.has_value();});
        const auto body_box=count>=3?BodyBox(frame,actor):std::nullopt;
        if (body_box) {
            const Rect& bounds=*body_box;
            if (config.boxes) result.boxes.push_back(bounds);
            const float bar_width=std::clamp(std::min(frame.width,frame.height)/360.0f,3.0f,6.0f);
            const auto add_bar=[&](const std::optional<Vital>& vital,BarKind kind,bool enabled) {
                if (!enabled || !vital || !std::isfinite(vital->current) ||
                    !std::isfinite(vital->maximum) || vital->current<0 || vital->maximum<=0) return;
                const float x=kind==BarKind::Armor?bounds.min.x-2-bar_width:bounds.max.x+2;
                result.bars.push_back({{{x,bounds.min.y},{x+bar_width,bounds.max.y}},
                    std::clamp(vital->current/vital->maximum,0.0f,1.0f),kind});
            };
            add_bar(actor.health,BarKind::Health,config.health);
            add_bar(actor.armor,BarKind::Armor,config.armor);
            const float center_x=(bounds.min.x+bounds.max.x)*0.5f;
            // Use the full projected body height, before viewport clipping.
            // A smooth upper bound keeps nearby text small while still
            // shrinking it as the actor recedes or the camera zooms out.
            const float unit=std::clamp(std::min(frame.width,frame.height)/1080.0f,0.8f,2.0f);
            const float projected_height=bounds.max.y-bounds.min.y;
            const float label_size=std::clamp(14*unit*projected_height/(projected_height+100*unit),
                                              std::max(8.0f,5*unit),14*unit);
            if (config.names && !actor.name.empty())
                result.labels.push_back({{center_x,bounds.min.y-4},actor.name,LabelPlacement::Above,label_size});
            if (config.distances && std::isfinite(actor.distance) && actor.distance>=0) {
                char text[32]; std::snprintf(text,sizeof(text),"%.1f m",actor.distance);
                result.labels.push_back({{center_x,bounds.max.y+4},text,LabelPlacement::Below,label_size});
            }
        }
        if (config.top_lines && marker) {
            const Vec2 origin{frame.width*0.5f,0};
            const float distance=ScreenDistance(origin,marker->center);
            if (distance>marker->radius) {
                const float ratio=(marker->radius+1.0f)/distance;
                Segment line{origin,{marker->center.x+(origin.x-marker->center.x)*ratio,
                                     marker->center.y+(origin.y-marker->center.y)*ratio}};
                if (ClipSegment(line,frame.width,frame.height)) result.top_lines.push_back(line);
            }
        }
        if (config.skeleton && marker) result.head_markers.push_back(*marker);
    }
    return result;
}

std::size_t CountDrawActors(const Frame& frame,const DrawConfig& config) {
    return static_cast<std::size_t>(std::count_if(frame.actors.begin(),frame.actors.end(),
        [&](const Actor& actor){return DrawActor(frame,actor,config);}));
}

bool AimTriggered(const Frame& frame,AimTrigger trigger) {
    if (frame.weapon_type!=WeaponType::Main && frame.weapon_type!=WeaponType::Sidearm)
        return false;
    switch (trigger) {
    case AimTrigger::Always: return true;
    case AimTrigger::Fire: return frame.firing.value_or(false);
    case AimTrigger::Scope: return frame.scoped.value_or(false);
    case AimTrigger::ScopeOrFire:
        return frame.firing.value_or(false)||frame.scoped.value_or(false);
    }
    return false;
}
const char* AimPartName(AimPart part) {
    switch (part) {
    case AimPart::Head: return "head";
    case AimPart::Chest: return "chest";
    case AimPart::Abdomen: return "abdomen";
    case AimPart::Nearest: return "nearest";
    }
    return "unknown";
}
const char* AimTriggerName(AimTrigger trigger) {
    switch (trigger) {
    case AimTrigger::Always: return "always";
    case AimTrigger::Fire: return "fire";
    case AimTrigger::Scope: return "scope";
    case AimTrigger::ScopeOrFire: return "scope-or-fire";
    }
    return "unknown";
}
const char* AimPriorityName(AimPriority priority) {
    switch (priority) {
    case AimPriority::Crosshair: return "crosshair";
    case AimPriority::Distance: return "distance";
    }
    return "unknown";
}
const char* TrackingTriggerName(TrackingTrigger trigger) noexcept {
    switch (trigger) {
    case TrackingTrigger::CpuHardwareBreakpoint: return "cpu-hardware-breakpoint";
    case TrackingTrigger::FirePulse: return "fire-pulse";
    }
    return "unknown";
}
std::optional<Target> SelectTarget(const Frame& frame, const AimConfig& config,std::uint64_t now) {
    if (!frame.valid || !Viewport(frame.width,frame.height) ||
        !std::isfinite(config.radius_pixels) || config.radius_pixels<=0 ||
        !std::isfinite(config.max_distance) || config.max_distance<=0) return {};
    const auto reference=AimReference(frame,config,now?now:frame.timestamp_ms);
    if(!reference)return {};
    std::optional<Vec3> eye;
    if(config.cover_check){
        if(!frame.cover||!frame.cover->fresh(frame.world_id,frame.game_id,frame.physics_scene,
                                           now?now:frame.timestamp_ms))return {};
    }
    if(config.smoke_check&&!SmokeReady(frame,now?now:frame.timestamp_ms,config.max_frame_age_ms))return {};
    if(config.cover_check||config.smoke_check){eye=CameraOrigin(frame.view_projection);if(!eye)return {};}
    std::optional<Target> best;
    float best_distance=0;
    for (const auto& actor: frame.actors) {
        if (IsLocalActor(frame,actor) || !actor.alive || !actor.enemy || !actor.id || !std::isfinite(actor.distance) ||
            actor.distance<0 || actor.distance>config.max_distance) continue;
        if(actor.network_id){
            const auto time=now?now:frame.timestamp_ms;
            if(!actor.coordinate_timestamp_ms||time<actor.coordinate_timestamp_ms||
               time-actor.coordinate_timestamp_ms>std::min<std::uint64_t>(config.max_frame_age_ms,150))continue;
        }
        const auto target=ActorTarget(frame,actor,config,eye,*reference);
        if(!target)continue;
        const float distance=target->center_distance;
        // The same viewport, radius, life, team, joint and range filters apply
        // to both priorities. Break equal world distances by crosshair error,
        // then actor ID, so actor-list order never decides the result.
        const bool better_crosshair=!best||distance<best->center_distance||
            (distance==best->center_distance&&actor.id<best->id);
        const bool better_distance=!best||actor.distance<best_distance||
            (actor.distance==best_distance&&better_crosshair);
        if (config.priority==AimPriority::Distance?better_distance:better_crosshair) {
            best=target;best_distance=actor.distance;
        }
    }
    return best;
}

AimController::AimController(Writer writer):writer_(std::move(writer)),
    curve_random_(static_cast<std::minstd_rand::result_type>(
        std::chrono::steady_clock::now().time_since_epoch().count())) {}
AimController::~AimController() { stop(); }
GyroOutput AimController::curve_output(GyroOutput output,const Frame& frame,
                                     const AimConfig& config,std::uint64_t now) {
    curve_angle_=0;
    if(!config.curve_aim){curve_.reset();return output;}
    const float distance=target_->center_distance;
    const std::array<std::uint64_t,5> identity{frame.world_id,frame.game_id,
        frame.local_pawn_id,frame.local_weapon_id,target_->id};
    const auto weapon=frame.weapon_type.value_or(WeaponType::None);
    const bool ballistic=config.ballistic_aim&&frame.firing.value_or(false);
    // A settled lock stays straight inside a wider re-arm radius. Small
    // target motion must not restart random bends around the aim point.
    if(!curve_ || curve_->identity!=identity || curve_->weapon_type!=weapon ||
       curve_->part!=config.part || curve_->ballistic_active!=ballistic ||
       curve_->width!=frame.width || curve_->height!=frame.height ||
       now<curve_->last_update_ms || now-curve_->last_update_ms>config.max_frame_age_ms ||
       (curve_->progress==1 && distance>64)) {
        const auto unit=[&](){return std::generate_canonical<float,24>(curve_random_);};
        const float sign=unit()<0.5f?-1.0f:1.0f;
        curve_=CurveState{identity,weapon,config.part,ballistic,frame.width,frame.height,now,
            std::max(distance,4.0f),0,
            {sign*(0.22f+0.18f*unit()),(2*unit()-1)*0.60f,(2*unit()-1)*0.42f}};
    }
    auto& curve=*curve_;
    curve.last_update_ms=now;
    curve.progress=distance<=4?1:std::max(curve.progress,
        std::clamp(1-distance/curve.start_distance,0.0f,1.0f));
    const float t=curve.progress,u=1-t;
    // Cubic Bezier steering angle with an exact zero endpoint. The three
    // controls are sampled only on acquisition, not on each render frame.
    const float bend=u*u*u*curve.bends[0]+3*u*u*t*curve.bends[1]+3*u*t*t*curve.bends[2];
    const float near=std::clamp((distance-4)/28,0.0f,1.0f);
    curve_angle_=bend*near*near*(3-2*near);
    if(curve_angle_==0)return output;
    const float c=std::cos(curve_angle_),s=std::sin(curve_angle_);
    // Orientation mappings are orthogonal, so this remains a bounded turn
    // toward the target for every axis/rotation setting. The extra cosine
    // keeps the existing speed cap and does not increase loop gain.
    const float x=output.x,y=output.y;
    output.x=(x*c-y*s)*c;
    output.y=(x*s+y*c)*c;
    output.valid=std::isfinite(output.x)&&std::isfinite(output.y);
    return output;
}
bool AimController::stop() {
    target_.reset();
    curve_.reset();curve_angle_=0;
    if (!active_) return true;
    if (!writer_ || !writer_(0,0,false)) return false;
    active_=false; return true;
}
bool AimController::update(const Frame& frame,const AimConfig& config,std::uint64_t now) {
    if (!config.enabled || !frame.valid || !AimTriggered(frame,config.trigger) || now<frame.timestamp_ms ||
        now-frame.timestamp_ms>config.max_frame_age_ms ||
        !std::isfinite(frame.horizontal_fov) || frame.horizontal_fov<=10 ||
        frame.horizontal_fov>=180) return stop();
    const bool pulse_only=frame.fire_pulse &&
        (config.trigger==AimTrigger::Fire ||
         (config.trigger==AimTrigger::ScopeOrFire && !frame.scoped.value_or(false)));
    if (pulse_only && (frame.fire_pulse==consumed_fire_pulse_ || now-frame.timestamp_ms>50))
        return stop();
    target_=SelectTarget(frame,config,now);
    if (!target_) return stop();
    const auto reference=AimReference(frame,config,now);
    if(!reference)return stop();
    auto output=ProjectedReferenceToGyro(target_->screen.x,target_->screen.y,reference->x,reference->y,
        frame.width,frame.height,frame.horizontal_fov,config.gyro);
    if (!output.valid) return stop();
    output=curve_output(output,frame,config,now);
    if (!output.valid) return stop();
    // A failed syscall may have partially taken effect. Always attempt a stop.
    active_=true;
    if (frame.fire_pulse) consumed_fire_pulse_=frame.fire_pulse;
    if (!writer_ || !writer_(output.x,output.y,true)) { stop(); return false; }
    return true;
}

Frame DemoFrame(float width,float height,std::uint64_t now) {
    Frame frame; frame.width=width; frame.height=height; frame.timestamp_ms=now;
    frame.valid=true; frame.horizontal_fov=90;
    frame.weapon_type=WeaponType::Main;
    frame.view_projection.v={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const float motion=0.04f*std::sin(static_cast<float>(now%10000)/1000);
    for (int n=0;n<2;++n) {
        Actor a; a.id=static_cast<std::uint64_t>(n+1); a.alive=true; a.enemy=true; a.distance=20+n*15;
        a.health=Vital{n?65.0f:100.0f,100}; a.armor=Vital{n?25.0f:80.0f,100};
        a.name=n?"训练目标 B":"训练目标 A";
        const float x=(n?0.35f:-0.18f)+motion;
        a.drawing_root=Vec3{x,-0.56f,0};
        const std::array<Vec3,kBoneCount> joints{{
            {x,0.42f,0},{x,0.33f,0},{x,0.20f,0},{x,-0.12f,0},
            {x-0.07f,0.30f,0},{x-0.08f,0.27f,0},{x-0.12f,0.10f,0},{x-0.10f,-0.02f,0},
            {x+0.07f,0.30f,0},{x+0.08f,0.27f,0},{x+0.12f,0.10f,0},{x+0.10f,-0.02f,0},
            {x-0.05f,-0.17f,0},{x-0.065f,-0.35f,0},{x-0.075f,-0.54f,0},
            {x+0.05f,-0.17f,0},{x+0.065f,-0.35f,0},{x+0.075f,-0.54f,0},
            {x-0.11f,-0.56f,0},{x+0.11f,-0.56f,0}
        }};
        for (std::size_t i=0;i<kBoneCount;++i) a.joints[i]={joints[i],true};
        frame.actors.push_back(a);
    }
    return frame;
}
} // namespace cfm
