#pragma once
#include "cfm/core.hpp"
namespace cfm {
bool SmokeReady(const Frame&,std::uint64_t now_ms,std::uint64_t max_age_ms=150);
// Segment, not an infinite ray: smoke behind the camera/target does not block.
bool SmokeOccludes(const SmokeSnapshot&,Vec3 eye,Vec3 target);
}
