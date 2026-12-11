#pragma once
#include "cfm/reader.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
namespace cfm {
// CF 1.0.580.880 Unity component graph. Pawn's cached managed Transform
// may be a temporary shadow; the native owner and RTTI component entry must
// agree instead. This stores structural identity only, never coordinates.
struct PawnRootIdentity {
    std::uint64_t pawn=0,native=0,object=0,entries=0,count=0,transform=0;
    bool operator==(const PawnRootIdentity& o) const {
        return pawn==o.pawn&&native==o.native&&object==o.object&&entries==o.entries&&
            count==o.count&&transform==o.transform;
    }
};
namespace pawn_root_detail {
inline bool Pointer(std::uint64_t p){return p>=0x10000&&p<(1ULL<<48)&&(p&7)==0;}
template<class T>bool Read(const MemoryRead& read,std::uint64_t p,std::size_t off,T& out){
    out={};if(!read||!Pointer(p)||off>=(1ULL<<48)-p||sizeof(T)>(1ULL<<48)-p-off)return false;
    if(read(p+off,&out,sizeof(out)))return true;out={};return false;
}
struct Component {
    std::uint64_t type=0,address=0;
    bool operator==(const Component& o)const{return type==o.type&&address==o.address;}
};
static_assert(sizeof(Component)==16,"Unity native component entry ABI");
}
inline bool ReadPawnRootIdentity(const MemoryRead& read,std::uint64_t pawn,PawnRootIdentity& out){
    using namespace pawn_root_detail;out={};PawnRootIdentity p;p.pawn=pawn;
    if(!Read(read,pawn,0x10,p.native)||!Pointer(p.native)||
       !Read(read,p.native,0x38,p.object)||!Pointer(p.object)||
       !Read(read,p.object,0x38,p.entries)||!Pointer(p.entries)||
       !Read(read,p.object,0x48,p.count)||!p.count||p.count>256)return false;
    std::vector<Component> entries(p.count),again(p.count);
    const auto bytes=entries.size()*sizeof(Component);
    if(bytes>(1ULL<<48)-p.entries||!read(p.entries,entries.data(),bytes))return false;
    unsigned owners=0,roots=0;
    for(const auto& e:entries){
        owners+=e.address==p.native;
        const auto type=static_cast<std::uint32_t>(e.type);
        if(type>=114&&type<116){++roots;p.transform=e.address;}
    }
    std::uint64_t check=0;
    if(owners!=1||roots!=1||!Pointer(p.transform)||p.transform==p.native||
       !Read(read,p.transform,0x38,check)||check!=p.object||
       !read(p.entries,again.data(),bytes)||again!=entries||
       !Read(read,p.object,0x48,check)||check!=p.count||
       !Read(read,p.object,0x38,check)||check!=p.entries||
       !Read(read,p.native,0x38,check)||check!=p.object||
       !Read(read,pawn,0x10,check)||check!=p.native)return false;
    out=p;return true;
}
}
