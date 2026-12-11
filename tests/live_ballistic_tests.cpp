#include "../src/live_ballistic.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <map>
#include <set>
using namespace cfm;
namespace {
using U=std::uint64_t;
constexpr U base=0x100000,world=0x200000,game=0x210000,global=0x220000,fields=0x230000,
    engine=0x240000,local=0x250000,controller=0x260000,pawn=0x270000,pc=0x280000,
    inventory=0x290000,weapon=0x300000,wc=0x310000,list=0x320000,items=0x330000,
    component=0x340000,type=0x350000,name=0x360001,space=0x370001;
std::map<U,unsigned char> mem;
template<class T>void Put(U a,const T& value){
    const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
    for(std::size_t i=0;i<sizeof(value);++i)mem[a+i]=bytes[i];
}
bool Read(U a,void* out,std::size_t n){
    auto* p=static_cast<unsigned char*>(out);
    for(std::size_t i=0;i<n;++i){auto it=mem.find(a+i);if(it==mem.end())return false;p[i]=it->second;}return true;
}
Frame Scene(){
    Frame f;f.valid=true;f.world_id=world;f.game_id=game;f.local_pawn_id=pawn;f.local_weapon_id=weapon;
    f.timestamp_ms=100;f.weapon_type=WeaponType::Main;f.firing=true;return f;
}
void Setup(){
    mem.clear();
    for(auto [rva,code]:std::array<std::pair<U,std::uint32_t>,12>{{
        {0x439626c,0xbd41c800},{0x4396270,0xbd41cc01},{0x4396274,0xbd41d002},
        {0x4396278,0xbd41d403},{0x439627c,0xd65f03c0},
        {0x41ada10,0xbd43326c},{0x41ada14,0xbd43366b},
        {0x41ada50,0x1e2c3929},{0x41ada54,0x1e2b294a},
        {0x41a2198,0x394f4000},{0x3d81c5c,0xf940ba60},{0x3d8212c,0xb94182a1}}})Put(base+rva,code);
    Put(world+0x28,game);Put(base+live_offsets::TypeInfo::GlobalEngineSlotRva,global);
    Put(global+0xa0,fields);Put(fields,engine);Put(engine+0x10,local);Put(local+0x28,controller);
    Put(controller+0x58,pawn);Put(pawn,pc);Put(pc+0x990,base+0x439626c);
    Put(pawn+0x3f8,std::uint8_t{1});Put(pawn+0x120,inventory);Put(inventory+0x40,weapon);
    Put(weapon,wc);Put(weapon+0x58,int{1});Put(weapon+0x180,int{0});Put(weapon+0x170,list);
    Put(list+0x10,items);Put(list+0x18,int{1});Put(list+0x1c,int{1});Put(items+0x18,U{4});Put(items+0x20,component);
    Put(component,type);Put(type+0x10,name);Put(type+0x18,space);Put(name,"WeaponFireComponent_Instant");Put(space,"WNEngine");
    Put(type+0x280,base+0x41ad8f8);Put(type+0x290,base+0x41adba4);Put(type+0x190,base+0x41a2198);
    Put(component+0x10,weapon);Put(component+0x28,pawn);Put(component+0x3d0,std::uint8_t{0});Put(component+0x3d8,U{0});
    Put(weapon+0x238,std::uint8_t{1});Put(weapon+0x240,int{25});
    Put(pawn+0x1c8,std::array<float,4>{0,0,0,1});Put(component+0x330,std::array<float,2>{4.3f,1});
}
void GoodAndUnknown(){
    Setup();BallisticSnapshot out;const char* stage=nullptr;
    assert(ReadLiveBallisticSnapshot(Read,base,Scene(),out,&stage)&&!std::strcmp(stage,"ready"));
    assert(out.pawn_id==pawn&&out.weapon_id==weapon&&out.component_id==component&&out.timestamp_ms==100);
    assert(out.direction.y>0&&out.direction.x>0&&out.recoil_degrees.x==4.3f);
    const auto initial=mem;
    std::set<U> touched;MemoryRead recording=[&](U a,void* b,std::size_t n){touched.insert(a);return Read(a,b,n);};
    assert(ReadLiveBallisticSnapshot(recording,base,Scene(),out));
    for(U fail:touched){
        MemoryRead failing=[&](U a,void* b,std::size_t n){return a!=fail&&Read(a,b,n);};
        assert(!ReadLiveBallisticSnapshot(failing,base,Scene(),out,&stage)&&!out.weapon_id);
        assert(stage&&std::strcmp(stage,"ready")&&std::strcmp(stage,"identity-only"));
        assert(std::any_of(kBallisticReadStages.begin(),kBallisticReadStages.end(),
            [&](const char* known){return !std::strcmp(stage,known);}));
    }
    // A different fire mode follows that mode's component, never index zero.
    Put(weapon+0x180,int{1});Put(list+0x18,int{2});Put(items+0x28,component);Put(items+0x20,U{0});
    assert(ReadLiveBallisticSnapshot(Read,base,Scene(),out));
    for(int invalid:{-1,4}){mem=initial;Put(weapon+0x180,invalid);assert(!ReadLiveBallisticSnapshot(Read,base,Scene(),out));}
    for(U where:{world+0x28,controller+0x58,inventory+0x40,component+0x10,component+0x28,
                  type+0x280,type+0x290,type+0x190,pc+0x990}){
        mem=initial;Put(where,U{0});assert(!ReadLiveBallisticSnapshot(Read,base,Scene(),out));
    }
    mem=initial;Put(component+0x3d0,std::uint8_t{1});assert(!ReadLiveBallisticSnapshot(Read,base,Scene(),out));
    mem=initial;Put(component+0x3d8,component+0x1000);assert(!ReadLiveBallisticSnapshot(Read,base,Scene(),out));
    mem=initial;Put(weapon+0x58,int{3});assert(!ReadLiveBallisticSnapshot(Read,base,Scene(),out));
    mem=initial;Put(pawn+0x3f8,std::uint8_t{0});assert(!ReadLiveBallisticSnapshot(Read,base,Scene(),out));
    mem=initial;Put(weapon+0x238,std::uint8_t{0});assert(ReadLiveBallisticSnapshot(Read,base,Scene(),out)&&!out.direction_valid);
    auto release=Scene();release.ballistic=out;assert(FireComponentReady(release,101)&&!BallisticReady(release,101));
    auto pulse=Scene();pulse.fire_pulse=1;assert(ReadLiveBallisticSnapshot(Read,base,pulse,out)&&out.direction_valid);
    for(float bad:{46.f,float(NAN),float(INFINITY)}){
        mem=initial;Put(component+0x330,bad);assert(!ReadLiveBallisticSnapshot(Read,base,Scene(),out));
    }
    mem=initial;Put(pawn+0x1c8,std::array<float,4>{});assert(!ReadLiveBallisticSnapshot(Read,base,Scene(),out));
}
void Coherence(){
    Setup();const auto initial=mem;BallisticSnapshot out;unsigned count=0;
    MemoryRead one_change=[&](U a,void* b,std::size_t n){
        bool ok=Read(a,b,n);if(a==component+0x330&&count++==0)Put(component+0x330,2.f);return ok;
    };
    assert(ReadLiveBallisticSnapshot(one_change,base,Scene(),out)&&count==4&&out.recoil_degrees.x==2);
    mem=initial;count=0;
    MemoryRead continuous=[&](U a,void* b,std::size_t n){
        if(a==weapon+0x240)Put(a,int(++count));return Read(a,b,n);
    };
    assert(ReadLiveBallisticSnapshot(continuous,base,Scene(),out)&&count==4&&out.component_id==component&&!out.direction_valid);
    auto f=Scene();f.ballistic=out;assert(FireComponentReady(f,101)&&!BallisticReady(f,101));
    assert(out.direction.x==0&&out.direction.y==0&&out.direction.z==0); // No mixed/old direction exported.
    mem=initial;count=0;
    MemoryRead recoil_race=[&](U a,void* b,std::size_t n){
        if(a==component+0x330)Put(a,float(++count));return Read(a,b,n);
    };
    assert(ReadLiveBallisticSnapshot(recoil_race,base,Scene(),out)&&count==4&&!out.direction_valid);
    mem=initial;count=0;
    MemoryRead release_race=[&](U a,void* b,std::size_t n){
        if(a==weapon+0x238)Put(a,std::uint8_t(++count%2));return Read(a,b,n);
    };
    assert(ReadLiveBallisticSnapshot(release_race,base,Scene(),out)&&count==4&&!out.direction_valid);
    // Stable binding is not a license to accept a changing component/list.
    mem=initial;count=0;
    MemoryRead identity_race=[&](U a,void* b,std::size_t n){
        if(a==list+0x1c)Put(a,int(++count));return Read(a,b,n);
    };
    assert(!ReadLiveBallisticSnapshot(identity_race,base,Scene(),out)&&!out.component_id);
    mem=initial;
    MemoryRead switched=[&](U a,void* b,std::size_t n){
        bool ok=Read(a,b,n);if(a==component+0x330)Put(inventory+0x40,weapon+0x1000);return ok;
    };
    assert(!ReadLiveBallisticSnapshot(switched,base,Scene(),out));
    mem=initial;assert(ReadLiveBallisticSnapshot(Read,base,Scene(),out));
    auto frame=Scene();frame.local_weapon_id+=0x1000;
    assert(!ReadLiveBallisticSnapshot(Read,base,frame,out)&&!out.weapon_id); // no stale weapon cache
    mem=initial;Put(component+0x330,std::array<float,2>{0,0});
    assert(ReadLiveBallisticSnapshot(Read,base,Scene(),out)&&out.direction.x==0&&out.direction.y==0&&out.direction.z==1);
}
}
int main(){GoodAndUnknown();Coherence();std::puts("live_ballistic_tests: all checks passed");}
