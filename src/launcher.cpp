#include "cfm/launcher.hpp"
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <iostream>
#include <poll.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace cfm {
TerminalInput::TerminalInput(int fd):fd_(fd){
    restore_=::isatty(fd_)&&::tcgetattr(fd_,&previous_)==0;
    if(restore_){
        auto visible=previous_;visible.c_lflag|=ECHO|ICANON;
        if(::tcsetattr(fd_,TCSANOW,&visible)!=0)restore_=false;
    }
}
TerminalInput::~TerminalInput(){if(restore_)::tcsetattr(fd_,TCSANOW,&previous_);}
ReadyPipe::~ReadyPipe(){if(fd_>=0)::close(fd_);}
void ReadyPipe::ready(){
    if(fd_<0)return;
    const char ok='1';ssize_t rc;
    do{rc=::write(fd_,&ok,1);}while(rc<0&&errno==EINTR);
    ::close(fd_);fd_=-1;
}
namespace {
bool Redirect(int destination,int target){
    if(destination<0)return false;
    const bool ok=::dup2(destination,target)>=0;
    if(destination!=target)::close(destination);
    return ok;
}
void Reap(pid_t pid){int status=0;while(::waitpid(pid,&status,0)<0&&errno==EINTR){}}
void StopChild(pid_t pid){
    ::kill(pid,SIGTERM);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
    while(std::chrono::steady_clock::now()<deadline){
        int status=0;const auto result=::waitpid(pid,&status,WNOHANG);
        if(result==pid||(result<0&&errno==ECHILD))return;
        ::poll(nullptr,0,25);
    }
    ::kill(pid,SIGKILL);Reap(pid);
}
}
int LaunchChild(bool detached,const std::string& directory,const ChildRun& run){
    std::error_code ec;const bool created=std::filesystem::create_directories(directory,ec);
    if(ec||(created&&::chmod(directory.c_str(),0700))){std::cerr<<"无法创建程序目录\n";return 5;}
    const auto lock_path=directory+"/runtime.lock";
    const int lock_fd=::open(lock_path.c_str(),O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
    struct stat lock_stat{};
    if(lock_fd<0||::fstat(lock_fd,&lock_stat)||!S_ISREG(lock_stat.st_mode)||::flock(lock_fd,LOCK_EX|LOCK_NB)){
        if(lock_fd>=0)::close(lock_fd);
        std::cerr<<"程序已经运行，或无法获取运行锁\n";return 5;
    }
    int pipe_fds[2];
    if(::pipe(pipe_fds)){::close(lock_fd);std::cerr<<"启动通信管道失败\n";return 5;}
    ::fcntl(pipe_fds[0],F_SETFD,FD_CLOEXEC);::fcntl(pipe_fds[1],F_SETFD,FD_CLOEXEC);
    std::cout<<std::flush;std::cerr<<std::flush;
    const auto pid=::fork();
    if(pid<0){::close(lock_fd);::close(pipe_fds[0]);::close(pipe_fds[1]);std::cerr<<"启动绘制进程失败\n";return 5;}
    if(pid==0){
        ::close(pipe_fds[0]);ReadyPipe ready(pipe_fds[1]);
        std::signal(SIGHUP,SIG_IGN);std::signal(SIGPIPE,SIG_IGN);
        if(::setsid()<0)_exit(5);
        ::umask(0077);
        if(!Redirect(::open("/dev/null",O_RDONLY),STDIN_FILENO))_exit(5);
        if(detached){
            const int log=::open((directory+"/runtime.log").c_str(),O_WRONLY|O_CREAT|O_APPEND|O_NOFOLLOW,0600);
            if(log<0||::dup2(log,STDOUT_FILENO)<0||::dup2(log,STDERR_FILENO)<0)_exit(5);
            if(log>STDERR_FILENO)::close(log);
        }
        const auto pid_text=std::to_string(::getpid())+"\n";
        if(::ftruncate(lock_fd,0)==0)::pwrite(lock_fd,pid_text.data(),pid_text.size(),0);
        std::cout.setf(std::ios::unitbuf);std::cerr.setf(std::ios::unitbuf);
        int result=5;
        try{result=run(ready);}catch(const std::exception& e){std::cerr<<"绘制进程异常："<<e.what()<<'\n';}
        // run() releases gyro, input, samplers and EGL before returning.
        std::cout<<std::flush;std::cerr<<std::flush;::close(lock_fd);_exit(result);
    }
    ::close(pipe_fds[1]);::close(lock_fd); // Closing is not LOCK_UN on the child's inherited lease.
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    bool started=false;
    while(std::chrono::steady_clock::now()<deadline){
        pollfd pending{pipe_fds[0],POLLIN,0};const auto result=::poll(&pending,1,1000);
        if(result<0&&errno==EINTR)continue;
        if(result<0)break;
        if(result>0){char state=0;const auto n=::read(pipe_fds[0],&state,1);started=n==1&&state=='1';break;}
    }
    ::close(pipe_fds[0]);
    if(!started){StopChild(pid);std::cerr<<"绘制子进程启动失败，启动器未报告成功\n";return 5;}
    std::cout<<"[启动成功] HUANMIE-CFM PID="<<pid<<'\n';
    if(detached)std::cout<<"[日志] "<<directory<<"/runtime.log\n";
    std::cout<<"[启动器退出] 绘制进程继续运行\n"<<std::flush;return 0;
}
}
