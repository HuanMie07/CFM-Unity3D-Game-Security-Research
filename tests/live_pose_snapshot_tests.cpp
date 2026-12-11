#include "../src/live_pose_snapshot.hpp"
#include <cassert>
#include <functional>
#include <limits>
#include <map>

namespace {
using Trs=cfm::detail::pose_snapshot_detail::Trs;
using Snapshot=cfm::detail::PoseSnapshot;
using PoseStatus=cfm::detail::PoseReadStatus;
constexpr std::uint64_t pawn=0xa0000,managed=0xb0000,root=0x100000,
    data_a=0x40000,data_b=0x50000,trs_a=0x60000,parents_a=0x70000,
    trs_b=0x80000,parents_b=0x90000;
constexpr std::array<std::uint32_t,10> a_indices{2,3,4,6,7,8,9,10,11,12};
std::map<std::uint64_t,unsigned char> memory;
std::array<std::uint64_t,cfm::kBoneCount> nodes{};
std::array<Trs,13> values_a{};
std::array<Trs,11> values_b{};
std::array<std::int32_t,13> links_a{};
std::array<std::int32_t,11> links_b{};
template<class T> void Put(std::uint64_t address,const T& value) {
    const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
    for(std::size_t i=0;i<sizeof(T);++i)memory[address+i]=bytes[i];
}
bool Read(std::uint64_t address,void* output,std::size_t size) {
    auto* bytes=static_cast<unsigned char*>(output);
    for(std::size_t i=0;i<size;++i) {
        const auto it=memory.find(address+i);
        if(it==memory.end())return false;
        bytes[i]=it->second;
    }
    return true;
}
Trs Local(cfm::Vec3 p={}) {return {p,{0,0,0,1},{1,1,1}};}
void Baseline() {
    memory.clear();nodes={};
    Put(pawn+0x18,managed);Put(managed+0x10,root);
    Put(root+0x40,data_a);Put(root+0x48,std::uint32_t{1});
    Put(data_a+8,trs_a);Put(data_a+0x10,parents_a);
    Put(data_b+8,trs_b);Put(data_b+0x10,parents_b);
    values_a.fill(Local());values_b.fill(Local());
    links_a.fill(1);links_a[0]=-1;links_a[1]=0;
    links_b.fill(0);links_b[0]=-1;
    values_a[0]=Local({10,20,30});values_a[1]=Local({3,4,5});
    values_b[0]=Local({100,200,300});
    for(std::size_t i=0;i<nodes.size();++i) {
        nodes[i]=0x110000+i*0x100;
        const bool first=i<10;
        const auto index=first?a_indices[i]:static_cast<std::uint32_t>(i-9);
        Put(nodes[i]+0x40,first?data_a:data_b);Put(nodes[i]+0x48,index);
        if(first)values_a[index]=Local({static_cast<float>(i+1),0,0});
        else values_b[index]=Local({0,static_cast<float>(i-9),0});
    }
    Put(trs_a,values_a);Put(trs_b,values_b);
    Put(parents_a,links_a);Put(parents_b,links_b);
}
void Near(cfm::Vec3 actual,cfm::Vec3 expected) {
    assert(std::abs(actual.x-expected.x)<0.0001f);
    assert(std::abs(actual.y-expected.y)<0.0001f);
    assert(std::abs(actual.z-expected.z)<0.0001f);
}
Snapshot Success(const cfm::MemoryRead& read=Read) {
    Snapshot result;
    PoseStatus status=PoseStatus::HardFailure;cfm::detail::PoseIdentityProof proof;
    assert(cfm::detail::ReadPawnPoseSnapshot(read,pawn,nodes,result,&status,&proof));
    assert(status==PoseStatus::Success);
    assert(result.pawn==pawn&&result.root_managed==managed);
    assert(result.root_identity.native==root&&result.root_identity.data==data_a&&result.root_identity.index==1);
    assert(proof.pawn==pawn&&proof.root_managed==managed&&!proof.groups.empty());
    assert(proof.handles[0]==result.root_identity);
    assert(proof.joint_descends_from_root==result.joint_descends_from_root);
    for(std::size_t i=0;i<nodes.size();++i)assert(proof.handles[i+1]==result.joint_identities[i]);
    return result;
}
void Failure(const cfm::MemoryRead& read=Read,const PoseStatus* expected_status=nullptr) {
    Snapshot result;result.pawn=1;result.root_managed=1;result.root={1,2,3};
    result.root_identity={1,2,3};
    for(auto& joint:result.joints)joint={{1,2,3},true};
    PoseStatus status=PoseStatus::Success;cfm::detail::PoseIdentityProof proof;
    proof.pawn=1;proof.root_managed=1;proof.handles[0]={1,2,3};
    assert(!cfm::detail::ReadPawnPoseSnapshot(read,pawn,nodes,result,&status,&proof));
    if(expected_status)assert(status==*expected_status);
    if(status==PoseStatus::HardFailure)assert(proof==cfm::detail::PoseIdentityProof{});
    else {
        assert(status==PoseStatus::TrsChangedVerified);
        assert(proof.pawn==pawn&&proof.root_managed==managed);
        assert(proof.handles[0].native==root&&proof.handles[0].data==data_a&&proof.handles[0].index==1);
        assert(proof.groups.size()==2);
    }
    assert(result.pawn==0&&result.root_managed==0&&result.root_identity.native==0);
    assert(result.root_identity.data==0&&result.root_identity.index==0);
    Near(result.root,{});
    for(const auto& joint:result.joints){assert(!joint.valid);Near(joint.world,{});}
    for(const auto& identity:result.joint_identities)
        assert(identity.native==0&&identity.data==0&&identity.index==0);
    for(bool descends:result.joint_descends_from_root)assert(!descends);
}
// Change an early group only after the later group's first pose read. Local
// group-by-group double reads cannot detect this otherwise stable old group.
void CrossGroupMutation(const std::function<void()>& mutate,bool accepted=false) {
    Baseline();bool changed=false;
    cfm::MemoryRead read=[&](auto address,void* output,auto size) {
        const bool ok=Read(address,output,size);
        if(address==trs_b&&!changed){mutate();changed=true;}
        return ok;
    };
    if(accepted)Success(read);else Failure(read);
    assert(changed);
}

void VerifiedTrsStatusChecks() {
    const auto soft=PoseStatus::TrsChangedVerified,hard=PoseStatus::HardFailure;
    // A finite update in the early group is soft only after every group's
    // late structure/handle checks and both Pawn ownership checks finish.
    Baseline();bool changed=false;
    std::map<std::uint64_t,std::size_t> reads;
    cfm::MemoryRead finite_change=[&](auto address,void* output,auto size) {
        ++reads[address];const bool ok=Read(address,output,size);
        if(ok&&address==trs_b&&!changed) {
            values_a[1].position.x+=5;Put(trs_a,values_a);changed=true;
        }
        return ok;
    };
    Failure(finite_change,&soft);assert(changed);
    for(auto address:{trs_a,trs_b,parents_a,parents_b,data_a+8,data_a+0x10,
                      data_b+8,data_b+0x10,root+0x40,root+0x48,
                      managed+0x10,pawn+0x18})assert(reads[address]>=2);
    for(auto node:nodes){assert(reads[node+0x40]>=2);assert(reads[node+0x48]>=2);}

    // Animation that changes on every collection must remain unpublishable;
    // a preceding soft failure cannot make a later torn read succeed.
    Baseline();std::size_t continuous_changes=0;
    cfm::MemoryRead continuous=[&](auto address,void* output,auto size) {
        const bool ok=Read(address,output,size);
        if(ok&&address==trs_a) {
            ++continuous_changes;values_a[1].position.x+=1;Put(trs_a,values_a);
        }
        return ok;
    };
    Failure(continuous,&soft);Failure(continuous,&soft);assert(continuous_changes==4);

    // A detected TRS change cannot hide a later ownership/structure change.
    const std::array<std::function<void()>,9> structural_changes{{
        []{Put(root+0x40,data_b);},
        []{Put(root+0x48,std::uint32_t{2});},
        []{Put(nodes[0]+0x40,data_b);},
        []{Put(nodes[0]+0x48,std::uint32_t{3});},
        []{Put(data_a+8,trs_a+8);},
        []{Put(data_a+0x10,parents_a+8);},
        []{Put(parents_a+4,std::int32_t{-1});},
        []{Put(managed+0x10,root+0x100);},
        []{Put(pawn+0x18,managed+0x100);}
    }};
    for(const auto& mutate:structural_changes) {
        Baseline();changed=false;
        cfm::MemoryRead read=[&](auto address,void* output,auto size) {
            const bool ok=Read(address,output,size);
            if(ok&&address==trs_b&&!changed) {
                values_a[1].position.x+=5;Put(trs_a,values_a);mutate();changed=true;
            }
            return ok;
        };
        Failure(read,&hard);assert(changed);
    }

    // Errors after the first mismatch override the prospective soft status,
    // including a partially written read in the final owner rechecks.
    for(auto fail_address:{trs_b,parents_a,data_a+8,root+0x40,managed+0x10,pawn+0x18}) {
        Baseline();changed=false;bool failed=false;
        cfm::MemoryRead read=[&](auto address,void* output,auto size) {
            if(changed&&address==fail_address) {
                std::memset(output,0xff,size);failed=true;return false;
            }
            const bool ok=Read(address,output,size);
            if(ok&&address==trs_b&&!changed) {
                values_a[1].position.x+=5;Put(trs_a,values_a);changed=true;
            }
            return ok;
        };
        Failure(read,&hard);assert(changed&&failed);
    }

    const std::array<std::function<void()>,3> nonfinite_changes{{
        []{values_b[0].position.x=std::numeric_limits<float>::quiet_NaN();},
        []{values_b[0].rotation[2]=std::numeric_limits<float>::infinity();},
        []{values_b[0].scale.y=std::numeric_limits<float>::quiet_NaN();}
    }};
    for(const auto& mutate:nonfinite_changes) {
        Baseline();changed=false;
        cfm::MemoryRead read=[&](auto address,void* output,auto size) {
            const bool ok=Read(address,output,size);
            if(ok&&address==trs_b&&!changed) {
                values_a[1].position.x+=5;Put(trs_a,values_a);
                mutate();Put(trs_b,values_b);changed=true;
            }
            return ok;
        };
        Failure(read,&hard);assert(changed);
    }
}
void NativeOwnerChecks() {
    constexpr std::uint64_t native=0xc0000,object=0xd0000,entries=0xe0000;
    const auto setup=[&]{
        Baseline();Put(pawn+0x10,native);Put(native+0x38,object);Put(root+0x38,object);
        Put(object+0x38,entries);Put(object+0x48,std::uint64_t{2});
        Put(entries,std::array<std::uint64_t,4>{114,root,50,native});
    };
    setup();cfm::PawnRootIdentity owner;assert(cfm::ReadPawnRootIdentity(Read,pawn,owner));
    Snapshot out;PoseStatus status;cfm::detail::PoseIdentityProof proof;
    assert(cfm::detail::ReadOwnedPawnPoseSnapshot(Read,pawn,owner,nodes,out,&status,&proof));
    assert(status==PoseStatus::Success&&out.pawn==pawn&&out.root_managed==0);
    Near(out.root,{13,24,35});assert(proof.pawn==pawn&&proof.handles[0].native==root);
    Put(pawn+0x18,std::uint64_t{0x7f800000}); // cached shadow is not an owner
    assert(cfm::detail::ReadOwnedPawnPoseSnapshot(Read,pawn,owner,nodes,out,&status,&proof));
    auto wrong=owner;wrong.object+=8;
    assert(!cfm::detail::ReadOwnedPawnPoseSnapshot(Read,pawn,wrong,nodes,out,&status,&proof));
    assert(status==PoseStatus::HardFailure&&proof==cfm::detail::PoseIdentityProof{}&&out.pawn==0);
    for(bool change_owner:{false,true}){
        setup();bool changed=false;
        cfm::MemoryRead update=[&](auto p,void* o,auto n){
            const bool ok=Read(p,o,n);
            if(ok&&p==trs_b&&!changed){
                changed=true;values_a[1].position.x+=1;Put(trs_a,values_a);
                if(change_owner)Put(root+0x38,object+8);
            }
            return ok;
        };
        assert(!cfm::detail::ReadOwnedPawnPoseSnapshot(update,pawn,owner,nodes,out,&status,&proof)&&changed);
        assert(status==(change_owner?PoseStatus::HardFailure:PoseStatus::TrsChangedVerified));
        assert(!out.pawn);for(const auto& j:out.joints)assert(!j.valid);
        if(change_owner)assert(proof==cfm::detail::PoseIdentityProof{});
        else assert(proof.pawn==pawn&&proof.handles[0].native==root);
    }
    setup();std::size_t total=0;
    assert(cfm::detail::ReadOwnedPawnPoseSnapshot([&](auto p,void* o,auto n){++total;return Read(p,o,n);},pawn,owner,nodes,out));
    for(std::size_t failed=1;failed<=total;++failed){
        std::size_t calls=0;
        const cfm::MemoryRead read=[&](auto p,void* o,auto n){if(++calls==failed){std::memset(o,0xff,n);return false;}return Read(p,o,n);};
        assert(!cfm::detail::ReadOwnedPawnPoseSnapshot(read,pawn,owner,nodes,out,&status,&proof));
        assert(status==PoseStatus::HardFailure&&proof==cfm::detail::PoseIdentityProof{}&&!out.pawn);
        for(const auto& j:out.joints)assert(!j.valid);
    }
}
} // namespace

int main() {
    VerifiedTrsStatusChecks();NativeOwnerChecks();
    Baseline();auto result=Success();Near(result.root,{13,24,35});
    for(std::size_t i=0;i<nodes.size();++i) {
        assert(result.joints[i].valid&&result.joint_identities[i].native==nodes[i]);
        if(i<10)Near(result.joints[i].world,{14+static_cast<float>(i),24,35});
        else Near(result.joints[i].world,{100,200+static_cast<float>(i-9),300});
        assert(result.joint_descends_from_root[i]==(i<10));
    }
    // Rotation/scale composition, including the actual Pawn root's parent.
    Baseline();const float q=std::sqrt(0.5f);
    values_a[0].rotation={0,0,q,q};values_a[0].scale={2,3,1};Put(trs_a,values_a);
    result=Success();Near(result.root,{-2,26,35});Near(result.joints[0].world,{-2,28,35});

    CrossGroupMutation([]{values_a[1].position.x+=5;Put(trs_a,values_a);});
    CrossGroupMutation([]{values_a[0].position.z+=5;Put(trs_a,values_a);});
    CrossGroupMutation([]{values_a[a_indices[0]].position.y+=5;Put(trs_a,values_a);});
    CrossGroupMutation([]{Put(parents_a+4,std::int32_t{-1});});
    CrossGroupMutation([]{Put(data_a+8,trs_a+8);});
    CrossGroupMutation([]{Put(data_a+0x10,parents_a+8);});
    CrossGroupMutation([]{Put(root+0x40,data_b);});
    CrossGroupMutation([]{Put(root+0x48,std::uint32_t{2});});
    CrossGroupMutation([]{Put(nodes[0]+0x40,data_b);});
    CrossGroupMutation([]{Put(nodes[0]+0x48,std::uint32_t{3});});
    CrossGroupMutation([]{Put(managed+0x10,root+0x100);});
    CrossGroupMutation([]{Put(pawn+0x18,managed+0x100);});
    // Only required ancestors affect the snapshot. Unrelated animation in
    // the same allocation must not spuriously reject the selected pose.
    CrossGroupMutation([]{values_a[5].position.x+=5;Put(trs_a,values_a);},true);
    CrossGroupMutation([]{Put(parents_a+5*4,std::int32_t{-1});},true);

    Baseline();nodes[0]=0;result=Success();assert(!result.joints[0].valid);
    // Sharing TransformData does not prove that a joint inherits the actual
    // Pawn root: another branch in the same allocation must remain unproved.
    Baseline();Put(parents_a+a_indices[0]*4,std::int32_t{0});
    result=Success();Near(result.joints[0].world,{11,20,30});
    assert(result.joint_identities[0].data==result.root_identity.data);
    assert(!result.joint_descends_from_root[0]);
    Baseline();nodes[0]=root;result=Success();
    Near(result.joints[0].world,result.root);assert(result.joint_descends_from_root[0]);
    Baseline();nodes={};Failure(); // A root-only read is not a joint pose.
    Baseline();nodes[0]=0x10001;Failure();
    Baseline();Put(root+0x48,std::uint32_t{4096});Failure();
    Baseline();Put(parents_a,std::int32_t{1});Failure(); // Cycle through root.
    Baseline();Put(parents_a+4,std::int32_t{-2});Failure();
    Baseline();Put(parents_a+4,std::int32_t{4096});Failure();
    Baseline();values_a[1].position.y=std::numeric_limits<float>::quiet_NaN();Put(trs_a,values_a);Failure();
    Baseline();values_a[0].rotation[2]=std::numeric_limits<float>::infinity();Put(trs_a,values_a);Failure();
    Baseline();values_a[0].scale.x=std::numeric_limits<float>::infinity();Put(trs_a,values_a);Failure();
    Baseline();values_a[0].scale.x=std::numeric_limits<float>::max();Put(trs_a,values_a);Failure();

    // A selected node's ancestor can have an index beyond the initial prefix.
    Baseline();std::array<Trs,16> expanded_values{};expanded_values.fill(Local());
    std::copy(values_a.begin(),values_a.end(),expanded_values.begin());
    std::array<std::int32_t,16> expanded_links{};expanded_links.fill(-1);
    std::copy(links_a.begin(),links_a.end(),expanded_links.begin());
    expanded_links[a_indices[0]]=15;expanded_links[15]=1;
    expanded_values[15]=Local({0,7,0});Put(trs_a,expanded_values);Put(parents_a,expanded_links);
    result=Success();Near(result.joints[0].world,{14,31,35});assert(result.joint_descends_from_root[0]);

    // Fixed-depth rejection, even when all indices remain in the valid range.
    Baseline();std::array<Trs,301> long_values{};long_values.fill(Local());
    std::array<std::int32_t,301> long_links{};
    for(std::size_t i=0;i<long_links.size();++i)long_links[i]=static_cast<std::int32_t>(i)-1;
    Put(trs_a,long_values);Put(parents_a,long_links);Put(nodes[0]+0x48,std::uint32_t{300});Failure();

    // A maximum valid index is accepted when its complete ancestor chain is
    // present; rejecting the first invalid index above must not shift the cap.
    Baseline();std::vector<Trs> maximum_values(4096,Local());
    std::vector<std::int32_t> maximum_links(4096,-1);
    std::copy(values_a.begin(),values_a.end(),maximum_values.begin());
    std::copy(links_a.begin(),links_a.end(),maximum_links.begin());
    maximum_values[4095]=Local({7,8,9});maximum_links[4095]=1;
    constexpr std::uint64_t maximum_trs=0x200000,maximum_parents=0x300000;
    Put(data_a+8,maximum_trs);Put(data_a+0x10,maximum_parents);
    for(std::size_t i=0;i<maximum_values.size();++i)Put(maximum_trs+i*sizeof(Trs),maximum_values[i]);
    for(std::size_t i=0;i<maximum_links.size();++i)Put(maximum_parents+i*4,maximum_links[i]);
    Put(nodes[0]+0x48,std::uint32_t{4095});
    result=Success();Near(result.joints[0].world,{20,32,44});
    assert(result.joint_descends_from_root[0]);

    // Field and array reads must not cross the modeled address space even
    // if a permissive backend would otherwise claim the memory is readable.
    Baseline();std::size_t boundary_reads=0;Snapshot boundary;
    const cfm::MemoryRead permissive=[&](auto,void* output,auto size) {
        ++boundary_reads;std::memset(output,0,size);return true;
    };
    assert(!cfm::detail::ReadNativePoseSnapshot(permissive,
        cfm::detail::pose_snapshot_detail::kAddressLimit-0x40,nodes,boundary));
    assert(!cfm::detail::ReadPawnPoseSnapshot(permissive,
        cfm::detail::pose_snapshot_detail::kAddressLimit-0x18,nodes,boundary));
    assert(boundary_reads==0);

    // Every remote read can fail after partially writing its destination.
    // Public output must remain entirely absent, including late rechecks.
    Baseline();std::size_t total=0;
    Success([&](auto address,void* output,auto size){++total;return Read(address,output,size);});
    for(std::size_t fail_at=1;fail_at<=total;++fail_at) {
        std::size_t count=0;
        Failure([&](auto address,void* output,auto size) {
            if(++count==fail_at){std::memset(output,0xff,size);return false;}
            return Read(address,output,size);
        });
    }
    Baseline();Failure({});
}
