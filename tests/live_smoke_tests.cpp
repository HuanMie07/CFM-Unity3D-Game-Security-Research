#include "../src/live_smoke.hpp"
#include <cassert>
#include <cstdio>
#include <map>
#include <set>
using namespace cfm;
namespace {
using U=std::uint64_t;
constexpr U base=0x100000,world=0x200000,game=0x210000,list=0x220000,items=0x230000,
    metadata=0x240000,type=0x250000,name=0x260003,space=0x270003,object=0x280000,
    hierarchy=0x290000,native=0x300000,owner=0x310000,transform=0x320000,
    transform_native=0x330000,collider=0x340000,derived=0x350000;
std::map<U,unsigned char> memory;
template<class T>void Put(U a,const T& v){
    const auto* bytes=reinterpret_cast<const unsigned char*>(&v);
    for(std::size_t i=0;i<sizeof(v);++i)memory[a+i]=bytes[i];
}
bool Read(U a,void* out,std::size_t n){
    auto* bytes=static_cast<unsigned char*>(out);
    for(std::size_t i=0;i<n;++i){auto it=memory.find(a+i);if(it==memory.end())return false;bytes[i]=it->second;}
    return true;
}
Frame Scene(){Frame f;f.valid=true;f.world_id=world;f.game_id=game;f.timestamp_ms=100;return f;}
bool Position(U t,Vec3& out){assert(t==transform);out={-7.07f,0.04f,21.87f};return true;}
void Setup(){
    memory.clear();
    Put(base+0x63f8c48,std::uint32_t{0xf9409a60});Put(base+0x53fdee4,std::uint32_t{0x39462668});
    Put(base+0x53fdab8,std::uint32_t{0xf9419674});Put(base+0x53fedc4,std::uint32_t{0xbd431661});
    Put(world+0x28,game);Put(game+0x130,list);Put(list+0x10,items);
    Put(list+0x18,std::int32_t{1});Put(list+0x1c,std::int32_t{2});Put(items+0x18,U{4});
    Put(items+0x20,object);Put(base+0xc7c0f60,metadata);Put(metadata,type);
    Put(type+0x10,name);Put(type+0x18,space);Put(name,"WeaponProjectile_Smoke");Put(space,"WNEngine");
    Put(type+0x104,std::uint8_t{7});Put(type+0xb0,hierarchy);Put(hierarchy+6*8,type);
    Put(object,type);Put(object+0x187,std::array<std::uint8_t,3>{1,0,1});
    Put(object+0x314,3.f);Put(object+0x2d4,3.f);Put(object+0x10,native);Put(native+0x38,owner);
    Put(object+0x300,collider);Put(object+0x328,transform);Put(transform+0x10,transform_native);
    Put(transform_native+0x38,owner);
}
void TypesAndLifecycle(){
    Setup();SmokeSnapshot out;assert(ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    assert(out.volumes.size()==1&&out.volumes[0].radius==3&&out.volumes[0].center.x==-7.07f);
    assert(out.timestamp_ms==100&&out.world_id==world&&out.game_id==game);
    const auto baseline=memory;
    Put(object,derived);Put(derived+0x104,std::uint8_t{8});Put(derived+0xb0,hierarchy);
    assert(ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out)&&out.volumes.size()==1); // subclasses
    Put(hierarchy+6*8,derived);
    assert(ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out)&&out.volumes.empty()); // ordinary projectile
    memory=baseline;Put(object+0x189,std::uint8_t{0});
    assert(ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out)&&out.volumes.empty()); // not exploded
    memory=baseline;Put(object+0x314,0.f);
    assert(ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out)&&out.volumes.empty()); // finished
    memory=baseline;Put(list+0x18,std::int32_t{0});memory.erase(base+0xc7c0f60);
    assert(ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out)&&out.volumes.empty()); // no metadata required
    memory=baseline;Put(items+0x20,U{0});
    assert(ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out)&&out.volumes.empty()); // null entry skipped by native
    memory=baseline;Put(list+0x18,std::int32_t{2});Put(items+0x28,object);
    assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out)&&out.volumes.empty()); // duplicate
}
void InvalidAndFailures(){
    Setup();SmokeSnapshot out;const auto baseline=memory;
    std::set<U> touched;
    MemoryRead recording=[&](U a,void* b,std::size_t n){touched.insert(a);return Read(a,b,n);};
    assert(ReadLiveSmokeSnapshot(recording,Position,base,Scene(),out));
    for(U fail:touched){
        MemoryRead failing=[&](U a,void* b,std::size_t n){return a!=fail&&Read(a,b,n);};
        out={1,2,3,{{{1,2,3},1}}};
        assert(!ReadLiveSmokeSnapshot(failing,Position,base,Scene(),out));
        assert(!out.world_id&&out.volumes.empty());
    }
    for(float bad:{-1.f,4.f,float(NAN),float(INFINITY)}){
        memory=baseline;Put(object+0x314,bad);assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    }
    for(float bad:{-1.f,2.f,1001.f,float(NAN),float(INFINITY)}){
        memory=baseline;Put(object+0x2d4,bad);assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    }
    for(int count:{-1,257}){memory=baseline;Put(list+0x18,count);assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));}
    memory=baseline;Put(items+0x18,U{0});assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    memory=baseline;Put(items+0x18,U{4097});assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    memory=baseline;Put(transform_native+0x38,owner+8);assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    memory=baseline;Put(object+0x300,U{0});assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    memory=baseline;Put(object+0x189,std::uint8_t{2});assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    memory=baseline;Put(type+0x104,std::uint8_t{0});assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    memory=baseline;Put(space,"NotSmoke");assert(!ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out));
    memory=baseline;assert(!ReadLiveSmokeSnapshot(Read,[](U,Vec3& p){p={NAN,0,0};return true;},base,Scene(),out));
    assert(!ReadLiveSmokeSnapshot(Read,[](U,Vec3&){return false;},base,Scene(),out));
    auto f=Scene();f.valid=false;assert(!ReadLiveSmokeSnapshot(Read,Position,base,f,out));
    assert(!ReadLiveSmokeSnapshot(Read,Position,0,f,out));
}
void RaceChecks(){
    Setup();const auto baseline=memory;SmokeSnapshot out;unsigned changes=0;
    MemoryRead transient=[&](U a,void* b,std::size_t n){
        bool ok=Read(a,b,n);if(a==object+0x314&&changes++==0)Put(object+0x314,2.f);return ok;
    };
    assert(ReadLiveSmokeSnapshot(transient,Position,base,Scene(),out));
    assert(out.volumes.size()==1&&out.volumes[0].radius==2&&changes==4); // bounded resample
    memory=baseline;changes=0;
    MemoryRead unstable=[&](U a,void* b,std::size_t n){
        if(a==list+0x1c)Put(list+0x1c,std::int32_t{int(++changes)});return Read(a,b,n);
    };
    assert(!ReadLiveSmokeSnapshot(unstable,Position,base,Scene(),out)&&changes==4&&out.volumes.empty());
    memory=baseline;changes=0;
    assert(!ReadLiveSmokeSnapshot(Read,[&](U,Vec3& p){p={float(++changes),0,0};return true;},base,Scene(),out));
    assert(changes==4);
    memory=baseline;
    MemoryRead new_game=[&](U a,void* b,std::size_t n){
        bool ok=Read(a,b,n);if(a==object+0x314)Put(world+0x28,game+8);return ok;
    };
    assert(!ReadLiveSmokeSnapshot(new_game,Position,base,Scene(),out));
    memory=baseline;assert(ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out)&&!out.volumes.empty());
    Put(list+0x18,std::int32_t{0});Put(list+0x1c,std::int32_t{3});
    assert(ReadLiveSmokeSnapshot(Read,Position,base,Scene(),out)&&out.volumes.empty()); // never retain old cloud
}
}
int main(){TypesAndLifecycle();InvalidAndFailures();RaceChecks();std::puts("live_smoke_tests: all checks passed");}
