#pragma once
#include "cfm/reader.hpp"
#include "live_pawn_root.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

namespace cfm::detail {

struct PoseTransformIdentity {
    std::uint64_t native=0,data=0;
    std::uint32_t index=0;
    bool operator==(const PoseTransformIdentity& other) const {
        return native==other.native&&data==other.data&&index==other.index;
    }
};

enum class PoseReadStatus { Success, TrsChangedVerified, HardFailure };

struct PoseGroupIdentityProof {
    std::uint64_t data=0,trs=0,parents=0;
    std::vector<std::pair<std::uint32_t,std::int32_t>> required_links;
    bool operator==(const PoseGroupIdentityProof& other) const {
        return data==other.data&&trs==other.trs&&parents==other.parents&&required_links==other.required_links;
    }
};

// Only structural facts survive a verified TRS change. Failed coordinates
// remain absent, and a full retry must retain this same ownership/hierarchy.
struct PoseIdentityProof {
    std::uint64_t pawn=0,root_managed=0;
    std::array<PoseTransformIdentity,kBoneCount+1> handles{};
    std::vector<PoseGroupIdentityProof> groups;
    std::array<bool,kBoneCount> joint_descends_from_root{};
    bool operator==(const PoseIdentityProof& other) const {
        return pawn==other.pawn&&root_managed==other.root_managed&&handles==other.handles&&
            groups==other.groups&&joint_descends_from_root==other.joint_descends_from_root;
    }
};

struct PoseSnapshot {
    std::uint64_t pawn=0,root_managed=0;
    PoseTransformIdentity root_identity{};
    Vec3 root{};
    std::array<PoseTransformIdentity,kBoneCount> joint_identities{};
    std::array<Joint,kBoneCount> joints{};
    // A structural fact, not a claim about encryption or matching clocks.
    // A joint in another TransformData cannot establish this relation.
    std::array<bool,kBoneCount> joint_descends_from_root{};
};

namespace pose_snapshot_detail {
inline constexpr std::uint32_t kMaximumTransforms=4096;
inline constexpr unsigned kMaximumDepth=256;
inline constexpr std::uint64_t kAddressLimit=1ULL<<48;
inline bool Pointer(std::uint64_t value) {
    return value>=0x10000&&value<kAddressLimit&&(value&7)==0;
}
template<class T>
inline bool Read(const MemoryRead& read,std::uint64_t pointer,std::size_t offset,T& out) {
    out={};
    if(!read||!Pointer(pointer)||offset>=kAddressLimit-pointer||
       sizeof(T)>kAddressLimit-pointer-offset)return false;
    if(read(pointer+offset,&out,sizeof(out)))return true;
    out={};return false;
}
inline bool Bytes(const MemoryRead& read,std::uint64_t pointer,void* out,std::size_t size) {
    return read&&Pointer(pointer)&&size<=kAddressLimit-pointer&&read(pointer,out,size);
}
struct Trs { Vec3 position;std::array<float,4> rotation;Vec3 scale; };
static_assert(sizeof(Trs)==0x28,"Transform TRS ABI");
inline bool Finite(Vec3 p) {
    return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
}
inline bool Valid(const Trs& value) {
    return Finite(value.position)&&Finite(value.scale)&&
        std::all_of(value.rotation.begin(),value.rotation.end(),[](float v){return std::isfinite(v);});
}
inline Vec3 Apply(const Trs& t,Vec3 p) {
    p={p.x*t.scale.x,p.y*t.scale.y,p.z*t.scale.z};
    const float x=t.rotation[0],y=t.rotation[1],z=t.rotation[2],w=t.rotation[3];
    const Vec3 cross{2*(y*p.z-z*p.y),2*(z*p.x-x*p.z),2*(x*p.y-y*p.x)};
    return {t.position.x+p.x+w*cross.x+y*cross.z-z*cross.y,
            t.position.y+p.y+w*cross.y+z*cross.x-x*cross.z,
            t.position.z+p.z+w*cross.z+x*cross.y-y*cross.x};
}
struct Group {
    std::uint64_t trs=0,parents=0;
    std::uint32_t maximum=0;
    std::vector<std::int32_t> links;
    std::vector<Trs> values;
    std::vector<std::uint32_t> required;
};
} // namespace pose_snapshot_detail

// Collect every requested native Transform, including the actual Pawn root,
// before re-reading ANY group's pose. This rejects an observed update to an
// early group while a later group is sampled. It is a bounded double collect,
// not a target-provided atomic snapshot; an unobserved ABA update is possible.
// Zero joint slots are absent; every nonzero slot is mandatory for this call.
// Success does not establish network/world/actor-generation identity: callers
// must enclose this operation in their own context and lifecycle checks.
inline bool ReadNativePoseSnapshot(const MemoryRead& read,std::uint64_t root_native,
                                  const std::array<std::uint64_t,kBoneCount>& joint_nodes,
                                  PoseSnapshot& out,PoseReadStatus* status=nullptr,
                                  PoseIdentityProof* identity=nullptr) {
    using namespace pose_snapshot_detail;
    out={};
    if(status)*status=PoseReadStatus::HardFailure;
    if(identity)*identity={};
    if(!Pointer(root_native)||
       std::none_of(joint_nodes.begin(),joint_nodes.end(),[](auto p){return p!=0;}))return false;
    std::array<std::uint64_t,kBoneCount+1> nodes{};
    nodes[0]=root_native;
    std::copy(joint_nodes.begin(),joint_nodes.end(),nodes.begin()+1);
    std::array<PoseTransformIdentity,kBoneCount+1> handles{};
    std::map<std::uint64_t,Group> groups;
    for(std::size_t i=0;i<nodes.size();++i) {
        if(!nodes[i])continue;
        auto& handle=handles[i];handle.native=nodes[i];
        if(!Read(read,nodes[i],0x40,handle.data)||!Pointer(handle.data)||
           !Read(read,nodes[i],0x48,handle.index)||handle.index>=kMaximumTransforms)return false;
        auto& group=groups[handle.data];group.maximum=std::max(group.maximum,handle.index);
    }
    for(auto& [data,group]:groups) {
        if(!Read(read,data,8,group.trs)||!Pointer(group.trs)||
           !Read(read,data,0x10,group.parents)||!Pointer(group.parents))return false;
        // An ancestor can lie beyond every selected index. Expand only a
        // bounded prefix, then identify just the links/values affecting us.
        for(unsigned pass=0;;++pass) {
            if(pass>=kMaximumDepth)return false;
            group.links.resize(group.maximum+1);
            if(!Bytes(read,group.parents,group.links.data(),group.links.size()*sizeof(std::int32_t)))return false;
            auto maximum=group.maximum;
            for(const auto& handle:handles)if(handle.native&&handle.data==data) {
                std::int32_t at=static_cast<std::int32_t>(handle.index);
                unsigned depth=0;
                while(at>=0&&static_cast<std::uint32_t>(at)<=group.maximum) {
                    if(++depth>kMaximumDepth)return false;
                    at=group.links[static_cast<std::size_t>(at)];
                }
                if(at< -1||at>=static_cast<std::int32_t>(kMaximumTransforms))return false;
                if(at>=0)maximum=std::max(maximum,static_cast<std::uint32_t>(at));
            }
            if(maximum==group.maximum)break;
            group.maximum=maximum;
        }
        std::vector<bool> required(group.links.size());
        for(const auto& handle:handles)if(handle.native&&handle.data==data) {
            std::int32_t at=static_cast<std::int32_t>(handle.index);
            unsigned depth=0;
            while(at>=0) {
                if(++depth>kMaximumDepth||static_cast<std::size_t>(at)>=group.links.size())return false;
                required[static_cast<std::size_t>(at)]=true;
                at=group.links[static_cast<std::size_t>(at)];
            }
            if(at!= -1)return false;
        }
        for(std::uint32_t i=0;i<required.size();++i)if(required[i])group.required.push_back(i);
    }
    // First complete pose pass across all TransformData groups.
    for(auto& [data,group]:groups) {
        (void)data;
        group.values.resize(group.links.size());
        if(!Bytes(read,group.trs,group.values.data(),group.values.size()*sizeof(Trs)))return false;
    }
    PoseSnapshot result;
    result.root_identity=handles[0];
    for(std::size_t i=0;i<nodes.size();++i) {
        if(!nodes[i])continue;
        const auto& handle=handles[i];const auto& group=groups.at(handle.data);
        const auto& local=group.values[handle.index];
        if(!Valid(local))return false;
        Vec3 value=local.position;
        bool descends=handle.data==handles[0].data&&handle.index==handles[0].index;
        auto at=group.links[handle.index];unsigned depth=0;
        while(at>=0) {
            if(++depth>kMaximumDepth||static_cast<std::size_t>(at)>=group.values.size())return false;
            const auto& parent=group.values[static_cast<std::size_t>(at)];
            if(!Valid(parent))return false;
            value=Apply(parent,value);
            if(!Finite(value))return false;
            if(handle.data==handles[0].data&&static_cast<std::uint32_t>(at)==handles[0].index)descends=true;
            at=group.links[static_cast<std::size_t>(at)];
        }
        if(at!= -1||!Finite(value))return false;
        if(i==0)result.root=value;
        else {
            result.joints[i-1]={value,true};result.joint_identities[i-1]=handle;
            result.joint_descends_from_root[i-1]=descends;
        }
    }
    // Second complete pose pass. Do not finish/commit group A before first
    // collecting group B: the root and animated rig may use different groups.
    bool pose_changed=false;
    for(const auto& [data,group]:groups) {
        (void)data;
        std::vector<Trs> check(group.values.size());
        if(!Bytes(read,group.trs,check.data(),check.size()*sizeof(Trs)))return false;
        for(auto index:group.required){
            if(!Valid(check[index]))return false;
            if(std::memcmp(&check[index],&group.values[index],sizeof(Trs))!=0)pose_changed=true;
        }
    }
    for(const auto& [data,group]:groups) {
        std::vector<std::int32_t> check(group.links.size());
        std::uint64_t trs=0,parents=0;
        if(!Bytes(read,group.parents,check.data(),check.size()*sizeof(std::int32_t)))return false;
        for(auto index:group.required)if(check[index]!=group.links[index])return false;
        if(!Read(read,data,8,trs)||trs!=group.trs||
           !Read(read,data,0x10,parents)||parents!=group.parents)return false;
    }
    for(const auto& handle:handles)if(handle.native) {
        std::uint64_t data=0;std::uint32_t index=0;
        if(!Read(read,handle.native,0x40,data)||data!=handle.data||
           !Read(read,handle.native,0x48,index)||index!=handle.index)return false;
    }
    if(identity){
        identity->handles=handles;
        identity->joint_descends_from_root=result.joint_descends_from_root;
        for(const auto& [data,group]:groups){
            PoseGroupIdentityProof proof;proof.data=data;proof.trs=group.trs;proof.parents=group.parents;
            for(auto index:group.required)proof.required_links.emplace_back(index,group.links[index]);
            identity->groups.push_back(std::move(proof));
        }
    }
    if(status)*status=pose_changed?PoseReadStatus::TrsChangedVerified:PoseReadStatus::Success;
    if(pose_changed)return false;
    out=result;return true;
}

// Resolve the actual Pawn root, not the named mesh b_Root, and enclose the
// common pose collection in a second check of both managed ownership links.
inline bool ReadPawnPoseSnapshot(const MemoryRead& read,std::uint64_t pawn,
                                const std::array<std::uint64_t,kBoneCount>& joint_nodes,
                                PoseSnapshot& out,PoseReadStatus* status=nullptr,
                                PoseIdentityProof* identity=nullptr) {
    using namespace pose_snapshot_detail;
    out={};
    if(status)*status=PoseReadStatus::HardFailure;
    if(identity)*identity={};
    std::uint64_t managed=0,native=0,again=0;
    PoseSnapshot result;
    if(!Read(read,pawn,0x18,managed)||!Read(read,managed,0x10,native))return false;
    PoseReadStatus collected_status=PoseReadStatus::HardFailure;
    PoseIdentityProof collected_identity;
    const bool collected=ReadNativePoseSnapshot(read,native,joint_nodes,result,&collected_status,&collected_identity);
    if(collected_status==PoseReadStatus::HardFailure)return false;
    if(!Read(read,managed,0x10,again)||again!=native||
       !Read(read,pawn,0x18,again)||again!=managed)return false;
    collected_identity.pawn=pawn;collected_identity.root_managed=managed;
    if(identity)*identity=std::move(collected_identity);
    if(status)*status=collected_status;
    if(!collected)return false;
    result.pawn=pawn;result.root_managed=managed;out=result;return true;
}
inline bool ReadOwnedPawnPoseSnapshot(const MemoryRead& read,std::uint64_t pawn,
        const PawnRootIdentity& expected,const std::array<std::uint64_t,kBoneCount>& nodes,
        PoseSnapshot& out,PoseReadStatus* status=nullptr,PoseIdentityProof* identity=nullptr){
    out={};if(status)*status=PoseReadStatus::HardFailure;if(identity)*identity={};
    PawnRootIdentity before,after;
    if(!ReadPawnRootIdentity(read,pawn,before)||!(before==expected))return false;
    PoseReadStatus result_status;PoseIdentityProof proof;PoseSnapshot pose;
    const bool ok=ReadNativePoseSnapshot(read,before.transform,nodes,pose,&result_status,&proof);
    if(result_status==PoseReadStatus::HardFailure||!ReadPawnRootIdentity(read,pawn,after)||!(before==after))return false;
    proof.pawn=pawn;if(identity)*identity=std::move(proof);if(status)*status=result_status;
    if(!ok)return false;pose.pawn=pawn;out=pose;return true;
}
} // namespace cfm::detail
