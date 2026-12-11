#include "cfm/touch.hpp"
#include "cfm/input.hpp"
#include <algorithm>
#include <cmath>
namespace cfm {
std::optional<TouchPoint> TouchCoordinates(Vec2 p,int rotation,const TouchGeometry& g,int slot){
    if(!std::isfinite(p.x)||!std::isfinite(p.y)||p.x<0||p.x>1||p.y<0||p.y>1||rotation<0||rotation>3||
       g.min_x<0||g.min_y<0||g.max_x<=g.min_x||g.max_y<=g.min_y||slot<0||slot>=g.slots||slot>9)return {};
    Vec2 natural=p;
    switch(rotation){case 1:natural={1-p.y,p.x};break;case 2:natural={1-p.x,1-p.y};break;case 3:natural={p.y,1-p.x};break;}
    return TouchPoint{slot,static_cast<std::uint32_t>(std::lround(g.min_x+double(natural.x)*(g.max_x-g.min_x))),
        static_cast<std::uint32_t>(std::lround(g.min_y+double(natural.y)*(g.max_y-g.min_y)))};
}
TouchFilter::TouchFilter(TouchGeometry g):geometry_(g){geometry_.slots=std::clamp(g.slots,1,32);}
bool TouchFilter::empty()const{for(int i=0;i<geometry_.slots;++i)if(slots_[i].id>=0)return false;return true;}
void TouchFilter::route(TouchRoutingPlan p){plan_=p;capture_=capture_id_=-1;suppress_=false;
    activation_presses_=0;
    for(auto& s:slots_){s.classified=false;s.blocked=false;s.cancelled=false;s.published=-1;}}
std::vector<TouchEvent> TouchFilter::cancel_output(){
    std::vector<TouchEvent> out;
    for(int i=0;i<geometry_.slots;++i)if(slots_[i].published>=0){
        out.push_back({3,0x2f,i});out.push_back({3,0x39,-1});slots_[i].published=-1;
    }
    out.push_back({1,0x14a,0});out.push_back({0,0,0});return out;
}
TouchSnapshot TouchFilter::snapshot()const{
    TouchSnapshot result;result.available=valid_;result.geometry=geometry_;
    result.activation_presses=activation_presses_;
    for(int i=0;i<geometry_.slots;++i){const auto& s=slots_[i];if(s.id<0)continue;
        const Vec2 p{float(s.axes[0x35]-geometry_.min_x)/std::max(1,geometry_.max_x-geometry_.min_x),
                     float(s.axes[0x36]-geometry_.min_y)/std::max(1,geometry_.max_y-geometry_.min_y)};
        if(!s.have[0x35]||!s.have[0x36]||p.x<0||p.x>1||p.y<0||p.y>1){result.available=false;continue;}
        result.contacts.push_back({i,s.id,p});
        if(i==capture_&&s.id==capture_id_&&!s.cancelled)result.captured=true;
    }return result;
}
std::vector<TouchEvent> TouchFilter::feed(TouchEvent e){
    if(e.type==0&&e.code==3){valid_=false;capture_=capture_id_=-1;return cancel_output();}
    if(e.type==3){
        if(e.code==0x2f){current_=e.value>=0&&e.value<geometry_.slots?e.value:-1;return {};}
        if(current_<0)return {};
        auto& s=slots_[current_];
        if(e.code==0x39){
            if(s.id!=e.value){s.id=e.value;s.classified=false;s.blocked=false;s.cancelled=false;}
        }else if(e.code<64){s.axes[e.code]=e.value;s.have[e.code]=true;}
        return {};
    }
    if(e.type==1&&e.code!=0x14a){
        // Physical finger-count keys include the consumed contact. The relay
        // uses filtered type-B IDs and intentionally has no count-key caps.
        if(e.code!=0x145&&e.code!=0x14d&&e.code!=0x14e&&e.code!=0x14f&&e.code!=0x148)extras_.push_back(e);
        return {};
    }
    if(e.type!=0||e.code!=0)return {};
    if(!valid_){extras_.clear();return {};}
    bool any_blocked=false;int first_blocked=-1;
    for(int i=0;i<geometry_.slots;++i){auto& s=slots_[i];if(s.id<0)continue;
        const auto p=MapTouch(float(s.axes[0x35]-geometry_.min_x)/std::max(1,geometry_.max_x-geometry_.min_x),
            float(s.axes[0x36]-geometry_.min_y)/std::max(1,geometry_.max_y-geometry_.min_y),plan_.width,plan_.height,plan_.rotation);
        const bool known=s.have[0x35]&&s.have[0x36]&&s.axes[0x35]>=geometry_.min_x&&s.axes[0x35]<=geometry_.max_x&&
            s.axes[0x36]>=geometry_.min_y&&s.axes[0x36]<=geometry_.max_y;
        const bool inside=known&&std::hypot(p.x-plan_.centre.x*plan_.width,p.y-plan_.centre.y*plan_.height)<=plan_.radius;
        if(!known){valid_=false;capture_=capture_id_=-1;extras_.clear();return cancel_output();}
        if(!s.classified){s.classified=true;s.blocked=plan_.enabled&&(plan_.calibration||inside);}
        if(s.blocked){any_blocked=true;if(first_blocked<0)first_blocked=i;if(!inside)s.cancelled=true;}
    }
    if(capture_>=0&&(slots_[capture_].id!=capture_id_||slots_[capture_].cancelled)){
        capture_=capture_id_=-1;suppress_=any_blocked;
    }
    if(!any_blocked)suppress_=false;
    if(capture_<0&&!suppress_&&first_blocked>=0&&!plan_.calibration){
        capture_=first_blocked;capture_id_=slots_[capture_].id;
        ++activation_presses_;
    }
    std::vector<TouchEvent> out;out.swap(extras_);int count=0;
    for(int i=0;i<geometry_.slots;++i){auto& s=slots_[i];
        const int next=s.id>=0&&!s.blocked&&s.have[0x35]&&s.have[0x36]?s.id:-1;
        if(next<0&&s.published<0)continue;
        out.push_back({3,0x2f,i});
        if(s.published>=0&&s.published!=next)out.push_back({3,0x39,-1});
        if(next>=0){
            if(s.published!=next)out.push_back({3,0x39,next});
            for(unsigned a=0x30;a<=0x3d;++a)if(a!=0x39&&s.have[a])out.push_back({3,static_cast<unsigned short>(a),s.axes[a]});
            ++count;
        }s.published=next;
    }
    out.push_back({1,0x14a,count?1:0});out.push_back({0,0,0});return out;
}
TouchLease::TouchLease(Writer w,int timeout):writer_(std::move(w)),timeout_ms_(std::max(20,timeout)){worker_=std::thread([this]{run();});}
TouchLease::~TouchLease(){
    {std::lock_guard<std::mutex> lock(mutex_);quit_=true;for(int i=0;i<3&&point_;++i)release_locked();}cv_.notify_all();worker_.join();
}
bool TouchLease::release_locked(){
    if(!point_)return true;
    bool ok=false;try{ok=writer_&&writer_(*point_,false);}catch(...){}
    if(ok){++status_.ups;point_.reset();status_.down=false;status_.slot=-1;return true;}
    status_.fault=true;return false;
}
bool TouchLease::set(std::optional<TouchPoint> next){
    std::lock_guard<std::mutex> lock(mutex_);
    if(!next)return release_locked();
    if(status_.fault)return false;
    if(point_&&(point_->slot!=next->slot||point_->x!=next->x||point_->y!=next->y)){
        status_.fault=true;release_locked();return false;
    }
    if(!point_){
        point_=next;status_.slot=next->slot;status_.down=true;
        bool ok=false;try{ok=writer_&&writer_(*point_,true);}catch(...){}
        if(!ok){status_.fault=true;release_locked();return false;}++status_.downs;
    }
    deadline_=std::chrono::steady_clock::now()+std::chrono::milliseconds(timeout_ms_);cv_.notify_all();return true;
}
bool TouchLease::reset_fault(){std::lock_guard<std::mutex> lock(mutex_);if(!release_locked())return false;status_.fault=false;return true;}
TouchLease::Status TouchLease::status()const{std::lock_guard<std::mutex> lock(mutex_);return status_;}
void TouchLease::run(){
    std::unique_lock<std::mutex> lock(mutex_);
    while(!quit_){
        cv_.wait_for(lock,std::chrono::milliseconds(20));
        if(quit_)break;
        if(point_&&(status_.fault||std::chrono::steady_clock::now()>=deadline_)){
            if(!status_.fault){status_.fault=true;++status_.timeouts;}
            release_locked();
        }
    }
}
}
