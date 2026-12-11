#pragma once
#include "cfm/core.hpp"
#include <memory>
#include <string>

namespace cfm {
struct Quaternion { float x=0,y=0,z=0,w=1; };
struct Pose { Quaternion rotation{}; Vec3 position{}; };
struct MeshScale { Vec3 scale{1,1,1}; Quaternion rotation{}; };
bool ValidPose(const Pose&);
Vec3 Rotate(Quaternion,Vec3);
Pose Compose(const Pose&,const Pose&);
Pose Inverse(const Pose&);
Vec3 TransformPoint(const Pose&,Vec3);
Vec3 ScalePoint(const MeshScale&,Vec3);

struct Triangle { Vec3 a{},b{},c{}; };
enum class GeometryKind { Sphere, Plane, Capsule, Box, Mesh };
class CollisionMesh {
public:
    static std::shared_ptr<const CollisionMesh> Build(std::vector<Triangle>);
    std::size_t triangle_count() const;
private:
    struct Data;
    explicit CollisionMesh(std::shared_ptr<const Data>);
    std::shared_ptr<const Data> data_;
    friend class CollisionScene;
};
struct Collider {
    std::uint64_t id=0;
    GeometryKind kind=GeometryKind::Box;
    Pose pose{};
    MeshScale mesh_scale{};
    Vec3 half_extents{};
    float radius=0,half_height=0;
    std::shared_ptr<const CollisionMesh> mesh;
};
enum class Occlusion { Unknown, Clear, Blocked };
struct RayResult { Occlusion state=Occlusion::Unknown; std::uint64_t collider=0; float fraction=0; };
class CollisionScene {
public:
    static std::shared_ptr<const CollisionScene> Build(std::vector<Collider>);
    // A finite segment, with only a 1 mm numerical margin at either end.
    RayResult raycast(Vec3 from,Vec3 to) const;
    std::size_t collider_count() const;
    std::size_t triangle_count() const;
private:
    struct Data;
    explicit CollisionScene(std::shared_ptr<const Data>);
    std::shared_ptr<const Data> data_;
};
struct CoverSnapshot {
    std::uint64_t world_id=0,game_id=0,physics_scene=0,timestamp_ms=0;
    std::shared_ptr<const CollisionScene> model;
    std::string error;
    bool fresh(std::uint64_t world,std::uint64_t game,std::uint64_t scene,
               std::uint64_t now,std::uint64_t max_age=150) const;
};
// Rendered camera, not a newer Transform pose. Orthographic/degenerate views
// are rejected because they have no unique perspective eye point.
std::optional<Vec3> CameraOrigin(const Matrix4&);
std::optional<Vec3> UnprojectAtDepth(const Matrix4&,Vec2 screen,Vec3 depth_point,
                                   float width,float height);
} // namespace cfm
