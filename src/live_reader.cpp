#include "cfm/live_reader.hpp"
#include "cfm/collision.hpp"
#include "cfm/live_offsets.hpp"
#include "cfm/sdk_offsets.hpp"
#include "cfm/transform_offsets.hpp"
#include "live_pawn_protection.hpp"
#include "live_protected_fields.hpp"
#include "live_player_info_binding.hpp"
#include "live_network_identity.hpp"
#include "cfm/udp_live.hpp"
#include "live_smoke.hpp"
#include "live_ballistic.hpp"
#include "live_world_camera.hpp"
#include "live_pose_snapshot.hpp"
#include "live_coordinate_recovery.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <limits>
#include <map>
#include <utility>
#include <unordered_set>

namespace cfm {
namespace {
bool Ptr(std::uint64_t p){return p>=0x10000&&p<(1ULL<<48)&&(p&7)==0;}
template<class T> bool Read(const MemoryRead& read,std::uint64_t p,std::size_t off,T& out){
    out={};return read&&Ptr(p)&&off<(1ULL<<48)-p&&read(p+off,&out,sizeof(out));
}
bool Finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
// During an in-match side switch the local camp field briefly reports 0 or
// the observer/replay value 3.  Those are valid transition states, not a new
// world/session.  Values outside the engine's small enum remain invalid.
bool ValidCamp(std::int32_t camp){return camp>=0&&camp<=6;}
bool PlayerName(const MemoryRead& read,std::uint64_t pointer,std::string& out){
    using namespace live_offsets;
    out.clear();std::int32_t length=0,again=0;
    if(!Read(read,pointer,String::Length,length)||length<0||
       length>static_cast<std::int32_t>(String::MaximumNameUnits))return false;
    std::array<std::uint16_t,String::MaximumNameUnits> units{};
    if(length&&!read(pointer+String::Data,units.data(),static_cast<std::size_t>(length)*2))return false;
    if(!Read(read,pointer,String::Length,again)||again!=length)return false;
    for(int i=0;i<length;++i){
        std::uint32_t cp=units[static_cast<std::size_t>(i)];
        if(cp>=0xd800&&cp<=0xdbff){
            if(i+1<length&&units[static_cast<std::size_t>(i+1)]>=0xdc00&&
               units[static_cast<std::size_t>(i+1)]<=0xdfff){
                cp=0x10000+((cp-0xd800)<<10)+(units[static_cast<std::size_t>(++i)]-0xdc00);
            }else cp=0xfffd;
        }else if(cp>=0xdc00&&cp<=0xdfff)cp=0xfffd;
        // Names are a single line. Strip control/bidi formatting characters.
        if(cp<0x20||(cp>=0x7f&&cp<=0x9f)||(cp>=0x2028&&cp<=0x202e)||
           (cp>=0x2066&&cp<=0x2069))continue;
        if(cp<0x80)out.push_back(static_cast<char>(cp));
        else if(cp<0x800){out.push_back(static_cast<char>(0xc0|(cp>>6)));out.push_back(static_cast<char>(0x80|(cp&63)));}
        else if(cp<0x10000){out.push_back(static_cast<char>(0xe0|(cp>>12)));out.push_back(static_cast<char>(0x80|((cp>>6)&63)));out.push_back(static_cast<char>(0x80|(cp&63)));}
        else{out.push_back(static_cast<char>(0xf0|(cp>>18)));out.push_back(static_cast<char>(0x80|((cp>>12)&63)));out.push_back(static_cast<char>(0x80|((cp>>6)&63)));out.push_back(static_cast<char>(0x80|(cp&63)));}
    }
    return true;
}
struct Trs{Vec3 position;std::array<float,4> q;Vec3 scale;};
static_assert(sizeof(Trs)==0x28,"Transform TRS ABI");
Vec3 Apply(const Trs& t,Vec3 p){
    p={p.x*t.scale.x,p.y*t.scale.y,p.z*t.scale.z};
    const float x=t.q[0],y=t.q[1],z=t.q[2],w=t.q[3];
    const Vec3 cross{2*(y*p.z-z*p.y),2*(z*p.x-x*p.z),2*(x*p.y-y*p.x)};
    return {t.position.x+p.x+w*cross.x+y*cross.z-z*cross.y,
            t.position.y+p.y+w*cross.y+z*cross.x-x*cross.z,
            t.position.z+p.z+w*cross.z+x*cross.y-y*cross.x};
}
bool Valid(const Trs& t){
    return Finite(t.position)&&Finite(t.scale)&&std::all_of(t.q.begin(),t.q.end(),[](float x){return std::isfinite(x);});
}

std::array<float,4> MultiplyQuaternion(const std::array<float,4>& a,const std::array<float,4>& b){
    return {a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
            a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
            a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
            a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
}
bool NativePosition(const MemoryRead& read,std::uint64_t native,Vec3& out);

// All semantic joints in one TransformData hierarchy share one local TRS
// snapshot. This both reduces syscalls and prevents each limb from reading a
// different root pose while Unity is updating it.
bool NativePositions(const MemoryRead& read,
                     const std::array<std::uint64_t,kBoneCount>& nodes,
                     std::array<Joint,kBoneCount>& joints) {
    struct Handle { std::uint64_t data=0; std::uint32_t index=0; };
    struct Group {
        std::uint64_t trs=0,parents=0;
        std::uint32_t max_index=0;
        std::vector<std::int32_t> links;
        std::vector<Trs> values;
        std::vector<std::uint32_t> required;
    };
    std::array<Handle,kBoneCount> handles{};
    std::map<std::uint64_t,Group> groups;
    for (std::size_t i=0;i<kBoneCount;++i) {
        if (!nodes[i]) continue;
        auto& h=handles[i];
        if (!Read(read,nodes[i],0x40,h.data)||!Ptr(h.data)||
            !Read(read,nodes[i],0x48,h.index)||h.index>=4096) return false;
        auto& group=groups[h.data];
        group.max_index=std::max(group.max_index,h.index);
    }
    for (auto& entry:groups) {
        auto& group=entry.second;
        if (!Read(read,entry.first,8,group.trs)||!Ptr(group.trs)||
            !Read(read,entry.first,0x10,group.parents)||!Ptr(group.parents)) return false;
        // Read only the required prefix. A parent outside it expands the
        // prefix within a fixed bound; cycles are checked during evaluation.
        for (unsigned pass=0;;++pass) {
            if (pass>=256) return false;
            group.links.resize(group.max_index+1);
            if (!read(group.parents,group.links.data(),group.links.size()*4)) return false;
            auto maximum=group.max_index;
            for (std::size_t i=0;i<kBoneCount;++i) if (handles[i].data==entry.first) {
                std::int32_t at=static_cast<std::int32_t>(handles[i].index);
                unsigned depth=0;
                while (at>=0 && static_cast<std::uint32_t>(at)<=group.max_index) {
                    if (++depth>256) return false;
                    at=group.links[at];
                }
                if (at>=4096) return false;
                if (at>=0) maximum=std::max(maximum,static_cast<std::uint32_t>(at));
            }
            if (maximum==group.max_index) break;
            group.max_index=maximum;
        }
        // Only ancestors that affect the selected joints participate in the
        // consistency check. Other animated nodes in this allocation cannot
        // invalidate this pose.
        std::unordered_set<std::uint32_t> required;
        for(const auto& handle:handles) if(handle.data==entry.first){
            std::int32_t at=static_cast<std::int32_t>(handle.index);
            unsigned depth=0;
            while(at>=0){
                if(++depth>256||static_cast<std::size_t>(at)>=group.links.size())return false;
                required.insert(static_cast<std::uint32_t>(at));
                at=group.links[static_cast<std::size_t>(at)];
            }
        }
        group.required.assign(required.begin(),required.end());
        group.values.resize(group.links.size());
        std::vector<Trs> check(group.values.size());
        bool stable=false;
        for (int attempt=0;attempt<3&&!stable;++attempt) {
            if (!read(group.trs,group.values.data(),group.values.size()*sizeof(Trs))||
                !read(group.trs,check.data(),check.size()*sizeof(Trs))) return false;
            stable=std::all_of(group.required.begin(),group.required.end(),[&](auto index){
                return std::memcmp(&group.values[index],&check[index],sizeof(Trs))==0;
            });
        }
        if (!stable) return false;
        std::vector<std::int32_t> check_links(group.links.size());
        std::uint64_t again_trs=0,again_parents=0;
        if (!read(group.parents,check_links.data(),check_links.size()*4)||
            !std::all_of(group.required.begin(),group.required.end(),[&](auto index){
                return check_links[index]==group.links[index];
            })||
            !Read(read,entry.first,8,again_trs)||again_trs!=group.trs||
            !Read(read,entry.first,0x10,again_parents)||again_parents!=group.parents) return false;
    }
    std::array<Joint,kBoneCount> result{};
    for (std::size_t i=0;i<kBoneCount;++i) {
        if (!nodes[i]) continue;
        const auto& h=handles[i]; const auto& group=groups.at(h.data);
        const auto& local=group.values[h.index];
        if (!Valid(local)) return false;
        Vec3 value=local.position;
        std::int32_t at=group.links[h.index];
        unsigned depth=0;
        while (at>=0) {
            if (++depth>256 || static_cast<std::size_t>(at)>=group.values.size()) return false;
            const auto& parent=group.values[at];
            if (!Valid(parent)) return false;
            value=Apply(parent,value); at=group.links[at];
        }
        std::uint64_t again_data=0;std::uint32_t again_index=0;
        if (!Finite(value)||!Read(read,nodes[i],0x40,again_data)||again_data!=h.data||
            !Read(read,nodes[i],0x48,again_index)||again_index!=h.index) return false;
        result[i]={value,true};
    }
    joints=result;
    return !groups.empty();
}

bool ReadName(const MemoryRead& read,std::uint64_t text,std::array<char,64>& name) {
    if (text<0x10000||text>=(1ULL<<48)) return false;
    name={};
    // Bounded chunks never cross a 4 KiB page. Byte fallback handles a short
    // readable tail (and sparse offline captures), instead of using one
    // syscall per character on every live model node.
    for (std::size_t offset=0;offset<name.size();) {
        const auto size=std::min<std::size_t>(name.size()-offset,4096-((text+offset)&4095));
        if (read(text+offset,name.data()+offset,size)) {
            if (std::memchr(name.data()+offset,0,size)) return true;
            offset+=size;
        } else {
            if (!read(text+offset,&name[offset],1)) return false;
            if (!name[offset++]) return true;
        }
    }
    return false;
}

bool NativePose(const MemoryRead& read,std::uint64_t native,Vec3& position,std::array<float,4>& rotation){
    std::uint64_t data=0,trs=0,parents=0;std::uint32_t index=0;
    if(!Read(read,native,0x40,data)||!Read(read,native,0x48,index)||index>1000000||
       !Read(read,data,8,trs)||!Read(read,data,0x10,parents))return false;
    Trs value{};
    if(!Read(read,trs,static_cast<std::size_t>(index)*40,value)||!Valid(value))return false;
    auto unit=[](const Trs& t){return std::abs(t.scale.x-1)<1e-5f&&std::abs(t.scale.y-1)<1e-5f&&std::abs(t.scale.z-1)<1e-5f;};
    if(!unit(value))return false;
    position=value.position;rotation=value.q;
    std::int32_t parent=-1;std::unordered_set<std::uint32_t> seen{index};
    if(!Read(read,parents,static_cast<std::size_t>(index)*4,parent))return false;
    while(parent>=0){
        if(parent>1000000||seen.size()>256||!seen.insert(static_cast<std::uint32_t>(parent)).second)return false;
        if(!Read(read,trs,static_cast<std::size_t>(parent)*40,value)||!Valid(value)||!unit(value))return false;
        position=Apply(value,position);rotation=MultiplyQuaternion(value.q,rotation);
        if(!Read(read,parents,static_cast<std::size_t>(parent)*4,parent))return false;
    }
    std::uint64_t again=0;std::uint32_t again_index=0;
    const float norm=rotation[0]*rotation[0]+rotation[1]*rotation[1]+rotation[2]*rotation[2]+rotation[3]*rotation[3];
    return Finite(position)&&std::abs(norm-1)<0.001f&&Read(read,native,0x40,again)&&again==data&&
           Read(read,native,0x48,again_index)&&again_index==index;
}
bool ViewFromCameraPose(const MemoryRead& read,std::uint64_t native,std::array<float,16>& view){
    std::uint64_t object=0,entries=0,count=0,transform=0;
    if(!Read(read,native,0x38,object)||!Read(read,object,0x38,entries)||
       !Read(read,object,0x48,count)||count==0||count>256)return false;
    for(std::uint64_t i=0;i<count;++i){
        std::uint32_t type=0;
        if(!Read(read,entries,i*16,type))return false;
        // Runtime RTTI range at Unity+0x123a868 is {114,2} on this build.
        if(type>=114&&type<116){if(!Read(read,entries,i*16+8,transform))return false;break;}
    }
    Vec3 p{};std::array<float,4> q{};
    if(!Ptr(transform)||!NativePose(read,transform,p,q))return false;
    const float x=q[0],y=q[1],z=q[2],w=q[3];
    const float rotation[3][3]={{1-2*y*y-2*z*z,2*x*y-2*z*w,2*x*z+2*y*w},
                               {2*x*y+2*z*w,1-2*x*x-2*z*z,2*y*z-2*x*w},
                               {2*x*z-2*y*w,2*y*z+2*x*w,1-2*x*x-2*y*y}};
    view={};
    for(int row=0;row<3;++row){
        const float sign=row==2?-1.0f:1.0f;
        for(int col=0;col<3;++col)view[col*4+row]=sign*rotation[col][row];
        view[12+row]=-(view[row]*p.x+view[4+row]*p.y+view[8+row]*p.z);
    }
    view[15]=1;
    std::uint64_t again_entries=0,again_count=0,again_object=0;
    return Read(read,native,0x38,again_object)&&again_object==object&&
           Read(read,object,0x38,again_entries)&&again_entries==entries&&
           Read(read,object,0x48,again_count)&&again_count==count;
}
bool ReadNativeCameraRenderMatrices(const MemoryRead&,std::uint64_t,Matrix4&,float&);
struct State{
    MemoryRead read;std::uint64_t base;
    CoordinateMode coordinate_mode=CoordinateMode::None;
    // Explicit camp selection is a renderer/target policy, not a property of
    // the local player.  Keeping it in the live state lets the scene reader
    // tolerate a local controller hand-off (camp switch/death replay) while
    // GameReader still applies the same policy to every actor in the frame.
    FactionSelection faction=FactionSelection::Opposite;
    std::shared_ptr<udp::CoordinateSource> network;
    bool read_player_names=true;
    NetworkIdentityTracker network_identities;
    // Fine-grained stage for the most recent Scene rejection.  Diagnostic
    // only: all existing validation gates remain strict.
    std::string scene_failure_stage;
    std::uint64_t scene_failure_world=0,scene_failure_game=0;
    bool fixed_faction() const {
        return faction==FactionSelection::Defender||faction==FactionSelection::Infiltrator;
    }
    static std::uint64_t Now(){return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();}
    bool RecoverMetadata()const{return coordinate_mode!=CoordinateMode::None;}
    ReaderRejections rejections{};
    void Reject(ReaderRejectReason reason,std::uint64_t pawn=0,std::size_t joint=kBoneCount){
        ++rejections.rejected[static_cast<std::size_t>(reason)];++rejections.events;
        rejections.last_reject=reason;rejections.last_rejected_pawn=pawn;
        rejections.last_rejected_joint=joint;
    }
    bool LocalPawnHandle(std::uint64_t pawn) const {
        if(!Ptr(pawn))return false;
        std::uint8_t alive=0;
        // A replay/observer pawn is allowed to be dead; the field only needs
        // to be readable and remain within the engine's boolean domain.  This
        // rejects torn pointers without requiring a live PlayerInfo binding.
        return Read(read,pawn,live_offsets::Field::PawnAlive,alive)&&alive<=1;
    }
    bool RootPosition(std::uint64_t pawn,Vec3& out,std::uint64_t* identity=nullptr){
        std::uint64_t transform=0;
        if(!Read(read,pawn,0x18,transform)||!ReadTransformPosition(read,transform,out))return false;
        if(identity)*identity=transform;
        return true;
    }
    struct TreeIdentity {
        std::uint64_t native=0,children=0;
        std::vector<std::uint64_t> nodes;
    };
    struct BoneMap {
        std::uint64_t mesh=0,root=0,children=0;
        std::int32_t child_count=0;
        std::array<std::uint64_t,kBoneCount> nodes{},objects{};
        std::vector<TreeIdentity> ancestry;
    };
    // Only the sampling thread accesses this map. Camera providers have their
    // own State and never share GameReader's mutable error/cache state.
    std::unordered_map<std::uint64_t,BoneMap> bone_maps;
    MovementAnchorTracker anchor_tracker;
    PlayerInfoBindingTracker info_bindings;
    bool CurrentPlayerInfo(const ProtectedFieldsSnapshot& fields,std::uint64_t game,std::uint64_t pawn,
                           std::uint8_t alive,std::uint64_t& raw,std::uint64_t& info,std::int32_t& camp){
        if(coordinate_mode==CoordinateMode::Udp){
            if(alive!=1){network_identities.Invalidate(pawn);return ResolveStablePlayerInfo(read,fields,pawn,raw,info,camp);}
            return network_identities.ResolveGrace(read,fields,game,pawn,Now(),raw,info,camp,
                                                   udp::kLiveCoordinateGraceMs);
        }
        if(ResolveStablePlayerInfo(read,fields,pawn,raw,info,camp)){
            if(coordinate_mode==CoordinateMode::Algorithm&&alive==1)info_bindings.Observe(read,fields,game,pawn,info);
            else info_bindings.Invalidate(pawn);
            return true;
        }
        if(coordinate_mode==CoordinateMode::Algorithm&&alive==1)
            return info_bindings.ResolveShadow(read,fields,game,pawn,raw,info,camp);
        info_bindings.Invalidate(pawn);return false;
    }
    struct ActorIdentity {
        std::uint64_t pawn=0,raw_info=0,info=0;
        std::int32_t camp=0;
        std::uint8_t alive=0;
        std::uint32_t network_id=0;
        std::uint64_t network_since_ms=0;
    };
    struct SceneIdentity {
        std::uint64_t ws=0,es=0,cs=0,wm=0,world=0,game=0,raw_list=0,list=0,items=0;
        // `localpawn` is the route-bound passthrough pawn used by protected
        // roster decoding, not an independent exclusion identity. It may
        // differ from the current action/controller pawn after a replay or
        // side switch.  Keep a separate action pawn so weapon/ADS/fire reads
        // never come from an observer proxy.
        std::uint64_t engine=0,local=0,controller=0,localpawn=0,action_localpawn=0,
                      camera=0,camera_native=0;
        std::uint64_t capacity=0;
        std::int32_t camp=0,count=0;
        ProtectedFieldsSnapshot fields;
        PawnProtection protection;
        std::vector<std::uint64_t> raw_pawns;
        std::vector<ActorIdentity> actors;
    } scene_identity;
    bool have_scene_identity=false;
    struct SampledPose { MovementAnchor anchor; detail::PoseSnapshot pose; };
    std::unordered_map<std::uint64_t,SampledPose> sampled_anchors;
    struct NetworkPose { NetworkIdentity identity;detail::PoseSnapshot pose;udp::Sample sample; };
    std::unordered_map<std::uint64_t,NetworkPose> sampled_network;
    // A UDP packet or a pose read can legitimately miss one sampling turn
    // while the game is updating a pawn.  Keep only the last fully verified
    // pose for a bounded transport grace; it is used for visual continuity,
    // never as an aim/trigger freshness extension.
    std::unordered_map<std::uint64_t,NetworkPose> network_visual_cache;
    // An unavailable PlayerInfo never supplies camp, identity or coordinates.
    // Independently observed network lifecycles may still be tracked, but only
    // after the full scene and a second compatible anchor have been verified.
    std::vector<MovementAnchor> info_pending_anchors;
    void ClearRecovery(){
        info_bindings.Clear();
        anchor_tracker.Clear();sampled_anchors.clear();info_pending_anchors.clear();have_scene_identity=false;
        sampled_network.clear();network_identities.Clear();
        network_visual_cache.clear();
        scene_failure_world=scene_failure_game=0;
    }
    // Keep the current-session identity/UDP bindings through a short camera or
    // controller hand-off (death replay, spectator view, or a side-switch
    // animation) only when the engine still reports the same world/game.
    // A new world/game always takes the full cold-reset path.
    bool PreserveSceneTransition() const {
        if(!have_scene_identity||!scene_failure_world||!scene_failure_game||
           scene_failure_world!=scene_identity.world||scene_failure_game!=scene_identity.game)
            return false;
        return scene_failure_stage=="controller"||scene_failure_stage=="controller_pawn"||
               scene_failure_stage=="local_camp_read"||scene_failure_stage=="local_camp_value"||
               scene_failure_stage=="roster_header_or_camera"||scene_failure_stage=="final_controller"||
               scene_failure_stage=="final_camera"||
               scene_failure_stage.rfind("protected_fields.",0)==0||
               scene_failure_stage.rfind("final_protected_fields.",0)==0;
    }
    void KeepSceneTransitionRecovery(){
        sampled_anchors.clear();sampled_network.clear();info_pending_anchors.clear();
    }
    bool BoneMapCurrent(std::uint64_t pawn,const BoneMap& map){
        std::uint64_t mesh=0,root=0,children=0;std::int32_t count=0;
        if(!Read(read,pawn,live_offsets::Field::PawnMesh,mesh)||mesh!=map.mesh||
           !Read(read,mesh,unity_offsets::ManagedNative,root)||root!=map.root||
           !Read(read,root,0x88,count)||count!=map.child_count||
           (count&&(!Read(read,root,0x78,children)||children!=map.children)))return false;
        for(const auto& parent:map.ancestry){
            if(!Read(read,parent.native,0x88,count)||count!=static_cast<std::int32_t>(parent.nodes.size()))return false;
            if(count){
                std::vector<std::uint64_t> nodes(parent.nodes.size());
                if(!Read(read,parent.native,0x78,children)||children!=parent.children||
                   !read(children,nodes.data(),nodes.size()*8)||nodes!=parent.nodes)return false;
            }
        }
        for(std::size_t i=0;i<kBoneCount;++i)if(map.nodes[i]){
            std::uint64_t object=0;
            if(!Read(read,map.nodes[i],0x38,object)||object!=map.objects[i])return false;
        }
        return true;
    }
    static void FinishRosterIdentity(Frame& frame,std::uint64_t marker,bool controller_known){
        const auto before=frame.actors.size();
        frame.actors.erase(std::remove_if(frame.actors.begin(),frame.actors.end(),
            [&](const Actor& actor){return IsLocalActor(frame,actor);}),frame.actors.end());
        if(!frame.roster_diagnostics)return;
        auto& d=*frame.roster_diagnostics;
        d.self_excluded+=static_cast<std::uint32_t>(before-frame.actors.size());
        d.controller_known=controller_known;
        d.marker_differs=marker&&frame.local_actor_id&&marker!=frame.local_actor_id;
        d.nonlocal_marker_retained=d.nonlocal_marker_with_pose=0;
        if(d.marker_differs)for(const auto& actor:frame.actors)if(actor.id==marker){
            ++d.nonlocal_marker_retained;
            d.nonlocal_marker_with_pose+=actor.alive&&std::any_of(actor.joints.begin(),actor.joints.end(),
                [](const Joint& joint){return joint.valid;});
        }
    }
    bool EndScene(Frame* result=nullptr){
        using namespace live_offsets;
        if(!have_scene_identity)return false;
        const auto& s=scene_identity;
        std::uint64_t check=0;std::int32_t value=0,final_camp=s.camp;
        ProtectedFieldsSnapshot fields;PawnProtection protection;
        if(!Static(TypeInfo::WorldManagerSlotRva,"WorldManager",check)||check!=s.ws||
           !Static(TypeInfo::GlobalEngineSlotRva,"GlobalEngine",check)||check!=s.es||
           !Static(TypeInfo::PlayerCameraSlotRva,"PlayerCamera",check)||check!=s.cs||
           !Read(read,s.ws,Static::WorldManagerInstance,check)||check!=s.wm||
           !Read(read,s.wm,Field::WorldManagerGameWorld,check)||check!=s.world||
           !Read(read,s.world,Field::BaseWorldGame,check)||check!=s.game||
           !Read(read,s.game,Field::BaseGameAllPlayerPawns,check)||check!=s.raw_list||
           !ReadProtectedFields(read,base,s.game,fields)||!(fields==s.fields)||
           !Read(read,s.list,List::Items,check)||check!=s.items||
           !Read(read,s.list,List::Size,value)||value!=s.count||
           !Read(read,s.items,Array::Length,check)||check!=s.capacity||
           !Read(read,s.es,Static::GlobalEngineInstance,check)||check!=s.engine||
           !Read(read,s.engine,Field::BaseEngineLocalPlayer,check)||check!=s.local)return false;
        std::uint64_t current_controller=0,current_action_pawn=0;
        bool current_pawn_read=false;
        const bool current_controller_read=Read(read,s.local,Field::LocalPlayerController,current_controller)&&
                                           Ptr(current_controller);
        if(!current_controller_read){
            if(!fixed_faction())return false;
            current_controller=s.controller;
            current_action_pawn=Ptr(s.action_localpawn)?s.action_localpawn:s.localpawn;
        }else{
            current_pawn_read=Read(read,current_controller,Field::ControllerPawn,current_action_pawn)&&
                                         Ptr(current_action_pawn);
            if(!current_pawn_read){
                if(!fixed_faction())return false;
                current_action_pawn=Ptr(s.action_localpawn)?s.action_localpawn:s.localpawn;
            }
        }
        const bool controller_handoff=current_controller!=s.controller||
                                       current_action_pawn!=s.action_localpawn;
        if(controller_handoff&&!fixed_faction())return false;
        if(!ReadPawnProtection(read,base,s.list,fixed_faction()?0:
                               (controller_handoff?current_action_pawn:s.action_localpawn),protection)){
            // The encoded roster route records the local pawn as part of its
            // context.  Keep that already-verified route through a same
            // world/game replay hand-off; the raw roster and protected fields
            // above still have to match this snapshot.
            if(!fixed_faction()||!controller_handoff||!s.protection.encoded)return false;
            protection=s.protection;
        }
        if(!(protection==s.protection||
             (fixed_faction()&&SamePawnProtectionSession(protection,s.protection))))return false;
        const bool final_camp_read=Read(read,s.local,Field::LocalPlayerCamp,final_camp)&&ValidCamp(final_camp);
        if(!final_camp_read&&!fixed_faction())return false;
        if(!final_camp_read)final_camp=s.camp;
        std::vector<std::uint64_t> pawns(s.raw_pawns.size());
        if((s.count&&!read(s.items+Array::Data,pawns.data(),pawns.size()*8))||pawns!=s.raw_pawns)return false;
        const auto omit=[&](std::uint64_t pawn){
            Reject(ReaderRejectReason::ActorChanged,pawn);
            if(result)result->actors.erase(std::remove_if(result->actors.begin(),result->actors.end(),
                [&](const Actor& actor){return actor.id==pawn;}),result->actors.end());
        };
        for(const auto& actor:s.actors){
            std::uint8_t alive=0;std::uint64_t raw_info=0,info=0;
            const bool same_life=Read(read,actor.pawn,Field::PawnAlive,alive)&&alive==actor.alive;
            const bool raw_ok=Read(read,actor.pawn,Field::PawnPlayerInfo,raw_info);
            const bool info_ok=raw_ok&&CurrentPlayerInfo(s.fields,s.game,actor.pawn,alive,raw_info,info,value);
            const auto identity=network_identities.Get(actor.pawn);
            const bool network_ok=coordinate_mode!=CoordinateMode::Udp||alive!=1||
                (identity&&identity->id==actor.network_id&&identity->since_ms==actor.network_since_ms);
            if(!same_life||!info_ok||info!=actor.info||!network_ok){
                if(!same_life||!raw_ok||(info_ok&&info!=actor.info))info_bindings.Invalidate(actor.pawn);
                if(!result){anchor_tracker.Invalidate(actor.pawn);return false;}
                omit(actor.pawn);sampled_anchors.erase(actor.pawn);
                MovementAnchor anchor;
                if(coordinate_mode==CoordinateMode::Algorithm&&same_life&&alive==1&&raw_ok&&!info_ok&&ReadMovementAnchor(read,base,actor.pawn,anchor,true))
                    info_pending_anchors.push_back(anchor);
                else anchor_tracker.Invalidate(actor.pawn);
            } else if(result) {
                // A side switch changes the camp field without changing the
                // PlayerInfo/native owner or the UDP identity.  It is a
                // classification update, not a new actor lifetime.
                for(auto& current:result->actors) if(current.id==actor.pawn){
                    current.camp=value;
                    break;
                }
            }
        }
        for(const auto& [pawn,sample]:sampled_anchors){
            const auto& anchor=sample.anchor;
            const auto map=bone_maps.find(pawn);
            PawnRootIdentity owner;
            if(!ReadPawnRootIdentity(read,pawn,owner)||!(owner==anchor.root_owner)||
               owner.transform!=sample.pose.root_identity.native||
               !Read(read,pawn,Field::PawnMesh,check)||check!=anchor.mesh||
               !Read(read,pawn,0xe48,check)||check!=anchor.module||
               !Read(read,anchor.module,0x38,check)||check!=pawn||
               map==bone_maps.end()||!BoneMapCurrent(pawn,map->second)){
                anchor_tracker.Invalidate(pawn);
                if(!result)return false;
                omit(pawn);
            }
        }
        if(coordinate_mode==CoordinateMode::Udp){
            if(!network||!network->End()){Reject(ReaderRejectReason::UdpSession);return false;}
            const auto now=Now();
            for(const auto& [pawn,sample]:sampled_network){
                const auto identity=network_identities.Get(pawn);const auto map=bone_maps.find(pawn);
                PawnRootIdentity owner;
                if(!identity||!identity->StableSame(sample.identity)||identity->since_ms!=sample.identity.since_ms||
                   !ReadPawnRootIdentity(read,pawn,owner)||!(owner==sample.identity.owner.root)||
                   map==bone_maps.end()||!BoneMapCurrent(pawn,map->second)||
                   now<sample.sample.received_ms||
                   now-sample.sample.received_ms>udp::VisualGraceMs(sample.sample)){
                    if(!result)return false;omit(pawn);
                }
            }
        }
        // Read the local camp again after the actor/UDP gates.  A real side
        // switch may happen anywhere during this sample; the latest valid
        // value is used to classify the frame instead of rejecting the whole
        // world/session.  In explicit-camp mode this field is deliberately
        // advisory: replay/spectator controllers can expose an unreadable or
        // transient observer value while the roster and camera are still
        // valid.  Never turn that transition into a global frame loss.
        const bool final_camp_read_again=
            Read(read,s.local,Field::LocalPlayerCamp,final_camp)&&ValidCamp(final_camp);
        if(!final_camp_read_again&&!fixed_faction())return false;
        if(!final_camp_read_again)final_camp=s.camp;
        Matrix4 matrix;float fov=0;std::uint64_t camera=0,native=0;
        if(!WorldCamera(s.cs,current_controller,camera,native,matrix,fov)||
           (!fixed_faction()&&(camera!=s.camera||native!=s.camera_native)))return false;
        for(const auto& before:info_pending_anchors){
            MovementAnchor after;
            if(ReadMovementAnchor(read,base,before.pawn,after,true)&&
               (before==after||IsForwardMovementAnchor(before,after))){
                // Observe both ends: a rollback in the first observation
                // must not be hidden by a later forward tick.
                anchor_tracker.Accept(s.world,s.game,before);
                anchor_tracker.Accept(s.world,s.game,after);
            }else anchor_tracker.Invalidate(before.pawn);
        }
        info_pending_anchors.clear();
        // Algorithm poses deliberately do not use the local protected root.
        // Compute range only after final actor/scene validation, from the
        // same rendered camera used for projection to this fresh network
        // root. This is camera-to-root distance, not a guessed local waypoint.
        if(result){
            result->local_camp=final_camp;
            result->observer_or_replay=final_camp<=0||final_camp==3;
            result->local_actor_id=current_action_pawn;
            // A camera hand-off (death replay/return to player view) does not
            // make the controller's weapon state stale by itself, but it is a
            // useful boundary at which to re-read it from the action pawn.
            // Clear first so a failed re-read cannot leave a previous weapon
            // state attached to the new camera snapshot.
            const bool action_refresh=controller_handoff||camera!=s.camera||native!=s.camera_native;
            if(action_refresh){
                result->view_projection=matrix;result->horizontal_fov=fov;
                result->local_pawn_id=0;result->local_weapon_id=0;
                result->weapon_type.reset();result->firing.reset();result->scoped.reset();
                result->fire_pulse.reset();result->ballistic.reset();
            }
            FinishRosterIdentity(*result,protection.encoded?protection.context[6]:0,
                                 current_controller_read&&current_pawn_read);
            result->camp_counts={};
            for(auto& actor:result->actors){
                if(actor.camp>=0&&actor.camp<static_cast<std::int32_t>(result->camp_counts.size()))
                    ++result->camp_counts[static_cast<std::size_t>(actor.camp)];
                actor.enemy=ActorMatchesFaction(actor,final_camp,result->free_for_all,
                                                result->faction_selection,actor.enemy);
            }
            const auto eye=CameraOrigin(result->view_projection);
            for(auto& actor:result->actors){
                actor.distance=std::numeric_limits<float>::quiet_NaN();
                if(coordinate_mode==CoordinateMode::Udp){
                    const auto sample=sampled_network.find(actor.id);
                    if(eye&&sample!=sampled_network.end()&&std::any_of(actor.joints.begin(),actor.joints.end(),[](const auto& j){return j.valid;})){
                        const auto& p=sample->second.sample.position.xyz;
                        const float distance=std::hypot(p.x-eye->x,p.y-eye->y,p.z-eye->z);
                        if(std::isfinite(distance))actor.distance=distance;
                    }
                    continue;
                }
                const auto sample=sampled_anchors.find(actor.id);
                if(!eye||sample==sampled_anchors.end()||
                   std::none_of(actor.joints.begin(),actor.joints.end(),[](const auto& joint){return joint.valid;}))continue;
                const auto& root=sample->second.anchor.waypoint;
                const float distance=std::hypot(root.x-eye->x,root.y-eye->y,root.z-eye->z);
                if(std::isfinite(distance))actor.distance=distance;
            }
        }
        return true;
    }
    std::unordered_set<std::uint64_t> pawn_classes;
    bool PawnClass(std::uint64_t pawn){
        std::uint64_t type=0;
        if(!Read(read,pawn,0,type)||!Ptr(type))return false;
        if(pawn_classes.count(type))return true;
        const auto initial=type;
        std::unordered_set<std::uint64_t> seen;
        for(unsigned depth=0;depth<32&&Ptr(type)&&seen.insert(type).second;++depth){
            std::uint64_t name=0,ns=0;std::array<char,64> namebuf{},nsbuf{};
            if(!Read(read,type,live_offsets::Class::Name,name)||
               !Read(read,type,live_offsets::Class::Namespace,ns)||
               !ReadName(read,name,namebuf)||!ReadName(read,ns,nsbuf))return false;
            if(!std::strcmp(namebuf.data(),"Pawn")&&!std::strcmp(nsbuf.data(),"WNEngine")){
                pawn_classes.insert(initial);return true;
            }
            if(!Read(read,type,live_offsets::Class::Parent,type))return false;
        }
        return false;
    }
    struct NameCache {std::uint64_t info=0,pointer=0;std::string value;};
    std::unordered_map<std::uint64_t,NameCache> names;
    void Details(std::uint64_t pawn,std::uint64_t info,Actor& actor){
        using namespace live_offsets;
        struct Stats {std::int32_t armor,max_armor,level;float health;std::int32_t max_health;};
        static_assert(sizeof(Stats)==20,"WNEngine.PlayerInfo vital field block");
        Stats stats{};
        if(Read(read,info,Field::PlayerInfoArmor,stats)){
            constexpr float limit=10000000;
            if(std::isfinite(stats.health)&&stats.health>=0&&stats.health<=limit&&
               stats.max_health>0&&stats.max_health<=limit)
                actor.health=Vital{stats.health,static_cast<float>(stats.max_health)};
            if(stats.armor>=0&&stats.armor<=limit&&stats.max_armor>0&&stats.max_armor<=limit)
                actor.armor=Vital{static_cast<float>(stats.armor),static_cast<float>(stats.max_armor)};
        }
        if(!read_player_names){names.erase(pawn);return;}
        std::uint64_t pointer=0;
        if(!Read(read,info,Field::PlayerInfoNickName,pointer)||!Ptr(pointer)){
            names.erase(pawn);return;
        }
        const auto cached=names.find(pawn);
        if(cached!=names.end()&&cached->second.info==info&&cached->second.pointer==pointer){
            actor.name=cached->second.value;return;
        }
        std::string value;std::uint64_t again=0;
        if(PlayerName(read,pointer,value)&&Read(read,info,Field::PlayerInfoNickName,again)&&again==pointer){
            actor.name=value;names[pawn]={info,pointer,std::move(value)};
        }else names.erase(pawn);
    }
    bool Static(std::uint64_t rva,const char* expected,std::uint64_t& fields){
        std::uint64_t type=0,name=0,ns=0;
        if(!read(base+rva,&type,8)||!Ptr(type)||!Read(read,type,0x10,name)||!Read(read,type,0x18,ns))return false;
        std::array<char,64> namebuf{},nsbuf{};
        if(name<0x10000||name>=(1ULL<<48)||ns<0x10000||ns>=(1ULL<<48)||
           !read(name,namebuf.data(),std::strlen(expected)+1)||
           !read(ns,nsbuf.data(),9)||std::strcmp(namebuf.data(),expected)||std::strcmp(nsbuf.data(),"WNEngine"))return false;
        return Read(read,type,live_offsets::Class::StaticFields,fields)&&Ptr(fields);
    }
    enum class ScopeModel { None, Sniper, Ads };
    std::uint64_t weapon_class=0,fire_event_serial=0;
    const char* ballistic_read_stage="not-requested";
    ScopeModel weapon_scope=ScopeModel::None;
    struct ShotSample {
        std::uint64_t pawn=0,inventory=0,weapon=0,type=0,time_ms=0;
        std::int32_t count=0;
        float begin=0;
    } shot_sample;
    void ResetActions(Frame& frame){
        frame.weapon_type.reset();frame.firing.reset();frame.scoped.reset();frame.fire_pulse.reset();
        frame.local_pawn_id=0;frame.local_weapon_id=0;frame.ballistic.reset();
        shot_sample={};
    }
    bool WeaponClass(std::uint64_t type,ScopeModel& scope){
        if(Ptr(type)&&type==weapon_class){scope=weapon_scope;return true;}
        const auto initial=type;scope=ScopeModel::None;
        std::unordered_set<std::uint64_t> seen;
        for(unsigned depth=0;depth<32&&Ptr(type)&&seen.insert(type).second;++depth){
            std::uint64_t name=0,ns=0;std::array<char,64> namebuf{},nsbuf{};
            if(!Read(read,type,live_offsets::Class::Name,name)||
               !Read(read,type,live_offsets::Class::Namespace,ns)||
               !ReadName(read,name,namebuf)||!ReadName(read,ns,nsbuf))return false;
            if(!std::strcmp(nsbuf.data(),"WNGameBase")){
                if(!std::strcmp(namebuf.data(),"WNWeaponSniper"))scope=ScopeModel::Sniper;
                if(!std::strcmp(namebuf.data(),"WNWeaponADS"))scope=ScopeModel::Ads;
            }
            if(!std::strcmp(namebuf.data(),"Weapon")&&!std::strcmp(nsbuf.data(),"WNEngine")){
                weapon_class=initial;weapon_scope=scope;return true;
            }
            if(!Read(read,type,live_offsets::Class::Parent,type))return false;
        }
        return false;
    }
    std::optional<bool> ScopeState(std::uint64_t weapon,ScopeModel scope,std::uint64_t camera){
        using namespace live_offsets;
        if(scope==ScopeModel::None)return false;
        const auto offset=scope==ScopeModel::Sniper?Field::SniperZooming:Field::AdsZooming;
        std::uint8_t zoom=0,again_zoom=0;
        if(!Read(read,weapon,offset,zoom)||zoom>1)return {};
        if(scope==ScopeModel::Ads || !zoom){
            if(!Read(read,weapon,offset,again_zoom)||again_zoom!=zoom)return {};
            return zoom!=0;
        }
        // Sniper zoom intent precedes the camera animation. Compare vertical
        // projection FOV with the weapon's vertical base FOV, never with the
        // horizontal FOV used by the gyro projection calculation.
        std::array<float,16> projection{},again_projection{};
        float base_fov=0,again_base_fov=0;
        if(!Read(read,weapon,Field::SniperBaseFov,base_fov)||!std::isfinite(base_fov)||
           base_fov<=10||base_fov>=180||
           !Read(read,camera,unity_offsets::Camera::Projection,projection)||
           !Read(read,camera,unity_offsets::Camera::Projection,again_projection)||
           projection!=again_projection||!std::isfinite(projection[5])||projection[5]<=0||
           !Read(read,weapon,Field::SniperBaseFov,again_base_fov)||again_base_fov!=base_fov||
           !Read(read,weapon,offset,again_zoom)||again_zoom!=zoom)return {};
        const float vertical_fov=2*std::atan(1/projection[5])*57.2957795f;
        return vertical_fov<base_fov*0.95f;
    }
    void LocalActions(std::uint64_t pawn,std::uint64_t camera,Frame& frame){
        using namespace live_offsets;
        frame.weapon_type.reset();frame.firing.reset();frame.scoped.reset();frame.fire_pulse.reset();
        std::uint8_t alive=0;
        std::uint64_t inventory=0,weapon=0,type=0,again_inventory=0,again_weapon=0,again_type=0;
        std::int32_t inventory_type=-1,again_inventory_type=-1;ScopeModel scope=ScopeModel::None;
        if(!Read(read,pawn,Field::PawnAlive,alive)||alive!=1||
           !Read(read,pawn,Field::PawnInventory,inventory)||
           !Read(read,inventory,Field::InventoryCurrentWeapon,weapon)||!Read(read,weapon,0,type)||
           !WeaponClass(type,scope)||!Read(read,weapon,Field::WeaponInventoryType,inventory_type)||
           inventory_type<0||inventory_type>6){ResetActions(frame);return;}
        frame.weapon_type=static_cast<WeaponType>(inventory_type);
        frame.local_pawn_id=pawn;frame.local_weapon_id=weapon;
        if(inventory_type==1||inventory_type==2){
            std::uint64_t fields=0;
            std::array<std::uint8_t,2> fire{},again_fire{};
            std::uint8_t firing=0,again_firing=0;
            std::int32_t count=-1,again_count=-1;
            float begin=-1,again_begin=-1;
            if(Static(TypeInfo::GameHandleSlotRva,"GameHandle",fields)&&
               Read(read,fields,Static::IsFiring,fire)&&fire[0]<=1&&fire[1]<=1&&
               Read(read,weapon,Field::WeaponFiring,firing)&&firing<=1&&
               Read(read,weapon,Field::WeaponLifetimeShots,count)&&count>=0&&
               Read(read,weapon,Field::WeaponBeginFireTime,begin)&&std::isfinite(begin)&&begin>=0&&
               Read(read,fields,Static::IsFiring,again_fire)&&fire==again_fire&&
               Read(read,weapon,Field::WeaponFiring,again_firing)&&firing==again_firing&&
               Read(read,weapon,Field::WeaponLifetimeShots,again_count)&&count==again_count&&
               Read(read,weapon,Field::WeaponBeginFireTime,again_begin)&&begin==again_begin){
                const auto now=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count());
                const auto& previous=shot_sample;
                const bool new_shot=previous.pawn==pawn&&previous.inventory==inventory&&
                    previous.weapon==weapon&&previous.type==type&&now>=previous.time_ms&&
                    now-previous.time_ms<=50&&count>previous.count&&begin>previous.begin;
                const bool held_fire=(fire[0]||fire[1])&&firing;
                frame.firing=held_fire||new_shot;
                if(new_shot&&!held_fire)frame.fire_pulse=++fire_event_serial;
                shot_sample={pawn,inventory,weapon,type,now,count,begin};
            }else shot_sample={};
            frame.scoped=ScopeState(weapon,scope,camera);
        }else{
            // Melee uses the same WNWeapon class and firing flag as a gun.
            // Inventory type is the authoritative eligibility boundary.
            frame.firing=false;frame.scoped=false;shot_sample={};
        }
        if(!Read(read,pawn,Field::PawnInventory,again_inventory)||again_inventory!=inventory||
           !Read(read,inventory,Field::InventoryCurrentWeapon,again_weapon)||again_weapon!=weapon||
           !Read(read,weapon,0,again_type)||again_type!=type||
           !Read(read,weapon,Field::WeaponInventoryType,again_inventory_type)||again_inventory_type!=inventory_type||
           !Read(read,pawn,Field::PawnAlive,alive)||alive!=1)ResetActions(frame);
    }
    std::uint64_t Chest(std::uint64_t pawn){
        std::uint64_t p=0;return Read(read,pawn,live_offsets::Field::PawnSpineSocket,p)&&Ptr(p)?p:0;
    }
    bool SemanticBones(std::uint64_t pawn,Actor& actor,bool map_only=false){
        std::uint64_t mesh=0,root=0;
        if(!Read(read,pawn,live_offsets::Field::PawnMesh,mesh)) return false;
        if(!Ptr(mesh)) return false;
        if(!Read(read,mesh,unity_offsets::ManagedNative,root)) return false;
        if(!Ptr(root)) return false;
        std::int32_t root_count=0;std::uint64_t root_children=0;
        if (!Read(read,root,0x88,root_count)||root_count<0||root_count>512) return false;
        if (root_count&&!Read(read,root,0x78,root_children)) return false;
        auto found=bone_maps.find(pawn);
        if (found!=bone_maps.end()) {
            const auto& map=found->second;
            bool valid=map.mesh==mesh&&map.root==root&&map.child_count==root_count&&map.children==root_children;
            // A child can be replaced in the same allocation, with unchanged
            // pointer/count. Validate only the paths to selected joints, not
            // the full model tree or its names on every sample.
            for (const auto& parent:map.ancestry) if (valid) {
                std::uint64_t children=0;std::int32_t count=0;
                valid=Read(read,parent.native,0x88,count)&&count==static_cast<std::int32_t>(parent.nodes.size());
                if (valid && count) {
                    valid=Read(read,parent.native,0x78,children)&&children==parent.children;
                }
                if (valid && count) {
                    std::vector<std::uint64_t> current(parent.nodes.size());
                    valid=read(children,current.data(),current.size()*8)&&current==parent.nodes;
                }
            }
            for (std::size_t i=0;i<kBoneCount&&valid;++i) if (map.nodes[i]) {
                std::uint64_t object=0;
                valid=Read(read,map.nodes[i],0x38,object)&&object==map.objects[i];
            }
            if (valid) {
                if(map_only)return true;
                std::array<Joint,kBoneCount> joints{};
                if (NativePositions(read,map.nodes,joints)) {
                    std::uint64_t again_mesh=0,again_root=0;
                    if (!Read(read,pawn,live_offsets::Field::PawnMesh,again_mesh)||again_mesh!=mesh||
                        !Read(read,mesh,unity_offsets::ManagedNative,again_root)||again_root!=root) return false;
                    for (std::size_t i=0;i<kBoneCount;++i) if (joints[i].valid) actor.joints[i]=joints[i];
                    return true;
                }
                // A torn TRS update is retried on the next sample. It must
                // not trigger another expensive name-tree discovery.
                return false;
            }
            bone_maps.erase(found);
        }
        const std::array<std::pair<const char*,Bone>,kBoneCount> names{{
            {"b_Head",Bone::Head},{"b_Neck",Bone::Neck},{"b_Spine",Bone::Chest},{"b_Hips",Bone::Pelvis},
            {"b_LeftClav",Bone::LeftShoulder}, {"b_RightClav",Bone::RightShoulder},
            {"b_LeftArm",Bone::LeftUpperArm},{"b_LeftForeArm",Bone::LeftForearm},{"b_LeftHand",Bone::LeftHand},
            {"b_RightArm",Bone::RightUpperArm},{"b_RightForeArm",Bone::RightForearm},{"b_RightHand",Bone::RightHand},
            {"b_LeftLegUpper",Bone::LeftThigh},{"b_LeftLeg",Bone::LeftCalf},{"b_LeftAnkle",Bone::LeftFoot},
            {"b_RightLegUpper",Bone::RightThigh},{"b_RightLeg",Bone::RightCalf},{"b_RightAnkle",Bone::RightFoot},
            {"b_LeftToe",Bone::LeftToes},{"b_RightToe",Bone::RightToes}
        }};
        struct Candidate {
            BoneMap map;
            bool animation_branch=false;
            std::unordered_set<std::size_t> ancestry;
            std::size_t count=0;
        };
        std::vector<Candidate> candidates(1);
        std::vector<TreeIdentity> tree;
        struct Node{std::uint64_t native;unsigned depth;std::size_t candidate;std::vector<std::size_t> ancestry;};
        std::vector<Node> pending{{root,0,0,{}}};std::unordered_set<std::uint64_t> seen;
        while(!pending.empty()){
            Node node=std::move(pending.back());pending.pop_back();
            if(node.depth>64||seen.size()>=512||!Ptr(node.native)||!seen.insert(node.native).second) return false;
            std::uint64_t object=0,text=0;
            if(!Read(read,node.native,0x38,object)||!Ptr(object)||!Read(read,object,0x68,text)||text<0x10000||text>=(1ULL<<48)) return false;
            std::array<char,64> name{};const bool terminated=ReadName(read,text,name);
            if (terminated&&std::strcmp(name.data(),"b_Root")==0) {
                // Training robots contain a static mannequin Bip01 and the
                // animated rig below b_Root. Runtime TRS captures prove that
                // only the latter follows the rendered limb animations.
                // Select a whole branch, never mix its duplicate joint names
                // with the static copy or depend on child-array order.
                node.candidate=candidates.size();
                candidates.emplace_back();candidates.back().animation_branch=true;
            }
            bool selected_joint=false;
            if(terminated){
                for(const auto& entry:names){
                    if(std::strcmp(name.data(),entry.first))continue;
                    const std::size_t index=static_cast<std::size_t>(entry.second);
                    auto& candidate=candidates[node.candidate];
                    if(candidate.map.nodes[index]) break;
                    // Discover identities independently of the changing TRS
                    // values. A transient per-node pose failure must never
                    // cache a permanently missing knee/ankle. Validate the
                    // complete candidate in one batched snapshot below;
                    // failed snapshots retry with every discovered node.
                    candidate.map.nodes[index]=node.native;candidate.map.objects[index]=object;
                    candidate.ancestry.insert(node.ancestry.begin(),node.ancestry.end());++candidate.count;
                    selected_joint=true;
                    break;
                }
            }
            std::uint64_t children=0;std::int32_t count=0;
            if(!Read(read,node.native,0x88,count)||count<0||count>512) return false;
            if(count||selected_joint){
                std::vector<std::uint64_t> child(static_cast<std::size_t>(count));
                if(count){
                    if(!Read(read,node.native,0x78,children)||!Ptr(children)) return false;
                    if(!read(children,child.data(),child.size()*8)) return false;
                }
                // Watch the selected joint's own children too. An ankle
                // discovered without a toe may gain one later; checking only
                // ancestors would otherwise retain the incomplete map.
                if(selected_joint)candidates[node.candidate].ancestry.insert(tree.size());
                node.ancestry.push_back(tree.size());tree.push_back({node.native,children,child});
                for(auto pointer:child)pending.push_back({pointer,node.depth+1,node.candidate,node.ancestry});
                std::uint64_t again_children=0;std::int32_t again_count=0;
                if(!Read(read,node.native,0x88,again_count)||again_count!=count||
                   (count&&(!Read(read,node.native,0x78,again_children)||again_children!=children))) return false;
            }
        }
        std::uint64_t again_mesh=0,again_root=0;
        if(!Read(read,pawn,live_offsets::Field::PawnMesh,again_mesh)||again_mesh!=mesh||
           !Read(read,mesh,unity_offsets::ManagedNative,again_root)||again_root!=root) return false;
        std::size_t selected=0;
        for (std::size_t i=1;i<candidates.size();++i) if (candidates[i].count&&
            (candidates[i].animation_branch>candidates[selected].animation_branch||
             (candidates[i].animation_branch==candidates[selected].animation_branch&&
              candidates[i].count>candidates[selected].count))) selected=i;
        auto& candidate=candidates[selected];
        const bool any=candidate.count>0;
        std::array<Joint,kBoneCount> joints{};
        if (any) {
            auto& map=candidate.map;map.mesh=mesh;map.root=root;map.children=root_children;map.child_count=root_count;
            for (auto i:candidate.ancestry) map.ancestry.push_back(std::move(tree[i]));
            bone_maps[pawn]=std::move(map);
            // Do not publish the positions gathered during discovery: that
            // walk can span multiple game updates. Take one batched pose.
            if (!map_only&&!NativePositions(read,bone_maps[pawn].nodes,joints)) return false;
        }
        // The verified name tree is authoritative. BipedReferences may
        // be stale or null during model replacement; never retain a stale
        // cached limb in preference to its current named Transform.
        for(std::size_t i=0;i<kBoneCount;++i)
            if(joints[i].valid) actor.joints[i]=joints[i];
        return any;
    }
    bool RecoveredBones(std::uint64_t pawn,Actor& actor){
        actor.motion.reset();
        actor.joints={};actor.drawing_root.reset();actor.distance=std::numeric_limits<float>::quiet_NaN();
        const auto fail=[&](ReaderRejectReason reason,std::size_t joint=kBoneCount){
            Reject(reason,pawn,joint);anchor_tracker.Invalidate(pawn);
            sampled_anchors.erase(pawn);return false;
        };
        if(!have_scene_identity)return fail(ReaderRejectReason::Scene);
        MovementAnchor retry_anchor;
        detail::PoseIdentityProof retry_identity;
        for(unsigned attempt=0;attempt<2;++attempt){
            MovementAnchor before,after;
            if(!ReadMovementAnchor(read,base,pawn,before,true))return fail(ReaderRejectReason::AnchorBefore);
            if(attempt&&!(retry_anchor==before)&&!IsForwardMovementAnchor(retry_anchor,before))
                return fail(ReaderRejectReason::AnchorChanged);
            // Observe every collected anchor, including the first attempt.
            // A later forward tick cannot conceal an earlier time rollback
            // or identity change from the tracker's last accepted sample.
            const bool before_accepted=anchor_tracker.Accept(scene_identity.world,scene_identity.game,before);
            Actor discovery;
            if(!SemanticBones(pawn,discovery,true))return fail(ReaderRejectReason::BoneMap);
            const auto found=bone_maps.find(pawn);
            if(found==bone_maps.end()||found->second.mesh!=before.mesh)return fail(ReaderRejectReason::BoneMap);
            const auto& map=found->second;
            detail::PoseSnapshot pose;
            detail::PoseReadStatus pose_status=detail::PoseReadStatus::HardFailure;
            detail::PoseIdentityProof pose_identity;
            const bool pose_ok=detail::ReadOwnedPawnPoseSnapshot(read,pawn,before.root_owner,map.nodes,pose,&pose_status,&pose_identity);
            if(pose_status==detail::PoseReadStatus::HardFailure)return fail(ReaderRejectReason::PoseSnapshot);
            if(pose_identity.handles[0].native!=before.root)return fail(ReaderRejectReason::RootIdentity);
            if(attempt&&!(retry_identity==pose_identity))return fail(ReaderRejectReason::PoseSnapshot);
            // The observed protection is a common root translation. Only a
            // genuine descendant in the same hierarchy supports subtracting it.
            for(std::size_t i=0;i<kBoneCount;++i)
                if(map.nodes[i]&&(!pose_identity.joint_descends_from_root[i]||(pose_ok&&!pose.joints[i].valid)))
                    return fail(ReaderRejectReason::Descendant,i);
            if(!BoneMapCurrent(pawn,map))return fail(ReaderRejectReason::BoneMapChanged);
            if(!ReadMovementAnchor(read,base,pawn,after,true))return fail(ReaderRejectReason::AnchorAfter);
            const bool anchor_changed=!(before==after);
            if(anchor_changed&&!IsForwardMovementAnchor(before,after))return fail(ReaderRejectReason::AnchorChanged);
            if(anchor_changed||!pose_ok){
                // A normal network tick can land inside a complete pose
                // read. Retry the entire collection once, without publishing
                // any part of this pose or retaining old coordinates.
                if(attempt==0&&before_accepted){
                    retry_anchor=after;retry_identity=std::move(pose_identity);continue;
                }
                // The native owner, hierarchy and network transition were
                // all verified above. A busy update is not a new lifetime:
                // omit this pose, but observe the fresh token without
                // caching coordinates or forcing another cold baseline.
                Reject(pose_ok?ReaderRejectReason::AnchorChanged:ReaderRejectReason::PoseSnapshot,pawn);
                anchor_tracker.Accept(scene_identity.world,scene_identity.game,after);
                sampled_anchors.erase(pawn);
                return false;
            }
            if(!before_accepted){
                Reject(ReaderRejectReason::Baseline,pawn);return false;
            }
            std::array<Joint,kBoneCount> recovered{};
            if(!ReanchorPose(before,pose.root,pose.joints,recovered))return fail(ReaderRejectReason::Reanchor);
            sampled_anchors[pawn]={before,pose};
            actor.joints=recovered;
            actor.drawing_root=before.waypoint;
            std::uint32_t received_token=0;
            std::memcpy(&received_token,&before.rec_time,sizeof(received_token));
            actor.motion=MotionSample{before.waypoint,Now(),
                (std::uint64_t(received_token)<<32)|before.waypoint_server_time,
                {before.root,before.mesh,before.module},MotionSource::Recovered};
            // Range is finalized with the matching rendered camera, never
            // with the unavailable/protected local-player waypoint.
            return true;
        }
        return fail(ReaderRejectReason::AnchorChanged);
    }
    bool NetworkBones(std::uint64_t pawn,Actor& actor){
        actor.motion.reset();
        actor.joints={};actor.drawing_root.reset();actor.coordinate_timestamp_ms=0;
        actor.coordinate_visual_grace_ms=0;
        actor.pose_identity_invalid=false;
        const auto fail=[&](ReaderRejectReason reason){
            if(reason==ReaderRejectReason::UdpIdentity)actor.pose_identity_invalid=true;
            Reject(reason,pawn);sampled_network.erase(pawn);return false;
        };
        if(!have_scene_identity||!network)return fail(ReaderRejectReason::UdpSession);
        const auto found_identity=network_identities.Get(pawn);
        if(!found_identity)return fail(ReaderRejectReason::UdpIdentity);
        const auto identity=*found_identity;actor.network_id=identity.id;
        if(network->IsRemoved(identity.id))return fail(ReaderRejectReason::UdpIdentity);
        const auto now=Now();
        const auto cached_it=network_visual_cache.find(pawn);
        const auto cache_valid=[&](const NetworkPose& cached){
            return cached.identity.StableSame(identity)&&cached.identity.id==identity.id&&
                   cached.sample.position.id==identity.id&&now>=cached.sample.received_ms&&
                   now-cached.sample.received_ms<=udp::VisualGraceMs(cached.sample);
        };
        const NetworkPose* cached=cached_it!=network_visual_cache.end()&&cache_valid(cached_it->second)?
            &cached_it->second:nullptr;
        const auto position=network->Lookup(identity.id);
        // A network identity can be revalidated a few milliseconds after the
        // capture thread received its newest packet.  Requiring a packet
        // timestamp strictly newer than `since_ms` turns that normal read
        // ordering into a zero-coordinate frame and is the source of the
        // observed intermittent flashing.  The store already enforces the
        // current UDP epoch and freshness window; allow a bounded pre-binding
        // packet from that same window.  If the receive or pose read misses
        // one turn, the verified visual cache bridges only this same grace.
        const bool before_identity=position&&position->received_ms<identity.since_ms;
        const bool identity_gap=before_identity&&
            identity.since_ms-position->received_ms>udp::kLiveCoordinateGraceMs;
        const bool identity_mismatch=position&&position->position.id!=identity.id;
        // A readable packet for a different network id is a hard lifecycle
        // signal.  Do not let the visual grace keep drawing the previous
        // player when the pawn has actually been rebound.
        if(identity_mismatch)return fail(ReaderRejectReason::UdpIdentity);
        const bool current_position=position&&position->position.id==identity.id&&!identity_gap&&
            now>=position->received_ms&&now-position->received_ms<=udp::VisualGraceMs(*position);
        if(!current_position&&!cached)return fail(ReaderRejectReason::UdpFreshness);
        const udp::Sample selected_sample=current_position?*position:cached->sample;
        const auto motion=[&]{return MotionSample{selected_sample.position.xyz,selected_sample.received_ms,
            selected_sample.position.sequence,{identity.owner.root.native,identity.info,identity.since_ms},MotionSource::Udp};};

        auto use_cached_pose=[&](){
            if(!cached)return false;
            const auto found=bone_maps.find(pawn);
            if(found==bone_maps.end()||found->second.mesh!=identity.owner.mesh||
               !BoneMapCurrent(pawn,found->second))return false;
            std::array<Joint,kBoneCount> translated{};
            if(!udp::AtNetworkRoot(selected_sample.position.xyz,cached->pose.root,
                                   cached->pose.joints,translated))return false;
            actor.joints=translated;actor.coordinate_timestamp_ms=selected_sample.received_ms;
            actor.coordinate_visual_grace_ms=udp::VisualGraceMs(selected_sample);
            actor.drawing_root=selected_sample.position.xyz;
            actor.motion=motion();
            sampled_network[pawn]={identity,cached->pose,selected_sample};
            return true;
        };

        Actor discovery;
        if(!SemanticBones(pawn,discovery,true))
            return use_cached_pose()?true:fail(ReaderRejectReason::BoneMap);
        const auto found=bone_maps.find(pawn);
        if(found==bone_maps.end()||found->second.mesh!=identity.owner.mesh)
            return use_cached_pose()?true:fail(ReaderRejectReason::BoneMap);
        detail::PoseSnapshot pose;detail::PoseIdentityProof first_proof;
        bool accepted=false;
        bool hard_failure=false;
        for(unsigned attempt=0;attempt<2;++attempt){
            detail::PoseReadStatus status;detail::PoseIdentityProof proof;
            accepted=detail::ReadOwnedPawnPoseSnapshot(read,pawn,identity.owner.root,found->second.nodes,pose,&status,&proof);
            if(status==detail::PoseReadStatus::HardFailure){hard_failure=true;break;}
            if(attempt&&!(first_proof==proof)){accepted=false;break;}
            if(accepted)break;first_proof=std::move(proof);
        }
        if(hard_failure||!accepted||!BoneMapCurrent(pawn,found->second))
            return use_cached_pose()?true:fail(ReaderRejectReason::UdpPose);
        for(std::size_t i=0;i<kBoneCount;++i)
            if(found->second.nodes[i]&&(!pose.joints[i].valid||!pose.joint_descends_from_root[i]))
                return use_cached_pose()?true:fail(ReaderRejectReason::Descendant);
        std::array<Joint,kBoneCount> translated{};
        if(!udp::AtNetworkRoot(selected_sample.position.xyz,pose.root,pose.joints,translated))
            return use_cached_pose()?true:fail(ReaderRejectReason::UdpPose);
        actor.joints=translated;actor.coordinate_timestamp_ms=selected_sample.received_ms;
        actor.coordinate_visual_grace_ms=udp::VisualGraceMs(selected_sample);
        actor.drawing_root=selected_sample.position.xyz;
        actor.motion=motion();
        sampled_network[pawn]={identity,pose,selected_sample};
        // Only a fully current pose and a current UDP sample may advance the
        // continuity cache.  A fallback never renews the original timestamp.
        if(current_position)network_visual_cache[pawn]={identity,pose,*position};
        return true;
    }
    bool WorldCamera(std::uint64_t fields,std::uint64_t controller,std::uint64_t& managed,
                     std::uint64_t& native,Matrix4& matrix,float& fov){
        using namespace live_offsets;
        managed=0;native=0;matrix={};fov=0;
        std::uint64_t candidate=0,component=0,again=0;
        auto slot=Static::WorldCamera;
        if(!Read(read,fields,slot,candidate))return false;
        if(!candidate){slot=Static::VRMainCamera;if(!Read(read,fields,slot,candidate))return false;}
        if(Read(read,candidate,unity_offsets::ManagedNative,component)&&Ptr(component)&&
           ReadNativeCameraRenderMatrices(read,component,matrix,fov)&&
           Read(read,candidate,unity_offsets::ManagedNative,again)&&again==component&&
           Read(read,fields,slot,again)&&again==candidate){
            managed=candidate;native=component;return true;
        }
        if(!RecoverMetadata())return false;
        std::uint64_t again_managed=0,again_component=0;
        if(!detail::ResolveWorldCameraNative(read,fields,controller,candidate,component)||
           !ReadNativeCameraRenderMatrices(read,component,matrix,fov)||
           !detail::ResolveWorldCameraNative(read,fields,controller,again_managed,again_component)||
           again_managed!=candidate||again_component!=component){matrix={};fov=0;return false;}
        managed=candidate;native=component;return true;
    }
    bool Camera(Matrix4& view_projection,float& horizontal_fov){
        using namespace live_offsets;
        view_projection={};horizontal_fov=0;
        std::uint64_t fields=0,es=0,engine=0,local=0,controller=0,managed=0,native=0,again=0;
        if(!Static(TypeInfo::PlayerCameraSlotRva,"PlayerCamera",fields)||
           !Static(TypeInfo::GlobalEngineSlotRva,"GlobalEngine",es)||
           !Read(read,es,Static::GlobalEngineInstance,engine)||
           !Read(read,engine,Field::BaseEngineLocalPlayer,local)||
           !Read(read,local,Field::LocalPlayerController,controller)||
           !WorldCamera(fields,controller,managed,native,view_projection,horizontal_fov)||
           !Read(read,local,Field::LocalPlayerController,again)||again!=controller||
           !Read(read,engine,Field::BaseEngineLocalPlayer,again)||again!=local||
           !Read(read,es,Static::GlobalEngineInstance,again)||again!=engine){
            view_projection={};horizontal_fov=0;return false;
        }
        return true;
    }
    bool Scene(Frame& frame){
        using namespace live_offsets;
        scene_failure_stage.clear();
        const auto fail_scene=[&](const std::string& stage){
            scene_failure_stage=stage;
            return false;
        };
        // Do not discard the previous identity before the new snapshot has
        // proved its world/session.  A replay or side-switch can expose a
        // null controller for several frames; preserving the old identity
        // lets the next stable frame rebind without losing UDP mappings.
        const bool previous_scene_valid=have_scene_identity;
        sampled_anchors.clear();
        sampled_network.clear();
        info_pending_anchors.clear();
        frame={};std::uint64_t ws=0,es=0,cs=0;
        scene_failure_stage="static_slots";
        if(!Static(TypeInfo::WorldManagerSlotRva,"WorldManager",ws)||
           !Static(TypeInfo::GlobalEngineSlotRva,"GlobalEngine",es)||
           !Static(TypeInfo::PlayerCameraSlotRva,"PlayerCamera",cs))return fail_scene("static_slots");
        std::uint64_t wm=0,world=0,game=0,list=0,items=0,engine=0,local=0,controller=0,
                     localpawn=0,action_localpawn=0,camera=0,camera_native=0,raw_list=0;
        std::int32_t count=0,camp=0;std::uint64_t capacity=0;
        scene_failure_stage="scene_roots";
        if(!Read(read,ws,Static::WorldManagerInstance,wm))return fail_scene("world_manager_instance");
        if(!Read(read,wm,Field::WorldManagerGameWorld,world))return fail_scene("game_world");
        if(!Read(read,world,Field::BaseWorldGame,game))return fail_scene("base_game");
        scene_failure_world=world;scene_failure_game=game;
        if(!Read(read,game,Field::BaseGameAllPlayerPawns,raw_list))return fail_scene("raw_roster");
        if(!Read(read,es,Static::GlobalEngineInstance,engine))return fail_scene("engine_instance");
        if(!Read(read,engine,Field::BaseEngineLocalPlayer,local))return fail_scene("local_player");
        if(!Read(read,local,Field::LocalPlayerController,controller))return fail_scene("controller");
        // During a bomb-side switch or death replay the controller remains
        // usable for camera reads while its pawn field is briefly unreadable
        // (or points at the observer proxy).  Explicit faction mode does not
        // need the local pawn to classify the roster, so keep sampling and
        // recover the route-bound pawn below when the protected getter is
        // active.  The legacy opposite-team mode still fails closed because
        // it depends on a verified local pawn/camp.
        const bool controller_pawn_read=Read(read,controller,Field::ControllerPawn,localpawn)&&Ptr(localpawn);
        if(controller_pawn_read) action_localpawn=localpawn;
        if(!controller_pawn_read){
            if(!fixed_faction())return fail_scene("controller_pawn");
            localpawn=0;
        }
        const bool camp_read=Read(read,local,Field::LocalPlayerCamp,camp)&&ValidCamp(camp);
        if(!camp_read){
            // In an explicit-camp mode the local camp is deliberately not a
            // gate.  During a bomb-side switch and death replay this field is
            // commonly 0/3 or briefly unreadable while the roster and camera
            // are already usable.  Preserve the last session value only for
            // the legacy opposite-team mode, where it is still meaningful.
            if(!fixed_faction())return fail_scene("local_camp_read");
            camp=have_scene_identity&&ValidCamp(scene_identity.camp)?scene_identity.camp:0;
        }
        scene_failure_stage="udp_begin";
        if(coordinate_mode==CoordinateMode::Udp&&(!network||!network->Begin(world,game))){
            Reject(ReaderRejectReason::UdpSession);return fail_scene("udp_begin");
        }
        if(coordinate_mode==CoordinateMode::Udp&&
           (scene_identity.world!=world||scene_identity.game!=game)){
            network_identities.Clear();
            network_visual_cache.clear();
        }
        ProtectedFieldsSnapshot protected_fields;
        scene_failure_stage="protected_fields";
        if(RecoverMetadata()){
            std::string protected_failure;
            if(!ReadProtectedFields(read,base,game,protected_fields,&protected_failure))
                return fail_scene(protected_failure.empty()?"protected_fields":
                                  "protected_fields."+protected_failure);
        }
        list=protected_fields.active?protected_fields.list:raw_list;
        scene_failure_stage="roster_header_or_camera";
        if(!Read(read,list,List::Items,items)||!Read(read,list,List::Size,count)||count<0||count>256||
           !Read(read,items,Array::Length,capacity)||capacity<static_cast<std::uint64_t>(count)||capacity>4096||
           !WorldCamera(cs,controller,camera,camera_native,frame.view_projection,frame.horizontal_fov))return fail_scene("roster_header_or_camera");
        frame.world_id=world;frame.game_id=game;
        frame.local_camp=camp;
        frame.observer_or_replay=camp<=0||camp==3;
        frame.camp_counts={};
        PawnProtection protection;
        std::vector<std::uint64_t> pawns(static_cast<std::size_t>(count));
        scene_failure_stage="roster_items";
        if(count&&!read(items+Array::Data,pawns.data(),pawns.size()*8))return fail_scene("roster_items");
        const auto raw_pawns=pawns;
        scene_failure_stage="pawn_protection";
        if(RecoverMetadata()&&
           !ReadPawnProtection(read,base,list,fixed_faction()?0:localpawn,protection)){
            // The protected-list route binds the local pawn as part of its
            // context.  A replay controller can hand off to a new observer
            // pawn without changing the world/list/key.  Reusing the
            // already-verified route is safe only for that same session; a
            // new world or list still takes the cold-reset path.
            const bool same_session=have_scene_identity&&
                scene_identity.world==world&&scene_identity.game==game&&
                scene_identity.list==list&&scene_identity.protection.encoded;
            if(!fixed_faction()||!same_session) return fail_scene("pawn_protection");
            protection=scene_identity.protection;
        }
        // The route marker selects the decoder's plaintext exception, not a
        // second player to hide. Prefer the actual controller for exclusion
        // and actions; retain the existing route fallback only when absent.
        if(fixed_faction()&&protection.encoded&&Ptr(protection.context[6]))
            localpawn=protection.context[6];
        const auto action_pawn=Ptr(action_localpawn)?action_localpawn:localpawn;
        frame.local_actor_id=action_pawn;
        frame.roster_diagnostics=RosterDiagnostics{};
        frame.roster_diagnostics->raw_entries=static_cast<std::uint32_t>(count);
        LocalActions(action_pawn,camera_native,frame);
        // Resolve and validate each roster entry independently. Respawning or
        // partially initialized actors must not suppress the rest of a match.
        bool have_other_roster_entry=false;
        for(auto& pawn:pawns){
            const auto raw=pawn;
            const bool plaintext=pawn&&(pawn==localpawn||pawn==frame.local_actor_id);
            if(protection.encoded&&pawn&&!plaintext)pawn=DecodePawn(pawn,protection.route[5]);
            const bool is_local=pawn&&pawn==frame.local_actor_id;
            if(is_local)++frame.roster_diagnostics->self_excluded;
            if(raw&&!is_local)have_other_roster_entry=true;
            if(!Ptr(pawn))pawn=0;
        }
        Vec3 local_position{};
        const bool have_local_position=coordinate_mode==CoordinateMode::None&&RootPosition(localpawn,local_position);
        std::vector<ActorIdentity> actor_identities;
        for(auto pawn:pawns){
            if(!Ptr(pawn)||pawn==frame.local_actor_id)continue;
            if(protection.encoded&&!PawnClass(pawn)){anchor_tracker.Invalidate(pawn);continue;}
            std::uint64_t info=0,raw_info=0;std::int32_t othercamp=0;std::uint8_t alive=0;
            if(!Read(read,pawn,Field::PawnPlayerInfo,raw_info)||
               !Read(read,pawn,Field::PawnAlive,alive)||alive>1){
                Reject(ReaderRejectReason::ActorInfo,pawn);
                if(coordinate_mode==CoordinateMode::Algorithm)anchor_tracker.Invalidate(pawn);
                continue;
            }
            if(!CurrentPlayerInfo(protected_fields,game,pawn,alive,raw_info,info,othercamp)){
                Reject(ReaderRejectReason::ActorInfo,pawn);
                MovementAnchor anchor;
                if(coordinate_mode==CoordinateMode::Algorithm&&alive==1&&
                   ReadMovementAnchor(read,base,pawn,anchor,true))info_pending_anchors.push_back(anchor);
                else anchor_tracker.Invalidate(pawn);
                continue;
            }
            if(RecoverMetadata()){
                const auto identity=network_identities.Get(pawn);
                actor_identities.push_back({pawn,raw_info,info,othercamp,alive,
                    identity?identity->id:0,identity?identity->since_ms:0});
                if(alive!=1)anchor_tracker.Invalidate(pawn);
            }
            Actor actor;actor.id=pawn;actor.alive=alive==1;actor.camp=othercamp;
            actor.distance=std::numeric_limits<float>::quiet_NaN();
            Vec3 actor_position{};std::uint64_t root_identity=0;
            const bool have_actor_position=coordinate_mode==CoordinateMode::None&&RootPosition(pawn,actor_position,&root_identity);
            if(have_actor_position){
                actor.drawing_root=actor_position;
                const auto sampled=Now();
                actor.motion=MotionSample{actor_position,sampled,sampled,{root_identity,info,0},MotionSource::Local};
            }
            if(have_local_position&&have_actor_position){
                const float dx=actor_position.x-local_position.x,dy=actor_position.y-local_position.y,
                            dz=actor_position.z-local_position.z;
                actor.distance=std::sqrt(dx*dx+dy*dy+dz*dz);
            }
            // The selected camp is explicit.  Never derive this flag from
            // the local player's side; that is exactly what breaks after a
            // bomb-mode side switch or while the replay controller is active.
            actor.enemy=ActorMatchesFaction(actor,camp,false,faction);
            if(othercamp>=0&&othercamp<static_cast<std::int32_t>(frame.camp_counts.size()))
                ++frame.camp_counts[static_cast<std::size_t>(othercamp)];
            // Keep details available for all other living players. Their
            // more expensive poses are requested only by the drawing mode.
            if(actor.alive)Details(pawn,info,actor);
            frame.actors.push_back(actor);
        }
        scene_failure_stage="actor_roster";
        if(frame.actors.empty()&&have_other_roster_entry&&info_pending_anchors.empty())return fail_scene("actor_roster");
        std::uint64_t check=0;std::int32_t check_count=0;
        PawnProtection again_protection;
        ProtectedFieldsSnapshot again_fields;
        scene_failure_stage="final_protected_fields";
        if(RecoverMetadata()&&
           (!ReadProtectedFields(read,base,game,again_fields)||!(protected_fields==again_fields)))return fail_scene("final_protected_fields");
        std::vector<std::uint64_t> again_pawns(pawns.size());
        scene_failure_stage="final_pawn_protection";
        if(RecoverMetadata()){
            const bool protection_read=ReadPawnProtection(read,base,list,
                                                           fixed_faction()?0:localpawn,
                                                           again_protection);
            const bool protection_ok=protection_read&&
                                     (protection==again_protection||
                                      (fixed_faction()&&
                                       SamePawnProtectionSession(protection,again_protection)));
            if(!protection_ok){
                // A replay controller can hand off to a new local pawn between
                // the first and closing roster reads.  The encoded route is
                // already bound to this same world/list/key, so retain that
                // verified route for the closing check in explicit-camp mode;
                // a new session still fails closed.
                const bool same_session=have_scene_identity&&fixed_faction()&&
                    scene_identity.world==world&&scene_identity.game==game&&
                    scene_identity.list==list&&protection.encoded&&
                    (scene_identity.protection==protection||
                     SamePawnProtectionSession(scene_identity.protection,protection));
                if(!same_session)return fail_scene("final_pawn_protection");
                again_protection=protection;
            }
            if(fixed_faction()&&again_protection.encoded&&Ptr(again_protection.context[6]))
                localpawn=again_protection.context[6];
        }
        scene_failure_stage="final_roster_items";
        if((count&&!read(items+Array::Data,again_pawns.data(),again_pawns.size()*8))||again_pawns!=raw_pawns)return fail_scene("final_roster_items");
        scene_failure_stage="final_roster_header";
        if(!Read(read,list,List::Items,check)||check!=items||!Read(read,list,List::Size,check_count)||check_count!=count){frame={};return fail_scene("final_roster_header");}
        scene_failure_stage="final_world";
        if(!Read(read,wm,Field::WorldManagerGameWorld,check)||check!=world||
           !Read(read,world,Field::BaseWorldGame,check)||check!=game||
           !Read(read,game,Field::BaseGameAllPlayerPawns,check)||check!=raw_list){frame={};return fail_scene("final_world");}
        std::int32_t again_camp=camp;
        scene_failure_stage="final_local_player";
        if(!Read(read,es,Static::GlobalEngineInstance,check)||check!=engine||
           !Read(read,engine,Field::BaseEngineLocalPlayer,check)||check!=local)return fail_scene("final_local_player");
        const bool final_camp_read=Read(read,local,Field::LocalPlayerCamp,again_camp)&&ValidCamp(again_camp);
        if(!final_camp_read&&!fixed_faction())return fail_scene("final_local_player");
        if(!final_camp_read)again_camp=camp;
        // A camp change is expected to race the roster read.  Use the latest
        // valid value for this frame and let the final pose gate verify the
        // actual world/session identity below.
        camp=again_camp;
        frame.local_camp=camp;
        frame.observer_or_replay=camp<=0||camp==3;
        for(auto& actor:frame.actors)
            actor.enemy=ActorMatchesFaction(actor,camp,false,faction,actor.enemy);
        scene_failure_stage="final_controller";
        std::uint64_t final_controller=0,final_action_pawn=0,final_route_localpawn=localpawn;
        bool final_pawn_read=false;
        const bool final_controller_read=Read(read,local,Field::LocalPlayerController,final_controller)&&
                                          Ptr(final_controller);
        if(!final_controller_read){
            if(!fixed_faction())return fail_scene("final_controller");
            final_controller=controller;
            final_action_pawn=Ptr(action_localpawn)?action_localpawn:localpawn;
        }else{
            final_pawn_read=Read(read,final_controller,Field::ControllerPawn,final_action_pawn)&&
                                       Ptr(final_action_pawn);
            if(!final_pawn_read){
                if(!fixed_faction())return fail_scene("final_controller");
                // Keep the last controller pawn for this sample.  The
                // camera/controller itself is still checked below; the
                // protected route pawn remains a separate identity.
                final_action_pawn=Ptr(action_localpawn)?action_localpawn:localpawn;
            }
        }
        if(fixed_faction()&&protection.encoded&&Ptr(protection.context[6]))
            final_route_localpawn=protection.context[6];
        const bool action_handoff=final_controller!=controller||final_action_pawn!=action_localpawn;
        if(action_handoff&&!fixed_faction())
            return fail_scene("final_controller");
        controller=final_controller;localpawn=final_route_localpawn;action_localpawn=final_action_pawn;
        frame.local_actor_id=action_localpawn;
        std::uint64_t again_camera=0,again_native=0;Matrix4 again_matrix;float again_fov=0;
        scene_failure_stage="final_camera";
        if(!WorldCamera(cs,controller,again_camera,again_native,again_matrix,again_fov)||
           (!fixed_faction()&&(again_camera!=camera||again_native!=camera_native)))
            return fail_scene("final_camera");
        // A replay uses a different rendered camera even though world/game
        // identity and the roster remain the same.  Publish that verified
        // final camera instead of rejecting the complete actor frame.
        const bool action_camera_changed=previous_scene_valid&&
            (again_camera!=scene_identity.camera||again_native!=scene_identity.camera_native);
        camera=again_camera;camera_native=again_native;
        frame.view_projection=again_matrix;frame.horizontal_fov=again_fov;
        if(action_handoff||action_camera_changed)
            LocalActions(action_localpawn,camera_native,frame);
        FinishRosterIdentity(frame,protection.encoded?protection.context[6]:0,
                             final_controller_read&&final_pawn_read);
        for (auto it=bone_maps.begin();it!=bone_maps.end();)
            if (std::find(pawns.begin(),pawns.end(),it->first)==pawns.end()) it=bone_maps.erase(it); else ++it;
        for (auto it=names.begin();it!=names.end();)
            if (std::find(pawns.begin(),pawns.end(),it->first)==pawns.end()) it=names.erase(it); else ++it;
        info_bindings.Prune(pawns);
        network_identities.Prune(pawns);
        if(RecoverMetadata()){
            const auto& prior=scene_identity;
            const bool protection_session_changed=
                !(prior.protection==protection||
                  (fixed_faction()&&SamePawnProtectionSession(prior.protection,protection)));
            const bool session_changed=!previous_scene_valid||prior.ws!=ws||prior.es!=es||prior.cs!=cs||
               prior.wm!=wm||prior.world!=world||prior.game!=game||prior.engine!=engine||prior.local!=local||
               prior.raw_list!=raw_list||prior.list!=list||prior.items!=items||prior.capacity!=capacity||
               prior.raw_pawns!=raw_pawns||!(prior.fields==protected_fields)||protection_session_changed;
            // The old implementation treated a controller/camera hand-off
            // as a new session.  In explicit-camp mode it is only a replay or
            // side-switch transition; keep per-pawn coordinate bindings and
            // re-anchor them against the same world/game instead.
            const bool local_view_changed=prior.controller!=controller||
                prior.action_localpawn!=action_localpawn;
            if(session_changed||(!fixed_faction()&&local_view_changed))anchor_tracker.Clear();
            if(session_changed){
                // Preserve only the freshly verified entries from this scene
                // when the roster/protected route rolls over.  This gives the
                // next frame a safe bridge without carrying an old session's
                // coordinates into a new world or game object graph.
                network_visual_cache.clear();
                for(const auto& [pawn,sample]:sampled_network)
                    network_visual_cache[pawn]=sample;
            }else{
                for(auto it=network_visual_cache.begin();it!=network_visual_cache.end();)
                    if(std::find(pawns.begin(),pawns.end(),it->first)==pawns.end())
                        it=network_visual_cache.erase(it);
                    else ++it;
            }
            scene_identity={ws,es,cs,wm,world,game,raw_list,list,items,engine,local,controller,
                            localpawn,action_localpawn,camera,camera_native,capacity,camp,count,
                            protected_fields,protection,raw_pawns,actor_identities};
            have_scene_identity=true;
        }
        scene_failure_stage="ok";
        return true;
    }
};
}
namespace {
bool NativePosition(const MemoryRead& read,std::uint64_t native,Vec3& out){
    using namespace unity_offsets;out={};
    std::uint64_t data=0,trs=0,parents=0;std::uint32_t index=0;
    if(!Read(read,native,Transform::Data,data)||
       !Read(read,native,Transform::Index,index)||index>1000000||!Read(read,data,Data::Trs,trs)||
       !Read(read,data,Data::Parents,parents)||!Ptr(trs)||!Ptr(parents)) return false;
    cfm::Trs local{}; // see local ABI structure
    if(!Read(read,trs,static_cast<std::size_t>(index)*unity_offsets::Trs::Stride,local)||!Valid(local)) return false;
    Vec3 value=local.position;std::int32_t parent=-1;
    if(!Read(read,parents,static_cast<std::size_t>(index)*4,parent)) return false;
    std::unordered_set<std::uint32_t> seen{index};
    while(parent>=0){
        if(parent>1000000||seen.size()>256||!seen.insert(static_cast<std::uint32_t>(parent)).second) return false;
        cfm::Trs t{};
        if(!Read(read,trs,static_cast<std::size_t>(parent)*unity_offsets::Trs::Stride,t)||!Valid(t)) return false;
        value=Apply(t,value);if(!Finite(value)) return false;
        if(!Read(read,parents,static_cast<std::size_t>(parent)*4,parent)) return false;
    }
    std::uint64_t check_data=0;std::uint32_t check_index=0;
    if(!Read(read,native,Transform::Data,check_data)||check_data!=data||
       !Read(read,native,Transform::Index,check_index)||check_index!=index) return false;
    out=value;return true;
}
}
bool ReadTransformPosition(const MemoryRead& read,std::uint64_t managed,Vec3& out){
    out={};std::uint64_t native=0,again=0;Vec3 position{};
    if(!Read(read,managed,unity_offsets::ManagedNative,native)||!NativePosition(read,native,position)||
       !Read(read,managed,unity_offsets::ManagedNative,again)||again!=native)return false;
    out=position;return true;
}
bool ReadCameraMatricesInternal(const MemoryRead& read,std::uint64_t managed,Matrix4& out,float& fov,bool allow_pose){
    using namespace unity_offsets;out={};fov=0;std::uint64_t native=0;
    if(!Read(read,managed,ManagedNative,native))return false;
    std::array<std::uint8_t,8> before{},after{};std::array<float,32> matrices{};
    if(!Read(read,native,Camera::ViewDirty,before)||
       (before[1]&&before[6])||
       !Read(read,native,Camera::View,matrices)||!Read(read,native,Camera::ViewDirty,after)||before!=after)return false;
    if(before[0]&&before[5]){
        std::array<float,16> view{};
        if(!allow_pose||!ViewFromCameraPose(read,native,view)||
           !Read(read,native,Camera::ViewDirty,after)||before!=after)return false;
        std::copy(view.begin(),view.end(),matrices.begin());
    }
    std::uint64_t again_native=0;
    if(!Read(read,managed,ManagedNative,again_native)||again_native!=native)return false;
    if(!std::all_of(matrices.begin(),matrices.end(),[](float v){return std::isfinite(v);})||
       std::abs(matrices[16])<0.0001f||std::abs(matrices[21])<0.0001f)return false;
    for(int row=0;row<4;++row)for(int col=0;col<4;++col){
        // Unity stores each Matrix4x4 column-major; core.hpp consumes row-major.
        // clip = Projection * View * world, so transpose while multiplying.
        float value=0;for(int k=0;k<4;++k)value+=matrices[16+k*4+row]*matrices[col*4+k];
        out.v[row*4+col]=value;
    }
    fov=2*std::atan(1/std::abs(matrices[16]))*57.2957795f;
    return std::isfinite(fov)&&fov>0&&fov<180;
}
bool ReadCameraMatrices(const MemoryRead& read,std::uint64_t managed,Matrix4& out,float& fov){
    return ReadCameraMatricesInternal(read,managed,out,fov,false);
}
bool ReadCameraMatricesWithPose(const MemoryRead& read,std::uint64_t managed,Matrix4& out,float& fov){
    return ReadCameraMatricesInternal(read,managed,out,fov,true);
}
namespace {
bool ReadNativeCameraRenderMatrices(const MemoryRead& read,std::uint64_t native,Matrix4& out,float& fov) {
    out={}; fov=0;
    if (!Ptr(native)) return false;
    std::array<float,32> matrices{},again{};
    for (int attempt=0;attempt<3;++attempt) {
        if (!Read(read,native,unity_offsets::Camera::View,matrices)||
            !Read(read,native,unity_offsets::Camera::View,again)) return false;
        if (std::memcmp(matrices.data(),again.data(),sizeof(matrices))) continue;
        if (!std::all_of(matrices.begin(),matrices.end(),[](float v){return std::isfinite(v);})||
            std::abs(matrices[16])<0.0001f||std::abs(matrices[21])<0.0001f||
            std::abs(matrices[3])>0.001f||std::abs(matrices[7])>0.001f||
            std::abs(matrices[11])>0.001f||std::abs(matrices[15]-1)>0.001f) return false;
        // A partial engine matrix write can contain finite values; require
        // the known unit-scale camera basis to remain orthonormal as well.
        for (int row=0;row<3;++row) for (int col=row;col<3;++col) {
            float dot=0;
            for (int k=0;k<3;++k) dot+=matrices[k*4+row]*matrices[k*4+col];
            if (std::abs(dot-(row==col?1.0f:0.0f))>0.03f) return false;
        }
        Matrix4 result;
        for (int row=0;row<4;++row) for (int col=0;col<4;++col) {
            float value=0;
            for (int k=0;k<4;++k) value+=matrices[16+k*4+row]*matrices[col*4+k];
            if (!std::isfinite(value)) return false;
            result.v[row*4+col]=value;
        }
        const float angle=2*std::atan(1/std::abs(matrices[16]))*57.2957795f;
        if (!std::isfinite(angle)||angle<=0||angle>=180) return false;
        out=result; fov=angle;
        return true;
    }
    return false;
}
} // namespace
bool ReadCameraRenderMatrices(const MemoryRead& read,std::uint64_t managed,Matrix4& out,float& fov){
    out={};fov=0;std::uint64_t native=0,again=0;Matrix4 result;float angle=0;
    if(!Read(read,managed,unity_offsets::ManagedNative,native)||
       !ReadNativeCameraRenderMatrices(read,native,result,angle)||
       !Read(read,managed,unity_offsets::ManagedNative,again)||again!=native)return false;
    out=result;fov=angle;return true;
}
SceneProvider MakeLiveProvider(MemoryRead read,std::uint64_t base,CoordinateMode mode,
                               std::shared_ptr<udp::CoordinateSource> network,bool read_player_names){
    auto state=std::make_shared<State>();state->read=std::move(read);state->base=base;
    state->coordinate_mode=mode;
    state->network=std::move(network);
    state->read_player_names=read_player_names;
    SceneProvider p;
    p.diagnostics=[state]{
        auto diagnostics=state->rejections;
        diagnostics.scene_failure_stage=state->scene_failure_stage;
        return diagnostics;
    };
    p.set_faction=[state](FactionSelection faction){state->faction=faction;};
    p.scene=[state](Frame& f){
        if(state->Scene(f))return true;
        const bool preserve=state->PreserveSceneTransition();
        f={};state->ResetActions(f);
        if(preserve)state->KeepSceneTransitionRecovery();
        else state->ClearRecovery();
        return false;
    };
    p.camera=[state](Matrix4& matrix,float& fov){return state->Camera(matrix,fov);};
    p.position=[state](std::uint64_t transform,Vec3& out){return ReadTransformPosition(state->read,transform,out);};
    p.smoke=[state](const Frame& frame,SmokeSnapshot& out){
        const PositionResolver position=[state](std::uint64_t t,Vec3& p){return ReadTransformPosition(state->read,t,p);};
        return ReadLiveSmokeSnapshot(state->read,position,state->base,frame,out);
    };
    p.ballistic=[state](const Frame& frame,BallisticSnapshot& out){
        return ReadLiveBallisticSnapshot(state->read,state->base,frame,out,&state->ballistic_read_stage);
    };
    p.ballistic_stage=[state]{return state->ballistic_read_stage;};
    p.chest=[state](std::uint64_t pawn){return state->Chest(pawn);};
    if(mode==CoordinateMode::Algorithm||mode==CoordinateMode::Udp){
        p.strict_atomic_pose=true;
        p.semantic_bones=[state,mode](std::uint64_t pawn,Actor& actor){
            return mode==CoordinateMode::Udp?state->NetworkBones(pawn,actor):state->RecoveredBones(pawn,actor);
        };
        p.end_scene=[state]{
            if(state->EndScene())return true;
            state->ClearRecovery();return false;
        };
        p.finalize_scene=[state](Frame& frame){
            if(state->EndScene(&frame))return true;
            state->ClearRecovery();return false;
        };
    }else p.semantic_bones=[state](std::uint64_t pawn,Actor& actor){return state->SemanticBones(pawn,actor);};
    return p;
}
}
