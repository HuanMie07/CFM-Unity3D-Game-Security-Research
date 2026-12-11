#include "cfm/paradise_driver.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <exception>
#include <utility>

namespace cfm {
namespace {

std::uint16_t LittleEndian16(const unsigned char* bytes) {
    return static_cast<std::uint16_t>(bytes[0]) |
           (static_cast<std::uint16_t>(bytes[1]) << 8);
}

bool IsArm64Elf(const std::array<unsigned char, 64>& header) {
    return header[0] == 0x7f && header[1] == 'E' && header[2] == 'L' &&
           header[3] == 'F' && header[4] == 2 && header[5] == 1 &&
           header[6] == 1 && LittleEndian16(header.data() + 18) == 183 &&
           (LittleEndian16(header.data() + 16) == 2 ||
            LittleEndian16(header.data() + 16) == 3) &&
           LittleEndian16(header.data() + 52) == header.size();
}

}  // namespace

ParadiseDriver::ParadiseDriver(ParadiseFactory factory, std::string probe_module)
    : factory_(std::move(factory)), probe_module_(std::move(probe_module)) {}

ParadiseDriver::~ParadiseDriver() {
    detach();
}

bool ParadiseDriver::fail_locked(const std::string& message) {
    error_ = message;
    return false;
}

void ParadiseDriver::detach_locked() noexcept {
    if(api_&&hwbp_active_){
        try{(void)remove_hwbp_locked();}catch(...){ }
    }
    hwbp_active_=false;hwbp_owned_={};
    if(api_&&touch_pending_){
        for(int slot=0;slot<10;++slot)if(touch_pending_&(1u<<slot)){
            try{for(int attempt=0;attempt<3;++attempt)if(api_->touch_raw(slot,0,0,false))break;}catch(...){}
        }
    }
    touch_pending_=0;touch_ready_=false;
    if (api_ && gyro_active_) {
        try {
            (void)api_->gyro(0.0f, 0.0f, false);
        } catch (...) {
            // Destructors and recovery paths must not propagate a vendor error.
        }
    }
    gyro_active_ = false;
    gyro_ready_ = false;
    ready_ = false;
    pid_ = 0;
    api_.reset();
}

bool ParadiseDriver::attach(int pid) {
    std::lock_guard<std::mutex> lock(mutex_);
    detach_locked();
    if (pid <= 0) return fail_locked("Paradise ATTACH requires a positive pid");
    if (probe_module_.empty()) return fail_locked("Paradise ATTACH requires a probe module");
    if (!factory_) return fail_locked("Paradise 驱动待对接：原生 API 工厂未接入");

    try {
        api_ = factory_();
        if (!api_) return fail_locked("Paradise ATTACH could not create an API session");
        api_->initialize(pid);
        const std::uint64_t base = api_->module_base(probe_module_.c_str());
        if (base == 0) {
            detach_locked();
            return fail_locked("Paradise BASE returned zero for module " + probe_module_);
        }

        std::array<unsigned char, 64> header{};
        if (!api_->read(base, header.data(), header.size())) {
            detach_locked();
            return fail_locked("Paradise READ failed while probing " + probe_module_ +
                               " ELF header");
        }
        if (!IsArm64Elf(header)) {
            detach_locked();
            return fail_locked("Paradise ATTACH probe is not an ARM64 little-endian ELF64 header");
        }
        pid_ = pid;
        ready_ = true;
        return true;
    } catch (const std::exception& exception) {
        detach_locked();
        return fail_locked(std::string("Paradise ATTACH exception: ") + exception.what());
    } catch (...) {
        detach_locked();
        return fail_locked("Paradise ATTACH exception");
    }
}

bool ParadiseDriver::read(std::uint64_t address, void* buffer, std::size_t size) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (buffer && size) std::memset(buffer, 0, size);
    if (!ready_) return fail_locked("Paradise READ requires a verified attachment");
    if (address == 0 || !buffer || size == 0) {
        return fail_locked("Paradise READ requires a nonzero address, buffer, and size");
    }
    try {
        if (api_->read(address, buffer, size)) return true;
        std::memset(buffer, 0, size);
        return fail_locked("Paradise READ failed");
    } catch (const std::exception& exception) {
        std::memset(buffer, 0, size);
        return fail_locked(std::string("Paradise READ exception: ") + exception.what());
    } catch (...) {
        std::memset(buffer, 0, size);
        return fail_locked("Paradise READ exception");
    }
}

std::uint64_t ParadiseDriver::module_base(const char* name) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ready_) {
        fail_locked("Paradise BASE requires a verified attachment");
        return 0;
    }
    if (!name || !*name) {
        fail_locked("Paradise BASE requires a module name");
        return 0;
    }
    try {
        const std::uint64_t base = api_->module_base(name);
        if (base != 0) return base;
        fail_locked("Paradise BASE returned zero for module " + std::string(name));
    } catch (const std::exception& exception) {
        fail_locked(std::string("Paradise BASE exception: ") + exception.what());
    } catch (...) {
        fail_locked("Paradise BASE exception");
    }
    return 0;
}

std::uint64_t ParadiseDriver::get_main_thread_elf0() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ready_) {
        fail_locked("Paradise TPIDR_EL0 requires a verified attachment");
        return 0;
    }
    try {
        const auto value = api_->get_main_thread_elf0(pid_);
        if (value) return value;
        fail_locked("Paradise main-thread TPIDR_EL0 returned zero");
    } catch (const std::exception& exception) {
        fail_locked(std::string("Paradise main-thread TPIDR_EL0 exception: ") + exception.what());
    } catch (...) {
        fail_locked("Paradise main-thread TPIDR_EL0 exception");
    }
    return 0;
}

std::uint64_t ParadiseDriver::get_thread_tpidr_el0(int tid) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ready_) {
        fail_locked("Paradise TPIDR_EL0 requires a verified attachment");
        return 0;
    }
    if (tid <= 0) {
        fail_locked("Paradise TPIDR_EL0 requires a positive tid");
        return 0;
    }
    try {
        const auto value = api_->get_thread_tpidr_el0(tid);
        if (value) return value;
        fail_locked("Paradise thread TPIDR_EL0 returned zero");
    } catch (const std::exception& exception) {
        fail_locked(std::string("Paradise thread TPIDR_EL0 exception: ") + exception.what());
    } catch (...) {
        fail_locked("Paradise thread TPIDR_EL0 exception");
    }
    return 0;
}

bool ParadiseDriver::connect_gyro() {
    std::lock_guard<std::mutex> lock(mutex_);
    gyro_ready_ = false;
    if (!ready_) return fail_locked("Paradise GYRO requires a verified attachment");
    try {
        if (api_->gyro(0.0f, 0.0f, false)) {
            gyro_active_ = false;
            gyro_ready_ = true;
            return true;
        }
        return fail_locked("Paradise GYRO disabled handshake failed");
    } catch (const std::exception& exception) {
        return fail_locked(std::string("Paradise GYRO handshake exception: ") + exception.what());
    } catch (...) {
        return fail_locked("Paradise GYRO handshake exception");
    }
}

bool ParadiseDriver::gyro(float x, float y, bool enable) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ready_) return fail_locked("Paradise GYRO requires a verified attachment");
    if (enable && (!std::isfinite(x) || !std::isfinite(y))) {
        return fail_locked("Paradise GYRO requires finite axes");
    }
    try {
        if (!enable) {
            if (!api_->gyro(0.0f, 0.0f, false)) {
                gyro_ready_ = false;
                return fail_locked("Paradise GYRO stop failed");
            }
            gyro_active_ = false;
            gyro_ready_ = true;
            return true;
        }
        // A failed vendor call might still have applied movement.  Mark it
        // active first so detach() sends a compensating zero packet.
        gyro_active_ = true;
        if (!api_->gyro(x, y, true)) {
            gyro_ready_ = false;
            return fail_locked("Paradise GYRO update failed");
        }
        gyro_ready_ = true;
        return true;
    } catch (const std::exception& exception) {
        gyro_ready_ = false;
        return fail_locked(std::string("Paradise GYRO exception: ") + exception.what());
    } catch (...) {
        gyro_ready_ = false;
        return fail_locked("Paradise GYRO exception");
    }
}

bool ParadiseDriver::gyro_ready() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return gyro_ready_;
}

bool ParadiseDriver::connect_touch(){
    std::lock_guard<std::mutex> lock(mutex_);
    touch_ready_=false;
    if(!ready_||!api_)return fail_locked("触摸需要已验证的驱动连接");
    if(touch_pending_)return fail_locked("先释放本项目仍占用的触点");
    try{if(api_->touch_initialize()){touch_ready_=true;return true;}}catch(...){}
    return fail_locked("天堂触摸接口初始化失败");
}
bool ParadiseDriver::touch_raw(int slot,std::uint32_t x,std::uint32_t y,bool down){
    std::lock_guard<std::mutex> lock(mutex_);
    if(slot<0||slot>9||x>0x7fffffffu||y>0x7fffffffu)return fail_locked("触摸参数无效");
    const auto bit=static_cast<std::uint16_t>(1u<<slot);
    if(!down&&!(touch_pending_&bit))return true; // Never release somebody else's slot.
    if(!api_||(down&&(!ready_||!touch_ready_)))return fail_locked("触摸接口未就绪");
    if(down){if(touch_pending_&bit)return true;touch_pending_|=bit;}
    try{
        if(api_->touch_raw(slot,down?x:0,down?y:0,down)){
            if(!down)touch_pending_&=static_cast<std::uint16_t>(~bit);
            return true;
        }
    }catch(...){}
    touch_ready_=false;return fail_locked(down?"触摸按下失败，需重新连接":"触摸抬起失败，正在重试");
}
bool ParadiseDriver::touch_ready()const{std::lock_guard<std::mutex> lock(mutex_);return touch_ready_;}

bool ParadiseDriver::hwbp_set(const paradise_hwbp_point_config* points,std::size_t point_count){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!ready_||!api_)return fail_locked("Paradise HWBP requires a verified attachment");
    if(!points||point_count==0||point_count>PARADISE_HWBP_MAX_POINTS)
        return fail_locked("Paradise HWBP point configuration is invalid");
    for(std::size_t i=0;i<point_count;++i){
        const auto& p=points[i];
        if(p.address<0x10000||p.address>=(std::uint64_t{1}<<48)||
           (p.type!=PARADISE_HWBP_READ&&p.type!=PARADISE_HWBP_WRITE&&
            p.type!=PARADISE_HWBP_READ_WRITE&&p.type!=PARADISE_HWBP_EXECUTE)||
           (p.length!=1&&p.length!=2&&p.length!=4&&p.length!=8)||
           (p.type==PARADISE_HWBP_EXECUTE&&p.length!=4)||p.address%p.length||
           p.scope>PARADISE_HWBP_ALL_THREADS||p.reserved)
            return fail_locked("Paradise HWBP point configuration is invalid");
    }
    try{
        paradise_hwbp_config current{};
        if(!api_->hwbp_get_config(&current))return fail_locked("Paradise HWBP ownership query failed");
        if(current.point_count){
            if(!owns_hwbp_locked(current))return fail_locked("Paradise HWBP is occupied by another owner");
            if(!remove_hwbp_locked())return false;
        }
        hwbp_owned_={};hwbp_owned_.tgid=pid_;hwbp_owned_.point_count=point_count;
        std::memcpy(hwbp_owned_.points,points,point_count*sizeof(*points));
        const bool ok=api_->hwbp_set(points,point_count);
        hwbp_active_=true;
        if(!api_->hwbp_get_config(&current))return fail_locked("Paradise HWBP install verification failed");
        if(!owns_hwbp_locked(current)){
            hwbp_active_=false;hwbp_owned_={};
            return fail_locked("Paradise HWBP installation does not match the requested points");
        }
        if(!ok){(void)remove_hwbp_locked();return fail_locked("Paradise HWBP set failed");}
        return true;
    }catch(const std::exception& exception){
        return fail_locked(std::string("Paradise HWBP set exception: ")+exception.what());
    }catch(...){return fail_locked("Paradise HWBP set exception");}
}
bool ParadiseDriver::hwbp_remove(){
    std::lock_guard<std::mutex> lock(mutex_);
    return remove_hwbp_locked();
}
bool ParadiseDriver::owns_hwbp_locked(const paradise_hwbp_config& c)const{
    return hwbp_active_&&c.tgid==hwbp_owned_.tgid&&c.point_count==hwbp_owned_.point_count&&
        c.point_count<=PARADISE_HWBP_MAX_POINTS&&
        !std::memcmp(c.points,hwbp_owned_.points,c.point_count*sizeof(c.points[0]));
}
bool ParadiseDriver::remove_hwbp_locked(){
    if(!hwbp_active_)return true;
    if(!api_) {hwbp_active_=false;return true;}
    try{
        paradise_hwbp_config current{};
        if(!api_->hwbp_get_config(&current))return fail_locked("Paradise HWBP ownership query failed");
        if(!current.point_count){hwbp_active_=false;hwbp_owned_={};return true;}
        if(!owns_hwbp_locked(current)){
            hwbp_active_=false;hwbp_owned_={};
            return fail_locked("Paradise HWBP ownership changed; foreign points were not removed");
        }
        if(!api_->hwbp_remove())return fail_locked("Paradise HWBP remove failed");
        hwbp_active_=false;hwbp_owned_={};return true;
    }catch(const std::exception& exception){
        return fail_locked(std::string("Paradise HWBP remove exception: ")+exception.what());
    }catch(...){return fail_locked("Paradise HWBP remove exception");}
}
bool ParadiseDriver::hwbp_set_record(std::uint32_t point_index,std::uint32_t record_index,
                                      const paradise_hwbp_record* record){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!ready_||!api_||!hwbp_active_||!record||point_index>=hwbp_owned_.point_count||
       record_index>=PARADISE_HWBP_MAX_RECORDS||record->pc<0x10000||
       record->pc>=(std::uint64_t{1}<<48)||(record->pc&3))
        return fail_locked("Paradise HWBP writeback arguments are invalid");
    for(unsigned i=0;i<PARADISE_REG_COUNT;++i)
        if(PARADISE_BP_GET_MASK(record,i)==3)
            return fail_locked("Paradise HWBP READ|WRITE is not a conditional operation");
    try{
        paradise_hwbp_config current{};
        if(!api_->hwbp_get_config(&current)||!owns_hwbp_locked(current))
            return fail_locked("Paradise HWBP writeback ownership check failed");
        if(api_->hwbp_set_record(point_index,record_index,record))return true;
        return fail_locked("Paradise HWBP register writeback failed");
    }catch(const std::exception& e){return fail_locked(std::string("Paradise HWBP writeback exception: ")+e.what());}
    catch(...){return fail_locked("Paradise HWBP writeback exception");}
}
bool ParadiseDriver::hwbp_get_config(paradise_hwbp_config* config_out){
    std::lock_guard<std::mutex> lock(mutex_);
    if(config_out)std::memset(config_out,0,sizeof(*config_out));
    if(!ready_||!api_||!config_out)return fail_locked("Paradise HWBP config requires a verified attachment");
    try{
        if(api_->hwbp_get_config(config_out))return true;
        std::memset(config_out,0,sizeof(*config_out));return fail_locked("Paradise HWBP config query failed");
    }catch(const std::exception& exception){
        std::memset(config_out,0,sizeof(*config_out));return fail_locked(std::string("Paradise HWBP config exception: ")+exception.what());
    }catch(...){std::memset(config_out,0,sizeof(*config_out));return fail_locked("Paradise HWBP config exception");}
}
bool ParadiseDriver::hwbp_get_records(std::uint32_t point_index,std::uint32_t start_index,
                                      paradise_hwbp_record* records,std::uint32_t capacity,
                                      std::uint32_t* count_out){
    std::lock_guard<std::mutex> lock(mutex_);
    if(count_out)*count_out=0;
    if(records&&capacity)std::memset(records,0,sizeof(*records)*capacity);
    if(!ready_||!api_||!records||!capacity||!count_out)
        return fail_locked("Paradise HWBP records arguments are invalid");
    if(point_index>=PARADISE_HWBP_MAX_POINTS||capacity>PARADISE_HWBP_MAX_RECORDS)
        return fail_locked("Paradise HWBP records range is invalid");
    try{
        if(api_->hwbp_get_records(point_index,start_index,records,capacity,count_out))return true;
        std::memset(records,0,sizeof(*records)*capacity);*count_out=0;
        return fail_locked("Paradise HWBP records query failed");
    }catch(const std::exception& exception){
        std::memset(records,0,sizeof(*records)*capacity);*count_out=0;
        return fail_locked(std::string("Paradise HWBP records exception: ")+exception.what());
    }catch(...){std::memset(records,0,sizeof(*records)*capacity);*count_out=0;return fail_locked("Paradise HWBP records exception");}
}
bool ParadiseDriver::hwbp_clear_records(std::int32_t point_index){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!ready_||!api_)return fail_locked("Paradise HWBP clear requires a verified attachment");
    if(point_index>=static_cast<std::int32_t>(PARADISE_HWBP_MAX_POINTS))return fail_locked("Paradise HWBP point index is invalid");
    try{
        if(api_->hwbp_clear_records(point_index))return true;
        return fail_locked("Paradise HWBP clear failed");
    }catch(const std::exception& exception){return fail_locked(std::string("Paradise HWBP clear exception: ")+exception.what());}
    catch(...){return fail_locked("Paradise HWBP clear exception");}
}

void ParadiseDriver::detach() {
    std::lock_guard<std::mutex> lock(mutex_);
    detach_locked();
}

bool ParadiseDriver::ready() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_;
}

std::string ParadiseDriver::error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

}  // namespace cfm
