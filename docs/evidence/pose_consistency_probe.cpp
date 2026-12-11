#include "cfm/live_reader.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>
#include <unistd.h>

// Read-only production-reader diagnostics for source switches and mixed poses.
// No surface, input injection, gyro output or target-memory writes.
int main(int argc,char** argv) {
    if (argc!=2) return 1;
    const int pid=std::atoi(argv[1]);if (pid<=0) return 1;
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
    cfm::MemoryRead memory=[&](auto p,void* out,std::size_t n) {
        return pread(fd,out,n,p)==static_cast<ssize_t>(n);
    };
    auto provider=cfm::MakeLiveProvider(memory,base);
    struct Source {bool ok=false;cfm::Actor named{};unsigned managed=0;};
    std::map<std::uint64_t,Source> sources;
    std::uint64_t current=0;
    auto named=provider.semantic_bones;auto position=provider.position;
    provider.semantic_bones=[&](auto id,cfm::Actor& actor) {
        current=id;auto& source=sources[id];
        source.ok=named(id,actor);source.named=actor;return source.ok;
    };
    provider.position=[&](auto transform,cfm::Vec3& p) {
        ++sources[current].managed;return position(transform,p);
    };
    cfm::GameReader reader(memory,provider);
    unsigned frames=0,valid=0,actors=0,complete=0,partial=0,failed=0,managed=0,mixed=0;
    std::map<std::uint64_t,std::array<float,3>> minimum,maximum;
    auto distance=[](cfm::Vec3 a,cfm::Vec3 b) {
        return std::sqrt((a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y)+(a.z-b.z)*(a.z-b.z));
    };
    using Clock=std::chrono::steady_clock;auto begin=Clock::now(),next=begin;
    while (Clock::now()-begin<std::chrono::seconds(6)) {
        sources.clear();cfm::Frame frame;
        const auto now=Clock::now();
        const auto timestamp=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        ++frames;valid+=reader.read(frame,3040,1904,timestamp);
        for (const auto& actor:frame.actors) if (actor.alive&&actor.enemy) {
            ++actors;const auto& source=sources[actor.id];
            const auto count=std::count_if(source.named.joints.begin(),source.named.joints.end(),[](const auto& j){return j.valid;});
            complete+=count==cfm::kBoneCount;partial+=count>0&&count<cfm::kBoneCount;
            failed+=!source.ok;managed+=source.managed>0;
            bool is_mixed=false;
            if (count>0) for (std::size_t i=0;i<cfm::kBoneCount;++i)
                is_mixed|=!source.named.joints[i].valid&&actor.joints[i].valid;
            mixed+=is_mixed;
            if ((!source.ok||is_mixed)&&failed+mixed<=8)
                std::printf("SOURCE pawn=%llx ok=%u named=%zu managed_calls=%u mixed=%u\n",
                    (unsigned long long)actor.id,source.ok,(std::size_t)count,source.managed,is_mixed);
            const std::array<std::pair<cfm::Bone,cfm::Bone>,3> segments{{
                {cfm::Bone::Pelvis,cfm::Bone::Chest},{cfm::Bone::Chest,cfm::Bone::Neck},{cfm::Bone::Neck,cfm::Bone::Head}}};
            if (!minimum.count(actor.id)) {minimum[actor.id]={INFINITY,INFINITY,INFINITY};maximum[actor.id]={0,0,0};}
            for (std::size_t i=0;i<segments.size();++i) {
                const auto& a=actor.joints[static_cast<std::size_t>(segments[i].first)];
                const auto& b=actor.joints[static_cast<std::size_t>(segments[i].second)];
                if (a.valid&&b.valid) {
                    const float length=distance(a.world,b.world);
                    minimum[actor.id][i]=std::min(minimum[actor.id][i],length);
                    maximum[actor.id][i]=std::max(maximum[actor.id][i],length);
                }
            }
        }
        next+=std::chrono::microseconds(6060);std::this_thread::sleep_until(next);
    }
    std::printf("frames=%u valid=%u actors=%u named_complete=%u named_partial=%u named_failed=%u managed_frames=%u mixed_frames=%u\n",
        frames,valid,actors,complete,partial,failed,managed,mixed);
    for (const auto& [id,low]:minimum) {
        const auto& high=maximum[id];
        std::printf("LENGTH pawn=%llx pelvis_chest=%.6f..%.6f chest_neck=%.6f..%.6f neck_head=%.6f..%.6f\n",
            (unsigned long long)id,low[0],high[0],low[1],high[1],low[2],high[2]);
    }
    close(fd);return 0;
}
