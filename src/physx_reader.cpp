#include "cfm/physx_reader.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace cfm {
namespace {
constexpr std::uint64_t kSceneSlot=0x143a8b8,kLayersSlot=0xc8acdf0;
bool Pointer(std::uint64_t p){return p>=0x10000&&p<(1ULL<<48)&&(p&7)==0;}
template<class T>T At(const unsigned char* b,std::size_t offset){T v{};std::memcpy(&v,b+offset,sizeof(v));return v;}
std::uint64_t Hash(const void* ptr,std::size_t n,std::uint64_t h=1469598103934665603ULL){
    const auto* b=static_cast<const unsigned char*>(ptr);
    for(std::size_t i=0;i<n;++i){h^=b[i];h*=1099511628211ULL;}return h;
}
std::uint64_t Now(){return std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();}
}

struct PhysxReader::Impl {
    MemoryRead memory;std::uint64_t unity=0,il2cpp=0,scene=0,world=0,game=0,tick=0;
    std::size_t bytes=0;std::chrono::steady_clock::time_point deadline;
    std::string error;
    struct MeshEntry {std::uint64_t tick=0,hash=0;std::shared_ptr<const CollisionMesh> model;};
    std::unordered_map<std::uint64_t,MeshEntry> meshes;
    std::uint64_t previous_hash=0;
    std::shared_ptr<const CollisionScene> previous_model;
    bool fail(const char* message){if(error.empty())error=message;return false;}
    bool read(std::uint64_t a,void* p,std::size_t n){
        if(!memory||a<0x10000||a>=(1ULL<<48)||n>(8U<<20)-bytes||
           std::chrono::steady_clock::now()>deadline)return fail("PhysX read budget or address invalid");
        bytes+=n;return memory(a,p,n)||fail("PhysX memory read failed");
    }
    template<class T>bool value(std::uint64_t address,T& v){v={};return read(address,&v,sizeof(v));}
    bool layer_mask(std::uint32_t& mask){
        std::uint64_t slot=0,klass=0,fields=0,name=0;
        if(!value(il2cpp+kLayersSlot,slot)||!Pointer(slot)||!value(slot,klass)||!Pointer(klass)||
           !value(klass+0x10,name)||!value(klass+0xa0,fields)||!Pointer(fields))return fail("Layers class unavailable");
        std::array<char,7> text{};if(!read(name,text.data(),text.size())||std::strcmp(text.data(),"Layers"))
            return fail("Unexpected Layers class");
        std::array<std::int32_t,26> layers{};if(!read(fields,layers.data(),sizeof(layers)))return false;
        // PhysicsUtil.TraceWorldStaticNoWater plus vehicle geometry. Pawn,
        // first-person, trigger, water, UI and hollow layers are excluded.
        mask=0;for(auto index:{2,5,6,7,25}){
            const auto layer=layers[index];if(layer<0||layer>31)return fail("Invalid cover layer index");
            mask|=std::uint32_t(1)<<layer;
        }
        if(layers[2]!=12||layers[5]!=14||layers[6]!=17||layers[7]!=18||layers[25]!=28)
            return fail("Unsupported Unity layer mapping");
        return true;
    }
    bool actor_pose(std::uint64_t address,const std::array<unsigned char,0x170>& a,Pose& pose){
        const auto type=At<std::uint16_t>(a.data(),8);std::uint64_t source=0;
        if(type==6){
            source=address+0x90;
            if(At<std::uint32_t>(a.data(),0x58)&0x40)source=At<std::uint64_t>(a.data(),0x60)+0xb0;
            Pose again{};
            if(!value(source,pose)||!value(source,again)||std::memcmp(&pose,&again,sizeof(pose)))
                return fail("Static actor pose changed during read");
        }else if(type==5){
            Pose body_actor=At<Pose>(a.data(),0xb0),body_world=At<Pose>(a.data(),0x130),again{};
            source=address+0xb0;
            if(At<std::uint32_t>(a.data(),0x16c)&0x200){
                source=At<std::uint64_t>(a.data(),0x60)+0xd0;
                if(!value(source,body_actor))return false;
            }
            if(!value(source,again)||std::memcmp(&body_actor,&again,sizeof(again))||
               !value(address+0x130,again)||std::memcmp(&body_world,&again,sizeof(again))||
               !ValidPose(body_actor)||!ValidPose(body_world))return fail("Dynamic actor pose changed during read");
            pose=Compose(body_world,Inverse(body_actor));
        }else return fail("Unsupported rigid actor type");
        return ValidPose(pose)||fail("Invalid rigid actor pose");
    }
    std::shared_ptr<const CollisionMesh> mesh(std::uint64_t p,int geometry,std::uint64_t& fingerprint){
        if(!Pointer(p)){fail("Invalid collision mesh pointer");return {};}
        auto cached=meshes.find(p);
        if(cached!=meshes.end()&&cached->second.tick==tick){fingerprint=cached->second.hash;return cached->second.model;}
        std::array<unsigned char,0xf0> h{},again{};
        if(!read(p,h.data(),h.size()))return {};
        const auto type=At<std::uint16_t>(h.data(),8);
        const auto vtable=At<std::uint64_t>(h.data(),0);
        std::vector<Triangle> triangles;std::uint64_t hash=0;
        if(geometry==5){
            if(type!=3||vtable!=unity+0x12a3a30){fail("Unsupported triangle mesh layout");return {};}
            const auto nv=At<std::uint32_t>(h.data(),0x20),nt=At<std::uint32_t>(h.data(),0x24);
            const auto vertices=At<std::uint64_t>(h.data(),0x28),indices=At<std::uint64_t>(h.data(),0x30);
            const bool small=(h[0xe0]&2)!=0;
            if(nv<3||nv>200000||nt<1||nt>300000||!Pointer(vertices)||!Pointer(indices)){
                fail("Triangle mesh counts or storage invalid");return {};
            }
            std::vector<Vec3> v(nv);std::vector<unsigned char> ix(std::size_t(nt)*3*(small?2:4));
            if(!read(vertices,v.data(),v.size()*sizeof(Vec3))||!read(indices,ix.data(),ix.size()))return {};
            hash=Hash(h.data()+0x20,0x18);hash=Hash(&h[0xe0],1,hash);
            hash=Hash(v.data(),v.size()*sizeof(Vec3),hash);hash=Hash(ix.data(),ix.size(),hash);
            triangles.reserve(nt);
            for(std::size_t i=0;i<std::size_t(nt)*3;i+=3){
                std::array<std::uint32_t,3> x{};
                for(int j=0;j<3;++j)x[j]=small?At<std::uint16_t>(ix.data(),(i+j)*2):At<std::uint32_t>(ix.data(),(i+j)*4);
                if(x[0]>=nv||x[1]>=nv||x[2]>=nv){fail("Triangle index outside mesh");return {};}
                triangles.push_back({v[x[0]],v[x[1]],v[x[2]]});
            }
            if(!read(p,again.data(),again.size())||std::memcmp(h.data()+0x20,again.data()+0x20,0x18)||
               h[0xe0]!=again[0xe0]||At<std::uint64_t>(again.data(),0)!=vtable)
                {fail("Triangle mesh changed during read");return {};}
        }else{
            if(type!=2||vtable!=unity+0x12a3210){fail("Unsupported convex mesh layout");return {};}
            const auto edges=At<std::uint16_t>(h.data(),0x44);const auto nv=h[0x46],np=h[0x47];
            const auto polygons=At<std::uint64_t>(h.data(),0x48);
            if(nv<4||np<4||edges>4096||!Pointer(polygons)){fail("Convex mesh header invalid");return {};}
            std::vector<unsigned char> poly(std::size_t(np)*20);
            std::vector<Vec3> v(nv);
            if(!read(polygons,poly.data(),poly.size())||!read(polygons+poly.size(),v.data(),v.size()*sizeof(Vec3)))return {};
            std::size_t count=0;
            for(std::size_t i=0;i<np;++i){
                const auto base=At<std::uint16_t>(poly.data(),i*20+0x10);
                const auto n=poly[i*20+0x12];
                if(n<3||n>nv){fail("Convex polygon invalid");return {};}
                count=std::max(count,std::size_t(base)+n);
            }
            if(count>65025){fail("Convex indices exceed budget");return {};}
            std::vector<unsigned char> ix(count);
            const auto index_ptr=polygons+std::size_t(np)*20+std::size_t(nv)*15+std::size_t(edges)*2;
            if(!read(index_ptr,ix.data(),ix.size()))return {};
            hash=Hash(h.data()+0x44,0xc);hash=Hash(poly.data(),poly.size(),hash);
            hash=Hash(v.data(),v.size()*sizeof(Vec3),hash);hash=Hash(ix.data(),ix.size(),hash);
            for(std::size_t i=0;i<np;++i){
                const auto base=At<std::uint16_t>(poly.data(),i*20+0x10);
                const auto n=poly[i*20+0x12];
                for(std::size_t j=0;j<n;++j)if(ix[base+j]>=nv){fail("Convex vertex index outside mesh");return {};}
                for(std::size_t j=1;j+1<n;++j)triangles.push_back({v[ix[base]],v[ix[base+j]],v[ix[base+j+1]]});
            }
            if(!read(p,again.data(),again.size())||std::memcmp(h.data()+0x44,again.data()+0x44,0xc)||
               At<std::uint64_t>(again.data(),0)!=vtable){fail("Convex mesh changed during read");return {};}
        }
        // Mesh payloads are hashed every update, so refits and pointer reuse
        // cannot indefinitely retain obsolete geometry with unchanged counts.
        std::shared_ptr<const CollisionMesh> model;
        if(cached!=meshes.end()&&cached->second.hash==hash)model=cached->second.model;
        else model=CollisionMesh::Build(std::move(triangles));
        if(!model){fail("Collision mesh contains invalid vertices");return {};}
        meshes[p]={tick,hash,model};fingerprint=hash;return model;
    }
    bool shape(std::uint64_t p,std::uint32_t mask,const Pose& actor,
               std::vector<Collider>& colliders,std::uint64_t& hash){
        std::array<unsigned char,0xc8> s{},again{};
        if(!Pointer(p)||!read(p,s.data(),s.size()))return fail("Shape storage unavailable");
        if(At<std::uint64_t>(s.data(),0)!=unity+0x129da20||At<std::uint16_t>(s.data(),8)!=7)
            return fail("Unsupported NpShape layout");
        const auto layer=At<std::uint32_t>(s.data(),0x50);
        if(layer>31)return fail("Invalid shape query layer");
        if(!(mask&(std::uint32_t(1)<<layer)))return true;
        const auto flags=At<std::uint32_t>(s.data(),0x38);
        const auto stream_ptr=At<std::uint64_t>(s.data(),0x40);
        std::array<unsigned char,0x68> stream{};
        if((flags&0x45)&&(!Pointer(stream_ptr)||!read(stream_ptr,stream.data(),stream.size())))return false;
        const auto shape_flags=(flags&0x40)?stream[0x34]:s[0x90];
        if(!(shape_flags&2)||(shape_flags&4))return true;
        const auto* geometry=(flags&1)?stream.data()+0x38:s.data()+0x98;
        const auto type=At<std::uint32_t>(geometry,0);
        const Pose local=(flags&4)?At<Pose>(stream.data(),0):At<Pose>(s.data(),0x70);
        if(!ValidPose(local))return fail("Shape pose invalid");
        Collider c;c.id=p;c.pose=Compose(actor,local);std::uint64_t mesh_hash=0;
        switch(type){
        case 0:c.kind=GeometryKind::Sphere;c.radius=At<float>(geometry,4);break;
        case 1:c.kind=GeometryKind::Plane;break;
        case 2:c.kind=GeometryKind::Capsule;c.radius=At<float>(geometry,4);c.half_height=At<float>(geometry,8);break;
        case 3:c.kind=GeometryKind::Box;c.half_extents=At<Vec3>(geometry,4);break;
        case 4:case 5:
            c.kind=GeometryKind::Mesh;c.mesh_scale.scale=At<Vec3>(geometry,4);
            c.mesh_scale.rotation=At<Quaternion>(geometry,0x10);
            c.mesh=mesh(At<std::uint64_t>(geometry,type==4?0x20:0x28),type,mesh_hash);
            if(!c.mesh)return false;
            break;
        case 6:return fail("Heightfield layout is not verified for this build");
        default:return fail("Unsupported collision geometry");
        }
        if(!read(p,again.data(),again.size())||At<std::uint32_t>(again.data(),0x38)!=flags||
           At<std::uint64_t>(again.data(),0x40)!=stream_ptr||
           std::memcmp(s.data()+0x50,again.data()+0x50,0x10)||
           (!(flags&4)&&std::memcmp(s.data()+0x70,again.data()+0x70,sizeof(Pose)))||
           (!(flags&0x40)&&s[0x90]!=again[0x90])||
           (!(flags&1)&&std::memcmp(s.data()+0x98,again.data()+0x98,48)))
            return fail("Shape changed during read");
        if(flags&0x45){
            std::array<unsigned char,0x68> again_stream{};
            if(!read(stream_ptr,again_stream.data(),again_stream.size())||stream!=again_stream)
                return fail("Buffered shape changed during read");
        }
        hash=Hash(&p,sizeof(p),hash);hash=Hash(&c.pose,sizeof(c.pose),hash);
        hash=Hash(geometry,48,hash);hash=Hash(&mesh_hash,sizeof(mesh_hash),hash);
        colliders.push_back(std::move(c));return true;
    }
    std::shared_ptr<const CoverSnapshot> update(std::uint64_t w,std::uint64_t g,std::uint64_t timestamp){
        auto out=std::make_shared<CoverSnapshot>();out->world_id=w;out->game_id=g;out->timestamp_ms=timestamp;
        bytes=0;error.clear();deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(65);++tick;
        const auto build=[&]()->bool{
            if(!w||!g||!unity||!il2cpp)return fail("Cover scene unavailable");
            std::uint64_t current=0,vtable=0;
            if(!value(unity+kSceneSlot,current)||!Pointer(current)||!value(current,vtable)||vtable!=unity+0x129d600)
                return fail("Unexpected PhysX scene layout");
            out->physics_scene=current;
            if(current!=scene||w!=world||g!=game){
                meshes.clear();previous_model.reset();previous_hash=0;scene=current;world=w;game=g;
            }
            std::uint32_t mask=0;if(!layer_mask(mask))return false;
            struct Header {std::uint64_t list=0;std::uint32_t count=0,capacity=0;} header,again;
            if(!value(scene+0x15f8,header)||!Pointer(header.list)||header.count>20000||
               header.capacity<header.count||header.capacity>100000)return fail("Rigid actor roster invalid");
            std::vector<std::uint64_t> actors(header.count);
            if(header.count&&!read(header.list,actors.data(),actors.size()*8))return false;
            std::vector<Collider> colliders;colliders.reserve(header.count);std::unordered_set<std::uint64_t> seen;
            std::uint64_t hash=Hash(&mask,sizeof(mask));
            for(auto p:actors){
                if(!Pointer(p)||!seen.insert(p).second)return fail("Invalid or duplicate rigid actor");
                std::array<unsigned char,0x170> a{};if(!read(p,a.data(),a.size()))return false;
                const auto type=At<std::uint16_t>(a.data(),8),count=At<std::uint16_t>(a.data(),0x30);
                const auto vt=At<std::uint64_t>(a.data(),0),list=At<std::uint64_t>(a.data(),0x28);
                if((type!=5&&type!=6)||(vt!=unity+(type==5?0x129eb00:0x129f0e0))||count>1024)
                    return fail("Unsupported rigid actor layout");
                std::vector<std::uint64_t> shapes(count);
                if(count==1)shapes[0]=list;
                else if(count&&(!Pointer(list)||!read(list,shapes.data(),shapes.size()*8)))return false;
                if(type==5){
                    bool relevant=false;
                    for(auto q:shapes){std::uint32_t layer=0;
                        if(!Pointer(q)||!value(q+0x50,layer)||layer>31)return fail("Dynamic shape layer invalid");
                        relevant|=(mask&(std::uint32_t(1)<<layer))!=0;
                    }
                    if(!relevant)continue;
                }
                Pose pose{};if(count&&!actor_pose(p,a,pose))return false;
                for(auto q:shapes)if(!shape(q,mask,pose,colliders,hash))return false;
                std::array<unsigned char,0x38> check{};
                if(!read(p,check.data(),check.size())||At<std::uint64_t>(check.data(),0)!=vt||
                   At<std::uint64_t>(check.data(),0x28)!=list||At<std::uint16_t>(check.data(),0x30)!=count)
                    return fail("Actor shape list changed during read");
                if(count>1){std::vector<std::uint64_t> checks(count);
                    if(!read(list,checks.data(),checks.size()*8)||checks!=shapes)return fail("Shape identities changed");}
                if(colliders.size()>50000)return fail("Collider count exceeds budget");
            }
            std::vector<std::uint64_t> checks(header.count);std::uint64_t current_again=0;
            if(!value(unity+kSceneSlot,current_again)||current_again!=scene||
               !value(scene+0x15f8,again)||std::memcmp(&header,&again,sizeof(header))||
               (header.count&&(!read(header.list,checks.data(),checks.size()*8)||checks!=actors)))
                return fail("PhysX scene changed during read");
            // An empty roster is a loading state, never proof of clear rays.
            if(colliders.empty())return fail("No cover geometry in current scene");
            if(previous_model&&hash==previous_hash)out->model=previous_model;
            else out->model=CollisionScene::Build(std::move(colliders));
            if(!out->model)return fail("Invalid collision model");
            if(std::chrono::steady_clock::now()>deadline)return fail("PhysX build exceeded update budget");
            previous_model=out->model;previous_hash=hash;
            for(auto it=meshes.begin();it!=meshes.end();)if(it->second.tick!=tick)it=meshes.erase(it);else ++it;
            return true;
        };
        if(!build()){out->model.reset();out->error=error.empty()?"PhysX snapshot unavailable":error;}
        return out;
    }
};
PhysxReader::PhysxReader(MemoryRead m,std::uint64_t u,std::uint64_t i):impl_(std::make_unique<Impl>()){
    impl_->memory=std::move(m);impl_->unity=u;impl_->il2cpp=i;
}
PhysxReader::~PhysxReader()=default;
std::shared_ptr<const CoverSnapshot> PhysxReader::read(std::uint64_t w,std::uint64_t g,std::uint64_t t){return impl_->update(w,g,t);}

struct CoverSampler::Impl {
    PhysxReader reader;mutable std::mutex mutex;std::condition_variable wake;
    bool quit=false,enabled=false,lost=false;std::uint64_t world=0,game=0;
    std::function<bool()> batch_check;
    Stats stats;std::shared_ptr<const CoverSnapshot> latest;std::thread worker;
    Impl(MemoryRead m,std::uint64_t u,std::uint64_t i,std::function<bool()> check)
        :reader(std::move(m),u,i),batch_check(std::move(check)),worker([this]{run();}){}
    void lose(){lost=true;enabled=false;latest.reset();}
    void run(){
        std::unique_lock<std::mutex> lock(mutex);
        while(!quit){
            wake.wait(lock,[&]{return quit||enabled;});if(quit)break;
            const auto w=world,g=game;
            lock.unlock();
            if(batch_check&&!batch_check()){lock.lock();lose();continue;}
            const auto start=std::chrono::steady_clock::now();
            auto next=reader.read(w,g,Now());
            const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            const bool identity_ok=!batch_check||batch_check();
            lock.lock();++stats.attempts;stats.last_ms=ms;
            if(!identity_ok){lose();continue;}
            if(enabled&&w==world&&g==game){stats.successes+=bool(next->model);latest=std::move(next);}
            // Roughly 30 Hz, independent of both bone sampling and drawing.
            wake.wait_until(lock,start+std::chrono::milliseconds(33),[&]{return quit||!enabled||w!=world||g!=game;});
        }
    }
};
CoverSampler::CoverSampler(MemoryRead m,std::uint64_t u,std::uint64_t i,std::function<bool()> check)
    :impl_(std::make_unique<Impl>(std::move(m),u,i,std::move(check))){}
CoverSampler::~CoverSampler(){stop();}
void CoverSampler::request(const Frame& f,bool enabled){
    std::lock_guard<std::mutex> lock(impl_->mutex);
    enabled=enabled&&!impl_->lost;
    const auto w=f.valid?f.world_id:0,g=f.valid?f.game_id:0;
    const bool changed=enabled!=impl_->enabled||w!=impl_->world||g!=impl_->game;
    if(changed)impl_->latest.reset();
    impl_->enabled=enabled;impl_->world=w;impl_->game=g;
    if(changed)impl_->wake.notify_all();
}
std::shared_ptr<const CoverSnapshot> CoverSampler::snapshot(Stats& stats)const{
    std::lock_guard<std::mutex> lock(impl_->mutex);stats=impl_->stats;return impl_->latest;
}
void CoverSampler::stop(){
    {std::lock_guard<std::mutex> lock(impl_->mutex);impl_->quit=true;impl_->wake.notify_all();}
    if(impl_->worker.joinable())impl_->worker.join();
}
} // namespace cfm
