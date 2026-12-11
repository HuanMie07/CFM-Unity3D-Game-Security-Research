#pragma once
#include <functional>
#include <string>
#include <termios.h>
namespace cfm {
// Keep card entry and mode selection visible in Android terminal frontends.
// TCSANOW preserves a pasted line already waiting in the input queue.
class TerminalInput {
public:
    explicit TerminalInput(int fd=0);
    ~TerminalInput();
    TerminalInput(const TerminalInput&)=delete;
    TerminalInput& operator=(const TerminalInput&)=delete;
private:
    int fd_;
    termios previous_{};
    bool restore_=false;
};
class ReadyPipe {
public:
    explicit ReadyPipe(int fd=-1):fd_(fd){}
    ~ReadyPipe();
    ReadyPipe(const ReadyPipe&)=delete;
    ReadyPipe& operator=(const ReadyPipe&)=delete;
    void ready();
private:
    int fd_;
};
using ChildRun=std::function<int(ReadyPipe&)>;
// Parent exits only after the child signals a successful first presentation.
// The lock is inherited by the child and survives the launcher's exit.
int LaunchChild(bool detached,const std::string& directory,const ChildRun& run);
}
