#pragma once
#include "cfm/reader.hpp"
#include "cfm/ballistic.hpp"
#include "cfm/process_identity.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

namespace cfm {
inline constexpr int kSceneSamplingFpsCap=60;
inline constexpr std::uint64_t kVisualFrameHoldMs=350;

// Reading the Unity object graph is much more expensive than drawing the
// already-projected frame (the verified name-tree walk touches hundreds of
// remote reads per actor). Keep that work off the EGL/UI thread so a slow or
// transient /proc/PID/mem read cannot turn the overlay into a 10 FPS layer.
class LiveSampler {
public:
    struct Stats {
        std::array<std::uint64_t,kBallisticReadStages.size()> ballistic_stages{};
        std::uint64_t smoke_requested_samples=0,smoke_collected_samples=0;
        std::uint64_t ballistic_requested_samples=0,ballistic_collected_samples=0;
        std::uint64_t attempts=0,successes=0,slow_reads_100ms=0;
        double total_ms=0,last_ms=0,max_ms=0;
        cfm::ReaderDiagnostics diagnostics{};
    };
    void start(cfm::GameReader& reader, float width, float height,int frame_rate,bool all_actors,
               cfm::FactionSelection faction,
               std::shared_ptr<cfm::ProcessIdentityGate> identity) {
        stop();
        reader_ = &reader;
        identity_=std::move(identity);
        width_.store(width, std::memory_order_relaxed);
        height_.store(height, std::memory_order_relaxed);
        all_actors_.store(all_actors,std::memory_order_relaxed);
        faction_.store(static_cast<int>(faction),std::memory_order_relaxed);
        auxiliary(false,false);
        stop_.store(false, std::memory_order_release);
        set_frame_rate(frame_rate);
        worker_ = std::thread([this] { run(); });
    }

    void resize(float width, float height) {
        width_.store(width, std::memory_order_relaxed);
        height_.store(height, std::memory_order_relaxed);
    }

    void draw_all_actors(bool enabled) {
        all_actors_.store(enabled,std::memory_order_relaxed);
    }

    void draw_faction(cfm::FactionSelection faction) {
        faction_.store(static_cast<int>(faction),std::memory_order_relaxed);
    }

    // Publish the final UI request once. Never pulse this off before an
    // unchanged request: the sampler can start in that temporary gap.
    void auxiliary(bool smoke,bool ballistic) {
        auxiliary_.store((smoke?1u:0u)|(ballistic?2u:0u),std::memory_order_relaxed);
    }

    void set_frame_rate(int frame_rate) {
        // Scene/pose sampling is deliberately independent from render FPS.
        // A high-refresh renderer still consumes the most recent verified
        // sample, while the overrun guard prevents a slow hierarchy walk from
        // becoming a busy loop that starves the game and UDP capture.
        const int sampling_fps=std::clamp(frame_rate,30,kSceneSamplingFpsCap);
        period_ns_.store(1000000000LL/sampling_fps,std::memory_order_relaxed);
    }

    bool snapshot(cfm::Frame& frame, std::string& error,Stats& stats) const {
        std::lock_guard<std::mutex> lock(mutex_);
        stats=stats_;
        if (!have_frame_) {
            frame = {};
            error = error_;
            return false;
        }
        frame = latest_;
        error = error_;
        return true;
    }

    void stop() {
        stop_.store(true, std::memory_order_release);
        if (worker_.joinable()) worker_.join();
        reader_ = nullptr;
        identity_.reset();
        std::lock_guard<std::mutex> lock(mutex_);
        latest_={};stats_={};error_.clear();have_frame_=false;last_success_timestamp_ms_=0;
    }

    ~LiveSampler() { stop(); }

private:
    static std::uint64_t Now() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void run() {
        // Keep the actor walk responsive enough for a high-refresh panel while
        // leaving a small scheduling gap for the game and input dispatcher.
        // The renderer remains independent and can present at the display
        // rate even when a complete hierarchy walk takes longer.
        auto next_sample=std::chrono::steady_clock::now()+
            std::chrono::nanoseconds(period_ns_.load(std::memory_order_relaxed));
        while (!stop_.load(std::memory_order_acquire)) {
            if(identity_&&!identity_->Check()){
                std::lock_guard<std::mutex> lock(mutex_);
                latest_={};have_frame_=false;last_success_timestamp_ms_=0;
                error_="游戏进程已退出或身份发生变化";break;
            }
            cfm::Frame next;
            const auto begin=std::chrono::steady_clock::now();
            const auto timestamp = Now();
            const auto auxiliary=auxiliary_.load(std::memory_order_relaxed);
            const bool smoke_requested=auxiliary&1u,ballistic_requested=auxiliary&2u;
            const bool ok = reader_ && reader_->read(
                next, width_.load(std::memory_order_relaxed),
                height_.load(std::memory_order_relaxed), timestamp,
                all_actors_.load(std::memory_order_relaxed),
                smoke_requested,ballistic_requested,
                static_cast<cfm::FactionSelection>(faction_.load(std::memory_order_relaxed)));
            if(identity_&&!identity_->Check()){
                std::lock_guard<std::mutex> lock(mutex_);
                latest_={};have_frame_=false;last_success_timestamp_ms_=0;
                error_="游戏进程已退出或身份发生变化";break;
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                ++stats_.attempts;
                stats_.smoke_requested_samples+=smoke_requested;
                stats_.ballistic_requested_samples+=ballistic_requested;
                stats_.smoke_collected_samples+=ok&&next.smoke.has_value();
                stats_.ballistic_collected_samples+=ok&&next.ballistic.has_value();
                const auto stage=!ballistic_requested?"not-requested":(!ok?"scene-unavailable":next.ballistic_read_stage);
                for(std::size_t i=0;i<kBallisticReadStages.size();++i)
                    if(!std::strcmp(stage,kBallisticReadStages[i])){++stats_.ballistic_stages[i];break;}
                stats_.last_ms=std::chrono::duration<double,std::milli>(
                    std::chrono::steady_clock::now()-begin).count();
                stats_.total_ms+=stats_.last_ms;
                stats_.max_ms=std::max(stats_.max_ms,stats_.last_ms);
                if(stats_.last_ms>100.0)++stats_.slow_reads_100ms;
                if(reader_)stats_.diagnostics=reader_->diagnostics();
                if (ok) {
                    ++stats_.successes;
                    latest_ = std::move(next);
                    have_frame_ = true;
                    last_success_timestamp_ms_=latest_.timestamp_ms;
                    error_.clear();
                } else if (reader_) {
                    error_ = reader_->error();
                    // A side switch briefly invalidates the local-camp gate
                    // while the world, roster and UDP session remain valid.
                    // Keep the last complete frame for a very small bounded
                    // interval so the renderer does not turn one transition
                    // sample into a visible zero-person flash.  The frame's
                    // original timestamp is preserved; no UDP coordinate is
                    // renewed and any real scene/PID/session failure still
                    // clears immediately.
                    const auto diagnostics=reader_->diagnostics();
                    constexpr std::uint64_t kCampTransitionHoldMs=500;
                    const auto& stage=diagnostics.last.scene_failure_stage;
                    const bool transition_stage=stage=="controller"||stage=="controller_pawn"||
                        stage=="local_camp_read"||stage=="local_camp_value"||
                        stage=="roster_header_or_camera"||stage=="final_controller"||stage=="final_camera"||
                        stage.rfind("protected_fields.",0)==0||stage.rfind("final_protected_fields.",0)==0;
                    const bool camp_transition=reader_->strict_atomic_pose() &&
                        diagnostics.last.last_reject==cfm::ReaderRejectReason::Scene &&
                        transition_stage &&
                        have_frame_ && timestamp>=last_success_timestamp_ms_ &&
                        timestamp-last_success_timestamp_ms_<=kCampTransitionHoldMs;
                    // Keep the last complete strict-atomic frame for a short
                    // visual grace even when the failure is not one of the
                    // explicitly classified camp/replay stages.  In live
                    // matches a single /proc read, pose retry, or UDP drain
                    // can miss a sampling turn; publishing an empty frame at
                    // that point is the visible one-frame flash users report.
                    // The timestamp remains the original successful sample,
                    // and main.cpp rejects it for aim/trigger once it exceeds
                    // their much smaller freshness windows.
                    const auto failure_now=Now();
                    const bool visual_hold=reader_->strict_atomic_pose()&&have_frame_&&
                        latest_.valid&&last_success_timestamp_ms_&&
                        failure_now>=last_success_timestamp_ms_&&
                        failure_now-last_success_timestamp_ms_<=kVisualFrameHoldMs;
                    if(!camp_transition&&!visual_hold){
                        latest_={};have_frame_=false;last_success_timestamp_ms_=0;
                    }
                }
            }
            const auto end=std::chrono::steady_clock::now();
            const auto period=std::chrono::nanoseconds(period_ns_.load(std::memory_order_relaxed));
            // Preserve the requested cadence when reads fit inside the
            // budget.  If a read overruns (for example while the game is
            // switching scenes), skip missed slots and wait one full period
            // before retrying instead of spinning back-to-back at 100% CPU.
            if (end>=next_sample) next_sample=end+period;
            std::this_thread::sleep_until(next_sample);
            next_sample+=period;
        }
    }

    cfm::GameReader* reader_ = nullptr;
    std::shared_ptr<cfm::ProcessIdentityGate> identity_;
    std::atomic<bool> stop_{true};
    std::atomic<float> width_{0};
    std::atomic<float> height_{0};
    std::atomic<bool> all_actors_{false};
    std::atomic<int> faction_{static_cast<int>(cfm::FactionSelection::Defender)};
    std::atomic<unsigned> auxiliary_{0};
    std::thread worker_;
    mutable std::mutex mutex_;
    cfm::Frame latest_;
    Stats stats_;
    std::uint64_t last_success_timestamp_ms_=0;
    std::atomic<std::int64_t> period_ns_{16666666};
    std::string error_;
    bool have_frame_ = false;
};
} // namespace cfm
