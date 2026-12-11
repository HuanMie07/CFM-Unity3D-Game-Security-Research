#pragma once
#include "cfm/core.hpp"
namespace cfm {
inline constexpr std::array<const char*,20> kBallisticReadStages{{
    "not-requested","unclassified","scene-unavailable","no-local-weapon","layout","world",
    "local-controller","pawn","weapon","fire-mode","component-list","component-class",
    "component-owner","unsupported-component","firing-state","direction-input","closing-identity",
    "identity-race","identity-only","ready"}};
// Unity ZXY Euler convention: firing pitch = aim pitch - PunchAngleX,
// firing yaw = aim yaw + PunchAngleY. Random spread is deliberately excluded.
std::optional<Vec3> InstantFireDirection(const std::array<float,4>& aim,Vec2 punch);
bool FireComponentReady(const Frame&,std::uint64_t now_ms,std::uint64_t max_age_ms=50);
bool BallisticReady(const Frame&,std::uint64_t now_ms,std::uint64_t max_age_ms=50);
// Absent while firing means no safe aim, not a silent reticle fallback.
std::optional<Vec2> AimReference(const Frame&,const AimConfig&,std::uint64_t now_ms);
}
