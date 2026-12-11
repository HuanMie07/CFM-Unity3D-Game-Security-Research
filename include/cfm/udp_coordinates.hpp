#pragma once
#include "cfm/core.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <cmath>
#include <optional>
#include <unordered_map>
#include <vector>

namespace cfm::udp {
using Key=std::array<std::uint8_t,16>;
void Wipe(void*,std::size_t) noexcept;
struct Position {
    std::uint32_t id=0,sequence=0,tick=0;
    Vec3 xyz{},velocity{};
    std::uint16_t flags=0;
};
struct IdentityEvent { std::uint32_t id=0;bool removed=false; };
struct Decoded {
    std::vector<Position> positions;
    std::vector<IdentityEvent> events;
    std::uint32_t envelopes=0,messages=0;
};
enum class DecodeError { None, Envelope, Cipher, Compression, Message, Capacity };
const char* ErrorName(DecodeError);
// The live verified transport is D/KcpSocket. C/legacy is explicitly rejected.
// Output is all-or-nothing. No plaintext/nickname/session key is logged/returned.
bool DecodeD(const std::uint8_t*,std::size_t,const Key&,Decoded&,DecodeError&);
struct Sample { Position position;std::uint64_t received_ms=0; };
// A static player may be omitted from several consecutive server position
// packets.  Keep that last verified coordinate visible longer than a moving
// player, whose stale position would visibly lead the target.  This is a
// renderer-only grace; aim/trigger still cap network samples at 150 ms.
inline constexpr std::uint64_t kStationaryVisualGraceMs=1500;
inline constexpr std::uint64_t kMovingVisualGraceMs=350;
inline bool Stationary(const Sample& sample){
    const auto& v=sample.position.velocity;
    // The wire format uses the signed 16-bit endpoints as "not supplied"
    // sentinels for individual velocity components (327.67 and -327.68 after
    // scaling).  Treating those sentinels as real speed made an idle actor
    // look like a moving actor and defeated the stationary visual grace.
    // Ignore unknown components, but require at least one known component so
    // an entirely unknown sample is never kept indefinitely as a static pose.
    constexpr float kUnknownVelocity=327.67f;
    const auto component=[&](float value,bool& known){
        if(!std::isfinite(value))return false;
        if(std::abs(value)>=kUnknownVelocity-0.01f)return true;
        known=true;return std::abs(value)<=0.05f;
    };
    bool known=false;
    return component(v.x,known)&&component(v.y,known)&&component(v.z,known)&&known;
}
inline std::uint64_t VisualGraceMs(const Sample& sample){
    return Stationary(sample)?kStationaryVisualGraceMs:kMovingVisualGraceMs;
}
class PositionStore {
public:
    void Clear();
    void Erase(std::uint32_t);
    // Strict serial ordering is independent of record age; old packets cannot
    // become new after a timeout. A new session must explicitly Clear().
    bool Ingest(const Position&,std::uint64_t received_ms);
    // Return a sample that is no newer than `now_ms - render_delay_ms` when
    // possible.  The selected sample is still checked against the normal
    // freshness bound, so a large UI delay can never make an old coordinate
    // valid indefinitely.  A short history is retained per network id so a
    // renderer can compensate for network coordinates that lead the camera.
    std::optional<Sample> Get(std::uint32_t,std::uint64_t now_ms,
                              std::uint64_t maximum_age_ms=150,
                              std::uint64_t render_delay_ms=0)const;
    std::size_t size()const{return records_.size();}
private:
    std::unordered_map<std::uint32_t,std::deque<Sample>> records_;
};
// Caller proves same-lifetime ownership and that each joint descends from the
// sampled root. This function only applies the network translation; it never
// reads the old movement-waypoint recovery path or caches a previous pose.
bool AtNetworkRoot(Vec3 network,Vec3 sampled_root,const std::array<Joint,kBoneCount>&,
                   std::array<Joint,kBoneCount>&);
} // namespace cfm::udp
