// Read-only diagnostics for selected semantic joints and the live model tree.
// Build with -I src so this can inspect the resolver's internal map.
#include "live_reader.cpp"
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <unistd.h>

int main(int argc,char** argv) {
    if(argc!=2)return 1;
    const int pid=std::atoi(argv[1]);if(pid<=0)return 1;
    const std::string proc="/proc/"+std::to_string(pid);
    std::ifstream maps(proc+"/maps");std::string line;std::uint64_t base=0;
    while(std::getline(maps,line)) {
        if(line.find("/libil2cpp.so")==std::string::npos)continue;
        std::istringstream in(line);std::string range,perms,offset;in>>range>>perms>>offset;
        if(std::stoull(offset,nullptr,16)==0){base=std::stoull(range.substr(0,range.find('-')),nullptr,16);break;}
    }
    const int fd=open((proc+"/mem").c_str(),O_RDONLY|O_CLOEXEC);if(fd<0||!base)return 2;
    cfm::MemoryRead read=[&](std::uint64_t address,void* out,std::size_t size) {
        return pread(fd,out,size,address)==static_cast<ssize_t>(size);
    };
    auto q=[&](std::uint64_t address){std::uint64_t value=0;read(address,&value,8);return value;};
    auto u=[&](std::uint64_t address){std::uint32_t value=0;read(address,&value,4);return value;};
    cfm::State state;state.read=read;state.base=base;cfm::Frame frame;
    if(!state.Scene(frame))return 3;
    frame.valid=true;frame.width=3040;frame.height=1904;
    const std::array<const char*,cfm::kBoneCount> names{{"Head","Neck","Chest","Pelvis",
        "LeftShoulder","LeftUpperArm","LeftForearm","LeftHand","RightShoulder","RightUpperArm",
        "RightForearm","RightHand","LeftThigh","LeftCalf","LeftFoot","RightThigh","RightCalf","RightFoot","LeftToes","RightToes"}};
    for(auto& actor:frame.actors)if(actor.alive&&actor.enemy) {
        const bool ok=state.SemanticBones(actor.id,actor);
        std::printf("ACTOR id=%llx name=%s distance=%.4f ok=%d\n",(unsigned long long)actor.id,actor.name.c_str(),actor.distance,ok);
        const auto found=state.bone_maps.find(actor.id);
        for(std::size_t i=0;i<cfm::kBoneCount;++i) {
            const auto& joint=actor.joints[i];
            const auto projected=joint.valid?cfm::Project(frame.view_projection,joint.world,3040,1904):std::nullopt;
            const auto native=found==state.bone_maps.end()?0:found->second.nodes[i];
            std::printf("JOINT %s native=%llx valid=%d world=%.5f,%.5f,%.5f projected=%d screen=%.2f,%.2f\n",
                names[i],(unsigned long long)native,joint.valid,joint.world.x,joint.world.y,joint.world.z,
                projected.has_value(),projected?projected->x:0,projected?projected->y:0);
        }
        struct Node{std::uint64_t pointer;std::string path;unsigned depth;};
        const auto root=q(q(actor.id+cfm::live_offsets::Field::PawnMesh)+0x10);
        std::vector<Node> pending{{root,"",0}};std::unordered_set<std::uint64_t> seen;
        while(!pending.empty()&&seen.size()<512) {
            const auto node=pending.back();pending.pop_back();
            if(!node.pointer||node.depth>64||!seen.insert(node.pointer).second)continue;
            std::array<char,64> text{};if(!cfm::ReadName(read,q(q(node.pointer+0x38)+0x68),text))continue;
            const std::string name=text.data(),path=node.path+"/"+name;
            if(name.find("Leg")!=std::string::npos||name.find("Ankle")!=std::string::npos||name.find("Knee")!=std::string::npos||name.find("Foot")!=std::string::npos) {
                cfm::Vec3 p;const bool valid=cfm::NativePosition(read,node.pointer,p);
                std::printf("LIMB native=%llx index=%u data=%llx valid=%d world=%.5f,%.5f,%.5f path=%s\n",
                    (unsigned long long)node.pointer,u(node.pointer+0x48),(unsigned long long)q(node.pointer+0x40),valid,p.x,p.y,p.z,path.c_str());
            }
            const auto children=q(node.pointer+0x78);const auto count=u(node.pointer+0x88);
            if(count<512)for(std::uint32_t i=0;i<count;++i)pending.push_back({q(children+i*8),path,node.depth+1});
        }
    }
    const auto drawing=cfm::BuildDrawing(frame,{});
    std::printf("DRAWING bones=%zu boxes=%zu labels=%zu\n",drawing.skeleton.size(),drawing.boxes.size(),drawing.labels.size());
    for(const auto& label:drawing.labels)
        std::printf("LABEL text=%s size_px=%.3f placement=%s\n",label.text.c_str(),label.size_pixels,
            label.placement==cfm::LabelPlacement::Above?"above":"below");
    close(fd);return 0;
}
