#include "cfm/paradise_driver.hpp"
#include "cfm/selected_driver.hpp"

#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <memory>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

class FakeParadise final : public cfm::ParadiseApi {
public:
    std::array<unsigned char, 64> header{};
    int initialized_pid = 0;
    std::string last_module;
    bool zero_base = false;
    bool fail_read = false;
    bool fail_gyro = false;
    bool throw_read = false;
    bool throw_tls = false;
    std::uint64_t tls_value = 0x700000;
    int tls_pid = 0;
    int tls_tid = 0;
    int gyro_updates = 0;
    int gyro_stops = 0;
    float last_x = 0.0f;
    float last_y = 0.0f;
    int* stops_on_destroy = nullptr;
    int* hwbp_removes_on_destroy = nullptr;
    struct TouchCall {int slot;std::uint32_t x,y;bool down;};
    std::shared_ptr<std::vector<TouchCall>> touches=std::make_shared<std::vector<TouchCall>>();
    int touch_queries=0;bool fail_touch_query=false,fail_touch_down=false,fail_touch_up=false,throw_touch=false;
    int hwbp_set_calls=0,hwbp_remove_calls=0,hwbp_config_calls=0,hwbp_records_calls=0,hwbp_clear_calls=0;
    bool fail_hwbp=false;
    paradise_hwbp_config hwbp_config{};
    std::array<paradise_hwbp_record,4> hwbp_records{};

    FakeParadise() {
        header[0] = 0x7f;
        header[1] = 'E'; header[2] = 'L'; header[3] = 'F';
        header[4] = 2; header[5] = 1; header[6] = 1;
        header[16] = 3; header[18] = 183; header[52] = 64;
    }

    ~FakeParadise() override {
        if (stops_on_destroy) *stops_on_destroy = gyro_stops;
        if (hwbp_removes_on_destroy) *hwbp_removes_on_destroy = hwbp_remove_calls;
    }

    void initialize(int pid) override { initialized_pid = pid; }
    std::uint64_t module_base(const char* name) override {
        last_module = name ? name : "";
        return zero_base ? 0 : 0x100000;
    }
    std::uint64_t get_main_thread_elf0(int pid) override {
        tls_pid = pid;
        if (throw_tls) throw std::runtime_error("TLS transport down");
        return tls_value;
    }
    std::uint64_t get_thread_tpidr_el0(int tid) override {
        tls_tid = tid;
        if (throw_tls) throw std::runtime_error("TLS transport down");
        return tls_value;
    }
    bool read(std::uint64_t address, void* buffer, std::size_t size) override {
        assert(address == 0x100000 || address == 0x110000);
        if (throw_read) throw std::runtime_error("read transport down");
        if (fail_read) {
            std::memset(buffer, 0xBB, size / 2);
            return false;
        }
        if (address == 0x100000 && size == header.size()) {
            std::memcpy(buffer, header.data(), header.size());
        } else {
            std::memset(buffer, 0xA5, size);
        }
        return true;
    }
    bool gyro(float x, float y, bool enable) override {
        last_x = x;
        last_y = y;
        if (enable) ++gyro_updates;
        else ++gyro_stops;
        return !fail_gyro;
    }
    bool touch_initialize()override{++touch_queries;return !fail_touch_query;}
    bool touch_raw(int slot,std::uint32_t x,std::uint32_t y,bool down)override{
        touches->push_back({slot,x,y,down});if(throw_touch)throw std::runtime_error("touch failure");
        return down?!fail_touch_down:!fail_touch_up;
    }
    bool hwbp_set(const paradise_hwbp_point_config* points,std::size_t count) override {
        ++hwbp_set_calls;
        if(fail_hwbp||!points||count==0||count>PARADISE_HWBP_MAX_POINTS)return false;
        hwbp_config={};hwbp_config.tgid=initialized_pid;hwbp_config.point_count=static_cast<std::uint32_t>(count);
        std::memcpy(hwbp_config.points,points,count*sizeof(*points));
        return true;
    }
    bool hwbp_remove() override { ++hwbp_remove_calls;hwbp_config.point_count=0;return !fail_hwbp; }
    bool hwbp_get_config(paradise_hwbp_config* out) override {
        ++hwbp_config_calls;if(fail_hwbp||!out)return false;*out=hwbp_config;return true;
    }
    bool hwbp_get_records(std::uint32_t point,std::uint32_t start,
                          paradise_hwbp_record* out,std::uint32_t capacity,
                          std::uint32_t* count) override {
        ++hwbp_records_calls;if(fail_hwbp||!out||!capacity||!count||point>=PARADISE_HWBP_MAX_POINTS)return false;
        *count=0;
        for(std::size_t i=start;i<hwbp_records.size()&&*count<capacity;++i)
            out[(*count)++]=hwbp_records[i];
        return true;
    }
    bool hwbp_clear_records(std::int32_t point=-1) override {
        ++hwbp_clear_calls;if(fail_hwbp||point>=PARADISE_HWBP_MAX_POINTS)return false;
        for(auto& record:hwbp_records)record={};return true;
    }
    bool hwbp_set_record(std::uint32_t point,std::uint32_t index,
                         const paradise_hwbp_record* record)override{
        if(fail_hwbp||point||index>=hwbp_records.size()||!record)return false;
        hwbp_records[index]=*record;return true;
    }
};

enum class AttachMode { Valid, InvalidElf, ZeroBase, FailProbeRead };

cfm::ParadiseFactory Factory(FakeParadise*& current, AttachMode& mode,
                             int& stops_on_destroy) {
    return [&current, &mode, &stops_on_destroy] {
        auto api = std::make_unique<FakeParadise>();
        if (mode == AttachMode::InvalidElf) api->header[0] = 0;
        if (mode == AttachMode::ZeroBase) api->zero_base = true;
        if (mode == AttachMode::FailProbeRead) api->fail_read = true;
        api->stops_on_destroy = &stops_on_destroy;
        current = api.get();
        return api;
    };
}

}  // namespace

int main() {
    FakeParadise* fake = nullptr;
    AttachMode mode = AttachMode::Valid;
    int stops_on_destroy = -1;
    int hwbp_removes_on_destroy = -1;
    cfm::ParadiseDriver driver(Factory(fake, mode, stops_on_destroy));
    assert(!driver.ready());
    assert(driver.get_main_thread_elf0() == 0);
    assert(driver.get_thread_tpidr_el0(321) == 0);
    assert(!driver.attach(0));
    assert(driver.error().find("positive pid") != std::string::npos);

    assert(driver.attach(321));
    fake->hwbp_removes_on_destroy=&hwbp_removes_on_destroy;
    assert(driver.ready());
    assert(fake->initialized_pid == 321);
    assert(fake->last_module == "libil2cpp.so");
    assert(driver.module_base("libunity.so") == 0x100000);
    assert(fake->last_module == "libunity.so");
    assert(driver.get_main_thread_elf0() == 0x700000);
    assert(fake->tls_pid == 321);
    assert(driver.get_thread_tpidr_el0(456) == 0x700000);
    assert(fake->tls_tid == 456);
    assert(driver.get_thread_tpidr_el0(0) == 0);
    assert(fake->tls_tid == 456);
    fake->tls_value = 0;
    assert(driver.get_main_thread_elf0() == 0);
    assert(driver.error().find("returned zero") != std::string::npos);
    fake->tls_value = 0x700000;
    fake->throw_tls = true;
    assert(driver.get_thread_tpidr_el0(456) == 0);
    assert(driver.error().find("TLS transport down") != std::string::npos);
    fake->throw_tls = false;

    std::array<unsigned char, 8> bytes{};
    assert(driver.read(0x110000, bytes.data(), bytes.size()));
    for (const unsigned char value : bytes) assert(value == 0xA5);
    assert(driver.connect_gyro());
    assert(fake->gyro_stops == 1);
    assert(driver.gyro(1.5f, -2.0f, true));
    assert(fake->gyro_updates == 1);
    paradise_hwbp_point_config point{};
    point.address=0x12345000;point.type=PARADISE_HWBP_WRITE;point.length=4;
    point.scope=PARADISE_HWBP_ALL_THREADS;
    assert(driver.hwbp_set(&point,1));
    assert(fake->hwbp_set_calls==1&&fake->hwbp_config.tgid==321&&
           fake->hwbp_config.point_count==1&&fake->hwbp_config.points[0].address==point.address&&
           fake->hwbp_config.points[0].type==PARADISE_HWBP_WRITE);
    paradise_hwbp_config queried{};
    assert(driver.hwbp_get_config(&queried));
    assert(fake->hwbp_config_calls==3&&queried.point_count==1&&queried.points[0].length==4);
    fake->hwbp_records[0].hit_count=3;fake->hwbp_records[0].pc=0xabc;
    std::array<paradise_hwbp_record,2> records{};std::uint32_t record_count=0;
    assert(driver.hwbp_get_records(0,0,records.data(),records.size(),&record_count));
    assert(fake->hwbp_records_calls==1&&record_count==2&&records[0].hit_count==3&&records[0].pc==0xabc);
    assert(driver.hwbp_clear_records(0));assert(fake->hwbp_clear_calls==1&&fake->hwbp_records[0].hit_count==0);
    paradise_hwbp_record patch{};patch.pc=0x100004;
    PARADISE_BP_SET_MASK(&patch,PARADISE_REG_Q9,PARADISE_BP_OP_WRITE);
    patch.q9=0x3f800000;
    assert(driver.hwbp_set_record(0,0,&patch)&&fake->hwbp_records[0].q9==patch.q9);
    assert(!driver.hwbp_set_record(0,PARADISE_HWBP_MAX_RECORDS,&patch));
    assert(!driver.hwbp_set_record(1,0,&patch));
    PARADISE_BP_SET_MASK(&patch,PARADISE_REG_Q9,3);
    assert(!driver.hwbp_set_record(0,0,&patch));
    driver.detach();
    assert(!driver.ready());
    assert(stops_on_destroy == 2);
    assert(hwbp_removes_on_destroy==1);

    // Every failure that makes the memory backend unusable rejects attachment.
    mode = AttachMode::InvalidElf;
    assert(!driver.attach(321));
    assert(!driver.ready());
    assert(driver.error().find("ELF64") != std::string::npos);

    mode = AttachMode::ZeroBase;
    assert(!driver.attach(321));
    assert(driver.error().find("BASE returned zero") != std::string::npos);

    mode = AttachMode::FailProbeRead;
    assert(!driver.attach(321));
    assert(driver.error().find("READ failed") != std::string::npos);

    mode = AttachMode::Valid;
    assert(driver.attach(321));
    {
        assert(!driver.touch_ready());assert(!driver.touch_raw(9,100,200,true));
        fake->fail_touch_query=true;assert(!driver.connect_touch());fake->fail_touch_query=false;
        assert(driver.connect_touch()&&driver.touch_ready());assert(fake->touches->empty());
        assert(!driver.touch_raw(-1,100,200,true)&&!driver.touch_raw(10,100,200,true));
        assert(driver.touch_raw(9,100,200,true));assert(driver.touch_raw(9,100,200,true));
        assert(fake->touches->size()==1&&fake->touches->back().slot==9&&fake->touches->back().x==100);
        assert(driver.touch_raw(1,0,0,false));assert(fake->touches->size()==1); // Never release another owner's slot.
        assert(!driver.connect_touch());assert(driver.touch_raw(9,0,0,false));
        assert(fake->touches->size()==2&&!fake->touches->back().down);
        assert(driver.connect_touch());fake->fail_touch_down=true;assert(!driver.touch_raw(9,100,200,true));
        assert(!driver.touch_ready()&&!driver.connect_touch());fake->fail_touch_down=false;
        fake->fail_touch_up=true;assert(!driver.touch_raw(9,0,0,false));fake->fail_touch_up=false;
        assert(driver.touch_raw(9,0,0,false));assert(driver.connect_touch());
        fake->throw_touch=true;assert(!driver.touch_raw(9,100,200,true));fake->throw_touch=false;
        assert(driver.touch_raw(9,0,0,false));assert(driver.connect_touch());
        assert(driver.touch_raw(9,100,200,true));auto records=fake->touches;
        driver.detach();assert(!driver.touch_ready());assert(!records->back().down&&records->back().slot==9);
        assert(driver.attach(321));
    }
    fake->throw_read = true;
    bytes.fill(0xCC);
    assert(!driver.read(0x110000, bytes.data(), bytes.size()));
    for (const unsigned char value : bytes) assert(value == 0);
    assert(driver.error().find("read transport down") != std::string::npos);

    fake->throw_read = false;
    fake->fail_gyro = true;
    assert(!driver.connect_gyro());
    assert(!driver.gyro_ready());
    assert(!driver.gyro(std::numeric_limits<float>::quiet_NaN(), 1.0f, true));
    driver.detach();

    // The menu-selected facade must expose backend failures immediately.
    {
        cfm::SelectedDriver selected(cfm::SelectedDriverKind::Paradise,
                                     Factory(fake, mode, stops_on_destroy));
        assert(selected.attach(321));
        assert(selected.touch_supported()&&selected.connect_touch()&&selected.touch_ready());
        assert(selected.touch_raw(9,100,200,true)&&selected.touch_raw(9,0,0,false));
        assert(selected.get_main_thread_elf0() == 0x700000);
        assert(fake->tls_pid == 321);
        assert(selected.get_thread_tpidr_el0(789) == 0x700000);
        assert(fake->tls_tid == 789);
        fake->fail_read = true;
        bytes.fill(0xCC);
        assert(!selected.read(0x110000, bytes.data(), bytes.size()));
        for (const auto value : bytes) assert(value == 0);
        const auto read_error = selected.error();
        assert(read_error.find("READ failed") != std::string::npos);
        fake->fail_read = false;
        assert(selected.read(0x110000, bytes.data(), bytes.size()));
        for (const auto value : bytes) assert(value == 0xA5);
        assert(selected.error() == read_error);
        assert(selected.get_thread_tpidr_el0(0) == 0);
        assert(selected.error() != read_error);
        assert(read_error.find("READ failed") != std::string::npos);
        assert(selected.connect_gyro() && selected.gyro_ready());
        fake->fail_gyro = true;
        assert(!selected.gyro(1.0f, 2.0f, true));
        assert(!selected.gyro_ready());
        fake->fail_gyro = false;
        assert(selected.connect_gyro() && selected.gyro_ready());
        selected.detach();
        assert(!selected.gyro_ready());
    }
    // Paradise clears failed reads before a session exists. Invalid PIDs
    // exercise failure without touching a host device.
    {
        cfm::SelectedDriver selected(cfm::SelectedDriverKind::Paradise);
        bytes.fill(0xCC);
        assert(!selected.read(0x110000, bytes.data(), bytes.size()));
        for (const auto value : bytes) assert(value == 0);
        assert(!selected.error().empty());
        assert(!selected.attach(0));
        selected.detach();
        std::vector<std::thread> workers;
        for (int worker = 0; worker < 4; ++worker) workers.emplace_back([&] {
            std::array<unsigned char, 32> local{};
            for (int attempt = 0; attempt < 300; ++attempt) {
                local.fill(0xCC);
                assert(!selected.read(0x110000, local.data(), local.size()));
                for (const auto value : local) assert(value == 0);
                assert(!selected.error().empty());
                assert(selected.module_base("libil2cpp.so") == 0);
                assert(selected.get_thread_tpidr_el0(0) == 0);
                assert(!selected.ready());
            }
        });
        for (auto& worker : workers) worker.join();
    }

    // Readers and error snapshots must be safe while a selected Paradise
    // session is replaced, including its owned API object and error strings.
    {
        cfm::SelectedDriver selected(cfm::SelectedDriverKind::Paradise,
                                     [] { return std::make_unique<FakeParadise>(); });
        assert(selected.attach(321));
        std::vector<std::thread> workers;
        for (int worker = 0; worker < 3; ++worker) workers.emplace_back([&] {
            std::array<unsigned char, 32> local{};
            for (int attempt = 0; attempt < 500; ++attempt) {
                const bool valid = selected.read(0x110000, local.data(), local.size());
                for (const auto value : local) assert(value == (valid ? 0xA5 : 0));
                local.fill(0xCC);
                assert(!selected.read(0, local.data(), local.size()));
                for (const auto value : local) assert(value == 0);
                (void)selected.error();
                (void)selected.ready();
            }
        });
        workers.emplace_back([&] {
            for (int attempt = 0; attempt < 100; ++attempt) {
                selected.detach();
                assert(selected.attach(321));
            }
        });
        for (auto& worker : workers) worker.join();
        assert(selected.ready());
    }
    return 0;
}
