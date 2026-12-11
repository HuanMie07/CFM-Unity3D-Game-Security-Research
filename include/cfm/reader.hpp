#pragma once
#include "cfm/core.hpp"
#include <functional>
#include <string>
#include <unordered_map>

namespace cfm {
using MemoryRead = std::function<bool(std::uint64_t,void*,std::size_t)>;
using PositionResolver = std::function<bool(std::uint64_t,Vec3&)>;
using CameraResolver = std::function<bool(Matrix4&,float&)>;
// Return the verified lower-spine transform, never an array guess.
using ChestResolver = std::function<std::uint64_t(std::uint64_t)>;
enum class ReaderRejectReason : std::size_t {
    None, Scene, AnchorBefore, BoneMap, PoseSnapshot, RootIdentity,
    Descendant, BoneMapChanged, AnchorAfter, AnchorChanged, Baseline,
    Reanchor, EndScene, ActorInfo, ActorChanged,
    UdpSession, UdpIdentity, UdpFreshness, UdpPose, Count
};
inline constexpr std::size_t kReaderRejectReasonCount=static_cast<std::size_t>(ReaderRejectReason::Count);
const char* ReaderRejectReasonName(ReaderRejectReason);
// Provider counters are cumulative for its lifetime. Reading this snapshot
// must not perform target reads, reset counters, or change acceptance state.
struct ReaderRejections {
    std::array<std::uint64_t,kReaderRejectReasonCount> rejected{};
    std::uint64_t events=0;
    ReaderRejectReason last_reject=ReaderRejectReason::None;
    std::uint64_t last_rejected_pawn=0;
    std::size_t last_rejected_joint=kBoneCount;
    // Fine-grained live-provider stage for a Scene rejection.  This is
    // diagnostic only and never relaxes a validation gate.
    std::string scene_failure_stage;
};
struct ReaderSampleDiagnostics {
    bool scene_ok=false,frame_committed=false;
    const char* ballistic_read_stage="not-requested";
    // enemies counts live enemies eligible for pose sampling; ready and
    // published count actors with at least one joint, not individual joints.
    // published means accepted into the frame; visibility is a drawing step.
    std::uint64_t actors=0,alive=0,enemies=0,attempted=0,ready=0,published=0;
    ReaderRejectReason last_reject=ReaderRejectReason::None;
    std::uint64_t rejected_pawn=0;
    std::size_t rejected_joint=kBoneCount;
    std::string scene_failure_stage;
};
struct ReaderDiagnosticTotals {
    std::uint64_t samples=0,scene_ok=0,frame_committed=0;
    std::uint64_t actors=0,alive=0,enemies=0,attempted=0,ready=0,published=0;
};
struct ReaderDiagnostics {
    ReaderSampleDiagnostics last{};
    ReaderDiagnosticTotals totals{};
    std::array<std::uint64_t,kReaderRejectReasonCount> rejected{};
    // Last rejection across samples, even if the latest sample succeeded.
    ReaderRejectReason last_reject=ReaderRejectReason::None;
    std::uint64_t last_rejected_pawn=0;
    std::size_t last_rejected_joint=kBoneCount;
};
struct BoneReferences {
    std::array<std::uint64_t,kBoneCount> semantic{};
    std::vector<std::uint64_t> spine;
};
bool ReadBoneReferences(const MemoryRead&,std::uint64_t pawn,BoneReferences&);
bool ResolveActorBones(const MemoryRead&,const PositionResolver&,const ChestResolver&,
                       std::uint64_t pawn,Actor& actor);

// These callbacks separate verified managed fields from Unity's native layout.
// The provider must validate the current process/version before returning data.
struct SceneProvider {
    std::function<bool(Frame&)> scene;
    // The selected camp is a run-time UI setting.  Live providers use this
    // hook before each scene snapshot so they can keep the roster/camera
    // lifecycle independent from the local player's current camp.  Older
    // providers may leave it empty.
    std::function<void(FactionSelection)> set_faction;
    // Reads only the current camera pose/projection.  This is deliberately
    // separate from scene(), because a complete actor/bone walk is much more
    // expensive than refreshing the view while the player drags the camera.
    CameraResolver camera;
    PositionResolver position;
    ChestResolver chest;
    // Optional verified model/name mapping; fills absent joints after caches.
    std::function<bool(std::uint64_t,Actor&)> semantic_bones;
    // The semantic callback owns the entire pose. Missing or failed joints
    // must stay absent rather than mixing coordinate sources or sample times.
    bool strict_atomic_pose = false;
    // Optional final scene/epoch check after every actor has been sampled.
    // A failure rejects the complete frame, including any actor cache.
    std::function<bool()> end_scene;
    // Optional actor-aware final check. It may remove invalidated actors,
    // never reuse old poses; false still rejects the entire scene. When
    // present this replaces the legacy all-or-nothing end_scene callback.
    std::function<bool(Frame&)> finalize_scene;
    // Optional recovery-stage counters. Access on the same thread as read().
    std::function<ReaderRejections()> diagnostics;
    // Optional opt-in smoke read. Failure stops smoke-filtered aim, not drawing.
    std::function<bool(const Frame&,SmokeSnapshot&)> smoke;
    std::function<bool(const Frame&,BallisticSnapshot&)> ballistic;
    std::function<const char*()> ballistic_stage;
};
class GameReader {
public:
    GameReader(MemoryRead memory,SceneProvider provider);
    // SceneProvider excludes the local pawn. In free-for-all every remaining
    // player is an opponent, regardless of the engine's camp value.
    bool read(Frame&,float width,float height,std::uint64_t timestamp_ms,bool free_for_all=false,
              bool smoke_check=false,bool ballistic_aim=false,
              FactionSelection faction=FactionSelection::Opposite);
    // Refresh the projection in an existing actor snapshot.  The actor
    // timestamp is intentionally preserved so aim freshness remains strict;
    // callers may still use the newer camera for drawing.
    bool refresh_camera(Frame&,float width,float height,std::uint64_t timestamp_ms);
    bool strict_atomic_pose() const { return provider_.strict_atomic_pose; }
    const std::string& error() const { return error_; }
    // A saved copy of the last read(), with no provider or target reads.
    // Copy this on the sampling thread before handing it to another thread.
    ReaderDiagnostics diagnostics() const { return diagnostics_; }
private:
    MemoryRead memory_;
    SceneProvider provider_;
    struct CachedActor {
        std::array<Joint,kBoneCount> joints{};
        std::array<std::uint64_t,kBoneCount> sampled_ms{};
        // Strict (algorithm/UDP) providers can commit a frame while one
        // actor's pose is temporarily unavailable. Keep the last verified
        // visual pose separately from the current actor metadata so a single
        // missed pose does not turn that actor into a one-frame flash.
        std::optional<Vec3> drawing_root;
        std::uint32_t network_id=0;
        std::uint64_t coordinate_timestamp_ms=0;
        std::uint64_t coordinate_visual_grace_ms=0;
        std::uint64_t pose_frame_ms=0;
    };
    std::unordered_map<std::uint64_t,CachedActor> last_actors_;
    std::uint64_t cache_world_id_=0,cache_game_id_=0;
    FactionSelection cache_faction_=FactionSelection::Opposite;
    std::string error_;
    ReaderDiagnostics diagnostics_{};
    std::array<std::uint64_t,kReaderRejectReasonCount> core_rejections_{};
};
} // namespace cfm
