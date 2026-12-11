// Read-only check against the production GameReader and drawing/aim geometry.
// No game writes, gyro output, input handling or visible surface.
#include "cfm/live_reader.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <limits>
#include <sstream>
#include <thread>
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
    cfm::GameReader reader(read,cfm::MakeLiveProvider(read,base));
    using Clock=std::chrono::steady_clock;
    const auto begin=Clock::now();
    std::size_t samples=0,valid=0,actors=0,both_feet=0,aligned=0,latest_lines=0;
    float min_foot=std::numeric_limits<float>::max(),max_foot=0,max_error=0;
    bool detailed=false;
    cfm::AimConfig aim;aim.radius_pixels=4000;aim.max_distance=100000;
    while(Clock::now()-begin<std::chrono::seconds(3)) {
        cfm::Frame frame;
        const auto now=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
        ++samples;
        if(reader.read(frame,3040,1904,now)) {
            ++valid;latest_lines=cfm::BuildDrawing(frame,{}).skeleton.size();
            std::size_t index=0;
            for(const auto& actor:frame.actors)if(actor.alive&&actor.enemy) {
                ++actors;
                const auto get=[&](cfm::Bone b)->const cfm::Joint& {return actor.joints[static_cast<std::size_t>(b)];};
                const auto& left=get(cfm::Bone::LeftToes);const auto& right=get(cfm::Bone::RightToes);
                const auto& la=get(cfm::Bone::LeftFoot);const auto& ra=get(cfm::Bone::RightFoot);
                both_feet+=left.valid&&right.valid&&la.valid&&ra.valid;
                const auto length=[](const auto& a,const auto& b) {
                    return std::hypot(std::hypot(a.world.x-b.world.x,a.world.y-b.world.y),a.world.z-b.world.z);
                };
                const float ll=left.valid&&la.valid?length(left,la):0;
                const float rl=right.valid&&ra.valid?length(right,ra):0;
                for(float value:{ll,rl})if(value>0){min_foot=std::min(min_foot,value);max_foot=std::max(max_foot,value);}
                auto single=frame;single.actors={actor};
                const auto drawing=cfm::BuildDrawing(single,{});
                const auto target=cfm::SelectTarget(single,aim);
                float error=-1;
                if(target&&!drawing.head_markers.empty()) {
                    const auto center=drawing.head_markers[0].center;
                    error=std::hypot(target->screen.x-center.x,target->screen.y-center.y);
                    max_error=std::max(max_error,error);++aligned;
                }
                if(!detailed)std::printf("actor=%zu joints=%zu left_toe=%d right_toe=%d left_foot_m=%.6f right_foot_m=%.6f lines=%zu head_alignment_px=%.6f\n",
                    index,std::count_if(actor.joints.begin(),actor.joints.end(),[](const auto& j){return j.valid;}),
                    left.valid,right.valid,ll,rl,drawing.skeleton.size(),error);
                ++index;
            }
            if(index)detailed=true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    close(fd);
    std::printf("samples=%zu valid=%zu actor_samples=%zu both_feet=%zu aligned_head_samples=%zu max_head_alignment_px=%.6f foot_length_m=%.6f..%.6f latest_lines=%zu\n",
        samples,valid,actors,both_feet,aligned,max_error,min_foot,max_foot,latest_lines);
    return valid&&both_feet&&aligned&&max_error<0.001f?0:3;
}
