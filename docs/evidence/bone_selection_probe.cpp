#include "cfm/live_reader.hpp"
#include "cfm/live_offsets.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

// Read-only proof that the production resolver selects the animated rig.
// No surface, input, gyro output or target-memory writes.
int main(int argc,char** argv) {
    if (argc!=2) return 1;
    const int pid=std::atoi(argv[1]);
    if (pid<=0) return 1;
    const std::string proc="/proc/"+std::to_string(pid);
    std::ifstream maps(proc+"/maps");std::string line;std::uint64_t base=0;
    while (std::getline(maps,line)) {
        if (line.find("/libil2cpp.so")==std::string::npos) continue;
        std::istringstream in(line);std::string range,permissions,offset;
        in>>range>>permissions>>offset;
        if (std::stoull(offset,nullptr,16)==0) {
            base=std::stoull(range.substr(0,range.find('-')),nullptr,16);break;
        }
    }
    const int fd=open((proc+"/mem").c_str(),O_RDONLY|O_CLOEXEC);
    if (fd<0||!base) return 2;
    bool capture=false;std::set<std::uint64_t> addresses;
    cfm::MemoryRead read=[&](std::uint64_t p,void* out,std::size_t size) {
        if (capture&&size==8) addresses.insert(p);
        return pread(fd,out,size,p)==static_cast<ssize_t>(size);
    };
    auto q=[&](std::uint64_t p){std::uint64_t v=0;read(p,&v,8);return v;};
    auto u=[&](std::uint64_t p){std::uint32_t v=0;read(p,&v,4);return v;};
    auto str=[&](std::uint64_t p){char text[96]{};if(!read(p,text,95))return std::string("?");return std::string(text);};
    auto provider=cfm::MakeLiveProvider(read,base);cfm::Frame frame;
    if (!provider.scene(frame)) return 3;
    const auto selected=std::find_if(frame.actors.begin(),frame.actors.end(),[](const auto& a){return a.alive&&a.enemy;});
    if (selected==frame.actors.end()) return 4;
    const auto pawn=selected->id;
    const auto mesh=q(pawn+cfm::live_offsets::Field::PawnMesh),root=q(mesh+0x10);
    struct Node {std::uint64_t native;std::string path;unsigned samples=0;};
    struct Pending {std::uint64_t native;std::string path;unsigned depth;};
    std::vector<Node> nodes;std::vector<Pending> pending{{root,"",0}};std::set<std::uint64_t> seen;
    while (!pending.empty()&&seen.size()<512) {
        const auto at=pending.back();pending.pop_back();
        if (!at.native||at.depth>64||!seen.insert(at.native).second) continue;
        const auto name=str(q(q(at.native+0x38)+0x68)),path=at.path+"/"+name;
        if (name.rfind("b_",0)==0) nodes.push_back({at.native,path,0});
        const auto children=q(at.native+0x78);const auto count=u(at.native+0x88);
        if (count<512) for (std::uint32_t i=0;i<count;++i)
            pending.push_back({q(children+i*8),path,at.depth+1});
    }
    cfm::Actor warm;
    if (!provider.semantic_bones(pawn,warm)) return 5;
    struct Motion {cfm::Vec3 first{},last{};unsigned count=0,changes=0;float max_delta=0;};
    std::array<Motion,cfm::kBoneCount> motion{};unsigned ok=0;
    for (unsigned sample=0;sample<240;++sample) {
        addresses.clear();capture=true;cfm::Actor actor;
        const bool valid=provider.semantic_bones(pawn,actor);capture=false;
        for (auto& node:nodes) node.samples+=addresses.count(node.native+0x40)!=0;
        if (valid&&actor.joints[static_cast<std::size_t>(cfm::Bone::Pelvis)].valid) {
            ++ok;const auto pelvis=actor.joints[static_cast<std::size_t>(cfm::Bone::Pelvis)].world;
            for (std::size_t i=0;i<cfm::kBoneCount;++i) if (actor.joints[i].valid) {
                const auto p=actor.joints[i].world;const cfm::Vec3 value{p.x-pelvis.x,p.y-pelvis.y,p.z-pelvis.z};
                auto& m=motion[i];
                const auto distance=[](cfm::Vec3 a,cfm::Vec3 b){return std::sqrt((a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y)+(a.z-b.z)*(a.z-b.z));};
                if (!m.count) m.first=value;
                else if (distance(m.last,value)>0.000001f) ++m.changes;
                m.max_delta=std::max(m.max_delta,distance(m.first,value));m.last=value;++m.count;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    std::printf("pawn=%llx mesh=%llx root=%llx samples=240 valid=%u\n",(unsigned long long)pawn,(unsigned long long)mesh,(unsigned long long)root,ok);
    for (const auto& node:nodes) std::printf("SELECTED native=%llx sampled=%u path=%s\n",(unsigned long long)node.native,node.samples,node.path.c_str());
    const std::array<const char*,cfm::kBoneCount> names{{"Head","Neck","Chest","Pelvis","LeftShoulder","LeftUpperArm","LeftForearm","LeftHand","RightShoulder","RightUpperArm","RightForearm","RightHand","LeftThigh","LeftCalf","LeftFoot","RightThigh","RightCalf","RightFoot","LeftToes","RightToes"}};
    for (std::size_t i=0;i<motion.size();++i) std::printf("RELATIVE_POSE joint=%s valid=%u changes=%u max_delta=%.6f\n",names[i],motion[i].count,motion[i].changes,motion[i].max_delta);
    close(fd);return ok?0:6;
}
