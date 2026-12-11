#pragma once

#include "cfm/paradise_driver.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace cfm {

// All live memory reads are routed through the choice made in the terminal
// menu.  ProcReader deliberately lives outside this type as an explicit
// diagnostic backend, so it cannot become an accidental driver fallback.
// The shipped overlay intentionally has a single memory backend.  Keeping
// the selection type (rather than sprinkling ParadiseDriver throughout the
// reader) preserves the small facade used by the UI and by host tests while
// preventing a stale/unsupported backend from being selected at runtime.
enum class SelectedDriverKind { Paradise };

const char* SelectedDriverName(SelectedDriverKind kind);

class SelectedDriver {
public:
    explicit SelectedDriver(SelectedDriverKind kind,
                            ParadiseFactory paradise_factory = {});
    ~SelectedDriver();
    SelectedDriver(const SelectedDriver&) = delete;
    SelectedDriver& operator=(const SelectedDriver&) = delete;

    // attach() includes the target-specific module lookup and ARM64 ELF
    // validation provided by every backend implementation.
    bool attach(int pid);
    // A failed read clears the whole supplied output buffer on every backend.
    bool read(std::uint64_t address, void* buffer, std::size_t size);
    std::uint64_t module_base(const char* name);
    std::uint64_t get_main_thread_elf0();
    std::uint64_t get_thread_tpidr_el0(int tid);

    bool connect_gyro();
    bool gyro(float x, float y, bool enable);
    bool gyro_ready() const;
    bool touch_supported() const;
    bool connect_touch();
    bool touch_raw(int slot,std::uint32_t x,std::uint32_t y,bool down);
    bool touch_ready() const;
    bool hwbp_set(const paradise_hwbp_point_config* points,std::size_t point_count);
    bool hwbp_remove();
    bool hwbp_get_config(paradise_hwbp_config* config_out);
    bool hwbp_get_records(std::uint32_t point_index,std::uint32_t start_index,
                          paradise_hwbp_record* records,std::uint32_t capacity,
                          std::uint32_t* count_out);
    bool hwbp_set_record(std::uint32_t point_index,std::uint32_t record_index,
                          const paradise_hwbp_record* record);
    bool hwbp_clear_records(std::int32_t point_index=-1);
    bool read_fallthrough() const;
    bool ready() const;
    // Snapshot of the latest failure; successful reads do not clear it.
    std::string error() const;
    void detach();

private:
    // Called only while mutex_ is held.
    bool fail(const std::string& message);
    void detach_locked();

    mutable std::mutex mutex_;
    SelectedDriverKind kind_;
    ParadiseFactory paradise_factory_;
    std::unique_ptr<ParadiseDriver> paradise_;
    bool gyro_ready_ = false;
    std::string error_;
};

}  // namespace cfm
