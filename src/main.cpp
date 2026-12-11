#include "cfm/core.hpp"
#include "cfm/smoke.hpp"
#include "cfm/ballistic.hpp"
#include "cfm/trigger.hpp"
#include "cfm/tracking.hpp"
#include "cfm/touch.hpp"
#include "cfm/focus.hpp"
#include "cfm/selected_driver.hpp"
#include "cfm/paradise_native.hpp"
#include "cfm/live_reader.hpp"
#include "cfm/udp_live.hpp"
#include "cfm/physx_reader.hpp"
#include "cfm/input.hpp"
#include "cfm/platform.hpp"
#include "cfm/reader.hpp"
#include "cfm/ui.hpp"
#include "cfm/config.hpp"
#include "cfm/launcher.hpp"
#include "cfm/process_identity.hpp"
#include "cfm/session_retry.hpp"
#include "cfm/binding_status.hpp"
#include "runtime_diagnostics.hpp"
#include "live_sampler.hpp"
#include "diagnostic_io.hpp"
#include "json.hpp"
#include "ui/ui_theme.h"
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cerrno>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <condition_variable>
#include <dirent.h>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
volatile std::sig_atomic_t running=1;
void OnSignal(int) { running=0; }
std::uint64_t Now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
// Independent of the launcher's terminal, and deliberately excludes all
// overlay status data. A reader must check overlay_pid and timestamp_ms.
bool WriteJsonFile(const std::string& path,const nlohmann::json& status) {
    const std::string temporary=path+".tmp."+std::to_string(::getpid());
    const int fd=::open(temporary.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0)return false;
    const auto text=status.dump()+"\n";
    std::size_t offset=0;
    while(offset<text.size()){
        const auto n=::write(fd,text.data()+offset,text.size()-offset);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)break;
        offset+=static_cast<std::size_t>(n);
    }
    const bool closed=::close(fd)==0;
    if(offset==text.size()&&closed&&::rename(temporary.c_str(),path.c_str())==0)return true;
    ::unlink(temporary.c_str());return false;
}
bool WriteRuntimeStatus(const nlohmann::json& status) {
    return WriteJsonFile(std::string(cfm::kAppDirectory)+"/runtime_status.json",status);
}
constexpr const char* kRevision="20261026-tracking-activation-r28";
// Rendering may run at 120/144/165/240 FPS, but a complete Unity scene and
// bone walk must not run at the render cadence.  Sampling it at the display
// rate makes the /proc reader compete with the game and is the main source of
// short read gaps that appear as a blinking overlay.  Keep the expensive
// scene/pose/UDP sampler independently capped at 60 FPS; the renderer can
// present the last verified frame in between samples.
constexpr int kAutomaticRenderFpsCap=240;
int AutomaticRenderFps(int device_fps){
    return std::clamp(std::min(device_fps,kAutomaticRenderFpsCap),30,kAutomaticRenderFpsCap);
}
std::string Property(const char* key){char value[PROP_VALUE_MAX]{};__system_property_get(key,value);return value;}
nlohmann::json DeviceSummary(){
    return {{"model",Property("ro.product.model")},{"manufacturer",Property("ro.product.manufacturer")},
        {"android",Property("ro.build.version.release")},{"sdk",Property("ro.build.version.sdk")},
        {"build",Property("ro.build.display.id")},{"abi",Property("ro.product.cpu.abi")},
        {"page_size",::sysconf(_SC_PAGESIZE)}};
}
struct Options : cfm::AppConfig {
    enum class Mode { Unset, Demo, Live, Inspect } mode=Mode::Unset;
    enum class DriverKind { Paradise } driver_kind=DriverKind::Paradise;
    int pid=0; double seconds=0;
    bool menu=false;
};
void Usage() {
    std::cout<<"HUANMIE-CFM | CF 1.0.580.880 ARM64\n"
        "  cfm_overlay (interactive card login; automatically finds the game)\n"
        "  cfm_overlay --demo [--seconds 10]\n"
        "  cfm_overlay --surface-check (transparent graphics check; no driver)\n"
        "  cfm_overlay --collect-diagnostics (20-second own-status capture; no game input)\n"
        "  cfm_overlay --live --pid PID [--aim off|head|chest|abdomen|nearest]\n"
        "  cfm_overlay --inspect --pid PID [--seconds 10]\n"
        "  --fps N (30..240, or 0 for automatic device rate: 120/144/165/240 when supported; omitted restores saved setting)\n"
        "  --radius PX --max-distance N --speed N --sensitivity N --multiplier N\n"
        "  --faction defender|infiltrator (绘制阵营；固定选择，不随局内阵营切换)\n"
        "  --trigger always|fire|scope|scope-or-fire --priority crosshair|distance\n"
        "  --no-skeleton --no-boxes --no-top-lines --no-health --no-armor\n"
        "  --no-names --no-distances --no-count --free-for-all --menu --show-radius --cover-check --smoke-check\n"
        "  --ballistic-aim (verified instantaneous-fire recoil direction; no random spread prediction)\n"
        "  --curve-aim (smooth varied approach for gyro aim only)\n"
        "  Volume up: open menu; volume down: close menu.\n"
        "Live always uses the selected driver's module/read interface.\n"
        "Inspect uses read-only /proc/PID/mem and never outputs gyro.\n"
        "Demo has synthetic figures and never communicates with a driver.\n"
        "Stop the drawing child with SIGINT/SIGTERM. Defaults: aim off; menu open pauses aim.\n";
}
bool Parse(int argc,char** argv,Options& out) {
    try {
        bool aim_profile_override=false;
        auto number=[&](int& i) { if (++i>=argc) throw std::invalid_argument("missing value");
            std::size_t n=0; const double d=std::stod(argv[i],&n);
            if (n!=std::strlen(argv[i]) || !std::isfinite(d)) throw std::invalid_argument("invalid number");
            return d; };
        for (int i=1;i<argc;++i) {
            const std::string arg=argv[i];
            if (arg=="--demo" || arg=="--live" || arg=="--inspect") {
                if (out.mode!=Options::Mode::Unset) throw std::invalid_argument("choose one mode");
                out.mode=arg=="--demo"?Options::Mode::Demo:arg=="--live"?Options::Mode::Live:Options::Mode::Inspect;
            } else if (arg=="--pid") { const auto n=number(i);
                if (n<1 || n>2147483647 || n!=std::floor(n)) throw std::invalid_argument("invalid pid");
                out.pid=static_cast<int>(n);
            } else if (arg=="--seconds") out.seconds=number(i);
            else if (arg=="--fps" || arg=="--frame-rate") {
                const auto n=number(i);
                if ((n!=0 && (n<30 || n>240)) || n!=std::floor(n))
                    throw std::invalid_argument("fps must be 0 (automatic) or an integer from 30 to 240");
                out.frame_rate=static_cast<int>(n);
            }
            else if (arg=="--radius") {out.aim.radius_pixels=static_cast<float>(number(i));aim_profile_override=true;}
            else if (arg=="--max-distance") {out.aim.max_distance=static_cast<float>(number(i));aim_profile_override=true;}
            else if (arg=="--speed") {out.aim.gyro.aim_speed=static_cast<float>(number(i));aim_profile_override=true;}
            else if (arg=="--sensitivity") { const auto n=number(i);
                if (n<1 || n>10000 || n!=std::floor(n)) throw std::invalid_argument("invalid sensitivity");
                out.aim.gyro.sensitivity=static_cast<int>(n);aim_profile_override=true;
            } else if (arg=="--multiplier") {out.aim.gyro.multiplier=static_cast<float>(number(i));aim_profile_override=true;}
            else if (arg=="--show-radius") out.aim.show_radius=true;
            else if (arg=="--cover-check") {out.aim.cover_check=true;aim_profile_override=true;}
            else if (arg=="--smoke-check") {out.aim.smoke_check=true;aim_profile_override=true;}
            else if (arg=="--ballistic-aim") {out.aim.ballistic_aim=true;aim_profile_override=true;}
            else if (arg=="--curve-aim") {out.aim.curve_aim=true;aim_profile_override=true;}
            else if (arg=="--aim") {
                if (++i>=argc) throw std::invalid_argument("missing aim part");
                const std::string part=argv[i];
                if (part!="off" && part!="head" && part!="chest" && part!="abdomen" && part!="nearest")
                    throw std::invalid_argument("aim must be off/head/chest/abdomen/nearest");
                out.aim.enabled=part!="off";
                out.aim.part=part=="nearest"?cfm::AimPart::Nearest:part=="abdomen"?cfm::AimPart::Abdomen:
                    part=="chest"?cfm::AimPart::Chest:cfm::AimPart::Head;
                aim_profile_override=true;
            } else if (arg=="--trigger") {
                if (++i>=argc) throw std::invalid_argument("missing aim trigger");
                const std::string trigger=argv[i];
                if (trigger=="always") out.aim.trigger=cfm::AimTrigger::Always;
                else if (trigger=="fire") out.aim.trigger=cfm::AimTrigger::Fire;
                else if (trigger=="scope") out.aim.trigger=cfm::AimTrigger::Scope;
                else if (trigger=="scope-or-fire") out.aim.trigger=cfm::AimTrigger::ScopeOrFire;
                else throw std::invalid_argument("trigger must be always/fire/scope/scope-or-fire");
                aim_profile_override=true;
            } else if (arg=="--priority") {
                if (++i>=argc) throw std::invalid_argument("missing aim priority");
                const std::string priority=argv[i];
                if (priority=="crosshair") out.aim.priority=cfm::AimPriority::Crosshair;
                else if (priority=="distance") out.aim.priority=cfm::AimPriority::Distance;
                else throw std::invalid_argument("priority must be crosshair/distance");
                aim_profile_override=true;
            } else if (arg=="--no-skeleton") out.draw.skeleton=false;
            else if (arg=="--no-boxes") out.draw.boxes=false;
            else if (arg=="--no-top-lines") out.draw.top_lines=false;
            else if (arg=="--no-health") out.draw.health=false;
            else if (arg=="--no-armor") out.draw.armor=false;
            else if (arg=="--no-names") out.draw.names=false;
            else if (arg=="--no-distances") out.draw.distances=false;
            else if (arg=="--no-count") out.draw.enemy_count=false;
            else if (arg=="--free-for-all") out.draw.free_for_all=true;
            else if (arg=="--faction") {
                if (++i>=argc) throw std::invalid_argument("missing faction");
                const std::string faction=argv[i];
                if (faction=="defender") out.draw.faction=cfm::FactionSelection::Defender;
                else if (faction=="infiltrator") out.draw.faction=cfm::FactionSelection::Infiltrator;
                else throw std::invalid_argument("faction must be defender/infiltrator");
            }
            else if (arg=="--menu") out.menu=true;
            else throw std::invalid_argument("unknown option: "+arg);
        }
        if (out.mode==Options::Mode::Unset) out.mode=Options::Mode::Live;
        if (aim_profile_override) {
            out.aim.InitializeWeaponProfiles();
            auto& profile=out.aim.EditWeaponProfile(cfm::AimWeaponProfile::Main);
            profile.part=out.aim.part;profile.trigger=out.aim.trigger;profile.priority=out.aim.priority;
            profile.cover_check=out.aim.cover_check;profile.smoke_check=out.aim.smoke_check;
            profile.ballistic_aim=out.aim.ballistic_aim;profile.radius_pixels=out.aim.radius_pixels;
            profile.curve_aim=out.aim.curve_aim;
            profile.max_distance=out.aim.max_distance;profile.max_frame_age_ms=out.aim.max_frame_age_ms;
            profile.gyro=out.aim.gyro;
        }
        if (out.mode!=Options::Mode::Live) out.aim.enabled=false;
        if (out.mode==Options::Mode::Demo) out.aim.cover_check=false;
        if (out.seconds<0 || out.aim.radius_pixels<=0 || out.aim.radius_pixels>10000 ||
            out.aim.max_distance<=0 || out.aim.max_distance>100000 || out.aim.gyro.aim_speed<=0 ||
            out.aim.gyro.aim_speed>1000 || out.aim.gyro.multiplier<0 || out.aim.gyro.multiplier>10)
            throw std::invalid_argument("option out of range");
        return true;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return false; }
}

cfm::SelectedDriverKind ToSelectedDriverKind(Options::DriverKind kind) {
    (void)kind;
    return cfm::SelectedDriverKind::Paradise;
}

const char* DriverName(Options::DriverKind kind) {
    return cfm::SelectedDriverName(ToSelectedDriverKind(kind));
}

bool IsArm64Elf(const std::array<unsigned char,64>& header) {
    return header[0]==0x7f && header[1]=='E' && header[2]=='L' && header[3]=='F' &&
           header[4]==2 && header[5]==1 && header[18]==183 && header[19]==0;
}

// Some Paradise builds expose a working read ioctl but return zero from the
// module-name ioctl while the target is in its launcher/scene transition.  A
// root process can obtain the same load address from the target's maps; using
// it as a read-only fallback avoids treating that transient lookup quirk as a
// missing driver.  The ELF probe below still gates the address before it is
// published to the reader.
std::uint64_t ProcModuleBase(int pid,const char* name) {
    if(pid<=0||!name||!*name)return 0;
    std::ifstream maps("/proc/"+std::to_string(pid)+"/maps");
    std::string line;
    while(std::getline(maps,line)) {
        std::istringstream row(line);
        std::string range,permissions,offset;
        if(!(row>>range>>permissions>>offset))continue;
        const auto slash=line.find_last_of('/');
        if(slash==std::string::npos||line.compare(slash+1,std::strlen(name),name)!=0)continue;
        if(slash+1+std::strlen(name)<line.size()&&line[slash+1+std::strlen(name)]!=' '&&line[slash+1+std::strlen(name)]!='\n')continue;
        try {
            if(std::stoull(offset,nullptr,16)!=0)continue;
            return std::stoull(range.substr(0,range.find('-')),nullptr,16);
        } catch(...) { return 0; }
    }
    return 0;
}

bool VerifySelectedDriverMemory(cfm::SelectedDriver& driver, std::uint64_t& base,
                                std::string& error,cfm::BindingStatus* binding=nullptr,
                                int pid=0) {
    if(binding)binding->stage=cfm::BindingStage::Module;
    base=driver.module_base("libil2cpp.so");
    if(!base) {
        const auto mapped=ProcModuleBase(pid,"libil2cpp.so");
        if(mapped) {
            base=mapped;
            std::cerr<<"driver_module_fallback=maps base=0x"<<std::hex<<base<<std::dec<<'\n';
        } else {
            error="所选驱动无法获取 libil2cpp.so 模块地址："+driver.error();
            return false;
        }
    }
    std::array<unsigned char,64> header{};
    if(binding)binding->stage=cfm::BindingStage::MemoryRead;
    if(!driver.read(base,header.data(),header.size())) {
        error="所选驱动无法读取 libil2cpp.so："+driver.error();
        return false;
    }
    if(binding)binding->stage=cfm::BindingStage::Elf;
    if(!IsArm64Elf(header)) {
        error="所选驱动读取的 libil2cpp.so 不是 ARM64 ELF";
        return false;
    }
    return true;
}

enum class DriverProbeStage : std::uint8_t { Attach=1, Module=2, Read=3, Elf=4, Ready=5 };
struct DriverProbeResult {
    std::uint8_t stage=0;
    std::uint64_t base=0;
    char detail[192]{};
};

bool ProbeSelectedDriver(Options::DriverKind kind, int pid, std::string& error) {
    int report[2]{-1,-1};
    if(pid<=0 || ::pipe2(report,O_CLOEXEC)!=0) {
        error="无法创建驱动预检";
        return false;
    }
    const pid_t child=::fork();
    if(child<0) {
        ::close(report[0]);::close(report[1]);error="无法创建驱动预检进程";
        return false;
    }
    if(child==0) {
        ::close(report[0]);
        DriverProbeResult result{};
        try {
            cfm::SelectedDriver driver(ToSelectedDriverKind(kind),cfm::MakeNativeParadiseFactory());
            if(!driver.attach(pid)) {
                result.stage=static_cast<std::uint8_t>(DriverProbeStage::Attach);
                std::snprintf(result.detail,sizeof(result.detail),"%s",driver.error().c_str());
            }
            else {
                std::uint64_t base=0;std::string ignored;
                if(!VerifySelectedDriverMemory(driver,base,ignored,nullptr,pid)) {
                    result.base=base;
                    std::snprintf(result.detail,sizeof(result.detail),"%s",ignored.c_str());
                    result.stage=base==0?static_cast<std::uint8_t>(DriverProbeStage::Module):
                                 static_cast<std::uint8_t>(DriverProbeStage::Read);
                    std::array<unsigned char,64> header{};
                    if(base && driver.read(base,header.data(),header.size()) && !IsArm64Elf(header))
                        result.stage=static_cast<std::uint8_t>(DriverProbeStage::Elf);
                } else {result.base=base;result.stage=static_cast<std::uint8_t>(DriverProbeStage::Ready);}
            }
        } catch(...) { result.stage=static_cast<std::uint8_t>(DriverProbeStage::Attach); }
        (void)::write(report[1],&result,sizeof(result));
        ::close(report[1]);
        _exit(result.stage==static_cast<std::uint8_t>(DriverProbeStage::Ready)?0:1);
    }
    ::close(report[1]);
    DriverProbeResult result{};
    const ssize_t count=::read(report[0],&result,sizeof(result));
    ::close(report[0]);
    int status=0;pid_t waited=0;
    do { waited=::waitpid(child,&status,0); } while(waited<0 && errno==EINTR);
    if(count!=static_cast<ssize_t>(sizeof(result)) || waited!=child || !WIFEXITED(status) ||
       result.stage!=static_cast<std::uint8_t>(DriverProbeStage::Ready)) {
        const char* reason="连接失败";
        if(result.stage==static_cast<std::uint8_t>(DriverProbeStage::Module))reason="无法获取 libil2cpp.so 模块地址";
        else if(result.stage==static_cast<std::uint8_t>(DriverProbeStage::Read))reason="无法读取 libil2cpp.so";
        else if(result.stage==static_cast<std::uint8_t>(DriverProbeStage::Elf))reason="读取结果不是 ARM64 ELF";
        error=std::string(DriverName(kind))+" 驱动预检失败："+reason;
        if(result.detail[0])error+="（"+std::string(result.detail)+"）";
        return false;
    }
    return true;
}

bool ChooseDriver(Options& options, int probe_pid) {
    std::cout<<"\n已对接的驱动：\n"
             <<"  1  天堂驱动\n";
    std::string choice;
    for(;;) {
        std::cout<<"请选择驱动序号："<<std::flush;
        if(!std::getline(std::cin,choice))return false;
        if(choice=="1")break;
        std::cout<<"请输入 1\n";
    }
    options.driver_kind=Options::DriverKind::Paradise;
    // A freshly launched game may not have loaded libil2cpp.so yet.  The
    // Paradise transport can already be installed in that state, so do not
    // make a one-shot module lookup prevent the overlay from starting.  The
    // live session below retries binding whenever the module appears.
    std::string error;
    if(!ProbeSelectedDriver(options.driver_kind,probe_pid,error)) {
        std::cerr<<error<<"。天堂驱动已选中，启动后会自动重试游戏模块绑定\n";
    } else {
        std::cout<<"[驱动] 已选择 "<<DriverName(options.driver_kind)
                 <<"，模块与读取预检通过\n";
    }
    return true;
}

struct Graphics {
    cfm::platform::Surface native;
    EGLDisplay display=EGL_NO_DISPLAY;
    EGLSurface surface=EGL_NO_SURFACE;
    EGLContext context=EGL_NO_CONTEXT;
    bool backend=false;
    cfm::TextureInfo brand{};
    int width=0,height=0,rotation=0;
    std::string error;
    ~Graphics() { close(); }
    void close() {
        if (brand.DS) cfm::DestroyBrandTexture(brand);
        if (backend) { ImGui_ImplOpenGL3_Shutdown(); backend=false; }
        if (display!=EGL_NO_DISPLAY) {
            eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
            if (surface!=EGL_NO_SURFACE) eglDestroySurface(display,surface);
            if (context!=EGL_NO_CONTEXT) eglDestroyContext(display,context);
            eglTerminate(display);
        }
        display=EGL_NO_DISPLAY; surface=EGL_NO_SURFACE; context=EGL_NO_CONTEXT;
        cfm::platform::destroy_surface(native);
    }
    bool open() {
        close();error.clear();
        if (!cfm::platform::create_surface(native)) return failed("native_surface",cfm::platform::surface_error());
        width=native.width; height=native.height; rotation=native.rotation;
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if(display==EGL_NO_DISPLAY)return egl_failed("eglGetDisplay");
        if(!eglInitialize(display,nullptr,nullptr))return egl_failed("eglInitialize");
        if(!eglBindAPI(EGL_OPENGL_ES_API))return egl_failed("eglBindAPI");
        const EGLint attributes[]={EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,
            EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_NONE};
        EGLConfig config{}; EGLint count=0,format=0;
        if(!eglChooseConfig(display,attributes,&config,1,&count))return egl_failed("eglChooseConfig");
        if(count!=1)return failed("eglChooseConfig","no RGBA8 / OpenGL ES 3 window configuration");
        if(!eglGetConfigAttrib(display,config,EGL_NATIVE_VISUAL_ID,&format))return egl_failed("eglGetConfigAttrib");
        const int geometry=ANativeWindow_setBuffersGeometry(native.window,0,0,format);
        if(geometry!=0)return failed("buffer_geometry","status="+std::to_string(geometry));
        const EGLint context_attributes[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        context=eglCreateContext(display,config,EGL_NO_CONTEXT,context_attributes);
        if(context==EGL_NO_CONTEXT)return egl_failed("eglCreateContext");
        surface=eglCreateWindowSurface(display,config,native.window,nullptr);
        if(surface==EGL_NO_SURFACE)return egl_failed("eglCreateWindowSurface");
        if(!eglMakeCurrent(display,surface,surface,context))return egl_failed("eglMakeCurrent");
        // Frame pacing is handled by the main loop. Swap interval 1 would
        // hard-cap the overlay at the panel's current refresh rate and make
        // --fps 120/165/240 ineffective on high-refresh devices.
        if(!eglSwapInterval(display,0)){
            const auto code=eglGetError();
            std::cerr<<"[绘制] swap interval 0 unavailable; using driver pacing (EGL "<<code<<")\n";
        }
        backend=ImGui_ImplOpenGL3_Init("#version 300 es");
        if (backend) brand=cfm::LoadBrandTexture();
        return backend||failed("imgui_backend","OpenGL ES 3 renderer initialization failed");
    }
    bool failed(const std::string& stage,const std::string& detail){error="stage="+stage+" detail="+detail;return false;}
    bool egl_failed(const char* stage){
        const auto code=eglGetError();std::ostringstream detail;
        if(code==EGL_SUCCESS)detail<<"operation failed without an EGL error flag";
        else detail<<"EGL error=0x"<<std::hex<<code;
        return failed(stage,detail.str());
    }
    bool present(){return eglSwapBuffers(display,surface)==EGL_TRUE||egl_failed("eglSwapBuffers");}
    bool refresh() {
        if (!cfm::platform::poll_surface(native)) return failed("surface_poll","surface no longer valid");
        if (native.width!=width || native.height!=height || native.rotation!=rotation) return open();
        return true;
    }
    bool render() {
        glViewport(0,0,width,height); glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT);
        ImGui::Render(); ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        return present();
    }
};

void ReportSurface(const Graphics& graphics,bool ok,const char* source="overlay"){
    nlohmann::json report={{"schema",1},{"revision",kRevision},{"timestamp_ms",Now()},
        {"pid",::getpid()},{"source",source},{"device",DeviceSummary()},{"ok",ok},{"error",graphics.error},
        {"bridge",cfm::platform::surface_description()},{"width",graphics.width},{"height",graphics.height},
        {"rotation",graphics.rotation}};
    if(ok){
        const auto gltext=[](GLenum key){const auto* p=glGetString(key);return p?reinterpret_cast<const char*>(p):"";};
        report["gl"]={{"vendor",gltext(GL_VENDOR)},{"renderer",gltext(GL_RENDERER)},{"version",gltext(GL_VERSION)}};
    }
    std::error_code ec;std::filesystem::create_directories(cfm::kAppDirectory,ec);
    WriteJsonFile(std::string(cfm::kAppDirectory)+"/surface_status.json",report);
    const char* share="/sdcard/HUANMIE-CFM-surface-diagnostic.json";
    const bool saved=WriteJsonFile(share,report);
    std::cout<<"[绘制环境] "<<cfm::platform::surface_description()<<'\n';
    if(!ok){
        std::cerr<<"[绘制初始化失败] "<<graphics.error<<'\n';
        if(saved)std::cerr<<"[诊断文件] "<<share<<"（不包含敏感信息）\n";
    }
}
int SurfaceCheck(){
    std::cout<<"[窗口检查] "<<kRevision<<"；只创建透明绘制层，不连接驱动、不读取游戏、不注入触摸\n"<<std::flush;
    IMGUI_CHECKVERSION();ImGui::CreateContext();ImGui::GetIO().IniFilename=nullptr;ImGui::GetIO().LogFilename=nullptr;
    Graphics graphics;bool ok=graphics.open();
    if(ok){
        glViewport(0,0,graphics.width,graphics.height);glClearColor(0,0,0,0);
        for(int i=0;i<120&&ok;++i){glClear(GL_COLOR_BUFFER_BIT);ok=graphics.present();if(ok)std::this_thread::sleep_for(std::chrono::milliseconds(16));}
    }
    ReportSurface(graphics,ok,"surface-check");graphics.close();ImGui::DestroyContext();
    std::cout<<(ok?"[窗口检查通过] 创建、EGL 提交与释放完成\n":"[窗口检查失败] 请提供 surface-diagnostic.json\n")<<std::flush;
    return ok?0:3;
}
nlohmann::json ReadOwnStatus(const char* name){
    const std::string path=std::string(cfm::kAppDirectory)+"/"+name;
    return cfm::diagnostics::ReadStatusFile(path).value;
}
int CollectDiagnostics(){
    const char* path="/sdcard/HUANMIE-CFM-diagnostics.json";
    nlohmann::json report={{"schema",1},{"collector_revision",kRevision},{"device",DeviceSummary()},
        {"started_ms",Now()},{"surface",cfm::diagnostics::SurfaceStatus(ReadOwnStatus("surface_status.json"))},
        {"samples",nlohmann::json::array()}};
    std::cout<<"[运行诊断] 请保持项目与游戏运行，采集 20 秒；不读取敏感信息、不操作游戏\n"<<std::flush;
    int fresh=0,unique=0;std::uint64_t previous_pid=0,previous_stamp=0;
    for(int i=0;i<20;++i){
        const auto state=ReadOwnStatus("runtime_status.json");const auto now=Now();
        auto sample=cfm::diagnostics::Capture(state,now,[](int pid){return ::kill(pid,0)==0||errno==EPERM;});
        sample["assessment"]=cfm::diagnostics::Assessment(sample);
        if(sample["fresh"].get<bool>()){
            ++fresh;std::uint64_t pid=0,stamp=0;
            cfm::diagnostics::Unsigned(state,"overlay_pid",pid);cfm::diagnostics::Unsigned(state,"timestamp_ms",stamp);
            const bool distinct=pid!=previous_pid||stamp!=previous_stamp;
            sample["new_status"]=distinct;if(distinct)++unique;
            previous_pid=pid;previous_stamp=stamp;
        }
        report["samples"].push_back(std::move(sample));report["fresh_samples"]=fresh;
        report["unique_fresh_statuses"]=unique;report["finished_ms"]=Now();
        if(!WriteJsonFile(path,report)){std::cerr<<"[采样失败] 无法写入 "<<path<<'\n';return 3;}
        if(i<19)std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    std::cout<<"[采样完成] "<<path<<"；当前进程有效样本="<<fresh<<"/20，独立状态="<<unique<<"\n";
    if(!fresh)std::cout<<"没有新鲜的项目运行数据；请启动本项目并进入对局后重新采样\n";
    return fresh?0:2;
}

struct ProcReader {
    int fd=-1;
    ~ProcReader() { close(); }
    void close() { if (fd>=0) ::close(fd); fd=-1; }
    static std::uint64_t module(int pid,const char* name) {
        const std::string path="/proc/"+std::to_string(pid);
        std::ifstream maps(path+"/maps"); std::string line;
        std::uint64_t base=0;
        while (std::getline(maps,line)) {
            std::istringstream row(line); std::string range,permissions,offset;
            if (!(row>>range>>permissions>>offset) || line.find(std::string("/")+name)==std::string::npos) continue;
            if (std::stoull(offset,nullptr,16)==0) { base=std::stoull(range.substr(0,range.find('-')),nullptr,16); break; }
        }
        return base;
    }
    std::uint64_t open(int pid) {
        close();
        const auto base=module(pid,"libil2cpp.so");
        if (base) fd=::open(("/proc/"+std::to_string(pid)+"/mem").c_str(),O_RDONLY|O_CLOEXEC);
        return fd>=0?base:0;
    }
    bool read(std::uint64_t address,void* output,std::size_t count) {
        if (fd<0 || address>static_cast<std::uint64_t>(INT64_MAX) || count>16*1024*1024) return false;
        const auto n=pread(fd,output,count,static_cast<off_t>(address));
        if (n!=static_cast<ssize_t>(count)) { std::memset(output,0,count); return false; }
        return true;
    }
};




}

namespace {
int GamePid();
int RunOverlay(Options options,cfm::ReadyPipe& ready) {
    options.tracking.enabled=false; // A new launch never restores an active register writer.
    options.trigger.enabled=false; // Explicit opt-in on every launch, even with a saved profile.
    const bool auto_fps=options.frame_rate==0;
    const int device_fps=cfm::platform::maximum_frame_rate();
    int target_fps=auto_fps?AutomaticRenderFps(device_fps):options.frame_rate;
    std::cout<<"target_fps="<<target_fps<<" source="<<(auto_fps?"auto-balanced":"config/argument")<<'\n'<<std::flush;
    std::signal(SIGINT,OnSignal); std::signal(SIGTERM,OnSignal);
    cfm::SelectedDriver driver(ToSelectedDriverKind(options.driver_kind),cfm::MakeNativeParadiseFactory());
    cfm::BulletTrackingRuntime tracking_runtime(driver);
    ProcReader proc;
    std::unique_ptr<cfm::GameReader> reader;
    std::shared_ptr<cfm::udp::LiveSource> udp_source;
    std::unique_ptr<cfm::CoverSampler> cover_sampler;
    cfm::MemoryRead memory;
    std::shared_ptr<cfm::ProcessIdentityGate> process_identity;
    std::uint64_t unity_base=0,il2cpp_base=0;
    cfm::CameraResolver camera;
    cfm::BindingStatus binding;
    cfm::CoordinateMode provider_coordinate_mode=options.coordinate_mode;
    std::unique_ptr<cfm::AimController> control;
    std::uint64_t gyro_packets=0,gyro_stops=0,gyro_write_failures=0;
    bool have_action_log=false,logged_aim_enabled=false;
    std::optional<bool> logged_fire,logged_scope;
    std::optional<cfm::WeaponType> logged_weapon;
    std::optional<std::uint64_t> logged_pulse;
    cfm::AimTrigger logged_trigger=options.aim.trigger;
    float gyro_x=0,gyro_y=0;
    const char* label=options.mode==Options::Mode::Demo?"DEMO / SYNTHETIC / NO GYRO":
        options.mode==Options::Mode::Inspect?"LIVE MEMORY / READ ONLY / NO GYRO":
            "SELECTED DRIVER READ / LIVE";
    const auto rebuild_readers=[&]{
        udp_source.reset();
        if(options.coordinate_mode==cfm::CoordinateMode::Udp){
            udp_source=std::make_shared<cfm::udp::LiveSource>(memory,il2cpp_base,process_identity);
            udp_source->SetRenderDelayMs(options.udp_render_delay_ms);
        }
        reader=std::make_unique<cfm::GameReader>(memory,
            cfm::MakeLiveProvider(memory,il2cpp_base,options.coordinate_mode,udp_source));
        // Provider caches are owned by their calling thread.
        camera=cfm::MakeLiveProvider(memory,il2cpp_base,options.coordinate_mode).camera;
        provider_coordinate_mode=options.coordinate_mode;
    };
    const auto bind_game=[&](int pid,std::string& error){
        binding.Begin(pid,Now());
        auto identity=cfm::ProcessIdentityGate::Capture(pid,"com.tencent.tmgp.cf","/proc",&error);
        if(!identity){error="无法确认当前游戏进程身份："+error;return false;}
        std::uint64_t base=0;
        if (options.mode==Options::Mode::Live) {
            binding.stage=cfm::BindingStage::DriverAttach;
            if (!driver.attach(pid)) {
                error=driver.error();binding.stage=cfm::DriverAttachFailureStage(error);return false;
            }
            std::uint64_t driver_base=0;
            if(!VerifySelectedDriverMemory(driver,driver_base,error,&binding,pid)) return false;
            std::cout<<"driver_read_fallthrough="<<driver.read_fallthrough()<<'\n';
            base=driver_base;
            memory=[&,identity](auto addr,void* data,auto size){
                if(!identity->Alive()){
                    if(data&&size)std::memset(data,0,size);
                    return false;
                }
                const bool ok=driver.read(addr,data,size);
                if(!identity->Alive()){
                    if(data&&size)std::memset(data,0,size);
                    return false;
                }
                return ok;
            };
        } else {
            binding.stage=cfm::BindingStage::ProcOpen;
            base=proc.open(pid);
            if (!base) { error="无法读取当前游戏模块或进程内存，请等待游戏加载后重新获取"; return false; }
            memory=[&,identity](auto addr,void* data,auto size){
                if(!identity->Alive()){
                    if(data&&size)std::memset(data,0,size);
                    return false;
                }
                const bool ok=proc.read(addr,data,size);
                if(!identity->Alive()){
                    if(data&&size)std::memset(data,0,size);
                    return false;
                }
                return ok;
            };
        }
        if (!base) { error="当前游戏模块地址不可用"; return false; }
        binding.stage=cfm::BindingStage::IdentityCheck;
        if(!identity->Check()){error="绑定时游戏进程发生变化："+identity->error();return false;}
        // Resolve all numeric-PID module lookups before publishing the session.
        unity_base=options.mode==Options::Mode::Live?
            driver.module_base("libunity.so"):ProcReader::module(pid,"libunity.so");
        if(options.mode==Options::Mode::Live&&!unity_base)
            unity_base=ProcModuleBase(pid,"libunity.so");
        if(!identity->Check()){error="获取模块时游戏进程发生变化："+identity->error();return false;}
        if (options.mode==Options::Mode::Live) {
            control=std::make_unique<cfm::AimController>([&,identity](float x,float y,bool on){
                if(on&&!identity->Alive())return false;
                if (!driver.gyro(x,y,on)) {++gyro_write_failures;return false;}
                gyro_x=on?x:0;gyro_y=on?y:0;
                if (on) ++gyro_packets; else ++gyro_stops;
                return true;
            });
            if (!driver.connect_gyro()) {
                options.aim.enabled=false;
                std::cerr<<"Gyro unavailable: "<<driver.error()<<'\n';
            }
            std::cout<<"driver="<<DriverName(options.driver_kind)
                     <<" read_backend=selected-driver"
                     <<" gyro_ready="<<driver.gyro_ready()<<'\n'<<std::flush;
        }
        il2cpp_base=base;
        process_identity=identity;
        binding.stage=cfm::BindingStage::Provider;
        rebuild_readers();
        // libunity.so is only used to resolve an optional collision scene;
        // actor, camera, skeleton and drawing reads use `memory` above.
        cover_sampler=std::make_unique<cfm::CoverSampler>(memory,unity_base,base,
            [identity]{return identity->Check();});
        binding.stage=cfm::BindingStage::IdentityCheck;
        if(!identity->Check()){error="完成绑定时游戏进程发生变化："+identity->error();return false;}
        options.pid=pid;
        binding.Ready(Now());
        std::cout<<"pid="<<options.pid<<" starttime_ticks="<<identity->identity().starttime_ticks
                 <<" module=0x"<<std::hex<<base<<std::dec<<'\n';
        std::cout<<"coordinate_mode="<<cfm::CoordinateModeName(options.coordinate_mode)<<'\n';
        std::cout<<"physx_unity=0x"<<std::hex<<unity_base<<std::dec<<" cover_check="<<options.aim.cover_check<<'\n';
        return true;
    };
    std::string initial_binding_error;
    if (options.mode!=Options::Mode::Demo) {
        if (!bind_game(options.pid,initial_binding_error)) {
            binding.Fail();
            cover_sampler.reset();reader.reset();camera={};memory={};control.reset();
            driver.detach();proc.close();process_identity.reset();
            // Do not abort just because the process is between the launcher
            // and the Unity scene.  The UI remains usable and the retry loop
            // below binds as soon as the current PID exposes libil2cpp.so.
            std::cerr<<cfm::BindingStageMessage(binding.stage)<<"："<<initial_binding_error
                     <<"；等待游戏模块后自动重试\n";
        }
    }
    IMGUI_CHECKVERSION(); ImGui::CreateContext();
    auto& io=ImGui::GetIO(); io.IniFilename=nullptr; io.LogFilename=nullptr;
    ImGui::StyleColorsLight(); UiTheme_Apply(UiThemeMode::Light);
    ImFont* ui_font=cfm::InstallUiFonts();
    cfm::OverlayMenu menu(ui_font);menu.set_expanded(options.menu);
    menu.set_config_message("保存后将在下次启动自动恢复");
    menu.set_process_message(options.mode==Options::Mode::Demo?"演示模式 · 未读取游戏进程":
        (initial_binding_error.empty()?"当前游戏 PID："+std::to_string(options.pid):
         "等待游戏模块："+initial_binding_error));
    Graphics graphics;
    if (!graphics.open()) {
        ReportSurface(graphics,false);
        graphics.close(); ImGui::DestroyContext(); return 3;
    }
    ReportSurface(graphics,true);
    std::cout<<label<<" surface="<<graphics.width<<'x'<<graphics.height<<" rotation="<<graphics.rotation<<'\n'<<std::flush;
    cfm::InputMonitor input;
    const auto input_status=input.start();
    std::cout<<"input keys="<<input_status.keys<<" touchscreens="<<input_status.touchscreens
             <<" running="<<input_status.running<<" grab=0\n"<<std::flush;
    cfm::GameForegroundMonitor foreground;
    cfm::TouchLease trigger_output([&](const cfm::TouchPoint& point,bool down){
        if(down&&(options.mode!=Options::Mode::Live||!process_identity||!process_identity->Alive()))return false;
        return driver.touch_raw(point.slot,point.x,point.y,down);
    });
    cfm::TriggerController trigger_control;
    cfm::TriggerDecision trigger_decision;
    cfm::TriggerActivationFeedback activation_feedback;
    std::optional<cfm::TouchPoint> trigger_point;
    bool previous_trigger_enabled=false;
    std::string trigger_message="先调整开火位置；每次启动默认关闭";
    bool pointer_down=false,cancel_until_release=false;
    int input_rotation=graphics.rotation;
    cfm::LiveSampler sampler;
    if (reader) sampler.start(*reader, static_cast<float>(graphics.width), static_cast<float>(graphics.height),
                              target_fps,options.draw.free_for_all,options.draw.faction,process_identity);
    cfm::LiveSampler::Stats sample_stats{},last_sample_stats{};
    cfm::CoverSampler::Stats cover_stats{},last_cover_stats{};
    cfm::Matrix4 last_camera{};
    float last_fov=0;
    std::uint64_t last_camera_ms=0,camera_successes=0,camera_changes=0;
    std::uint64_t last_gyro_error_ms=0;
    const auto start=Now(); auto last=start; auto last_log=start;
    auto frame_period=std::chrono::nanoseconds(1000000000LL/target_fps);
    auto next_frame=std::chrono::steady_clock::now();
    std::uint64_t frame_count=0,drawn=0,last_log_frame=0; int result=0;
    std::uint64_t window_valid=0,window_pose=0,window_drawn=0;
    std::uint64_t window_future_drops=0,window_stale_drops=0;
    bool status_error_reported=false;
    cfm::SessionRetryPolicy session_retry;
    const auto reset_game_session=[&]{
        // Join every user of the old backend before detaching or replacing it.
        // Each callback owns its captured gate; a new capture cannot revive it.
        trigger_output.set({});trigger_control.reset();trigger_point.reset();input.route({});
        options.trigger.enabled=false;previous_trigger_enabled=false;
        if(control)control->stop();
        options.aim.enabled=false;
        sampler.stop();cover_sampler.reset();reader.reset();camera={};udp_source.reset();
        memory={};control.reset();tracking_runtime.reset();driver.detach();proc.close();process_identity.reset();
        options.pid=0;unity_base=il2cpp_base=0;
        sample_stats={};last_sample_stats={};cover_stats={};last_cover_stats={};
        last_camera={};last_fov=0;last_camera_ms=0;
        camera_successes=camera_changes=0;have_action_log=false;
        logged_fire.reset();logged_scope.reset();logged_weapon.reset();logged_pulse.reset();
        last_gyro_error_ms=0;gyro_x=gyro_y=0;
    };
    const auto check_game_identity=[&](cfm::Frame& frame,std::string& state){
        if(!process_identity||process_identity->Check())return;
        const int previous_pid=options.pid;
        const auto reason=process_identity->error();
        reset_game_session();frame={};
        binding.Lost();
        session_retry.Lost(Now());
        state=cfm::BindingStageMessage(binding.stage);
        menu.set_process_message(state);
        std::cout<<"process_lost old_pid="<<previous_pid<<" reason="<<reason<<'\n'<<std::flush;
    };
    const auto rebind_game=[&](int pid,std::string& error){
        reset_game_session();
        bool rebound=false;
        try{rebound=bind_game(pid,error);}
        catch(const std::exception& e){error=e.what();}
        if(rebound){
            sampler.start(*reader,static_cast<float>(graphics.width),static_cast<float>(graphics.height),
                          target_fps,options.draw.free_for_all,options.draw.faction,process_identity);
            session_retry.Succeeded();
        }else{
            binding.Fail();
            reset_game_session();session_retry.Failed(pid,Now());
        }
        return rebound;
    };
    while (running && (!options.seconds || Now()-start<options.seconds*1000)) {
        if (!graphics.refresh()) { ReportSurface(graphics,false); result=3; break; }
        if (reader) sampler.resize(static_cast<float>(graphics.width), static_cast<float>(graphics.height));
        auto now=Now();
        io.DisplaySize=ImVec2(static_cast<float>(graphics.width),static_cast<float>(graphics.height));
        io.DeltaTime=static_cast<float>(std::max<std::uint64_t>(1,now-last))*0.001f; last=now;
        if (graphics.rotation!=input_rotation) {
            trigger_output.set({});trigger_control.reset();trigger_point.reset();input.route({});
            menu.cancel_adjustment();
            io.AddMouseButtonEvent(0,false);cancel_until_release=pointer_down;
            input_rotation=graphics.rotation;
        }
        for (const auto& action:input.drain()) {
            if (action.kind==cfm::InputAction::Kind::Menu) {
                menu.set_expanded(action.expanded);
                std::cout<<"menu="<<(action.expanded?"expanded":"collapsed")<<" source=volume\n"<<std::flush;
                continue;
            }
            pointer_down=action.down;
            if (cancel_until_release) { if (!action.down) cancel_until_release=false; continue; }
            const auto position=cfm::MapTouch(action.x,action.y,io.DisplaySize.x,io.DisplaySize.y,graphics.rotation);
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMousePosEvent(position.x,position.y);io.AddMouseButtonEvent(0,action.down);
        }
        ImGui_ImplOpenGL3_NewFrame(); ImGui::NewFrame();
        cfm::Frame frame;
        std::string state;
        check_game_identity(frame,state);
        if(options.mode!=Options::Mode::Demo&&!process_identity&&session_retry.Poll(Now())){
            const int pid=GamePid();
            if(!pid){binding.Missing();menu.set_process_message(cfm::BindingStageMessage(binding.stage));}
            else if(session_retry.ShouldBind(pid,Now())){
                std::string error;
                const bool rebound=rebind_game(pid,error);
                menu.set_process_message(rebound?"已自动获取游戏 PID："+std::to_string(options.pid):
                    cfm::BindingStageMessage(binding.stage));
                std::cout<<"process_auto_rebind success="<<rebound<<" pid="<<options.pid;
                if(!rebound)std::cout<<" error="<<error;
                std::cout<<'\n'<<std::flush;
            }
        }
        if (options.mode==Options::Mode::Demo) frame=cfm::DemoFrame(io.DisplaySize.x,io.DisplaySize.y,now);
        else if (reader&&!sampler.snapshot(frame,state,sample_stats)) frame={};
        // The receive timestamp is not the frame timestamp. A frame copied
        // from the sampler cannot extend the life of an old network position.
        const auto coordinate_now=Now();
        // UDP receive and scene sampling are decoupled.  Keep a coordinate
        // for the same bounded transport grace so one delayed packet/read
        // does not flash the whole overlay to zero.  Static actors may carry
        // a longer renderer-only budget because unchanged coordinates are
        // omitted by the server; the aim selector keeps its stricter 150 ms
        // target-age gate independently.
        for(auto& actor:frame.actors)if(actor.network_id&&
            (!actor.coordinate_timestamp_ms||coordinate_now<actor.coordinate_timestamp_ms||
             coordinate_now-actor.coordinate_timestamp_ms>
                 (actor.coordinate_visual_grace_ms?actor.coordinate_visual_grace_ms:
                                                    cfm::udp::kLiveCoordinateGraceMs))){
            actor.joints={};actor.drawing_root.reset();
        }

        // Camera motion is much more frequent than a full actor/bone walk.
        // Refresh just the projection on the UI thread so a swipe does not
        // leave the last sample's boxes trailing behind the game view.  The
        // actor timestamp is preserved; AimController still enforces its
        // strict 150 ms target age independently of this visual refresh.
        if (camera && (!reader || !reader->strict_atomic_pose())) {
            cfm::Matrix4 current; float fov=0;
            if (camera(current,fov)) {
                ++camera_successes;
                if (current.v!=last_camera.v) ++camera_changes;
                last_camera=current; last_fov=fov; last_camera_ms=Now();
            }
            now=Now();
            // Never jump back to the sampler's older camera after a failed
            // read. Keep only a bounded copy of the most recent camera.
            if (last_camera_ms && now-last_camera_ms<=50) {
                frame.view_projection=last_camera; frame.horizontal_fov=last_fov;
                frame.width=io.DisplaySize.x; frame.height=io.DisplaySize.y;
            } else frame.valid=false;
        }
        // Reject a camera/actor result if the process changed while reading.
        check_game_identity(frame,state);

        // A failed sample is retained briefly by LiveSampler to avoid a
        // one-frame blink.  Do not draw an indefinitely stale actor snapshot.
        // Match the sampler's bounded visual hold.  This only controls what
        // is allowed to remain visible; aim/trigger keep their independent
        // 150/50 ms freshness checks and therefore never act on this held
        // frame.
        constexpr std::uint64_t kDrawFrameAgeMs = cfm::kVisualFrameHoldMs;
        // The worker may publish a frame after the UI iteration began.
        // Compare against a clock captured after acquiring that snapshot.
        now=Now();
        if(frame.valid&&now<frame.timestamp_ms){frame.valid=false;++window_future_drops;}
        else if(frame.valid&&now-frame.timestamp_ms>kDrawFrameAgeMs){frame.valid=false;++window_stale_drops;}

        if (control && !driver.gyro_ready()) options.aim.enabled=false;
        const auto menu_aim=options.aim.ForWeapon(frame.weapon_type);
        const cfm::AimMenuStatus aim_status{control && driver.gyro_ready(),bool(control),
            cfm::SmokeReady(frame,now,menu_aim.max_frame_age_ms),
            cfm::BallisticReady(frame,now,menu_aim.max_frame_age_ms)};
        const auto touch_snapshot=input.touch_snapshot();
        const bool touch_input_ready=touch_snapshot.available&&Now()>=touch_snapshot.timestamp_ms&&Now()-touch_snapshot.timestamp_ms<=60;
        const cfm::TriggerMenuStatus trigger_status{options.mode==Options::Mode::Live&&driver.touch_supported(),
            driver.touch_ready(),touch_input_ready,foreground.allowed(Now()),touch_snapshot.calibration,trigger_message};
        auto tracking_status=tracking_runtime.status();
        if(!options.tracking.enabled&&options.mode==Options::Mode::Live&&driver.ready())
            tracking_status.supported=true;
        const bool was_adjusting=menu.adjusting();
        bool menu_changed=menu.draw(options,aim_status,&graphics.brand,io.DeltaTime,trigger_status,tracking_status);
        if(!was_adjusting&&menu.adjusting())input.retry_routing();
        if(menu.blocks_aim()){trigger_output.set({});trigger_control.reset();trigger_point.reset();}
        const bool touch_connect_requested=menu.take_touch_connect_request();
        if(touch_connect_requested||(options.trigger.enabled&&!previous_trigger_enabled)){
            input.retry_routing();
            trigger_output.set({});trigger_control.reset();trigger_point.reset();
            const bool ok=options.mode==Options::Mode::Live&&trigger_output.reset_fault()&&driver.connect_touch();
            if(!ok){options.trigger.enabled=false;trigger_message=driver.error();}
            else trigger_message="触摸接口已连接；收起菜单后生效";
            std::cout<<"trigger_touch_connect="<<ok<<'\n'<<std::flush;
        }
        previous_trigger_enabled=options.trigger.enabled;
        if(!input.routing_error().empty()){
            trigger_message=input.routing_error();
            if(menu.adjusting())menu.cancel_adjustment();
            if(options.trigger.release_fire)options.trigger.enabled=false;
        }

        const auto process_action=menu.take_process_action();
        if(process_action==cfm::OverlayMenu::ProcessAction::Exit){
            std::cout<<"[结束当前进程] 正在退出 HUANMIE-CFM\n"<<std::flush;
            running=0;ImGui::EndFrame();break;
        }
        if(process_action==cfm::OverlayMenu::ProcessAction::Refresh){
            if(options.mode==Options::Mode::Demo){
                menu.set_process_message("演示模式不读取游戏进程");
            }else{
                const int previous_pid=options.pid;
                reset_game_session();frame={};state.clear();
                std::string error;bool rebound=false;
                const int pid=GamePid();
                if(!pid){binding.Missing();error=cfm::BindingStageMessage(binding.stage);session_retry.Lost(Now());}
                else rebound=rebind_game(pid,error);
                if(rebound){
                    menu.set_process_message("已重新获取游戏 PID："+std::to_string(options.pid));
                }else{
                    reset_game_session();frame={};
                    menu.set_process_message(cfm::BindingStageMessage(binding.stage));
                }
                now=Now();last_log=now;last_log_frame=frame_count;
                next_frame=std::chrono::steady_clock::now();
                std::cout<<"process_refresh success="<<rebound<<" old_pid="<<previous_pid<<" pid="<<options.pid;
                if(!rebound)std::cout<<" error="<<error;
                std::cout<<'\n'<<std::flush;
            }
        }
        const auto config_action=menu.take_config_action();
        if(config_action!=cfm::OverlayMenu::ConfigAction::None){
            const bool reset=config_action==cfm::OverlayMenu::ConfigAction::Reset;
            const cfm::AppConfig candidate=reset?cfm::AppConfig{}:static_cast<const cfm::AppConfig&>(options);
            std::string config_error;
            if(cfm::SaveConfig(cfm::kConfigPath,candidate,config_error)){
                if(reset){
                    trigger_output.set({});trigger_control.reset();trigger_point.reset();input.route({});
                    if(control)control->stop();
                    static_cast<cfm::AppConfig&>(options)=candidate;
                    menu_changed=true;
                }
                menu.set_config_message(reset?"已重置默认配置":"已保存全部配置");
                std::cout<<"config_action="<<(reset?"reset":"save")<<" success=1\n";
            }else{menu.set_config_message(config_error);std::cerr<<"config_action failed: "<<config_error<<'\n';}
        }
        const int requested_fps=options.frame_rate==0?AutomaticRenderFps(device_fps):options.frame_rate;
        if(target_fps!=requested_fps){
            target_fps=requested_fps;frame_period=std::chrono::nanoseconds(1000000000LL/target_fps);
            sampler.set_frame_rate(target_fps);next_frame=std::chrono::steady_clock::now();
            std::cout<<"target_fps="<<target_fps<<" source="<<(options.frame_rate==0?"auto-balanced":"config")<<'\n';
        }
        if(provider_coordinate_mode!=options.coordinate_mode){
            // The frame above was sampled before the menu interaction. Drop
            // every cache before rendering or aiming with the selected mode.
            trigger_output.set({});trigger_control.reset();trigger_point.reset();input.route({});
            if(control&&!control->stop())options.aim.enabled=false;
            tracking_runtime.reset();
            sampler.stop();cover_sampler.reset();reader.reset();camera={};udp_source.reset();
            frame={};state.clear();
            sample_stats={};last_sample_stats={};cover_stats={};last_cover_stats={};
            last_camera={};last_fov=0;last_camera_ms=0;
            camera_successes=camera_changes=0;
            have_action_log=false;logged_fire.reset();logged_scope.reset();
            logged_weapon.reset();logged_pulse.reset();last_gyro_error_ms=0;gyro_x=gyro_y=0;
            provider_coordinate_mode=options.coordinate_mode;
            if(memory&&il2cpp_base&&process_identity&&process_identity->Check()){
                rebuild_readers();
                const auto identity=process_identity;
                cover_sampler=std::make_unique<cfm::CoverSampler>(memory,unity_base,il2cpp_base,
                    [identity]{return identity->Check();});
                sampler.start(*reader,io.DisplaySize.x,io.DisplaySize.y,target_fps,
                              options.draw.free_for_all,options.draw.faction,process_identity);
            }else{binding.Lost();reset_game_session();session_retry.Lost(Now());
                menu.set_process_message(cfm::BindingStageMessage(binding.stage));}
            now=Now();last_log=now;last_log_frame=frame_count;
            next_frame=std::chrono::steady_clock::now();
            std::cout<<"coordinate_mode="<<cfm::CoordinateModeName(options.coordinate_mode)
                     <<" reader_rebuilt="<<bool(reader)<<'\n'<<std::flush;
        }
        auto active_aim=options.aim.ForWeapon(frame.weapon_type);
        if(udp_source)
            udp_source->SetRenderDelayMs(options.udp_render_delay_ms);
        if (reader) {
            sampler.draw_all_actors(options.draw.free_for_all);
            sampler.draw_faction(options.draw.faction);
        }
        if (reader && (frame.free_for_all!=options.draw.free_for_all ||
                       frame.faction_selection!=options.draw.faction)) {
            // A roster filter switch must wait for a frame classified with
            // the new rules; neither drawing nor gyro may reuse the previous
            // camp selection.
            frame.valid=false;frame.actors.clear();
        }
        if (menu.take_gyro_connect_request() && control) {
            options.aim.enabled=false;
            const bool connected=control->stop() && process_identity && process_identity->Check() &&
                                 driver.connect_gyro();
            std::cout<<"gyro_reconnect="<<connected;
            if (!connected) std::cout<<" error="<<driver.error();
            std::cout<<'\n'<<std::flush;
        }
        options.aim.InitializeWeaponProfiles();
        if (options.aim.gyro.auto_orientation) options.aim.gyro.rotation=graphics.rotation;
        for(auto& profile:options.aim.weapon_profiles)
            if(profile.gyro.auto_orientation)profile.gyro.rotation=graphics.rotation;
        active_aim=options.aim.ForWeapon(frame.weapon_type);
        // Cover, smoke and ballistic snapshots perform additional verified
        // driver reads.  They are only useful while the corresponding live
        // feature is actually running; keeping them enabled merely because a
        // saved profile has the checkbox set wastes a full background worker
        // (and, on UDP mode, extra packet/identity work) while the menu is
        // open or aim is disabled.
        const bool aim_aux_requested=options.aim.enabled&&!menu.blocks_aim()&&
            control&&driver.gyro_ready()&&process_identity&&process_identity->Alive();
        const bool tracking_aux_requested=options.tracking.enabled&&!menu.blocks_aim()&&
            options.mode==Options::Mode::Live&&driver.ready()&&process_identity&&process_identity->Alive();
        const bool trigger_aux_requested=options.trigger.enabled&&!menu.blocks_aim();
        const bool smoke_requested=(aim_aux_requested&&active_aim.smoke_check)||
            (trigger_aux_requested&&options.trigger.smoke_check)||
            (tracking_aux_requested&&options.tracking.smoke_check);
        const bool cover_requested=(aim_aux_requested&&active_aim.cover_check)||
            (trigger_aux_requested&&options.trigger.cover_check)||
            (tracking_aux_requested&&options.tracking.cover_check);
        if (reader) {
            sampler.auxiliary(smoke_requested,
                (aim_aux_requested&&active_aim.ballistic_aim)||tracking_aux_requested);
        }
        if(cover_sampler&&cover_requested)check_game_identity(frame,state);
        if(cover_sampler){
            if(cover_requested&&unity_base){
                std::uint64_t scene=0;
                if(memory(unity_base+0x143a8b8,&scene,sizeof(scene)))frame.physics_scene=scene;
            }
            cover_sampler->request(frame,cover_requested);
            frame.cover=cover_sampler->snapshot(cover_stats);
        }
        // The cover worker may have published after the camera was read.
        // Compare both snapshots against the current clock, keeping the
        // actor timestamp unchanged so no read can renew old target data.
        if(process_identity&&!process_identity->Alive())check_game_identity(frame,state);
        now=Now();
        foreground.enable(options.trigger.enabled||options.tracking.enabled||menu.adjusting());
        const bool in_foreground=foreground.allowed(Now());
        tracking_runtime.update(options.tracking,frame,now,
            tracking_aux_requested&&in_foreground,options.pid,il2cpp_base,memory);
        auto effective_aim=active_aim;
        // Tracking has no path to AimController or the physical gyro writer.
        effective_aim.enabled=options.aim.enabled&&effective_aim.enabled&&control&&
            process_identity&&process_identity->Alive()&&driver.gyro_ready()&&!menu.blocks_aim();
        if (control && !control->update(frame,effective_aim,now)) {
            state=driver.error();options.aim.enabled=false;
            if (!last_gyro_error_ms || now-last_gyro_error_ms>=1000) {
                std::cerr<<"Gyro stopped: "<<state<<'\n';last_gyro_error_ms=now;
            }
        }
        cfm::TouchRoutingPlan routing;
        routing.enabled=(menu.adjusting()&&in_foreground)||(options.trigger.enabled&&options.trigger.release_fire&&
            !menu.blocks_aim()&&in_foreground&&cfm::TriggerLayoutValid(options.trigger,io.DisplaySize.x,io.DisplaySize.y));
        routing.calibration=menu.adjusting();routing.centre=options.trigger.activation_position;
        routing.radius=options.trigger.activation_radius*std::min(io.DisplaySize.x,io.DisplaySize.y);
        routing.width=io.DisplaySize.x;routing.height=io.DisplaySize.y;routing.rotation=graphics.rotation;
        input.route(routing);
        const auto touch_before=trigger_output.status();
        cfm::TriggerConditions trigger_conditions;
        trigger_conditions.allowed=options.mode==Options::Mode::Live&&process_identity&&process_identity->Alive()&&
            driver.touch_ready()&&!menu.blocks_aim()&&in_foreground&&touch_input_ready&&!touch_before.fault&&
            (options.trigger.release_fire?(touch_snapshot.routing&&!touch_snapshot.calibration):!touch_snapshot.routing);
        trigger_conditions.manual_held=touch_snapshot.captured;
        trigger_conditions.input_epoch=(touch_snapshot.epoch<<2)|static_cast<unsigned>(graphics.rotation&3);
        for(const auto& finger:touch_snapshot.contacts){
            if(touch_before.down&&finger.slot==touch_before.slot)continue;
            const auto p=cfm::MapTouch(finger.natural.x,finger.natural.y,io.DisplaySize.x,io.DisplaySize.y,graphics.rotation);
            if(std::hypot(p.x-options.trigger.fire_position.x*io.DisplaySize.x,
                          p.y-options.trigger.fire_position.y*io.DisplaySize.y)<=
               options.trigger.fire_touch_radius*std::min(io.DisplaySize.x,io.DisplaySize.y))trigger_conditions.manual_fire=true;
        }
        now=Now();trigger_decision=trigger_control.update(frame,options.trigger,trigger_conditions,now);
        if(trigger_decision.down&&!trigger_point){
            for(int slot=std::min(9,touch_snapshot.geometry.slots-1);slot>=0;--slot){
                if(std::none_of(touch_snapshot.contacts.begin(),touch_snapshot.contacts.end(),[&](const auto& c){return c.slot==slot;})){
                    trigger_point=cfm::TouchCoordinates(options.trigger.fire_position,graphics.rotation,touch_snapshot.geometry,slot);break;
                }
            }
            if(!trigger_point){trigger_decision.down=false;trigger_decision.reason="no-free-touch-slot";trigger_control.reset();}
        }
        if(!trigger_decision.down)trigger_point.reset();
        if(!trigger_output.set(trigger_point)||trigger_output.status().fault){
            trigger_output.set({});trigger_control.reset();trigger_point.reset();options.trigger.enabled=false;
            trigger_message="触摸已停止；请重新连接触摸后再开启";
        }else if(options.trigger.enabled){
            if(!options.trigger.fire_configured)trigger_message="请先调整开火位置";
            else if(options.trigger.release_fire&&!options.trigger.activation_configured)trigger_message="请先调整触发位置";
            else if(!cfm::TriggerLayoutValid(options.trigger,io.DisplaySize.x,io.DisplaySize.y))trigger_message="触发区与开火区不能重叠";
            else if(menu.blocks_aim())trigger_message="菜单内暂停；收起菜单后生效";
            else if(!in_foreground)trigger_message="等待游戏前台且屏幕解锁";
            else if(!touch_input_ready)trigger_message="等待可用触摸屏数据";
            else if(options.trigger.release_fire&&!touch_snapshot.routing)trigger_message="请松开手指，等待触发区接管";
            else if(!frame.valid)trigger_message="等待有效对局数据";
            else trigger_message=options.trigger.release_fire?"触发区已拦截；每次按住只自动松手一次":"准星进入触发范围后自动开火";
        }
        if (!have_action_log || logged_fire!=frame.firing || logged_scope!=frame.scoped ||
            logged_weapon!=frame.weapon_type || logged_pulse!=frame.fire_pulse ||
            logged_trigger!=effective_aim.trigger || logged_aim_enabled!=effective_aim.enabled) {
            std::cout<<"action_ms="<<now
                     <<" local_weapon="<<(frame.weapon_type?std::to_string(static_cast<int>(*frame.weapon_type)):"unknown")
                     <<" fire_pulse="<<frame.fire_pulse.value_or(0)
                     <<" local_fire="<<(frame.firing?(*frame.firing?"1":"0"):"unknown")
                     <<" local_scope="<<(frame.scoped?(*frame.scoped?"1":"0"):"unknown")
                     <<" aim_trigger="<<cfm::AimTriggerName(effective_aim.trigger)
                     <<" aim_effective="<<effective_aim.enabled
                     <<" aim_source="<<(options.aim.enabled?"aim":"off")
                     <<" aim_target="<<(control && control->target()?control->target()->id:0)
                     <<" gyro_packets="<<gyro_packets<<" gyro_stops="<<gyro_stops
                     <<" gyro_x="<<gyro_x<<" gyro_y="<<gyro_y<<'\n'<<std::flush;
            have_action_log=true;logged_fire=frame.firing;logged_scope=frame.scoped;
            logged_weapon=frame.weapon_type;logged_pulse=frame.fire_pulse;
            logged_trigger=effective_aim.trigger;logged_aim_enabled=effective_aim.enabled;
        }
        if (menu_changed) {
            const auto& d=options.draw;const auto& a=options.aim;
            std::cout<<"draw_config boxes="<<d.boxes<<" top_lines="<<d.top_lines<<" skeleton="<<d.skeleton
                     <<" health="<<d.health<<" armor="<<d.armor<<" names="<<d.names
                     <<" distances="<<d.distances<<" count="<<d.enemy_count<<" free_for_all="<<d.free_for_all
                     <<" faction="<<cfm::FactionSelectionName(d.faction)
                     <<" coordinate_mode="<<cfm::CoordinateModeName(options.coordinate_mode)
                     <<" aim_enabled="<<a.enabled<<" active_weapon_profile="<<cfm::AimWeaponProfileName(cfm::AimConfig::ProfileFor(frame.weapon_type.value_or(cfm::WeaponType::Main)))
                     <<" aim_part="<<cfm::AimPartName(effective_aim.part)
                     <<" aim_trigger="<<cfm::AimTriggerName(effective_aim.trigger)<<" aim_priority="<<cfm::AimPriorityName(effective_aim.priority)
                     <<" cover_check="<<effective_aim.cover_check<<" smoke_check="<<effective_aim.smoke_check
                     <<" ballistic_aim="<<effective_aim.ballistic_aim
                     <<" curve_aim="<<effective_aim.curve_aim
                     <<" aim_radius="<<effective_aim.radius_pixels<<" aim_max_distance="<<effective_aim.max_distance
                     <<" aim_speed="<<effective_aim.gyro.aim_speed<<" sensitivity="<<effective_aim.gyro.sensitivity
                     <<" multiplier="<<effective_aim.gyro.multiplier<<" auto_orientation="<<effective_aim.gyro.auto_orientation
                     <<" rotation="<<effective_aim.gyro.rotation<<" invert_x="<<effective_aim.gyro.invert_x<<" invert_y="<<effective_aim.gyro.invert_y
                     <<" swap_xy="<<effective_aim.gyro.swap_xy<<" show_radius="<<a.show_radius
                     <<" tracking_enabled="<<options.tracking.enabled
                     <<" tracking_trigger="<<cfm::TrackingTriggerName(options.tracking.trigger)
                     <<" tracking_activation="<<cfm::AimTriggerName(options.tracking.activation)
                     <<" tracking_range="<<options.tracking.range_pixels
                     <<" tracking_priority="<<cfm::AimPriorityName(options.tracking.priority)
                     <<" tracking_cover_check="<<options.tracking.cover_check
                     <<" tracking_smoke_check="<<options.tracking.smoke_check
                     <<" tracking_probability="<<options.tracking.probability_percent<<'\n'<<std::flush;
        }
        const auto drawing=cfm::BuildDrawing(frame,options.draw);
        auto* canvas=ImGui::GetBackgroundDrawList();
        canvas->PushClipRect(ImVec2(0,0),io.DisplaySize,true);
        // Each range circle belongs exclusively to its own feature.
        const auto aim_circle_reference=cfm::AimReference(frame,active_aim,now);
        // Ballistic reference data is intentionally absent while the weapon
        // is not firing or while its short-lived snapshot is stale. The
        // radius indicator must remain visible in those states; when a valid
        // ballistic direction exists, center it on that projected direction.
        // The melee slot has no selectable aim profile.  Keep any legacy
        // profile data isolated, and never draw the firearm range indicator
        // while a melee weapon is active.
        const bool melee_weapon=frame.weapon_type&&*frame.weapon_type==cfm::WeaponType::Melee;
        // The ordinary aim radius is subordinate to the ordinary aim master
        // switch.  It must disappear immediately when self-aim is disabled;
        // the separate tracking-range debug circle remains independently
        // controlled by `tracking.show_range` below.
        if (options.aim.enabled&&effective_aim.show_radius&&!melee_weapon) {
            const ImVec2 radius_center=aim_circle_reference?
                ImVec2{aim_circle_reference->x,aim_circle_reference->y}:
                ImVec2{io.DisplaySize.x*0.5f,io.DisplaySize.y*0.5f};
            canvas->AddCircle(radius_center,active_aim.radius_pixels,
                              IM_COL32_WHITE,96,1.0f);
        }
        if(options.tracking.enabled&&!melee_weapon&&options.tracking.show_range){
            const ImVec2 tracking_center{io.DisplaySize.x*0.5f,io.DisplaySize.y*0.5f};
            canvas->AddCircle(tracking_center,options.tracking.range_pixels,
                              IM_COL32(255,210,70,230),96,1.5f);
        }
        const bool activation_visible=options.trigger.enabled&&options.trigger.release_fire&&options.trigger.show_activation&&
            !menu.blocks_aim()&&in_foreground&&routing.enabled&&touch_snapshot.routing&&!touch_snapshot.calibration&&touch_input_ready;
        const bool activation_highlighted=activation_feedback.update(touch_snapshot,activation_visible,Now());
        if(options.trigger.enabled&&!menu.blocks_aim()){
            if(options.trigger.show_radius)canvas->AddCircle({io.DisplaySize.x*.5f,io.DisplaySize.y*.5f},
                options.trigger.radius_pixels,IM_COL32(255,210,100,220),64,1.5f);
            if(activation_visible)cfm::DrawTriggerActivation(canvas,options.trigger,io.DisplaySize,activation_highlighted);
        }
        for (const auto& s:drawing.top_lines) canvas->AddLine({s.from.x,s.from.y},{s.to.x,s.to.y},IM_COL32_WHITE,1.0f);
        for (const auto& b:drawing.boxes) canvas->AddRect({b.min.x,b.min.y},{b.max.x,b.max.y},IM_COL32_WHITE,0.0f,ImDrawFlags_None,1.0f);
        for (const auto& s:drawing.skeleton) canvas->AddLine({s.from.x,s.from.y},{s.to.x,s.to.y},IM_COL32(255,255,255,255),2.5f);
        for (const auto& marker:drawing.head_markers) {
            canvas->AddCircle({marker.center.x,marker.center.y},
                              marker.radius,IM_COL32(255,255,255,255),20,2.5f);
        }
        for (const auto& bar:drawing.bars) {
            const auto& b=bar.bounds;
            canvas->AddRectFilled({b.min.x-1,b.min.y-1},{b.max.x+1,b.max.y+1},IM_COL32(0,0,0,160));
            const auto color=bar.kind==cfm::BarKind::Health?IM_COL32(0,230,80,255):IM_COL32(255,195,75,220);
            const float top=b.max.y-(b.max.y-b.min.y)*bar.fraction;
            if (bar.fraction>0) canvas->AddRectFilled({b.min.x,top},{b.max.x,b.max.y},color);
        }
        for (const auto& text:drawing.labels) {
            const float label_size=text.size_pixels;
            const auto size=ui_font->CalcTextSizeA(label_size,FLT_MAX,0,text.text.c_str());
            const ImVec2 pos{text.anchor.x-size.x*0.5f,text.anchor.y-
                (text.placement==cfm::LabelPlacement::Above?size.y:0)};
            canvas->AddText(ui_font,label_size,{pos.x+1,pos.y+1},IM_COL32(0,0,0,230),text.text.c_str());
            canvas->AddText(ui_font,label_size,pos,IM_COL32_WHITE,text.text.c_str());
        }
        // Count the current scene roster, independently of projection and
        // drawing switches. Turning away must not hide living enemies from
        // the top-centre counter. Expired scene data cannot retain a count.
        const bool roster_fresh=frame.timestamp_ms && now>=frame.timestamp_ms &&
            now-frame.timestamp_ms<=kDrawFrameAgeMs;
        const auto enemy_count=roster_fresh?cfm::CountDrawActors(frame,options.draw):0;
        char enemy_text[16]{};
        std::snprintf(enemy_text,sizeof(enemy_text),"%zu",enemy_count);
        constexpr float enemy_font_size=52.0f;
        ImFont* font=ImGui::GetFont();
        const ImVec2 text_size=font->CalcTextSizeA(enemy_font_size,FLT_MAX,0.0f,enemy_text);
        const float text_x=(io.DisplaySize.x-text_size.x)*0.5f;
        // Leave the game's own round timer unobscured while keeping the
        // counter in the top-centre safe area.
        const float text_y=72.0f;
        if (options.draw.enemy_count) {
        canvas->AddText(font,enemy_font_size,
                        ImVec2{text_x+2.0f,text_y+2.0f},
                        IM_COL32(0,0,0,220),enemy_text);
        canvas->AddText(font,enemy_font_size,
                        ImVec2{text_x,text_y},
                        IM_COL32(255,255,255,255),enemy_text);
        }
        canvas->PopClipRect();
        if (!graphics.render()) { ReportSurface(graphics,false); result=3; break; }
        if(!frame_count)ready.ready();
        ++frame_count; if (!drawing.skeleton.empty()) ++drawn;
        if(frame.valid)++window_valid;
        if(std::any_of(frame.actors.begin(),frame.actors.end(),[](const auto& actor){
            return std::any_of(actor.joints.begin(),actor.joints.end(),[](const auto& joint){return joint.valid;});
        }))++window_pose;
        if(!drawing.skeleton.empty()||!drawing.boxes.empty())++window_drawn;
        if (now-last_log>=1000) {
            const auto elapsed=std::max<std::uint64_t>(1,now-last_log);
            const auto fps=(frame_count-last_log_frame)*1000.0/static_cast<double>(elapsed);
            const auto& diagnostic=sample_stats.diagnostics;
            const auto& sample=diagnostic.last;
            const auto& totals=diagnostic.totals;
            const auto& previous=last_sample_stats.diagnostics;
            const auto delta=[](std::uint64_t value,std::uint64_t before){return value>=before?value-before:value;};
            nlohmann::json rejected=nlohmann::json::object();
            for(std::size_t i=1;i<cfm::kReaderRejectReasonCount;++i){
                rejected[cfm::ReaderRejectReasonName(static_cast<cfm::ReaderRejectReason>(i))]=
                    delta(diagnostic.rejected[i],previous.rejected[i]);
            }
            const auto* draw_data=ImGui::GetDrawData();
            const auto network_stats=udp_source?udp_source->Stats():cfm::udp::Statistics{};
            const auto tracking=tracking_runtime.status();
            nlohmann::json tracking_selection_counts=nlohmann::json::object();
            for(std::size_t i=0;i<cfm::kTrackingSelectionGates.size();++i)
                tracking_selection_counts[cfm::kTrackingSelectionGates[i]]=tracking.selection_counts[i];
            nlohmann::json ballistic_stages=nlohmann::json::object(),ballistic_stage_window=nlohmann::json::object();
            for(std::size_t i=0;i<cfm::kBallisticReadStages.size();++i){
                ballistic_stages[cfm::kBallisticReadStages[i]]=sample_stats.ballistic_stages[i];
                ballistic_stage_window[cfm::kBallisticReadStages[i]]=
                    delta(sample_stats.ballistic_stages[i],last_sample_stats.ballistic_stages[i]);
            }
            nlohmann::json roster=nlohmann::json::object();
            if(frame.roster_diagnostics){
                const auto& r=*frame.roster_diagnostics;
                roster={{"raw_entries",r.raw_entries},{"self_excluded",r.self_excluded},
                    {"controller_known",r.controller_known},{"marker_differs",r.marker_differs},
                    {"nonlocal_marker_retained",r.nonlocal_marker_retained},
                    {"nonlocal_marker_with_pose",r.nonlocal_marker_with_pose}};
            }
            const nlohmann::json status={
                {"schema",1},{"overlay_pid",::getpid()},{"timestamp_ms",Now()},
                {"reader_revision",kRevision},
                {"roster",roster},
                {"binding",{{"stage",cfm::BindingStageCode(binding.stage)},{"failed",binding.failed},
                    {"attempted_pid",binding.attempted_pid},{"attempts",binding.attempts},{"failures",binding.failures},
                    {"last_attempt_ms",binding.last_attempt_ms},{"last_success_ms",binding.last_success_ms}}},
                {"trigger",{{"enabled",options.trigger.enabled},{"release_fire",options.trigger.release_fire},
                    {"touch_ready",driver.touch_ready()},{"input_ready",touch_input_ready},{"routing",touch_snapshot.routing},
                    {"calibrating",menu.adjusting()},{"captured",touch_snapshot.captured},{"foreground",in_foreground},
                    {"down",trigger_output.status().down},{"slot",trigger_output.status().slot},
                    {"downs",trigger_output.status().downs},{"ups",trigger_output.status().ups},{"timeouts",trigger_output.status().timeouts},
                    {"touch_fault",trigger_output.status().fault},{"input_error",input.routing_error()},
                    {"input_epoch",touch_snapshot.epoch},{"physical_contacts",touch_snapshot.contacts.size()},
                    {"activation_presses",touch_snapshot.activation_presses},{"activation_highlighted",activation_highlighted},
                    {"target",trigger_decision.target},{"reason",trigger_decision.reason},
                    {"radius_pixels",options.trigger.radius_pixels},{"show_activation",options.trigger.show_activation}}},
                {"tracking",{{"enabled",options.tracking.enabled},{"trigger",cfm::TrackingTriggerName(options.tracking.trigger)},
                    {"activation",cfm::AimTriggerName(options.tracking.activation)},
                    {"armed",tracking.armed},{"supported",tracking.supported},
                    {"runtime_gate",tracking.runtime_gate},{"updates",tracking.updates},{"retry_waits",tracking.retry_waits},
                    {"binding_only_updates",tracking.binding_only_updates},
                    {"prediction",{{"enabled",options.tracking.prediction_enabled},
                        {"adjust_ms",options.tracking.prediction_adjust_ms},{"stage",tracking.prediction.stage},
                        {"applied",tracking.prediction.applied},{"intervals",tracking.prediction.intervals},
                        {"lead_ms",tracking.prediction.lead_ms},{"speed",tracking.prediction.speed}}},
                    {"direction_updates_avoided",tracking.direction_updates_avoided},
                    {"publish_attempts",tracking.publish_attempts},{"publish_expired",tracking.publish_expired},
                    {"publish_failures",tracking.publish_failures},{"record_failures",tracking.record_failures},
                    {"record_stage",tracking.record_stage},{"last_record_failure",tracking.last_record_failure},
                    {"record_failure_streak",tracking.record_failure_streak},
                    {"max_publish_ms",tracking.max_publish_ms},{"selection_counts",tracking_selection_counts},
                    {"watch_address",tracking.watch_address},{"hits",tracking.hits},
                    {"accepted",tracking.accepted},{"rejected",tracking.rejected},
                    {"last_event_count",tracking.last_event_count},
                    {"last_event_ms",tracking.last_event_ms},
                    {"range_pixels",options.tracking.range_pixels},{"max_distance",options.tracking.max_distance},
                    {"part",cfm::AimPartName(options.tracking.part)},{"foreground",in_foreground},
                    {"priority",cfm::AimPriorityName(options.tracking.priority)},
                    {"cover_check",options.tracking.cover_check},{"smoke_check",options.tracking.smoke_check},
                    {"selection",{{"gate",tracking.selection.gate},{"frame_age_ms",tracking.selection.frame_age_ms},
                        {"activation_ready",tracking.selection.activation_ready},
                        {"fire_component_ready",tracking.selection.fire_component_ready},
                        {"ballistic_direction_ready",tracking.selection.ballistic_direction_ready},
                        {"cover_ready",tracking.selection.cover_ready},{"smoke_ready",tracking.selection.smoke_ready},
                        {"point_name",tracking.selection.point_name},{"cover_fallback",tracking.selection.cover_fallback},
                        {"eligible_targets",tracking.selection.eligible_targets},{"fresh_targets",tracking.selection.fresh_targets},
                        {"has_coordinate_age",tracking.selection.has_coordinate_age},
                        {"newest_coordinate_age_ms",tracking.selection.newest_coordinate_age_ms}}},
                    {"probability_percent",options.tracking.probability_percent},{"hold_ms",options.tracking.hold_ms},
                    {"active",tracking.active},{"verified",tracking.verified},{"target",tracking.target},
                    {"controller_active",false},{"gyro_packets",0},
                    {"expires_ms",tracking.expires_ms},{"lease_timeouts",tracking.lease_timeouts},
                    {"max_update_ms",tracking.max_update_ms},
                    {"message",tracking.message}}},
                {"game_pid",options.pid},{"game_starttime_ticks",process_identity?process_identity->identity().starttime_ticks:0},
                {"driver",DriverName(options.driver_kind)},
                {"coordinate_mode",cfm::CoordinateModeName(options.coordinate_mode)},
                {"udp_render_delay_ms",options.udp_render_delay_ms},
                {"udp",{{"state",cfm::udp::StateName(network_stats.state)},{"epoch",network_stats.epoch},
                    {"session_stage",cfm::udp::SessionStageName(network_stats.session_stage)},
                    {"session_pass",network_stats.session_pass},{"session_failures",network_stats.session_failures},
                    {"datagrams",network_stats.datagrams},{"decoded",network_stats.decoded},
                    {"position_records",network_stats.position_records},{"accepted_records",network_stats.accepted_records},
                    {"decode_errors",network_stats.errors},{"stale_packets",network_stats.stale_packets},
                    {"last_position_ms",network_stats.last_position_ms},{"system_error",network_stats.system_error}}},
                {"reader_bound",bool(reader)},{"fps",fps},{"target_fps",target_fps},
                {"configured_fps",options.frame_rate},{"surface_width",graphics.width},
                {"surface_height",graphics.height},{"rotation",graphics.rotation},
                {"menu_expanded",menu.expanded()},{"frame_valid",frame.valid},
                {"frame_age_ms",frame.timestamp_ms&&now>=frame.timestamp_ms?now-frame.timestamp_ms:0},
                {"frame_actors",frame.actors.size()},{"boxes",drawing.boxes.size()},
                {"skeleton_segments",drawing.skeleton.size()},{"head_markers",drawing.head_markers.size()},
                {"imgui_vertices",draw_data?draw_data->TotalVtxCount:0},
                {"local_camp",frame.local_camp},{"observer_or_replay",frame.observer_or_replay},
                {"camp_counts",{{"0",frame.camp_counts[0]},{"1",frame.camp_counts[1]},
                    {"2",frame.camp_counts[2]},{"3",frame.camp_counts[3]},
                    {"4",frame.camp_counts[4]},{"5",frame.camp_counts[5]},
                    {"6",frame.camp_counts[6]}}},
                {"draw_config",{{"boxes",options.draw.boxes},{"skeleton",options.draw.skeleton},
                    {"top_lines",options.draw.top_lines},{"enemy_count",options.draw.enemy_count},
                    {"free_for_all",options.draw.free_for_all},
                    {"faction",cfm::FactionSelectionName(options.draw.faction)}}},
                {"sample",{{"attempts",sample_stats.attempts},{"successes",sample_stats.successes},
                    {"ballistic_read_stage",sample.ballistic_read_stage},{"ballistic_stages",ballistic_stages},
                    {"smoke_requested_samples",sample_stats.smoke_requested_samples},
                    {"smoke_collected_samples",sample_stats.smoke_collected_samples},
                    {"ballistic_requested_samples",sample_stats.ballistic_requested_samples},
                    {"ballistic_collected_samples",sample_stats.ballistic_collected_samples},
                    {"last_ms",sample_stats.last_ms},{"max_ms",sample_stats.max_ms},
                    {"slow_reads_100ms",sample_stats.slow_reads_100ms},
                    {"mean_ms",sample_stats.attempts?sample_stats.total_ms/sample_stats.attempts:0},{"scene_ok",sample.scene_ok},
                    {"frame_committed",sample.frame_committed},{"actors",sample.actors},
                    {"alive",sample.alive},{"enemies",sample.enemies},{"attempted",sample.attempted},
                    {"ready",sample.ready},{"published",sample.published},
                    {"reject",cfm::ReaderRejectReasonName(sample.last_reject)},
                    {"scene_failure_stage",sample.scene_failure_stage}}},
                {"window",{{"elapsed_ms",elapsed},{"rendered_frames",frame_count-last_log_frame},
                    {"ballistic_stages",ballistic_stage_window},
                    {"valid_frames",window_valid},{"frames_with_pose",window_pose},{"frames_with_drawing",window_drawn},
                    {"future_drops",window_future_drops},{"stale_drops",window_stale_drops},
                    {"samples",delta(sample_stats.attempts,last_sample_stats.attempts)},
                    {"smoke_requested_samples",delta(sample_stats.smoke_requested_samples,last_sample_stats.smoke_requested_samples)},
                    {"smoke_collected_samples",delta(sample_stats.smoke_collected_samples,last_sample_stats.smoke_collected_samples)},
                    {"ballistic_requested_samples",delta(sample_stats.ballistic_requested_samples,last_sample_stats.ballistic_requested_samples)},
                    {"ballistic_collected_samples",delta(sample_stats.ballistic_collected_samples,last_sample_stats.ballistic_collected_samples)},
                    {"read_total_ms",std::max(0.0,sample_stats.total_ms-last_sample_stats.total_ms)},
                    {"slow_reads_100ms",delta(sample_stats.slow_reads_100ms,last_sample_stats.slow_reads_100ms)},
                    {"scene_ok",delta(totals.scene_ok,previous.totals.scene_ok)},
                    {"committed",delta(totals.frame_committed,previous.totals.frame_committed)},
                    {"ready",delta(totals.ready,previous.totals.ready)},
                    {"published",delta(totals.published,previous.totals.published)},
                    {"rejected",rejected}}},
                {"aim",{{"enabled",options.aim.enabled},{"effective",effective_aim.enabled},
                    {"profile_enabled",active_aim.enabled},{"max_frame_age_ms",effective_aim.max_frame_age_ms},
                    {"source",options.aim.enabled?"aim":"off"},
                    {"tracking_active",false},
                    {"gyro_ready",bool(control)&&driver.gyro_ready()},{"paused",menu.blocks_aim()},
                    {"trigger",cfm::AimTriggerName(effective_aim.trigger)},
                    {"triggered",cfm::AimTriggered(frame,effective_aim.trigger)},
                    {"part",cfm::AimPartName(effective_aim.part)},
                    {"priority",cfm::AimPriorityName(effective_aim.priority)},
                    {"weapon_profile",cfm::AimWeaponProfileName(cfm::AimConfig::ProfileFor(frame.weapon_type.value_or(cfm::WeaponType::Main)))},
                    {"radius_pixels",effective_aim.radius_pixels},{"max_distance",effective_aim.max_distance},
                    {"cover_check",effective_aim.cover_check},
                    {"smoke_check",effective_aim.smoke_check},
                    {"smoke_ready",cfm::SmokeReady(frame,now,effective_aim.max_frame_age_ms)},
                    {"smoke_volumes",frame.smoke?frame.smoke->volumes.size():0},
                    {"ballistic_aim",effective_aim.ballistic_aim},
                    {"curve_aim",effective_aim.curve_aim},
                    {"curve_active",control&&control->curve_angle_radians()!=0},
                    {"curve_angle_radians",control?control->curve_angle_radians():0},
                    {"ballistic_ready",cfm::BallisticReady(frame,now,effective_aim.max_frame_age_ms)},
                    {"ballistic_active",effective_aim.ballistic_aim&&frame.firing.value_or(false)&&bool(aim_circle_reference)},
                    {"aim_reference_x",aim_circle_reference?aim_circle_reference->x:0},
                    {"aim_reference_y",aim_circle_reference?aim_circle_reference->y:0},
                    {"recoil_pitch",frame.ballistic?frame.ballistic->recoil_degrees.x:0},
                    {"recoil_yaw",frame.ballistic?frame.ballistic->recoil_degrees.y:0},
                    {"cover_ready",bool(frame.cover)&&frame.cover->fresh(frame.world_id,frame.game_id,frame.physics_scene,now)},
                    {"target",control&&control->target()?control->target()->id:0},
                    {"range_ready",std::count_if(frame.actors.begin(),frame.actors.end(),[](const auto& a){return a.alive&&a.enemy&&std::isfinite(a.distance);})},
                    {"gyro_packets",gyro_packets},{"gyro_stops",gyro_stops},{"gyro_write_failures",gyro_write_failures},
                    {"gyro_x",gyro_x},{"gyro_y",gyro_y}}},
                {"last_reject",cfm::ReaderRejectReasonName(diagnostic.last_reject)},
                {"scene_failure_stage",sample.scene_failure_stage},
                {"read_error",state}
            };
            if(!WriteRuntimeStatus(status)&&!status_error_reported){
                std::cerr<<"无法写入运行状态文件\n";status_error_reported=true;
            }
            if(!reader)menu.set_read_message("尚未进入坐标读取，请查看上方绑定状态");
            else if(udp_source&&network_stats.state==cfm::udp::State::Waiting&&!sample.scene_ok)
                menu.set_read_message("尚未读取到对局场景，UDP 尚未启动（S01）");
            else if(udp_source&&network_stats.state!=cfm::udp::State::Ready){
                std::string message=cfm::udp::StateName(network_stats.state);
                if(network_stats.session_stage!=cfm::udp::SessionStage::NotChecked&&
                   network_stats.session_stage!=cfm::udp::SessionStage::Ready)
                    message+=" ["+std::string(cfm::udp::SessionStageName(network_stats.session_stage))+"]";
                menu.set_read_message(message);
            }
            else if(!sample.scene_ok)menu.set_read_message("等待游戏对局数据");
            else if(!sample.published)menu.set_read_message("已找到人物，等待有效坐标");
            else if(!window_drawn)menu.set_read_message("已读取人物，当前视野无可绘制数据");
            else menu.set_read_message("已读取 "+std::to_string(sample.published)+" 名人物 · 已绘制 "+
                                       std::to_string(drawing.boxes.size())+" 个方框");
            std::cout<<"fps="<<fps<<" actors="<<frame.actors.size()
                     <<" bones="<<drawing.skeleton.size()
                     <<" boxes="<<drawing.boxes.size()
                     <<" bars="<<drawing.bars.size()<<" labels="<<drawing.labels.size()
                     <<" enemies="<<enemy_count
                     <<" free_for_all="<<options.draw.free_for_all
                     <<" faction="<<cfm::FactionSelectionName(options.draw.faction)
                     <<" coordinate_mode="<<cfm::CoordinateModeName(options.coordinate_mode)
                     <<" gyro_ready="<<(control && driver.gyro_ready())
                     <<" aim_enabled="<<options.aim.enabled<<" aim_paused="<<menu.blocks_aim()
                     <<" aim_target="<<(control && control->target()?control->target()->id:0)
                     <<" aim_profile="<<cfm::AimWeaponProfileName(cfm::AimConfig::ProfileFor(frame.weapon_type.value_or(cfm::WeaponType::Main)))
                     <<" aim_part="<<cfm::AimPartName(effective_aim.part)
                     <<" aim_trigger="<<cfm::AimTriggerName(effective_aim.trigger)
                     <<" aim_priority="<<cfm::AimPriorityName(effective_aim.priority)
                     <<" cover_check="<<effective_aim.cover_check
                     <<" cover_ready="<<(frame.cover&&frame.cover->fresh(frame.world_id,frame.game_id,frame.physics_scene,now))
                     <<" cover_colliders="<<(frame.cover&&frame.cover->model?frame.cover->model->collider_count():0)
                     <<" cover_triangles="<<(frame.cover&&frame.cover->model?frame.cover->model->triangle_count():0)
                     <<" cover_hz="<<(cover_stats.successes-last_cover_stats.successes)*1000.0/elapsed
                     <<" cover_ms="<<cover_stats.last_ms
                     <<" cover_age_ms="<<(frame.cover&&now>=frame.cover->timestamp_ms?now-frame.cover->timestamp_ms:0)
                     <<" aim_point="<<(control&&control->target()?control->target()->point_name:"none")
                     <<" cover_fallback="<<(control&&control->target()?control->target()->cover_fallback:false)
                     <<" local_fire="<<(frame.firing?(*frame.firing?"1":"0"):"unknown")
                     <<" local_scope="<<(frame.scoped?(*frame.scoped?"1":"0"):"unknown")
                     <<" local_weapon="<<(frame.weapon_type?std::to_string(static_cast<int>(*frame.weapon_type)):"unknown")
                     <<" fire_pulse="<<frame.fire_pulse.value_or(0)
                     <<" aim_triggered="<<cfm::AimTriggered(frame,effective_aim.trigger)
                     <<" aim_error_px="<<(control && control->target()?control->target()->center_distance:0)
                     <<" gyro_packets="<<gyro_packets<<" gyro_stops="<<gyro_stops
                     <<" gyro_x="<<gyro_x<<" gyro_y="<<gyro_y
                     <<" valid="<<frame.valid
                     <<" sample_hz="<<(sample_stats.successes-last_sample_stats.successes)*1000.0/elapsed
                     <<" sample_ms="<<(sample_stats.total_ms-last_sample_stats.total_ms)/
                         std::max<std::uint64_t>(1,sample_stats.attempts-last_sample_stats.attempts)
                     <<" sample_age_ms="<<(frame.timestamp_ms&&now>=frame.timestamp_ms?now-frame.timestamp_ms:0)
                     <<" sample_ready="<<sample.ready<<" sample_published="<<sample.published
                     <<" sample_reject="<<cfm::ReaderRejectReasonName(sample.last_reject)
                     <<" scene_failure_stage="<<sample.scene_failure_stage
                     <<" window_drawn="<<window_drawn<<" future_drops="<<window_future_drops
                     <<" stale_drops="<<window_stale_drops
                     <<" camera_ok="<<camera_successes
                     <<" camera_changes="<<camera_changes;
            if (!state.empty()) std::cout<<" error="<<state;
            if(frame.cover&&!frame.cover->error.empty())std::cout<<" cover_error="<<frame.cover->error;
            std::cout<<'\n'<<std::flush; last_log=now; last_log_frame=frame_count;
            last_sample_stats=sample_stats; camera_successes=camera_changes=0;
            last_cover_stats=cover_stats;
            window_valid=window_pose=window_drawn=window_future_drops=window_stale_drops=0;
        }
        next_frame+=frame_period;
        const auto now_clock=std::chrono::steady_clock::now();
        if (now_clock<next_frame) std::this_thread::sleep_until(next_frame);
        else {
            // If EGL/compositor work exceeds the frame budget, do not run
            // render iterations back-to-back.  That fallback used to turn a
            // slow frame into a busy loop, starving the game and making the
            // apparent frame drops much worse.  Drop the missed slot and
            // schedule the next presentation one period from the current
            // time instead.
            next_frame=now_clock+frame_period;
        }
    }
    if(!trigger_output.set({})){std::cerr<<"TOUCH stop failed: "<<driver.error()<<'\n';result=4;}
    input.route({});foreground.enable(false);
    if (control && !control->stop()) { std::cerr<<"GYRO stop failed: "<<driver.error()<<'\n'; result=4; }
    sampler.stop();
    if(cover_sampler)cover_sampler->stop();
    input.stop();
    control.reset(); driver.detach(); graphics.close(); ImGui::DestroyContext();
    std::cout<<"frames="<<frame_count<<" frames_with_skeleton="<<drawn
             <<" gyro_packets="<<gyro_packets<<" gyro_stops="<<gyro_stops<<" exit="<<result<<'\n';
    return result;
}

int GamePid(){
    DIR* directory=::opendir("/proc");if(!directory)return 0;
    int found=0;
    while(const auto* entry=::readdir(directory)){
        const std::string name=entry->d_name;
        if(name.empty()||name.find_first_not_of("0123456789")!=std::string::npos)continue;
        std::ifstream command("/proc/"+name+"/cmdline",std::ios::binary);std::string process;
        std::getline(command,process,'\0');
        if(process=="com.tencent.tmgp.cf"){found=std::stoi(name);break;}
    }
    ::closedir(directory);return found;
}
}
int main(int argc,char** argv){
    if(argc==2&&std::string(argv[1])=="--help"){Usage();return 0;}
    if(argc==2&&std::string(argv[1])=="--surface-check")return SurfaceCheck();
    if(argc==2&&std::string(argv[1])=="--collect-diagnostics")return CollectDiagnostics();
    std::signal(SIGPIPE,SIG_IGN);
    Options options;std::string config_error;
    const auto config=cfm::LoadConfig(cfm::kConfigPath,options,config_error);
    if(!Parse(argc,argv,options)){Usage();return 1;}
    // Materialize the three independent weapon profiles after loading legacy
    // settings and parsing command-line overrides. Older config files keep a
    // single aim section; that section becomes the initial value for all
    // profiles and is then edited independently from the menu.
    options.aim.InitializeWeaponProfiles();
    std::cout<<"[版本] "<<kRevision<<'\n';
    if(config==cfm::ConfigLoad::Loaded)std::cout<<"[配置] 已恢复保存的设置\n";
    else if(config==cfm::ConfigLoad::Invalid)std::cerr<<"[配置] "<<config_error<<'\n';
    if(options.mode==Options::Mode::Demo){cfm::ReadyPipe ready;return RunOverlay(options,ready);}
    try{
        if(!options.pid)options.pid=GamePid();
        if(!options.pid){std::cerr<<"请先启动穿越火线，再运行 HUANMIE-CFM\n";return 2;}
        if(options.mode==Options::Mode::Live && !ChooseDriver(options,options.pid))return 2;
        std::cout<<"\n  1  有后台（保留终端日志）\n  2  无后台（脱离终端运行）\n";
        std::string choice;
        for(;;){std::cout<<"请选择 [1/2]："<<std::flush;if(!std::getline(std::cin,choice))return 1;
            if(choice=="1"||choice=="2")break;
            std::cout<<"请输入 1 或 2\n";}
        return cfm::LaunchChild(choice=="2",cfm::kAppDirectory,[&](cfm::ReadyPipe& ready){
            return RunOverlay(options,ready);
        });
    }catch(const std::exception& e){std::cerr<<"[启动失败] "<<e.what()<<'\n';return 6;}
}
