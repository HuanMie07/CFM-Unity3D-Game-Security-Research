#pragma once
#include "cfm/core.hpp"
#include <optional>
#include <string>

namespace cfm {
// Positions are normalized in the current display, radii use its short side.
// The driver injects a point at the fire centre, not a fabricated contact size.
struct TriggerConfig {
    bool enabled=false,release_fire=false,tap_fire=false,show_radius=true;
    bool cover_check=false,smoke_check=false,require_scope=true;
    bool fire_configured=false,activation_configured=false;
    bool show_activation=true;
    Vec2 fire_position{0.86f,0.48f},activation_position{0.14f,0.48f};
    float fire_button_radius=0.045f,fire_touch_radius=0.035f;
    float activation_button_radius=0.045f,activation_radius=0.06f;
    float radius_pixels=24,max_distance=300;
    int confirm_ms=30,interval_ms=150,tap_ms=45,scope_delay_ms=80;
};
bool ValidateTriggerConfig(const TriggerConfig&);
bool TriggerLayoutValid(const TriggerConfig&,float width,float height);
std::optional<Target> SelectTriggerTarget(const Frame&,const TriggerConfig&,std::uint64_t now);
struct TriggerConditions {
    bool allowed=false,manual_held=false,manual_fire=false;
    // Changes on rotation or input cancellation even if the game IDs do not.
    std::uint64_t input_epoch=0;
};
struct TriggerDecision { bool down=false;std::uint64_t target=0;const char* reason="disabled"; };
// Pure state machine. Hardware ownership/watchdog live in TouchLease.
class TriggerController {
public:
    TriggerDecision update(const Frame&,const TriggerConfig&,const TriggerConditions&,std::uint64_t now);
    void reset();
private:
    bool initialized_=false,wait_release_=true,previous_manual_=false,consumed_=false,down_=false;
    bool previous_release_mode_=false,previous_tap_=false;
    std::uint64_t world_=0,game_=0,pawn_=0,weapon_=0,epoch_=0;
    std::uint64_t candidate_=0,candidate_since_=0,pressed_at_=0,last_up_=0,scope_since_=0,last_now_=0;
};
}
