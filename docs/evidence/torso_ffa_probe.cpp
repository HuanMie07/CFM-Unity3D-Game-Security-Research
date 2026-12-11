// Short read-only check of production roster classification and torso targets.
// No names, process writes, gyro output, touch handling, or visible surface.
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
        if(std::stoull(offset,nullptr,16)==0) {
            base=std::stoull(range.substr(0,range.find('-')),nullptr,16);break;
        }
    }
    const int fd=open((proc+"/mem").c_str(),O_RDONLY|O_CLOEXEC);
    if(fd<0||!base){if(fd>=0)close(fd);return 2;}
    cfm::MemoryRead read=[&](std::uint64_t address,void* out,std::size_t size) {
        return pread(fd,out,size,address)==static_cast<ssize_t>(size);
    };
    cfm::GameReader reader(read,cfm::MakeLiveProvider(read,base));
    using Clock=std::chrono::steady_clock;
    const auto begin=Clock::now();
    std::size_t samples=0,valid=0,all_valid=0,all_actor_samples=0,classification_errors=0;
    std::size_t torso_samples=0,torso_errors=0,head_samples=0,feet_samples=0;
    float min_gap=std::numeric_limits<float>::max(),max_gap=0,max_head_error=0;
    bool detailed=false;
    cfm::AimConfig aim;aim.radius_pixels=5000;aim.max_distance=100000;
    while(Clock::now()-begin<std::chrono::seconds(4)) {
        const bool all=(samples/15)%3==1;
        cfm::Frame frame;
        const auto now=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
        ++samples;
        if(reader.read(frame,3040,1904,now,all)) {
            ++valid;
            const auto alive=std::count_if(frame.actors.begin(),frame.actors.end(),[](const auto& a){return a.alive;});
            cfm::DrawConfig draw;draw.free_for_all=all;
            if(all) {
                ++all_valid;all_actor_samples+=alive;
                classification_errors+=cfm::CountDrawActors(frame,draw)!=static_cast<std::size_t>(alive);
                for(const auto& actor:frame.actors)if(actor.alive&&!actor.enemy)++classification_errors;
            }
            std::size_t index=0;
            for(const auto& actor:frame.actors)if(actor.alive&&actor.enemy) {
                const auto get=[&](cfm::Bone b)->const cfm::Joint& {return actor.joints[static_cast<std::size_t>(b)];};
                const auto& spine=get(cfm::Bone::Chest);const auto& neck=get(cfm::Bone::Neck);
                if(!spine.valid||!neck.valid)continue;
                auto single=frame;single.actors={actor};
                aim.part=cfm::AimPart::Chest;const auto chest=cfm::SelectTarget(single,aim);
                aim.part=cfm::AimPart::Abdomen;const auto abdomen=cfm::SelectTarget(single,aim);
                if(chest&&abdomen) {
                    const float gap=std::hypot(chest->screen.x-abdomen->screen.x,chest->screen.y-abdomen->screen.y);
                    min_gap=std::min(min_gap,gap);max_gap=std::max(max_gap,gap);++torso_samples;
                    torso_errors+=gap<=0.01f;
                    if(!detailed)std::printf("actor=%zu torso_screen chest=(%.3f,%.3f) abdomen=(%.3f,%.3f) gap_px=%.3f\n",
                        index,chest->screen.x,chest->screen.y,abdomen->screen.x,abdomen->screen.y,gap);
                }
                const auto drawing=cfm::BuildDrawing(single,draw);
                aim.part=cfm::AimPart::Head;const auto head=cfm::SelectTarget(single,aim);
                if(head&&!drawing.head_markers.empty()) {
                    const auto center=drawing.head_markers[0].center;
                    max_head_error=std::max(max_head_error,std::hypot(head->screen.x-center.x,head->screen.y-center.y));
                    ++head_samples;
                }
                feet_samples+=get(cfm::Bone::LeftToes).valid&&get(cfm::Bone::RightToes).valid&&
                              get(cfm::Bone::LeftFoot).valid&&get(cfm::Bone::RightFoot).valid;
                ++index;
            }
            if(!detailed && index) {
                std::printf("mode=%s roster=%zu alive=%zu enemies=%zu lines=%zu\n",all?"personal":"normal",
                    frame.actors.size(),static_cast<std::size_t>(alive),cfm::CountDrawActors(frame,draw),
                    cfm::BuildDrawing(frame,draw).skeleton.size());
                detailed=true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    close(fd);
    std::printf("samples=%zu valid=%zu personal_frames=%zu personal_actor_samples=%zu classification_errors=%zu torso_samples=%zu torso_errors=%zu chest_abdomen_gap_px=%.3f..%.3f head_samples=%zu max_head_error_px=%.6f feet_samples=%zu\n",
        samples,valid,all_valid,all_actor_samples,classification_errors,torso_samples,torso_errors,
        torso_samples?min_gap:0,max_gap,head_samples,max_head_error,feet_samples);
    return valid&&all_valid&&all_actor_samples&&torso_samples&&!classification_errors&&!torso_errors&&
           head_samples&&max_head_error<0.001f&&feet_samples?0:3;
}
