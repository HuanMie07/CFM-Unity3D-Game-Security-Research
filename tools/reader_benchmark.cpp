#include "cfm/live_reader.hpp"
#include "cfm/coordinate_mode.hpp"
#include "cfm/selected_driver.hpp"
#ifdef CFM_HAS_NATIVE_PARADISE
#include "cfm/paradise_native.hpp"
#endif
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <string>
#include <thread>
#include <utility>
#if defined(__linux__)
#include <sys/stat.h>
#endif

namespace {
bool Number(const char* text,int minimum,int maximum,int& value) {
    char* end=nullptr;errno=0;
    const auto parsed=std::strtol(text,&end,10);
    if(errno||end==text||*end||parsed<minimum||parsed>maximum)return false;
    value=static_cast<int>(parsed);return true;
}
void Usage() {
    std::fprintf(stderr,"reader_benchmark --driver paradise PID SECONDS [--mode none|algorithm] [--width PIXELS] [--height PIXELS]\n");
}
bool TargetExited(int pid) {
#if defined(__linux__)
    const auto path=std::string("/proc/")+std::to_string(pid);
    struct stat state{};
    if(::stat(path.c_str(),&state)==0)return false;
    return errno==ENOENT||errno==ENOTDIR;
#else
    (void)pid;return false;
#endif
}
}

// Read-only sampler diagnostics. No surface, input injection, or gyro writes.
int main(int argc,char** argv) {
    if(argc<5||std::strcmp(argv[1],"--driver")!=0){Usage();return 1;}
    cfm::SelectedDriverKind kind{};
    if(std::strcmp(argv[2],"paradise")==0)kind=cfm::SelectedDriverKind::Paradise;
    else {std::fprintf(stderr,"unknown driver: %s\n",argv[2]);return 1;}
    int pid=0,seconds=0,width=3040,height=1904;
    cfm::CoordinateMode mode=cfm::CoordinateMode::None;
    if(!Number(argv[3],1,2147483647,pid)||!Number(argv[4],1,60,seconds)){Usage();return 1;}
    for(int i=5;i<argc;i+=2){
        if(i+1>=argc){Usage();return 1;}
        if(std::strcmp(argv[i],"--mode")==0){
            if(std::strcmp(argv[i+1],"none")==0)mode=cfm::CoordinateMode::None;
            else if(std::strcmp(argv[i+1],"algorithm")==0)mode=cfm::CoordinateMode::Algorithm;
            else {Usage();return 1;}
            continue;
        }
        int* destination=nullptr;
        if(std::strcmp(argv[i],"--width")==0)destination=&width;
        else if(std::strcmp(argv[i],"--height")==0)destination=&height;
        if(!destination||!Number(argv[i+1],1,16384,*destination)){Usage();return 1;}
    }
    cfm::ParadiseFactory paradise_factory;
#ifdef CFM_HAS_NATIVE_PARADISE
    paradise_factory=cfm::MakeNativeParadiseFactory();
#endif
    if(TargetExited(pid)){std::printf("target_exited pid=%d\n",pid);return 3;}
    cfm::SelectedDriver driver(kind,std::move(paradise_factory));
    if(!driver.attach(pid)){
        std::fprintf(stderr,"%s attach failed: %s\n",cfm::SelectedDriverName(kind),driver.error().c_str());
        return 2;
    }
    const auto base=driver.module_base("libil2cpp.so");
    if(!base){
        std::fprintf(stderr,"%s module lookup failed: %s\n",cfm::SelectedDriverName(kind),driver.error().c_str());
        return 2;
    }
    std::uint64_t reads=0,bytes=0;
    cfm::MemoryRead memory=[&](auto address,void* out,std::size_t size){
        ++reads;bytes+=size;return driver.read(address,out,size);
    };
    cfm::GameReader reader(memory,cfm::MakeLiveProvider(memory,base,mode));
    auto camera=cfm::MakeLiveProvider(memory,base,mode).camera;
    const char* mode_name=mode==cfm::CoordinateMode::Algorithm?"algorithm":"none";
    std::printf("benchmark driver=%s pid=%d base=0x%llx mode=%s viewport=%dx%d seconds=%d\n",
        cfm::SelectedDriverName(kind),pid,static_cast<unsigned long long>(base),mode_name,width,height,seconds);
    using Clock=std::chrono::steady_clock;
    const auto start=Clock::now();auto report=start;
    std::vector<double> costs;
    std::uint64_t ok=0,total=0,camera_ok=0,camera_reads=0,camera_bytes=0;
    std::size_t actors=0,joint_actors=0,skeleton=0,boxes=0,markers=0;
    std::string latest_error;
    while(Clock::now()-start<std::chrono::seconds(seconds)){
        if(TargetExited(pid)){
            std::printf("target_exited pid=%d elapsed_ms=%lld\n",pid,
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count()));
            driver.detach();return 3;
        }
        const auto begin=Clock::now();
        cfm::Frame frame;
        const auto timestamp=std::chrono::duration_cast<std::chrono::milliseconds>(begin.time_since_epoch()).count();
        const bool valid=reader.read(frame,static_cast<float>(width),static_cast<float>(height),timestamp);
        costs.push_back(std::chrono::duration<double,std::milli>(Clock::now()-begin).count());
        ++total;ok+=valid;
        // These counts always describe the latest sample, including failure.
        // An older successful frame must not survive in the next report.
        actors=joint_actors=skeleton=boxes=markers=0;
        latest_error=reader.error();
        if(valid){
            actors=frame.actors.size();
            for(const auto& actor:frame.actors)
                joint_actors+=std::any_of(actor.joints.begin(),actor.joints.end(),[](const auto& j){return j.valid;});
            const auto drawing=cfm::BuildDrawing(frame,cfm::DrawConfig{});
            skeleton=drawing.skeleton.size();boxes=drawing.boxes.size();markers=drawing.head_markers.size();
        }
        cfm::Matrix4 matrix;float fov=0;
        const auto read_before=reads,bytes_before=bytes;
        camera_ok+=camera(matrix,fov);
        camera_reads+=reads-read_before;camera_bytes+=bytes-bytes_before;
        const auto end=Clock::now();
        if(end-report>=std::chrono::seconds(1)){
            std::sort(costs.begin(),costs.end());
            const auto interval=std::chrono::duration<double>(end-report).count();
            std::printf("driver=%s mode=%s viewport=%dx%d samples=%llu ok=%llu latest_valid=%d sample_hz=%.1f mean_ms=%.3f p95_ms=%.3f max_ms=%.3f reads/sample=%.1f bytes/sample=%.1f camera_ok=%llu camera_reads=%.1f actors=%zu joint_actors=%zu skeleton=%zu boxes=%zu markers=%zu",
                cfm::SelectedDriverName(kind),mode_name,width,height,
                static_cast<unsigned long long>(total),static_cast<unsigned long long>(ok),valid,ok/interval,
                std::accumulate(costs.begin(),costs.end(),0.0)/costs.size(),
                costs[std::min(costs.size()-1,costs.size()*95/100)],costs.back(),
                double(reads-camera_reads)/total,double(bytes-camera_bytes)/total,
                static_cast<unsigned long long>(camera_ok),double(camera_reads)/total,
                actors,joint_actors,skeleton,boxes,markers);
            if(!latest_error.empty())std::printf(" error=%s",latest_error.c_str());
            std::putchar('\n');std::fflush(stdout);report=end;
            total=ok=camera_ok=camera_reads=camera_bytes=reads=bytes=0;
            actors=joint_actors=skeleton=boxes=markers=0;costs.clear();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    driver.detach();
}
