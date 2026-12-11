// Temporary read-only surface/projection diagnostic. Not part of any product target.
// Reads /proc/PID/mem O_RDONLY; never initializes input, gyro, or auth backends.
#include "cfm/live_reader.hpp"
#include "cfm/platform.hpp"
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>

namespace {
volatile std::sig_atomic_t interrupted=0;
void Stop(int) { interrupted=1; }
using Clock=std::chrono::steady_clock;
std::uint64_t Milliseconds(Clock::time_point now) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
}
bool Number(const char* text,int maximum,int& value) {
    char* end=nullptr;errno=0;
    const auto result=std::strtol(text,&end,10);
    if(errno||end==text||*end||result<1||result>maximum)return false;
    value=static_cast<int>(result);return true;
}
struct ReadOnlyProcess {
    int fd=-1;
    ~ReadOnlyProcess(){if(fd>=0)::close(fd);}
    std::uint64_t open(int pid) {
        const auto root="/proc/"+std::to_string(pid);
        std::ifstream maps(root+"/maps");std::string line;
        std::uint64_t base=0;
        while(std::getline(maps,line)){
            std::istringstream row(line);std::string range,permissions,offset;
            if(!(row>>range>>permissions>>offset)||line.find("/libil2cpp.so")==std::string::npos)continue;
            char* end=nullptr;
            const auto displacement=std::strtoull(offset.c_str(),&end,16);
            if(!end||*end||displacement)continue;
            base=std::strtoull(range.c_str(),&end,16);
            if(!end||*end!='-')base=0;
            if(base)break;
        }
        if(base)fd=::open((root+"/mem").c_str(),O_RDONLY|O_CLOEXEC);
        return fd>=0?base:0;
    }
    bool read(std::uint64_t address,void* output,std::size_t size) {
        if(fd<0||address>INT64_MAX||size>16*1024*1024){std::memset(output,0,size);return false;}
        const auto count=::pread(fd,output,size,static_cast<off_t>(address));
        if(count!=static_cast<ssize_t>(size)){std::memset(output,0,size);return false;}
        return true;
    }
};
struct Graphics {
    cfm::platform::Surface native;
    EGLDisplay display=EGL_NO_DISPLAY;
    EGLSurface surface=EGL_NO_SURFACE;
    EGLContext context=EGL_NO_CONTEXT;
    bool backend=false;
    int width=0,height=0,rotation=0;
    ~Graphics(){close();}
    void close(){
        if(backend){ImGui_ImplOpenGL3_Shutdown();backend=false;}
        if(display!=EGL_NO_DISPLAY){
            eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
            if(surface!=EGL_NO_SURFACE)eglDestroySurface(display,surface);
            if(context!=EGL_NO_CONTEXT)eglDestroyContext(display,context);
            eglTerminate(display);
        }
        display=EGL_NO_DISPLAY;surface=EGL_NO_SURFACE;context=EGL_NO_CONTEXT;
        cfm::platform::destroy_surface(native);
    }
    bool open(){
        close();
        if(!cfm::platform::create_surface(native))return false;
        width=native.width;height=native.height;rotation=native.rotation;
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if(display==EGL_NO_DISPLAY||!eglInitialize(display,nullptr,nullptr))return false;
        const EGLint attributes[]={EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,
            EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_NONE};
        EGLConfig config{};EGLint count=0,format=0;
        if(!eglChooseConfig(display,attributes,&config,1,&count)||count!=1||
            !eglGetConfigAttrib(display,config,EGL_NATIVE_VISUAL_ID,&format))return false;
        if(ANativeWindow_setBuffersGeometry(native.window,0,0,format))return false;
        const EGLint context_attributes[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        context=eglCreateContext(display,config,EGL_NO_CONTEXT,context_attributes);
        surface=eglCreateWindowSurface(display,config,native.window,nullptr);
        if(context==EGL_NO_CONTEXT||surface==EGL_NO_SURFACE||
            !eglMakeCurrent(display,surface,surface,context))return false;
        eglSwapInterval(display,0);
        backend=ImGui_ImplOpenGL3_Init("#version 300 es");
        return backend;
    }
    bool refresh(){
        if(!cfm::platform::poll_surface(native))return false;
        if(native.width!=width||native.height!=height||native.rotation!=rotation)return open();
        return true;
    }
    bool present(){
        glViewport(0,0,width,height);glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);
        ImGui::Render();ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        return eglSwapBuffers(display,surface)==EGL_TRUE;
    }
};
}

int main(int argc,char** argv){
    int pid=0,seconds=0;
    if(argc!=3||!Number(argv[1],INT_MAX,pid)||!Number(argv[2],20,seconds)){
        std::fprintf(stderr,"usage: cfm-visual-check PID SECONDS(1..20)\n");return 1;
    }
    ReadOnlyProcess process;const auto base=process.open(pid);
    if(!base){std::fprintf(stderr,"read-only process/module open failed: %s\n",std::strerror(errno));return 2;}
    cfm::MemoryRead memory=[&](auto address,void* output,std::size_t size){return process.read(address,output,size);};
    cfm::GameReader reader(memory,cfm::MakeLiveProvider(memory,base));
    std::signal(SIGINT,Stop);std::signal(SIGTERM,Stop);
    ImGui::CreateContext();
    auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;
    io.Fonts->AddFontDefault();
    int result=0;
    {
        Graphics graphics;
        if(!graphics.open()){
            std::fprintf(stderr,"surface/EGL initialization failed: 0x%x\n",eglGetError());result=3;
        }else{
            const auto start=Clock::now();auto last=start,report=start;
            std::uint64_t frames=0,valid_frames=0,total=0;
            while(!interrupted&&Clock::now()-start<std::chrono::seconds(seconds)){
                const auto begin=Clock::now();
                if(!graphics.refresh()){result=4;break;}
                const float width=graphics.width,height=graphics.height;
                cfm::Frame frame;
                const bool valid=reader.read(frame,width,height,Milliseconds(begin));
                // A failed current read never reuses the previous frame.
                if(!valid)frame={};
                const auto drawing=cfm::BuildDrawing(frame,cfm::DrawConfig{});
                ++frames;++total;valid_frames+=valid;
                io.DisplaySize={width,height};io.DisplayFramebufferScale={1,1};
                io.DeltaTime=std::max(0.0001f,std::chrono::duration<float>(begin-last).count());last=begin;
                ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
                auto* canvas=ImGui::GetBackgroundDrawList();
                canvas->PushClipRect({0,0},{width,height},true);
                const auto color=IM_COL32(0,255,160,255);
                for(const auto& box:drawing.boxes)canvas->AddRect({box.min.x,box.min.y},{box.max.x,box.max.y},color,0.0f,2.0f,ImDrawFlags_None);
                for(const auto& line:drawing.skeleton)canvas->AddLine({line.from.x,line.from.y},{line.to.x,line.to.y},color,2);
                for(const auto& marker:drawing.head_markers)canvas->AddCircle({marker.center.x,marker.center.y},marker.radius,color,20,2);
                // Cyan screen-centre marks are independent of scene validity.
                canvas->AddLine({width/2-12,height/2},{width/2+12,height/2},IM_COL32(0,220,255,255),2);
                canvas->AddLine({width/2,height/2-12},{width/2,height/2+12},IM_COL32(0,220,255,255),2);
                char hud[512];
                const auto elapsed=std::chrono::duration<double>(begin-start).count();
                std::snprintf(hud,sizeof(hud),"READ-ONLY CHECK %.1f/%ds  frame=%llu  valid=%d\nviewport=%dx%d rotation=%d  actors=%zu boxes=%zu lines=%zu\n%s",
                    elapsed,seconds,static_cast<unsigned long long>(total),valid,graphics.width,graphics.height,graphics.rotation,
                    frame.actors.size(),drawing.boxes.size(),drawing.skeleton.size(),reader.error().c_str());
                canvas->AddRectFilled({24,160},{std::min(width-24,1500.0f),300},IM_COL32(0,0,0,190),5);
                canvas->AddText(nullptr,28,{40,180},IM_COL32_WHITE,hud);
                canvas->PopClipRect();
                if(!graphics.present()){std::fprintf(stderr,"present failed: 0x%x\n",eglGetError());result=5;break;}
                if(begin-report>=std::chrono::seconds(1)){
                    const auto* draw_data=ImGui::GetDrawData();
                    std::printf("visual elapsed=%.1f viewport=%dx%d rotation=%d samples=%llu ok=%llu valid=%d actors=%zu boxes=%zu lines=%zu vertices=%d indices=%d error=%s\n",
                        elapsed,graphics.width,graphics.height,graphics.rotation,static_cast<unsigned long long>(frames),
                        static_cast<unsigned long long>(valid_frames),valid,frame.actors.size(),drawing.boxes.size(),drawing.skeleton.size(),
                        draw_data->TotalVtxCount,draw_data->TotalIdxCount,reader.error().c_str());
                    std::fflush(stdout);frames=valid_frames=0;report=begin;
                }
                std::this_thread::sleep_until(begin+std::chrono::milliseconds(33));
            }
        }
    }
    ImGui::DestroyContext();
    std::printf("visual cleanup_complete result=%d\n",result);
    return result;
}
