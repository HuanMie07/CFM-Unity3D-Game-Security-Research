#include "cfm/tracking.hpp"
#include "cfm/ballistic.hpp"
#include "cfm/collision.hpp"
#include "cfm/smoke.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <unistd.h>

namespace cfm {
namespace {
using U=std::uint64_t;
constexpr U kTraceRva=0x41a657c,kDownstreamRva=0x41a79ac;
U Now(){return std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();}
bool Finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
float Scalar(__uint128_t q){float v=0;std::memcpy(&v,&q,4);return v;}
bool Close(Vec3 a,Vec3 b,float e){return std::abs(a.x-b.x)<=e&&std::abs(a.y-b.y)<=e&&std::abs(a.z-b.z)<=e;}
template<class T>bool Read(const MemoryRead& read,U address,T& out){
    out={};return read&&address>=0x10000&&address<(U{1}<<48)-sizeof(out)&&read(address,&out,sizeof(out));
}
}

std::optional<TrackingSolution> SolveTracking(const Frame& f,const TrackingConfig& c,U now,
                                             TrackingSolveDiagnostics* diagnostics){
    TrackingSolveDiagnostics local;
    auto& d=diagnostics?*diagnostics:local;d={};
    const auto reject=[&](const char* gate,const char* message)->std::optional<TrackingSolution>{
        d.gate=gate;d.message=message;return {};
    };
    if(!c.enabled||c.trigger!=TrackingTrigger::CpuHardwareBreakpoint||c.hold_ms<1||c.hold_ms>500||
       c.prediction_adjust_ms<-50||c.prediction_adjust_ms>50||
       static_cast<int>(c.activation)<0||static_cast<int>(c.activation)>3)
        return reject("configuration","追踪未启用或配置无效");
    if(!f.valid)return reject("frame-invalid","等待有效对局数据");
    if(f.observer_or_replay)return reject("observer-or-replay","观察／死亡回放中，追踪暂停");
    if(now<f.timestamp_ms)return reject("frame-future","采样时间尚未到达，追踪暂停");
    d.frame_age_ms=now-f.timestamp_ms;
    if(d.frame_age_ms>static_cast<U>(std::min(c.hold_ms,50)))
        return reject("frame-stale","本地采样已超时，等待新帧");
    d.fire_component_ready=FireComponentReady(f,now);
    d.ballistic_direction_ready=BallisticReady(f,now);
    if(!d.fire_component_ready)return reject("ballistic","本地武器射击组件未就绪");
    if(f.weapon_type!=WeaponType::Main&&f.weapon_type!=WeaponType::Sidearm)
        return reject("weapon","当前不是已支持的主武器／副武器");
    d.activation_ready=AimTriggered(f,c.activation);
    if(!d.activation_ready)return reject("activation","等待追踪的开火／开镜触发条件");
    // These are selection-only settings. Neither the ordinary aim profile nor
    // its enable/ballistic/recoil/gyro settings participate in tracking.
    AimConfig selection;
    selection.part=c.part;selection.priority=c.priority;selection.radius_pixels=c.range_pixels;
    selection.max_distance=c.max_distance;selection.cover_check=c.cover_check;
    selection.smoke_check=c.smoke_check;selection.ballistic_aim=false;
    selection.max_frame_age_ms=std::min(c.hold_ms,150);
    d.cover_ready=f.cover&&f.cover->fresh(f.world_id,f.game_id,f.physics_scene,now);
    d.smoke_ready=SmokeReady(f,now,selection.max_frame_age_ms);
    if(c.cover_check&&!d.cover_ready)
        return reject("cover-unavailable","PhysX 掩体数据未就绪，追踪暂停");
    if(c.smoke_check&&!d.smoke_ready)
        return reject("smoke-unavailable","烟雾数据未就绪，追踪暂停");
    for(const auto& a:f.actors){
        if(IsLocalActor(f,a)||!a.alive||!a.enemy||!a.id||!std::isfinite(a.distance)||a.distance<0||a.distance>c.max_distance)continue;
        ++d.eligible_targets;
        if(a.network_id){
            if(!a.coordinate_timestamp_ms||now<a.coordinate_timestamp_ms)continue;
            const auto age=now-a.coordinate_timestamp_ms;
            if(!d.has_coordinate_age||age<d.newest_coordinate_age_ms)d.newest_coordinate_age_ms=age;
            d.has_coordinate_age=true;
            if(age>selection.max_frame_age_ms)continue;
        }
        ++d.fresh_targets;
    }
    const auto target=SelectTarget(f,selection,now);
    if(!target){
        if(!d.eligible_targets)return reject("no-eligible-target","没有符合阵营／存活／距离要求的目标");
        if(!d.fresh_targets)return reject("target-stale","目标坐标已过期，等待新鲜网络坐标");
        if(c.cover_check||c.smoke_check)
            return reject("target-filtered","目标未通过部位／范围／掩体／烟雾筛选");
        return reject("target-geometry","新鲜目标未通过部位／屏幕／范围筛选");
    }
    const auto origin=CameraOrigin(f.view_projection);
    if(!origin||!Finite(target->world))return reject("camera-or-point","相机或目标世界坐标无效");
    Vec3 delta{target->world.x-origin->x,target->world.y-origin->y,target->world.z-origin->z};
    const double length=std::sqrt(double(delta.x)*delta.x+double(delta.y)*delta.y+double(delta.z)*delta.z);
    if(!std::isfinite(length)||length<.1||length>100000)return reject("direction","目标方向长度无效");
    U expiry=f.timestamp_ms+std::min(c.hold_ms,50);
    for(const auto& a:f.actors)if(a.id==target->id&&a.network_id)
        expiry=std::min(expiry,a.coordinate_timestamp_ms+static_cast<U>(std::min(c.hold_ms,150)));
    // A direction must not outlive the visibility snapshots that admitted
    // it, even if no subsequent frame arrives to withdraw the target.
    if(c.cover_check)expiry=std::min(expiry,f.cover->timestamp_ms+150);
    if(c.smoke_check)expiry=std::min(expiry,f.smoke->timestamp_ms+selection.max_frame_age_ms);
    if(expiry<=now)return reject("lease-expired","目标在本次发布前已到有效期");
    d.point_name=target->point_name;d.cover_fallback=target->cover_fallback;
    d.gate="ready";d.message="追踪输入已就绪";
    return TrackingSolution{*target,*origin,
        {float(delta.x/length),float(delta.y/length),float(delta.z/length)},expiry};
}

bool CanReuseTrackingDirection(const Frame& f,const TrackingConfig& c,const TrackingSolution& s,Vec3 direction){
    if(!Finite(direction)||!Finite(s.origin)||!Finite(s.target.world))return false;
    const double norm=double(direction.x)*direction.x+double(direction.y)*direction.y+double(direction.z)*direction.z;
    if(std::abs(norm-1)>0.00001)return false;
    const Vec3 delta{s.target.world.x-s.origin.x,s.target.world.y-s.origin.y,s.target.world.z-s.origin.z};
    const double along=(double(delta.x)*direction.x+double(delta.y)*direction.y+double(delta.z)*direction.z)/norm;
    if(!std::isfinite(along)||along<=0)return false;
    const Vec3 endpoint{float(s.origin.x+direction.x*along),float(s.origin.y+direction.y*along),float(s.origin.z+direction.z*along)};
    const double dx=double(endpoint.x)-s.target.world.x,dy=double(endpoint.y)-s.target.world.y,dz=double(endpoint.z)-s.target.world.z;
    // Both bounds apply. A tiny angular change is not tiny at long range.
    if(dx*dx+dy*dy+dz*dz>0.005*0.005)return false;
    const auto screen=Project(f.view_projection,endpoint,f.width,f.height);
    if(!screen||screen->x<0||screen->x>f.width||screen->y<0||screen->y>f.height)return false;
    const double cx=double(screen->x)-f.width*0.5,cy=double(screen->y)-f.height*0.5;
    if(cx*cx+cy*cy>double(c.range_pixels)*c.range_pixels)return false;
    const double sx=double(screen->x)-s.target.screen.x,sy=double(screen->y)-s.target.screen.y;
    if(!std::isfinite(sx)||!std::isfinite(sy)||sx*sx+sy*sy>0.25*0.25)return false;
    if(c.cover_check&&(!f.cover||!f.cover->model||f.cover->model->raycast(s.origin,endpoint).state!=Occlusion::Clear))return false;
    if(c.smoke_check&&(!f.smoke||SmokeOccludes(*f.smoke,s.origin,endpoint)))return false;
    return true;
}

BulletTrackingRuntime::BulletTrackingRuntime(SelectedDriver& driver):driver_(driver){
    random_=0x9e3779b97f4a7c15ULL^Now()^static_cast<U>(getpid());
    lease_=std::thread(&BulletTrackingRuntime::lease_loop,this);
}
BulletTrackingRuntime::~BulletTrackingRuntime(){
    {std::lock_guard<std::mutex> lock(mutex_);stopping_=true;cv_.notify_all();}
    if(lease_.joinable())lease_.join();
    std::lock_guard<std::mutex> lock(mutex_);(void)disarm_locked("追踪已退出");
}
TrackingStatus BulletTrackingRuntime::status()const{std::lock_guard<std::mutex> lock(mutex_);return status_;}
bool BulletTrackingRuntime::probability_locked(int percent){
    if(percent<=0)return false;if(percent>=100)return true;
    random_^=random_<<13;random_^=random_>>7;random_^=random_<<17;
    return random_%100<static_cast<U>(percent);
}
bool BulletTrackingRuntime::disarm_locked(const std::string& reason){
    if(status_.armed&&!driver_.hwbp_remove()){
        cleanup_pending_=true;status_.message="断点撤销失败，正在重试："+driver_.error();
        status_.expires_ms=Now()+10;cv_.notify_all();return false;
    }
    cleanup_pending_=false;status_.armed=status_.active=false;status_.target=0;
    status_.watch_address=status_.expires_ms=0;status_.message=reason;
    last_hits_=last_verified_=0;cv_.notify_all();return true;
}
void BulletTrackingRuntime::reset(){
    std::lock_guard<std::mutex> lock(mutex_);
    predictor_.reset();
    if(!disarm_locked("追踪默认关闭"))return;
    status_={};pid_=0;base_=world_=game_=pawn_=weapon_=component_=0;
    decision_ready_=false;retry_ms_=retry_frame_ms_=0;require_fresh_retry_=false;
}
void BulletTrackingRuntime::lease_loop(){
    std::unique_lock<std::mutex> lock(mutex_);
    while(!stopping_){
        if(!status_.armed){cv_.wait(lock,[&]{return stopping_||status_.armed;});continue;}
        const auto deadline=status_.expires_ms;
        const auto time=std::chrono::steady_clock::time_point(std::chrono::milliseconds(deadline));
        if(cv_.wait_until(lock,time,[&]{return stopping_||!status_.armed||status_.expires_ms!=deadline;}))continue;
        ++status_.lease_timeouts;decision_ready_=false;
        status_.runtime_gate="lease-expired";
        (void)disarm_locked("目标数据超时，已停止方向替换");
    }
}
bool BulletTrackingRuntime::verify_site_locked(const Frame& f,int pid,U base,const MemoryRead& read){
    const auto component=f.ballistic->component_id;
    U type=0,owner=0,pawn=0,trace=0,inner=0;
    if(!Read(read,component,type)||!Read(read,component+0x10,owner)||owner!=f.local_weapon_id||
       !Read(read,component+0x28,pawn)||pawn!=f.local_pawn_id||
       !Read(read,type+0x450,trace)||trace!=base+0x41a61d4||
       !Read(read,type+0x460,inner)||inner!=base+0x41a7884)return false;
    // Version-specific instructions: owner read, direction argument moves,
    // downstream argument capture. Unknown/hotfixed paths stay disabled.
    const std::array<std::pair<U,std::uint32_t>,10> signature{{
        {kTraceRva,0xf9400a80},{0x41a658c,0xf9400288},
        {0x41a65ac,0x4eaa1d43},{0x41a65b0,0x4ea91d24},{0x41a65b4,0x4ea81d05},
        {0x41a78d0,0xaa0003f4},{0x41a78d4,0x2d1013e3},{0x41a78d8,0xbd008be5},
        {kDownstreamRva,0xf9400a95},{0x4195278,0xd63f0120}}};
    for(auto [rva,expected]:signature){std::uint32_t value=0;
        if(!Read(read,base+rva,value)||value!=expected)return false;}
    pid_=pid;base_=base;world_=f.world_id;game_=f.game_id;pawn_=f.local_pawn_id;
    weapon_=f.local_weapon_id;component_=component;return true;
}
bool BulletTrackingRuntime::poll_locked(U now){
    status_.record_stage="not-checked";if(!status_.armed)return true;
    const auto fail=[&](const char* stage){status_.record_stage=stage;status_.last_record_failure=stage;return false;};
    std::array<paradise_hwbp_record,2> r{};std::uint32_t count=0;
    if(!driver_.hwbp_get_records(0,0,r.data(),r.size(),&count))return fail("read");
    if(count!=2)return fail("count");
    if(r[0].pc!=base_+kTraceRva)return fail("trace-pc");
    if(r[1].pc!=base_+kDownstreamRva)return fail("downstream-pc");
    if(r[0].hit_count<last_hits_||r[1].hit_count<last_verified_)return fail("counter-regressed");
    if(r[0].hit_count>last_hits_){
        if(r[0].x20!=component_)return fail("component");
        const U delta=r[0].hit_count-last_hits_;
        status_.hits+=delta;status_.last_event_count=delta;status_.last_event_ms=now;
        (status_.active?status_.accepted:status_.rejected)+=delta;
        // Decide BEFORE the next observed shot batch. Multiple pellets/hits
        // in one sampling interval share that decision; this is not an
        // independent kernel-side random choice for every pellet.
        decision_=probability_locked(probability_);
    }
    if(status_.active&&r[1].hit_count>last_verified_&&r[1].x20==component_&&
       Close({Scalar(r[1].q3),Scalar(r[1].q4),Scalar(r[1].q5)},direction_,.00001f))
        status_.verified+=r[1].hit_count-last_verified_;
    last_hits_=r[0].hit_count;last_verified_=r[1].hit_count;
    status_.record_stage="ready";status_.record_failure_streak=0;return true;
}
BulletTrackingRuntime::PublishResult BulletTrackingRuntime::publish_locked(const TrackingSolution& s,bool redirect){
    ++status_.publish_attempts;
    const auto start=std::chrono::steady_clock::now();
    struct Duration {TrackingStatus& status;std::chrono::steady_clock::time_point start;
        ~Duration(){status.max_publish_ms=std::max(status.max_publish_ms,
            std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());}
    } duration{status_,start};
    if(Now()>=s.expires_ms)return PublishResult::Expired;
    // The vendor copies whole records without synchronising with exception
    // handlers. Revoke the previous point instead of mutating live vectors.
    if(!disarm_locked("正在更新射线方向"))return PublishResult::DriverFailure;
    paradise_hwbp_point_config point{component_+0x10,PARADISE_HWBP_READ,8,PARADISE_HWBP_ALL_THREADS,0};
    if(!driver_.hwbp_set(&point,1)){
        // A failed ioctl/verification may still have installed our points.
        // The driver ownership guard never removes somebody else's table.
        status_.armed=true;status_.expires_ms=Now();cv_.notify_all();return PublishResult::DriverFailure;
    }
    status_.armed=true;status_.watch_address=point.address;
    // Give the watchdog an immediate deadline even if seeding fails.
    status_.expires_ms=s.expires_ms;cv_.notify_all();
    paradise_hwbp_record patch{};patch.pc=base_+kTraceRva;
    std::memcpy(&patch.q8,&s.direction.z,4);std::memcpy(&patch.q9,&s.direction.y,4);
    std::memcpy(&patch.q10,&s.direction.x,4);
    if(!driver_.hwbp_set_record(0,0,&patch))return PublishResult::DriverFailure;
    paradise_hwbp_record downstream{};downstream.pc=base_+kDownstreamRva;
    for(auto reg:{PARADISE_REG_X20,PARADISE_REG_Q3,PARADISE_REG_Q4,PARADISE_REG_Q5})
        PARADISE_BP_SET_MASK(&downstream,reg,PARADISE_BP_OP_READ);
    if(!driver_.hwbp_set_record(0,1,&downstream))return PublishResult::DriverFailure;
    for(auto reg:{PARADISE_REG_X20,PARADISE_REG_Q11,PARADISE_REG_Q12,PARADISE_REG_Q13})
        PARADISE_BP_SET_MASK(&patch,reg,PARADISE_BP_OP_READ);
    if(redirect)for(auto reg:{PARADISE_REG_Q8,PARADISE_REG_Q9,PARADISE_REG_Q10})
        PARADISE_BP_SET_MASK(&patch,reg,PARADISE_BP_OP_WRITE);
    // Q payload was seeded with NONE masks; enabling it does not race a
    // vector change. PC/SP/X registers and camera memory are never written.
    if(Now()>=s.expires_ms)return PublishResult::Expired;
    if(!driver_.hwbp_set_record(0,0,&patch))return PublishResult::DriverFailure;
    if(Now()>=s.expires_ms)return PublishResult::Expired;
    direction_=s.direction;status_.active=redirect;status_.target=s.target.id;
    last_hits_=last_verified_=0;return PublishResult::Ready;
}
void BulletTrackingRuntime::update(const TrackingConfig& c,const Frame& f,U now,
                                  bool allowed,int pid,U base,const MemoryRead& read){
    std::lock_guard<std::mutex> lock(mutex_);
    const auto start=std::chrono::steady_clock::now();
    struct Duration {TrackingStatus& s;std::chrono::steady_clock::time_point t;
        ~Duration(){s.max_update_ms=std::max(s.max_update_ms,
            std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count());}
    } duration{status_,start};
    ++status_.updates;status_.selection={};status_.prediction={};status_.runtime_gate="cleanup";
    if(!c.enabled||!c.prediction_enabled||!allowed)predictor_.reset();
    if(pid_&&(pid_!=pid||base_!=base))predictor_.reset();
    if(cleanup_pending_&&!disarm_locked("追踪已撤销"))return;
    if(!c.enabled){status_.runtime_gate="disabled";decision_ready_=false;(void)disarm_locked("追踪已关闭");return;}
    if(!allowed||!driver_.ready()||pid<=0||!base){
        status_.runtime_gate="input-unavailable";
        decision_ready_=false;(void)disarm_locked("等待游戏前台、有效连接；菜单内暂停");return;}
    if(c.trigger!=TrackingTrigger::CpuHardwareBreakpoint||c.probability_percent<0||c.probability_percent>100){
        status_.runtime_gate="configuration";
        (void)disarm_locked("追踪仅支持硬件断点同步方向写回");return;}
    // Keep fresh motion history while waiting for fire/scope; activation
    // gates direction publication, not the sampler needed to detect it.
    if(c.prediction_enabled)predictor_.observe(f,now);
    auto solution=SolveTracking(f,c,now,&status_.selection);
    if(c.prediction_enabled){
        status_.prediction.stage="no-target";
        if(solution&&!predictor_.apply(f,c,*solution,status_.prediction)){
            solution.reset();status_.selection.gate="prediction-filtered";
            status_.selection.message="预判落点未通过范围／掩体／烟雾校验";
        }
    }
    if(status_.selection.fire_component_ready&&!status_.selection.ballistic_direction_ready)++status_.binding_only_updates;
    for(std::size_t index=0;index<kTrackingSelectionGates.size();++index)
        if(!std::strcmp(status_.selection.gate,kTrackingSelectionGates[index])){++status_.selection_counts[index];break;}
    status_.runtime_gate="selection";
    if(!solution){decision_ready_=false;(void)disarm_locked(status_.selection.message);return;}
    if(now<retry_ms_||(require_fresh_retry_&&f.timestamp_ms<=retry_frame_ms_)){
        status_.runtime_gate="retry-wait";++status_.retry_waits;return;
    }
    const bool changed=pid_!=pid||base_!=base||world_!=f.world_id||game_!=f.game_id||
        pawn_!=f.local_pawn_id||weapon_!=f.local_weapon_id||component_!=f.ballistic->component_id||!status_.supported;
    if(changed){
        status_.runtime_gate="path-unverified";
        if(!disarm_locked("正在核对本地射击路径"))return;
        status_.supported=verify_site_locked(f,pid,base,read);decision_ready_=false;
        if(!status_.supported){retry_ms_=now+500;status_.message="当前武器／版本射击路径未验证，未写入";return;}
    }
    if(!poll_locked(now)){
        ++status_.record_failures;status_.runtime_gate="record-failure";
        (void)disarm_locked("射击记录校验失败，等待新帧重新验证");
        status_.supported=false;decision_ready_=false;require_fresh_retry_=true;retry_frame_ms_=f.timestamp_ms;
        status_.record_failure_streak=std::min(status_.record_failure_streak+1,6u);
        retry_ms_=now+TrackingRecordRetryDelay(status_.record_failure_streak);return;
    }
    require_fresh_retry_=false;
    if(!decision_ready_||probability_!=c.probability_percent){
        probability_=c.probability_percent;decision_=probability_locked(probability_);decision_ready_=true;
    }
    const bool same_direction=direction_.x==solution->direction.x&&direction_.y==solution->direction.y&&direction_.z==solution->direction.z;
    const bool keep=status_.armed&&status_.target==solution->target.id&&status_.active==decision_&&
        (same_direction||CanReuseTrackingDirection(f,c,*solution,direction_));
    if(!keep){
        const auto result=publish_locked(*solution,decision_);
        if(result==PublishResult::Expired){
            // Expiring during publication is a freshness miss, not a driver
            // fault. Withdraw it, then retry on the next fresh frame rather
            // than discarding another 500 ms of otherwise eligible shots.
            ++status_.publish_expired;status_.runtime_gate="publish-expired";
            decision_ready_=false;(void)disarm_locked("方向发布期间数据过期，等待下一新鲜帧");return;
        }
        if(result==PublishResult::DriverFailure){
            ++status_.publish_failures;status_.runtime_gate="publish-driver-failure";
            const auto error=driver_.error();
            (void)disarm_locked("方向写回未就绪："+error);retry_ms_=now+500;return;
        }
    }else if(!Close(direction_,solution->direction,.000001f)){
        ++status_.direction_updates_avoided;
    }
    if(Now()>=solution->expires_ms){
        decision_ready_=false;status_.runtime_gate="lease-expired";
        (void)disarm_locked("本次目标数据已到期，等待下一新鲜帧");return;
    }
    status_.expires_ms=solution->expires_ms;cv_.notify_all();
    status_.runtime_gate=status_.active?"ready":"probability-skipped";
    status_.message=status_.active?"本地射线方向替换已就绪 · 不输出陀螺":"本射击批次由概率跳过 · 不输出陀螺";
}
} // namespace cfm
