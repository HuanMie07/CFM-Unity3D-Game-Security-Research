#include "cfm/core.hpp"
#include "cfm/reader.hpp"
#include "cfm/sdk_offsets.hpp"
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

namespace {
void Check(bool value,const char* name) { if (!value) throw std::runtime_error(name); }
bool Near(float a,float b) { return std::abs(a-b)<0.001f; }
void WeaponProfiles() {
    using namespace cfm;
    AimConfig aim;
    aim.part=AimPart::Chest;
    aim.trigger=AimTrigger::Fire;
    aim.priority=AimPriority::Distance;
    aim.radius_pixels=111;
    aim.curve_aim=true;
    aim.InitializeWeaponProfiles();
    auto& main=aim.EditWeaponProfile(AimWeaponProfile::Main);
    auto& sidearm=aim.EditWeaponProfile(AimWeaponProfile::Sidearm);
    auto& melee=aim.EditWeaponProfile(AimWeaponProfile::Melee);
    main.part=AimPart::Head;main.trigger=AimTrigger::Always;main.radius_pixels=100;
    sidearm.part=AimPart::Chest;sidearm.trigger=AimTrigger::Fire;sidearm.radius_pixels=200;
    melee.part=AimPart::Nearest;melee.trigger=AimTrigger::Scope;melee.radius_pixels=300;
    sidearm.gyro.sensitivity=222;melee.gyro.multiplier=2.5f;
    sidearm.curve_aim=false;
    Check(AimConfig::ProfileFor(WeaponType::Main)==AimWeaponProfile::Main&&
          AimConfig::ProfileFor(WeaponType::Sidearm)==AimWeaponProfile::Sidearm&&
          AimConfig::ProfileFor(WeaponType::Melee)==AimWeaponProfile::Melee&&
          AimConfig::ProfileFor(WeaponType::Throwable)==AimWeaponProfile::Main,
          "weapon families map to the documented profiles");
    const auto main_config=aim.ForWeapon(WeaponType::Main);
    const auto sidearm_config=aim.ForWeapon(WeaponType::Sidearm);
    const auto melee_config=aim.ForWeapon(WeaponType::Melee);
    Check(main_config.curve_aim&&!sidearm_config.curve_aim&&melee_config.curve_aim,
          "curve aim follows the independent weapon profile");
    main.curve_aim=false;
    Check(main_config.part==AimPart::Head&&main_config.trigger==AimTrigger::Always&&
          main_config.radius_pixels==100,"main profile is selected independently");
    Check(sidearm_config.part==AimPart::Chest&&sidearm_config.trigger==AimTrigger::Fire&&
          sidearm_config.radius_pixels==200&&sidearm_config.gyro.sensitivity==222,
          "sidearm profile is selected independently");
    Check(melee_config.part==AimPart::Nearest&&melee_config.trigger==AimTrigger::Scope&&
          melee_config.radius_pixels==300&&Near(melee_config.gyro.multiplier,2.5f),
          "melee profile is selected independently");
    aim.SyncLegacyFromMainProfile();
    Check(!aim.curve_aim,"legacy curve setting mirrors main profile");
    Check(aim.part==AimPart::Head&&aim.trigger==AimTrigger::Always&&aim.radius_pixels==100,
          "legacy aim fields mirror the main profile");
    AimConfig legacy;legacy.radius_pixels=321;legacy.part=AimPart::Abdomen;
    legacy.curve_aim=true;
    Check(legacy.ForWeapon(WeaponType::Sidearm).curve_aim,"legacy curve setting is inherited");
    Check(legacy.ForWeapon(WeaponType::Sidearm).radius_pixels==321&&
          legacy.ForWeapon(WeaponType::Melee).part==AimPart::Abdomen&&
          legacy.ForWeapon(std::nullopt).radius_pixels==321,
          "legacy configs fall back to one profile until initialized");
}
void FixedBodyBoxes() {
    using namespace cfm;
    auto frame=DemoFrame(1000,600,100);frame.actors.resize(1);
    frame.view_projection.v={1.2f,0,0,0,0,2,0,0,0,0,1,-0.2f,0,0,1,0};
    auto& actor=frame.actors[0];const float demo_x=actor.drawing_root->x;
    for(auto& joint:actor.joints)
        joint.world={(joint.world.x-demo_x)*2,(joint.world.y+0.56f)*0.9f,10};
    actor.drawing_root=Vec3{0,0,10};
    const auto width=[](const Rect& r){return r.max.x-r.min.x;};
    const auto height=[](const Rect& r){return r.max.y-r.min.y;};
    const auto same=[](const Rect& a,const Rect& b){
        return Near(a.min.x,b.min.x)&&Near(a.min.y,b.min.y)&&
               Near(a.max.x,b.max.x)&&Near(a.max.y,b.max.y);
    };
    const auto original=BuildDrawing(frame,{});
    Check(original.boxes.size()==1&&Near(width(original.boxes[0]),28.5f)&&
          Near(height(original.boxes[0]),57),"fixed box uses calibrated game-world scale and focal depth");
    Check(Near(original.boxes[0].max.y,300),"fixed box ground edge anchors to the root");
    for(int pose=0;pose<4;++pose){
        auto changed=frame;auto& joints=changed.actors[0].joints;
        if(pose==0)joints[static_cast<std::size_t>(Bone::LeftHand)].world={-3,2.3f,10};
        if(pose==1)for(auto& joint:joints)joint.world.y*=0.45f; // crouch
        if(pose==2){
            joints[static_cast<std::size_t>(Bone::LeftFoot)].world.x-=1;
            joints[static_cast<std::size_t>(Bone::RightFoot)].world.y+=0.5f;
        }
        if(pose==3){
            joints[static_cast<std::size_t>(Bone::LeftToes)].valid=false;
            joints[static_cast<std::size_t>(Bone::RightHand)].valid=false;
        }
        const auto drawing=BuildDrawing(changed,{});
        Check(drawing.boxes.size()==1&&same(drawing.boxes[0],original.boxes[0]),
              "limb motion crouching and partial poses cannot reshape box");
        Check(same(drawing.bars[0].bounds,original.bars[0].bounds)&&
              Near(drawing.labels[0].anchor.y,original.labels[0].anchor.y)&&
              Near(drawing.labels[0].size_pixels,original.labels[0].size_pixels),
              "health bars and labels share the fixed box, not animated bounds");
    }
    auto moved=frame;moved.actors[0].drawing_root->x+=1;
    for(auto& joint:moved.actors[0].joints)joint.world.x+=1;
    auto drawing=BuildDrawing(moved,{});
    Check(drawing.boxes.size()==1&&Near(drawing.boxes[0].min.x-original.boxes[0].min.x,60)&&
          Near(width(drawing.boxes[0]),28.5f)&&Near(height(drawing.boxes[0]),57),
          "sideways root movement translates without resizing or screen smoothing");
    auto far=frame;far.actors[0].drawing_root->z+=10;
    for(auto& joint:far.actors[0].joints)joint.world.z+=10;
    drawing=BuildDrawing(far,{});
    Check(drawing.boxes.size()==1&&Near(width(drawing.boxes[0]),14.25f)&&
          Near(height(drawing.boxes[0]),28.5f),"double camera depth halves both fixed-box dimensions");
    auto zoom=frame;zoom.view_projection.v[0]*=2;zoom.view_projection.v[5]*=2;
    drawing=BuildDrawing(zoom,{});
    Check(drawing.boxes.size()==1&&Near(width(drawing.boxes[0]),57)&&
          Near(height(drawing.boxes[0]),114),"FOV changes scale the fixed box normally");
    auto large=frame;large.width*=2;large.height*=2;
    drawing=BuildDrawing(large,{});
    Check(drawing.boxes.size()==1&&Near(width(drawing.boxes[0]),57)&&
          Near(height(drawing.boxes[0]),114),"resolution scales geometry without device constants");
    auto normalized=frame;for(auto& value:normalized.view_projection.v)value*=2;
    Check(same(BuildDrawing(normalized,{}).boxes[0],original.boxes[0]),
          "homogeneous matrix normalization does not change box size");
    auto edge=frame;edge.view_projection.v[3]=9.9f;
    drawing=BuildDrawing(edge,{});
    Check(drawing.boxes.size()==1&&drawing.boxes[0].max.x>frame.width&&
          Near(width(drawing.boxes[0]),28.5f)&&Near(height(drawing.boxes[0]),57),
          "viewport clipping does not squeeze or reshape the rectangle");
    auto down=frame;
    down.view_projection.v={1.2f,0,0,0,0,0,-2,20,0,-1,0,9.8f,0,-1,0,10};
    drawing=BuildDrawing(down,{});
    Check(drawing.boxes.size()==1&&height(drawing.boxes[0])>1&&
          Near(width(drawing.boxes[0])/height(drawing.boxes[0]),0.5f),
          "top-down views retain upright proportions instead of collapsing projected head/feet");
    const auto down_root=Project(down.view_projection,*down.actors[0].drawing_root,down.width,down.height);
    Check(down_root&&Near(drawing.boxes[0].max.y,down_root->y)&&
          Near((drawing.boxes[0].min.x+drawing.boxes[0].max.x)*0.5f,down_root->x),
          "pitched view pins the rectangle bottom centre to the actual root projection");
    auto pitched=frame;
    constexpr float cosine=0.8660254f,sine=0.5f;
    pitched.view_projection.v={1.2f,0,0,0,0,2*cosine,2*sine,-10,0,-sine,cosine,-0.2f,0,-sine,cosine,0};
    drawing=BuildDrawing(pitched,{});
    const auto pitched_root=Project(pitched.view_projection,*pitched.actors[0].drawing_root,pitched.width,pitched.height);
    Check(drawing.boxes.size()==1&&pitched_root&&Near(drawing.boxes[0].max.y,pitched_root->y)&&
          Near(width(drawing.boxes[0])/height(drawing.boxes[0]),0.5f),
          "oblique view cannot introduce a half-height bottom offset");
    auto missing=frame;missing.actors[0].drawing_root.reset();
    drawing=BuildDrawing(missing,{});
    Check(drawing.boxes.empty()&&drawing.bars.empty()&&drawing.labels.empty()&&
          drawing.skeleton.size()==original.skeleton.size(),
          "missing root never falls back to animated or cached bounds; skeleton stays independent");
    missing=frame;missing.actors[0].joints={};
    Check(BuildDrawing(missing,{}).boxes.empty(),"rejected pose cannot leave a root-only box");
    missing=frame;missing.actors[0].drawing_root->x=NAN;
    Check(BuildDrawing(missing,{}).boxes.empty(),"nonfinite roots are rejected");
    missing=frame;missing.actors[0].drawing_root->z=-10;
    Check(BuildDrawing(missing,{}).boxes.empty(),"roots behind the camera never reuse old screen bounds");
    missing=frame;missing.view_projection.v[5]=0;
    Check(BuildDrawing(missing,{}).boxes.empty(),"degenerate focal scale is rejected");
    auto origin=frame;origin.view_projection.v[15]=10;
    origin.actors[0].drawing_root=Vec3{};
    for(auto& joint:origin.actors[0].joints)joint.world.z-=10;
    Check(BuildDrawing(origin,{}).boxes.size()==1,"world-origin root is valid, not a missing-value sentinel");
    AimConfig aim;aim.enabled=true;aim.radius_pixels=1000;
    const auto target=SelectTarget(frame,aim);Check(bool(target),"fixed box fixture has an aim target");
    missing=frame;missing.actors[0].drawing_root=Vec3{100,100,100};
    const auto unchanged=SelectTarget(missing,aim);
    Check(unchanged&&Near(unchanged->screen.x,target->screen.x)&&Near(unchanged->screen.y,target->screen.y),
          "visual body box cannot change the actual joint-based aim point");
}
void HeadAimAlignment() {
    using namespace cfm;
    AimConfig aim;aim.enabled=true;aim.radius_pixels=1000;
    for (float scale:{1.0f,4.0f}) for (int pose=0;pose<4;++pose) {
        auto frame=DemoFrame(1000,600,100);frame.actors.resize(1);
        frame.view_projection.v[15]=scale;
        auto& joints=frame.actors[0].joints;
        if (pose==1) joints[static_cast<std::size_t>(Bone::Neck)].world.x-=0.08f;
        if (pose>=2) joints[static_cast<std::size_t>(Bone::Neck)].valid=false;
        if (pose==3) joints[static_cast<std::size_t>(Bone::Chest)].valid=false;
        const auto drawing=BuildDrawing(frame,{});
        const auto target=SelectTarget(frame,aim);
        Check(target&&drawing.head_markers.size()==1,"head target exists for scaled and partial poses");
        const auto center=drawing.head_markers[0].center;
        Check(Near(target->screen.x,center.x)&&Near(target->screen.y,center.y),
              "head aim aligns with displayed hollow ring in every pose");
        DrawConfig hidden;hidden.skeleton=false;
        Check(BuildDrawing(frame,hidden).head_markers.empty()&&SelectTarget(frame,aim),
              "hiding skeleton does not disable head targeting");
        aim.part=AimPart::Abdomen;
        const auto abdomen=SelectTarget(frame,aim);
        if (pose==3) Check(!abdomen,"head marker fallback does not fabricate abdomen target");
        else {
            const auto projected=Project(frame.view_projection,
                joints[static_cast<std::size_t>(Bone::Chest)].world,1000,600);
            Check(abdomen&&projected&&Near(abdomen->screen.x,projected->x)&&Near(abdomen->screen.y,projected->y),
                  "abdomen targeting retains measured lower spine location");
        }
        aim.part=AimPart::Head;
    }
    auto frame=DemoFrame(1000,600,100);frame.actors.resize(1);
    const auto marker=BuildDrawing(frame,{}).head_markers[0];
    frame.view_projection.v[3]=(500-marker.center.x)/500;
    frame.view_projection.v[7]=(marker.center.y-300)/300;
    int emitted=0;
    AimController controller([&](float x,float y,bool on) {
        if (on) {++emitted;Check(Near(x,0)&&Near(y,0),"centred head ring emits zero correction");}
        return true;
    });
    Check(controller.update(frame,aim,101)&&emitted==1,"head ring centre is the gyro equilibrium");
    frame=DemoFrame(1000,600,100);frame.actors.resize(1);
    auto& joints=frame.actors[0].joints;
    joints[static_cast<std::size_t>(Bone::Head)].world={0,0.98f,0};
    Check(!SelectTarget(frame,aim),"head ring outside screen is excluded even with visible skull base");
    joints[static_cast<std::size_t>(Bone::Head)].world={0,0,0};
    joints[static_cast<std::size_t>(Bone::Neck)].world={0,-0.1f,0};
    aim.radius_pixels=10;
    Check(!SelectTarget(frame,aim),"aim radius is tested against final head centre");
}
void TorsoTargeting() {
    using namespace cfm;
    const auto spine_index=static_cast<std::size_t>(Bone::Chest);
    const auto neck_index=static_cast<std::size_t>(Bone::Neck);
    AimConfig aim;aim.enabled=true;aim.radius_pixels=1000;
    for (float scale:{1.0f,4.0f}) for (int pose=0;pose<3;++pose) {
        auto frame=DemoFrame(1000,600,100);frame.actors.resize(1);
        frame.view_projection.v[15]=scale;frame.view_projection.v[14]=0.4f;
        auto& joints=frame.actors[0].joints;
        joints[spine_index]={{0.1f,-0.2f,0},true};
        // Standing, crouching and leaning with a depth change.
        const Vec3 necks[]={{0.1f,0.5f,0},{0.1f,0.1f,0},{0.4f,0.3f,0.4f}};
        joints[neck_index]={necks[pose],true};
        aim.part=AimPart::Abdomen;
        const auto abdomen=SelectTarget(frame,aim);
        const auto lower=Project(frame.view_projection,joints[spine_index].world,1000,600);
        aim.part=AimPart::Chest;
        const auto chest=SelectTarget(frame,aim);
        const auto upper=Project(frame.view_projection,joints[neck_index].world,1000,600);
        Check(abdomen&&lower&&chest&&upper,"three animated torso poses produce both targets");
        Check(Near(abdomen->screen.x,lower->x)&&Near(abdomen->screen.y,lower->y),
              "abdomen uses the original lower target");
        Check(chest->screen.y<abdomen->screen.y&&chest->screen.y>upper->y,
              "chest is above abdomen and below neck at near and far scales");
        Check(chest->screen.y<(abdomen->screen.y+upper->y)*0.5f,
              "chest stays in the upper half of the torso");
        if (pose==2) {
            Check(chest->screen.x>abdomen->screen.x&&chest->screen.x<upper->x,
                  "chest follows the leaning torso sideways");
            const float screen_lerp=lower->y+(upper->y-lower->y)*0.65f;
            Check(std::abs(chest->screen.y-screen_lerp)>0.1f,
                  "perspective uses a world target rather than a screen interpolation");
        }
        const auto point=chest->screen;
        // An affine camera pan preserves depth. Centring the final target
        // must zero the gyro for either selectable torso part.
        const float w=scale+0.4f*(necks[pose].z*0.65f);
        frame.view_projection.v[3]=(500-point.x)*w/500;
        frame.view_projection.v[7]=(point.y-300)*w/300;
        int writes=0;
        AimController control([&](float x,float y,bool on) {
            if (on) {++writes;Check(Near(x,0)&&Near(y,0),"centred upper chest has zero gyro error");}
            return true;
        });
        Check(control.update(frame,aim,101)&&writes==1,"chest target drives the controller");
    }
    auto frame=DemoFrame(1000,600,100);frame.actors.resize(1);
    auto& joints=frame.actors[0].joints;
    joints[neck_index].valid=false;aim.part=AimPart::Chest;
    Check(!SelectTarget(frame,aim),"missing neck cannot silently aim at abdomen");
    aim.part=AimPart::Abdomen;
    Check(SelectTarget(frame,aim).has_value(),"abdomen does not need neck");
    joints[spine_index].valid=false;
    Check(!SelectTarget(frame,aim),"missing lower spine excludes abdomen");
    joints[spine_index]={{0,0,0},true};joints[neck_index]=joints[spine_index];
    aim.part=AimPart::Chest;
    Check(!SelectTarget(frame,aim),"collapsed torso does not masquerade as upper chest");
    joints[neck_index]={{NAN,0,0},true};
    Check(!SelectTarget(frame,aim),"nonfinite torso excluded");
    frame=DemoFrame(1000,600,100);
    frame.actors[0].joints[spine_index]={{0,0,0},true};
    frame.actors[0].joints[neck_index]={{0,0.8f,0},true};frame.actors[0].distance=1;
    frame.actors[1].joints[spine_index]={{0.12f,-0.3f,0},true};
    frame.actors[1].joints[neck_index]={{0.12f,0.46f,0},true};frame.actors[1].distance=10;
    aim.radius_pixels=120;
    for (auto priority:{AimPriority::Crosshair,AimPriority::Distance}) {
        aim.priority=priority;aim.part=AimPart::Chest;
        Check(SelectTarget(frame,aim)->id==2,"both priorities filter the corrected chest against radius");
        aim.part=AimPart::Abdomen;
        Check(SelectTarget(frame,aim)->id==1,"switching to abdomen changes the actual target");
    }
    frame.actors.resize(1);aim.part=AimPart::Chest;aim.radius_pixels=1000;
    frame.actors[0].joints[neck_index].world.y=2;
    Check(!SelectTarget(frame,aim),"off-screen chest rejected even when abdomen is visible");
    Check(std::string(AimPartName(AimPart::Abdomen))=="abdomen","third part has distinct log name");
}
void NearestTargeting() {
    using namespace cfm;
    auto frame=DemoFrame(1000,600,100);frame.actors.resize(1);
    auto& actor=frame.actors[0];actor.joints={};
    const auto joint=[&](Bone bone,Vec3 p){actor.joints[static_cast<std::size_t>(bone)]={p,true};};
    joint(Bone::Head,{0.3f,0.5f,0});joint(Bone::Neck,{0.3f,0.4f,0});
    joint(Bone::Chest,{0.3f,0.2f,0});joint(Bone::RightHand,{0.5f,0,0});
    joint(Bone::LeftToes,{-0.6f,-0.8f,0});
    AimConfig aim;aim.enabled=true;aim.part=AimPart::Nearest;aim.radius_pixels=1000;
    Check(std::string(AimPartName(aim.part))=="nearest","nearest has a distinct CLI/log name");
    for(const auto& point:{std::pair<Vec3,const char*>{{0.3f,0.33f,0},"chest"},
                          {{0.3f,0.2f,0},"abdomen"},{{0.5f,0,0},"right-hand"},
                          {{-0.6f,-0.8f,0},"left-toes"}}) {
        frame.view_projection.v[3]=-point.first.x;frame.view_projection.v[7]=-point.first.y;
        const auto target=SelectTarget(frame,aim);
        Check(target&&std::string(target->point_name)==point.second&&
              Near(target->center_distance,0)&&!target->cover_fallback,
              "nearest follows the reticle across torso, hand and foot without cover checking");
    }
    frame.view_projection.v[3]=0;frame.view_projection.v[7]=0;
    const auto ring=BuildDrawing(frame,{}).head_markers.front();
    frame.view_projection.v[3]=(500-ring.center.x)/500;
    frame.view_projection.v[7]=(ring.center.y-300)/300;
    const auto head=SelectTarget(frame,aim);
    Check(head&&std::string(head->point_name)=="head"&&Near(head->center_distance,0),
          "nearest head uses the hollow head-ring centre");

    frame.view_projection.v[3]=0;frame.view_projection.v[7]=0;actor.joints={};
    joint(Bone::RightForearm,{-0.2f,0.2f,0});joint(Bone::RightHand,{0.2f,-0.2f,0});
    const auto middle=SelectTarget(frame,aim);
    Check(middle&&Near(middle->center_distance,0)&&Near(middle->world.x,0)&&Near(middle->world.y,0),
          "nearest considers the middle of a limb between its joints");
    actor.joints={};joint(Bone::RightHand,{0.2f,0,0});
    joint(Bone::LeftHand,{NAN,0,0});joint(Bone::LeftToes,{0,0,2});
    joint(Bone::LeftShoulder,{2,0,0});
    const auto valid=SelectTarget(frame,aim);
    Check(valid&&std::string(valid->point_name)=="right-hand",
          "nearest ignores missing, non-finite, clipped and off-screen samples");
    aim.radius_pixels=99;Check(!SelectTarget(frame,aim),"nearest enforces the radius");
    aim.radius_pixels=100;Check(SelectTarget(frame,aim).has_value(),"nearest includes the radius boundary");
    actor.distance=301;Check(!SelectTarget(frame,aim),"nearest enforces world range");
    actor.distance=20;actor.enemy=false;Check(!SelectTarget(frame,aim),"nearest excludes teammates");
    actor.enemy=true;actor.alive=false;Check(!SelectTarget(frame,aim),"nearest excludes dead actors");
    actor.alive=true;
    Actor other=actor;other.id=2;other.distance=5;
    other.joints[static_cast<std::size_t>(Bone::RightHand)].world.x=0.3f;
    frame.actors.push_back(other);aim.radius_pixels=1000;
    Check(SelectTarget(frame,aim)->id==1,"nearest part retains crosshair enemy priority");
    aim.priority=AimPriority::Distance;
    Check(SelectTarget(frame,aim)->id==2,"nearest part retains distance enemy priority");

    frame=DemoFrame(3040,1904,100);frame.actors.resize(1);frame.actors[0].joints={};
    auto& hand=frame.actors[0].joints[static_cast<std::size_t>(Bone::RightHand)];
    hand={{1,1,0},true};aim.radius_pixels=500;
    Check(!SelectTarget(frame,aim),"old radius excludes a distant screen corner");
    aim.radius_pixels=std::ceil(std::hypot(frame.width,frame.height)*0.5f);
    for(float x:{-1.0f,1.0f})for(float y:{-1.0f,1.0f}) {
        hand.world={x,y,0};Check(SelectTarget(frame,aim).has_value(),"expanded range includes all four screen corners");
    }
}
void FreeForAllDrawing() {
    using namespace cfm;
    auto frame=DemoFrame(1000,600,100);frame.actors[1].enemy=false;
    Actor dead=frame.actors[1];dead.id=3;dead.alive=false;frame.actors.push_back(dead);
    DrawConfig config;
    Check(!config.free_for_all&&CountDrawActors(frame,config)==1,"team mode remains the default");
    Check(BuildDrawing(frame,config).skeleton.size()==18,"normal drawing excludes same-camp roles");
    config.free_for_all=true;
    const auto all=BuildDrawing(frame,config);
    Check(all.skeleton.size()==36&&all.boxes.size()==2&&all.top_lines.size()==2&&
          all.head_markers.size()==2&&all.bars.size()==4&&all.labels.size()==4,
          "free-for-all covers every visual for both camps while excluding dead actors");
    Check(CountDrawActors(frame,config)==2,"free-for-all roster count includes same-camp roles");
    frame.view_projection.v[15]=-1;
    Check(BuildDrawing(frame,config).boxes.empty()&&CountDrawActors(frame,config)==2,
          "roster count is independent of the view direction");
    config.boxes=false;config.skeleton=false;config.top_lines=false;
    Check(CountDrawActors(frame,config)==2,"visual switches do not alter the roster count");

    constexpr std::uint64_t enemy=0x200000,friend_id=0x210000;
    bool have_pose=true;std::size_t poses=0;
    SceneProvider provider;
    provider.scene=[&](Frame& out) {
        out=DemoFrame(1000,600,0);out.actors[0].id=enemy;out.actors[1].id=friend_id;
        out.actors[1].enemy=false;out.actors[1].distance=1;
        out.actors[0].camp=2;out.actors[1].camp=1;
        for(auto& actor:out.actors)actor.joints={};return true;
    };
    provider.position=[](std::uint64_t,Vec3&){return false;};
    provider.semantic_bones=[&](std::uint64_t,Actor& actor) {
        ++poses;if(!have_pose)return false;
        actor.joints=DemoFrame(1000,600,0).actors[0].joints;return true;
    };
    MemoryRead memory=[](std::uint64_t address,void* out,std::size_t size) {
        if(size!=1 || (address!=enemy+sdk::Pawn::m_IsAlive&&address!=friend_id+sdk::Pawn::m_IsAlive))return false;
        *static_cast<std::uint8_t*>(out)=1;return true;
    };
    GameReader reader(memory,provider);
    Check(reader.read(frame,1000,600,100)&&poses==1&&!frame.actors[1].joints[0].valid,
          "normal mode avoids excluded-camp bone walks");
    Check(reader.read(frame,1000,600,101,true)&&poses==3&&frame.actors[1].joints[0].valid&&
          frame.actors[1].enemy&&frame.free_for_all,
          "free-for-all classifies every other player as an enemy and resolves their pose");
    AimConfig aim;aim.radius_pixels=1000;aim.priority=AimPriority::Distance;
    Check(SelectTarget(frame,aim)->id==friend_id,"free-for-all enemies are eligible targets irrespective of camp");
    Check(reader.read(frame,1000,600,102)&&poses==4&&!frame.actors[1].joints[0].valid&&
          !frame.actors[1].enemy&&!frame.free_for_all,
          "normal mode restores camp rules and drops the excluded actor cache");
    Check(reader.read(frame,1000,600,104,false,false,false,FactionSelection::Defender)&&
          poses==5&&frame.faction_selection==FactionSelection::Defender&&
          !frame.actors[0].enemy&&frame.actors[1].enemy&&frame.actors[1].joints[0].valid,
          "explicit defender selection resolves only camp 1");
    Check(reader.read(frame,1000,600,105,false,false,false,FactionSelection::Infiltrator)&&
          poses==6&&frame.faction_selection==FactionSelection::Infiltrator&&
          frame.actors[0].enemy&&frame.actors[0].joints[0].valid&&!frame.actors[1].enemy,
          "explicit infiltrator selection resolves only camp 2");
    have_pose=false;
    Check(reader.read(frame,1000,600,103,true)&&!frame.actors[1].joints[0].valid,
          "re-enabling cannot restore an old same-camp pose");
}
void LocalActorExclusion() {
    using namespace cfm;
    for(bool free_for_all:{false,true})for(bool legacy_identity:{false,true})for(bool network:{false,true}){
        auto frame=DemoFrame(1000,600,100);
        auto& self=frame.actors[0];auto& other=frame.actors[1];
        self.enemy=other.enemy=true;self.distance=0;other.distance=0.01f;
        other.name=self.name; // Names and proximity are not identity tests.
        if(legacy_identity)frame.local_pawn_id=self.id;else frame.local_actor_id=self.id;
        if(network)for(auto& actor:frame.actors){actor.network_id=static_cast<std::uint32_t>(actor.id);actor.coordinate_timestamp_ms=100;}
        DrawConfig draw;draw.free_for_all=free_for_all;
        const auto drawing=BuildDrawing(frame,draw);
        Check(CountDrawActors(frame,draw)==1&&drawing.skeleton.size()==18&&drawing.boxes.size()==1&&
              drawing.top_lines.size()==1&&drawing.head_markers.size()==1&&drawing.bars.size()==2&&drawing.labels.size()==2,
              "local identity excludes every visual and the count, in either mode and coordinate source");
        AimConfig aim;aim.radius_pixels=10000;aim.priority=AimPriority::Distance;
        Check(SelectTarget(frame,aim)&&SelectTarget(frame,aim)->id==other.id,
              "a nearby same-name player remains selectable; self never wins distance priority");
        frame.actors.resize(1);
        Check(CountDrawActors(frame,draw)==0&&BuildDrawing(frame,draw).skeleton.empty()&&!SelectTarget(frame,aim),
              "a roster containing only self has no draw or aim target");
    }

    constexpr std::uint64_t self=0x200000,other=0x210000,third=0x220000;
    std::uint64_t local=self;bool handoff=false,have_pose=true,only_self=false;
    std::vector<std::uint64_t> poses,alive_reads;
    SceneProvider provider;
    provider.scene=[&](Frame& f){
        f=DemoFrame(1000,600,0);f.local_actor_id=local;f.local_pawn_id=f.local_weapon_id=0;
        f.actors[0].id=self;f.actors[1].id=other;
        auto extra=f.actors[1];extra.id=third;f.actors.push_back(extra);
        if(only_self)f.actors.resize(1);
        for(auto& actor:f.actors){actor.camp=1;actor.enemy=true;actor.joints={};}
        return true;
    };
    provider.position=[](std::uint64_t,Vec3&){return false;};
    provider.semantic_bones=[&](std::uint64_t id,Actor& actor){
        poses.push_back(id);if(!have_pose)return false;
        actor.joints=DemoFrame(1000,600,0).actors[0].joints;return true;
    };
    provider.finalize_scene=[&](Frame& f){if(handoff)f.local_actor_id=other;return true;};
    MemoryRead memory=[&](std::uint64_t address,void* out,std::size_t size){
        if(size!=1)return false;
        for(auto id:{self,other,third})if(address==id+sdk::Pawn::m_IsAlive){
            alive_reads.push_back(id);*static_cast<std::uint8_t*>(out)=1;return true;
        }
        return false;
    };
    GameReader reader(memory,provider);Frame frame;
    Check(reader.read(frame,1000,600,100,true)&&frame.actors.size()==2&&
          poses==std::vector<std::uint64_t>{other,third}&&alive_reads==poses,
          "filter self before alive/pose work even when local weapon identity is absent");
    Check(reader.diagnostics().last.actors==2&&reader.diagnostics().last.published==2,
          "self is not included in reader actor or published counts");
    handoff=true;
    Check(reader.read(frame,1000,600,101,true)&&frame.local_actor_id==other&&
          frame.actors.size()==1&&frame.actors[0].id==third,
          "a finalizer controller hand-off removes the newly local pawn before publication");
    handoff=false;have_pose=false;
    Check(reader.read(frame,1000,600,102,true)&&frame.actors.size()==2&&
          !frame.actors[0].joints[0].valid&&frame.actors[1].joints[0].valid,
          "newly local pawn's cached pose is erased without discarding the other player's cache");
    have_pose=true;poses.clear();alive_reads.clear();only_self=true;
    Check(reader.read(frame,1000,600,103,true)&&frame.valid&&frame.actors.empty()&&poses.empty()&&alive_reads.empty(),
          "self-only scene remains valid and performs no actor reads");
}
void FootDrawing() {
    using namespace cfm;
    auto frame=DemoFrame(1000,600,100);frame.actors.resize(1);
    const auto drawing=BuildDrawing(frame,{});
    for (const auto& pair:{std::pair{Bone::LeftFoot,Bone::LeftToes},
                          std::pair{Bone::RightFoot,Bone::RightToes}}) {
        const auto from=Project(frame.view_projection,frame.actors[0].joints[static_cast<std::size_t>(pair.first)].world,1000,600);
        const auto to=Project(frame.view_projection,frame.actors[0].joints[static_cast<std::size_t>(pair.second)].world,1000,600);
        bool found=false;
        for (const auto& line:drawing.skeleton) if (from&&to&&Near(line.from.x,from->x)&&
            Near(line.from.y,from->y)&&Near(line.to.x,to->x)&&Near(line.to.y,to->y)) found=true;
        Check(found,"both ankles connect to their corresponding animated toes");
    }
    frame.actors[0].joints[static_cast<std::size_t>(Bone::LeftToes)].valid=false;
    Check(BuildDrawing(frame,{}).skeleton.size()==17,"missing toe omits only its foot stroke");
    frame.actors[0].joints[static_cast<std::size_t>(Bone::RightFoot)].valid=false;
    Check(BuildDrawing(frame,{}).skeleton.size()==15,"missing ankle does not fabricate foot connections");
}
void AimModes() {
    using namespace cfm;
    auto frame=DemoFrame(1000,600,100);
    AimConfig aim;aim.enabled=true;aim.radius_pixels=300;
    frame.actors[0].distance=80;frame.actors[1].distance=5;
    Check(SelectTarget(frame,aim)->id==1,"crosshair priority");
    aim.priority=AimPriority::Distance;
    Check(SelectTarget(frame,aim)->id==2,"distance priority differs from crosshair");
    frame.actors[0].distance=5;
    Check(SelectTarget(frame,aim)->id==1,"equal range resolved by crosshair distance");
    frame.actors[1].joints=frame.actors[0].joints;
    frame.actors[0].id=20;frame.actors[1].id=10;
    Check(SelectTarget(frame,aim)->id==10,"equal range and error resolved by ID");
    for (auto priority:{AimPriority::Crosshair,AimPriority::Distance}) {
        frame=DemoFrame(1000,600,100);aim.priority=priority;
        frame.actors[0].distance=80;frame.actors[1].distance=5;
        frame.actors[1].joints[0].world.x=0.9f;
        Check(SelectTarget(frame,aim)->id==1,"priority cannot bypass aim radius");
        frame.actors[1].joints[0]=frame.actors[0].joints[0];
        frame.actors[1].enemy=false;
        Check(SelectTarget(frame,aim)->id==1,"priority cannot select teammate");
        frame.actors[1].enemy=true;frame.actors[1].alive=false;
        Check(SelectTarget(frame,aim)->id==1,"priority cannot select dead actor");
        frame.actors[1].alive=true;frame.actors[1].distance=NAN;
        Check(SelectTarget(frame,aim)->id==1,"unknown range excluded in both priorities");
        frame.actors[1].distance=400;
        Check(SelectTarget(frame,aim)->id==1,"priority cannot bypass maximum range");
    }
    frame=DemoFrame(1000,600,100);
    aim.trigger=AimTrigger::Fire;
    int starts=0,stops=0;bool fail_stop=false;
    AimController controller([&](float x,float y,bool on){
        if(on)++starts;
        else {Check(x==0&&y==0,"release writes zero gyro");++stops;}
        return on||!fail_stop;
    });
    Check(controller.update(frame,aim,101)&&starts==0,"unknown fire does not emit");
    frame.firing=true;
    Check(controller.update(frame,aim,101)&&starts==1&&controller.target(),"held fire emits");
    frame.firing=false;
    Check(controller.update(frame,aim,102)&&stops==1&&!controller.target(),"release stops aim");
    Check(controller.update(frame,aim,103)&&stops==1,"idle does not repeat successful stop");
    frame.firing=true;
    Check(controller.update(frame,aim,104)&&starts==2,"second press resumes");
    frame.firing.reset();fail_stop=true;
    Check(!controller.update(frame,aim,105)&&stops==2,"lost fire state stops and retains failed stop");
    fail_stop=false;
    Check(controller.update(frame,aim,106)&&stops==3,"stop failure is retried");
    frame.firing=true;
    Check(controller.update(frame,aim,1000)&&starts==2,"stale held fire does not resume");
    aim.trigger=AimTrigger::Scope;frame.scoped=false;
    Check(controller.update(frame,aim,101)&&starts==2,"fire alone cannot trigger scope mode");
    frame.scoped=true;
    Check(controller.update(frame,aim,101)&&starts==3,"scope mode emits");
    frame.scoped.reset();
    Check(controller.update(frame,aim,102)&&stops==4,"unknown scope stops scope mode");
    aim.trigger=AimTrigger::ScopeOrFire;
    Check(controller.update(frame,aim,103)&&starts==4,"OR mode accepts known fire with unknown scope");
    frame.firing.reset();frame.scoped=true;
    Check(controller.update(frame,aim,104)&&starts==5,"OR mode accepts known scope with unknown fire");
    frame.scoped=false;
    Check(controller.update(frame,aim,105)&&stops==5,"OR mode stops with no known true condition");
    aim.trigger=AimTrigger::Always;
    Check(controller.update(frame,aim,106)&&starts==6,"strong lock preserves previous default");
    aim.enabled=false;
    Check(controller.update(frame,aim,107)&&stops==6,"disable stops all modes");

    aim.enabled=true;frame.firing=true;frame.scoped=true;
    for(auto trigger:{AimTrigger::Always,AimTrigger::Fire,AimTrigger::Scope,AimTrigger::ScopeOrFire}) {
        aim.trigger=trigger;
        for(auto type:{WeaponType::Main,WeaponType::Sidearm}) {
            frame.weapon_type=type;
            Check(AimTriggered(frame,trigger),"both gun slots remain eligible in every mode");
            Check(controller.update(frame,aim,108)&&controller.target(),"gun resumes aim");
            frame.weapon_type=WeaponType::Melee;
            Check(controller.update(frame,aim,109)&&!controller.target(),"switch to melee stops active gyro");
        }
        for(auto type:{WeaponType::None,WeaponType::Melee,WeaponType::Throwable,WeaponType::Special,WeaponType::Tactical}) {
            frame.weapon_type=type;
            Check(!AimTriggered(frame,trigger),"non-gun cannot bypass filtering with true action flags");
        }
        frame.weapon_type.reset();
        Check(!AimTriggered(frame,trigger),"unknown weapon never triggers");
    }

    frame=DemoFrame(1000,600,200);frame.firing=true;frame.fire_pulse=1;
    aim.trigger=AimTrigger::Fire;
    int pulse_starts=0,pulse_stops=0;
    AimController pulse([&](float x,float y,bool on){
        if(on)++pulse_starts;
        else {Check(x==0&&y==0,"shot pulse ends with zero gyro");++pulse_stops;}
        return true;
    });
    Check(pulse.update(frame,aim,201)&&pulse_starts==1,"short sniper shot emits once");
    Check(pulse.update(frame,aim,202)&&pulse_starts==1&&pulse_stops==1,"same actor snapshot cannot replay shot");
    frame.fire_pulse=2;
    Check(pulse.update(frame,aim,251)&&pulse_starts==1,"old shot event cannot start aim");
    frame.timestamp_ms=260;
    Check(pulse.update(frame,aim,261)&&pulse_starts==2,"next shot can emit");
    aim.trigger=AimTrigger::ScopeOrFire;frame.scoped=true;
    Check(pulse.update(frame,aim,262)&&pulse_starts==3,"consumed fire pulse does not block actual scope");
    frame.scoped=false;
    Check(pulse.update(frame,aim,263)&&pulse_stops==2,"scope release cannot replay consumed fire pulse");
}
}
void AtomicPosePolicy() {
    using namespace cfm;
    constexpr std::uint64_t pawn=0x60000;
    const auto head=static_cast<std::size_t>(Bone::Head);
    const auto hand=static_cast<std::size_t>(Bone::RightHand);
    int pose_kind=0,position_reads=0,other_memory_reads=0,camera_reads=0,end_checks=0;
    bool alive=true,scene_ok=true,end_ok=true;
    MemoryRead memory=[&](std::uint64_t address,void* out,std::size_t size) {
        if (address==pawn+sdk::Pawn::m_IsAlive && size==1) {
            *static_cast<std::uint8_t*>(out)=alive?1:0;return true;
        }
        ++other_memory_reads;return false;
    };
    SceneProvider provider;
    provider.strict_atomic_pose=true;
    provider.scene=[&](Frame& frame) {
        frame=DemoFrame(1000,600,0);frame.actors.resize(1);frame.actors[0].id=pawn;
        // These prefilled joints deliberately belong to a different source.
        for (auto& joint:frame.actors[0].joints) joint={{900,900,900},true};
        return scene_ok;
    };
    provider.position=[&](std::uint64_t,Vec3& out) { ++position_reads;out={900,900,900};return true; };
    provider.semantic_bones=[&](std::uint64_t,Actor& actor) {
        if (pose_kind==0) { actor.joints=DemoFrame(1000,600,0).actors[0].joints;actor.drawing_root=Vec3{1,2,3};return true; }
        if (pose_kind==1) { actor.joints[hand]={{1,2,3},true};return true; }
        if (pose_kind==2) { actor.joints[head]={{4,5,6},true};actor.drawing_root=Vec3{4,5,6};return false; }
        return true;
    };
    provider.end_scene=[&] { ++end_checks;return end_ok; };
    provider.camera=[&](Matrix4& out,float& fov) { ++camera_reads;out.v.fill(7);fov=77;return true; };
    GameReader strict(memory,provider);
    Frame frame;
    Check(strict.strict_atomic_pose()&&strict.read(frame,1000,600,100)&&frame.actors[0].joints[head].valid,
          "strict provider accepts its current atomic pose");
    Check(frame.actors[0].drawing_root&&Near(frame.actors[0].drawing_root->x,1),
          "strict pose publishes its own verified box root");
    auto diagnostic=strict.diagnostics();
    Check(diagnostic.last.scene_ok&&diagnostic.last.frame_committed&&diagnostic.last.actors==1&&
          diagnostic.last.alive==1&&diagnostic.last.enemies==1&&diagnostic.last.attempted==1&&
          diagnostic.last.ready==1&&diagnostic.last.published==1&&diagnostic.totals.samples==1,
          "reader diagnostics distinguish eligible pose attempts and committed joint actors");
    pose_kind=1;
    Check(strict.read(frame,1000,600,101)&&frame.actors[0].joints[hand].valid&&
          !frame.actors[0].joints[head].valid&&Near(frame.actors[0].joints[hand].world.y,2),
          "strict partial pose cannot acquire scene, managed or previous-sample joints");
    Check(position_reads==0&&other_memory_reads==0,"strict pose never walks ordinary Transform references");
    Check(!frame.actors[0].drawing_root,"strict pose cannot inherit a scene or preceding-frame root");
    pose_kind=2;
    Check(strict.read(frame,1000,600,102),"individual pose failure leaves a usable scene");
    for (const auto& joint:frame.actors[0].joints)
        Check(!joint.valid,"rejected partial writes cannot reach the renderer");
    Check(!frame.actors[0].drawing_root,"rejected partial root writes cannot reach the renderer");
    pose_kind=3;
    Check(strict.read(frame,1000,600,103)&&!frame.actors[0].joints[head].valid,
          "strict empty pose does not resurrect the earlier complete pose");
    const auto sampled_matrix=frame.view_projection.v;
    const auto sampled_fov=frame.horizontal_fov;
    Check(!strict.refresh_camera(frame,500,300,999)&&camera_reads==0&&
          frame.view_projection.v==sampled_matrix&&frame.horizontal_fov==sampled_fov&&
          frame.width==1000&&frame.height==600&&frame.timestamp_ms==103,
          "strict camera refresh preserves the sampled world and camera snapshot");
    pose_kind=0;end_ok=false;
    Check(!strict.read(frame,1000,600,104)&&!frame.valid&&frame.actors.empty()&&end_checks==5,
          "final epoch mismatch rejects every actor and the entire frame");
    diagnostic=strict.diagnostics();
    Check(diagnostic.last.scene_ok&&!diagnostic.last.frame_committed&&diagnostic.last.ready==1&&
          diagnostic.last.published==0&&diagnostic.totals.ready==3&&diagnostic.totals.published==2&&
          diagnostic.last.last_reject==ReaderRejectReason::EndScene&&
          diagnostic.rejected[static_cast<std::size_t>(ReaderRejectReason::EndScene)]==1,
          "prepared poses rejected by final epoch checks are never counted as published");
    end_ok=true;scene_ok=false;
    Check(!strict.read(frame,1000,600,105)&&!frame.valid&&frame.actors.empty()&&end_checks==5,
          "failed initial scene cannot leak partially supplied actors or run a final check");
    diagnostic=strict.diagnostics();
    Check(!diagnostic.last.scene_ok&&!diagnostic.last.frame_committed&&diagnostic.last.actors==0&&
          diagnostic.last.attempted==0&&diagnostic.last.published==0&&
          diagnostic.last.last_reject==ReaderRejectReason::Scene&&
          diagnostic.rejected[static_cast<std::size_t>(ReaderRejectReason::Scene)]==1,
          "scene failure has an explicit rejection and resets latest sample counts");
    scene_ok=true;alive=false;
    Check(strict.read(frame,1000,600,106)&&!frame.actors[0].alive&&!frame.actors[0].joints[head].valid,
          "strict dead actors cannot retain prefilled joints");
    diagnostic=strict.diagnostics();
    Check(diagnostic.last.scene_ok&&diagnostic.last.actors==1&&diagnostic.last.alive==0&&
          diagnostic.last.enemies==0&&diagnostic.last.attempted==0&&diagnostic.last.ready==0&&
          diagnostic.last.last_reject==ReaderRejectReason::None&&
          diagnostic.last_reject==ReaderRejectReason::Scene,
          "no live enemies is distinct from a new pose rejection while last failure remains available");

    // Final actor pruning must not publish removed poses or call both final
    // check APIs. A global final rejection still clears the complete frame.
    {
        SceneProvider pruning=provider;
        constexpr auto other_pawn=pawn+0x1000;
        MemoryRead two_alive=[&](std::uint64_t address,void* out,std::size_t size){
            if(size==1&&(address==pawn+sdk::Pawn::m_IsAlive||address==other_pawn+sdk::Pawn::m_IsAlive)){
                *static_cast<std::uint8_t*>(out)=1;return true;
            }
            return false;
        };
        pruning.scene=[&](Frame& out){
            out=DemoFrame(1000,600,0);out.actors.resize(1);out.actors[0].id=pawn;
            out.actors.push_back(out.actors[0]);out.actors[1].id=other_pawn;return true;
        };
        unsigned final_checks=0;const int legacy_checks=end_checks;
        pruning.finalize_scene=[&](Frame& out){
            ++final_checks;
            if(final_checks==1)out.actors.erase(out.actors.begin());
            else out.actors.clear();
            return final_checks<3;
        };
        pose_kind=0;
        GameReader pruned(two_alive,pruning);Frame output;
        Check(pruned.read(output,1000,600,200)&&output.actors.size()==1&&output.actors[0].id==other_pawn,
              "one invalidated actor cannot remove the other current pose");
        Check(pruned.diagnostics().last.ready==2&&pruned.diagnostics().last.published==1,
              "final pruning reports only retained poses as published");
        Check(pruned.read(output,1000,600,201)&&output.valid&&output.actors.empty()&&
              pruned.diagnostics().last.ready==2&&pruned.diagnostics().last.published==0,
              "all omitted actors produce an empty current frame, never old poses");
        Check(!pruned.read(output,1000,600,202)&&!output.valid&&output.actors.empty()&&
              pruned.diagnostics().last.published==0&&end_checks==legacy_checks,
              "actor-aware global rejection fails closed and replaces legacy callback");
    }
    // In ordinary mode short bone gaps still use the bounded cache, but a
    // rejected scene is a generation boundary and must invalidate that cache.
    alive=true;bool have_pose=true;
    provider.strict_atomic_pose=false;
    provider.scene=[&](Frame& out) {
        out=DemoFrame(1000,600,0);out.actors.resize(1);out.actors[0].id=pawn;
        out.actors[0].joints={};return scene_ok;
    };
    provider.semantic_bones=[&](std::uint64_t,Actor& actor) {
        if (!have_pose)return false;
        actor.joints=DemoFrame(1000,600,0).actors[0].joints;return true;
    };
    GameReader ordinary(memory,provider);
    Check(!ordinary.strict_atomic_pose()&&ordinary.read(frame,1000,600,200),"ordinary policy remains the default");
    have_pose=false;
    Check(ordinary.read(frame,1000,600,201)&&frame.actors[0].joints[head].valid,
          "ordinary mode keeps its existing short pose fallback");
    scene_ok=false;
    Check(!ordinary.read(frame,1000,600,202)&&!frame.valid,"scene failure rejects an ordinary frame");
    scene_ok=true;
    Check(ordinary.read(frame,1000,600,203)&&!frame.actors[0].joints[head].valid,
          "scene failure prevents old cache from reviving in a new scene");
    have_pose=true;
    Check(ordinary.read(frame,1000,600,300),"ordinary cache can receive a newly verified pose");
    end_ok=false;
    Check(!ordinary.read(frame,1000,600,301)&&!frame.valid&&frame.actors.empty(),
          "end-scene rejection clears an otherwise valid frame");
    end_ok=true;have_pose=false;
    Check(ordinary.read(frame,1000,600,302)&&!frame.actors[0].joints[head].valid,
          "end-scene rejection clears prior actor cache as well");
    Check(ordinary.refresh_camera(frame,500,300,999)&&camera_reads==1&&frame.width==500&&
          frame.height==300&&frame.timestamp_ms==302&&frame.view_projection.v[0]==7,
          "ordinary mode retains independent camera refresh without renewing actor age");
}
int main() {
    AtomicPosePolicy();
    using namespace cfm;
    WeaponProfiles();
    FixedBodyBoxes();
    AimModes();
    HeadAimAlignment();
    TorsoTargeting();
    NearestTargeting();
    FreeForAllDrawing();
    LocalActorExclusion();
    FootDrawing();
    auto frame=DemoFrame(1000,600,100);
    const auto center=Project(frame.view_projection,{0,0,0},1000,600);
    Check(center && Near(center->x,500) && Near(center->y,300),"center projection");
    auto matrix=frame.view_projection; matrix.v[15]=-1;
    Check(!Project(matrix,{0,0,0},1000,600),"behind camera");
    Check(!Project(frame.view_projection,{0,0,2},1000,600),"far clip");
    Check(!Project(frame.view_projection,{NAN,0,0},1000,600),"NaN rejected");
    Segment line{{-100,100},{1100,100}};
    Check(ClipSegment(line,1000,600) && Near(line.from.x,0) && Near(line.to.x,1000),"clip horizontal");
    const auto drawing=BuildDrawing(frame,{});
    Check(drawing.skeleton.size()==36 && drawing.boxes.size()==2 && drawing.top_lines.size()==2 &&
          drawing.head_markers.size()==2,"full drawing with shoulders/head markers");
    Check(Near(drawing.top_lines[0].from.x,500) && Near(drawing.top_lines[0].from.y,0),"top line origin");
    Check(drawing.bars.size()==4&&drawing.labels.size()==4,"health armor names distances");
    Check(drawing.bars[0].bounds.min.x>drawing.boxes[0].max.x&&
          drawing.bars[1].bounds.max.x<drawing.boxes[0].min.x,"health right and armor left");
    Check(drawing.labels[0].anchor.y<drawing.boxes[0].min.y&&
          drawing.labels[1].anchor.y>drawing.boxes[0].max.y,"name above distance below");
    Check(Near(drawing.labels[0].size_pixels,drawing.labels[1].size_pixels),"name and distance share perspective size");
    Check(Near(drawing.bars[2].fraction,0.65f)&&Near(drawing.bars[3].fraction,0.25f),"vital fractions");
    DrawConfig independent;independent.boxes=false;independent.skeleton=false;
    auto info_only=BuildDrawing(frame,independent);
    Check(info_only.boxes.empty()&&info_only.skeleton.empty()&&info_only.head_markers.empty()&&
          info_only.bars.size()==4&&info_only.labels.size()==4,"independent information and head switch");
    independent.health=false;independent.names=false;independent.distances=false;
    Check(BuildDrawing(frame,independent).bars.size()==2&&BuildDrawing(frame,independent).labels.empty(),"independent vital switches");
    auto missing=frame;missing.actors[0].health.reset();missing.actors[0].armor=Vital{0,0};
    missing.actors[0].distance=NAN;missing.actors[0].name.clear();
    Check(BuildDrawing(missing,{}).bars.size()==2&&BuildDrawing(missing,{}).labels.size()==2,"missing data has no fabricated display");
    // A small camera move must be applied in full, including when the actor
    // sample has not advanced. Screen-space damping used to trail this move.
    auto shifted=frame; shifted.view_projection.v[3]=0.01f;
    const auto shifted_drawing=BuildDrawing(shifted,{});
    Check(Near(shifted_drawing.boxes[0].min.x-drawing.boxes[0].min.x,5),"camera move has no box lag");
    Check(Near(shifted_drawing.head_markers[0].center.x-drawing.head_markers[0].center.x,5),"camera move has no head lag");
    shifted.view_projection.v[15]=-1;
    const auto hidden=BuildDrawing(shifted,{});
    Check(hidden.skeleton.empty()&&hidden.boxes.empty()&&hidden.head_markers.empty(),"no retained screen points behind camera");
    auto farther=frame; farther.view_projection.v[15]=2;
    const auto smaller=BuildDrawing(farther,{});
    Check(smaller.labels[0].size_pixels<drawing.labels[0].size_pixels&&
          smaller.labels[1].size_pixels<drawing.labels[1].size_pixels,"name and distance shrink with projected size");
    auto closer_distance=frame;closer_distance.actors[0].distance=12.3f;
    Check(BuildDrawing(closer_distance,{}).labels[1].text=="12.3 m","distance shows current value with sub-metre precision");
    auto off_edge=frame;off_edge.view_projection.v[7]=1;
    const auto clipped_labels=BuildDrawing(off_edge,{});
    Check(Near(clipped_labels.labels[0].size_pixels,drawing.labels[0].size_pixels),"viewport clipping does not shrink text");
    farther.view_projection.v[15]=4;
    Check(BuildDrawing(farther,{}).head_markers[0].radius<smaller.head_markers[0].radius,"head shrinks with projected scale");
    frame.actors[0].joints[static_cast<std::size_t>(Bone::Chest)].valid=false;
    Check(BuildDrawing(frame,{}).skeleton.size()==34,"missing chest skips torso edges only");
    AimConfig aim; aim.enabled=true;
    Check(SelectTarget(frame,aim)->id==1,"head selection");
    aim.part=AimPart::Chest;
    Check(SelectTarget(frame,aim)->id==2,"chest missing does not fall back to head");
    frame.actors[1].enemy=false;
    Check(!SelectTarget(frame,aim),"friend exclusion");
    frame=DemoFrame(1000,600,100); aim.part=AimPart::Head;
    int starts=0,stops=0; bool fail_stop=false;
    AimController controller([&](float,float,bool enabled){
        if (enabled) ++starts; else ++stops;
        return enabled || !fail_stop;
    });
    Check(controller.update(frame,aim,101) && starts==1,"gyro emits");
    fail_stop=true;
    Check(!controller.update(frame,aim,1000) && stops==1,"stale stop failure retained");
    fail_stop=false;
    Check(controller.update(frame,aim,1001) && stops==2,"stop retried");
    Check(controller.update(frame,aim,1) && starts==1,"future frame rejected");
    int failed_start_stops=0;
    AimController failing([&](float,float,bool enabled){ if (!enabled) ++failed_start_stops; return !enabled; });
    Check(!failing.update(frame,aim,101) && failed_start_stops==1,"failed update sends stop");
    std::map<std::uint64_t,std::uint64_t> memory;
    constexpr std::uint64_t pawn=0x10000,handler=0x20000,biped=0x30000,spine=0x40000;
    memory[pawn+sdk::Pawn::m_AnimationEventHandler]=handler;
    memory[handler+sdk::AnimationEventHandler::BipedTargets]=biped;
    memory[biped+sdk::BipedReferences::head]=0x50000;
    memory[biped+sdk::BipedReferences::spine]=spine;
    memory[spine+sdk::ManagedTransformArray::length]=999999;
    MemoryRead read=[&](std::uint64_t address,void* out,std::size_t size){
        const auto it=memory.find(address);
        if (it==memory.end() || size!=8) return false;
        std::memcpy(out,&it->second,8); return true;
    };
    BoneReferences refs;
    Check(ReadBoneReferences(read,pawn,refs) && refs.spine.empty(),"oversized array rejected");
    Check(refs.semantic[static_cast<std::size_t>(Bone::Chest)]==0,"no guessed chest");
    Actor actor;
    Check(ResolveActorBones(read,[](std::uint64_t,Vec3& p){p={1,2,3};return true;},{},pawn,actor),"resolve known head");
    Check(!actor.joints[static_cast<std::size_t>(Bone::Chest)].valid,"unknown chest stays invalid");
    Check(!actor.joints[static_cast<std::size_t>(Bone::LeftToes)].valid&&
          !actor.joints[static_cast<std::size_t>(Bone::RightToes)].valid,"managed references do not invent toes");
    GameReader reader(read,{});
    Check(!reader.read(frame,1000,600,200) && !frame.valid,"unverified scene fails closed");
    bool have_pose=true,alive=true;
    SceneProvider provider;
    provider.scene=[&](Frame& f) {
        f=DemoFrame(1000,600,0); f.actors.resize(1);
        f.actors[0].id=pawn; f.actors[0].joints={}; return true;
    };
    provider.position=[](std::uint64_t,Vec3&) { return false; };
    provider.semantic_bones=[&](std::uint64_t,Actor& a) {
        if (!have_pose) return false;
        a.joints=DemoFrame(1000,600,0).actors[0].joints; return true;
    };
    MemoryRead alive_read=[&](std::uint64_t address,void* out,std::size_t size) {
        if (address!=pawn+sdk::Pawn::m_IsAlive||size!=1) return false;
        *static_cast<std::uint8_t*>(out)=alive?1:0; return true;
    };
    GameReader bounded(alive_read,provider);
    Check(bounded.read(frame,1000,600,100)&&frame.actors[0].joints[0].valid,"read fresh pose");
    have_pose=false;
    for (std::uint64_t t:{110,130,149})
        Check(bounded.read(frame,1000,600,t)&&frame.actors[0].joints[0].valid,"bounded world pose fallback");
    Check(bounded.read(frame,1000,600,151)&&!frame.actors[0].joints[0].valid,"fallback cannot renew itself");
    have_pose=true;
    Check(bounded.read(frame,1000,600,200),"new pose after expiry");
    alive=false;
    Check(bounded.read(frame,1000,600,201)&&!frame.actors[0].alive,"death removes cache");
    alive=true;have_pose=false;
    Check(bounded.read(frame,1000,600,202)&&!frame.actors[0].joints[0].valid,"respawn cannot reuse dead pose");
    {
        auto udp_frame=DemoFrame(1000,600,10000);AimConfig udp_aim;udp_aim.radius_pixels=10000;
        Check(bool(SelectTarget(udp_frame,udp_aim,10000)),"baseline UDP freshness fixture");
        for(auto& a:udp_frame.actors){a.network_id=1;a.coordinate_timestamp_ms=9849;}
        Check(!SelectTarget(udp_frame,udp_aim,10000),"fresh pose cannot renew stale UDP coordinates");
        for(auto& a:udp_frame.actors)a.coordinate_timestamp_ms=10000;
        Check(bool(SelectTarget(udp_frame,udp_aim,10000)),"fresh matching UDP coordinates eligible");
        for(auto& a:udp_frame.actors)a.coordinate_timestamp_ms=10001;
        Check(!SelectTarget(udp_frame,udp_aim,10000),"future UDP coordinates rejected");
    }
    std::cout<<"core_tests: all checks passed\n";
}
