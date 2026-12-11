#pragma once

#include "cfm/paradise_protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace cfm {

// Small interface around the supplied Paradise library.  Keeping the vendor
// object behind this boundary lets host tests exercise the same attach checks
// without loading its Android-only static archive.
// 待对接：厂商静态库已移除；原生工厂在 src/paradise_native.cpp 中返回空会话，
// 接入真实驱动时替换该工厂实现即可，本接口与调用方无需改动。
class ParadiseApi {
public:
    virtual ~ParadiseApi() = default;
    virtual void initialize(int pid) = 0;
    virtual std::uint64_t module_base(const char* name) = 0;
    virtual std::uint64_t get_main_thread_elf0(int pid) = 0;
    virtual std::uint64_t get_thread_tpidr_el0(int tid) = 0;
    virtual bool read(std::uint64_t address, void* buffer, std::size_t size) = 0;
    virtual bool gyro(float x, float y, bool enable) = 0;
    virtual bool touch_initialize() { return false; }
    virtual bool touch_raw(int, std::uint32_t, std::uint32_t, bool) { return false; }
    virtual bool hwbp_set(const paradise_hwbp_point_config*, std::size_t) { return false; }
    virtual bool hwbp_remove() { return false; }
    virtual bool hwbp_get_config(paradise_hwbp_config*) { return false; }
    virtual bool hwbp_get_records(std::uint32_t, std::uint32_t,
                                  paradise_hwbp_record*, std::uint32_t,
                                  std::uint32_t*) { return false; }
    virtual bool hwbp_set_record(std::uint32_t, std::uint32_t,
                                  const paradise_hwbp_record*) { return false; }
    virtual bool hwbp_clear_records(std::int32_t = -1) { return false; }
};

using ParadiseFactory = std::function<std::unique_ptr<ParadiseApi>()>;

// A Paradise attachment is usable only after a target-specific module lookup
// and ARM64 ELF read succeed.  Gyro availability remains a separate state,
// because its ioctl is independent of the memory-read protocol.
class ParadiseDriver {
public:
    explicit ParadiseDriver(ParadiseFactory factory,
                            std::string probe_module = "libil2cpp.so");
    ~ParadiseDriver();
    ParadiseDriver(const ParadiseDriver&) = delete;
    ParadiseDriver& operator=(const ParadiseDriver&) = delete;

    bool attach(int pid);
    bool read(std::uint64_t address, void* buffer, std::size_t size);
    std::uint64_t module_base(const char* name);
    std::uint64_t get_main_thread_elf0();
    std::uint64_t get_thread_tpidr_el0(int tid);

    bool connect_gyro();
    bool gyro(float x, float y, bool enable);
    bool gyro_ready() const;
    bool connect_touch();
    bool touch_raw(int slot,std::uint32_t x,std::uint32_t y,bool down);
    bool touch_ready() const;

    // The vendor breakpoint table is global. Only manipulate points installed
    // by this attachment, and never replace another process's configuration.
    bool hwbp_set(const paradise_hwbp_point_config* points,std::size_t point_count);
    bool hwbp_remove();
    bool hwbp_get_config(paradise_hwbp_config* config_out);
    bool hwbp_get_records(std::uint32_t point_index,std::uint32_t start_index,
                          paradise_hwbp_record* records,std::uint32_t capacity,
                          std::uint32_t* count_out);
    bool hwbp_set_record(std::uint32_t point_index,std::uint32_t record_index,
                          const paradise_hwbp_record* record);
    bool hwbp_clear_records(std::int32_t point_index=-1);

    void detach();
    bool ready() const;
    std::string error() const;

private:
    bool fail_locked(const std::string& message);
    bool owns_hwbp_locked(const paradise_hwbp_config&) const;
    bool remove_hwbp_locked();
    void detach_locked() noexcept;

    ParadiseFactory factory_;
    std::string probe_module_;
    mutable std::mutex mutex_;
    std::unique_ptr<ParadiseApi> api_;
    std::string error_;
    int pid_ = 0;
    bool ready_ = false;
    bool gyro_ready_ = false;
    bool gyro_active_ = false;
    bool touch_ready_ = false;
    std::uint16_t touch_pending_ = 0;
    bool hwbp_active_ = false;
    paradise_hwbp_config hwbp_owned_{};
};

}  // namespace cfm
