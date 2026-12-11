#pragma once
#include "cfm/reader.hpp"
#include "live_pawn_root.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>

namespace cfm {
namespace movement_anchor_detail {
inline bool Pointer(std::uint64_t address) {
    return address>=0x10000 && address<(std::uint64_t{1}<<48) && (address&7)==0;
}
inline bool Finite(const Vec3& position) {
    return std::isfinite(position.x)&&std::isfinite(position.y)&&std::isfinite(position.z);
}
inline bool SamePosition(const Vec3& a,const Vec3& b) {
    return a.x==b.x&&a.y==b.y&&a.z==b.z;
}
template<class T>
inline bool Read(const MemoryRead& read,std::uint64_t address,std::size_t offset,T& out) {
    out={};
    constexpr auto limit=std::uint64_t{1}<<48;
    if(!read||!Pointer(address)||offset>=limit-address||sizeof(T)>limit-address-offset)return false;
    if(read(address+offset,&out,sizeof(T)))return true;
    out={};return false;
}
} // namespace movement_anchor_detail

// Verified CF 1.0.580.880 MoveNetSyncModule waypoint fields. The complete
// state block and feature route remain available for a caller's enclosing
// before/after pose check; this reader alone is not an atomic pose sample.
struct MovementAnchor {
    std::uint64_t pawn=0,root=0,mesh=0,module=0,owner=0; // root is native when root_owner is present
    PawnRootIdentity root_owner{};
    std::array<std::uint64_t,3> feature_route{}; // metadata, class, static fields
    std::array<std::uint8_t,0x30> raw_state{}; // module +0xa8
    std::uint8_t alive=0,feature=0,has_waypoint=0;
    Vec3 waypoint{};
    float rec_time=0;
    std::uint32_t server_time=0,waypoint_server_time=0;
    bool operator==(const MovementAnchor& other) const {
        return root_owner==other.root_owner&&pawn==other.pawn&&root==other.root&&mesh==other.mesh&&module==other.module&&
            owner==other.owner&&feature_route==other.feature_route&&raw_state==other.raw_state&&
            alive==other.alive&&feature==other.feature&&has_waypoint==other.has_waypoint&&
            movement_anchor_detail::SamePosition(waypoint,other.waypoint)&&rec_time==other.rec_time&&
            server_time==other.server_time&&waypoint_server_time==other.waypoint_server_time;
    }
};

inline bool ValidMovementAnchor(const MovementAnchor& anchor) {
    using movement_anchor_detail::Pointer;
    const bool owned=!anchor.root_owner.pawn||(anchor.root_owner.pawn==anchor.pawn&&
        anchor.root_owner.transform==anchor.root&&Pointer(anchor.root_owner.native)&&
        Pointer(anchor.root_owner.object)&&Pointer(anchor.root_owner.entries)&&
        anchor.root_owner.count>0&&anchor.root_owner.count<=256);
    return owned&&Pointer(anchor.pawn)&&Pointer(anchor.root)&&Pointer(anchor.mesh)&&Pointer(anchor.module)&&
        anchor.owner==anchor.pawn&&anchor.alive==1&&anchor.feature==1&&anchor.has_waypoint==1&&
        Pointer(anchor.feature_route[0])&&Pointer(anchor.feature_route[1])&&Pointer(anchor.feature_route[2])&&
        movement_anchor_detail::Finite(anchor.waypoint)&&std::isfinite(anchor.rec_time)&&anchor.rec_time>=0;
}

inline bool ReadMovementAnchor(const MemoryRead& read,std::uint64_t base,std::uint64_t pawn,
                               MovementAnchor& out,bool native_root=false) {
    using movement_anchor_detail::Read;
    using movement_anchor_detail::Pointer;
    out={};MovementAnchor candidate;candidate.pawn=pawn;
    if(native_root){if(!ReadPawnRootIdentity(read,pawn,candidate.root_owner))return false;candidate.root=candidate.root_owner.transform;}
    if(!Pointer(base)||!Pointer(pawn)||
       !Read(read,pawn,0x3f8,candidate.alive)||candidate.alive!=1||
       (!native_root&&!Read(read,pawn,0x18,candidate.root))||!Pointer(candidate.root)||
       !Read(read,pawn,0x468,candidate.mesh)||!Pointer(candidate.mesh)||
       !Read(read,pawn,0xe48,candidate.module)||!Pointer(candidate.module)||
       !Read(read,candidate.module,0x38,candidate.owner)||candidate.owner!=pawn||
       !Read(read,candidate.module,0xa8,candidate.raw_state)||
       !Read(read,base,0xc649310,candidate.feature_route[0])||!Pointer(candidate.feature_route[0])||
       !Read(read,candidate.feature_route[0],0,candidate.feature_route[1])||!Pointer(candidate.feature_route[1])||
       !Read(read,candidate.feature_route[1],0xa0,candidate.feature_route[2])||!Pointer(candidate.feature_route[2])||
       !Read(read,candidate.feature_route[2],0xa,candidate.feature))return false;
    candidate.has_waypoint=candidate.raw_state[0x18];
    std::memcpy(&candidate.server_time,candidate.raw_state.data()+4,sizeof(candidate.server_time));
    std::memcpy(&candidate.waypoint,candidate.raw_state.data()+0x1c,sizeof(candidate.waypoint));
    std::memcpy(&candidate.rec_time,candidate.raw_state.data()+0x28,sizeof(candidate.rec_time));
    std::memcpy(&candidate.waypoint_server_time,candidate.raw_state.data()+0x2c,sizeof(candidate.waypoint_server_time));
    if(!ValidMovementAnchor(candidate))return false;
    if(native_root){PawnRootIdentity again;if(!ReadPawnRootIdentity(read,pawn,again)||!(candidate.root_owner==again))return false;}
    out=candidate;return true;
}

// A compatible transition permits a NEW complete pose read, not publishing
// a mixture of two updates. RealSaveSimulatedMoveData writes the finite,
// non-negative distance-to-server float at module+0xb0 before its clocks and
// waypoint (live ARM64 0x65c2740..0x65c27d4). That auxiliary value is not an
// identity or lifecycle token. Likewise module+0xac is the ServerTime of the
// logical-frame-sorted movement queue's tail (0x65c2758..0x65c275c), NOT the
// accepted waypoint clock. It may regress while the waypoint is unchanged;
// only +0xd0/+0xd4 govern waypoint freshness. Other unclassified bytes remain
// fail-closed, and a published sample still requires full anchor equality.
inline bool IsForwardMovementAnchor(const MovementAnchor& before,const MovementAnchor& after) {
    if(!ValidMovementAnchor(before)||!ValidMovementAnchor(after)||
       !(before.root_owner==after.root_owner)||before.pawn!=after.pawn||before.root!=after.root||
       before.mesh!=after.mesh||before.module!=after.module||before.owner!=after.owner||
       before.feature_route!=after.feature_route||before.alive!=after.alive||
       before.feature!=after.feature||before.has_waypoint!=after.has_waypoint||
       after.rec_time<before.rec_time||after.waypoint_server_time<before.waypoint_server_time)return false;
    float distance_before=0,distance_after=0;
    std::memcpy(&distance_before,before.raw_state.data()+8,sizeof(float));
    std::memcpy(&distance_after,after.raw_state.data()+8,sizeof(float));
    if(!std::isfinite(distance_before)||!std::isfinite(distance_after)||
       distance_before<0||distance_after<0)return false;
    const bool token_advanced=after.rec_time>before.rec_time||
        after.waypoint_server_time>before.waypoint_server_time;
    if(!token_advanced&&!movement_anchor_detail::SamePosition(before.waypoint,after.waypoint))return false;
    if(!token_advanced&&after.server_time==before.server_time&&distance_before==distance_after)return false;
    for(std::size_t i=0;i<before.raw_state.size();++i){
        if((i>=4&&i<12)||i==0x18||i>=0x1c)continue;
        if(before.raw_state[i]!=after.raw_state[i])return false;
    }
    return true;
}

// A local observation gate, not an absolute realtime guarantee. A new pawn,
// life or scene first establishes a baseline, then must demonstrate progress
// in both server-waypoint time and receive time. An accepted unchanged token
// can remain usable without inventing a TTL absent from the native getter.
class MovementAnchorTracker {
public:
    void Clear() { states_.clear(); }
    void Invalidate(std::uint64_t pawn) { states_.erase(pawn); }
    bool Accept(std::uint64_t world,std::uint64_t game,const MovementAnchor& anchor) {
        using movement_anchor_detail::Pointer;
        if(!Pointer(world)||!Pointer(game)) { Clear();return false; }
        if(!ValidMovementAnchor(anchor)) { Invalidate(anchor.pawn);return false; }
        auto& state=states_[anchor.pawn];
        if(!state.initialized||state.world!=world||state.game!=game||!SameIdentity(state.last,anchor)) {
            Baseline(state,world,game,anchor);return false;
        }
        if(anchor.rec_time<state.last.rec_time||anchor.waypoint_server_time<state.last.waypoint_server_time) {
            Baseline(state,world,game,anchor);return false;
        }
        if(SameToken(state.last,anchor)&&
           !movement_anchor_detail::SamePosition(state.last.waypoint,anchor.waypoint)) {
            Baseline(state,world,game,anchor);return false;
        }
        state.last=anchor;
        if(anchor.rec_time>state.baseline.rec_time&&
           anchor.waypoint_server_time>state.baseline.waypoint_server_time) {
            state.baseline=anchor;state.accepted=true;return true;
        }
        // A one-field update remains pending. It cannot inherit the accepted
        // status of the previous token, but the second field may catch up.
        return state.accepted&&SameToken(state.baseline,anchor)&&
            movement_anchor_detail::SamePosition(state.baseline.waypoint,anchor.waypoint);
    }
private:
    struct State {
        bool initialized=false,accepted=false;
        std::uint64_t world=0,game=0;
        MovementAnchor baseline{},last{};
    };
    std::unordered_map<std::uint64_t,State> states_;
    static bool SameIdentity(const MovementAnchor& a,const MovementAnchor& b) {
        return a.root_owner==b.root_owner&&a.pawn==b.pawn&&a.module==b.module&&a.owner==b.owner&&a.root==b.root&&a.mesh==b.mesh&&
            a.feature_route==b.feature_route;
    }
    static bool SameToken(const MovementAnchor& a,const MovementAnchor& b) {
        return a.rec_time==b.rec_time&&a.waypoint_server_time==b.waypoint_server_time;
    }
    static void Baseline(State& state,std::uint64_t world,std::uint64_t game,const MovementAnchor& anchor) {
        state={true,false,world,game,anchor,anchor};
    }
};

inline bool ReanchorPose(const MovementAnchor& anchor,const Vec3& raw_root,
                         const std::array<Joint,kBoneCount>& raw_joints,
                         std::array<Joint,kBoneCount>& out) {
    std::array<Joint,kBoneCount> candidate{};
    if(!ValidMovementAnchor(anchor)||!movement_anchor_detail::Finite(raw_root)) { out={};return false; }
    for(std::size_t i=0;i<raw_joints.size();++i) {
        if(!raw_joints[i].valid)continue;
        const auto& raw=raw_joints[i].world;
        if(!movement_anchor_detail::Finite(raw)) { out={};return false; }
        const Vec3 recovered{anchor.waypoint.x+(raw.x-raw_root.x),
                             anchor.waypoint.y+(raw.y-raw_root.y),
                             anchor.waypoint.z+(raw.z-raw_root.z)};
        if(!movement_anchor_detail::Finite(recovered)) { out={};return false; }
        candidate[i]={recovered,true};
    }
    out=candidate;return true;
}
} // namespace cfm
