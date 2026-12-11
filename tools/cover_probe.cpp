#include "cfm/physx_reader.hpp"
#include "cfm/live_reader.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <thread>
#include <unistd.h>

// Read-only diagnostics: no display layer, touch capture or gyro output.
namespace {
std::uint64_t Now(){return std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();}
std::uint64_t Module(int pid,const char* name){
    std::ifstream maps("/proc/"+std::to_string(pid)+"/maps");std::string line;
    while(std::getline(maps,line)){
        if(line.find(std::string("/")+name)==std::string::npos)continue;
        std::istringstream in(line);std::string range,permissions,offset;
        if(in>>range>>permissions>>offset&&std::stoull(offset,nullptr,16)==0)
            return std::stoull(range.substr(0,range.find('-')),nullptr,16);
    }
    return 0;
}
const char* State(cfm::Occlusion state){
    return state==cfm::Occlusion::Clear?"clear":state==cfm::Occlusion::Blocked?"blocked":"unknown";
}
}
int main(int argc,char** argv){
    if(argc!=3){std::fprintf(stderr,"cover_probe PID SECONDS (1..60)\n");return 1;}
    const int pid=std::atoi(argv[1]),seconds=std::atoi(argv[2]);
    if(pid<=0||seconds<1||seconds>60)return 1;
    const auto unity=Module(pid,"libunity.so"),il2cpp=Module(pid,"libil2cpp.so");
    const int fd=::open(("/proc/"+std::to_string(pid)+"/mem").c_str(),O_RDONLY|O_CLOEXEC);
    if(!unity||!il2cpp||fd<0){std::perror("modules/mem");if(fd>=0)::close(fd);return 2;}
    std::uint64_t reads=0,bytes=0;
    cfm::MemoryRead memory=[&](auto address,void* out,std::size_t size){
        ++reads;bytes+=size;return ::pread(fd,out,size,static_cast<off_t>(address))==static_cast<ssize_t>(size);
    };
    cfm::GameReader game(memory,cfm::MakeLiveProvider(memory,il2cpp));
    cfm::PhysxReader physics(memory,unity,il2cpp);
    std::printf("unity=0x%llx il2cpp=0x%llx\n",(unsigned long long)unity,(unsigned long long)il2cpp);
    const auto end=Now()+seconds*1000;unsigned samples=0,valid=0,models=0;
    while(Now()<end){
        cfm::Frame frame;const bool ok=game.read(frame,3040,1904,Now());
        ++samples;valid+=ok;
        if(!ok){std::printf("scene_error=%s\n",game.error().c_str());}
        else {
            const auto begin=Now(),read_begin=reads,byte_begin=bytes;
            frame.cover=physics.read(frame.world_id,frame.game_id,begin);
            frame.physics_scene=frame.cover->physics_scene;models+=bool(frame.cover->model);
            std::printf("sample=%u world=0x%llx game=0x%llx physics=0x%llx actors=%zu model=%d colliders=%zu triangles=%zu ms=%llu reads=%llu bytes=%llu error=%s\n",
                samples,(unsigned long long)frame.world_id,(unsigned long long)frame.game_id,
                (unsigned long long)frame.physics_scene,frame.actors.size(),bool(frame.cover->model),
                frame.cover->model?frame.cover->model->collider_count():0,
                frame.cover->model?frame.cover->model->triangle_count():0,
                (unsigned long long)(Now()-begin),(unsigned long long)(reads-read_begin),
                (unsigned long long)(bytes-byte_begin),frame.cover->error.c_str());
            const auto eye=cfm::CameraOrigin(frame.view_projection);
            if(eye&&frame.cover->model){
                std::printf("eye=%.4f,%.4f,%.4f\n",eye->x,eye->y,eye->z);
                for(const auto& actor:frame.actors)if(actor.alive&&actor.enemy){
                    for(auto part:{cfm::AimPart::Head,cfm::AimPart::Chest,cfm::AimPart::Abdomen,cfm::AimPart::Nearest}){
                        auto one=frame;one.actors={actor};cfm::AimConfig aim;aim.part=part;
                        aim.radius_pixels=10000;const auto selected=cfm::SelectTarget(one,aim);
                        if(selected){
                            const auto ray=frame.cover->model->raycast(*eye,selected->world);
                            std::printf("actor=0x%llx part=%s world=%.4f,%.4f,%.4f screen=%.2f,%.2f ray=%s collider=0x%llx fraction=%.5f\n",
                                (unsigned long long)actor.id,cfm::AimPartName(part),selected->world.x,
                                selected->world.y,selected->world.z,selected->screen.x,selected->screen.y,
                                State(ray.state),(unsigned long long)ray.collider,ray.fraction);
                        }
                        aim.cover_check=true;const auto exposed=cfm::SelectTarget(one,aim,Now());
                        std::printf("actor=0x%llx selected=%s exposed=%s fallback=%d\n",
                            (unsigned long long)actor.id,cfm::AimPartName(part),exposed?exposed->point_name:"none",
                            exposed?exposed->cover_fallback:false);
                    }
                }
            }
        }
        std::fflush(stdout);std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    std::printf("summary samples=%u valid=%u models=%u\n",samples,valid,models);::close(fd);
    return valid&&models?0:3;
}
