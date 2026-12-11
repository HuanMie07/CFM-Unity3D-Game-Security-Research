#include "cfm/input.hpp"
#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <poll.h>
#include <mutex>
#include <thread>
#include <utility>
namespace cfm {
namespace {
constexpr const char* kRelayName="HUANMIE-CFM Touch Relay";
std::uint64_t Clock(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
template<std::size_t N> bool Bit(const std::array<unsigned char,N>& b,unsigned i){return i/8<N&&(b[i/8]&(1u<<(i%8)));}
bool Same(const TouchRoutingPlan& a,const TouchRoutingPlan& b){return a.enabled==b.enabled&&a.calibration==b.calibration&&a.centre.x==b.centre.x&&a.centre.y==b.centre.y&&a.radius==b.radius&&a.width==b.width&&a.height==b.height&&a.rotation==b.rotation;}
bool WriteEvents(int fd,const std::vector<TouchEvent>& events){
    if(fd<0)return false;
    std::vector<input_event> raw;raw.reserve(events.size());
    for(const auto& e:events){input_event v{};v.type=e.type;v.code=e.code;v.value=e.value;raw.push_back(v);}
    const char* p=reinterpret_cast<const char*>(raw.data());std::size_t left=raw.size()*sizeof(input_event);
    int retries=0;
    while(left){const auto n=::write(fd,p,left);if(n<0&&errno==EINTR)continue;
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK)&&retries++<3){pollfd wait{fd,POLLOUT,0};::poll(&wait,1,5);continue;}
        if(n<=0||n%sizeof(input_event))return false;p+=n;left-=n;}return true;
}
bool ToolCount(unsigned key){return key==BTN_TOOL_FINGER||key==BTN_TOOL_DOUBLETAP||key==BTN_TOOL_TRIPLETAP||key==BTN_TOOL_QUADTAP||key==BTN_TOOL_QUINTTAP;}
int CreateRelay(int source){
    const int fd=open("/dev/uinput",O_WRONLY|O_NONBLOCK|O_CLOEXEC);if(fd<0)return -1;
    const auto fail=[&](){::close(fd);return -1;};
    std::array<unsigned char,(KEY_MAX+8)/8> keys{};std::array<unsigned char,(ABS_MAX+8)/8> axes{};
    if(ioctl(source,EVIOCGBIT(EV_KEY,keys.size()),keys.data())<0||ioctl(source,EVIOCGBIT(EV_ABS,axes.size()),axes.data())<0||
       ioctl(fd,UI_SET_EVBIT,EV_KEY)<0||ioctl(fd,UI_SET_EVBIT,EV_ABS)<0||ioctl(fd,UI_SET_PROPBIT,INPUT_PROP_DIRECT)<0)return fail();
    // Type-B contact IDs are authoritative. Do not advertise unfiltered
    // legacy single-touch coordinates or physical finger-count buttons.
    for(unsigned i=0;i<=KEY_MAX;++i)if(Bit(keys,i)&&!ToolCount(i)&&ioctl(fd,UI_SET_KEYBIT,i)<0)return fail();
    if(ioctl(fd,UI_SET_KEYBIT,BTN_TOUCH)<0)return fail();
    uinput_user_dev dev{};std::snprintf(dev.name,sizeof(dev.name),"%s",kRelayName);
    dev.id.bustype=BUS_VIRTUAL;dev.id.vendor=0x4c59;dev.id.product=0x4346;dev.id.version=1;
    for(unsigned i=ABS_MT_SLOT;i<=ABS_MT_TOOL_Y;++i)if(Bit(axes,i)){
        input_absinfo info{};
        if(ioctl(source,EVIOCGABS(i),&info)<0||ioctl(fd,UI_SET_ABSBIT,i)<0)return fail();
        dev.absmin[i]=info.minimum;dev.absmax[i]=info.maximum;dev.absfuzz[i]=info.fuzz;dev.absflat[i]=info.flat;
    }
    if(::write(fd,&dev,sizeof(dev))!=sizeof(dev))return fail();
    for(unsigned i=ABS_MT_SLOT;i<=ABS_MT_TOOL_Y;++i)if(Bit(axes,i)){
        uinput_abs_setup setup{};setup.code=i;
        if(ioctl(source,EVIOCGABS(i),&setup.absinfo)<0)return fail();
        if(ioctl(fd,UI_ABS_SETUP,&setup)<0&&errno!=EINVAL&&errno!=ENOTTY)return fail();
    }
    if(ioctl(fd,UI_DEV_CREATE)<0)return fail();
    return fd;
}
}
struct InputMonitor::State {
    struct Device {int fd=-1;bool keys=false,online=true;TouchGeometry geometry{};
        std::unique_ptr<TouchDecoder> touch;std::unique_ptr<TouchFilter> filter;};
    std::vector<Device> devices;int poll=-1,wake=-1,relay=-1,source=-1;
    bool grabbed=false,route_failed=false,retry_pending=false;std::uint64_t relay_created=0,epoch=1;
    TouchRoutingPlan applied{},desired{};std::uint64_t requested_ms=0;
    std::atomic<bool> quitting{false};std::thread worker;std::mutex mutex;
    std::vector<InputAction> pending;TouchSnapshot snapshot{};std::string error;
    void push(InputAction action){
        std::lock_guard<std::mutex> lock(mutex);
        if(!pending.empty()&&action.kind==InputAction::Kind::Pointer&&action.down&&pending.back().kind==action.kind&&pending.back().down){pending.back()=action;return;}
        if(pending.size()>=512){pending.clear();pending.push_back({InputAction::Kind::Pointer,0,0,false,false});
            for(auto& d:devices)if(d.touch)d.touch->cancel();if(action.kind==InputAction::Kind::Pointer)return;}
        pending.push_back(action);
    }
    bool seed(Device& d){
        std::array<int,33> ids{},xs{},ys{};ids[0]=ABS_MT_TRACKING_ID;xs[0]=ABS_MT_POSITION_X;ys[0]=ABS_MT_POSITION_Y;
        const auto bytes=(d.geometry.slots+1)*sizeof(int);
        if(ioctl(d.fd,EVIOCGMTSLOTS(bytes),ids.data())<0||ioctl(d.fd,EVIOCGMTSLOTS(bytes),xs.data())<0||ioctl(d.fd,EVIOCGMTSLOTS(bytes),ys.data())<0)return false;
        d.filter=std::make_unique<TouchFilter>(d.geometry);
        for(int i=0;i<d.geometry.slots;++i){
            for(TouchEvent e:std::array<TouchEvent,4>{{{3,ABS_MT_SLOT,i},{3,ABS_MT_TRACKING_ID,ids[i+1]},
                {3,ABS_MT_POSITION_X,xs[i+1]},{3,ABS_MT_POSITION_Y,ys[i+1]}}})d.filter->feed(e);
        }
        d.filter->feed({0,0,0});input_absinfo slot{};
        if(ioctl(d.fd,EVIOCGABS(ABS_MT_SLOT),&slot)>=0)d.filter->feed({3,ABS_MT_SLOT,slot.value});
        return true;
    }
    void release_route(){
        if(source>=0&&devices[source].filter){
            if(grabbed)WriteEvents(relay,devices[source].filter->cancel_output());
            devices[source].filter->route({});
        }
        if(grabbed&&source>=0)ioctl(devices[source].fd,EVIOCGRAB,0);
        if(grabbed&&source>=0&&devices[source].touch)push(devices[source].touch->cancel());
        grabbed=false;applied={};
        if(relay>=0){ioctl(relay,UI_DEV_DESTROY);::close(relay);relay=-1;}++epoch;
    }
    void route_error(const char* operation){
        const std::string reason=std::string(operation)+": "+std::strerror(errno);
        release_route();route_failed=true;std::lock_guard<std::mutex> lock(mutex);error=reason;
    }
    void routing(std::uint64_t now){
        TouchRoutingPlan plan;std::uint64_t stamp;bool retry=false;
        {std::lock_guard<std::mutex> lock(mutex);plan=desired;stamp=requested_ms;retry=retry_pending;retry_pending=false;}
        if(retry){if(relay>=0||grabbed)release_route();route_failed=false;}
        if(!stamp||now<stamp||now-stamp>180){
            if(grabbed){errno=ETIMEDOUT;route_error("触摸路由心跳超时，已释放");}
            plan.enabled=false;
        }
        if(!plan.enabled){if(relay>=0||grabbed)release_route();return;}
        if(!std::isfinite(plan.width)||!std::isfinite(plan.height)||plan.width<1||plan.height<1||
           !std::isfinite(plan.radius)||plan.radius<0||!std::isfinite(plan.centre.x)||!std::isfinite(plan.centre.y)||
           plan.centre.x<0||plan.centre.x>1||plan.centre.y<0||plan.centre.y>1||plan.rotation<0||plan.rotation>3){
            if(!route_failed){errno=EINVAL;route_error("触摸区域参数无效");}return;
        }
        if(route_failed)return;
        if(source<0||!devices[source].online||!devices[source].filter){errno=ENODEV;route_error("没有可用的 Type-B 触摸屏");return;}
        auto& d=devices[source];
        if(!d.filter->snapshot().available){if(grabbed)release_route();return;}
        if(grabbed){
            if(Same(plan,applied))return;
            release_route();return; // End the old gesture before changing its destination.
        }
        if(relay<0){relay=CreateRelay(d.fd);if(relay<0){route_error("无法创建触摸转发设备");return;}relay_created=now;return;}
        // Give InputReader time to discover the temporary device, and never
        // steal a gesture which already began on the original touchscreen.
        if(now-relay_created<300||!d.filter->empty())return;
        if(ioctl(d.fd,EVIOCGRAB,1)<0){route_error("无法接管触摸区域");return;}
        grabbed=true;
        // Discard pre-grab queued reports, then query the kernel rather than
        // trusting the earlier empty snapshot. Never replay a previous tap.
        input_event discard[64];int batches=0;ssize_t bytes=0;
        do{bytes=::read(d.fd,discard,sizeof(discard));}while(bytes>0&&++batches<64);
        if(!seed(d)){route_error("无法核对触摸屏触点状态");return;}
        if(bytes>0||!d.filter->empty()){release_route();return;}
        applied=plan;d.filter->route(plan);++epoch;
        {std::lock_guard<std::mutex> lock(mutex);error.clear();}
    }
    void publish(std::uint64_t now){
        TouchSnapshot value;
        if(source>=0&&devices[source].online&&devices[source].filter)value=devices[source].filter->snapshot();
        value.timestamp_ms=now;value.epoch=epoch;value.routing=grabbed;value.calibration=grabbed&&applied.calibration;
        if(!grabbed)value.captured=false;
        std::lock_guard<std::mutex> lock(mutex);snapshot=std::move(value);
    }
    void run(){
        epoll_event ready[16]{};
        while(!quitting.load()){
            const int count=epoll_wait(poll,ready,16,8);
            if(count<0){if(errno==EINTR)continue;break;}
            for(int i=0;i<count;++i){
                const auto index=ready[i].data.u32;if(index==0)continue;
                auto& d=devices[index-1];
                if(ready[i].events&(EPOLLHUP|EPOLLERR)){
                    if(d.touch)push(d.touch->cancel());d.online=false;
                    if(int(index-1)==source)release_route();epoll_ctl(poll,EPOLL_CTL_DEL,d.fd,nullptr);continue;
                }
                input_event events[64]{};
                for(;;){
                    const ssize_t size=::read(d.fd,events,sizeof(events));
                    if(size<0){if(errno==EINTR)continue;
                        if(errno!=EAGAIN&&errno!=EWOULDBLOCK){d.online=false;if(int(index-1)==source)route_error("触摸设备读取失败");}
                        break;
                    }
                    if(!size||size%sizeof(input_event)){d.online=false;if(int(index-1)==source){errno=EIO;route_error("触摸事件流中断");}break;}
                    for(std::size_t k=0;k<static_cast<std::size_t>(size)/sizeof(input_event);++k){const auto& e=events[k];
                        if(d.keys&&e.type==EV_KEY&&e.value==1&&(e.code==KEY_VOLUMEUP||e.code==KEY_VOLUMEDOWN))
                            push({InputAction::Kind::Menu,0,0,false,e.code==KEY_VOLUMEUP});
                        if(d.touch)for(auto a:d.touch->feed(e.type,e.code,e.value))push(a);
                        if(d.filter){auto out=d.filter->feed({e.type,e.code,e.value});
                            if(grabbed&&!out.empty()&&!WriteEvents(relay,out))route_error("触摸转发失败");
                            if(e.type==EV_SYN&&e.code==SYN_DROPPED){release_route();++epoch;}
                        }
                    }
                }
                if(d.filter&&!d.filter->snapshot().available){
                    // After lost reports use authoritative slot state. Existing
                    // fingers are observed, never retroactively captured.
                    seed(d);if(d.touch)push(d.touch->cancel());++epoch;
                }
            }
            routing(Clock());publish(Clock());
        }
        release_route();std::lock_guard<std::mutex> lock(mutex);snapshot={};
    }
    void close(){
        quitting.store(true);
        if(worker.joinable()){const std::uint64_t one=1;if(wake>=0){auto ignored=::write(wake,&one,sizeof(one));(void)ignored;}worker.join();}
        release_route();for(auto& d:devices)if(d.fd>=0)::close(d.fd);devices.clear();source=-1;
        if(poll>=0)::close(poll);if(wake>=0)::close(wake);poll=wake=-1;
        std::lock_guard<std::mutex> lock(mutex);pending.clear();snapshot={};desired={};requested_ms=0;error.clear();retry_pending=false;
    }
};
InputMonitor::InputMonitor():state_(std::make_unique<State>()){}
InputMonitor::~InputMonitor(){stop();}
void InputMonitor::stop(){state_->close();}
InputMonitor::Status InputMonitor::start(){
    stop();Status status;auto& s=*state_;s.quitting.store(false);s.route_failed=false;
    s.poll=epoll_create1(EPOLL_CLOEXEC);s.wake=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
    if(s.poll<0||s.wake<0){s.close();return status;}
    epoll_event stop_event{};stop_event.events=EPOLLIN;stop_event.data.u32=0;
    if(epoll_ctl(s.poll,EPOLL_CTL_ADD,s.wake,&stop_event)<0){s.close();return status;}
    DIR* dir=opendir("/dev/input");if(!dir){s.close();return status;}
    while(const auto* entry=readdir(dir)){
        if(std::strncmp(entry->d_name,"event",5))continue;
        const std::string path=std::string("/dev/input/")+entry->d_name;const int fd=open(path.c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC);if(fd<0)continue;
        char name[128]{};ioctl(fd,EVIOCGNAME(sizeof(name)),name);if(!std::strcmp(name,kRelayName)){::close(fd);continue;}
        State::Device d;d.fd=fd;std::array<unsigned char,(KEY_MAX+8)/8> keys{};
        if(ioctl(fd,EVIOCGBIT(EV_KEY,keys.size()),keys.data())>=0)d.keys=Bit(keys,KEY_VOLUMEUP)||Bit(keys,KEY_VOLUMEDOWN);
        std::array<unsigned char,(ABS_MAX+8)/8> axes{};std::array<unsigned char,(INPUT_PROP_MAX+8)/8> properties{};input_absinfo x{},y{},slots{};
        if(status.touchscreens==0&&ioctl(fd,EVIOCGBIT(EV_ABS,axes.size()),axes.data())>=0&&
           ioctl(fd,EVIOCGPROP(properties.size()),properties.data())>=0&&Bit(properties,INPUT_PROP_DIRECT)&&
           Bit(axes,ABS_MT_POSITION_X)&&Bit(axes,ABS_MT_POSITION_Y)&&Bit(axes,ABS_MT_TRACKING_ID)&&Bit(axes,ABS_MT_SLOT)&&
           ioctl(fd,EVIOCGABS(ABS_MT_POSITION_X),&x)>=0&&ioctl(fd,EVIOCGABS(ABS_MT_POSITION_Y),&y)>=0&&
           ioctl(fd,EVIOCGABS(ABS_MT_SLOT),&slots)>=0&&x.maximum>x.minimum&&y.maximum>y.minimum&&slots.minimum==0&&slots.maximum<32){
            d.geometry={x.minimum,x.maximum,y.minimum,y.maximum,slots.maximum+1};
            d.touch=std::make_unique<TouchDecoder>(x.minimum,x.maximum,y.minimum,y.maximum,slots.maximum+1);
            s.seed(d);
        }
        if(!d.keys&&!d.touch){::close(fd);continue;}
        epoll_event event{};event.events=EPOLLIN;event.data.u32=s.devices.size()+1;
        if(epoll_ctl(s.poll,EPOLL_CTL_ADD,fd,&event)<0){::close(fd);continue;}
        if(d.touch)s.source=s.devices.size();status.keys+=d.keys;status.touchscreens+=bool(d.touch);
        std::printf("input observer %s name=%s keys=%d touch=%d mode=read-only\n",path.c_str(),name,d.keys,bool(d.touch));
        s.devices.push_back(std::move(d));
    }
    closedir(dir);if(s.devices.empty()){s.close();return status;}
    s.worker=std::thread([&s]{s.run();});status.running=true;return status;
}
std::vector<InputAction> InputMonitor::drain(){std::lock_guard<std::mutex> lock(state_->mutex);std::vector<InputAction> a;a.swap(state_->pending);return a;}
void InputMonitor::route(const TouchRoutingPlan& p){std::lock_guard<std::mutex> lock(state_->mutex);state_->desired=p;state_->requested_ms=Clock();}
void InputMonitor::retry_routing(){std::lock_guard<std::mutex> lock(state_->mutex);state_->error.clear();state_->retry_pending=true;}
TouchSnapshot InputMonitor::touch_snapshot(){std::lock_guard<std::mutex> lock(state_->mutex);return state_->snapshot;}
std::string InputMonitor::routing_error(){std::lock_guard<std::mutex> lock(state_->mutex);return state_->error;}
}
