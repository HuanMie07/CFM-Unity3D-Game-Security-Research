// Independent read-only diagnostic. No game writes, gyro, input, or surface.
#include "cfm/driver.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
int fd=-1;
cfm::RtHookDriver rt;
bool rt_ready=false;
bool Ptr(std::uint64_t p){return p>=0x10000&&p<(1ULL<<48)&&(p&7)==0;}
bool Proc(std::uint64_t p,void* out,std::size_t n){
    std::memset(out,0,n); return fd>=0&&pread(fd,out,n,static_cast<off_t>(p))==static_cast<ssize_t>(n);
}
template<class T> bool Value(const char* label,std::uint64_t p,T& value){
    T remote{},again{};const bool ok=Proc(p,&value,sizeof(T));
    const bool rok=rt_ready&&rt.read(p,&remote,sizeof(T));
    const bool stable=Proc(p,&again,sizeof(T))&&std::memcmp(&value,&again,sizeof(T))==0;
    std::printf("%s address=%llx proc=%d rt=%d stable=%d equal=%d value=%llx\n",label,
        static_cast<unsigned long long>(p),ok,rok,stable,
        ok&&rok&&std::memcmp(&value,&remote,sizeof(T))==0,
        static_cast<unsigned long long>(value));
    return ok;
}
std::string Text(std::uint64_t p){
    std::array<char,128> out{};
    if(!p||!Proc(p,out.data(),out.size()-1))return "<unreadable>";
    return out.data();
}
std::uint64_t Fields(std::uint64_t base,std::uint64_t rva,const char* label){
    std::uint64_t type=0,name=0,ns=0,fields=0;
    std::string prefix=label;
    if(!Value((prefix+".slot").c_str(),base+rva,type)||!Ptr(type))return 0;
    Value((prefix+".nameptr").c_str(),type+0x10,name);
    Value((prefix+".namespaceptr").c_str(),type+0x18,ns);
    std::printf("%s.class=%s.%s\n",label,Text(ns).c_str(),Text(name).c_str());
    Value((prefix+".fields").c_str(),type+0xa0,fields);return fields;
}
std::uint64_t ModuleBase(int pid){
    char path[64]{};std::snprintf(path,sizeof(path),"/proc/%d/maps",pid);
    FILE* maps=std::fopen(path,"r");if(!maps)return 0;
    char line[2048]{};std::uint64_t result=0;
    while(std::fgets(line,sizeof(line),maps)){
        unsigned long long start=0,end=0,offset=0;char perm[8]{};
        if(std::strstr(line,"libil2cpp.so")&&std::sscanf(line,"%llx-%llx %7s %llx",&start,&end,perm,&offset)==4&&offset==0){result=start;break;}
    }
    std::fclose(maps);return result;
}
bool Link(const char* name,std::uint64_t object,std::size_t offset,std::uint64_t& value){
    if(!Ptr(object)){std::printf("%s BLOCKED parent=%llx\n",name,(unsigned long long)object);value=0;return false;}
    return Value(name,object+offset,value)&&Ptr(value);
}
void Class(const char* label,std::uint64_t object){
    std::uint64_t type=0,name=0,ns=0;
    if(!Ptr(object)||!Proc(object,&type,8)||!Ptr(type))return;
    if(!Proc(type+0x10,&name,8)||!Proc(type+0x18,&ns,8))return;
    std::printf("%s.class=%s.%s type=%llx\n",label,Text(ns).c_str(),Text(name).c_str(),(unsigned long long)type);
}
}
int main(int argc,char** argv){
    const int pid=argc>1?std::atoi(argv[1]):18722;
    char mem[64]{};std::snprintf(mem,sizeof(mem),"/proc/%d/mem",pid);fd=open(mem,O_RDONLY|O_CLOEXEC);
    if(fd<0){std::printf("open failed errno=%d\n",errno);return 2;}
    const auto base=ModuleBase(pid);
    rt_ready=rt.attach(pid);const auto rtbase=rt_ready?rt.module_base("libil2cpp.so"):0;
    std::printf("pid=%d procbase=%llx rtbase=%llx rt_ready=%d rt_error=%s\n",pid,(unsigned long long)base,(unsigned long long)rtbase,rt_ready,rt.error().c_str());
    const auto ws=Fields(base,0xcc86fc8,"WorldManager");
    const auto es=Fields(base,0xcc849c0,"GlobalEngine");
    const auto cs=Fields(base,0xcc7bc48,"PlayerCamera");
    std::uint64_t wm=0,world=0,game=0,list=0,items=0,capacity=0;
    Link("worldmanager",ws,0,wm);Link("world",wm,0x20,world);Class("world",world);
    Link("game",world,0x28,game);Class("game",game);
    Link("list",game,0x70,list);Class("list",list);
    Link("items",list,0x10,items);
    std::int32_t count=0;if(Ptr(list))Value("count",list+0x18,count);
    if(Ptr(items))Value("capacity",items+0x18,capacity);
    std::uint64_t engine=0,local=0,controller=0,localpawn=0;
    Link("engine",es,0,engine);Link("local",engine,0x10,local);Class("local",local);
    Link("controller",local,0x28,controller);Class("controller",controller);
    Link("localpawn",controller,0x58,localpawn);Class("localpawn",localpawn);
    std::int32_t camp=0;if(Ptr(local))Value("localcamp",local+0x20,camp);
    std::uint64_t camera=0,vr=0,native=0;
    Link("camera",cs,0x10,camera);Link("vr_camera",cs,0x28,vr);
    if(!camera)camera=vr;
    Link("camera_native",camera,0x10,native);
    if(Ptr(native)){
        std::array<float,32> a{},b{},c{};
        const bool ok=Proc(native+0x48,a.data(),sizeof(a));
        const bool rok=rt_ready&&rt.read(native+0x48,b.data(),sizeof(b));
        const bool stable=Proc(native+0x48,c.data(),sizeof(c))&&a==c;
        std::printf("matrices proc=%d rt=%d stable=%d equal=%d finite=%d view_affine=%g,%g,%g,%g projection=%g,%g\n",ok,rok,stable,a==b,
            std::all_of(a.begin(),a.end(),[](float x){return std::isfinite(x);}),a[3],a[7],a[11],a[15],a[16],a[21]);
        for(int row=0;row<3;++row)for(int col=row;col<3;++col){float dot=0;for(int k=0;k<3;++k)dot+=a[k*4+row]*a[k*4+col];std::printf("basis[%d,%d]=%g\n",row,col,dot);}
    }
    if(count>=0&&count<=256&&Ptr(items)){
        std::vector<std::uint64_t> pawns(count),other(count);
        const bool ok=Proc(items+0x20,pawns.data(),pawns.size()*8);
        const bool rok=rt_ready&&rt.read(items+0x20,other.data(),other.size()*8);
        std::printf("roster proc=%d rt=%d equal=%d count=%d\n",ok,rok,pawns==other,count);
        for(std::size_t i=0;i<pawns.size();++i){
            const auto pawn=pawns[i];std::printf("pawn[%zu]=%llx ptr=%d local=%d\n",i,(unsigned long long)pawn,Ptr(pawn),pawn==localpawn);
            if(Ptr(pawn)){
                Class("pawn",pawn);std::uint64_t info=0,mesh=0;std::uint8_t alive=0;
                Proc(pawn+0x418,&info,8);Proc(pawn+0x468,&mesh,8);Proc(pawn+0x3f8,&alive,1);
                std::int32_t pcamp=-1;if(Ptr(info))Proc(info+0x138,&pcamp,4);
                std::printf("pawn[%zu].info=%llx mesh=%llx alive=%u camp=%d\n",i,(unsigned long long)info,(unsigned long long)mesh,alive,pcamp);
            }
        }
    }
    std::array<std::uint32_t,6> load{};Proc(base+0x306c568,load.data(),sizeof(load));
    std::uint64_t thunk=0;std::memcpy(&thunk,load.data()+4,8);
    std::printf("getterload=%08x %08x %08x %08x thunk=%llx\n",load[0],load[1],load[2],load[3],(unsigned long long)thunk);
    if(Ptr(thunk)){
        std::uint64_t record=0,handler=0,object=0,entry=0,key=0;
        Link("protection.record",thunk,0x154,record);Link("protection.handler",record,8,handler);
        Link("protection.object",record,0x18,object);Link("protection.entry",object,0x68,entry);
        Link("protection.key",entry,0x1c08,key);
        if(Ptr(key))for(const auto offset:{0,0x20,0x28,0x38,0x48}){std::uint64_t x=0;std::string label="protection.context+"+std::to_string(offset);Value(label.c_str(),key+offset,x);}
    }
    close(fd);return 0;
}
