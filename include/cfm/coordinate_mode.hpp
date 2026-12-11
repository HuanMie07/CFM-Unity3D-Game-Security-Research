#pragma once

namespace cfm {
// Algorithm is retained for regression tests/old artifacts, not the new UI.
enum class CoordinateMode { None, Algorithm, Udp };
inline const char* CoordinateModeName(CoordinateMode mode){
    return mode==CoordinateMode::Udp?"udp":mode==CoordinateMode::Algorithm?"algorithm":"none";
}
} // namespace cfm
