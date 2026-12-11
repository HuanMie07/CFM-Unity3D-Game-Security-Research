#include "../src/live_world_camera.hpp"
#include <cassert>
#include <cstring>
#include <map>

namespace {
constexpr std::uint64_t fields=0x10000,controller=0x20000,player_camera=0x30000,
    managed=0x40000,transform=0x50000,native_transform=0x60000,
    game_object=0x70000,entries=0x80000,native_camera=0x90000;
std::map<std::uint64_t,unsigned char> memory;
template<class T> void Put(std::uint64_t address,const T& value) {
    const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
    for(std::size_t i=0;i<sizeof(T);++i) memory[address+i]=bytes[i];
}
bool Read(std::uint64_t address,void* output,std::size_t size) {
    auto* bytes=static_cast<unsigned char*>(output);
    for(std::size_t i=0;i<size;++i) {
        const auto it=memory.find(address+i);
        if(it==memory.end()) return false;
        bytes[i]=it->second;
    }
    return true;
}
void Baseline(std::uint64_t count=2) {
    memory.clear();
    Put(fields+0x8,std::uint64_t{0xa0000});
    Put(fields+0x10,managed);Put(fields+0x18,player_camera);Put(fields+0x28,std::uint64_t{0});
    Put(player_camera+0x68,controller);Put(player_camera+0x100,managed);
    Put(player_camera+0x18,transform);Put(transform+0x10,native_transform);
    Put(native_transform+0x38,game_object);Put(game_object+0x38,entries);
    Put(game_object+0x48,count);
    using Component=cfm::detail::world_camera_detail::Component;
    std::array<Component,64> table{};
    table[0]={114,0,native_transform};table[1]={17,0,native_camera};
    Put(entries,table);
    Put(native_camera+0x30,managed);Put(native_camera+0x38,game_object);
}
void Success(const cfm::MemoryRead& read=Read) {
    std::uint64_t actual_managed=1,actual_native=1;
    assert(cfm::detail::ResolveWorldCameraNative(read,fields,controller,actual_managed,actual_native));
    assert(actual_managed==managed && actual_native==native_camera);
}
void Failure(const cfm::MemoryRead& read=Read,std::uint64_t cs=fields,std::uint64_t pc=controller) {
    std::uint64_t actual_managed=1,actual_native=1;
    assert(!cfm::detail::ResolveWorldCameraNative(read,cs,pc,actual_managed,actual_native));
    assert(actual_managed==0 && actual_native==0);
}
}
int main() {
    Baseline();Success();
    // The fallback must work even when managed Camera +0x10 is absent.
    assert(memory.find(managed+0x10)==memory.end());
    Baseline(64);Success();
    Baseline();Put(fields+0x10,std::uint64_t{0xb0000});Put(fields+0x28,managed);Success();
    Baseline();Put(entries,std::uint32_t{115});Success();
    Baseline();Put(fields+0x8,managed);Failure(); // Never use the first-person camera.
    Baseline();Put(player_camera+0x68,std::uint64_t{0xb0000});Failure();
    Baseline();Put(player_camera+0x100,std::uint64_t{0xb0000});Failure();
    Baseline();Put(native_camera+0x30,std::uint64_t{0xb0000});Failure();
    Baseline();Put(native_camera+0x38,std::uint64_t{0xb0000});Failure();
    Baseline();Put(entries,std::uint32_t{113});Failure(); // Exact verified Transform types only.
    Baseline();Put(entries+8,std::uint64_t{0xb0000});Failure();
    Baseline();Put(entries+16,std::uint32_t{18});Failure();
    Baseline();Put(game_object+0x48,std::uint64_t{0});Failure();
    Baseline();Put(game_object+0x48,std::uint64_t{65});Failure();
    Baseline();Failure({},fields,controller);
    for(const auto invalid:{std::uint64_t{0},std::uint64_t{0xfff8},fields+1,std::uint64_t{1}<<48}) {
        Baseline();Failure(Read,invalid,controller);Failure(Read,fields,invalid);
        Put(player_camera+0x18,invalid);Failure();
    }
    // Every read is essential; even a callback that writes partial output
    // before failing must leave both public results cleared.
    Baseline();std::size_t total_reads=0;
    Success([&](auto address,void* output,auto size) {
        ++total_reads;return Read(address,output,size);
    });
    for(std::size_t fail_at=1;fail_at<=total_reads;++fail_at) {
        std::size_t reads=0;
        Failure([&](auto address,void* output,auto size) {
            if(++reads==fail_at) {std::memset(output,0xff,size);return false;}
            return Read(address,output,size);
        });
    }
    // Invalidate each link after the first complete snapshot. Re-checking
    // only the final Camera pointer would miss these owner/table changes.
    for(const auto address:{fields+0x8,fields+0x10,fields+0x18,fields+0x28,
                           player_camera+0x68,player_camera+0x100,player_camera+0x18,
                           transform+0x10,native_transform+0x38,game_object+0x38,
                           game_object+0x48,entries+8,entries+24,
                           native_camera+0x30,native_camera+0x38}) {
        Baseline();bool changed=false;
        Failure([&](auto at,void* output,auto size) {
            const bool ok=Read(at,output,size);
            if(at==native_camera+0x38 && !changed) {
                std::uint64_t value=0;assert(Read(address,&value,sizeof(value)));
                Put(address,value+8);changed=true;
            }
            return ok;
        });
        assert(changed);
    }
    // A valid but changed table entry is still a torn snapshot.
    Baseline();bool changed=false;
    Failure([&](auto at,void* output,auto size) {
        const bool ok=Read(at,output,size);
        if(at==native_camera+0x38 && !changed) {
            Put(entries+4,std::uint32_t{1});changed=true;
        }
        return ok;
    });
    assert(changed);
    // Reject two different native Camera components claiming one managed one.
    Baseline(3);
    Put(entries+32,cfm::detail::world_camera_detail::Component{17,0,0xb0000});
    Put(0xb0000+0x30,managed);Put(0xb0000+0x38,game_object);Failure();
}
