#include "cfm/touch.hpp"
#include "cfm/input.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <thread>
#include <atomic>
#include <stdexcept>
using namespace cfm;
namespace {
void Coordinates(){
    TouchGeometry g{10,19050,20,30420,10};
    for(int rotation=0;rotation<4;++rotation)for(Vec2 p: {Vec2{0,0},Vec2{1,1},Vec2{.123f,.876f}}){
        auto out=TouchCoordinates(p,rotation,g,9);assert(out);
        auto back=MapTouch(float(out->x-g.min_x)/(g.max_x-g.min_x),float(out->y-g.min_y)/(g.max_y-g.min_y),3040,1904,rotation);
        assert(std::abs(back.x-p.x*3040)<.15f&&std::abs(back.y-p.y*1904)<.15f);
    }
    assert(!TouchCoordinates({NAN,0},0,g,9));assert(!TouchCoordinates({1.1f,0},0,g,9));
    assert(!TouchCoordinates({0,0},4,g,9));assert(!TouchCoordinates({0,0},0,g,10));
    g.max_x=g.min_x;assert(!TouchCoordinates({0,0},0,g,0));
}
void Start(TouchFilter& f,int slot,int id,int x,int y){
    f.feed({3,0x2f,slot});f.feed({3,0x39,id});f.feed({3,0x35,x});f.feed({3,0x36,y});
}
bool Has(const std::vector<TouchEvent>& out,int type,int code,int value){
    for(const auto& e:out)if(e.type==type&&e.code==code&&e.value==value)return true;return false;
}
void Filter(){
    TouchFilter f({0,1000,0,600,10});TouchRoutingPlan p;p.enabled=true;p.width=1000;p.height=600;
    p.centre={.2f,.5f};p.radius=80;f.route(p);
    Start(f,0,100,200,300);auto out=f.feed({0,0,0});assert(f.snapshot().captured);
    assert(f.snapshot().activation_presses==1);
    assert(!Has(out,3,0x39,100)&&Has(out,1,0x14a,0)); // Blocked, not merely hidden.
    Start(f,1,101,800,400);out=f.feed({0,0,0});assert(Has(out,3,0x39,101)&&Has(out,1,0x14a,1));
    f.feed({3,0x2f,1});f.feed({3,0x35,200});out=f.feed({0,0,0});
    assert(!Has(out,3,0x39,-1)); // Uncaptured finger sliding into the zone stays with the game.
    Start(f,2,102,210,300);out=f.feed({0,0,0});assert(!Has(out,3,0x39,102));
    assert(f.snapshot().activation_presses==1); // A second held finger is not a new activation.
    f.feed({3,0x2f,0});f.feed({3,0x35,400});out=f.feed({0,0,0});assert(!f.snapshot().captured);
    f.feed({3,0x35,200});f.feed({0,0,0});assert(!f.snapshot().captured); // Sliding back does not rearm.
    assert(f.snapshot().activation_presses==1);
    f.feed({3,0x39,-1});f.feed({0,0,0});assert(!f.snapshot().captured); // Do not adopt second held finger.
    f.feed({3,0x2f,2});f.feed({3,0x39,-1});f.feed({0,0,0});
    Start(f,0,103,200,300);out=f.feed({0,0,0});assert(f.snapshot().captured&&!Has(out,3,0x39,103));
    assert(f.snapshot().activation_presses==2);
    out=f.cancel_output();assert(Has(out,3,0x39,-1)&&Has(out,1,0x14a,0));
    out=f.feed({0,3,0});assert(!f.snapshot().available&&!f.snapshot().captured);
    Start(f,3,104,700,300);assert(f.feed({0,0,0}).empty());
    TouchFilter cal({0,1000,0,600,10});p.calibration=true;cal.route(p);
    Start(cal,0,20,800,300);Start(cal,1,21,200,300);out=cal.feed({0,0,0});
    assert(!Has(out,3,0x39,20)&&!Has(out,3,0x39,21)&&!cal.snapshot().captured);
    assert(cal.snapshot().activation_presses==0); // Calibration is not a gameplay press.
    TouchFilter bad({0,1000,0,600,10});bad.route(p);Start(bad,0,30,1001,300);bad.feed({0,0,0});
    assert(!bad.snapshot().available);
    // Filter physical tool-count keys, but retain unrelated hardware keys.
    TouchFilter keys({0,1000,0,600,10});keys.route(p);keys.feed({1,0x14d,1});keys.feed({1,115,1});
    out=keys.feed({0,0,0});assert(!Has(out,1,0x14d,1)&&Has(out,1,115,1));
    // Routing geometry uses display rotation, not raw sensor axes.
    TouchFilter rotated({0,1000,0,600,10});p.calibration=false;p.rotation=1;p.centre={.2f,.5f};rotated.route(p);
    Start(rotated,0,50,500,120);rotated.feed({0,0,0});assert(rotated.snapshot().captured);
    assert(rotated.snapshot().activation_presses==1);
    // A complete tap remains observable after UP, even before the UI samples.
    TouchFilter tap({0,1000,0,600,10});p.rotation=0;tap.route(p);
    Start(tap,0,60,200,300);tap.feed({0,0,0});
    tap.feed({3,0x39,-1});tap.feed({0,0,0});
    assert(!tap.snapshot().captured&&tap.snapshot().activation_presses==1);
    Start(tap,0,61,200,300);tap.feed({0,0,0});
    tap.feed({3,0x39,-1});tap.feed({0,0,0});
    assert(!tap.snapshot().captured&&tap.snapshot().activation_presses==2);
    tap.route({});assert(tap.snapshot().activation_presses==0);
    Start(tap,0,62,200,300);tap.feed({0,0,0});
    assert(!tap.snapshot().captured&&tap.snapshot().activation_presses==0);
}
void Lease(){
    std::atomic<int> downs{0},ups{0};std::atomic<bool> fail_down{false},fail_up{false};
    auto writer=[&](const TouchPoint& p,bool down){assert(p.slot==9);if(down){++downs;return !fail_down;}++ups;return !fail_up;};
    {
        TouchLease l(writer,120);assert(l.set(TouchPoint{9,10,20}));
        for(int i=0;i<8;++i){std::this_thread::sleep_for(std::chrono::milliseconds(15));assert(l.set(TouchPoint{9,10,20}));}
        assert(downs==1&&ups==0&&l.status().down);
        assert(l.set({}));assert(l.set({}));assert(ups==1);
        assert(l.set(TouchPoint{9,10,20}));
        for(int i=0;i<100&&!l.status().fault;++i)std::this_thread::sleep_for(std::chrono::milliseconds(10));
        assert(l.status().fault&&!l.status().down&&l.status().timeouts==1);
        assert(!l.set(TouchPoint{9,10,20}));assert(l.reset_fault());
        fail_down=true;const int before=ups;assert(!l.set(TouchPoint{9,10,20}));assert(ups>before);fail_down=false;
        assert(l.reset_fault());assert(l.set(TouchPoint{9,10,20}));fail_up=true;
        assert(!l.set({})&&l.status().down&&l.status().fault);fail_up=false;
        for(int i=0;i<100&&l.status().down;++i)std::this_thread::sleep_for(std::chrono::milliseconds(10));
        assert(!l.status().down&&l.status().fault);assert(l.reset_fault());assert(l.set(TouchPoint{9,10,20}));
        assert(!l.set(TouchPoint{9,11,20})&&!l.status().down); // Never silently move a live fire point.
        assert(l.reset_fault());assert(l.set(TouchPoint{9,10,20}));
    }
    assert(ups>=downs); // Includes destructor and possibly partially accepted DOWN failures.
    TouchLease throwing([](const TouchPoint&,bool){throw std::runtime_error("driver failure");return false;},20);
    assert(!throwing.set(TouchPoint{9,10,20}));assert(throwing.status().fault);
}
}
int main(){Coordinates();Filter();Lease();std::puts("touch_tests: all checks passed");}
