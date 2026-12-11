#pragma once
#include "cfm/core.hpp"
#include "cfm/reader.hpp"
#include "cfm/selected_driver.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace cfm {
inline constexpr std::array<const char*,20> kTrackingSelectionGates{{
    "not-evaluated","configuration","frame-invalid","observer-or-replay","frame-future","frame-stale",
    "ballistic","weapon","activation","cover-unavailable","smoke-unavailable","no-eligible-target","target-stale",
    "target-filtered","target-geometry","camera-or-point","direction","lease-expired","prediction-filtered","ready"}};
inline unsigned TrackingRecordRetryDelay(unsigned failures){
    return failures>=6?500:(20u<<((failures?failures:1)-1));
}
struct TrackingSolution {
    Target target;
    Vec3 origin{},direction{};
    std::uint64_t expires_ms=0;
};
struct TrackingSolveDiagnostics {
    const char* gate="not-evaluated";
    const char* message="等待追踪采样";
    std::uint64_t frame_age_ms=0,newest_coordinate_age_ms=0;
    std::uint32_t eligible_targets=0,fresh_targets=0;
    bool has_coordinate_age=false;
    bool cover_ready=false,smoke_ready=false,cover_fallback=false;
    bool fire_component_ready=false,ballistic_direction_ready=false;
    bool activation_ready=false;
    const char* point_name="none";
};
std::optional<TrackingSolution> SolveTracking(const Frame&,const TrackingConfig&,std::uint64_t now_ms,
                                             TrackingSolveDiagnostics* diagnostics=nullptr);
// Only for a solution freshly admitted by SolveTracking for the same target.
// Revalidate the actual retained ray, not just the new point's visibility.
bool CanReuseTrackingDirection(const Frame&,const TrackingConfig&,const TrackingSolution&,Vec3 direction);

struct TrackingPredictionStatus {
    const char* stage="disabled";
    bool applied=false;
    unsigned intervals=0;
    double lead_ms=0,speed=0;
};
class TrackingPredictor {
public:
    void reset();
    void observe(const Frame&,std::uint64_t now_ms);
    // Call only after SolveTracking accepted the current, unpredicted target.
    // Missing motion falls back to that target; a blocked predicted ray fails.
    bool apply(const Frame&,const TrackingConfig&,TrackingSolution&,TrackingPredictionStatus&) const;
private:
    struct History {
        MotionSample sample;
        std::uint32_t network_id=0;
        std::uint64_t seen_frame=0;
        Vec3 velocity{};
        unsigned intervals=0;
        double interval_ms=0;
        const char* stage="warming";
    };
    std::unordered_map<std::uint64_t,History> history_;
    std::array<std::uint64_t,4> session_{};
    std::uint64_t frame_ms_=0,evaluation_ms_=0;
};

struct TrackingStatus {
    bool supported=false,armed=false,active=false;
    std::uint64_t hits=0,accepted=0,rejected=0,verified=0;
    std::uint64_t target=0,watch_address=0,last_event_count=0,last_event_ms=0;
    std::uint64_t expires_ms=0,lease_timeouts=0;
    double max_update_ms=0;
    const char* runtime_gate="not-evaluated";
    std::uint64_t updates=0,retry_waits=0,publish_attempts=0,publish_expired=0,publish_failures=0,record_failures=0;
    std::uint64_t binding_only_updates=0;
    std::uint64_t direction_updates_avoided=0;
    double max_publish_ms=0;
    const char* record_stage="not-checked";
    const char* last_record_failure="none";
    unsigned record_failure_streak=0;
    std::array<std::uint64_t,kTrackingSelectionGates.size()> selection_counts{};
    TrackingSolveDiagnostics selection;
    TrackingPredictionStatus prediction;
    std::string message="追踪默认关闭";
};

// Owns only a local-component READ watchpoint. No gyro/touch/camera writer
// is accepted or called. The lease thread revokes it if rendering stalls.
class BulletTrackingRuntime {
public:
    explicit BulletTrackingRuntime(SelectedDriver&);
    ~BulletTrackingRuntime();
    BulletTrackingRuntime(const BulletTrackingRuntime&)=delete;
    BulletTrackingRuntime& operator=(const BulletTrackingRuntime&)=delete;
    void update(const TrackingConfig&,const Frame&,std::uint64_t now_ms,
                bool allowed,int pid,std::uint64_t base,const MemoryRead&);
    void reset();
    TrackingStatus status() const;
private:
    enum class PublishResult { Ready, Expired, DriverFailure };
    bool disarm_locked(const std::string& reason);
    bool poll_locked(std::uint64_t now_ms);
    PublishResult publish_locked(const TrackingSolution&,bool redirect);
    bool verify_site_locked(const Frame&,int,std::uint64_t,const MemoryRead&);
    bool probability_locked(int percent);
    void lease_loop();

    SelectedDriver& driver_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::thread lease_;
    bool stopping_=false,cleanup_pending_=false,decision_ready_=false,decision_=false;
    TrackingStatus status_;
    int pid_=0,probability_=100;
    std::uint64_t base_=0,world_=0,game_=0,pawn_=0,weapon_=0,component_=0;
    std::uint64_t random_=0,last_hits_=0,last_verified_=0,retry_ms_=0;
    std::uint64_t retry_frame_ms_=0;
    bool require_fresh_retry_=false;
    Vec3 direction_{};
    TrackingPredictor predictor_;
};
} // namespace cfm
