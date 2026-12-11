#include "cfm/coordinate_mode.hpp"
#include "cfm/live_offsets.hpp"
#include "cfm/live_reader.hpp"
#include "cfm/udp_live.hpp"
#include "cfm/selected_driver.hpp"
#include "../src/live_protected_fields.hpp"
#include "../src/live_world_camera.hpp"
#ifdef CFM_HAS_NATIVE_PARADISE
#include "cfm/paradise_native.hpp"
#endif
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <utility>
#if defined(__linux__)
#include <sys/stat.h>
#endif

namespace {
using Clock=std::chrono::steady_clock;
using cfm::MemoryRead;
using U64=std::uint64_t;
bool Number(const char* text,int minimum,int maximum,int& value) {
    char* end=nullptr;errno=0;const auto parsed=std::strtol(text,&end,10);
    if(errno||end==text||*end||parsed<minimum||parsed>maximum)return false;
    value=static_cast<int>(parsed);return true;
}
void Usage() {
    std::fprintf(stderr,"coordinate_trace --driver paradise PID SECONDS [--mode none|algorithm|udp] [--faction defender|infiltrator] [--width PIXELS] [--height PIXELS] [--compact]\n");
}
template<class T> bool Read(const MemoryRead& read,U64 pointer,std::size_t offset,T& out) {
    return cfm::protected_fields_detail::Read(read,pointer,offset,out);
}
std::string Text(const MemoryRead& read,U64 address) {
    // UTF-8 strings are byte-addressed and need no pointer alignment.
    if(address<0x10000||address>=(1ULL<<48))return "<invalid>";
    std::string result;
    for(unsigned i=0;i<80;++i){
        if(address+i>=(1ULL<<48))return result+"<invalid>";
        char ch=0;if(!read(address+i,&ch,1))return result+"<short-read>";
        if(!ch)return result;
        result.push_back(ch>=32&&ch<127?ch:'?');
    }
    return result+"<truncated>";
}
bool TargetExited(int pid) {
#if defined(__linux__)
    const auto path=std::string("/proc/")+std::to_string(pid);
    struct stat state{};
    if(::stat(path.c_str(),&state)==0)return false;
    return errno==ENOENT||errno==ENOTDIR;
#else
    (void)pid;return false;
#endif
}
U64 Static(const MemoryRead& read,U64 base,U64 rva,const char* expected) {
    using namespace cfm::live_offsets;
    U64 klass=0,name=0,space=0,fields=0;
    const bool a=Read(read,base,rva,klass),b=Read(read,klass,Class::Name,name),
        c=Read(read,klass,Class::Namespace,space),d=Read(read,klass,Class::StaticFields,fields);
    std::printf("static expected=%s slot=0x%llx class=0x%llx name=%s namespace=%s fields=0x%llx read_ok=%d%d%d%d\n",
        expected,static_cast<unsigned long long>(base+rva),static_cast<unsigned long long>(klass),
        Text(read,name).c_str(),Text(read,space).c_str(),static_cast<unsigned long long>(fields),a,b,c,d);
    return d?fields:0;
}
void PrintRawActor(const MemoryRead& read,U64 pawn,const char* label) {
    using namespace cfm::live_offsets;
    U64 info=0,transform=0,mesh=0;int camp=0;std::uint8_t alive=0;cfm::Vec3 position;
    const bool pi=Read(read,pawn,Field::PawnPlayerInfo,info),pc=Read(read,info,Field::PlayerInfoCamp,camp),
        pa=Read(read,pawn,Field::PawnAlive,alive),pt=Read(read,pawn,0x18,transform),
        pm=Read(read,pawn,Field::PawnMesh,mesh),xyz=pt&&cfm::ReadTransformPosition(read,transform,position);
    std::printf("raw_actor label=%s pawn=0x%llx info=0x%llx camp=%d alive=%u transform=0x%llx mesh=0x%llx read_ok=%d%d%d%d%d root_valid=%d root=(%.6f,%.6f,%.6f)\n",
        label,static_cast<unsigned long long>(pawn),static_cast<unsigned long long>(info),camp,alive,
        static_cast<unsigned long long>(transform),static_cast<unsigned long long>(mesh),pi,pc,pa,pt,pm,xyz,
        position.x,position.y,position.z);
}
template<std::size_t N> void Words(const MemoryRead& read,U64 address,const char* label) {
    std::array<std::uint32_t,N> words{};const bool ok=Read(read,address,0,words);
    std::printf("words label=%s address=0x%llx read_ok=%d values=",label,static_cast<unsigned long long>(address),ok);
    for(auto word:words)std::printf("%08x,",word);
    std::putchar('\n');
}
void NativeCamera(const MemoryRead& read,U64 native,const char* label) {
    U64 managed=0,owner=0;std::array<float,32> matrices{};std::array<unsigned char,8> flags{};
    const bool a=Read(read,native,0x30,managed),b=Read(read,native,0x38,owner),
        c=Read(read,native,0x48,matrices),d=Read(read,native,0x520,flags);
    std::printf("camera_native label=%s native=0x%llx managed=0x%llx owner=0x%llx read_ok=%d%d%d%d flags=",label,
        static_cast<unsigned long long>(native),static_cast<unsigned long long>(managed),static_cast<unsigned long long>(owner),a,b,c,d);
    for(auto flag:flags)std::printf("%02x",flag);
    std::printf(" matrices=");for(auto value:matrices)std::printf("%.6f,",value);std::putchar('\n');
}
void RawCamera(const MemoryRead& read,U64 fields,U64 controller,U64 candidate) {
    U64 fp=0,world=0,vr=0,player=0,pc_controller=0,managed=0,transform=0,native_transform=0,object=0,entries=0,count=0,native=0;
    const bool a=Read(read,fields,8,fp),b=Read(read,fields,0x10,world),c=Read(read,fields,0x28,vr),
        d=Read(read,fields,0x18,player),e=Read(read,player,0x68,pc_controller),f=Read(read,player,0x100,managed),
        g=Read(read,player,0x18,transform),h=Read(read,transform,0x10,native_transform),
        i=Read(read,native_transform,0x38,object),j=Read(read,object,0x38,entries),k=Read(read,object,0x48,count),
        n=Read(read,candidate,0x10,native);
    std::printf("camera_fallback fields=0x%llx firstperson=0x%llx world=0x%llx vr=0x%llx playercamera=0x%llx pc_controller=0x%llx expected_controller=0x%llx managed=0x%llx transform=0x%llx native_transform=0x%llx object=0x%llx entries=0x%llx count=%llu read_ok=%d%d%d%d%d%d%d%d%d%d%d%d\n",
        static_cast<unsigned long long>(fields),static_cast<unsigned long long>(fp),static_cast<unsigned long long>(world),
        static_cast<unsigned long long>(vr),static_cast<unsigned long long>(player),static_cast<unsigned long long>(pc_controller),
        static_cast<unsigned long long>(controller),static_cast<unsigned long long>(managed),static_cast<unsigned long long>(transform),
        static_cast<unsigned long long>(native_transform),static_cast<unsigned long long>(object),static_cast<unsigned long long>(entries),
        static_cast<unsigned long long>(count),a,b,c,d,e,f,g,h,i,j,k,n);
    if(n)NativeCamera(read,native,"managed-slot");
    if(j&&k&&count<=64){
        for(U64 index=0;index<count;++index){
            cfm::detail::world_camera_detail::Component component;
            const bool ok=::Read(read,entries,static_cast<std::size_t>(index)*16,component);
            std::printf("camera_component index=%llu type=%u reserved=0x%x native=0x%llx read_ok=%d\n",
                static_cast<unsigned long long>(index),component.type,component.reserved,static_cast<unsigned long long>(component.native),ok);
            if(ok&&component.type==17)NativeCamera(read,component.native,"component");
        }
    }
    U64 recovered_managed=0,recovered_native=0;
    const bool recovered=cfm::detail::ResolveWorldCameraNative(read,fields,controller,recovered_managed,recovered_native);
    std::printf("camera_strict_fallback ok=%d managed=0x%llx native=0x%llx\n",recovered,
        static_cast<unsigned long long>(recovered_managed),static_cast<unsigned long long>(recovered_native));
}
void RawChain(const MemoryRead& read,U64 base) {
    using namespace cfm::live_offsets;
    const U64 ws=Static(read,base,TypeInfo::WorldManagerSlotRva,"WorldManager"),
        es=Static(read,base,TypeInfo::GlobalEngineSlotRva,"GlobalEngine"),
        cs=Static(read,base,TypeInfo::PlayerCameraSlotRva,"PlayerCamera");
    U64 wm=0,world=0,game=0,list=0,engine=0,local=0,controller=0,pawn=0,cam=0,vr=0,native=0;
    int camp=0;
    const bool a=Read(read,ws,Static::WorldManagerInstance,wm),b=Read(read,wm,Field::WorldManagerGameWorld,world),
        c=Read(read,world,Field::BaseWorldGame,game),d=Read(read,game,Field::BaseGameAllPlayerPawns,list),
        e=Read(read,es,Static::GlobalEngineInstance,engine),f=Read(read,engine,Field::BaseEngineLocalPlayer,local),
        g=Read(read,local,Field::LocalPlayerController,controller),h=Read(read,controller,Field::ControllerPawn,pawn),
        i=Read(read,local,Field::LocalPlayerCamp,camp),j=Read(read,cs,Static::WorldCamera,cam),
        k=Read(read,cs,Static::VRMainCamera,vr),n=Read(read,cam?cam:vr,0x10,native);
    std::printf("chain wm=0x%llx world=0x%llx game=0x%llx raw_list=0x%llx engine=0x%llx local=0x%llx controller=0x%llx localpawn=0x%llx camp=%d camera=0x%llx vr_camera=0x%llx camera_native=0x%llx read_ok=%d%d%d%d%d%d%d%d%d%d%d%d\n",
        static_cast<unsigned long long>(wm),static_cast<unsigned long long>(world),static_cast<unsigned long long>(game),
        static_cast<unsigned long long>(list),static_cast<unsigned long long>(engine),static_cast<unsigned long long>(local),
        static_cast<unsigned long long>(controller),static_cast<unsigned long long>(pawn),camp,
        static_cast<unsigned long long>(cam),static_cast<unsigned long long>(vr),static_cast<unsigned long long>(native),a,b,c,d,e,f,g,h,i,j,k,n);
    RawCamera(read,cs,controller,cam?cam:vr);
    U64 unvalidated_bridge=0;
    std::array<std::uint32_t,7> entry{};
    if(Read(read,base,cfm::protected_fields_detail::kAllPawnsRva,entry)){
        const auto entry_address=base+cfm::protected_fields_detail::kAllPawnsRva;
        Words<7>(read,entry_address,"AllPawns-entry");
        if(entry[2]==0x58000050&&entry[3]==0xd61f0200){
            U64 thunk=0,handler=0,owner=0,first=0,second=0,bridge=0;
            std::memcpy(&thunk,entry.data()+4,8);
            Words<64>(read,thunk,"AllPawns-thunk");
            const bool h=Read(read,thunk,0xa0,handler),o=thunk>=8&&Read(read,thunk-8,0,owner),
                f=Read(read,owner,0x10,first),s=Read(read,first,0x10,second),br=Read(read,second,0,bridge);
            std::printf("unvalidated_route thunk=0x%llx handler=0x%llx owner=0x%llx first=0x%llx second=0x%llx bridge=0x%llx read_ok=%d%d%d%d%d\n",
                static_cast<unsigned long long>(thunk),static_cast<unsigned long long>(handler),static_cast<unsigned long long>(owner),
                static_cast<unsigned long long>(first),static_cast<unsigned long long>(second),static_cast<unsigned long long>(bridge),h,o,f,s,br);
            if(br)unvalidated_bridge=bridge;
            if(h)Words<60>(read,handler,"AllPawns-handler");
        }
    }
    cfm::ProtectedFieldsSnapshot route;
    const bool route_ok=cfm::protected_fields_detail::Route(read,base,route);
    std::printf("protected_route ok=%d active=%d thunk=0x%llx handler=0x%llx owner=0x%llx first=0x%llx second=0x%llx bridge=0x%llx\n",
        route_ok,route.active,static_cast<unsigned long long>(route.route[0]),static_cast<unsigned long long>(route.route[1]),
        static_cast<unsigned long long>(route.route[2]),static_cast<unsigned long long>(route.route[3]),
        static_cast<unsigned long long>(route.route[4]),static_cast<unsigned long long>(route.route[5]));
    const bool validated_bridge=route_ok&&route.active;
    if(!validated_bridge&&cfm::protected_fields_detail::Pointer(unvalidated_bridge))route.route[5]=unvalidated_bridge;
    if(validated_bridge||cfm::protected_fields_detail::Pointer(unvalidated_bridge)){
        std::printf("protected_bridge metadata_validation=%s\n",validated_bridge?"route-validated":"unvalidated-raw");
        std::array<std::uint8_t,0x520> bridge{};
        if(Read(read,route.route[5],0,bridge)){
            const auto field=cfm::protected_fields_detail::Field<U64>(bridge,0x4f0),
                original=cfm::protected_fields_detail::Field<U64>(bridge,0x4f8),
                alias=cfm::protected_fields_detail::Field<U64>(bridge,0x500),
                flags=cfm::protected_fields_detail::Field<U64>(bridge,0x508),
                count=cfm::protected_fields_detail::Field<U64>(bridge,0x118);
            U64 current=0,recovered=0;const bool rc=read(field,&current,8),rr=Read(read,original,Field::BaseGameAllPlayerPawns,recovered);
            std::printf("protected_roster field=0x%llx original_container=0x%llx alias=0x%llx flags=0x%llx current=0x%llx recovered_list=0x%llx count=%llu read_ok=%d%d\n",
                static_cast<unsigned long long>(field),static_cast<unsigned long long>(original),static_cast<unsigned long long>(alias),
                static_cast<unsigned long long>(flags),static_cast<unsigned long long>(current),static_cast<unsigned long long>(recovered),
                static_cast<unsigned long long>(count),rc,rr);
            if(rr)list=recovered;
            for(std::size_t index=0;index<std::min<U64>(count,6);++index){
                const auto offset=0x120+index*0x28;
                const U64 rp=cfm::protected_fields_detail::Field<U64>(bridge,offset),
                    rf=cfm::protected_fields_detail::Field<U64>(bridge,offset+8),
                    ro=cfm::protected_fields_detail::Field<U64>(bridge,offset+16),
                    ra=cfm::protected_fields_detail::Field<U64>(bridge,offset+24),
                    fl=cfm::protected_fields_detail::Field<U64>(bridge,offset+32);
                U64 value=0;const bool ok=read(rf,&value,8);
                std::printf("protected_info index=%zu pawn=0x%llx field=0x%llx original=0x%llx alias=0x%llx flags=0x%llx current=0x%llx read_ok=%d state=%s\n",
                    index,static_cast<unsigned long long>(rp),static_cast<unsigned long long>(rf),static_cast<unsigned long long>(ro),
                    static_cast<unsigned long long>(ra),static_cast<unsigned long long>(fl),static_cast<unsigned long long>(value),ok,
                    !ok?"short-read":value==ra?"alias":value==ro?"original":"unknown");
                PrintRawActor(read,rp,"protected-record");
            }
        }else std::puts("protected_bridge read_ok=0");
    }
    U64 items=0,capacity=0;int count=0;
    const bool li=Read(read,list,List::Items,items),lc=Read(read,list,List::Size,count),la=Read(read,items,Array::Length,capacity);
    std::printf("roster list=0x%llx items=0x%llx count=%d capacity=%llu read_ok=%d%d%d\n",
        static_cast<unsigned long long>(list),static_cast<unsigned long long>(items),count,static_cast<unsigned long long>(capacity),li,lc,la);
    if(li&&lc&&la&&count>=0&&count<=256&&capacity>=static_cast<U64>(count)&&capacity<=4096){
        for(int index=0;index<std::min(count,16);++index){
            U64 value=0;const bool ok=Read(read,items,Array::Data+static_cast<std::size_t>(index)*8,value);
            std::printf("roster_item index=%d raw=0x%llx read_ok=%d pointer_form=%d\n",index,
                static_cast<unsigned long long>(value),ok,cfm::protected_fields_detail::Pointer(value));
            if(value&&value!=pawn&&cfm::protected_fields_detail::Pointer(value))PrintRawActor(read,value,"roster-raw");
        }
    }
    if(pawn)PrintRawActor(read,pawn,"local");
}
void Point(const char* label,bool valid,const cfm::Vec3& value,const cfm::Frame& frame) {
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const auto projected=valid?cfm::Project(frame.view_projection,value,frame.width,frame.height):std::nullopt;
    const auto& m=frame.view_projection.v;
    const float w=valid?m[12]*value.x+m[13]*value.y+m[14]*value.z+m[15]:nan;
    const char* status=!valid?"invalid-joint":!std::isfinite(w)?"nonfinite-clip":w<=0.01f?"behind-camera":
        !projected?"projection-rejected":projected->x<0||projected->x>frame.width||projected->y<0||projected->y>frame.height?"outside-viewport":"inside-viewport";
    std::printf(" %s_valid=%d %s_xyz=(%.6f,%.6f,%.6f) %s_clipw=%.6f %s_screen=(%.3f,%.3f) %s_state=%s",
        label,valid,label,value.x,value.y,value.z,label,w,label,projected?projected->x:nan,projected?projected->y:nan,label,status);
}
void Coordinates(const MemoryRead& read,const cfm::Frame& frame,U64 now_ms) {
    std::printf("coordinate_frame sample_ms=%llu age_ms=%llu world=0x%llx game=0x%llx actor_count=%zu fov=%.6f\n",
        static_cast<unsigned long long>(frame.timestamp_ms),static_cast<unsigned long long>(now_ms-frame.timestamp_ms),
        static_cast<unsigned long long>(frame.world_id),static_cast<unsigned long long>(frame.game_id),frame.actors.size(),frame.horizontal_fov);
    for(const auto& actor:frame.actors){
        U64 transform=0;cfm::Vec3 root{};
        const bool have_root=Read(read,actor.id,0x18,transform)&&cfm::ReadTransformPosition(read,transform,root);
        std::printf("actor pawn=0x%llx alive=%d enemy=%d camp=%d distance=%.6f joints=%zu",
            static_cast<unsigned long long>(actor.id),actor.alive,actor.enemy,actor.camp,actor.distance,
            static_cast<std::size_t>(std::count_if(actor.joints.begin(),actor.joints.end(),[](const auto& j){return j.valid;})));
        Point("root",have_root,root,frame);
        const auto& head=actor.joints[static_cast<std::size_t>(cfm::Bone::Head)];Point("head",head.valid,head.world,frame);
        const auto& pelvis=actor.joints[static_cast<std::size_t>(cfm::Bone::Pelvis)];Point("pelvis",pelvis.valid,pelvis.world,frame);
        std::putchar('\n');
    }
}
}

// Read-only data diagnostics. This executable creates no surface and has no
// input/gyro/control callbacks. It never reads the display or captures images.
int main(int argc,char** argv) {
    if(argc<5||std::strcmp(argv[1],"--driver")!=0){Usage();return 1;}
    cfm::SelectedDriverKind kind{};
    if(std::strcmp(argv[2],"paradise")==0)kind=cfm::SelectedDriverKind::Paradise;
    else {Usage();return 1;}
    int pid=0,seconds=0,width=3040,height=1904;cfm::CoordinateMode mode=cfm::CoordinateMode::None;
    cfm::FactionSelection faction=cfm::FactionSelection::Defender;bool compact=false;
    if(!Number(argv[3],1,2147483647,pid)||!Number(argv[4],1,600,seconds)){Usage();return 1;}
    for(int index=5;index<argc;){
        if(std::strcmp(argv[index],"--compact")==0){compact=true;++index;continue;}
        if(index+1>=argc){Usage();return 1;}
        if(std::strcmp(argv[index],"--mode")==0){
            if(std::strcmp(argv[index+1],"none")==0)mode=cfm::CoordinateMode::None;
            else if(std::strcmp(argv[index+1],"algorithm")==0)mode=cfm::CoordinateMode::Algorithm;
            else if(std::strcmp(argv[index+1],"udp")==0)mode=cfm::CoordinateMode::Udp;
            else {Usage();return 1;}
        }else if(std::strcmp(argv[index],"--faction")==0){
            if(std::strcmp(argv[index+1],"defender")==0)faction=cfm::FactionSelection::Defender;
            else if(std::strcmp(argv[index+1],"infiltrator")==0)faction=cfm::FactionSelection::Infiltrator;
            else {Usage();return 1;}
        }else{
            int* destination=std::strcmp(argv[index],"--width")==0?&width:std::strcmp(argv[index],"--height")==0?&height:nullptr;
            if(!destination||!Number(argv[index+1],1,16384,*destination)){Usage();return 1;}
        }
        index+=2;
    }
    cfm::ParadiseFactory paradise;
#ifdef CFM_HAS_NATIVE_PARADISE
    paradise=cfm::MakeNativeParadiseFactory();
#endif
    if(TargetExited(pid)){std::printf("target_exited pid=%d\n",pid);return 3;}
    cfm::SelectedDriver driver(kind,std::move(paradise));
    if(!driver.attach(pid)){std::fprintf(stderr,"attach failed: %s\n",driver.error().c_str());return 2;}
    const auto base=driver.module_base("libil2cpp.so");
    if(!base){std::fprintf(stderr,"module lookup failed: %s\n",driver.error().c_str());return 2;}
    U64 reads=0,bytes=0,failed_reads=0,last_failed_address=0;std::size_t last_failed_size=0;
    MemoryRead memory=[&](U64 address,void* destination,std::size_t size){
        ++reads;bytes+=size;const bool ok=driver.read(address,destination,size);
        if(!ok){++failed_reads;last_failed_address=address;last_failed_size=size;}return ok;
    };
    std::shared_ptr<cfm::ProcessIdentityGate> identity;
    std::string identity_error;
    identity=cfm::ProcessIdentityGate::Capture(pid,"com.tencent.tmgp.cf","/proc",&identity_error);
    if(!identity){std::fprintf(stderr,"identity capture failed: %s\n",identity_error.c_str());return 2;}
    std::shared_ptr<cfm::udp::CoordinateSource> network;
    if(mode==cfm::CoordinateMode::Udp)
        network=std::make_shared<cfm::udp::LiveSource>(memory,base,identity);
    auto provider=cfm::MakeLiveProvider(memory,base,mode,network);
    auto camera=provider.camera;
    cfm::GameReader reader(memory,std::move(provider));
    const char* mode_name=mode==cfm::CoordinateMode::Algorithm?"algorithm":
        mode==cfm::CoordinateMode::Udp?"udp":"none";
    std::printf("trace driver=%s pid=%d base=0x%llx mode=%s faction=%s viewport=%dx%d seconds=%d compact=%d\n",cfm::SelectedDriverName(kind),pid,
        static_cast<unsigned long long>(base),mode_name,cfm::FactionSelectionName(faction),width,height,seconds,compact);
    const auto start=Clock::now();auto report=start;U64 total=0,ok=0,camera_ok=0,last_failure_ms=0,transitions=0;
    bool previous_valid=false,have_previous=false,latest_valid=false;std::string last_error;
    cfm::Frame latest_success;
    auto print=[&](Clock::time_point end){
        const auto now_ms=static_cast<U64>(std::chrono::duration_cast<std::chrono::milliseconds>(end.time_since_epoch()).count());
        const auto drawing=latest_valid?cfm::BuildDrawing(latest_success,cfm::DrawConfig{}):cfm::Drawing{};
        std::size_t joint_actors=0,joints=0;
        if(latest_valid)for(const auto& actor:latest_success.actors){
            const auto count=std::count_if(actor.joints.begin(),actor.joints.end(),[](const auto& j){return j.valid;});
            joints+=count;joint_actors+=count>0;
        }
        const auto diagnostic=reader.diagnostics();
        std::printf("summary elapsed_ms=%lld samples=%llu scene_ok=%llu camera_ok=%llu latest_valid=%d transitions=%llu actors=%zu joint_actors=%zu joints=%zu skeleton=%zu boxes=%zu markers=%zu reads=%llu read_failures=%llu bytes=%llu last_failed_address=0x%llx last_failed_size=%zu last_failure_ms=%llu last_error=%s scene_failure_stage=%s\n",
            static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(end-start).count()),
            static_cast<unsigned long long>(total),static_cast<unsigned long long>(ok),static_cast<unsigned long long>(camera_ok),latest_valid,
            static_cast<unsigned long long>(transitions),latest_valid?latest_success.actors.size():0,joint_actors,joints,drawing.skeleton.size(),
            drawing.boxes.size(),drawing.head_markers.size(),static_cast<unsigned long long>(reads),static_cast<unsigned long long>(failed_reads),
            static_cast<unsigned long long>(bytes),static_cast<unsigned long long>(last_failed_address),last_failed_size,
            static_cast<unsigned long long>(last_failure_ms),last_error.c_str(),diagnostic.last.scene_failure_stage.c_str());
        if(auto udp_source=std::dynamic_pointer_cast<cfm::udp::LiveSource>(network)){
            const auto ns=udp_source->Stats();
            const auto age=ns.last_position_ms&&now_ms>=ns.last_position_ms?now_ms-ns.last_position_ms:0;
            std::printf("udp state=%s epoch=%llu datagrams=%llu decoded=%llu position_records=%llu accepted_records=%llu decode_errors=%llu stale_packets=%llu last_position_age_ms=%llu system_error=%d reader_reject_udp_session=%llu reader_reject_udp_identity=%llu reader_reject_udp_freshness=%llu reader_reject_udp_pose=%llu\n",
                cfm::udp::StateName(ns.state),static_cast<unsigned long long>(ns.epoch),
                static_cast<unsigned long long>(ns.datagrams),static_cast<unsigned long long>(ns.decoded),
                static_cast<unsigned long long>(ns.position_records),static_cast<unsigned long long>(ns.accepted_records),
                static_cast<unsigned long long>(ns.errors),static_cast<unsigned long long>(ns.stale_packets),
                static_cast<unsigned long long>(age),ns.system_error,
                static_cast<unsigned long long>(diagnostic.rejected[static_cast<std::size_t>(cfm::ReaderRejectReason::UdpSession)]),
                static_cast<unsigned long long>(diagnostic.rejected[static_cast<std::size_t>(cfm::ReaderRejectReason::UdpIdentity)]),
                static_cast<unsigned long long>(diagnostic.rejected[static_cast<std::size_t>(cfm::ReaderRejectReason::UdpFreshness)]),
                static_cast<unsigned long long>(diagnostic.rejected[static_cast<std::size_t>(cfm::ReaderRejectReason::UdpPose)]));
        }
        if(!compact){if(latest_success.valid)Coordinates(memory,latest_success,now_ms);RawChain(memory,base);}
        std::fflush(stdout);
        total=ok=camera_ok=transitions=reads=bytes=failed_reads=0;report=end;
    };
    if(!compact){RawChain(memory,base);std::fflush(stdout);}reads=bytes=failed_reads=0;
    while(Clock::now()-start<std::chrono::seconds(seconds)){
        if(TargetExited(pid)){
            std::printf("target_exited pid=%d elapsed_ms=%lld\n",pid,
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count()));
            driver.detach();return 3;
        }
        const auto begin=Clock::now();const auto stamp=static_cast<U64>(std::chrono::duration_cast<std::chrono::milliseconds>(begin.time_since_epoch()).count());
        cfm::Frame frame;latest_valid=reader.read(frame,static_cast<float>(width),static_cast<float>(height),stamp,
            false,false,false,faction);
        if(have_previous&&latest_valid!=previous_valid)++transitions;
        previous_valid=latest_valid;have_previous=true;++total;ok+=latest_valid;
        if(latest_valid)latest_success=std::move(frame);else {last_error=reader.error();last_failure_ms=stamp;}
        cfm::Matrix4 matrix;float fov=0;camera_ok+=camera(matrix,fov);
        const auto end=Clock::now();if(end-report>=std::chrono::seconds(1))print(end);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if(total)print(Clock::now());driver.detach();return 0;
}
