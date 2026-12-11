#pragma once
#include <cstdint>

namespace cfm {

// The UI thread owns this policy. Times use the same monotonic millisecond
// clock as the sampler; no device access or waiting happens here.
class SessionRetryPolicy {
public:
    // Call once when an established session is lost, not after every failed
    // bind. A missing process is then looked up at most once per second.
    void Lost(std::uint64_t now_ms) noexcept {
        Succeeded();
        next_poll_ms_=now_ms+1000;
    }

    // Consumes the lookup slot, including when no process is found.
    bool Poll(std::uint64_t now_ms) noexcept {
        if(now_ms<next_poll_ms_)return false;
        next_poll_ms_=now_ms+1000;
        return true;
    }

    // A newly observed PID can bypass the previous process's bind backoff.
    // ProcessIdentityGate must still establish its actual start-time identity.
    bool ShouldBind(int pid,std::uint64_t now_ms) const noexcept {
        return pid>0&&(pid!=failed_pid_||now_ms>=next_bind_ms_);
    }

    void Failed(int pid,std::uint64_t now_ms) noexcept {
        if(pid<=0)return;
        if(pid!=failed_pid_)failures_=0;
        failed_pid_=pid;
        if(failures_<3)++failures_;
        const std::uint64_t delay_ms=failures_==1?1000:failures_==2?2000:5000;
        next_bind_ms_=now_ms+delay_ms;
    }

    void Succeeded() noexcept {
        failed_pid_=0;
        failures_=0;
        next_bind_ms_=0;
    }

private:
    std::uint64_t next_poll_ms_=0,next_bind_ms_=0;
    int failed_pid_=0;
    unsigned failures_=0;
};

} // namespace cfm
