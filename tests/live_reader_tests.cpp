#include "cfm/live_reader.hpp"
#include "cfm/live_offsets.hpp"
#include "cfm/udp_live.hpp"
#include "fixtures/pawn_list_880.hpp"
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <chrono>
#include <thread>

namespace {
std::map<std::uint64_t,unsigned char> memory;
template<class T> void Put(std::uint64_t p,const T& value){
    const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
    for(std::size_t i=0;i<sizeof(T);++i)memory[p+i]=bytes[i];
}
bool Read(std::uint64_t p,void* out,std::size_t size){
    auto* bytes=static_cast<unsigned char*>(out);
    for(std::size_t i=0;i<size;++i){auto it=memory.find(p+i);if(it==memory.end())return false;bytes[i]=it->second;}
    return true;
}
void Near(float a,float b){assert(std::isfinite(a)&&std::abs(a-b)<0.0001f);}

void ProtectedRoster(std::uint64_t module,std::uint64_t list,std::uint64_t array,
                     std::uint64_t localpawn,std::uint64_t plainpawn){
    using namespace cfm;
    namespace fixture=captured_pawn_list_880;
    const auto plain_memory=memory;
    constexpr std::uint64_t thunk=0x400000,record=0x401000,handler=0x402000,
        object=0x403000,derived=0x404000,pawnclass=0x405000;
    Put(module+0x306c568,fixture::load);Put(module+0x306c578,thunk);
    Put(thunk,fixture::thunk_prologue);Put(thunk+0x88,fixture::thunk_call);
    Put(thunk+0x154,record);Put(record+8,handler);Put(record+0x18,object);
    Put(object+0x68,fixture::entry);Put(fixture::entry+0x408,fixture::decoder);
    Put(fixture::entry+0x5ac,fixture::main_prologue);
    Put(fixture::entry+0x1c30+19*8,fixture::targets);
    Put(fixture::entry+0x1c08,fixture::key);
    const auto context=[&](std::uint64_t key){
        Put(key,std::uint64_t{1});Put(key+0x20,module);Put(key+0x28,list);
        Put(key+0x30,std::uint64_t{0});Put(key+0x40,std::uint64_t{0});
        Put(key+0x38,std::uint64_t{1});Put(key+0x48,localpawn);
    };
    context(fixture::key);
    const auto type=[&](std::uint64_t cls,std::uint64_t text,const char* name,
                         const char* ns,std::uint64_t parent){
        std::array<char,64> n{},s{};
        std::strncpy(n.data(),name,n.size()-1);std::strncpy(s.data(),ns,s.size()-1);
        Put(text,n);Put(text+0x100,s);Put(cls+0x10,text);Put(cls+0x18,text+0x100);
        Put(cls+0x48,parent);
    };
    type(derived,0x406001,"ShootingTrainPlayerPawn","WNPVPGame.WNShootingTrainGame",pawnclass);
    type(pawnclass,0x407001,"Pawn","WNEngine",0);
    Put(list+0x18,std::int32_t{7});Put(array+0x18,std::uint64_t{8});
    Put(array+0x20,localpawn);
    for(std::size_t i=0;i<fixture::samples.size();++i){
        const auto& sample=fixture::samples[i];
        const std::uint64_t info=0x600000+i*0x1000;
        Put(array+0x28+i*8,sample.encoded);Put(sample.decoded,derived);
        Put(sample.decoded+0x418,info);Put(info+0x138,std::int32_t{2});
        Put(sample.decoded+0x3f8,std::uint8_t{1});
    }
    const auto protected_memory=memory;
    auto provider=MakeLiveProvider(Read,module,CoordinateMode::Algorithm);Frame frame;
    const auto recovered=[&]{
        assert(provider.scene(frame)&&frame.actors.size()==fixture::samples.size());
        for(std::size_t i=0;i<fixture::samples.size();++i){
            assert(frame.actors[i].id==fixture::samples[i].decoded);
            assert(frame.actors[i].enemy&&frame.actors[i].alive&&frame.actors[i].camp==2);
        }
    };
    unsigned recovery_reads=0;
    MemoryRead no_recovery=[&](std::uint64_t address,void* output,std::size_t size){
        if(address==module+0x306c568||address==module+0x63e7268)++recovery_reads;
        return Read(address,output,size);
    };
    auto ordinary=MakeLiveProvider(no_recovery,module);
    assert(!ordinary.scene(frame)&&frame.actors.empty());
    assert(recovery_reads==0); // Default mode never enters either recovery route.
    recovered();recovered(); // The plaintext local entry is excluded on every read.
    Put(fixture::key,std::uint64_t{0});recovered(); // This field is not an enable flag.
    memory=protected_memory;

    // A controller pawn is excluded even without local weapon data. The
    // old route marker in this fixture has no readable PlayerInfo yet.
    provider.set_faction(FactionSelection::Infiltrator);
    const auto controlled=fixture::samples[0].decoded;
    const auto next_controlled=fixture::samples[1].decoded;
    Put(std::uint64_t{0x142000+0x58},controlled);
    assert(provider.scene(frame)&&frame.local_actor_id==controlled&&frame.local_pawn_id==0);
    assert(frame.actors.size()==fixture::samples.size()-1);
    for(const auto& actor:frame.actors)assert(actor.id!=controlled&&actor.id!=localpawn);
    frame.free_for_all=true;frame.faction_selection=FactionSelection::Infiltrator;
    Put(std::uint64_t{0x142000+0x58},next_controlled);
    assert(provider.finalize_scene(frame)&&frame.local_actor_id==next_controlled);
    assert(frame.actors.size()==fixture::samples.size()-2);
    for(const auto& actor:frame.actors)assert(actor.id!=controlled&&actor.id!=next_controlled);
    // A scene containing only the encoded current player is empty, not an
    // actor-roster read failure. Plaintext controlled entries work as well.
    Put(std::uint64_t{0x142000+0x58},controlled);Put(list+0x18,std::int32_t{1});
    for(auto entry:{fixture::samples[0].encoded,controlled}){
        Put(array+0x20,entry);
        assert(provider.scene(frame)&&frame.actors.empty()&&frame.local_actor_id==controlled);
    }
    memory=protected_memory;Put(std::uint64_t{0x142000+0x58},controlled);
    unsigned pawn_reads=0;
    MemoryRead handoff_read=[&](std::uint64_t address,void* out,std::size_t size){
        if(address==0x142000+0x58&&++pawn_reads==2)
            Put(std::uint64_t{0x142000+0x58},next_controlled);
        return Read(address,out,size);
    };
    auto handoff_provider=MakeLiveProvider(handoff_read,module,CoordinateMode::Algorithm);
    handoff_provider.set_faction(FactionSelection::Infiltrator);
    assert(handoff_provider.scene(frame)&&frame.local_actor_id==next_controlled);
    assert(frame.actors.size()==fixture::samples.size()-2);
    for(const auto& actor:frame.actors)assert(actor.id!=controlled&&actor.id!=next_controlled);
    memory=protected_memory;provider.set_faction(FactionSelection::Opposite);

    // Regression: a distinct decoder passthrough marker can be a valid
    // other player. It must pass normal validation, not a second self filter.
    memory=protected_memory;
    Put(localpawn,derived);Put(localpawn+0x418,std::uint64_t{0x690000});
    Put(std::uint64_t{0x690000+0x138},std::int32_t{2});
    Put(localpawn+0x3f8,std::uint8_t{1});
    Put(std::uint64_t{0x142000+0x58},controlled);
    auto marker_provider=MakeLiveProvider(Read,module,CoordinateMode::Algorithm);
    marker_provider.set_faction(FactionSelection::Infiltrator);
    for(bool free_for_all:{false,true}){
        assert(marker_provider.scene(frame)&&frame.local_actor_id==controlled);
        assert(frame.actors.size()==fixture::samples.size());
        assert(frame.roster_diagnostics&&frame.roster_diagnostics->raw_entries==7);
        assert(frame.roster_diagnostics->self_excluded==1&&frame.roster_diagnostics->controller_known);
        assert(frame.roster_diagnostics->marker_differs&&frame.roster_diagnostics->nonlocal_marker_retained==1);
        bool found=false;
        for(auto& actor:frame.actors){
            assert(actor.id!=controlled);
            if(actor.id==localpawn){found=true;actor.joints=DemoFrame(1000,600,0).actors[0].joints;}
        }
        assert(found);
        frame.free_for_all=free_for_all;frame.faction_selection=FactionSelection::Infiltrator;
        assert(marker_provider.finalize_scene(frame)&&frame.actors.size()==fixture::samples.size());
        assert(frame.roster_diagnostics->nonlocal_marker_retained==1&&frame.roster_diagnostics->nonlocal_marker_with_pose==1);
    }
    // Keeping the marker is not a validation bypass.
    Put(localpawn+0x3f8,std::uint8_t{2});
    assert(marker_provider.scene(frame)&&frame.actors.size()==fixture::samples.size()-1);
    assert(frame.roster_diagnostics->marker_differs&&frame.roster_diagnostics->nonlocal_marker_retained==0);
    Put(localpawn+0x3f8,std::uint8_t{1});
    Put(std::uint64_t{0x142000+0x58},localpawn);
    assert(marker_provider.scene(frame)&&frame.actors.size()==fixture::samples.size());
    assert(!frame.roster_diagnostics->marker_differs&&frame.roster_diagnostics->self_excluded==1);
    for(const auto& actor:frame.actors)assert(actor.id!=localpawn);
    memory=protected_memory;

    // Explicit faction mode must survive the controller hand-off used by a
    // death replay/side switch.  The controller pawn field can be unreadable
    // for the whole sample; the protected route still carries the verified
    // effective local pawn and the roster remains drawable.
    const auto transition_memory=memory;
    provider.set_faction(FactionSelection::Infiltrator);
    for(std::size_t i=0;i<sizeof(std::uint64_t);++i)memory.erase(0x142000+0x58+i);
    assert(provider.scene(frame)&&frame.actors.size()==fixture::samples.size());
    memory=transition_memory;
    assert(provider.scene(frame)&&frame.actors.size()==fixture::samples.size());
    provider.set_faction(FactionSelection::Opposite);

    Put(fixture::entry+0x504,std::uint32_t{0});
    assert(!provider.scene(frame)&&frame.actors.empty()); // Unsupported decoder.
    memory=protected_memory;
    Put(fixture::entry+0x1c30+19*8,fixture::entry+4);
    assert(!provider.scene(frame)); // Changed relocated control flow.
    memory=protected_memory;
    Put(thunk+0x94,std::uint32_t{0});assert(!provider.scene(frame));
    memory=protected_memory;
    Put(fixture::key+0x20,module+0x1000);assert(!provider.scene(frame));
    memory=protected_memory;
    Put(fixture::key+0x28,list+0x1000);assert(!provider.scene(frame));
    memory=protected_memory;
    Put(fixture::key+0x48,localpawn+0x1000);assert(!provider.scene(frame));
    memory=protected_memory;
    Put(fixture::key+0x38,std::uint64_t{2});assert(!provider.scene(frame));
    memory=protected_memory;
    Put(array+0x28,plainpawn);assert(provider.scene(frame)&&frame.actors.size()==5); // Skip only the invalid entry.
    memory=protected_memory;
    Put(fixture::samples[0].decoded,std::uint64_t{0x500000});
    assert(provider.scene(frame)&&frame.actors.size()==5); // One non-Pawn does not hide the match.
    memory=protected_memory;

    bool switched=false;
    MemoryRead changed_context=[&](std::uint64_t address,void* output,std::size_t size){
        const bool ok=Read(address,output,size);
        if(address==fixture::samples[0].decoded+0x418&&!switched){
            Put(fixture::key+0x48,localpawn+0x1000);switched=true;
        }
        return ok;
    };
    auto changing=MakeLiveProvider(changed_context,module,CoordinateMode::Algorithm);
    assert(!changing.scene(frame)&&switched&&frame.actors.empty());
    memory=protected_memory;
    switched=false;
    MemoryRead changed_camp=[&](std::uint64_t address,void* output,std::size_t size){
        const bool ok=Read(address,output,size);
        if(address==fixture::samples[0].decoded+0x418&&!switched){
            Put(0x141000+0x20,std::int32_t{2});switched=true;
        }
        return ok;
    };
    changing=MakeLiveProvider(changed_camp,module,CoordinateMode::Algorithm);
    // A local camp change is an in-match classification transition, not a
    // world/session replacement.  The scene remains valid and exposes the
    // latest camp so the next reader pass can reclassify the roster.
    assert(changing.scene(frame)&&switched&&frame.local_camp==2&&frame.actors.size()==fixture::samples.size());
    memory=protected_memory;
    switched=false;
    MemoryRead changed_array=[&](std::uint64_t address,void* output,std::size_t size){
        const bool ok=Read(address,output,size);
        if(address==fixture::samples[0].decoded+0x418&&!switched){
            Put(array+0x28,fixture::samples[1].encoded);switched=true;
        }
        return ok;
    };
    changing=MakeLiveProvider(changed_array,module,CoordinateMode::Algorithm);
    assert(!changing.scene(frame)&&switched&&frame.actors.empty());
    memory=protected_memory;
    // A new key slot must never silently reuse the previous decoding key.
    context(fixture::key+0x1000);
    unsigned key_reads=0;
    MemoryRead changed_key=[&](std::uint64_t address,void* output,std::size_t size){
        const bool ok=Read(address,output,size);
        if(address==fixture::entry+0x1c08&&++key_reads==1)
            Put(address,fixture::key+0x1000);
        return ok;
    };
    changing=MakeLiveProvider(changed_key,module,CoordinateMode::Algorithm);
    assert(!changing.scene(frame)&&key_reads==2&&frame.actors.empty());
    assert(!changing.scene(frame)); // Still encoded for the old key.
    memory=protected_memory;recovered();

    // Different List objects sharing the same item allocation are protected too.
    Put(fixture::key+0x28,list+0x1000);Put(list+0x1010,array);recovered();
    memory=protected_memory;
    // The runtime can bind the second protected roster instead of the first.
    Put(fixture::key+0x38,std::uint64_t{0});Put(fixture::key+0x30,list);
    Put(fixture::key+0x40,std::uint64_t{1});recovered();
    memory=protected_memory;
    // A known hook can service ordinary lists too. Only the bound list is decoded.
    Put(fixture::key+0x28,list+0x1000);Put(list+0x1010,array+0x1000);
    Put(list+0x18,std::int32_t{2});Put(array+0x28,plainpawn);
    assert(provider.scene(frame)&&frame.actors.size()==1&&frame.actors[0].id==plainpawn);
    memory=plain_memory;
    Put(array+0x28,fixture::samples[0].encoded);
    assert(!provider.scene(frame)&&frame.actors.empty()); // Never silently report zero actors.
    memory=plain_memory;
}

void AlgorithmProviderIntegration(){
    using namespace cfm;
    memory.clear();
    constexpr std::uint64_t module=0x10000000,wm=0x130000,world=0x131000,
        game=0x132000,list=0x133000,items=0x134000,engine=0x140000,
        local=0x141000,controller=0x142000,localpawn=0x143000,pawn=0x144000,
        info=0x145000,wmstatic=0x110000,enginestatic=0x111000,camstatic=0x112000,
        camera=0x200000,camera_native=0x201000,root=0x210000,root_native=0x211000,
        mesh=0x212000,head_native=0x213000,head_object=0x214000,head_name=0x215003,
        data=0x216000,trs=0x217000,parents=0x218000,network=0x220000,
        feature_metadata=0x221000,feature_class=0x222000,feature_fields=0x223000,
        handler=0x230000,biped=0x231000,fallback=0x232000,fallback_native=0x233000;
    const auto type=[&](std::uint64_t slot,std::uint64_t cls,std::uint64_t fields,
                        const char* name,std::uint64_t text){
        Put(module+slot,cls);Put(cls+0xa0,fields);Put(cls+0x10,text);Put(cls+0x18,text+0x101);
        for(std::size_t i=0;i<=std::strlen(name);++i)Put(text+i,name[i]);
        const char ns[]="WNEngine";
        for(std::size_t i=0;i<sizeof(ns);++i)Put(text+0x101+i,ns[i]);
    };
    type(live_offsets::TypeInfo::WorldManagerSlotRva,0x100000,wmstatic,"WorldManager",0x120001);
    type(live_offsets::TypeInfo::GlobalEngineSlotRva,0x101000,enginestatic,"GlobalEngine",0x121003);
    type(live_offsets::TypeInfo::PlayerCameraSlotRva,0x102000,camstatic,"PlayerCamera",0x122005);
    Put(module+0x63e7268,std::array<std::uint32_t,7>{0xb9409809,0xf9403808,0x320003ea,
        0x331f792a,0xb900980a,0xaa0803e0,0xd65f03c0});
    Put(module+0x306c568,std::array<std::uint8_t,24>{}); // Readable, nonpatched fixture.
    Put(wmstatic,wm);Put(wm+0x20,world);Put(world+0x28,game);Put(game+0x70,list);
    Put(list+0x10,items);Put(list+0x18,std::int32_t{2});Put(items+0x18,std::uint64_t{2});
    Put(items+0x20,localpawn);Put(items+0x28,pawn);
    Put(enginestatic,engine);Put(engine+0x10,local);Put(local+0x28,controller);
    Put(controller+0x58,localpawn);Put(local+0x20,std::int32_t{1});
    Put(localpawn+0x3f8,std::uint8_t{1});Put(pawn+0x418,info);
    Put(info+0x138,std::int32_t{2});Put(pawn+0x3f8,std::uint8_t{1});
    std::array<float,32> matrices{};
    matrices[0]=matrices[5]=matrices[10]=matrices[15]=1;
    matrices[12]=-3;matrices[13]=-4;matrices[14]=-5;
    matrices[16]=2;matrices[21]=3;matrices[26]=-1.2f;matrices[27]=-1;matrices[30]=-2.2f;
    Put(camstatic+0x10,camera);Put(camera+0x10,camera_native);
    Put(camera_native+0x48,matrices);Put(camera_native+0x520,std::array<std::uint8_t,8>{});
    Put(pawn+0x18,root);Put(root+0x10,root_native);Put(pawn+0x468,mesh);Put(mesh+0x10,head_native);
    constexpr std::uint64_t pawn_native=0x260000,pawn_object=0x261000,components=0x262000;
    Put(pawn+0x10,pawn_native);Put(pawn_native+0x38,pawn_object);
    Put(root_native+0x38,pawn_object);Put(pawn_object+0x38,components);
    Put(pawn_object+0x48,std::uint64_t{2});
    Put(components,std::array<std::uint64_t,4>{114,root_native,50,pawn_native});
    Put(head_native+0x38,head_object);Put(head_object+0x68,head_name);
    const char name[]="b_Head";
    for(std::size_t i=0;i<sizeof(name);++i)Put(head_name+i,name[i]);
    Put(head_native+0x88,std::int32_t{0});
    Put(root_native+0x40,data);Put(root_native+0x48,std::uint32_t{0});
    Put(head_native+0x40,data);Put(head_native+0x48,std::uint32_t{1});
    Put(data+8,trs);Put(data+0x10,parents);
    Put(parents,std::int32_t{-1});Put(parents+4,std::int32_t{0});Put(parents+8,std::int32_t{-1});
    const auto raw_root=[&](float x,float y,float z){
        Put(trs,std::array<float,10>{x,y,z,0,0,0,1,1,1,1});
    };
    raw_root(100,200,300);
    Put(trs+40,std::array<float,10>{0,1.8f,0,0,0,0,1,1,1,1});
    Put(trs+80,std::array<float,10>{900,901,902,0,0,0,1,1,1,1});
    // Ordinary managed references are deliberately valid. Algorithm must
    // never use them to complete or replace a rejected recovered pose.
    Put(pawn+0x158,handler);Put(handler+0x20,biped);Put(biped,std::array<std::uint8_t,0x100>{});
    Put(biped+0x80,fallback);Put(pawn+0x598,fallback);Put(fallback+0x10,fallback_native);
    Put(fallback_native+0x40,data);Put(fallback_native+0x48,std::uint32_t{2});
    Put(pawn+0xe48,network);Put(network+0x38,pawn);
    Put(network+0xa8,std::array<std::uint8_t,0x30>{});Put(network+0xc0,std::uint8_t{1});
    Put(network+0xc4,Vec3{10,20,30});Put(module+0xc649310,feature_metadata);
    Put(feature_metadata,feature_class);Put(feature_class+0xa0,feature_fields);Put(feature_fields+0xa,std::uint8_t{1});
    float rec=10;std::uint32_t waypoint_time=100,server_time=100;
    const auto token=[&]{Put(network+0xd0,rec);Put(network+0xd4,waypoint_time);Put(network+0xac,server_time);};
    const auto advance=[&]{++rec;++waypoint_time;++server_time;token();};
    token();
    unsigned network_tears=0,queue_tears=0,pose_changes=0;bool fail_pose=false;
    float expected_head_height=1.8f;
    std::uint64_t watched_reads=0,pose_reads=0,anchor_reads=0;
    std::function<void()> first_pose_mutation,pose_mutation,anchor_mutation;
    MemoryRead watched=[&](std::uint64_t address,void* output,std::size_t size){
        ++watched_reads;
        if(address==trs&&fail_pose)return false;
        const bool ok=Read(address,output,size);
        if(ok&&address==trs){
            if(++pose_reads%2==1){
                if(pose_changes){
                    --pose_changes;expected_head_height+=0.25f;
                    Put(trs+40,std::array<float,10>{0,expected_head_height,0,0,0,0,1,1,1,1});
                }
                auto mutate=std::move(first_pose_mutation);first_pose_mutation={};
                if(mutate)mutate();
            }else{
                if(network_tears){--network_tears;advance();}
                if(queue_tears){--queue_tears;--server_time;token();}
                auto mutate=std::move(pose_mutation);pose_mutation={};
                if(mutate)mutate();
            }
        }
        if(ok&&address==network+0xa8&&++anchor_reads==2){
            auto mutate=std::move(anchor_mutation);anchor_mutation={};
            if(mutate)mutate();
        }
        return ok;
    };
    {
        const auto saved=memory;
        const auto now=[](){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();};
        struct Network final:udp::CoordinateSource {
            bool begin=true,end=true,available=true;std::uint64_t age=0;std::uint32_t id=42;
            bool Begin(std::uint64_t,std::uint64_t)override{return begin;}
            bool End()override{return end;}
            void Reset()override{}
            std::optional<udp::Sample> Lookup(std::uint32_t wanted)const override{
                assert(wanted==42);if(!available)return {};
                const auto t=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
                udp::Position p;p.id=id;p.xyz={10,20,30};return udp::Sample{p,static_cast<std::uint64_t>(t)-age};
            }
        };
        Put(pawn+0x40,game);Put(info,std::uint64_t{0x270000});Put(info+0x48,std::uint64_t{42});Put(info+0x70,std::uint64_t{0x273000});
        Put(0x270010,std::uint64_t{0x271001});Put(0x270018,std::uint64_t{0x272001});
        const char player_type[]="PlayerInfo",ns[]="WNEngine";
        for(std::size_t i=0;i<sizeof(player_type);++i)Put(0x271001+i,player_type[i]);
        for(std::size_t i=0;i<sizeof(ns);++i)Put(0x272001+i,ns[i]);
        unsigned old_coordinate_reads=0;
        MemoryRead isolated=[&](std::uint64_t address,void* out,std::size_t n){
            if(address==network+0xa8||address==network+0xc4||address==module+0xc649310)++old_coordinate_reads;
            return Read(address,out,n);
        };
        auto source=std::make_shared<Network>();
        GameReader network_reader(isolated,MakeLiveProvider(isolated,module,CoordinateMode::Udp,source,false));
        Frame f;
        assert(network_reader.read(f,3040,1904,now())&&f.actors.size()==1&&f.actors[0].joints[0].valid);
        Near(f.actors[0].joints[0].world.x,10);Near(f.actors[0].joints[0].world.y,21.8f);Near(f.actors[0].joints[0].world.z,30);
        assert(f.actors[0].network_id==42&&f.actors[0].coordinate_timestamp_ms);
        assert(f.actors[0].motion&&f.actors[0].motion->source==MotionSource::Udp&&
               f.actors[0].motion->timestamp_ms==f.actors[0].coordinate_timestamp_ms);
        const auto motion_stamp=f.actors[0].motion->timestamp_ms;
        assert(f.actors[0].drawing_root);
        Near(f.actors[0].drawing_root->x,10);Near(f.actors[0].drawing_root->y,20);Near(f.actors[0].drawing_root->z,30);
        source->available=false;
        assert(network_reader.read(f,3040,1904,now())&&f.actors[0].joints[0].valid); // bounded UDP visual grace
        assert(f.actors[0].drawing_root); // cached root is retained only briefly
        assert(f.actors[0].motion&&f.actors[0].motion->timestamp_ms==motion_stamp);
        source->available=true;source->id=43;
        assert(network_reader.read(f,3040,1904,now())&&!f.actors[0].joints[0].valid);
        assert(!f.actors[0].drawing_root);
        assert(!f.actors[0].motion);
        // A packet may be received just before the identity proof completes;
        // the bounded UDP grace keeps that same-session sample visible.  A
        // packet outside the transport grace is still rejected.
        source->id=42;source->age=151;
        assert(network_reader.read(f,3040,1904,now())&&f.actors[0].joints[0].valid);
        source->age=351;
        // The current packet is stale, but the last fully verified pose is
        // still inside the visual grace window and remains drawable.
        assert(network_reader.read(f,3040,1904,now())&&f.actors[0].joints[0].valid);
        source->age=0;source->end=false;
        assert(!network_reader.read(f,3040,1904,now())&&f.actors.empty());
        source->end=true;source->begin=false;
        assert(!network_reader.read(f,3040,1904,now())&&f.actors.empty());
        assert(old_coordinate_reads==0);memory=saved;
    }
    auto provider=MakeLiveProvider(watched,module,CoordinateMode::Algorithm);
    GameReader reader(watched,provider);Frame frame;std::uint64_t timestamp=1000;
    const auto head=static_cast<std::size_t>(Bone::Head),neck=static_cast<std::size_t>(Bone::Neck);
    const auto sample=[&](bool recovered){
        assert(reader.read(frame,3040,1904,++timestamp)&&frame.valid&&frame.actors.size()==1);
        const auto& actor=frame.actors[0];
        assert(actor.joints[head].valid==recovered);
        if(recovered){
            Near(actor.distance,std::sqrt(930.0f));assert(actor.drawing_root);
            assert(actor.motion&&actor.motion->source==MotionSource::Recovered&&actor.motion->timestamp_ms);
            Near(actor.motion->position.x,10);
            Near(actor.drawing_root->x,10);Near(actor.drawing_root->y,20);Near(actor.drawing_root->z,30);
        }else {assert(std::isnan(actor.distance));assert(!actor.drawing_root&&!actor.motion);}
        for(std::size_t i=0;i<kBoneCount;++i)if(i!=head)assert(!actor.joints[i].valid);
        if(recovered){Near(actor.joints[head].world.x,10);Near(actor.joints[head].world.y,20+expected_head_height);Near(actor.joints[head].world.z,30);}
        const auto diagnostic=reader.diagnostics();
        assert(diagnostic.last.scene_ok&&diagnostic.last.frame_committed&&diagnostic.last.actors==1);
        assert(diagnostic.last.ready==std::uint64_t(recovered)&&diagnostic.last.published==std::uint64_t(recovered));
    };
    const auto rejected=[&](ReaderRejectReason reason){
        const auto diagnostic=reader.diagnostics();
        assert(diagnostic.last.last_reject==reason&&diagnostic.last.rejected_pawn==pawn);
        assert(diagnostic.rejected[static_cast<std::size_t>(reason)]>0);
    };
    assert(reader.strict_atomic_pose());
    sample(false);rejected(ReaderRejectReason::Baseline);
    const auto reads_before_diagnostics=watched_reads;
    const auto first_diagnostics=reader.diagnostics();
    assert(reader.diagnostics().rejected==first_diagnostics.rejected&&watched_reads==reads_before_diagnostics);
    sample(false);rejected(ReaderRejectReason::Baseline); // A baseline alone is never published.
    ++rec;token();sample(false); // Receive time alone cannot validate it.
    ++waypoint_time;++server_time;token();sample(true);
    assert(reader.diagnostics().last.last_reject==ReaderRejectReason::None&&
           reader.diagnostics().last_reject==ReaderRejectReason::Baseline);
    // Explicit camp selection is independent of the local player's camp and
    // survives a replay/side-switch transition where that field is briefly
    // unreadable.  Exercise both choices through the real live provider and
    // its actor-aware finalization path (the regression was previously hidden
    // by tests that only called Scene()).
    {
        const auto saved=memory;
        auto fixed=MakeLiveProvider(Read,module,CoordinateMode::Algorithm);
        Frame fixed_frame;
        fixed.set_faction(FactionSelection::Defender);
        assert(fixed.scene(fixed_frame)&&fixed_frame.actors.size()==1&&
               fixed_frame.actors[0].camp==2&&!fixed_frame.actors[0].enemy);
        fixed_frame.faction_selection=FactionSelection::Defender;
        assert(fixed.finalize_scene(fixed_frame)&&!fixed_frame.actors[0].enemy);
        // Simulate the bomb-mode side switch.  The selected camp remains a
        // stable policy; it must not be recomputed from this local value.
        Put(local+0x20,std::int32_t{2});
        fixed.set_faction(FactionSelection::Infiltrator);
        assert(fixed.scene(fixed_frame)&&fixed_frame.actors[0].enemy);
        fixed_frame.faction_selection=FactionSelection::Infiltrator;
        assert(fixed.finalize_scene(fixed_frame)&&fixed_frame.actors[0].enemy);
        // Replay/observer transitions can make LocalPlayerCamp unreadable;
        // explicit selection must keep the roster alive instead of returning
        // a zero-actor frame.
        memory.erase(local+0x20);memory.erase(local+0x21);
        memory.erase(local+0x22);memory.erase(local+0x23);
        assert(fixed.scene(fixed_frame)&&fixed_frame.actors.size()==1);
        fixed_frame.faction_selection=FactionSelection::Infiltrator;
        assert(fixed.finalize_scene(fixed_frame)&&fixed_frame.actors[0].enemy);
        memory=saved;
    }
    // End-to-end regression: algorithm frames now supply a real range to
    // the unchanged target gate. Simulate the writer, never a driver call.
    {
        Frame aimed=frame;aimed.weapon_type=WeaponType::Main;
        aimed.view_projection.v={1,0,0,-3,0,1,0,-4,0,0,0.5f,-2.6f,0,0,1,-5};
        AimConfig aim;aim.enabled=true;aim.radius_pixels=10000;
        assert(SelectTarget(aimed,aim));
        auto old=aimed;old.actors[0].distance=std::numeric_limits<float>::quiet_NaN();
        assert(!SelectTarget(old,aim));
        auto limited=aim;limited.max_distance=10;assert(!SelectTarget(aimed,limited));
        unsigned on=0,off=0;
        AimController controller([&](float x,float y,bool enabled){
            assert(std::isfinite(x)&&std::isfinite(y));enabled?++on:++off;return true;
        });
        assert(controller.update(aimed,aim,aimed.timestamp_ms)&&controller.target()&&on==1);
        assert(controller.update(old,aim,old.timestamp_ms)&&!controller.target()&&off==1);
    }
    const auto sampled_time=frame.timestamp_ms;
    assert(!reader.refresh_camera(frame,100,100,9999)&&frame.timestamp_ms==sampled_time&&frame.width==3040);
    raw_root(10000,-2000,3000);sample(true); // Cancel the exact common raw translation.
    pose_reads=0;network_tears=1;
    pose_mutation=[&]{
        expected_head_height=1.9f;
        Put(trs+40,std::array<float,10>{0,expected_head_height,0,0,0,0,1,1,1,1});
    };
    sample(true);assert(!network_tears&&pose_reads==4);
    assert(reader.diagnostics().last.last_reject==ReaderRejectReason::None);
    // The live distance-to-server field changes with network reception. It
    // requires a new full pose but must not erase a verified lifetime.
    pose_reads=0;network_tears=1;
    pose_mutation=[&]{Put(network+0xb0,0.1425f);};
    sample(true);assert(!network_tears&&pose_reads==4);
    pose_reads=0;pose_mutation=[&]{Put(network+0xb0,0.0711f);};
    sample(true);assert(pose_reads==4); // Auxiliary write before clock update.
    // Recovery must collect the new pose in full, rather than reusing the
    // previous pose with a newer network anchor.
    expected_head_height=1.8f;
    Put(trs+40,std::array<float,10>{0,expected_head_height,0,0,0,0,1,1,1,1});
    pose_reads=0;network_tears=2;sample(false);
    assert(!network_tears&&pose_reads==4);rejected(ReaderRejectReason::AnchorChanged);
    // Verified forward updates omit only the torn pose, not the lifetime.
    sample(true);
    // A first unaccepted baseline still cannot publish the concurrent pose.
    Put(pawn+0x3f8,std::uint8_t{0});sample(false);Put(pawn+0x3f8,std::uint8_t{1});
    pose_reads=0;network_tears=1;sample(false);
    assert(!network_tears&&pose_reads==2);rejected(ReaderRejectReason::AnchorChanged);
    sample(true); // New complete pose after the verified two-clock progress.

    // Check continuity across the gap between complete attempts as well.
    anchor_reads=pose_reads=0;network_tears=1;
    anchor_mutation=[&]{--rec;--waypoint_time;--server_time;token();};
    sample(false);assert(!network_tears&&pose_reads==2&&anchor_reads==3);
    rejected(ReaderRejectReason::AnchorChanged);
    sample(false);advance();sample(true);
    anchor_reads=pose_reads=0;network_tears=1;
    anchor_mutation=[&]{Put(network+0xb4,std::uint8_t{1});};
    sample(false);assert(!network_tears&&pose_reads==2&&anchor_reads==3);
    rejected(ReaderRejectReason::AnchorChanged);
    Put(network+0xb4,std::uint8_t{0});sample(false);advance();sample(true);

    // A rollback seen at the first before sample cannot be hidden by a
    // forward tick surpassing the old accepted token during that attempt.
    pose_reads=0;Put(network+0xd0,rec-1);
    pose_mutation=advance;
    sample(false);assert(pose_reads==2);rejected(ReaderRejectReason::AnchorChanged);
    sample(true); // Only a later complete sample can use the advanced token.

    // A valid replacement is still a different identity. Do not retry it,
    // and do not authorize the restored original from its old baseline.
    constexpr std::uint64_t next_network=0x224000,next_metadata=0x225000,
        next_feature_class=0x226000,next_feature_fields=0x227000;
    std::array<std::uint8_t,0x30> network_state{};
    assert(Read(network+0xa8,network_state.data(),network_state.size()));
    Put(next_network+0x38,pawn);Put(next_network+0xa8,network_state);
    pose_reads=0;pose_mutation=[&]{Put(pawn+0xe48,next_network);};
    sample(false);assert(pose_reads==2);rejected(ReaderRejectReason::AnchorChanged);
    Put(pawn+0xe48,network);sample(false);advance();sample(true);
    Put(next_metadata,next_feature_class);Put(next_feature_class+0xa0,next_feature_fields);
    Put(next_feature_fields+0xa,std::uint8_t{1});
    pose_reads=0;pose_mutation=[&]{Put(module+0xc649310,next_metadata);};
    sample(false);assert(pose_reads==2);rejected(ReaderRejectReason::AnchorChanged);
    Put(module+0xc649310,feature_metadata);sample(false);advance();sample(true);

    pose_reads=0;pose_changes=1;sample(true);
    assert(!pose_changes&&pose_reads==4&&reader.diagnostics().last.last_reject==ReaderRejectReason::None);
    pose_reads=0;pose_changes=2;sample(false);
    assert(!pose_changes&&pose_reads==4);rejected(ReaderRejectReason::PoseSnapshot);
    sample(true); // Verified animation progress is not a changed lifetime.
    // TRS and anchor changes share one total retry, not nested budgets.
    pose_reads=0;pose_changes=1;network_tears=2;sample(false);
    assert(!pose_changes&&!network_tears&&pose_reads==4);rejected(ReaderRejectReason::AnchorChanged);
    sample(true);
    // A managed cached root can become a shadow without changing the actual
    // current native owner. Neither this nor invalid shadow bytes resets life.
    Put(pawn+0x18,root+0x10000);sample(true);
    Put(root+0x10,head_native);sample(true);
    Put(pawn+0x18,root);Put(root+0x10,root_native);sample(true);
    // Replacing the native component after sampling, however, must reject
    // even a verified TRS update and never publish it through a retry.
    anchor_reads=pose_reads=0;pose_changes=1;
    anchor_mutation=[&]{Put(components+8,head_native);};
    sample(false);assert(!pose_changes&&pose_reads==2);rejected(ReaderRejectReason::AnchorAfter);
    Put(components+8,root_native);sample(false);advance();sample(true);
    pose_reads=0;pose_changes=1;
    first_pose_mutation=[&]{
        Put(trs+40,std::array<float,10>{0,std::numeric_limits<float>::quiet_NaN(),0,0,0,0,1,1,1,1});
    };
    sample(false);assert(!pose_changes&&pose_reads==2);rejected(ReaderRejectReason::PoseSnapshot);
    Put(trs+40,std::array<float,10>{0,expected_head_height,0,0,0,0,1,1,1,1});
    sample(false);advance();sample(true);
    // Even a verified TRS change must reach the enclosing anchor-after
    // check; observing an invalid feature forbids a retry.
    pose_reads=0;pose_changes=1;
    first_pose_mutation=[&]{Put(feature_fields+0xa,std::uint8_t{0});};
    sample(false);assert(!pose_changes&&pose_reads==2);rejected(ReaderRejectReason::AnchorAfter);
    Put(feature_fields+0xa,std::uint8_t{1});sample(false);advance();sample(true);

    const auto invalidated_after_pose=[&](const auto& mutate,const auto& restore,
                                         ReaderRejectReason reason){
        pose_reads=0;pose_mutation=mutate;
        sample(false);assert(pose_reads==2);rejected(reason);
        restore();sample(false);advance();sample(true);
    };
    invalidated_after_pose([&]{Put(feature_fields+0xa,std::uint8_t{0});},
        [&]{Put(feature_fields+0xa,std::uint8_t{1});},ReaderRejectReason::AnchorAfter);
    invalidated_after_pose([&]{Put(network+0xc0,std::uint8_t{0});},
        [&]{Put(network+0xc0,std::uint8_t{1});},ReaderRejectReason::AnchorAfter);
    invalidated_after_pose([&]{Put(network+0xd0,rec-1);},token,ReaderRejectReason::AnchorChanged);
    invalidated_after_pose([&]{Put(network+0xd4,waypoint_time-1);},token,ReaderRejectReason::AnchorChanged);
    // The live queue-tail clock can regress without a waypoint rollback.
    // Recollect the WHOLE pose once; never publish across the change.
    pose_reads=0;queue_tears=1;sample(true);
    assert(pose_reads==4&&!queue_tears);
    --server_time;token();pose_reads=0;sample(true);assert(pose_reads==2);
    pose_reads=0;queue_tears=2;sample(false);
    assert(pose_reads==4&&!queue_tears);rejected(ReaderRejectReason::AnchorChanged);
    sample(true); // A busy queue must not force another cold lifecycle.
    invalidated_after_pose([&]{Put(network+0xb4,std::uint8_t{1});},
        [&]{Put(network+0xb4,std::uint8_t{0});},ReaderRejectReason::AnchorChanged);
    invalidated_after_pose([&]{Put(network+0xb0,std::numeric_limits<float>::infinity());},
        [&]{Put(network+0xb0,0.1f);},ReaderRejectReason::AnchorChanged);
    invalidated_after_pose([&]{Put(network+0xc4,Vec3{11,20,30});++server_time;token();},
        [&]{Put(network+0xc4,Vec3{10,20,30});},ReaderRejectReason::AnchorChanged);
    fail_pose=true;sample(false);rejected(ReaderRejectReason::PoseSnapshot);
    fail_pose=false;sample(false);advance();sample(true);
    Put(parents+4,std::int32_t{-1});sample(false); // Named but unrelated transform.
    rejected(ReaderRejectReason::Descendant);assert(reader.diagnostics().last.rejected_joint==head);
    Put(parents+4,std::int32_t{0});sample(false);advance();sample(true);
    Put(pawn+0x3f8,std::uint8_t{0});sample(false);assert(!frame.actors[0].alive);
    Put(pawn+0x3f8,std::uint8_t{1});sample(false);advance();sample(true);
    constexpr std::uint64_t next_game=0x240000,next_list=0x241000;
    Put(world+0x28,next_game);Put(next_game+0x70,list);sample(false);advance();sample(true);
    Put(next_game+0x70,next_list);Put(next_list+0x10,items);Put(next_list+0x18,std::int32_t{2});
    sample(false);advance();sample(true);
    Put(items+0x20,pawn);Put(items+0x28,localpawn);sample(false);advance();sample(true);
    // An unavailable PlayerInfo is not a source of identity or positions.
    // Keep observing the independently verified network lifecycle, so a
    // metadata gap does not amplify into another baseline wait afterwards.
    const auto missing_info=info+0x10000;
    const auto metadata_gap=[&]{
        assert(reader.read(frame,3040,1904,++timestamp)&&frame.valid&&frame.actors.empty());
        const auto d=reader.diagnostics();
        assert(d.last.scene_ok&&d.last.frame_committed&&d.last.published==0&&d.last.attempted==0);
        assert(d.last.last_reject==ReaderRejectReason::ActorInfo);
    };
    Put(pawn+0x418,missing_info);Put(pawn+0x18,missing_info);metadata_gap();advance();metadata_gap();metadata_gap();
    Put(pawn+0x18,root);
    Put(pawn+0x418,info);
    expected_head_height+=0.25f;
    Put(trs+40,std::array<float,10>{0,expected_head_height,0,0,0,0,1,1,1,1});
    sample(true); // A wholly new pose, never the pre-gap coordinates.
    Put(info+0x138,std::int32_t{17});metadata_gap();
    Put(info+0x138,std::int32_t{2});sample(true);
    // A metadata gap spanning a normal forward update tracks both tokens.
    // It still publishes no pose, but must not restart a cold baseline.
    Put(pawn+0x418,missing_info);
    assert(provider.scene(frame)&&frame.actors.empty());
    advance();Put(network+0xb0,0.075f);
    assert(provider.end_scene());
    Put(pawn+0x418,info);sample(true);
    // A gap cannot turn a cold baseline into a valid pose without the same
    // two-clock progress required by the ordinary recovery gate.
    {
        auto cold_provider=MakeLiveProvider(Read,module,CoordinateMode::Algorithm);
        GameReader cold(Read,cold_provider);Frame cold_frame;
        Put(pawn+0x418,missing_info);
        assert(cold.read(cold_frame,3040,1904,++timestamp)&&cold_frame.actors.empty());
        Put(pawn+0x418,info);
        assert(cold.read(cold_frame,3040,1904,++timestamp)&&!cold_frame.actors[0].joints[head].valid);
        advance();
        assert(cold.read(cold_frame,3040,1904,++timestamp)&&cold_frame.actors[0].joints[head].valid);
    }
    sample(true);
    // Missing metadata does not mask death, loss of the network feature,
    // invalid owner, clock rollback, or a changed scene.
    for(unsigned reason=0;reason<5;++reason){
        Put(pawn+0x418,missing_info);
        if(reason==0)Put(pawn+0x3f8,std::uint8_t{0});
        if(reason==1)Put(feature_fields+0xa,std::uint8_t{0});
        if(reason==2)Put(network+0x38,localpawn);
        if(reason==3){--rec;--waypoint_time;--server_time;token();}
        if(reason==4)Put(world+0x28,game);
        const bool valid=reader.read(frame,3040,1904,++timestamp);
        assert(frame.actors.empty()&&reader.diagnostics().last.published==0);
        assert(valid==(reason>=3));
        Put(pawn+0x418,info);Put(pawn+0x3f8,std::uint8_t{1});
        Put(feature_fields+0xa,std::uint8_t{1});Put(network+0x38,pawn);
        Put(world+0x28,next_game);
        sample(false);advance();sample(true);
    }
    for(unsigned reason=0;reason<4;++reason){
        Put(pawn+0x418,missing_info);
        assert(provider.scene(frame)&&frame.actors.empty());
        if(reason==0)Put(pawn+0x3f8,std::uint8_t{0});
        if(reason==1)Put(feature_fields+0xa,std::uint8_t{0});
        if(reason==2)Put(network+0x38,localpawn);
        if(reason==3){--rec;--waypoint_time;--server_time;token();}
        // This omitted actor cannot discard other actors, but it loses its
        // observation gate when the closing anchor check fails.
        assert(provider.end_scene());
        Put(pawn+0x418,info);Put(pawn+0x3f8,std::uint8_t{1});
        Put(feature_fields+0xa,std::uint8_t{1});Put(network+0x38,pawn);
        sample(false);advance();sample(true);
    }
    // Metadata can disappear after a fresh pose was prepared. The final
    // check removes that actor without publishing it or losing a separately
    // validated lifecycle. A real camp change is now accepted and only
    // updates classification.
    pose_reads=0;pose_mutation=[&]{Put(pawn+0x418,missing_info);};
    assert(reader.read(frame,3040,1904,++timestamp)&&frame.valid&&frame.actors.empty());
    assert(reader.diagnostics().last.ready==1&&reader.diagnostics().last.published==0&&
           reader.diagnostics().last.last_reject==ReaderRejectReason::ActorChanged);
    Put(pawn+0x418,info);sample(true);
    pose_reads=0;pose_mutation=[&]{Put(info+0x138,std::int32_t{1});};
    assert(reader.read(frame,3040,1904,++timestamp)&&frame.valid&&frame.actors.size()==1&&
           frame.local_camp==1&&frame.actors[0].camp==1);
    assert(reader.diagnostics().last.published==0&&
           reader.diagnostics().last.last_reject!=ReaderRejectReason::ActorChanged);
    // Restoring the original camp keeps the verified actor/session alive; no
    // extra cold baseline is required for an in-match side switch.
    Put(info+0x138,std::int32_t{2});sample(true);advance();sample(true);
    {
        // A different player's state change during the same read cannot
        // discard this enemy's already verified fresh pose.
        const auto saved=memory;
        constexpr std::uint64_t other=0x246000,other_info=0x247000;
        Put(next_list+0x18,std::int32_t{3});Put(items+0x18,std::uint64_t{3});Put(items+0x30,other);
        Put(other+0x418,other_info);Put(other+0x3f8,std::uint8_t{1});Put(other_info+0x138,std::int32_t{1});
        assert(reader.read(frame,3040,1904,++timestamp)&&frame.actors.size()==2);
        advance();
        assert(reader.read(frame,3040,1904,++timestamp)&&reader.diagnostics().last.published==1);
        for(bool missing:{false,true}){
            pose_reads=0;pose_mutation=[&]{
                if(missing)Put(other+0x418,other_info+0x10000);
                else Put(other+0x3f8,std::uint8_t{0});
            };
            assert(reader.read(frame,3040,1904,++timestamp)&&frame.valid&&frame.actors.size()==1);
            assert(frame.actors[0].id==pawn&&frame.actors[0].joints[head].valid&&
                   reader.diagnostics().last.published==1&&
                   reader.diagnostics().last.last_reject==ReaderRejectReason::ActorChanged);
            Put(other+0x418,other_info);Put(other+0x3f8,std::uint8_t{1});
            assert(reader.read(frame,3040,1904,++timestamp)&&frame.actors.size()==2&&
                   reader.diagnostics().last.published==1);
        }
        memory=saved;sample(false);advance();sample(true);
    }
    // Every global rejection clears the already accepted frame, including within
    // the 50 ms window used by the ordinary provider's short pose cache.
    const auto stable_memory=memory;
    memory.erase(module+0x306c568);
    assert(!reader.read(frame,3040,1904,++timestamp)&&!frame.valid&&frame.actors.empty());
    assert(reader.diagnostics().last.last_reject==ReaderRejectReason::Scene&&
           !reader.diagnostics().last.scene_ok&&reader.diagnostics().last.published==0);
    memory=stable_memory;
    const auto end_rejected=[&](const auto& mutate){
        auto current=MakeLiveProvider(Read,module,CoordinateMode::Algorithm);Frame scene;
        assert(current.scene(scene)&&scene.actors.size()==1);
        mutate();assert(!current.end_scene());
        memory=stable_memory;
        Actor stale;stale.joints[head]={{1,2,3},true};
        assert(!current.semantic_bones(pawn,stale)&&!stale.joints[head].valid);
    };
    end_rejected([&]{Put(world+0x28,game);});
    end_rejected([&]{Put(items+0x20,localpawn);});
    end_rejected([&]{Put(pawn+0x3f8,std::uint8_t{0});});
    {
        auto current=MakeLiveProvider(Read,module,CoordinateMode::Algorithm);Frame scene;
        assert(current.scene(scene)&&scene.actors.size()==1);
        Put(info+0x138,std::int32_t{1});
        assert(current.end_scene()); // camp changes are classification-only
        memory=stable_memory;
    }
    end_rejected([&]{Put(pawn+0x418,info+0x1000);});
    bool replace_roster=true;
    MemoryRead roster_changed=[&](std::uint64_t address,void* output,std::size_t size){
        const bool ok=Read(address,output,size);
        if(address==trs&&replace_roster){replace_roster=false;Put(items+0x20,localpawn);}
        return ok;
    };
    GameReader torn(roster_changed,MakeLiveProvider(roster_changed,module,CoordinateMode::Algorithm));
    assert(!torn.read(frame,3040,1904,++timestamp)&&!replace_roster&&!frame.valid&&frame.actors.empty());
    assert(torn.diagnostics().last.last_reject==ReaderRejectReason::EndScene&&
           torn.diagnostics().last.scene_ok&&!torn.diagnostics().last.frame_committed&&
           torn.diagnostics().last.published==0);
    memory=stable_memory;
    // None keeps the ordinary named head and managed missing-joint path.
    GameReader ordinary(Read,MakeLiveProvider(Read,module));
    assert(!ordinary.strict_atomic_pose()&&ordinary.read(frame,3040,1904,++timestamp));
    assert(frame.actors[0].joints[head].valid&&frame.actors[0].joints[neck].valid);
    Near(frame.actors[0].joints[head].world.x,10000);Near(frame.actors[0].joints[neck].world.x,900);
    assert(ordinary.refresh_camera(frame,3040,1904,++timestamp));
}
}
int main(){
    using namespace cfm;
    const std::uint64_t managed=0x10000,native=0x20000,data=0x30000,trs=0x40000,parents=0x50000;
    Put(managed+0x10,native);Put(native+0x40,data);Put(native+0x48,std::uint32_t{1});
    Put(data+8,trs);Put(data+0x10,parents);
    // Root rotates +90 degrees about Z and scales X by two.
    const float a=std::sqrt(0.5f);
    Put(trs,std::array<float,10>{10,20,30,0,0,a,a,2,1,1});
    Put(trs+40,std::array<float,10>{1,0,0,0,0,0,1,1,1,1});
    Put(parents,std::int32_t{-1});Put(parents+4,std::int32_t{0});
    Vec3 p;
    assert(ReadTransformPosition(Read,managed,p));Near(p.x,10);Near(p.y,22);Near(p.z,30);
    Put(parents,std::int32_t{1});assert(!ReadTransformPosition(Read,managed,p)); // Cycle.
    Put(parents,std::int32_t{-1});
    bool moved=false;
    MemoryRead changed=[&](std::uint64_t address,void* output,std::size_t size){
        const bool ok=Read(address,output,size);
        if(address==parents+4&&!moved){Put(native+0x48,std::uint32_t{0});moved=true;}
        return ok;
    };
    assert(!ReadTransformPosition(changed,managed,p));

    std::array<float,32> matrices{};
    matrices[0]=matrices[5]=matrices[10]=matrices[15]=1;
    matrices[12]=-3;matrices[13]=-4;matrices[14]=-5;
    matrices[16]=2;matrices[21]=3;matrices[26]=-1.2f;matrices[27]=-1;
    matrices[30]=-2.2f;
    Put(native+0x48,matrices);
    std::array<unsigned char,8> flags{};flags[5]=flags[6]=1;Put(native+0x520,flags);
    Matrix4 vp;float fov;
    assert(ReadCameraMatrices(Read,managed,vp,fov));
    Near(vp.v[0],2);Near(vp.v[3],-6);Near(vp.v[5],3);Near(vp.v[7],-12);
    Near(vp.v[10],-1.2f);Near(vp.v[11],3.8f);Near(vp.v[14],-1);Near(vp.v[15],5);
    Near(fov,53.1301f);
    flags[0]=1;Put(native+0x520,flags);assert(!ReadCameraMatrices(Read,managed,vp,fov));
    flags[0]=0;flags[1]=1;Put(native+0x520,flags);assert(!ReadCameraMatrices(Read,managed,vp,fov));
    flags[6]=0;Put(native+0x520,flags);assert(ReadCameraMatrices(Read,managed,vp,fov)); // Manual projection.
    flags[1]=0;Put(native+0x520,flags);
    bool flag_changed=false;
    MemoryRead camera_changed=[&](std::uint64_t address,void* output,std::size_t size){
        const bool ok=Read(address,output,size);
        if(address==native+0x48&&!flag_changed){flags[1]=1;Put(native+0x520,flags);flag_changed=true;}
        return ok;
    };
    assert(!ReadCameraMatrices(camera_changed,managed,vp,fov));
    // A pending engine refresh must not alternate between cached view and
    // a newer pose. The last stable rendered pair remains readable.
    flags[0]=flags[1]=flags[5]=flags[6]=1; Put(native+0x520,flags);
    assert(ReadCameraRenderMatrices(Read,managed,vp,fov));
    Near(vp.v[3],-6);Near(vp.v[7],-12);Near(vp.v[15],5);
    auto updated=matrices;updated[12]=-4;
    bool updated_once=false;
    MemoryRead update_once=[&](std::uint64_t address,void* output,std::size_t size) {
        const bool ok=Read(address,output,size);
        if (address==native+0x48&&!updated_once) { Put(native+0x48,updated);updated_once=true; }
        return ok;
    };
    assert(ReadCameraRenderMatrices(update_once,managed,vp,fov));Near(vp.v[3],-8);
    bool toggle=false;
    MemoryRead continually_torn=[&](std::uint64_t address,void* output,std::size_t size) {
        const bool ok=Read(address,output,size);
        if (address==native+0x48) { Put(native+0x48,toggle?updated:matrices);toggle=!toggle; }
        return ok;
    };
    assert(!ReadCameraRenderMatrices(continually_torn,managed,vp,fov));
    Put(native+0x48,matrices);
    // Dirty automatic view uses only an independently verified unit-scale pose.
    const std::uint64_t gameobject=0x60000,entries=0x70000,camera_transform=0x80000;
    Put(native+0x38,gameobject);Put(gameobject+0x38,entries);Put(gameobject+0x48,std::uint64_t{1});
    Put(entries,std::uint32_t{114});Put(entries+8,camera_transform);
    Put(camera_transform+0x40,data);Put(camera_transform+0x48,std::uint32_t{0});
    Put(trs,std::array<float,10>{3,4,5,0,0,0,1,1,1,1});
    Put(parents,std::int32_t{-1});
    flags={};flags[0]=1;flags[5]=1;flags[6]=1;Put(native+0x520,flags);
    assert(ReadCameraMatricesWithPose(Read,managed,vp,fov));
    Near(vp.v[0],2);Near(vp.v[3],-6);Near(vp.v[5],3);Near(vp.v[7],-12);
    Near(vp.v[10],1.2f);Near(vp.v[11],-8.2f);Near(vp.v[14],1);Near(vp.v[15],-5);
    Put(trs+28,std::array<float,3>{2,1,1});
    assert(!ReadCameraMatricesWithPose(Read,managed,vp,fov));
    // Full scene callback: static class/name chain includes unaligned strings.
    memory.clear();
    const std::uint64_t module=0x10000000,wmclass=0x100000,engineclass=0x101000,camclass=0x102000;
    const std::uint64_t wmstatic=0x110000,enginestatic=0x111000,camstatic=0x112000;
    auto type=[&](std::uint64_t slot,std::uint64_t cls,std::uint64_t fields,const char* name,std::uint64_t text){
        Put(module+slot,cls);Put(cls+0xa0,fields);Put(cls+0x10,text);Put(cls+0x18,text+0x101);
        for(std::size_t i=0;i<=std::strlen(name);++i)Put(text+i,name[i]);
        const char ns[]="WNEngine";for(std::size_t i=0;i<sizeof(ns);++i)Put(text+0x101+i,ns[i]);
    };
    type(live_offsets::TypeInfo::WorldManagerSlotRva,wmclass,wmstatic,"WorldManager",0x120001);
    type(live_offsets::TypeInfo::GlobalEngineSlotRva,engineclass,enginestatic,"GlobalEngine",0x121003);
    type(live_offsets::TypeInfo::PlayerCameraSlotRva,camclass,camstatic,"PlayerCamera",0x122005);
    const std::uint64_t wm=0x130000,world=0x131000,game=0x132000,list=0x133000,array=0x134000;
    const std::uint64_t engine=0x140000,local=0x141000,controller=0x142000,localpawn=0x143000,pawn=0x144000,info=0x145000;
    Put(module+0x63e7268,std::array<std::uint32_t,7>{0xb9409809,0xf9403808,0x320003ea,0x331f792a,0xb900980a,0xaa0803e0,0xd65f03c0});
    Put(module+0x306c568,std::array<std::uint8_t,24>{}); // Readable, nonpatched fixture.
    Put(wmstatic,wm);Put(wm+0x20,world);Put(world+0x28,game);Put(game+0x70,list);
    Put(list+0x10,array);Put(list+0x18,std::int32_t{2});Put(array+0x18,std::uint64_t{2});
    Put(array+0x20,localpawn);Put(array+0x28,pawn);
    Put(enginestatic,engine);Put(engine+0x10,local);Put(local+0x28,controller);
    Put(controller+0x58,localpawn);Put(local+0x20,std::int32_t{1});
    Put(pawn+0x418,info);Put(info+0x138,std::int32_t{2});Put(pawn+0x3f8,std::uint8_t{1});
    Put(camstatic+0x10,managed);Put(managed+0x10,native);
    Put(native+0x48,matrices);flags={};Put(native+0x520,flags);
    SceneProvider provider=MakeLiveProvider(Read,module);Frame frame;
    assert(provider.scene(frame));assert(frame.actors.size()==1);
    assert(frame.actors[0].id==pawn&&frame.actors[0].enemy&&frame.actors[0].alive);
    assert(std::isnan(frame.actors[0].distance));
    assert(!frame.actors[0].health&&!frame.actors[0].armor&&frame.actors[0].name.empty());
    assert(!frame.firing&&!frame.scoped); // Missing actions do not discard actors.
    {
        const auto ordinary_memory=memory;
        constexpr std::uint64_t player_camera=0x700000,camera_transform=0x701000,
            native_transform=0x702000,owner=0x703000,components=0x704000;
        Put(camstatic+8,std::uint64_t{0x705000});Put(camstatic+0x18,player_camera);
        Put(camstatic+0x28,std::uint64_t{0});Put(player_camera+0x68,controller);
        Put(player_camera+0x100,managed);Put(player_camera+0x18,camera_transform);
        Put(camera_transform+0x10,native_transform);Put(native_transform+0x38,owner);
        Put(owner+0x38,components);Put(owner+0x48,std::uint64_t{2});
        Put(components,std::array<std::uint64_t,4>{114,native_transform,17,native});
        Put(native+0x30,managed);Put(native+0x38,owner);
        Put(managed+0x10,std::uint64_t{0}); // Ordinary field is protected.
        unsigned component_reads=0;
        MemoryRead watched=[&](std::uint64_t address,void* output,std::size_t size){
            component_reads+=address==components;
            return Read(address,output,size);
        };
        auto direct=MakeLiveProvider(watched,module);
        assert(!direct.scene(frame)&&frame.actors.empty());
        Matrix4 no_camera;float no_fov=90;
        assert(!direct.camera(no_camera,no_fov)&&no_fov==0);
        assert(component_reads==0); // None cannot silently invoke the fallback.
        auto algorithm=MakeLiveProvider(watched,module,CoordinateMode::Algorithm);
        assert(algorithm.scene(frame)&&frame.actors.size()==1);
        assert(algorithm.camera(no_camera,no_fov)&&no_fov>0&&component_reads>0);
        memory=ordinary_memory;
        assert(provider.scene(frame)&&frame.actors.size()==1);
    }
    ProtectedRoster(module,list,array,localpawn,pawn);
    const std::uint64_t handle_class=0x300000,handle_static=0x301000,inventory=0x303000,
        weapon=0x304000,base_weapon_class=0x305000,sniper_class=0x306000,
        derived_weapon_class=0x307000,ads_class=0x30b000;
    type(live_offsets::TypeInfo::GameHandleSlotRva,handle_class,handle_static,"GameHandle",0x302001);
    Put(localpawn+0x3f8,std::uint8_t{1});
    Put(handle_static+0x67,std::array<std::uint8_t,2>{0,0});
    const auto weapon_type=[&](std::uint64_t cls,std::uint64_t text,const char* name,
                               const char* ns,std::uint64_t parent) {
        std::array<char,64> n{},s{};
        std::strncpy(n.data(),name,n.size()-1);std::strncpy(s.data(),ns,s.size()-1);
        Put(text,n);Put(text+0x100,s);Put(cls+0x10,text);Put(cls+0x18,text+0x100);
        Put(cls+0x48,parent);
    };
    weapon_type(base_weapon_class,0x308001,"Weapon","WNEngine",0);
    weapon_type(sniper_class,0x309001,"WNWeaponSniper","WNGameBase",base_weapon_class);
    weapon_type(derived_weapon_class,0x30a001,"WNWeaponTest","WNGameBase",base_weapon_class);
    weapon_type(ads_class,0x30c001,"WNWeaponADS","WNGameBase",base_weapon_class);
    Put(localpawn+0x120,inventory);Put(inventory+0x40,weapon);Put(weapon,derived_weapon_class);
    Put(weapon+0x58,std::int32_t{1});Put(weapon+0x238,std::uint8_t{0});
    Put(weapon+0x240,std::int32_t{100});Put(weapon+0x2bc,10.0f);
    Put(weapon+0xa8,std::uint8_t{1});Put(weapon+0x959,std::uint8_t{1});Put(weapon+0x949,std::uint8_t{1});
    assert(provider.scene(frame)&&frame.weapon_type==WeaponType::Main&&frame.firing==false&&frame.scoped==false);
    // Attachment sight and bytes belonging to other subclasses never mean ADS.
    Put(handle_static+0x67,std::array<std::uint8_t,2>{1,0});
    assert(provider.scene(frame)&&frame.firing==false); // Pressing the HUD button is not a shot.
    Put(weapon+0x238,std::uint8_t{1});
    assert(provider.scene(frame)&&frame.firing==true);
    Put(handle_static+0x67,std::array<std::uint8_t,2>{0,1});
    assert(provider.scene(frame)&&frame.firing==true);
    Put(handle_static+0x67,std::array<std::uint8_t,2>{0,0});
    assert(provider.scene(frame)&&frame.firing==false); // Residual mIsFiring after release is ignored.
    Put(handle_static+0x67,std::array<std::uint8_t,2>{2,0});
    assert(provider.scene(frame)&&!frame.firing&&frame.actors.size()==1);
    Put(handle_static+0x67,std::array<std::uint8_t,2>{1,0});
    bool fire_changed=false;
    MemoryRead changing_fire=[&](std::uint64_t address,void* output,std::size_t size) {
        const bool ok=Read(address,output,size);
        if(address==handle_static+0x67&&!fire_changed) {
            Put(address,std::array<std::uint8_t,2>{0,0});fire_changed=true;
        }
        return ok;
    };
    auto actions_provider=MakeLiveProvider(changing_fire,module);
    assert(actions_provider.scene(frame)&&!frame.firing);
    assert(actions_provider.scene(frame)&&frame.firing==false); // Never retain old true.
    memory.erase(handle_static+0x68);
    assert(provider.scene(frame)&&!frame.firing&&frame.actors.size()==1);
    Put(handle_static+0x67,std::array<std::uint8_t,2>{1,1});

    // Replay the captured sniper sequence: held button, zoom intent, actual
    // projection zoom, then a sub-frame shot on release.
    Put(weapon,sniper_class);Put(weapon+0x238,std::uint8_t{0});Put(weapon+0x8f8,56.0f);
    auto unzoomed=matrices;unzoomed[21]=1/std::tan(28.0f/57.2957795f);
    Put(native+0x48,unzoomed);
    assert(provider.scene(frame)&&frame.firing==false&&frame.scoped==false);
    auto zoomed=unzoomed;zoomed[21]=6.0f;Put(native+0x48,zoomed);
    assert(provider.scene(frame)&&frame.firing==false&&frame.scoped==true);
    Put(weapon+0x238,std::uint8_t{1});
    assert(provider.scene(frame)&&frame.firing==true&&frame.scoped==true); // Scoped shooting remains allowed.
    Put(weapon+0x238,std::uint8_t{0});Put(handle_static+0x67,std::array<std::uint8_t,2>{0,0});
    assert(provider.scene(frame)&&frame.firing==false);
    Put(weapon+0x240,std::int32_t{101});Put(weapon+0x2bc,11.0f);
    assert(provider.scene(frame)&&frame.firing==true&&frame.fire_pulse);
    const auto first_pulse=frame.fire_pulse;
    assert(provider.scene(frame)&&frame.firing==false&&!frame.fire_pulse); // No hold window.
    Put(weapon+0x240,std::int32_t{102});
    assert(provider.scene(frame)&&frame.firing==false); // A count change without a new BeginFire is insufficient.
    Put(weapon+0x240,std::int32_t{103});Put(weapon+0x2bc,12.0f);
    assert(provider.scene(frame)&&frame.firing==true&&frame.fire_pulse!=first_pulse);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    Put(weapon+0x240,std::int32_t{104});Put(weapon+0x2bc,13.0f);
    assert(provider.scene(frame)&&frame.firing==false); // Do not replay shots after a sampling gap.
    memory.erase(weapon+0x240);
    assert(provider.scene(frame)&&!frame.firing&&frame.scoped==true);
    Put(weapon+0x240,std::int32_t{105});Put(weapon+0x2bc,14.0f);
    assert(provider.scene(frame)&&frame.firing==false); // Lost read cleared shot history.
    Put(weapon+0x959,std::uint8_t{0});
    assert(provider.scene(frame)&&frame.scoped==false); // Zoom-out camera lag never keeps scope active.
    Put(weapon+0x959,std::uint8_t{7});
    assert(provider.scene(frame)&&!frame.scoped&&frame.firing==false);
    Put(weapon+0x959,std::uint8_t{1});
    bool projection_changed=false;
    MemoryRead changing_projection=[&](std::uint64_t address,void* output,std::size_t size) {
        const bool ok=Read(address,output,size);
        if(address==native+0x88&&!projection_changed) {
            Put(native+0x48,unzoomed);projection_changed=true;
        }
        return ok;
    };
    actions_provider=MakeLiveProvider(changing_projection,module);
    assert(actions_provider.scene(frame)&&!frame.scoped&&frame.actors.size()==1);
    Put(native+0x48,matrices);

    Put(weapon,ads_class);Put(weapon+0x949,std::uint8_t{0});Put(weapon+0x950,std::uint8_t{1});
    assert(provider.scene(frame)&&frame.scoped==false);
    Put(weapon+0x949,std::uint8_t{1});Put(weapon+0x950,std::uint8_t{0});
    assert(provider.scene(frame)&&frame.scoped==true); // The verified ADS getter is +0x949.
    Put(weapon,derived_weapon_class);Put(weapon+0x238,std::uint8_t{1});
    Put(handle_static+0x67,std::array<std::uint8_t,2>{1,0});
    for(auto slot:{0,3,4,5,6}) {
        Put(weapon+0x58,std::int32_t{slot});
        assert(provider.scene(frame)&&frame.firing==false&&frame.scoped==false);
        for(auto trigger:{AimTrigger::Always,AimTrigger::Fire,AimTrigger::Scope,AimTrigger::ScopeOrFire})
            assert(!AimTriggered(frame,trigger));
    }
    Put(weapon+0x58,std::int32_t{7});
    assert(provider.scene(frame)&&!frame.weapon_type&&!frame.firing&&!frame.scoped);
    Put(weapon+0x58,std::int32_t{2});
    assert(provider.scene(frame)&&frame.weapon_type==WeaponType::Sidearm&&frame.firing==true);

    bool weapon_changed=false;
    MemoryRead changing_weapon=[&](std::uint64_t address,void* output,std::size_t size) {
        const bool ok=Read(address,output,size);
        if(address==weapon+0x238&&!weapon_changed) {
            Put(inventory+0x40,weapon+0x2000);weapon_changed=true;
        }
        return ok;
    };
    actions_provider=MakeLiveProvider(changing_weapon,module);
    assert(actions_provider.scene(frame)&&!frame.weapon_type&&!frame.scoped&&!frame.firing);
    Put(inventory+0x40,weapon);
    bool pawn_changed=false;
    MemoryRead changing_pawn=[&](std::uint64_t address,void* output,std::size_t size) {
        const bool ok=Read(address,output,size);
        if(address==handle_static+0x67&&!pawn_changed) {
            Put(controller+0x58,localpawn+0x1000);pawn_changed=true;
        }
        return ok;
    };
    actions_provider=MakeLiveProvider(changing_pawn,module);
    assert(!actions_provider.scene(frame)&&frame.actors.empty());
    Put(controller+0x58,localpawn);Put(localpawn+0x3f8,std::uint8_t{0});
    assert(provider.scene(frame)&&!frame.weapon_type&&!frame.firing&&!frame.scoped);
    Put(localpawn+0x3f8,std::uint8_t{1});
    // A camera-only refresh cannot make a held-fire sample fresh.
    GameReader action_reader(Read,provider);
    assert(action_reader.read(frame,3040,1904,100)&&frame.firing==true&&frame.weapon_type==WeaponType::Sidearm);
    Put(handle_static+0x67,std::array<std::uint8_t,2>{0,0});
    assert(action_reader.refresh_camera(frame,3040,1904,200));
    assert(frame.timestamp_ms==100&&frame.firing==true&&frame.weapon_type==WeaponType::Sidearm);
    assert(action_reader.read(frame,3040,1904,201)&&frame.firing==false);
    // Distance follows current local and enemy Transform positions each read.
    const std::uint64_t local_transform=0x180000,local_native=0x181000,
        enemy_transform=0x182000,enemy_native=0x183000,position_data=0x184000,
        position_trs=0x185000,position_parents=0x186000;
    Put(localpawn+0x18,local_transform);Put(local_transform+0x10,local_native);
    Put(pawn+0x18,enemy_transform);Put(enemy_transform+0x10,enemy_native);
    Put(local_native+0x40,position_data);Put(local_native+0x48,std::uint32_t{0});
    Put(enemy_native+0x40,position_data);Put(enemy_native+0x48,std::uint32_t{1});
    Put(position_data+8,position_trs);Put(position_data+0x10,position_parents);
    Put(position_parents,std::int32_t{-1});Put(position_parents+4,std::int32_t{-1});
    Put(position_trs,std::array<float,10>{0,0,0,0,0,0,1,1,1,1});
    Put(position_trs+40,std::array<float,10>{3,0,4,0,0,0,1,1,1,1});
    assert(provider.scene(frame));Near(frame.actors[0].distance,5);
    assert(frame.actors[0].drawing_root);Near(frame.actors[0].drawing_root->x,3);
    assert(frame.actors[0].motion&&frame.actors[0].motion->source==MotionSource::Local&&
           frame.actors[0].motion->identity[0]==enemy_transform);
    Near(frame.actors[0].motion->position.x,3);
    Near(frame.actors[0].drawing_root->y,0);Near(frame.actors[0].drawing_root->z,4);
    Put(position_trs,std::array<float,10>{0,0,4,0,0,0,1,1,1,1});
    assert(provider.scene(frame));Near(frame.actors[0].distance,3);
    Put(position_trs+40,std::array<float,10>{6,0,4,0,0,0,1,1,1,1});
    assert(provider.scene(frame));Near(frame.actors[0].distance,6);
    struct Vitals {std::int32_t armor,max_armor,level;float health;std::int32_t max_health;};
    Put(info+0x148,Vitals{45,100,20,72.5f,100});
    const std::uint64_t nickname=0x146000;
    Put(info+0x70,nickname);Put(nickname+0x10,std::int32_t{6});
    Put(nickname+0x14,std::array<std::uint16_t,6>{0x73a9,0x5bb6,0xd83d,0xde00,0xa,0xd800});
    assert(provider.scene(frame));Near(frame.actors[0].health->current,72.5f);
    Near(frame.actors[0].armor->current,45);Near(frame.actors[0].armor->maximum,100);
    assert(frame.actors[0].name==u8"玩家😀�");
    // Same-camp actors still carry live details for free-for-all drawing;
    // the local pawn in the same roster remains excluded at the source.
    Put(info+0x138,std::int32_t{1});
    assert(provider.scene(frame)&&frame.actors.size()==1&&!frame.actors[0].enemy);
    assert(frame.actors[0].id==pawn&&frame.actors[0].health&&frame.actors[0].armor);
    assert(frame.actors[0].name==u8"玩家😀�");
    Put(info+0x138,std::int32_t{2});
    Put(info+0x148,Vitals{0,100,20,NAN,100});assert(provider.scene(frame));
    assert(!frame.actors[0].health&&frame.actors[0].armor&&frame.actors[0].armor->current==0);
    // A replacement/invalid IL2CPP string must invalidate the name cache.
    Put(info+0x70,nickname+0x100);Put(nickname+0x110,std::int32_t{100000});
    assert(provider.scene(frame)&&frame.actors[0].name.empty());
    Put(info+0x148,Vitals{0,0,20,50,100});assert(provider.scene(frame));
    assert(frame.actors[0].health&&!frame.actors[0].armor);
    // Semantic fallback identifies a name, never a fixed child-array index.
    const std::uint64_t mesh=0x150000,bone=0x151000,boneobject=0x152000,bonename=0x153003;
    Put(pawn+0x468,mesh);Put(mesh+0x10,bone);Put(bone+0x38,boneobject);Put(boneobject+0x68,bonename);
    const char head_name[]="b_Head";for(std::size_t i=0;i<sizeof(head_name);++i)Put(bonename+i,head_name[i]);
    Put(bone+0x88,std::int32_t{0});Put(bone+0x40,data);Put(bone+0x48,std::uint32_t{0});
    Put(data+8,trs);Put(data+0x10,parents);Put(parents,std::int32_t{-1});
    Put(trs,std::array<float,10>{5,6,7,0,0,0,1,1,1,1});
    Actor actor;assert(provider.semantic_bones(pawn,actor));
    const auto head_index=static_cast<std::size_t>(Bone::Head);
    assert(actor.joints[head_index].valid);Near(actor.joints[head_index].world.x,5);
    // A unique current name-tree transform replaces a stale cached value.
    actor.joints[head_index]={{9,9,9},true};
    assert(provider.semantic_bones(pawn,actor));Near(actor.joints[head_index].world.x,5);
    // Cached names still fetch new TRS data; they never cache world positions.
    Put(trs,std::array<float,10>{8,6,7,0,0,0,1,1,1,1});
    assert(provider.semantic_bones(pawn,actor));Near(actor.joints[head_index].world.x,8);
    bool trs_changed=false;
    MemoryRead changed_trs=[&](std::uint64_t address,void* output,std::size_t size) {
        const bool ok=Read(address,output,size);
        if (address==trs&&!trs_changed) {
            Put(trs,std::array<float,10>{12,6,7,0,0,0,1,1,1,1});trs_changed=true;
        }
        return ok;
    };
    auto pose_provider=MakeLiveProvider(changed_trs,module);
    assert(pose_provider.semantic_bones(pawn,actor));Near(actor.joints[head_index].world.x,12);
    Put(bone+0x78,std::uint64_t{0x154000});Put(0x154000,bone);Put(bone+0x88,std::int32_t{1});
    Actor cyclic;assert(!provider.semantic_bones(pawn,cyclic));assert(!cyclic.joints[head_index].valid);
    // A training robot has duplicate names in a static mannequin and an
    // animated b_Root branch. Child ordering must not select the static pose.
    Put(bone+0x88,std::int32_t{0});
    const std::uint64_t robot=0x160000,robot_object=0x161000,robot_children=0x162000;
    const std::uint64_t rig=0x163000,rig_object=0x164000,rig_children=0x165000;
    const std::uint64_t moving_head=0x166000,moving_object=0x167000,replacement=0x168000,replacement_object=0x169000;
    auto named=[&](std::uint64_t node,std::uint64_t object,std::uint64_t text,const char* name) {
        Put(node+0x38,object);Put(object+0x68,text);Put(node+0x88,std::int32_t{0});
        for (std::size_t i=0;i<=std::strlen(name);++i) Put(text+i,name[i]);
    };
    named(robot,robot_object,0x16a003,"Robot");named(rig,rig_object,0x16b003,"b_Root");
    named(moving_head,moving_object,0x16c003,"b_Head");named(replacement,replacement_object,0x16d003,"b_Head");
    Put(mesh+0x10,robot);Put(robot+0x78,robot_children);Put(robot+0x88,std::int32_t{2});
    Put(robot_children,rig);Put(robot_children+8,bone); // Static copy visited first.
    Put(rig+0x78,rig_children);Put(rig+0x88,std::int32_t{1});Put(rig_children,moving_head);
    Put(moving_head+0x40,data);Put(moving_head+0x48,std::uint32_t{1});
    Put(replacement+0x40,data);Put(replacement+0x48,std::uint32_t{2});
    Put(parents+4,std::int32_t{-1});Put(parents+8,std::int32_t{-1});
    Put(trs+40,std::array<float,10>{21,6,7,0,0,0,1,1,1,1});
    Put(trs+80,std::array<float,10>{35,6,7,0,0,0,1,1,1,1});
    auto robot_provider=MakeLiveProvider(Read,module);Actor robot_actor;
    assert(robot_provider.semantic_bones(pawn,robot_actor));Near(robot_actor.joints[head_index].world.x,21);
    Put(trs+40,std::array<float,10>{24,6,7,0,0,0,1,1,1,1});
    assert(robot_provider.semantic_bones(pawn,robot_actor));Near(robot_actor.joints[head_index].world.x,24);
    // Swapping content of a child allocation invalidates cached paths even
    // when all old native nodes, the allocation and its count are unchanged.
    Put(rig_children,replacement);
    assert(robot_provider.semantic_bones(pawn,robot_actor));Near(robot_actor.joints[head_index].world.x,35);
    Put(robot_children,bone);Put(robot_children+8,rig); // Reverse traversal order.
    assert(robot_provider.semantic_bones(pawn,robot_actor));Near(robot_actor.joints[head_index].world.x,35);
    // A one-off knee read failure must not cache an incomplete leg forever.
    const std::uint64_t right_calf=0x170000,right_foot=0x171000;
    named(right_calf,0x172000,0x174003,"b_RightLeg");
    named(right_foot,0x173000,0x175003,"b_RightAnkle");
    Put(rig+0x88,std::int32_t{3});Put(rig_children+8,right_calf);Put(rig_children+16,right_foot);
    Put(right_calf+0x40,data);Put(right_calf+0x48,std::uint32_t{3});
    Put(right_foot+0x40,data);Put(right_foot+0x48,std::uint32_t{4});
    Put(parents+12,std::int32_t{-1});Put(parents+16,std::int32_t{-1});
    Put(trs+120,std::array<float,10>{35,3,7,0,0,0,1,1,1,1});
    Put(trs+160,std::array<float,10>{35,1,7,0,0,0,1,1,1,1});
    bool missed_knee=false;
    MemoryRead one_miss=[&](std::uint64_t address,void* output,std::size_t size){
        if(address==right_calf+0x40&&!missed_knee){missed_knee=true;return false;}
        return Read(address,output,size);
    };
    auto retry_provider=MakeLiveProvider(one_miss,module);Actor recovered;
    assert(!retry_provider.semantic_bones(pawn,recovered)&&missed_knee);
    assert(retry_provider.semantic_bones(pawn,recovered));
    assert(recovered.joints[static_cast<std::size_t>(Bone::RightCalf)].valid&&
           recovered.joints[static_cast<std::size_t>(Bone::RightFoot)].valid);
    Near(recovered.joints[static_cast<std::size_t>(Bone::RightCalf)].world.y,3);
    Near(recovered.joints[static_cast<std::size_t>(Bone::RightFoot)].world.y,1);
    // Foot tips must come from the same animated branch as the legs, even
    // when the static mannequin has an identical toe name.
    const std::uint64_t right_toe=0x190000,left_foot=0x191000,left_toe=0x192000,static_toe=0x193000;
    const std::uint64_t right_children=0x194000,left_children=0x195000;
    named(right_toe,0x196000,0x19a003,"b_RightToe");
    named(left_foot,0x197000,0x19b003,"b_LeftAnkle");
    named(left_toe,0x198000,0x19c003,"b_LeftToe");
    named(static_toe,0x199000,0x19d003,"b_RightToe");
    Put(robot+0x88,std::int32_t{3});Put(robot_children+16,static_toe);
    Put(rig+0x88,std::int32_t{4});Put(rig_children+24,left_foot);
    Put(right_foot+0x78,right_children);Put(right_foot+0x88,std::int32_t{1});Put(right_children,right_toe);
    Put(left_foot+0x78,left_children);Put(left_foot+0x88,std::int32_t{1});Put(left_children,left_toe);
    for (auto entry:{std::pair{right_toe,5u},std::pair{left_foot,6u},
                     std::pair{left_toe,7u},std::pair{static_toe,8u}}) {
        Put(entry.first+0x40,data);Put(entry.first+0x48,entry.second);
        Put(parents+entry.second*4,std::int32_t{-1});
    }
    Put(trs+200,std::array<float,10>{35,1,7.25f,0,0,0,1,1,1,1});
    Put(trs+240,std::array<float,10>{34,1,7,0,0,0,1,1,1,1});
    Put(trs+280,std::array<float,10>{34,1,7.25f,0,0,0,1,1,1,1});
    Put(trs+320,std::array<float,10>{999,1,7,0,0,0,1,1,1,1});
    unsigned unrelated_updates=0;
    MemoryRead unrelated_animation=[&](std::uint64_t address,void* output,std::size_t size){
        const bool ok=Read(address,output,size);
        if(address==trs&&size>=40){
            Put(trs,std::array<float,10>{float(++unrelated_updates),6,7,0,0,0,1,1,1,1});
        }
        return ok;
    };
    auto independent_pose=MakeLiveProvider(unrelated_animation,module);Actor independent_actor;
    assert(independent_pose.semantic_bones(pawn,independent_actor)&&unrelated_updates>=2);
    Near(independent_actor.joints[head_index].world.x,35);
    const auto left_index=static_cast<std::size_t>(Bone::LeftToes);
    const auto right_index=static_cast<std::size_t>(Bone::RightToes);
    Actor feet;assert(robot_provider.semantic_bones(pawn,feet));
    assert(feet.joints[left_index].valid&&feet.joints[right_index].valid);
    Near(feet.joints[right_index].world.x,35);Near(feet.joints[left_index].world.z,7.25f);
    Put(trs+200,std::array<float,10>{35,1.2f,7.3f,0,0,0,1,1,1,1});
    Put(trs+280,std::array<float,10>{34,1.1f,7.4f,0,0,0,1,1,1,1});
    assert(robot_provider.semantic_bones(pawn,feet));
    Near(feet.joints[right_index].world.y,1.2f);Near(feet.joints[left_index].world.z,7.4f);
    bool missed_toe=false;
    MemoryRead toe_miss=[&](std::uint64_t address,void* output,std::size_t size) {
        if (address==right_toe+0x40&&!missed_toe) {missed_toe=true;return false;}
        return Read(address,output,size);
    };
    auto feet_retry=MakeLiveProvider(toe_miss,module);Actor retry_feet;
    assert(!feet_retry.semantic_bones(pawn,retry_feet)&&missed_toe);
    assert(feet_retry.semantic_bones(pawn,retry_feet)&&retry_feet.joints[right_index].valid);
    // Removing an animated toe cannot pick up the static copy or preserve an
    // invented current position. The other foot remains readable.
    Put(right_foot+0x88,std::int32_t{0});feet={};
    assert(robot_provider.semantic_bones(pawn,feet));
    assert(!feet.joints[right_index].valid&&feet.joints[left_index].valid);
    Put(right_foot+0x88,std::int32_t{1});feet={};
    assert(robot_provider.semantic_bones(pawn,feet)&&feet.joints[right_index].valid);
    Near(feet.joints[right_index].world.z,7.3f);
    AlgorithmProviderIntegration();
    return 0;
}
