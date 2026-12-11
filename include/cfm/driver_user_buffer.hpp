#pragma once
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <sys/mman.h>
#include <unistd.h>

namespace cfm {
// The supplied historical RT hook checks client request/output pointers
// against a 39-bit user limit, independent of the host process' address space.
// mmap yields untagged storage; bounded hints also accommodate wider-VA apps.
// This never changes a target/game pointer and never replaces an existing map.
class DriverUserBuffer {
public:
    static constexpr std::uintptr_t kClientLimit=std::uintptr_t{1}<<39;
    DriverUserBuffer()=default;
    ~DriverUserBuffer(){if(data_)::munmap(data_,capacity_);}
    DriverUserBuffer(const DriverUserBuffer&)=delete;
    DriverUserBuffer& operator=(const DriverUserBuffer&)=delete;
    static bool Fits(std::uintptr_t address,std::size_t size) noexcept {
        return address&&size&&address<kClientLimit&&size<=kClientLimit-address;
    }
    bool Ensure(std::size_t requested) noexcept {
        error_=0;
        if(!requested||requested>=kClientLimit){error_=EINVAL;return false;}
        if(requested<=capacity_)return true;
        const long page=::sysconf(_SC_PAGESIZE);
        if(page<=0){error_=EINVAL;return false;}
        const auto unit=static_cast<std::size_t>(page);
        if(requested>kClientLimit-unit){error_=EOVERFLOW;return false;}
        const auto rounded=((requested+unit-1)/unit)*unit;
        constexpr std::array<std::uintptr_t,5> hints{{0,std::uintptr_t{1}<<35,
            std::uintptr_t{1}<<36,std::uintptr_t{1}<<37,std::uintptr_t{1}<<38}};
        for(const auto hint:hints){
            void* memory=::mmap(reinterpret_cast<void*>(hint),rounded,PROT_READ|PROT_WRITE,
                MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
            if(memory==MAP_FAILED){error_=errno;continue;}
            if(!Fits(reinterpret_cast<std::uintptr_t>(memory),rounded)){
                ::munmap(memory,rounded);error_=EADDRNOTAVAIL;continue;
            }
            if(data_)::munmap(data_,capacity_);
            data_=static_cast<unsigned char*>(memory);capacity_=rounded;error_=0;return true;
        }
        return false;
    }
    unsigned char* data() noexcept {return data_;}
    std::size_t capacity() const noexcept {return capacity_;}
    int error() const noexcept {return error_;}
private:
    unsigned char* data_=nullptr;
    std::size_t capacity_=0;
    int error_=0;
};
} // namespace cfm
