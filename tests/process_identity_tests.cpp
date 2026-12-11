#include "cfm/process_identity.hpp"
#include <atomic>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
constexpr pid_t Pid=1234;
const std::string Expected="fixture.game";
std::string Stat(pid_t pid=Pid,const std::string& start="987654",const std::string& comm="fixture",
                 char state='S'){
    std::string text=std::to_string(pid)+" ("+comm+") "+state;
    for(int field=4;field<22;++field)text+=" 0";
    return text+" "+start+" 4096 8192 0\n";
}
std::string Command(const std::string& value=Expected){return value+std::string("\0--fixture\0",11);}
void Write(const std::filesystem::path& path,const std::string& contents){
    std::ofstream file(path,std::ios::binary|std::ios::trunc);assert(file.good());
    file.write(contents.data(),static_cast<std::streamsize>(contents.size()));file.close();assert(file.good());
}
struct Fixture {
    std::filesystem::path root,directory;
    Fixture(){
        char path[]="/tmp/cfm-process-identity-XXXXXX";const auto* created=::mkdtemp(path);assert(created);
        root=created;directory=root/std::to_string(Pid);Reset();
    }
    ~Fixture(){std::filesystem::remove_all(root);}
    void Reset(){std::filesystem::create_directories(directory);Write(directory/"stat",Stat());Write(directory/"cmdline",Command());}
    std::shared_ptr<cfm::ProcessIdentityGate> Capture(std::string* error=nullptr){
        return cfm::ProcessIdentityGate::Capture(Pid,Expected,root.string(),error);
    }
};
void ValidAndMalformed(){
    Fixture fixture;std::string error="previous";auto gate=fixture.Capture(&error);
    assert(gate&&error.empty()&&gate->Alive()&&gate->Check()&&gate->error().empty());
    assert(gate->identity().pid==Pid&&gate->identity().starttime_ticks==987654&&gate->identity().cmdline==Expected);
    Write(fixture.directory/"stat",Stat(Pid,"987654","name with spaces ) and ( nested ) end"));
    assert(gate->Check());
    const std::vector<std::string> malformed={
        "",Stat(Pid+1),Stat(0),Stat(-1),"1234 fixture S 0",Stat(Pid,"0"),Stat(Pid,"-1"),
        Stat(Pid,"+1"),Stat(Pid,"18446744073709551616"),Stat(Pid,"42x"),
        Stat(Pid,"987654","fixture",'Z'),Stat(Pid,"987654","fixture",'X'),
        Stat(Pid,"987654","fixture",'x'),Stat(Pid,"987654","fixture",'?'),
        "1234 (fixture) S 0 0\n",Stat()+std::string(1,'\0'),
        "1234 (fixture) S nope"+Stat().substr(16),
        std::string(64*1024+1,'1')
    };
    for(const auto& stat:malformed){
        Write(fixture.directory/"stat",stat);error.clear();
        assert(!fixture.Capture(&error)&&!error.empty());
    }
    Write(fixture.directory/"stat",Stat(Pid,"18446744073709551615"));
    assert(fixture.Capture());
    Write(fixture.directory/"stat",Stat());
    for(const auto& cmdline:std::vector<std::string>{"",Expected,Command(Expected+".other"),
            std::string(1,'\0')+Command(),std::string(64*1024+1,'a')}){
        Write(fixture.directory/"cmdline",cmdline);assert(!fixture.Capture());
    }
    fixture.Reset();
    assert(!cfm::ProcessIdentityGate::Capture(0,Expected,fixture.root.string()));
    assert(!cfm::ProcessIdentityGate::Capture(-1,Expected,fixture.root.string()));
    assert(!cfm::ProcessIdentityGate::Capture(Pid,"",fixture.root.string()));
    assert(!cfm::ProcessIdentityGate::Capture(Pid,Expected+std::string(1,'\0'),fixture.root.string()));
    assert(!cfm::ProcessIdentityGate::Capture(Pid,Expected,""));
    assert(!cfm::ProcessIdentityGate::Capture(Pid,Expected,fixture.root.string()+std::string(1,'\0')));
    assert(!cfm::ProcessIdentityGate::Capture(Pid,Expected,(fixture.root/"missing").string()));
    assert(!cfm::ProcessIdentityGate::Capture(Pid+1,Expected,fixture.root.string()));
    for(const auto* name:{"stat","cmdline"}){
        const auto path=fixture.directory/name;
        std::filesystem::remove(path);assert(!fixture.Capture());
        const auto saved=fixture.root/(std::string(name)+".saved");
        Write(saved,std::string(name)=="stat"?Stat():Command());
        std::filesystem::create_symlink(saved,path);assert(!fixture.Capture());
        std::filesystem::remove(path);fixture.Reset();
    }
    const auto old=fixture.root/"old";std::filesystem::rename(fixture.directory,old);
    std::filesystem::create_directory_symlink(old,fixture.directory);assert(!fixture.Capture());
}
void LossAndDirectoryPin(){
    Fixture fixture;auto gate=fixture.Capture();assert(gate);
    Write(fixture.directory/"stat",Stat(Pid,"987655"));
    assert(!gate->Check()&&!gate->Alive()&&!gate->error().empty());
    fixture.Reset();assert(!gate->Check()&&!gate->Alive());
    gate=fixture.Capture();assert(gate);
    Write(fixture.directory/"cmdline",Command("fixture.other"));
    assert(!gate->Check()&&!gate->Alive());fixture.Reset();
    gate=fixture.Capture();assert(gate);
    std::filesystem::remove_all(fixture.directory);
    assert(!gate->Check()&&!gate->Alive());
    fixture.Reset();assert(!gate->Check());
    gate=fixture.Capture();assert(gate&&gate->Check());
    // A replacement PID path must not redirect reads away from the pinned old
    // directory. Real procfs invalidates its entries when the old task exits.
    const auto departed=fixture.root/"departed";
    std::filesystem::rename(fixture.directory,departed);fixture.Reset();
    Write(fixture.directory/"stat",Stat(Pid,"111"));
    assert(gate->Check());
    std::filesystem::remove(departed/"stat");
    assert(!gate->Check()&&!gate->Alive());
    auto replacement=fixture.Capture();assert(replacement&&replacement->identity().starttime_ticks==111);
    Write(fixture.directory/"stat",Stat(Pid,"111","fixture",'Z'));
    assert(!replacement->Check());
}
int Writer(const std::filesystem::path& path){
    for(int attempt=0;attempt<5000;++attempt){
        const int fd=::open(path.c_str(),O_WRONLY|O_NONBLOCK|O_CLOEXEC);
        if(fd>=0)return fd;
        assert(errno==ENXIO||errno==EINTR);::usleep(1000);
    }
    assert(false&&"identity reader did not reach cmdline");return -1;
}
void SendCommand(int fd){
    const auto command=Command();assert(::write(fd,command.data(),command.size())==static_cast<ssize_t>(command.size()));
    assert(!::close(fd));
}
void ChangedBetweenReads(){
    Fixture fixture;
    std::filesystem::remove(fixture.directory/"cmdline");
    assert(!::mkfifo((fixture.directory/"cmdline").c_str(),0600));
    std::shared_ptr<cfm::ProcessIdentityGate> captured;
    std::thread capture([&]{captured=fixture.Capture();});
    const int writer=Writer(fixture.directory/"cmdline");
    Write(fixture.directory/"stat",Stat(Pid,"987655"));SendCommand(writer);capture.join();
    assert(!captured);
    std::filesystem::remove(fixture.directory/"cmdline");fixture.Reset();
    auto gate=fixture.Capture();assert(gate);
    std::filesystem::remove(fixture.directory/"cmdline");
    assert(!::mkfifo((fixture.directory/"cmdline").c_str(),0600));
    std::atomic<bool> result{true};
    std::thread checking([&]{result.store(gate->Check());});
    const int second_writer=Writer(fixture.directory/"cmdline");
    std::vector<std::thread> waiters;
    std::atomic<int> allowed{0};
    for(int index=0;index<4;++index)waiters.emplace_back([&]{
        for(int count=0;count<20;++count)if(gate->Check())++allowed;
    });
    Write(fixture.directory/"stat",Stat(Pid,"987655"));SendCommand(second_writer);
    checking.join();for(auto& waiter:waiters)waiter.join();
    assert(!result.load()&&!allowed.load()&&!gate->Alive());
    assert(!gate->Check()&&!gate->error().empty());
}
}
int main(){
    ValidAndMalformed();LossAndDirectoryPin();ChangedBetweenReads();
    std::puts("process_identity_tests: malformed proc data, exit, PID reuse, pinned directory, capture/check race and loss latch passed");
}
