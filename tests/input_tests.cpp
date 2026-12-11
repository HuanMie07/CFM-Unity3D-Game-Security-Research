#include "cfm/input.hpp"
#include <cassert>
#include <cmath>

int main(){
    using namespace cfm;
    const auto near=[](float a,float b){return std::abs(a-b)<0.01f;};
    const std::array<Vec2,4> expected{{{200,120},{200,480},{800,480},{800,120}}};
    for(int rotation=0;rotation<4;++rotation){
        const auto p=MapTouch(0.2f,0.2f,1000,600,rotation);
        assert(near(p.x,expected[rotation].x)&&near(p.y,expected[rotation].y));
    }
    auto p=MapTouch(0.25f,0.75f,3040,1904,1);
    assert(near(p.x,2280)&&near(p.y,1428));
    TouchDecoder touch(0,19040,0,30400,10);
    const auto start=[&](int slot,int id,int x,int y){
        touch.feed(3,0x2f,slot);touch.feed(3,0x39,id);
        touch.feed(3,0x35,x);touch.feed(3,0x36,y);
    };
    start(0,100,4760,22800);
    auto actions=touch.feed(0,0,0);
    assert(actions.size()==1&&actions[0].down&&near(actions[0].x,0.25f)&&near(actions[0].y,0.75f));
    start(1,101,1000,2000);
    assert(touch.feed(0,0,0).empty()); // Second finger cannot move the menu pointer.
    touch.feed(3,0x2f,0);touch.feed(3,0x39,-1);
    actions=touch.feed(0,0,0);assert(actions.size()==1&&!actions[0].down);
    touch.feed(3,0x2f,1);touch.feed(3,0x35,5000);
    assert(touch.feed(0,0,0).empty()); // No synthetic click by transferring fingers.
    touch.feed(3,0x39,-1);assert(touch.feed(0,0,0).empty());
    start(2,102,19040,0);actions=touch.feed(0,0,0);
    assert(actions.size()==1&&actions[0].down&&near(actions[0].x,1)&&near(actions[0].y,0));
    actions=touch.feed(0,3,0);assert(actions.size()==1&&!actions[0].down);
    start(0,103,1,1);assert(touch.feed(0,0,0).empty()); // Discard through SYN_REPORT.
    start(0,104,9520,15200);actions=touch.feed(0,0,0);assert(actions.size()==1&&actions[0].down);
    touch.feed(3,0x2f,999);touch.feed(3,0x39,50);
    assert(touch.feed(0,0,0).empty());
    assert(!touch.cancel().down);
}
