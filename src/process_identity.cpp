#include "cfm/process_identity.hpp"
#include <charconv>
#include <cerrno>
#include <fcntl.h>
#include <limits>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

namespace cfm {
namespace {
constexpr std::size_t MaxProcBytes=64*1024;
class FileDescriptor {
public:
    explicit FileDescriptor(int value):value_(value){}
    ~FileDescriptor(){if(value_>=0)::close(value_);}
    int get() const {return value_;}
    int release(){const int value=value_;value_=-1;return value;}
private:
    int value_;
};
bool Fail(std::string& error,const char* message){error=message;return false;}
bool Unsigned(std::string_view token,std::uint64_t& value){
    if(token.empty()||token.front()<'0'||token.front()>'9')return false;
    const auto parsed=std::from_chars(token.data(),token.data()+token.size(),value);
    return parsed.ec==std::errc{}&&parsed.ptr==token.data()+token.size();
}
bool Integer(std::string_view token){
    if(token.empty())return false;
    if(token.front()=='-'){
        std::int64_t value=0;
        const auto parsed=std::from_chars(token.data(),token.data()+token.size(),value);
        return parsed.ec==std::errc{}&&parsed.ptr==token.data()+token.size();
    }
    std::uint64_t value=0;return Unsigned(token,value);
}
bool Space(char value){return value==' '||value=='\t'||value=='\n'||value=='\r';}
bool ParseStat(const std::string& text,pid_t expected_pid,std::uint64_t& starttime,
               std::string& error){
    if(text.empty()||text.find('\0')!=std::string::npos)return Fail(error,"invalid process stat");
    const auto open=text.find('('),close=text.rfind(')');
    if(open==std::string::npos||open<2||text[open-1]!=' '||close==std::string::npos||
       close<open||close+1>=text.size()||!Space(text[close+1]))
        return Fail(error,"invalid process stat framing");
    std::uint64_t parsed_pid=0;
    if(!Unsigned(std::string_view(text).substr(0,open-1),parsed_pid)||
       !parsed_pid||parsed_pid>static_cast<std::uint64_t>(std::numeric_limits<pid_t>::max())||
       static_cast<pid_t>(parsed_pid)!=expected_pid)
        return Fail(error,"process stat PID mismatch");
    std::vector<std::string_view> fields;
    std::size_t offset=close+1;
    while(offset<text.size()&&fields.size()<20){
        while(offset<text.size()&&Space(text[offset]))++offset;
        const auto begin=offset;
        while(offset<text.size()&&!Space(text[offset]))++offset;
        if(begin<offset)fields.emplace_back(text.data()+begin,offset-begin);
    }
    // The suffix begins at field 3; starttime is field 22, index 19 here.
    if(fields.size()!=20||fields[0].size()!=1||
       std::string_view("RSDTtKWPI").find(fields[0][0])==std::string_view::npos)
        return Fail(error,"process stat missing or inactive state");
    for(std::size_t index=1;index<19;++index)
        if(!Integer(fields[index]))return Fail(error,"invalid process stat field");
    if(!Unsigned(fields[19],starttime)||!starttime)
        return Fail(error,"invalid process starttime");
    return true;
}
bool ReadAt(int directory_fd,const char* name,bool first_argument,std::string& text,
            std::string& error){
    FileDescriptor file(::openat(directory_fd,name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW));
    if(file.get()<0)return Fail(error,"process identity file unavailable");
    text.clear();
    char buffer[4096];
    for(;;){
        const auto size=::read(file.get(),buffer,sizeof(buffer));
        if(size<0){if(errno==EINTR)continue;return Fail(error,"process identity read failed");}
        if(!size)break;
        const auto count=static_cast<std::size_t>(size);
        if(text.size()+count>MaxProcBytes)return Fail(error,"process identity file too large");
        text.append(buffer,count);
        if(first_argument){
            const auto end=text.find('\0');
            if(end!=std::string::npos){text.resize(end);return true;}
        }
    }
    if(first_argument)return Fail(error,"process cmdline is empty or unterminated");
    return true;
}
bool ReadIdentity(int directory_fd,pid_t pid,const std::string& expected,
                  ProcessIdentity& identity,std::string& error){
    std::string stat,cmdline;
    std::uint64_t before=0,after=0;
    if(!ReadAt(directory_fd,"stat",false,stat,error)||!ParseStat(stat,pid,before,error)||
       !ReadAt(directory_fd,"cmdline",true,cmdline,error))return false;
    if(cmdline.empty()||cmdline!=expected)return Fail(error,"process cmdline mismatch");
    if(!ReadAt(directory_fd,"stat",false,stat,error)||!ParseStat(stat,pid,after,error))return false;
    if(before!=after)return Fail(error,"process changed during identity capture");
    identity={pid,before,std::move(cmdline)};return true;
}
}
ProcessIdentityGate::ProcessIdentityGate(int directory_fd,ProcessIdentity identity)
    :directory_fd_(directory_fd),identity_(std::move(identity)){}
ProcessIdentityGate::~ProcessIdentityGate(){::close(directory_fd_);}
std::shared_ptr<ProcessIdentityGate> ProcessIdentityGate::Capture(
    pid_t pid,const std::string& expected_cmdline,const std::string& proc_root,std::string* error){
    std::string failure;
    const auto failed=[&]() -> std::shared_ptr<ProcessIdentityGate> {
        if(error)*error=failure;
        return {};
    };
    if(pid<=0||expected_cmdline.empty()||expected_cmdline.find('\0')!=std::string::npos||
       expected_cmdline.size()>MaxProcBytes||proc_root.empty()||proc_root.find('\0')!=std::string::npos){
        failure="invalid process identity request";return failed();
    }
    FileDescriptor root(::open(proc_root.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC));
    if(root.get()<0){failure="proc root unavailable";return failed();}
    FileDescriptor directory(::openat(root.get(),std::to_string(pid).c_str(),
        O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
    if(directory.get()<0){failure="process directory unavailable";return failed();}
    ProcessIdentity identity;
    if(!ReadIdentity(directory.get(),pid,expected_cmdline,identity,failure))return failed();
    auto gate=std::shared_ptr<ProcessIdentityGate>(new ProcessIdentityGate(directory.release(),std::move(identity)));
    if(error)error->clear();
    return gate;
}
bool ProcessIdentityGate::Check(){
    if(!Alive())return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if(!Alive())return false;
    ProcessIdentity current;
    if(!ReadIdentity(directory_fd_,identity_.pid,identity_.cmdline,current,error_)||
       current.starttime_ticks!=identity_.starttime_ticks){
        if(error_.empty())error_="process starttime changed";
        alive_.store(false,std::memory_order_release);return false;
    }
    return true;
}
std::string ProcessIdentityGate::error() const {
    std::lock_guard<std::mutex> lock(mutex_);return error_;
}
}
