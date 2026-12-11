#pragma once
#include "cfm/core.hpp"
#include <array>
#include <condition_variable>
#include <mutex>
#include <thread>
namespace cfm {
struct TouchPoint {int slot=-1;std::uint32_t x=0,y=0;};
struct TouchGeometry {int min_x=0,max_x=0,min_y=0,max_y=0,slots=0;};
std::optional<TouchPoint> TouchCoordinates(Vec2 display_normalized,int rotation,const TouchGeometry&,int slot);
struct TouchContact {int slot=-1,id=-1;Vec2 natural{};};
struct TouchRoutingPlan {
    bool enabled=false,calibration=false;
    Vec2 centre{};float radius=0,width=0,height=0;int rotation=0;
};
struct TouchSnapshot {
    bool available=false,routing=false,calibration=false,captured=false;
    std::uint64_t timestamp_ms=0,epoch=0;
    // Visual acknowledgement only; preserves a short press between UI frames.
    std::uint64_t activation_presses=0;
    TouchGeometry geometry{};
    std::vector<TouchContact> contacts;
};
struct TouchEvent {unsigned short type=0,code=0;int value=0;};
// Filters complete type-B reports. A finger's destination is fixed at DOWN;
// moving out of the capture area never leaks a partial gesture to the game.
class TouchFilter {
public:
    explicit TouchFilter(TouchGeometry geometry);
    std::vector<TouchEvent> feed(TouchEvent);
    std::vector<TouchEvent> cancel_output();
    void route(TouchRoutingPlan);
    TouchSnapshot snapshot()const;
    bool empty()const;
private:
    struct Slot {int id=-1,published=-1;bool classified=false,blocked=false,cancelled=false;
        std::array<int,64> axes{};std::array<bool,64> have{};};
    TouchGeometry geometry_;TouchRoutingPlan plan_{};std::array<Slot,32> slots_{};
    int current_=0,capture_=-1,capture_id_=-1;bool suppress_=false,valid_=true;
    std::uint64_t activation_presses_=0;
    std::vector<TouchEvent> extras_;
};
// A renderer stall cannot leave a synthetic finger held indefinitely.
class TouchLease {
public:
    using Writer=std::function<bool(const TouchPoint&,bool)>;
    struct Status {bool down=false,fault=false;int slot=-1;std::uint64_t downs=0,ups=0,timeouts=0;};
    explicit TouchLease(Writer,int timeout_ms=180);
    ~TouchLease();
    bool set(std::optional<TouchPoint>);
    bool reset_fault();
    Status status()const;
private:
    bool release_locked();void run();
    Writer writer_;int timeout_ms_;mutable std::mutex mutex_;std::condition_variable cv_;std::thread worker_;
    bool quit_=false;std::optional<TouchPoint> point_;Status status_{};
    std::chrono::steady_clock::time_point deadline_{};
};
}
