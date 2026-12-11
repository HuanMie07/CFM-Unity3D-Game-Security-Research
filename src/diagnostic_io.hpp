#pragma once
#include "json.hpp"
#include <cerrno>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace cfm::diagnostics {
struct StatusFile {
    nlohmann::json value=nullptr;
    const char* result="unavailable";
    int system_error=0;
};
inline bool BoundedJsonDepth(const std::string& text) {
    unsigned depth=0;bool quoted=false,escaped=false;
    for(const char c:text){
        if(quoted){if(escaped)escaped=false;else if(c=='\\')escaped=true;else if(c=='"')quoted=false;continue;}
        if(c=='"'){quoted=true;continue;}
        if(c=='{'||c=='['){if(++depth>32)return false;}
        else if(c=='}'||c==']'){if(!depth)return false;--depth;}
    }
    return depth==0&&!quoted;
}
inline StatusFile ReadStatusFile(const std::string& path) {
    StatusFile result;
    const int fd=::open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0){result.system_error=errno;return result;}
    struct stat st{};
    if(::fstat(fd,&st)){result.system_error=errno;::close(fd);return result;}
    if(!S_ISREG(st.st_mode)||st.st_size<=0||st.st_size>256*1024){
        ::close(fd);result.result="invalid_file";return result;
    }
    std::string text(static_cast<std::size_t>(st.st_size),'\0');std::size_t done=0;
    while(done<text.size()){
        const auto n=::read(fd,text.data()+done,text.size()-done);
        if(n<0&&errno==EINTR)continue;
        if(n<=0){if(n<0)result.system_error=errno;break;}
        done+=static_cast<std::size_t>(n);
    }
    ::close(fd);
    if(done!=text.size()){result.result="short_read";return result;}
    if(!BoundedJsonDepth(text)){result.result="invalid_json";return result;}
    auto parsed=nlohmann::json::parse(text,nullptr,false);
    if(!parsed.is_object()){result.result="invalid_json";return result;}
    result.value=std::move(parsed);result.result="ok";return result;
}
inline bool WriteDiagnosticFile(const std::string& path,const nlohmann::json& value,int& error) {
    error=0;
    // Exclusive temporary creation never follows or truncates another file.
    static unsigned sequence=0;
    const auto temporary=path+".tmp."+std::to_string(::getpid())+"."+std::to_string(++sequence);
    const int fd=::open(temporary.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0){error=errno;return false;}
    const auto text=value.dump(2)+"\n";std::size_t done=0;
    while(done<text.size()){
        const auto n=::write(fd,text.data()+done,text.size()-done);
        if(n<0&&errno==EINTR)continue;
        if(n<=0){error=n<0?errno:EIO;break;}
        done+=static_cast<std::size_t>(n);
    }
    if(::close(fd)&&!error)error=errno;
    if(!error&&::rename(temporary.c_str(),path.c_str()))error=errno;
    if(error)::unlink(temporary.c_str());
    return !error;
}
} // namespace cfm::diagnostics
