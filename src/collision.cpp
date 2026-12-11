#include "cfm/collision.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace cfm {
namespace {
Vec3 Add(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 Sub(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 Mul(Vec3 a,float s){return {a.x*s,a.y*s,a.z*s};}
float Dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec3 Cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
bool Finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
bool ValidQuat(Quaternion q){
    const float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    return std::isfinite(n)&&std::abs(n-1)<0.01f;
}
Quaternion Conjugate(Quaternion q){return {-q.x,-q.y,-q.z,q.w};}
Quaternion Product(Quaternion a,Quaternion b){
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
            a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
            a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
bool ValidScale(const MeshScale& s){
    return Finite(s.scale)&&ValidQuat(s.rotation)&&
        std::abs(s.scale.x)>0.000001f&&std::abs(s.scale.y)>0.000001f&&std::abs(s.scale.z)>0.000001f;
}
Vec3 Unscale(const MeshScale& s,Vec3 v){
    v=Rotate(s.rotation,v);v={v.x/s.scale.x,v.y/s.scale.y,v.z/s.scale.z};
    return Rotate(Conjugate(s.rotation),v);
}
float Component(Vec3 p,int axis){return axis==0?p.x:axis==1?p.y:p.z;}
struct Bounds {
    Vec3 min{INFINITY,INFINITY,INFINITY},max{-INFINITY,-INFINITY,-INFINITY};
    void add(Vec3 v){
        min={std::min(min.x,v.x),std::min(min.y,v.y),std::min(min.z,v.z)};
        max={std::max(max.x,v.x),std::max(max.y,v.y),std::max(max.z,v.z)};
    }
    void add(const Bounds& b){add(b.min);add(b.max);}
    bool valid() const{return Finite(min)&&Finite(max)&&min.x<=max.x&&min.y<=max.y&&min.z<=max.z;}
};
struct Ray { Vec3 from{},delta{}; float low=0,high=1; };
bool Slabs(const Bounds& b,const Ray& ray,float& low,float& high){
    low=ray.low;high=ray.high;
    for(int i=0;i<3;++i){
        const double p=Component(ray.from,i),d=Component(ray.delta,i);
        const double min=Component(b.min,i),max=Component(b.max,i);
        if(std::abs(d)<1e-14){if(p<min||p>max)return false;continue;}
        double a=(min-p)/d,c=(max-p)/d;if(a>c)std::swap(a,c);
        low=std::max(low,static_cast<float>(a));high=std::min(high,static_cast<float>(c));
        if(low>high)return false;
    }
    return true;
}
struct Bvh {
    struct Node { Bounds bounds;std::uint32_t begin=0,count=0,left=0,right=0; };
    std::vector<Node> nodes;
    std::vector<std::uint32_t> order;
    void build(const std::vector<Bounds>& bounds){
        order.resize(bounds.size());std::iota(order.begin(),order.end(),0);
        nodes.clear();nodes.reserve(bounds.size()*2);
        if(!bounds.empty())split(bounds,0,static_cast<std::uint32_t>(bounds.size()));
    }
    std::uint32_t split(const std::vector<Bounds>& bounds,std::uint32_t begin,std::uint32_t count){
        const auto index=static_cast<std::uint32_t>(nodes.size());nodes.push_back({});
        Bounds box,centres;
        for(std::uint32_t i=begin;i<begin+count;++i){
            const auto& b=bounds[order[i]];box.add(b);centres.add(Mul(Add(b.min,b.max),0.5f));
        }
        nodes[index].bounds=box;
        if(count<=4){nodes[index].begin=begin;nodes[index].count=count;return index;}
        const auto ext=Sub(centres.max,centres.min);
        const int axis=ext.x>=ext.y&&ext.x>=ext.z?0:ext.y>=ext.z?1:2;
        const auto middle=begin+count/2;
        std::nth_element(order.begin()+begin,order.begin()+middle,order.begin()+begin+count,
            [&](auto a,auto b){return Component(Add(bounds[a].min,bounds[a].max),axis)<
                                     Component(Add(bounds[b].min,bounds[b].max),axis);});
        const auto left=split(bounds,begin,count/2),right=split(bounds,middle,count-count/2);
        nodes[index].left=left;nodes[index].right=right;return index;
    }
    template<class F> void visit(Ray ray,float& nearest,F&& hit)const{
        if(nodes.empty())return;
        // Balanced trees and the bounded input sizes keep stack depth < 32.
        std::array<std::uint32_t,64> stack{};std::size_t size=1;
        while(size){
            const auto& n=nodes[stack[--size]];float low=0,high=0;
            ray.high=nearest;if(!Slabs(n.bounds,ray,low,high))continue;
            if(n.count){for(auto i=n.begin;i<n.begin+n.count;++i)hit(order[i],nearest);}
            else {stack[size++]=n.left;stack[size++]=n.right;}
        }
    }
};
Bounds TriangleBounds(const Triangle& t){Bounds b;b.add(t.a);b.add(t.b);b.add(t.c);return b;}
bool TriangleHit(const Triangle& t,const Ray& r,float& distance){
    const auto e1=Sub(t.b,t.a),e2=Sub(t.c,t.a),p=Cross(r.delta,e2);
    const double det=Dot(e1,p);
    const double tolerance=1e-8*std::sqrt(double(Dot(e1,e1))*Dot(e2,e2)*Dot(r.delta,r.delta));
    if(std::abs(det)<=tolerance)return false;
    const auto v=Sub(r.from,t.a);const double u=Dot(v,p)/det;
    if(u<0||u>1)return false;
    const auto q=Cross(v,e1);const double w=Dot(r.delta,q)/det;
    if(w<0||u+w>1)return false;
    const double f=Dot(e2,q)/det;
    if(f<r.low||f>distance)return false;
    distance=static_cast<float>(f);return true;
}
bool SphereHit(Vec3 centre,float radius,const Ray& ray,float& nearest){
    const auto p=Sub(ray.from,centre);
    const double a=Dot(ray.delta,ray.delta),b=Dot(p,ray.delta),c=Dot(p,p)-radius*radius;
    if(c<=0){nearest=ray.low;return true;}
    const double discriminant=b*b-a*c;if(a<=1e-20||discriminant<0)return false;
    const double f=(-b-std::sqrt(discriminant))/a;
    if(f<ray.low||f>nearest)return false;
    nearest=static_cast<float>(f);return true;
}
bool CapsuleHit(float radius,float half,const Ray& ray,float& nearest){
    const auto p=ray.from,d=ray.delta;
    const float cx=std::clamp(p.x,-half,half);
    if(Dot(Sub(p,{cx,0,0}),Sub(p,{cx,0,0}))<=radius*radius){nearest=ray.low;return true;}
    bool found=false;
    const double a=double(d.y)*d.y+double(d.z)*d.z;
    const double b=double(p.y)*d.y+double(p.z)*d.z,c=double(p.y)*p.y+double(p.z)*p.z-radius*radius;
    const double disc=b*b-a*c;
    if(a>1e-20&&disc>=0){
        const double f=(-b-std::sqrt(disc))/a,x=p.x+d.x*f;
        if(f>=ray.low&&f<=nearest&&x>=-half&&x<=half){nearest=static_cast<float>(f);found=true;}
    }
    found=SphereHit({-half,0,0},radius,ray,nearest)||found;
    found=SphereHit({half,0,0},radius,ray,nearest)||found;
    return found;
}
template<std::size_t N> bool Solve(std::array<std::array<double,N+1>,N>& a,std::array<double,N>& out){
    for(std::size_t i=0;i<N;++i){
        auto best=i;for(auto j=i+1;j<N;++j)if(std::abs(a[j][i])>std::abs(a[best][i]))best=j;
        if(!std::isfinite(a[best][i])||std::abs(a[best][i])<1e-12)return false;
        std::swap(a[i],a[best]);const auto pivot=a[i][i];
        for(auto j=i;j<=N;++j)a[i][j]/=pivot;
        for(std::size_t j=0;j<N;++j)if(j!=i){
            const auto factor=a[j][i];for(auto k=i;k<=N;++k)a[j][k]-=factor*a[i][k];
        }
    }
    for(std::size_t i=0;i<N;++i){out[i]=a[i][N];if(!std::isfinite(out[i]))return false;}
    return true;
}
}

bool ValidPose(const Pose& p){return Finite(p.position)&&ValidQuat(p.rotation);}
Vec3 Rotate(Quaternion q,Vec3 v){
    const Vec3 xyz{q.x,q.y,q.z};const auto t=Mul(Cross(xyz,v),2);
    return Add(v,Add(Mul(t,q.w),Cross(xyz,t)));
}
Pose Compose(const Pose& a,const Pose& b){return {Product(a.rotation,b.rotation),TransformPoint(a,b.position)};}
Pose Inverse(const Pose& p){const auto q=Conjugate(p.rotation);return {q,Rotate(q,Mul(p.position,-1))};}
Vec3 TransformPoint(const Pose& p,Vec3 v){return Add(Rotate(p.rotation,v),p.position);}
Vec3 ScalePoint(const MeshScale& s,Vec3 v){
    v=Rotate(s.rotation,v);v={v.x*s.scale.x,v.y*s.scale.y,v.z*s.scale.z};
    return Rotate(Conjugate(s.rotation),v);
}

struct CollisionMesh::Data {std::vector<Triangle> triangles;Bounds bounds;Bvh bvh;};
CollisionMesh::CollisionMesh(std::shared_ptr<const Data> d):data_(std::move(d)){}
std::shared_ptr<const CollisionMesh> CollisionMesh::Build(std::vector<Triangle> triangles){
    if(triangles.empty()||triangles.size()>300000)return {};
    auto data=std::make_shared<Data>();data->triangles=std::move(triangles);
    std::vector<Bounds> boxes;boxes.reserve(data->triangles.size());
    for(const auto& t:data->triangles){
        if(!Finite(t.a)||!Finite(t.b)||!Finite(t.c))return {};
        const auto b=TriangleBounds(t);data->bounds.add(b);boxes.push_back(b);
    }
    data->bvh.build(boxes);
    return std::shared_ptr<const CollisionMesh>(new CollisionMesh(std::move(data)));
}
std::size_t CollisionMesh::triangle_count()const{return data_->triangles.size();}

struct CollisionScene::Data {
    std::vector<Collider> colliders;std::vector<std::uint32_t> bounded,planes;
    Bvh bvh;std::size_t triangles=0;
};
CollisionScene::CollisionScene(std::shared_ptr<const Data> d):data_(std::move(d)){}
std::shared_ptr<const CollisionScene> CollisionScene::Build(std::vector<Collider> colliders){
    if(colliders.size()>50000)return {};
    auto data=std::make_shared<Data>();data->colliders=std::move(colliders);
    std::vector<Bounds> boxes;
    for(std::uint32_t i=0;i<data->colliders.size();++i){
        const auto& c=data->colliders[i];if(!ValidPose(c.pose))return {};
        Bounds local;
        if(c.kind==GeometryKind::Plane){data->planes.push_back(i);continue;}
        if(c.kind==GeometryKind::Mesh){
            if(!c.mesh||!ValidScale(c.mesh_scale))return {};
            local=c.mesh->data_->bounds;data->triangles+=c.mesh->triangle_count();
        }else{
            Vec3 ext=c.half_extents;
            if(c.kind==GeometryKind::Sphere||c.kind==GeometryKind::Capsule){
                if(!std::isfinite(c.radius)||c.radius<=0||!std::isfinite(c.half_height)||c.half_height<0)return {};
                ext={c.radius+(c.kind==GeometryKind::Capsule?c.half_height:0),c.radius,c.radius};
            }
            if(!Finite(ext)||ext.x<=0||ext.y<=0||ext.z<=0)return {};
            local.min=Mul(ext,-1);local.max=ext;
        }
        Bounds world;
        for(int corner=0;corner<8;++corner){
            Vec3 v{corner&1?local.max.x:local.min.x,corner&2?local.max.y:local.min.y,
                   corner&4?local.max.z:local.min.z};
            if(c.kind==GeometryKind::Mesh)v=ScalePoint(c.mesh_scale,v);
            world.add(TransformPoint(c.pose,v));
        }
        if(!world.valid())return {};
        data->bounded.push_back(i);boxes.push_back(world);
    }
    data->bvh.build(boxes);
    return std::shared_ptr<const CollisionScene>(new CollisionScene(std::move(data)));
}
RayResult CollisionScene::raycast(Vec3 from,Vec3 to)const{
    if(!Finite(from)||!Finite(to)||!data_)return {};
    const auto delta=Sub(to,from);const float length=std::sqrt(Dot(delta,delta));
    if(!std::isfinite(length)||length<=0.002f)return {};
    Ray world{from,delta,0.001f/length,1-0.001f/length};
    float nearest=world.high;RayResult result{Occlusion::Clear,0,1};
    const auto check=[&](std::uint32_t index,float& f){
        const auto& c=data_->colliders[index];const auto inv=Inverse(c.pose);
        Ray local{TransformPoint(inv,from),Rotate(inv.rotation,delta),world.low,f};
        bool hit=false;
        switch(c.kind){
        case GeometryKind::Box:{
            const Bounds b{Mul(c.half_extents,-1),c.half_extents};float hi=0,lo=0;
            hit=Slabs(b,local,lo,hi);if(hit)f=lo;break;
        }
        case GeometryKind::Sphere:hit=SphereHit({},c.radius,local,f);break;
        case GeometryKind::Capsule:hit=CapsuleHit(c.radius,c.half_height,local,f);break;
        case GeometryKind::Plane:
            if(std::abs(local.delta.x)>1e-12f){
                const float t=-local.from.x/local.delta.x;hit=t>=world.low&&t<=f;if(hit)f=t;
            }break;
        case GeometryKind::Mesh:{
            local.from=Unscale(c.mesh_scale,local.from);local.delta=Unscale(c.mesh_scale,local.delta);
            const auto& mesh=*c.mesh->data_;
            mesh.bvh.visit(local,f,[&](auto j,float& t){if(TriangleHit(mesh.triangles[j],local,t))hit=true;});
            break;
        }
        }
        if(hit)result={Occlusion::Blocked,c.id,f};
    };
    data_->bvh.visit(world,nearest,[&](auto i,float& f){check(data_->bounded[i],f);});
    for(auto i:data_->planes)check(i,nearest);
    return result;
}
std::size_t CollisionScene::collider_count()const{return data_->colliders.size();}
std::size_t CollisionScene::triangle_count()const{return data_->triangles;}
bool CoverSnapshot::fresh(std::uint64_t world,std::uint64_t game,std::uint64_t scene,
                          std::uint64_t now,std::uint64_t age)const{
    return model&&error.empty()&&world&&game&&scene&&world==world_id&&game==game_id&&scene==physics_scene&&
           timestamp_ms&&now>=timestamp_ms&&now-timestamp_ms<=age;
}
std::optional<Vec3> CameraOrigin(const Matrix4& matrix){
    const auto& m=matrix.v;
    if(double(m[12])*m[12]+double(m[13])*m[13]+double(m[14])*m[14]<1e-12)return {};
    std::array<std::array<double,4>,3> a{};
    const int rows[]={0,1,3};
    for(int i=0;i<3;++i)for(int j=0;j<4;++j)a[i][j]=j==3?-m[rows[i]*4+j]:m[rows[i]*4+j];
    std::array<double,3> out{};if(!Solve(a,out))return {};
    const Vec3 eye{static_cast<float>(out[0]),static_cast<float>(out[1]),static_cast<float>(out[2])};
    return Finite(eye)?std::optional<Vec3>(eye):std::nullopt;
}
std::optional<Vec3> UnprojectAtDepth(const Matrix4& matrix,Vec2 screen,Vec3 point,float width,float height){
    if(width<=0||height<=0||!Finite(point)||!std::isfinite(screen.x)||!std::isfinite(screen.y))return {};
    const auto& m=matrix.v;
    const double w=double(m[12])*point.x+double(m[13])*point.y+double(m[14])*point.z+m[15];
    if(!std::isfinite(w)||w<=0.0001)return {};
    const double z=(double(m[8])*point.x+double(m[9])*point.y+double(m[10])*point.z+m[11])/w;
    const double rhs[]={2.0*screen.x/width-1,1-2.0*screen.y/height,z,1};
    std::array<std::array<double,5>,4> a{};
    for(int i=0;i<4;++i){for(int j=0;j<4;++j)a[i][j]=m[i*4+j];a[i][4]=rhs[i];}
    std::array<double,4> out{};if(!Solve(a,out)||std::abs(out[3])<1e-12)return {};
    const Vec3 result{static_cast<float>(out[0]/out[3]),static_cast<float>(out[1]/out[3]),
                      static_cast<float>(out[2]/out[3])};
    return Finite(result)?std::optional<Vec3>(result):std::nullopt;
}
} // namespace cfm
