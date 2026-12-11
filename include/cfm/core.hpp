#pragma once
#include "cfm/gyro.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace cfm {
struct CoverSnapshot;
struct Vec2 { float x = 0, y = 0; };
struct Vec3 { float x = 0, y = 0, z = 0; };
// Row-major view-projection matrix; clip = matrix * column(world, 1).
// A provider using Unity column-major memory must transpose on import.
struct Matrix4 { std::array<float, 16> v{}; };
enum class Bone : std::uint8_t {
    // Chest is the legacy slot for b_Spine (lower torso), not the aim point.
    Head, Neck, Chest, Pelvis,
    LeftShoulder, LeftUpperArm, LeftForearm, LeftHand,
    RightShoulder, RightUpperArm, RightForearm, RightHand,
    LeftThigh, LeftCalf, LeftFoot,
    RightThigh, RightCalf, RightFoot,
    // Foot is the ankle joint; toes extend the animated foot beyond it.
    LeftToes, RightToes, Count
};
constexpr std::size_t kBoneCount = static_cast<std::size_t>(Bone::Count);
struct Joint { Vec3 world{}; bool valid = false; };
struct Vital { float current = 0, maximum = 0; };
enum class MotionSource : std::uint8_t { Local, Recovered, Udp };
// A verified root observation, not an animated joint or a visual-cache age.
struct MotionSample {
    Vec3 position{};
    std::uint64_t timestamp_ms=0,sequence=0;
    std::array<std::uint64_t,3> identity{};
    MotionSource source=MotionSource::Local;
};
struct Actor {
    std::uint64_t id = 0;
    bool alive = false, enemy = false;
    // Runtime classification is retained for modes whose targets are NPC
    // training dummies rather than network players.
    std::int32_t camp = 0;
    float distance = 0;
    // Missing memory reads stay absent; never invent a full health/armor bar.
    std::optional<Vital> health, armor;
    std::string name;
    std::array<Joint, kBoneCount> joints{};
    // Nonzero only for current-session UDP coordinates. Their receive time
    // must not be renewed by pose sampling, frame copy, or camera refresh.
    std::uint32_t network_id=0;
    std::uint64_t coordinate_timestamp_ms=0;
    // Renderer-only age budget selected from the last verified network
    // sample. Static actors can use a longer visual hold because the server
    // may omit unchanged coordinates; aim/trigger ignore this field.
    std::uint64_t coordinate_visual_grace_ms=0;
    // Set by a strict provider when it proved that this pawn's identity was
    // rebound or removed. A visual continuity cache must not put the previous
    // player's pose back on such an actor.
    bool pose_identity_invalid=false;
    // Current verified ground/root anchor for the fixed-proportion body box.
    // This is not an animated joint or an aim point; absent/rejected samples
    // never infer a root from limb extrema or reuse the preceding frame.
    std::optional<Vec3> drawing_root;
    std::optional<MotionSample> motion;
};
enum class WeaponType : std::int32_t {
    None=0, Main=1, Sidearm=2, Melee=3, Throwable=4, Special=5, Tactical=6
};
struct SmokeVolume { Vec3 center{}; float radius=0; };
struct SmokeSnapshot {
    std::uint64_t world_id=0,game_id=0,timestamp_ms=0;
    std::vector<SmokeVolume> volumes;
};
// Which camp is eligible for drawing and target selection.  The UI exposes
// only explicit camps so a side switch cannot silently change the target set.
// Opposite is retained as a legacy wire value solely so old config files and
// providers can still be decoded and migrated; new instances never use it.
enum class FactionSelection : std::uint8_t {
    Opposite = 0,
    Defender = 1,
    Infiltrator = 2
};
const char* FactionSelectionName(FactionSelection);
std::int32_t FactionCamp(FactionSelection);
// Classify an actor against the local camp recorded on a Frame.  The final
// parameter is only a compatibility fallback for providers that predate
// Frame::local_camp; live providers always pass a verified camp.
bool ActorMatchesFaction(const Actor&, std::int32_t local_camp, bool free_for_all,
                         FactionSelection, bool provider_enemy = false);
// Deterministic centre of the current firing cone, before per-shot random
// spread. It is not a prediction of the next random bullet or a cached impact.
struct BallisticSnapshot {
    std::uint64_t world_id=0,game_id=0,timestamp_ms=0,pawn_id=0,weapon_id=0,component_id=0;
    Vec3 direction{};
    Vec2 recoil_degrees{}; // native PunchAngleX/Y, for diagnostics only
    // Verified local weapon shot-counter field.  The Paradise backend can
    // observe writes to this field with an ARM64 hardware watchpoint; zero
    // means the current reader did not expose a safe counter address.
    std::uint64_t shot_counter_address=0;
    // The local firing component may be stable while release-to-fire,
    // recoil or aim rotation changes between captures. Such a snapshot
    // carries identity only; it must never supply a ballistic aim direction.
    bool direction_valid=true;
};
struct RosterDiagnostics {
    std::uint32_t raw_entries=0,self_excluded=0,nonlocal_marker_retained=0,nonlocal_marker_with_pose=0;
    bool controller_known=false,marker_differs=false;
};
struct Frame {
    std::uint64_t timestamp_ms = 0;
    bool valid = false;
    // Records the roster interpretation used by this snapshot.
    bool free_for_all = false;
    FactionSelection faction_selection = FactionSelection::Opposite;
    // The local player's camp as read from the same scene snapshot as the
    // roster.  Zero means that the game is between team states (or that the
    // provider does not expose a local camp); it is deliberately not treated
    // as a real team.  Keeping this on the frame lets the reader reclassify
    // an already sampled roster after an in-match side switch without
    // discarding the UDP/session identity.
    std::int32_t local_camp = 0;
    bool observer_or_replay = false;
    // Counts are diagnostic only.  Indexes 1 and 2 are the two playable
    // camps; index 3 is the observer/replay value seen during transitions.
    std::array<std::uint32_t, 7> camp_counts{};
    std::uint64_t world_id=0,game_id=0,physics_scene=0;
    std::shared_ptr<const CoverSnapshot> cover;
    // Absent means unknown, not clear. An empty verified snapshot means no smoke.
    std::optional<SmokeSnapshot> smoke;
    std::optional<BallisticSnapshot> ballistic;
    const char* ballistic_read_stage="not-requested";
    // Current controlled pawn for roster exclusion, independent of weapon
    // reads. LocalActions may clear local_pawn_id without making us a target.
    std::uint64_t local_actor_id=0;
    std::uint64_t local_pawn_id=0,local_weapon_id=0;
    // Counts only; decoder/controller addresses are not exported in telemetry.
    std::optional<RosterDiagnostics> roster_diagnostics;
    float width = 0, height = 0, horizontal_fov = 0;
    Matrix4 view_projection{};
    // Local input/weapon state belongs to this actor snapshot. Missing reads
    // stay unknown; camera refreshes never renew these values or their age.
    std::optional<WeaponType> weapon_type;
    std::optional<bool> firing, scoped;
    // A short shot observed between reads is eligible for one gyro update.
    // Camera-only refreshes must neither repeat nor extend that event.
    std::optional<std::uint64_t> fire_pulse;
    std::vector<Actor> actors;
};
inline bool IsLocalActor(const Frame& frame,const Actor& actor) {
    return actor.id&&(actor.id==frame.local_actor_id||actor.id==frame.local_pawn_id);
}
struct Segment { Vec2 from{}, to{}; };
struct Rect { Vec2 min{}, max{}; };
struct HeadMarker {
    Vec2 center{};
    // Radius is derived from the projected head-to-neck size, not from the
    // display resolution.  Far-away actors therefore get a smaller marker.
    // The centre is offset beyond the head joint, away from the neck, to
    // keep the skeleton stroke outside the displayed head ring.
    // The hollow white ring is enlarged by 25%, independently of the body.
    // Head targeting uses this same centre, including with drawing hidden.
    float radius = 0;
};
enum class BarKind { Health, Armor };
struct Bar { Rect bounds{}; float fraction = 0; BarKind kind = BarKind::Health; };
enum class LabelPlacement { Above, Below };
struct Label {
    Vec2 anchor{};
    std::string text;
    LabelPlacement placement = LabelPlacement::Above;
    float size_pixels = 14;
};
struct Drawing {
    std::vector<Segment> skeleton, top_lines;
    std::vector<Rect> boxes;
    // Explicit head markers keep the semantic head visible even when the
    // head-to-neck segment is short at the current camera distance.
    std::vector<HeadMarker> head_markers;
    std::vector<Bar> bars;
    std::vector<Label> labels;
};
struct DrawConfig {
    bool skeleton = true, boxes = true, top_lines = true;
    bool health = true, armor = true, names = true, distances = true, enemy_count = true;
    bool free_for_all = false;
    FactionSelection faction = FactionSelection::Defender;
};
enum class AimPart { Head, Chest, Abdomen, Nearest };
enum class AimTrigger { Always, Fire, Scope, ScopeOrFire };
enum class AimPriority { Crosshair, Distance };
// The three weapon families exposed by the aim page.  Throwable/special
// weapons intentionally fall back to the main-weapon profile because they do
// not have a dedicated aim profile in the game reader.
enum class AimWeaponProfile : std::uint8_t { Main, Sidearm, Melee };
struct AimWeaponConfig {
    AimPart part = AimPart::Head;
    AimTrigger trigger = AimTrigger::Always;
    AimPriority priority = AimPriority::Crosshair;
    bool cover_check = false;
    bool smoke_check = false;
    bool ballistic_aim = false;
    bool curve_aim = false;
    float radius_pixels = 220;
    float max_distance = 300;
    std::uint64_t max_frame_age_ms = 150;
    GyroConfig gyro{};
};
struct AimConfig {
    bool enabled = false;
    bool show_radius = false;
    bool cover_check = false;
    bool smoke_check = false;
    bool ballistic_aim = false;
    bool curve_aim = false;
    AimPart part = AimPart::Head;
    AimTrigger trigger = AimTrigger::Always;
    AimPriority priority = AimPriority::Crosshair;
    float radius_pixels = 220, max_distance = 300;
    std::uint64_t max_frame_age_ms = 150;
    GyroConfig gyro{};
    // Legacy fields above remain the compatibility/default profile for old
    // config files and callers. New files persist independent profiles here.
    std::array<AimWeaponConfig,3> weapon_profiles{};
    bool weapon_profiles_initialized = false;

    static AimWeaponProfile ProfileFor(WeaponType) noexcept;
    static const char* WeaponProfileName(AimWeaponProfile) noexcept;
    AimWeaponConfig WeaponProfile(AimWeaponProfile) const;
    AimWeaponConfig& EditWeaponProfile(AimWeaponProfile);
    void InitializeWeaponProfiles();
    // Keep the legacy single-profile fields coherent with the main-weapon
    // profile so older callers and saved settings continue to observe the
    // selected primary-weapon values after editing the new UI.
    void SyncLegacyFromMainProfile();
    // Return a full AimConfig with the selected weapon's adjustable fields
    // overlaid. Global enable/show-radius stay global across weapon profiles.
    AimConfig ForWeapon(std::optional<WeaponType>) const;
};
// Synchronous local-ray direction replacement, separate from gyro aiming.
enum class TrackingTrigger : std::uint8_t {
    CpuHardwareBreakpoint = 0,
    FirePulse = 1, // Legacy configuration value; migrated, never executed.
};
const char* TrackingTriggerName(TrackingTrigger) noexcept;
struct TrackingConfig {
    bool enabled = false;
    bool show_range = false;
    bool cover_check = true;
    bool smoke_check = true;
    bool prediction_enabled = false;
    int prediction_adjust_ms = 0;
    TrackingTrigger trigger = TrackingTrigger::CpuHardwareBreakpoint;
    AimTrigger activation = AimTrigger::Always;
    AimPart part = AimPart::Chest;
    AimPriority priority = AimPriority::Crosshair;
    float range_pixels = 220;
    float max_distance = 300;
    int probability_percent = 100;
    int hold_ms = 150; // Legacy key, now target freshness (never gyro hold).
};
struct Target {
    std::uint64_t id = 0; Vec2 screen{}; float center_distance = 0;
    Vec3 world{};
    const char* point_name="selected";
    bool cover_fallback=false;
};

std::optional<Vec2> Project(const Matrix4&, Vec3, float width, float height);
bool ClipSegment(Segment&, float width, float height);
Drawing BuildDrawing(const Frame&, const DrawConfig&);
// Counts the scene roster, including off-screen actors; the caller checks age.
std::size_t CountDrawActors(const Frame&, const DrawConfig&);
bool AimTriggered(const Frame&, AimTrigger);
const char* AimPartName(AimPart);
const char* AimTriggerName(AimTrigger);
const char* AimPriorityName(AimPriority);
const char* AimWeaponProfileName(AimWeaponProfile);
std::optional<Target> SelectTarget(const Frame&, const AimConfig&,std::uint64_t now_ms=0);
Frame DemoFrame(float width, float height, std::uint64_t now_ms);

// The writer receives (x, y, enable). A pending stop is retried after failures.
// Demo mode never constructs this with a physical driver writer.
class AimController {
public:
    using Writer = std::function<bool(float, float, bool)>;
    explicit AimController(Writer writer);
    ~AimController();
    AimController(const AimController&) = delete;
    AimController& operator=(const AimController&) = delete;
    bool update(const Frame&, const AimConfig&, std::uint64_t now_ms);
    bool stop();
    const std::optional<Target>& target() const { return target_; }
    float curve_angle_radians() const { return curve_angle_; }
private:
    struct CurveState {
        // World, game, local pawn, local weapon, target actor.
        std::array<std::uint64_t,5> identity{};
        WeaponType weapon_type = WeaponType::None;
        AimPart part = AimPart::Head;
        bool ballistic_active = false;
        float width = 0, height = 0;
        std::uint64_t last_update_ms = 0;
        float start_distance = 0, progress = 0;
        std::array<float,3> bends{};
    };
    GyroOutput curve_output(GyroOutput, const Frame&, const AimConfig&, std::uint64_t);
    Writer writer_;
    bool active_ = false;
    std::optional<std::uint64_t> consumed_fire_pulse_;
    std::optional<Target> target_;
    std::optional<CurveState> curve_;
    std::minstd_rand curve_random_;
    float curve_angle_ = 0;
};
} // namespace cfm
