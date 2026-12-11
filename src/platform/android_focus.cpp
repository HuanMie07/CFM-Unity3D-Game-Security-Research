#include "cfm/focus.hpp"
#include <sys/wait.h>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cerrno>
namespace cfm {
namespace {
std::uint64_t Clock(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
// A timed-out child is not replaced until reaped; no unbounded waitpid and
// no accumulation of dumpsys processes on an unresponsive WindowManager.
std::string Report(pid_t& pending){
    if(pending>0){int status=0;const auto r=waitpid(pending,&status,WNOHANG);if(r==0||(r<0&&errno==EINTR))return {};pending=-1;}
    int fds[2];if(pipe2(fds,O_CLOEXEC|O_NONBLOCK))return {};
    const pid_t child=fork();
    if(child==0){
        dup2(fds[1],STDOUT_FILENO);close(fds[0]);close(fds[1]);
        const int flags=fcntl(STDOUT_FILENO,F_GETFL);if(flags>=0)fcntl(STDOUT_FILENO,F_SETFL,flags&~O_NONBLOCK);
        int null=open("/dev/null",O_WRONLY);if(null>=0){dup2(null,STDERR_FILENO);close(null);}
        execl("/system/bin/dumpsys","dumpsys","window",static_cast<char*>(nullptr));_exit(127);
    }
    close(fds[1]);if(child<0){close(fds[0]);return {};}
    const auto end=Clock()+350;std::string report;bool eof=false,reaped=false;int status=0;
    while(Clock()<end&&report.size()<1024*1024){
        pollfd p{fds[0],POLLIN,0};poll(&p,1,20);char data[8192];const auto n=read(fds[0],data,sizeof(data));
        if(n>0)report.append(data,n);else if(n==0){eof=true;break;}
        else if(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR)break;
    }
    close(fds[0]);
    while(eof&&Clock()<end){
        const auto r=waitpid(child,&status,WNOHANG);
        if(r==child){reaped=true;break;}if(r<0&&errno!=EINTR)break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if(!reaped){kill(child,SIGKILL);pending=child;}
    return eof&&reaped&&WIFEXITED(status)&&WEXITSTATUS(status)==0?report:std::string{};
}
}
struct GameForegroundMonitor::State {
    mutable std::mutex mutex;std::condition_variable cv;std::thread worker;
    bool stop=false,enabled=false,valid=false;std::uint64_t time=0,generation=0;pid_t pending=-1;
    State(){worker=std::thread([this]{
        std::unique_lock<std::mutex> lock(mutex);
        while(!stop){
            cv.wait(lock,[&]{return stop||enabled;});if(stop)break;
            const auto version=generation;
            lock.unlock();const auto begin=Clock();const auto report=Report(pending);const bool ok=GameForegroundReport(report);lock.lock();
            if(enabled&&version==generation){valid=ok;time=begin;}
            cv.wait_for(lock,std::chrono::milliseconds(150),[&]{return stop||!enabled;});
        }
    });}
    ~State(){{std::lock_guard<std::mutex> lock(mutex);stop=true;}cv.notify_all();worker.join();
        if(pending>0){kill(pending,SIGKILL);int status=0;waitpid(pending,&status,WNOHANG);}}
};
GameForegroundMonitor::GameForegroundMonitor():state_(std::make_unique<State>()){}
GameForegroundMonitor::~GameForegroundMonitor()=default;
void GameForegroundMonitor::enable(bool on){std::lock_guard<std::mutex> lock(state_->mutex);
    if(state_->enabled!=on){++state_->generation;state_->valid=false;state_->time=0;}
    state_->enabled=on;state_->cv.notify_all();}
bool GameForegroundMonitor::allowed(std::uint64_t now)const{std::lock_guard<std::mutex> lock(state_->mutex);return state_->enabled&&state_->valid&&now>=state_->time&&now-state_->time<=450;}
}
