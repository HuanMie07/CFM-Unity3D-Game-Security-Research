// Standalone, status-only collection. No auth, driver, memory, capture,
// graphics or input initialization is linked into the executed path.
#include "../src/runtime_diagnostics.hpp"
#include "../src/diagnostic_io.hpp"
#include "../src/diagnostic_metadata.hpp"
#include "cfm/config.hpp"
#include "cfm/process_identity.hpp"
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <iostream>
#include <thread>
#include <poll.h>
#include <sys/file.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif
namespace {
using namespace cfm::diagnostics;
constexpr const char* Revision="20261026-status-only-r28";
constexpr const char* Output="/sdcard/HUANMIE-CFM-诊断结果.json";
volatile std::sig_atomic_t interrupted=0;
void Interrupt(int){interrupted=1;}
std::uint64_t Now(){return std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();}
std::string Property(const char* key){
#if defined(__ANDROID__)
    char text[PROP_VALUE_MAX]{};__system_property_get(key,text);return text;
#else
    (void)key;return "host-test";
#endif
}
Json Device(){
    Json result={{"model",Property("ro.product.model")},{"manufacturer",Property("ro.product.manufacturer")},
        {"android",Property("ro.build.version.release")},{"sdk",Property("ro.build.version.sdk")},
        {"build",Property("ro.build.display.id")},{"abi",Property("ro.product.cpu.abi")},
        {"abi_list",Property("ro.product.cpu.abilist")},
        {"page_size",::sysconf(_SC_PAGESIZE)},{"root",::geteuid()==0}};
    utsname kernel{};
    if(!::uname(&kernel)){
        result["kernel_release"]=kernel.release;result["kernel_version"]=kernel.version;result["machine"]=kernel.machine;
    }else result["uname_error"]=errno;
    return result;
}
Json GameVersion(){
#if defined(__ANDROID__)
    Json result={{"available",false},{"result","command_failed"}};
    int fds[2];if(::pipe(fds)){result["system_error"]=errno;return result;}
    if(::fcntl(fds[0],F_SETFD,FD_CLOEXEC)||::fcntl(fds[1],F_SETFD,FD_CLOEXEC)||
       ::fcntl(fds[0],F_SETFL,O_NONBLOCK)){
        result["system_error"]=errno;::close(fds[0]);::close(fds[1]);return result;
    }
    const pid_t child=::fork();
    if(child==0){
        if(::dup2(fds[1],STDOUT_FILENO)<0)_exit(127);
        ::close(fds[0]);::close(fds[1]);
        const int null=::open("/dev/null",O_RDWR);
        if(null<0)_exit(127);
        if(::dup2(null,STDERR_FILENO)<0||::dup2(null,STDIN_FILENO)<0)_exit(127);
        if(null>2)::close(null);
        ::execl("/system/bin/dumpsys","dumpsys","-t","2","package","com.tencent.tmgp.cf",static_cast<char*>(nullptr));
        _exit(127);
    }
    const int fork_error=errno;::close(fds[1]);
    if(child<0){::close(fds[0]);result["system_error"]=fork_error;return result;}
    const auto deadline=Now()+3000;std::string output;bool eof=false,reaped=false,failed=false;int status=0;
    while(Now()<deadline&&output.size()<=256*1024&&!failed){
        if(!eof){
            pollfd fd{fds[0],POLLIN,0};::poll(&fd,1,20);
            char buffer[8192];const auto size=::read(fds[0],buffer,sizeof(buffer));
            if(size>0)output.append(buffer,static_cast<std::size_t>(size));
            else if(!size)eof=true;
            else if(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR){result["system_error"]=errno;failed=true;}
        }
        if(!reaped){const auto waited=::waitpid(child,&status,WNOHANG);
            if(waited==child)reaped=true;
            else if(waited<0&&errno!=EINTR){result["system_error"]=errno;failed=true;}
        }
        if(eof&&reaped)break;
        if(eof)std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ::close(fds[0]);
    const bool complete=eof&&reaped&&!failed&&output.size()<=256*1024;
    if(!reaped){
        ::kill(child,SIGKILL);const auto cleanup_deadline=Now()+200;
        while(Now()<cleanup_deadline){
            const auto waited=::waitpid(child,&status,WNOHANG);
            if(waited==child||(waited<0&&errno==ECHILD)){reaped=true;break;}
            if(waited<0&&errno!=EINTR)break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
    if(output.size()>256*1024)result["result"]="output_limit";
    else if(!complete&&!failed)result["result"]="timeout";
    else if(complete&&WIFEXITED(status)&&WEXITSTATUS(status)==0){
        result=PackageVersion(output);result["result"]=result["available"]==true?"ok":"version_unavailable";
    }
    return result;
#else
    return {{"available",false},{"result","not_android"}};
#endif
}
bool OverlayAlive(int pid){
    if(::kill(pid,0)&&errno!=EPERM)return false;
    // Do not accept a live unrelated process after PID reuse.
    std::ifstream in("/proc/"+std::to_string(pid)+"/comm");std::string name;
    return std::getline(in,name)&&name=="cfm_overlay";
}
Json GameInventory(){
    Json result={{"proc_readable",false},{"scan_complete",false},{"games",Json::array()}};
    DIR* dir=::opendir("/proc");
    if(!dir){result["system_error"]=errno;return result;}
    result["proc_readable"]=true;
    unsigned scanned=0,denied=0;bool complete=true;
    while(auto* entry=::readdir(dir)){
        const std::string name=entry->d_name;
        if(name.empty()||name.size()>10||name.find_first_not_of("0123456789")!=std::string::npos)continue;
        if(++scanned>32768){complete=false;break;}
        // Only the exact game main process is retained; never dump a general
        // process list, argv, map addresses or unrelated application names.
        errno=0;std::ifstream command("/proc/"+name+"/cmdline",std::ios::binary);
        if(!command&&(errno==EACCES||errno==EPERM))++denied;
        char first[128]{};command.getline(first,sizeof(first),'\0');
        if(!command||std::string(first)!="com.tencent.tmgp.cf")continue;
        std::uint64_t number=0;
        for(const char c:name)number=number*10+static_cast<unsigned>(c-'0');
        if(!number||number>2147483647)continue;
        const int pid=static_cast<int>(number);
        auto identity=cfm::ProcessIdentityGate::Capture(pid);
        Json game={{"pid",pid},{"identity_verified",bool(identity)}};
        bool il2cpp=false,unity=false;unsigned lines=0;
        errno=0;std::ifstream maps("/proc/"+name+"/maps");
        game["maps_readable"]=bool(maps);if(!maps)game["maps_error"]=errno;
        std::string line;bool bounded=true;
        while(std::getline(maps,line)){
            if(++lines>32768||line.size()>16384){bounded=false;break;}
            if(line.find("/libil2cpp.so")!=std::string::npos)il2cpp=true;
            if(line.find("/libunity.so")!=std::string::npos)unity=true;
        }
        game["maps_scan_complete"]=bounded&&maps.eof();
        game["il2cpp_mapped"]=il2cpp;game["unity_mapped"]=unity;
        game["identity_stable"]=identity&&identity->Check();
        result["games"].push_back(std::move(game));
        if(result["games"].size()>=4){complete=false;break;}
    }
    ::closedir(dir);result["scan_complete"]=complete;result["cmdline_permission_denied"]=denied;return result;
}
}
int main(int argc,char** argv){
    CollectorOptions options;
    if(!ParseCollectorOptions(argc,argv,options)){
        std::cerr<<"参数：--seconds 1..300（默认 20 秒），或 --help；不要输入敏感信息\n";return 1;
    }
    if(options.help){
        std::cout<<"HUANMIE-CFM status-only diagnostics "<<Revision
            <<"\nUsage: cfm_diagnostics [--seconds 1..300] (default 20)\n"
            <<"No credentials, screenshot, game memory or input.\n";
        return 0;
    }
    if(::geteuid()!=0){std::cerr<<"请在 MT 管理器中使用 Root 执行诊断脚本\n";return 1;}
    const std::string directory=cfm::kAppDirectory;
    const int lock=::open((directory+"/diagnostics.lock").c_str(),O_WRONLY|O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);
    struct stat lock_stat{};
    if(lock<0||::fstat(lock,&lock_stat)||!S_ISREG(lock_stat.st_mode)||::flock(lock,LOCK_EX|LOCK_NB)){
        if(lock>=0)::close(lock);
        std::cerr<<"诊断已在运行，或项目目录不可用；请先启动项目，不要同时运行两个采集器\n";return 1;
    }
    std::signal(SIGINT,Interrupt);std::signal(SIGTERM,Interrupt);std::signal(SIGHUP,Interrupt);
    std::cout<<"[诊断版本] "<<Revision<<"\n"
        <<"请保持本项目和游戏运行，采样约 "<<options.seconds<<" 秒；启动后切回游戏复现，保持采集进程运行。\n"
        <<"不会启动/退出项目，不会操作游戏或自动点击器。\n"
        <<"不截图，不读取配置、日志、游戏内存或网络包。\n"
        <<"不会覆盖成品程序；诊断器版本与正在运行的项目版本分别记录。\n"<<std::flush;
    const auto surface=ReadStatusFile(directory+"/surface_status.json");
    Json report={{"schema",3},{"collector_revision",Revision},{"device",Device()},{"game_version",GameVersion()},
        {"requested_seconds",options.seconds},{"collection_complete",false},
        {"started_ms",Now()},{"game_before",GameInventory()},
        {"surface_last_saved",SurfaceStatus(surface.value)},{"samples",Json::array()},
        {"observations",Json::array()}};
    Json counts=Json::object(),aim_counts=Json::object(),event_counts=Json::object(),previous=nullptr;
    std::string last_code,last_revision;
    std::uint64_t previous_pid=0,previous_stamp=0;unsigned fresh=0,unique=0;
    const auto capture_start=std::chrono::steady_clock::now();
    for(unsigned i=0;i<options.seconds&&!interrupted;++i){
        const auto file=ReadStatusFile(directory+"/runtime_status.json");
        auto sample=Capture(file.value,Now(),OverlayAlive);
        sample["status_file"]={{"result",file.result},{"system_error",file.system_error}};
        const auto assessment=Assessment(sample);sample["assessment"]=assessment;
        const auto code=assessment["code"].get<std::string>();
        counts[code]=counts.value(code,0u)+1;
        const auto aim= AimAssessment(sample);sample["aim_assessment"]=aim;
        const auto aim_code=aim["code"].get<std::string>();aim_counts[aim_code]=aim_counts.value(aim_code,0u)+1;
        for(const auto& event:Transitions(previous,sample)){
            const auto name=event.get<std::string>();event_counts[name]=event_counts.value(name,0u)+1;
            report["observations"].push_back({{"sample_index",i},{"collected_ms",sample["collected_ms"]},{"event",name}});
        }
        previous=sample;
        if(sample["fresh"]==true){
            ++fresh;std::uint64_t pid=0,stamp=0;
            Unsigned(file.value,"overlay_pid",pid);Unsigned(file.value,"timestamp_ms",stamp);
            const bool distinct=pid!=previous_pid||stamp!=previous_stamp;
            sample["new_status"]=distinct;if(distinct)++unique;
            previous_pid=pid;previous_stamp=stamp;
            const auto& status=Object(sample,"status");
            // Revision is printed only from the allowlisted, fresh status.
            if(status.contains("reader_revision")&&status["reader_revision"].is_string()){
                auto version=status["reader_revision"].get<std::string>();
                for(char& c:version)if(static_cast<unsigned char>(c)<32||static_cast<unsigned char>(c)>126)c='?';
                if(version!=last_revision){std::cout<<"[项目运行版本] "<<version<<'\n';last_revision=version;}
            }
        }
        if(code!=last_code){std::cout<<'['<<code<<"] "<<assessment["message"].get<std::string>()<<'\n'<<std::flush;last_code=code;}
        report["samples"].push_back(std::move(sample));
        report["fresh_samples"]=fresh;report["unique_fresh_statuses"]=unique;
        report["assessment_counts"]=counts;report["aim_assessment_counts"]=aim_counts;
        report["observation_counts"]=event_counts;report["last_checkpoint_ms"]=Now();
        // Bound write amplification for the 180/300-second captures.
        if(i==0||(i+1)%10==0){
            int error=0;if(!WriteDiagnosticFile(Output,report,error)){
                std::cerr<<"[保存失败] errno="<<error<<"，本次报告可能不完整\n";return 3;
            }
        }
        if((i+1)%10==0)std::cout<<"[进度] "<<i+1<<'/'<<options.seconds<<'\n'<<std::flush;
        if(i+1<options.seconds)std::this_thread::sleep_until(capture_start+std::chrono::seconds(i+1));
    }
    report["finished_ms"]=Now();report["game_after"]=GameInventory();report["interrupted"]=interrupted!=0;
    report["collection_complete"]=report["samples"].size()==options.seconds;
    int error=0;if(!WriteDiagnosticFile(Output,report,error)){
        std::cerr<<"[保存失败] errno="<<error<<"，本次报告可能不完整\n";return 3;
    }
    ::close(lock);
    std::cout<<"[诊断完成] 有效样本 "<<fresh<<'/'<<report["samples"].size()<<"，独立状态 "<<unique<<"\n"
        <<"请发送此文件："<<Output<<"\n";
    if(!fresh)std::cout<<"没有采到本项目当前运行状态；不能把旧报告当成局内有效数据。\n";
    return fresh?0:2;
}
