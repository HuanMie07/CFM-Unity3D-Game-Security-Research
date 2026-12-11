#include "cfm/selected_driver.hpp"

#include <cstring>
#include <utility>

namespace cfm {

const char* SelectedDriverName(SelectedDriverKind kind) {
    (void)kind;
    return "天堂驱动";
}

SelectedDriver::SelectedDriver(SelectedDriverKind kind,
                               ParadiseFactory paradise_factory)
    : kind_(kind), paradise_factory_(std::move(paradise_factory)) {}

SelectedDriver::~SelectedDriver() {
    detach();
}

bool SelectedDriver::fail(const std::string& message) {
    error_ = message;
    return false;
}

bool SelectedDriver::attach(int pid) {
    std::lock_guard<std::mutex> lock(mutex_);
    detach_locked();
    error_.clear();
    if (kind_ != SelectedDriverKind::Paradise)
        return fail("未知驱动选择");
    if (!paradise_factory_)
        return fail("天堂驱动待对接：原生接口未接入");
    paradise_ = std::make_unique<ParadiseDriver>(paradise_factory_);
    if (paradise_->attach(pid)) return true;
    return fail(paradise_->error());
}

bool SelectedDriver::read(std::uint64_t address, void* buffer, std::size_t size) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto failed_read = [&](const std::string& message) {
        if (buffer && size) std::memset(buffer, 0, size);
        return fail(message);
    };
    if (kind_ != SelectedDriverKind::Paradise)
        return failed_read("未知驱动选择");
    if (paradise_ && paradise_->read(address, buffer, size)) return true;
    return failed_read(paradise_ ? paradise_->error() : "天堂驱动未连接");
}

std::uint64_t SelectedDriver::module_base(const char* name) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (kind_ != SelectedDriverKind::Paradise)
        return fail("未知驱动选择"), 0;
    if (!paradise_) {
        fail("天堂驱动未连接");
        return 0;
    }
    const auto base = paradise_->module_base(name);
    if (!base) fail(paradise_->error());
    return base;
}

std::uint64_t SelectedDriver::get_main_thread_elf0() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (kind_ != SelectedDriverKind::Paradise) {
        fail("天堂驱动未连接");
        return 0;
    }
    if (paradise_) {
        const auto value = paradise_->get_main_thread_elf0();
        if (value) return value;
    }
    fail(paradise_ ? paradise_->error() : "天堂驱动未连接");
    return 0;
}

std::uint64_t SelectedDriver::get_thread_tpidr_el0(int tid) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (kind_ != SelectedDriverKind::Paradise) {
        fail("天堂驱动未连接");
        return 0;
    }
    if (paradise_) {
        const auto value = paradise_->get_thread_tpidr_el0(tid);
        if (value) return value;
    }
    fail(paradise_ ? paradise_->error() : "天堂驱动未连接");
    return 0;
}

bool SelectedDriver::connect_gyro() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (kind_ != SelectedDriverKind::Paradise)
        return fail("未知驱动选择");
    gyro_ready_ = paradise_ && paradise_->connect_gyro();
    if (!gyro_ready_) fail(paradise_ ? paradise_->error() : "天堂驱动未连接");
    return gyro_ready_;
}

bool SelectedDriver::gyro(float x, float y, bool enable) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (kind_ != SelectedDriverKind::Paradise)
        return fail("未知驱动选择");
    if (paradise_ && paradise_->gyro(x, y, enable)) return true;
    return fail(paradise_ ? paradise_->error() : "天堂驱动未连接");
}

bool SelectedDriver::gyro_ready() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return kind_ == SelectedDriverKind::Paradise && paradise_ && paradise_->gyro_ready();
}

bool SelectedDriver::touch_supported() const {
    return kind_ == SelectedDriverKind::Paradise;
}

bool SelectedDriver::connect_touch() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (kind_ != SelectedDriverKind::Paradise)
        return fail("未知驱动选择");
    if (paradise_ && paradise_->connect_touch()) return true;
    return fail(paradise_ ? paradise_->error() : "天堂驱动未连接");
}

bool SelectedDriver::touch_raw(int slot, std::uint32_t x, std::uint32_t y, bool down) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (kind_ != SelectedDriverKind::Paradise)
        return fail("未知驱动选择");
    if (paradise_ && paradise_->touch_raw(slot, x, y, down)) return true;
    return fail(paradise_ ? paradise_->error() : "天堂驱动未连接");
}

bool SelectedDriver::touch_ready() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return kind_ == SelectedDriverKind::Paradise && paradise_ && paradise_->touch_ready();
}

bool SelectedDriver::hwbp_set(const paradise_hwbp_point_config* points,std::size_t point_count){
    std::lock_guard<std::mutex> lock(mutex_);
    if(kind_!=SelectedDriverKind::Paradise)return fail("未知驱动选择");
    if(paradise_&&paradise_->hwbp_set(points,point_count))return true;
    return fail(paradise_?paradise_->error():"天堂驱动未连接");
}
bool SelectedDriver::hwbp_remove(){
    std::lock_guard<std::mutex> lock(mutex_);
    if(kind_!=SelectedDriverKind::Paradise)return fail("未知驱动选择");
    if(paradise_&&paradise_->hwbp_remove())return true;
    return fail(paradise_?paradise_->error():"天堂驱动未连接");
}
bool SelectedDriver::hwbp_set_record(std::uint32_t point_index,std::uint32_t record_index,
                                      const paradise_hwbp_record* record){
    std::lock_guard<std::mutex> lock(mutex_);
    if(kind_!=SelectedDriverKind::Paradise)return fail("未知驱动选择");
    if(paradise_&&paradise_->hwbp_set_record(point_index,record_index,record))return true;
    return fail(paradise_?paradise_->error():"天堂驱动未连接");
}
bool SelectedDriver::hwbp_get_config(paradise_hwbp_config* config_out){
    std::lock_guard<std::mutex> lock(mutex_);
    if(config_out)std::memset(config_out,0,sizeof(*config_out));
    if(kind_!=SelectedDriverKind::Paradise)return fail("未知驱动选择");
    if(paradise_&&paradise_->hwbp_get_config(config_out))return true;
    return fail(paradise_?paradise_->error():"天堂驱动未连接");
}
bool SelectedDriver::hwbp_get_records(std::uint32_t point_index,std::uint32_t start_index,
                                       paradise_hwbp_record* records,std::uint32_t capacity,
                                       std::uint32_t* count_out){
    std::lock_guard<std::mutex> lock(mutex_);
    if(count_out)*count_out=0;
    if(records&&capacity)std::memset(records,0,sizeof(*records)*capacity);
    if(kind_!=SelectedDriverKind::Paradise)return fail("未知驱动选择");
    if(paradise_&&paradise_->hwbp_get_records(point_index,start_index,records,capacity,count_out))return true;
    return fail(paradise_?paradise_->error():"天堂驱动未连接");
}
bool SelectedDriver::hwbp_clear_records(std::int32_t point_index){
    std::lock_guard<std::mutex> lock(mutex_);
    if(kind_!=SelectedDriverKind::Paradise)return fail("未知驱动选择");
    if(paradise_&&paradise_->hwbp_clear_records(point_index))return true;
    return fail(paradise_?paradise_->error():"天堂驱动未连接");
}

bool SelectedDriver::read_fallthrough() const {
    // Paradise copies data through its own ioctl and never uses a legacy
    // fall-through path.
    return false;
}

bool SelectedDriver::ready() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return kind_ == SelectedDriverKind::Paradise && paradise_ && paradise_->ready();
}

std::string SelectedDriver::error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

void SelectedDriver::detach() {
    std::lock_guard<std::mutex> lock(mutex_);
    detach_locked();
}

void SelectedDriver::detach_locked() {
    if (kind_ == SelectedDriverKind::Paradise && paradise_) {
        paradise_->detach();
        paradise_.reset();
    }
    gyro_ready_ = false;
}

}  // namespace cfm
