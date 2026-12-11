#pragma once
#include "cfm/reader.hpp"
#include "cfm/coordinate_mode.hpp"
#include <memory>
namespace cfm {
namespace udp { class CoordinateSource; }
bool ReadTransformPosition(const MemoryRead&,std::uint64_t managed_transform,Vec3&);
// Rejects auto-updated dirty caches and any cache changed during the read.
bool ReadCameraMatrices(const MemoryRead&,std::uint64_t managed_camera,
                        Matrix4& view_projection,float& horizontal_fov);
bool ReadCameraMatricesWithPose(const MemoryRead&,std::uint64_t managed_camera,
                                Matrix4& view_projection,float& horizontal_fov);
// Copy the last stable rendered view/projection pair. A dirty flag marks a
// pending engine update, not a reason to replace it with a newer Transform
// pose that the game has not rendered yet. No pose fallback is used here.
bool ReadCameraRenderMatrices(const MemoryRead&,std::uint64_t managed_camera,
                              Matrix4& view_projection,float& horizontal_fov);
// None uses ordinary engine fields only. Algorithm enables verified runtime
// field/reference recovery and a guarded per-pawn server-waypoint pose
// reanchor. Failed recovery never substitutes raw or cached XYZ values.
SceneProvider MakeLiveProvider(MemoryRead,std::uint64_t il2cpp_module_base,
                               CoordinateMode mode=CoordinateMode::None,
                               std::shared_ptr<udp::CoordinateSource> network={},
                               bool read_player_names=true);
}
