#include "cfm/reader.hpp"
#include "cfm/sdk_offsets.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <unordered_set>

namespace cfm {
namespace {
// Visual continuity is deliberately longer than the control freshness
// windows.  A single strict pose/UDP read can miss a sampling turn while the
// actor is still the same pawn; retaining its last verified pose for this
// bounded interval avoids a visible blink without allowing aim or trigger to
// act on stale coordinates.
constexpr std::uint64_t kVisualActorHoldMs=350;
bool Pointer(std::uint64_t p) { return p>=0x10000 && p<(1ULL<<48) && (p&7)==0; }
template<class T> bool Read(const MemoryRead& read,std::uint64_t base,std::size_t offset,T& value) {
    value={};
    return read && Pointer(base) && offset<=std::numeric_limits<std::uint64_t>::max()-base &&
        read(base+offset,&value,sizeof(value));
}
std::size_t Idx(Bone b) { return static_cast<std::size_t>(b); }
}
bool ReadBoneReferences(const MemoryRead& read,std::uint64_t pawn,BoneReferences& out) {
    out={};
    std::uint64_t handler=0,biped=0;
    if (!Read(read,pawn,sdk::Pawn::m_AnimationEventHandler,handler) || !Pointer(handler) ||
        !Read(read,handler,sdk::AnimationEventHandler::BipedTargets,biped) || !Pointer(biped)) return false;
    const std::array<std::pair<Bone,std::size_t>,14> fields{{
        {Bone::Head,sdk::BipedReferences::head},{Bone::Pelvis,sdk::BipedReferences::pelvis},
        {Bone::LeftUpperArm,sdk::BipedReferences::leftUpperArm},
        {Bone::LeftForearm,sdk::BipedReferences::leftForearm},{Bone::LeftHand,sdk::BipedReferences::leftHand},
        {Bone::RightUpperArm,sdk::BipedReferences::rightUpperArm},
        {Bone::RightForearm,sdk::BipedReferences::rightForearm},{Bone::RightHand,sdk::BipedReferences::rightHand},
        {Bone::LeftThigh,sdk::BipedReferences::leftThigh},{Bone::LeftCalf,sdk::BipedReferences::leftCalf},
        {Bone::LeftFoot,sdk::BipedReferences::leftFoot},{Bone::RightThigh,sdk::BipedReferences::rightThigh},
        {Bone::RightCalf,sdk::BipedReferences::rightCalf},{Bone::RightFoot,sdk::BipedReferences::rightFoot}
    }};
    for (const auto& field:fields) {
        std::uint64_t p=0;
        if (Read(read,biped,field.second,p) && Pointer(p)) out.semantic[Idx(field.first)]=p;
    }
    std::uint64_t neck=0;
    if (Read(read,pawn,sdk::Pawn::m_NeckBoneTransform,neck) && Pointer(neck)) out.semantic[Idx(Bone::Neck)]=neck;
    if (!out.semantic[Idx(Bone::Head)]) {
        std::uint64_t head=0;
        if (Read(read,pawn,sdk::Pawn::m_HeadBoneTransform,head) && Pointer(head)) out.semantic[Idx(Bone::Head)]=head;
    }
    std::uint64_t spine=0,count=0;
    if (Read(read,biped,sdk::BipedReferences::spine,spine) && Pointer(spine) &&
        Read(read,spine,sdk::ManagedTransformArray::length,count) && count<=64 && count>0) {
        out.spine.resize(static_cast<std::size_t>(count));
        if (!read(spine+sdk::ManagedTransformArray::data,out.spine.data(),count*sizeof(std::uint64_t)))
            out.spine.clear();
        for (auto& p:out.spine) if (!Pointer(p)) p=0;
    }
    // The scene can change during a read. Reject a replaced reference chain.
    std::uint64_t current_handler=0,current_biped=0;
    if (!Read(read,pawn,sdk::Pawn::m_AnimationEventHandler,current_handler) || current_handler!=handler ||
        !Read(read,handler,sdk::AnimationEventHandler::BipedTargets,current_biped) || current_biped!=biped) {
        out={}; return false;
    }
    return true;
}

bool ResolveActorBones(const MemoryRead& read,const PositionResolver& position,
                       const ChestResolver& chest,std::uint64_t pawn,Actor& actor) {
    actor.joints={};
    if (!position) return false;
    BoneReferences refs;
    if (!ReadBoneReferences(read,pawn,refs)) return false;
    if (chest) { const auto p=chest(pawn); if (Pointer(p)) refs.semantic[Idx(Bone::Chest)]=p; }
    bool any=false;
    for (std::size_t i=0;i<kBoneCount;++i) {
        Vec3 p{};
        if (refs.semantic[i] && position(refs.semantic[i],p) && std::isfinite(p.x) &&
            std::isfinite(p.y) && std::isfinite(p.z)) {
            actor.joints[i]={p,true}; any=true;
        }
    }
    return any;
}

GameReader::GameReader(MemoryRead memory,SceneProvider provider)
    :memory_(std::move(memory)),provider_(std::move(provider)) {}
const char* ReaderRejectReasonName(ReaderRejectReason reason) {
    switch(reason) {
    case ReaderRejectReason::None:return "none";
    case ReaderRejectReason::Scene:return "scene";
    case ReaderRejectReason::AnchorBefore:return "anchor_before";
    case ReaderRejectReason::BoneMap:return "map";
    case ReaderRejectReason::PoseSnapshot:return "pose_snapshot";
    case ReaderRejectReason::RootIdentity:return "root";
    case ReaderRejectReason::Descendant:return "descendant";
    case ReaderRejectReason::BoneMapChanged:return "map_changed";
    case ReaderRejectReason::AnchorAfter:return "anchor_after";
    case ReaderRejectReason::AnchorChanged:return "anchor_changed";
    case ReaderRejectReason::Baseline:return "baseline";
    case ReaderRejectReason::Reanchor:return "reanchor";
    case ReaderRejectReason::EndScene:return "end_scene";
    case ReaderRejectReason::ActorInfo:return "actor_info";
    case ReaderRejectReason::ActorChanged:return "actor_changed";
    case ReaderRejectReason::UdpSession:return "udp_session";
    case ReaderRejectReason::UdpIdentity:return "udp_identity";
    case ReaderRejectReason::UdpFreshness:return "udp_freshness";
    case ReaderRejectReason::UdpPose:return "udp_pose";
    case ReaderRejectReason::Count:break;
    }
    return "unknown";
}
bool GameReader::read(Frame& frame,float width,float height,std::uint64_t timestamp,bool free_for_all,bool smoke_check,bool ballistic_aim,
                      FactionSelection faction) {
    frame={};
    diagnostics_.last={};
    ++diagnostics_.totals.samples;
    const auto rejection_baseline=provider_.diagnostics?provider_.diagnostics().events:0;
    const auto finish=[&](bool committed) {
        auto& last=diagnostics_.last;
        last.frame_committed=committed;
        last.published=committed?std::count_if(frame.actors.begin(),frame.actors.end(),[](const Actor& actor){
            return actor.alive&&actor.enemy&&std::any_of(actor.joints.begin(),actor.joints.end(),
                [](const Joint& joint){return joint.valid;});
        }):0;
        const auto rejections=provider_.diagnostics?provider_.diagnostics():ReaderRejections{};
        diagnostics_.rejected=core_rejections_;
        for(std::size_t i=0;i<kReaderRejectReasonCount;++i)
            diagnostics_.rejected[i]+=rejections.rejected[i];
        // A final frame rejection takes precedence over an earlier actor
        // rejection, which may otherwise coexist with a committed scene.
        if(last.last_reject==ReaderRejectReason::None&&rejections.events!=rejection_baseline) {
            last.last_reject=rejections.last_reject;
            last.rejected_pawn=rejections.last_rejected_pawn;
            last.rejected_joint=rejections.last_rejected_joint;
        }
        if(!rejections.scene_failure_stage.empty())
            last.scene_failure_stage=rejections.scene_failure_stage;
        if(last.last_reject!=ReaderRejectReason::None) {
            diagnostics_.last_reject=last.last_reject;
            diagnostics_.last_rejected_pawn=last.rejected_pawn;
            diagnostics_.last_rejected_joint=last.rejected_joint;
        }
        auto& total=diagnostics_.totals;
        total.scene_ok+=last.scene_ok;total.frame_committed+=committed;
        total.actors+=last.actors;total.alive+=last.alive;total.enemies+=last.enemies;
        total.attempted+=last.attempted;total.ready+=last.ready;total.published+=last.published;
        return committed;
    };
    const auto fail=[&](const char* error,ReaderRejectReason reason=ReaderRejectReason::Scene) {
        ++core_rejections_[static_cast<std::size_t>(reason)];
        diagnostics_.last.last_reject=reason;
        frame={};last_actors_.clear();cache_world_id_=cache_game_id_=0;
        cache_faction_=FactionSelection::Opposite;
        error_=error;return finish(false);
    };
    const auto exclude_local=[&]{
        last_actors_.erase(frame.local_actor_id);
        last_actors_.erase(frame.local_pawn_id);
        frame.actors.erase(std::remove_if(frame.actors.begin(),frame.actors.end(),[&](const Actor& actor){
            return IsLocalActor(frame,actor);
        }),frame.actors.end());
    };
    if (!provider_.scene || (provider_.strict_atomic_pose ? !provider_.semantic_bones : !provider_.position)) {
        return fail("Live scene/Transform resolver is not verified for this build");
    }
    // Keep the live scene reader in sync with the menu selection.  The
    // selection is intentionally applied before the scene is sampled: a
    // camp switch/replay must never make the provider re-enter its old
    // local-player/opposite-team path for one frame.
    if (provider_.set_faction) provider_.set_faction(faction);
    if (!provider_.scene(frame)) return fail("Scene snapshot failed");
    exclude_local();
    diagnostics_.last.scene_ok=true;
    diagnostics_.last.actors=frame.actors.size();
    frame.free_for_all=free_for_all;
    frame.faction_selection=faction;
    // A scene provider is allowed to set actor.enemy for legacy snapshots.
    // Capture that value before replacing it with the current-frame policy.
    frame.camp_counts={};
    for (auto& actor : frame.actors) {
        const bool provider_enemy = actor.enemy;
        actor.enemy = false;
        if (actor.camp >= 0 && actor.camp < static_cast<std::int32_t>(frame.camp_counts.size()))
            ++frame.camp_counts[static_cast<std::size_t>(actor.camp)];
        // The alive bit is verified below; this preliminary classification is
        // only useful to providers that do not expose local_camp.
        actor.enemy = ActorMatchesFaction(actor, frame.local_camp, free_for_all, faction, provider_enemy);
    }
    if (frame.actors.size()>256) return fail("Actor count exceeds 256");
    if (provider_.strict_atomic_pose &&
        (cache_world_id_!=frame.world_id||cache_game_id_!=frame.game_id||cache_faction_!=faction)) {
        // A world/game epoch or an explicit draw-camp change is a hard visual
        // identity boundary. Never carry a pose from the previous scene or
        // selected faction into the new actor set.
        last_actors_.clear();
        cache_world_id_=frame.world_id;cache_game_id_=frame.game_id;cache_faction_=faction;
    }
    std::unordered_set<std::uint64_t> active;
    for (auto& actor:frame.actors) {
        if (provider_.strict_atomic_pose) {actor.joints={};actor.drawing_root.reset();actor.motion.reset();}
        std::uint8_t alive=0;
        if (!Read(memory_,actor.id,sdk::Pawn::m_IsAlive,alive) || alive!=1) { actor.alive=false; continue; }
        actor.alive=true;
        ++diagnostics_.last.alive;
        actor.enemy=ActorMatchesFaction(actor,frame.local_camp,free_for_all,faction,actor.enemy);
        if (!actor.enemy) continue;
        ++diagnostics_.last.enemies;
        ++diagnostics_.last.attempted;
        if (provider_.strict_atomic_pose) {
            active.insert(actor.id);
            // Even a callback that partially writes before rejecting its
            // snapshot cannot leak those joints into an accepted frame.
            if (!provider_.semantic_bones(actor.id,actor)) {actor.joints={};actor.drawing_root.reset();actor.motion.reset();}
            auto cached=last_actors_.find(actor.id);
            const auto restore=[&](){
                // The continuity bridge is intentionally limited to UDP
                // actors. Algorithm/recovered poses have no independent
                // network timestamp and must keep their strict baseline
                // semantics instead of replaying an old anchor.
                if(actor.pose_identity_invalid||!actor.network_id||cached==last_actors_.end())return false;
                const auto& previous=cached->second;
                if(!previous.pose_frame_ms||timestamp<previous.pose_frame_ms||
                   timestamp-previous.pose_frame_ms>kVisualActorHoldMs)return false;
                // A network identity change means this pawn has been rebound;
                // the old pose must not be drawn on the new player.
                if(actor.network_id&&previous.network_id&&actor.network_id!=previous.network_id)return false;
                bool restored=false;
                for(std::size_t i=0;i<kBoneCount;++i){
                    if(actor.joints[i].valid)continue;
                    if(previous.joints[i].valid&&previous.sampled_ms[i]&&
                       timestamp>=previous.sampled_ms[i]&&
                       timestamp-previous.sampled_ms[i]<=kVisualActorHoldMs){
                        actor.joints[i]=previous.joints[i];restored=true;
                    }
                }
                if(restored){
                    if(!actor.drawing_root&&previous.drawing_root)actor.drawing_root=previous.drawing_root;
                    if(!actor.coordinate_timestamp_ms)actor.coordinate_timestamp_ms=previous.coordinate_timestamp_ms;
                    if(!actor.coordinate_visual_grace_ms)
                        actor.coordinate_visual_grace_ms=previous.coordinate_visual_grace_ms;
                }
                return restored;
            };
            const bool before_restore=std::any_of(actor.joints.begin(),actor.joints.end(),
                [](const Joint& joint){return joint.valid;});
            if(!before_restore)restore();
            const bool has_pose=std::any_of(actor.joints.begin(),actor.joints.end(),
                [](const Joint& joint){return joint.valid;});
            if(has_pose&&before_restore){
                // Only a pose read from this sampling turn advances the
                // cache timestamp. A restored pose keeps its original age;
                // otherwise repeated misses would renew stale coordinates
                // forever and could make the visual hold unbounded.
                auto& saved=last_actors_[actor.id];
                for(std::size_t i=0;i<kBoneCount;++i)if(actor.joints[i].valid){
                    saved.joints[i]=actor.joints[i];saved.sampled_ms[i]=timestamp;
                }
                saved.drawing_root=actor.drawing_root;
                saved.network_id=actor.network_id;
                saved.coordinate_timestamp_ms=actor.coordinate_timestamp_ms;
                saved.coordinate_visual_grace_ms=actor.coordinate_visual_grace_ms;
                saved.pose_frame_ms=timestamp;
            }
            diagnostics_.last.ready+=std::any_of(actor.joints.begin(),actor.joints.end(),
                                                [](const Joint& joint){return joint.valid;});
            continue;
        }
        active.insert(actor.id);
        // Resolve the current named model first. Avoid rereading the managed
        // Biped cache when the verified semantic pose is already complete.
        if (provider_.semantic_bones) provider_.semantic_bones(actor.id,actor);
        bool complete=true;
        for (const auto& joint:actor.joints) complete=complete&&joint.valid;
        if (!complete) {
            Actor managed;
            ResolveActorBones(memory_,provider_.position,provider_.chest,actor.id,managed);
            for (std::size_t i=0;i<kBoneCount;++i)
                if (!actor.joints[i].valid) actor.joints[i]=managed.joints[i];
        }
        auto& cached=last_actors_[actor.id];
        for (std::size_t i=0;i<kBoneCount;++i) {
            if (actor.joints[i].valid) {
                cached.joints[i]=actor.joints[i]; cached.sampled_ms[i]=timestamp;
            } else if (cached.joints[i].valid && timestamp>=cached.sampled_ms[i] &&
                       timestamp-cached.sampled_ms[i]<=50) {
                actor.joints[i]=cached.joints[i];
                // A fallback never renews its original sample time. Keep
                // world coordinates so a new camera still reprojects it.
            } else cached.joints[i]={};
        }
        diagnostics_.last.ready+=std::any_of(actor.joints.begin(),actor.joints.end(),
                                            [](const Joint& joint){return joint.valid;});

    }
    for (auto it=last_actors_.begin();it!=last_actors_.end();)
        if (!active.count(it->first)) it=last_actors_.erase(it); else ++it;
    frame.width=width; frame.height=height; frame.timestamp_ms=timestamp; frame.valid=true;
    if (provider_.finalize_scene ? !provider_.finalize_scene(frame) :
        (provider_.end_scene && !provider_.end_scene()))
        return fail("Scene changed during pose sampling",ReaderRejectReason::EndScene);
    // Respawn/controller hand-off may change the local identity in the final
    // scene check. Never publish that pawn or restore its cached visual pose.
    exclude_local();
    frame.smoke.reset();
    frame.ballistic.reset();
    if(ballistic_aim&&provider_.ballistic){
        BallisticSnapshot sample;
        if(provider_.ballistic(frame,sample)&&sample.world_id==frame.world_id&&sample.game_id==frame.game_id&&
           sample.timestamp_ms==timestamp&&sample.pawn_id==frame.local_pawn_id&&sample.weapon_id==frame.local_weapon_id)
            frame.ballistic=std::move(sample);
        frame.ballistic_read_stage=provider_.ballistic_stage?provider_.ballistic_stage():"unclassified";
        diagnostics_.last.ballistic_read_stage=frame.ballistic_read_stage;
    }
    if(smoke_check&&provider_.smoke){
        SmokeSnapshot smoke;
        if(provider_.smoke(frame,smoke)&&smoke.world_id==frame.world_id&&smoke.game_id==frame.game_id&&
           smoke.timestamp_ms==timestamp)frame.smoke=std::move(smoke);
    }
    error_.clear(); return finish(true);
}

bool GameReader::refresh_camera(Frame& frame,float width,float height,std::uint64_t timestamp) {
    if (provider_.strict_atomic_pose) {
        error_="Atomic pose requires the sampled scene camera";
        return false;
    }
    if (!frame.valid || !provider_.camera) {
        error_="Live camera resolver is not verified for this build";
        return false;
    }
    Matrix4 view_projection{};
    float horizontal_fov=0;
    if (!provider_.camera(view_projection,horizontal_fov)) {
        error_="Camera refresh failed";
        return false;
    }
    frame.view_projection=view_projection;
    frame.horizontal_fov=horizontal_fov;
    frame.width=width;
    frame.height=height;
    // Keep the actor sampling timestamp.  A camera refresh must never make a
    // stale target eligible for the gyro controller.
    (void)timestamp;
    error_.clear();
    return true;
}
} // namespace cfm
