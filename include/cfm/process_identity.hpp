#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <sys/types.h>

namespace cfm {
struct ProcessIdentity {
    pid_t pid=0;
    std::uint64_t starttime_ticks=0;
    std::string cmdline;
};

// Pins a proc directory and latches identity loss until a new Capture. Alive is
// only a fast rejection gate: callers must Check at each work-batch boundary.
// This does not make a separate kernel interface taking a numeric PID atomic.
class ProcessIdentityGate {
public:
    static std::shared_ptr<ProcessIdentityGate> Capture(
        pid_t pid,const std::string& expected_cmdline="com.tencent.tmgp.cf",
        const std::string& proc_root="/proc",std::string* error=nullptr);
    ~ProcessIdentityGate();
    ProcessIdentityGate(const ProcessIdentityGate&)=delete;
    ProcessIdentityGate& operator=(const ProcessIdentityGate&)=delete;

    bool Check();
    bool Alive() const noexcept {return alive_.load(std::memory_order_acquire);}
    const ProcessIdentity& identity() const noexcept {return identity_;}
    std::string error() const;

private:
    ProcessIdentityGate(int directory_fd,ProcessIdentity identity);
    const int directory_fd_;
    const ProcessIdentity identity_;
    std::atomic<bool> alive_{true};
    mutable std::mutex mutex_;
    std::string error_;
};
}
