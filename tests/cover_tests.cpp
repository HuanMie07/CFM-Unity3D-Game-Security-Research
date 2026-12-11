#include "cfm/collision.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

namespace {
using namespace cfm;
bool Near(float a,float b){return std::abs(a-b)<0.0002f;}
void Point(Vec3 a,Vec3 b){assert(Near(a.x,b.x)&&Near(a.y,b.y)&&Near(a.z,b.z));}
Collider Box(Vec3 position,Vec3 half,std::uint64_t id=1){
    Collider c;c.id=id;c.pose.position=position;c.half_extents=half;return c;
}
void Geometry(){
    auto scene=CollisionScene::Build({Box({0,0,5},{1,2,0.5f})});assert(scene);
    auto hit=scene->raycast({0,0,0},{0,0,10});
    assert(hit.state==Occlusion::Blocked&&hit.collider==1&&Near(hit.fraction,0.45f));
    assert(scene->raycast({2,0,0},{2,0,10}).state==Occlusion::Clear);
    assert(scene->raycast({0,0,5},{0,0,10}).state==Occlusion::Blocked);
    assert(scene->raycast({0,0,0},{0,0,4.5f}).state==Occlusion::Clear);
    assert(scene->raycast({0,0,0},{0,0,0}).state==Occlusion::Unknown);
    assert(scene->raycast({NAN,0,0},{0,0,10}).state==Occlusion::Unknown);
    Collider sphere;sphere.id=2;sphere.kind=GeometryKind::Sphere;sphere.radius=1;sphere.pose.position={0,0,5};
    scene=CollisionScene::Build({sphere});assert(scene);
    assert(Near(scene->raycast({0,0,0},{0,0,10}).fraction,0.4f));
    assert(scene->raycast({1.1f,0,0},{1.1f,0,10}).state==Occlusion::Clear);
    Collider capsule=sphere;capsule.kind=GeometryKind::Capsule;capsule.half_height=2;
    scene=CollisionScene::Build({capsule});assert(scene);
    assert(scene->raycast({2.5f,0,0},{2.5f,0,10}).state==Occlusion::Blocked);
    assert(scene->raycast({3.1f,0,0},{3.1f,0,10}).state==Occlusion::Clear);
    assert(scene->raycast({-5,0,5},{5,0,5}).state==Occlusion::Blocked);
    capsule.pose.rotation={0,0,std::sqrt(0.5f),std::sqrt(0.5f)};
    scene=CollisionScene::Build({capsule});
    assert(scene->raycast({0,2.5f,0},{0,2.5f,10}).state==Occlusion::Blocked);
    assert(scene->raycast({2.5f,0,0},{2.5f,0,10}).state==Occlusion::Clear);
    Collider plane;plane.kind=GeometryKind::Plane;plane.pose.position={0,0,5};
    plane.pose.rotation={0,std::sqrt(0.5f),0,std::sqrt(0.5f)};
    scene=CollisionScene::Build({plane});assert(scene);
    assert(Near(scene->raycast({0,0,0},{0,0,10}).fraction,0.5f));
    assert(scene->raycast({0,0,0},{0,0,4}).state==Occlusion::Clear);
    Collider triangle;triangle.id=3;triangle.kind=GeometryKind::Mesh;
    triangle.pose.position={0,0,5};
    triangle.mesh=CollisionMesh::Build({{{-1,-1,0},{1,-1,0},{0,1,0}}});assert(triangle.mesh);
    scene=CollisionScene::Build({triangle});assert(scene&&scene->triangle_count()==1);
    assert(Near(scene->raycast({0,0,0},{0,0,10}).fraction,0.5f));
    assert(scene->raycast({0,0,10},{0,0,0}).state==Occlusion::Blocked); // two-sided cover
    assert(scene->raycast({1.5f,0,0},{1.5f,0,10}).state==Occlusion::Clear);
    triangle.mesh_scale.scale={4,2,1};scene=CollisionScene::Build({triangle});
    assert(scene->raycast({1.5f,0,0},{1.5f,0,10}).state==Occlusion::Blocked);
    triangle.mesh_scale.rotation={0,0,std::sqrt(0.5f),std::sqrt(0.5f)};
    scene=CollisionScene::Build({triangle});
    assert(scene->raycast({1.5f,0,0},{1.5f,0,10}).state==Occlusion::Clear);
    std::vector<Collider> boxes;for(int i=0;i<200;++i)boxes.push_back(Box({0,0,float(5+i*3)},{1,1,0.2f},i+1));
    scene=CollisionScene::Build(boxes);assert(scene&&scene->collider_count()==200);
    hit=scene->raycast({0,0,0},{0,0,1000});assert(hit.collider==1&&Near(hit.fraction,0.0048f));
    hit=scene->raycast({0,0,1000},{0,0,0});assert(hit.collider==200);
    auto invalid=Box({0,0,1},{0,1,1});assert(!CollisionScene::Build({invalid}));
    invalid.half_extents={1,1,1};invalid.pose.rotation.w=0;assert(!CollisionScene::Build({invalid}));
    triangle.mesh_scale.scale.x=0;assert(!CollisionScene::Build({triangle}));
    assert(!CollisionMesh::Build({{{NAN,0,0},{0,0,0},{0,1,0}}}));
}
Matrix4 Perspective(Vec3 eye={}){
    return {{1,0,0,-eye.x,0,1,0,-eye.y,0,0,0.5f,-0.5f*eye.z-0.1f,0,0,1,-eye.z}};
}
void CameraMath(){
    const Vec3 eye{2,3,4};const auto matrix=Perspective(eye);const auto origin=CameraOrigin(matrix);
    assert(origin);Point(*origin,eye);
    const auto depth=Vec3{2,3,14};const Vec2 desired{623,231};
    const auto world=UnprojectAtDepth(matrix,desired,depth,1000,600);assert(world);
    const auto projected=Project(matrix,*world,1000,600);assert(projected);
    assert(Near(projected->x,desired.x)&&Near(projected->y,desired.y)&&Near(world->z,depth.z));
    const Matrix4 turned{{0,0,-1,4,0,1,0,-3,0.5f,0,0,-1.1f,1,0,0,-2}};
    assert(CameraOrigin(turned));Point(*CameraOrigin(turned),eye);
    auto ortho=DemoFrame(1000,600,100).view_projection;assert(!CameraOrigin(ortho));
    assert(!UnprojectAtDepth(Matrix4{},desired,depth,1000,600));
    assert(!UnprojectAtDepth(matrix,desired,{2,3,3},1000,600));
    const Quaternion z90{0,0,std::sqrt(0.5f),std::sqrt(0.5f)};
    Point(TransformPoint({z90,{1,2,3}},{1,0,0}),{1,3,3});
    Point(TransformPoint(Inverse({z90,{1,2,3}}),{1,3,3}),{1,0,0});
    Point(Compose({z90,{1,2,3}},{{},{1,0,0}}).position,{1,3,3});
    Point(ScalePoint({{2,3,4},z90},{1,2,3}),{3,4,12});
}
Frame Scene(){
    auto frame=DemoFrame(1000,600,100);frame.actors.resize(1);
    frame.world_id=10;frame.game_id=20;frame.physics_scene=30;frame.view_projection=Perspective();
    for(auto& j:frame.actors[0].joints)j.world={0,j.world.y*5,10};
    return frame;
}
void SetCover(Frame& frame,std::vector<Collider> colliders){
    auto cover=std::make_shared<CoverSnapshot>();cover->world_id=10;cover->game_id=20;
    cover->physics_scene=30;cover->timestamp_ms=100;cover->model=CollisionScene::Build(std::move(colliders));
    assert(cover->model);frame.cover=std::move(cover);
}
void Exposure(){
    auto frame=Scene();AimConfig aim;aim.enabled=true;aim.cover_check=true;aim.radius_pixels=1000;
    SetCover(frame,{Box({100,100,5},{1,1,1})});
    for(auto part:{AimPart::Head,AimPart::Chest,AimPart::Abdomen}){
        aim.part=part;const auto t=SelectTarget(frame,aim,101);assert(t&&!t->cover_fallback);
        assert(std::string(t->point_name)==AimPartName(part));
        const auto projected=Project(frame.view_projection,t->world,frame.width,frame.height);assert(projected);
        assert(Near(projected->x,t->screen.x)&&Near(projected->y,t->screen.y));
        if(part==AimPart::Head){const auto ring=BuildDrawing(frame,{}).head_markers[0];
            assert(Near(t->screen.x,ring.center.x)&&Near(t->screen.y,ring.center.y));}
    }
    // Low wall hides the torso and all limb samples, exposing only the head.
    SetCover(frame,{Box({0,-5,5},{5,5.9f,0.05f})});aim.part=AimPart::Chest;
    auto target=SelectTarget(frame,aim,101);assert(target&&target->cover_fallback&&std::string(target->point_name)=="head");
    assert(frame.cover->model->raycast({},target->world).state==Occlusion::Clear);
    // A slit over the upper torso, with head and abdomen occluded.
    SetCover(frame,{Box({0,5.8f,5},{5,5,0.01f},1),Box({0,-4.35f,5},{5,5,0.01f},2)});
    aim.part=AimPart::Head;target=SelectTarget(frame,aim,101);assert(target&&target->cover_fallback);
    assert(target->world.y>1.3f&&target->world.y<1.6f);
    aim.part=AimPart::Chest;target=SelectTarget(frame,aim,101);assert(target&&!target->cover_fallback);
    // Only a hand/arm extends outside a wall edge.
    frame.actors[0].joints[static_cast<std::size_t>(Bone::RightHand)].world.x=1;
    SetCover(frame,{Box({-2,0,5},{2.15f,5,0.01f})});aim.part=AimPart::Head;
    target=SelectTarget(frame,aim,101);assert(target&&target->cover_fallback&&target->world.x>0.3f);
    // Both endpoints are hidden; the middle of the forearm is exposed.
    frame.actors[0].joints={};
    frame.actors[0].joints[static_cast<std::size_t>(Bone::RightForearm)]={{-1,0,10},true};
    frame.actors[0].joints[static_cast<std::size_t>(Bone::RightHand)]={{1,0,10},true};
    SetCover(frame,{Box({-2.6f,0,5},{2.5f,5,0.01f}),Box({2.6f,0,5},{2.5f,5,0.01f},2)});
    target=SelectTarget(frame,aim,101);assert(target&&Near(target->world.x,0));
    frame=Scene();SetCover(frame,{Box({0,0,5},{5,5,0.1f})});
    assert(!SelectTarget(frame,aim,101));aim.cover_check=false;
    assert(SelectTarget(frame,aim,101)); // switch off restores the original selection
    aim.cover_check=true;SetCover(frame,{Box({100,100,5},{1,1,1})});
    for(auto& j:frame.actors[0].joints)j.world.x=3;
    aim.radius_pixels=5;assert(!SelectTarget(frame,aim,101));
    aim.radius_pixels=1000;frame.actors[0].enemy=false;assert(!SelectTarget(frame,aim,101));
    frame.actors[0].enemy=true;frame.actors[0].alive=false;assert(!SelectTarget(frame,aim,101));
    frame=Scene();SetCover(frame,{Box({100,100,5},{1,1,1})});
    auto other=frame.actors[0];other.id=2;other.distance=1;
    for(auto& j:other.joints)j.world.x+=1;
    frame.actors.push_back(other);aim.priority=AimPriority::Crosshair;
    assert(SelectTarget(frame,aim,101)->id==1);aim.priority=AimPriority::Distance;
    assert(SelectTarget(frame,aim,101)->id==2);
}
void NearestExposure(){
    auto frame=Scene();frame.actors[0].joints={};
    frame.actors[0].joints[static_cast<std::size_t>(Bone::RightForearm)]={{0,0,10},true};
    frame.actors[0].joints[static_cast<std::size_t>(Bone::RightHand)]={{2,0,10},true};
    AimConfig aim;aim.enabled=true;aim.part=AimPart::Nearest;aim.radius_pixels=1000;
    SetCover(frame,{Box({0,0,5},{0.15f,5,0.01f})});
    auto target=SelectTarget(frame,aim,101);assert(target&&Near(target->center_distance,0));
    aim.cover_check=true;target=SelectTarget(frame,aim,101);
    assert(target&&!target->cover_fallback&&Near(target->world.x,0.5f));
    assert(frame.cover->model->raycast({},target->world).state==Occlusion::Clear);
    // A blocked point closest to the reticle cannot beat a farther clear point.
    assert(Near(target->center_distance,25));
    assert(!SelectTarget(frame,aim,251)&&!SelectTarget(frame,aim,99));
    auto changed=frame;++changed.physics_scene;assert(!SelectTarget(changed,aim,101));
    int writes=0,stops=0;
    AimController control([&](float,float,bool on){on?++writes:++stops;return true;});
    assert(control.update(frame,aim,101)&&writes==1);
    SetCover(frame,{Box({0,0,5},{5,5,0.1f})});
    assert(!SelectTarget(frame,aim,102));
    assert(control.update(frame,aim,102)&&stops==1&&!control.target());
    aim.cover_check=false;
    assert(control.update(frame,aim,103)&&writes==2&&control.target());
}
void FreshnessAndStops(){
    auto frame=Scene();SetCover(frame,{Box({100,100,5},{1,1,1})});
    AimConfig aim;aim.enabled=true;aim.cover_check=true;aim.radius_pixels=1000;
    assert(SelectTarget(frame,aim,250));assert(!SelectTarget(frame,aim,251));
    assert(!SelectTarget(frame,aim,99));
    for(auto field:{&Frame::world_id,&Frame::game_id,&Frame::physics_scene}){
        auto changed=frame;++(changed.*field);assert(!SelectTarget(changed,aim,101));
    }
    auto error=std::make_shared<CoverSnapshot>(*frame.cover);error->error="read failed";
    frame.cover=error;assert(!SelectTarget(frame,aim,101));
    error->error.clear();error->model.reset();assert(!SelectTarget(frame,aim,101));
    SetCover(frame,{Box({100,100,5},{1,1,1})});
    int writes=0,stops=0;
    AimController control([&](float,float,bool on){on?++writes:++stops;return true;});
    assert(control.update(frame,aim,101)&&writes==1);
    SetCover(frame,{Box({0,0,5},{5,5,0.1f})});
    assert(control.update(frame,aim,102)&&stops==1&&!control.target());
    SetCover(frame,{Box({100,100,5},{1,1,1})});aim.trigger=AimTrigger::Scope;
    frame.scoped=false;assert(control.update(frame,aim,103)&&writes==1);
    frame.scoped=true;assert(control.update(frame,aim,104)&&writes==2);
    frame.weapon_type=WeaponType::Melee;assert(control.update(frame,aim,105)&&stops==2);
}
}
int main(){Geometry();CameraMath();Exposure();NearestExposure();FreshnessAndStops();std::puts("cover_tests: all checks passed");}
