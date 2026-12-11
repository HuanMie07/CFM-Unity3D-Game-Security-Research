#include "cfm/launcher.hpp"
#include <cassert>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
void TerminalEntry(){
    const int master=::posix_openpt(O_RDWR|O_NOCTTY);assert(master>=0);
    assert(!::grantpt(master)&&!::unlockpt(master));
    const int slave=::open(::ptsname(master),O_RDWR|O_NOCTTY);assert(slave>=0);
    termios original{};assert(!::tcgetattr(slave,&original));
    auto hidden=original;hidden.c_lflag&=~ECHO;hidden.c_lflag|=ICANON;
    assert(!::tcsetattr(slave,TCSANOW,&hidden));
    const auto line=[&](const char* value,std::size_t count){
        assert(::write(master,value,count)==static_cast<ssize_t>(count));
        pollfd pending{slave,POLLIN,0};assert(::poll(&pending,1,1000)>0);
        char text[64]{};const auto size=::read(slave,text,sizeof(text));
        assert(size==static_cast<ssize_t>(count)&&std::string(text,size)==std::string(value,count));
    };
    // Previously hidden terminals must display both a pasted card and mode.
    {
        cfm::TerminalInput terminal(slave);
        line("123456-fixture\n",15);line("2\n",2);
        pollfd pending{master,POLLIN,0};assert(::poll(&pending,1,1000)>0);
        char text[128]{};const auto size=::read(master,text,sizeof(text));assert(size>0);
        assert(std::string(text,size).find("123456-fixture")!=std::string::npos);
    }
    termios restored{};assert(!::tcgetattr(slave,&restored)&&restored.c_lflag==hidden.c_lflag);
    // Enabling echo must not discard a line pasted before the prompt.
    assert(::write(master,"ready\n",6)==6);
    {
        cfm::TerminalInput terminal(slave);
        pollfd pending{slave,POLLIN,0};assert(::poll(&pending,1,1000)>0);
        char text[16]{};assert(::read(slave,text,sizeof(text))==6&&std::string(text,6)=="ready\n");
    }
    ::tcsetattr(slave,TCSANOW,&original);::close(slave);::close(master);
}
void WaitExit(pid_t pid){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(std::chrono::steady_clock::now()<deadline){
        if(::kill(pid,0)<0)return;
        ::poll(nullptr,0,10);
    }
    // On systems where the test remains the parent, reap the exited child.
    int status=0;::waitpid(pid,&status,WNOHANG);
}
void Scenario(const std::string& directory,bool detached){
    const auto launcher=::fork();assert(launcher>=0);
    if(launcher==0){
        const auto result=cfm::LaunchChild(detached,directory,[&](cfm::ReadyPipe& ready){
            assert(::getsid(0)==::getpid());
            char input=0;assert(::read(STDIN_FILENO,&input,1)==0);
            std::ofstream(directory+"/child.pid")<<::getpid();
            std::cout<<"fixture child running\n";
            ready.ready();
            while(!std::filesystem::exists(directory+"/stop"))::poll(nullptr,0,10);
            return 0;
        });
        _exit(result);
    }
    int status=0;assert(::waitpid(launcher,&status,0)==launcher&&WIFEXITED(status)&&WEXITSTATUS(status)==0);
    pid_t child=0;std::ifstream(directory+"/child.pid")>>child;assert(child>0&&::kill(child,0)==0);
    // The launcher process has exited; its child still owns the runtime lock.
    assert(cfm::LaunchChild(detached,directory,[](cfm::ReadyPipe&){assert(false);return 0;})==5);
    if(detached){
        struct stat st{};assert(!::stat((directory+"/runtime.log").c_str(),&st)&&(st.st_mode&0777)==0600);
        std::ifstream log(directory+"/runtime.log");std::string text;std::getline(log,text);assert(text=="fixture child running");
    }else assert(!std::filesystem::exists(directory+"/runtime.log"));
    std::ofstream(directory+"/stop")<<"stop";WaitExit(child);
    assert(cfm::LaunchChild(detached,directory,[](cfm::ReadyPipe&){return 7;})==5);
}
}
int main(){
    TerminalEntry();
    char temp[]="/tmp/huanmie-launcher-XXXXXX";const auto* root=::mkdtemp(temp);assert(root);
    Scenario(std::string(root)+"/retained",false);
    Scenario(std::string(root)+"/detached",true);
    std::filesystem::remove_all(root);
    std::puts("launcher_tests: parent exit, live child, runtime lock, log modes and failed readiness passed");
}
