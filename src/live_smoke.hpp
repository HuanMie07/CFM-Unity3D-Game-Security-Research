#pragma once
#include "cfm/reader.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_set>
namespace cfm {
namespace live_smoke_detail {
using U=std::uint64_t;
inline bool Pointer(U p){return p>=0x10000&&p<(U{1}<<48)&&(p&7)==0;}
template<class T>bool Read(const MemoryRead& read,U p,std::size_t off,T& out){
    out={};if(!read||!Pointer(p)||off>=(U{1}<<48)-p||sizeof(T)>(U{1}<<48)-p-off)return false;
    if(read(p+off,&out,sizeof(out)))return true;out={};return false;
}
inline bool Finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
inline bool Equal(Vec3 a,Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
// Native CF 1.0.580.880 functions verified against live instruction bytes:
// BaseGame enumerates +0x130; Smoke.Tick gates on +0x189; region query uses
// CachedTransform (+0x328) and CURRENT radius (+0x314), not ExplodeLocation
// (observed zero) or a guessed constant radius. StopAndDeactivate is a
// configuration flag (observed 1 during active smoke), not an active bit.
inline bool Layout(const MemoryRead& read,U base){
    for(auto [rva,expected]:std::array<std::pair<U,std::uint32_t>,4>{{
        {0x63f8c48,0xf9409a60},{0x53fdee4,0x39462668},
        {0x53fdab8,0xf9419674},{0x53fedc4,0xbd431661}}}){
        std::uint32_t code=0;if(!Read(read,base,rva,code)||code!=expected)return false;
    }return true;
}
struct Item {
    U object=0,type=0,hierarchy=0,ancestor=0,native=0,owner=0,transform=0,transform_native=0,collider=0;
    std::uint8_t depth=0;
    std::array<std::uint8_t,3> flags{};
    bool smoke=false;float radius=0,maximum=0;Vec3 center{};
    bool operator==(const Item& b)const{
        return object==b.object&&type==b.type&&hierarchy==b.hierarchy&&ancestor==b.ancestor&&
            native==b.native&&owner==b.owner&&transform==b.transform&&transform_native==b.transform_native&&
            collider==b.collider&&depth==b.depth&&flags==b.flags&&smoke==b.smoke&&radius==b.radius&&
            maximum==b.maximum&&Equal(center,b.center);
    }
};
struct Capture {
    U list=0,items=0,capacity=0,metadata=0,smoke_type=0;
    std::uint8_t smoke_depth=0;std::int32_t count=0,version=0;
    std::vector<U> objects;std::vector<Item> entries;
    bool operator==(const Capture& b)const{
        return list==b.list&&items==b.items&&capacity==b.capacity&&metadata==b.metadata&&
            smoke_type==b.smoke_type&&smoke_depth==b.smoke_depth&&count==b.count&&version==b.version&&
            objects==b.objects&&entries==b.entries;
    }
};
inline bool Collect(const MemoryRead& read,const PositionResolver& position,U base,U world,U game,Capture& c){
    c={};U check=0;
    if(!Pointer(world)||!Pointer(game)||!Read(read,world,0x28,check)||check!=game||
       !Read(read,game,0x130,c.list)||!Read(read,c.list,0x10,c.items)||
       !Read(read,c.list,0x18,c.count)||c.count<0||c.count>256||
       !Read(read,c.list,0x1c,c.version)||!Read(read,c.items,0x18,c.capacity)||
       c.capacity<static_cast<U>(c.count)||c.capacity>4096)return false;
    c.objects.resize(c.count);
    if(c.count){
        const auto bytes=c.objects.size()*sizeof(U);
        if(c.items>(U{1}<<48)-0x20-bytes||!read(c.items+0x20,c.objects.data(),bytes)||
           !Read(read,base,0xc7c0f60,c.metadata)||!Read(read,c.metadata,0,c.smoke_type))return false;
        U name=0,space=0;std::array<char,sizeof("WeaponProjectile_Smoke")> n{};std::array<char,9> ns{};
        if(!Read(read,c.smoke_type,0x10,name)||!Read(read,c.smoke_type,0x18,space)||
           name<0x10000||name>(U{1}<<48)-n.size()||space<0x10000||space>(U{1}<<48)-ns.size()||
           !read(name,n.data(),n.size())||!read(space,ns.data(),ns.size())||
           std::memcmp(n.data(),"WeaponProjectile_Smoke",n.size())||std::memcmp(ns.data(),"WNEngine",ns.size())||
           !Read(read,c.smoke_type,0x104,c.smoke_depth)||!c.smoke_depth||c.smoke_depth>128)return false;
    }
    std::unordered_set<U> seen;
    for(auto object:c.objects){
        if(!object)continue;
        if(!Pointer(object)||!seen.insert(object).second)return false;
        Item item;item.object=object;
        if(!Read(read,object,0,item.type)||!Read(read,item.type,0x104,item.depth)||!item.depth||item.depth>128)return false;
        if(item.depth>=c.smoke_depth){
            if(!Read(read,item.type,0xb0,item.hierarchy)||
               !Read(read,item.hierarchy,(c.smoke_depth-1)*8,item.ancestor))return false;
            item.smoke=item.ancestor==c.smoke_type;
        }
        if(item.smoke){
            if(!Read(read,object,0x187,item.flags)||item.flags[0]>1||item.flags[2]>1)return false;
            if(item.flags[2]){
                if(!Read(read,object,0x314,item.radius)||!Read(read,object,0x2d4,item.maximum)||
                   !std::isfinite(item.radius)||!std::isfinite(item.maximum)||item.radius<0||
                   item.maximum<0||item.maximum>1000||item.radius>item.maximum)return false;
                if(item.radius>0){
                    U owner=0;
                    if(!Read(read,object,0x10,item.native)||!Read(read,item.native,0x38,item.owner)||!Pointer(item.owner)||
                       !Read(read,object,0x300,item.collider)||!Pointer(item.collider)||
                       !Read(read,object,0x328,item.transform)||!Read(read,item.transform,0x10,item.transform_native)||
                       !Read(read,item.transform_native,0x38,owner)||owner!=item.owner||
                       !position||!position(item.transform,item.center)||!Finite(item.center))return false;
                }
            }
        }
        c.entries.push_back(item);
    }
    return Read(read,world,0x28,check)&&check==game&&Read(read,game,0x130,check)&&check==c.list;
}
}
inline bool ReadLiveSmokeSnapshot(const MemoryRead& read,const PositionResolver& position,std::uint64_t base,
                                 const Frame& frame,SmokeSnapshot& out){
    using namespace live_smoke_detail;out={};
    if(!frame.valid||!Layout(read,base))return false;
    for(unsigned attempt=0;attempt<2;++attempt){
        Capture a,b;
        if(!Collect(read,position,base,frame.world_id,frame.game_id,a)||
           !Collect(read,position,base,frame.world_id,frame.game_id,b))return false;
        if(!(a==b))continue;
        SmokeSnapshot result{frame.world_id,frame.game_id,frame.timestamp_ms,{}};
        for(const auto& item:b.entries)if(item.smoke&&item.flags[2]&&item.radius>0)
            result.volumes.push_back({item.center,item.radius});
        out=std::move(result);return true;
    }return false;
}
}
