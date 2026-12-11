#pragma once
#include "cfm/core.hpp"
#include "cfm/touch.hpp"
#include <array>
#include <memory>
#include <vector>

namespace cfm {
struct InputAction {
    enum class Kind { Pointer, Menu } kind = Kind::Pointer;
    float x = 0, y = 0; // Natural display coordinates, normalized to [0,1].
    bool down = false, expanded = false;
};
Vec2 MapTouch(float x,float y,float width,float height,int rotation);

// Linux type-B decoder, kept independent of evdev for deterministic replay.
class TouchDecoder {
public:
    TouchDecoder(int min_x,int max_x,int min_y,int max_y,int slots);
    std::vector<InputAction> feed(unsigned type,unsigned code,int value);
    InputAction cancel();
private:
    struct Slot { int id=-1,x=0,y=0; bool have_x=false,have_y=false; };
    std::array<Slot,32> slots_{};
    int slot_=0,slot_count_=0,primary_=-1,primary_id_=-1;
    int min_x_=0,max_x_=1,min_y_=0,max_y_=1;
    float last_x_=0,last_y_=0;
    bool down_=false,suppress_=false,dropped_=false;
};

// Read-only by default. Opt-in capture routes non-captured contacts through
// a temporary uinput touchscreen; no APK or persistent service is installed.
class InputMonitor {
public:
    struct Status { int keys=0,touchscreens=0; bool running=false; };
    InputMonitor();
    ~InputMonitor();
    InputMonitor(const InputMonitor&)=delete;
    InputMonitor& operator=(const InputMonitor&)=delete;
    Status start();
    void stop();
    std::vector<InputAction> drain();
    void route(const TouchRoutingPlan&);
    // Explicit user retry only; a failed grab must not retry every frame.
    void retry_routing();
    TouchSnapshot touch_snapshot();
    std::string routing_error();
private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace cfm
