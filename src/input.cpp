#include "cfm/input.hpp"
#include <algorithm>
#include <cmath>

namespace cfm {
Vec2 MapTouch(float x,float y,float width,float height,int rotation) {
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(width)||
       !std::isfinite(height)||width<=0||height<=0)return {};
    x=std::clamp(x,0.0f,1.0f);y=std::clamp(y,0.0f,1.0f);
    switch(rotation&3){
        case 1:return {y*width,(1-x)*height};
        case 2:return {(1-x)*width,(1-y)*height};
        case 3:return {(1-y)*width,x*height};
        default:return {x*width,y*height};
    }
}
TouchDecoder::TouchDecoder(int min_x,int max_x,int min_y,int max_y,int slots):
    slot_count_(std::clamp(slots,1,32)),min_x_(min_x),max_x_(std::max(min_x+1,max_x)),
    min_y_(min_y),max_y_(std::max(min_y+1,max_y)) {}
InputAction TouchDecoder::cancel() {
    for(auto& slot:slots_)slot.id=-1;
    primary_=primary_id_=-1;down_=false;suppress_=false;
    return {InputAction::Kind::Pointer,last_x_,last_y_,false,false};
}
std::vector<InputAction> TouchDecoder::feed(unsigned type,unsigned code,int value) {
    constexpr unsigned syn=0,abs=3,report=0,dropped=3,mt_slot=0x2f,
                       mt_x=0x35,mt_y=0x36,tracking=0x39;
    if(type==syn&&code==dropped){dropped_=true;return {cancel()};}
    if(dropped_){if(type==syn&&code==report)dropped_=false;return {};}
    if(type==abs){
        if(code==mt_slot){slot_=value>=0&&value<slot_count_?value:-1;return {};}
        if(slot_<0)return {};
        auto& slot=slots_[static_cast<std::size_t>(slot_)];
        if(code==tracking)slot.id=value;
        else if(code==mt_x){slot.x=value;slot.have_x=true;}
        else if(code==mt_y){slot.y=value;slot.have_y=true;}
        return {};
    }
    if(type!=syn||code!=report)return {};
    int first=-1;
    for(int i=0;i<slot_count_;++i)if(slots_[static_cast<std::size_t>(i)].id>=0){first=i;break;}
    if(down_&&(primary_<0||slots_[static_cast<std::size_t>(primary_)].id!=primary_id_)){
        down_=false;primary_=primary_id_=-1;suppress_=first>=0;
        return {{InputAction::Kind::Pointer,last_x_,last_y_,false,false}};
    }
    if(first<0){suppress_=false;return {};}
    if(suppress_)return {};
    const int selected=down_?primary_:first;
    const auto& slot=slots_[static_cast<std::size_t>(selected)];
    if(!slot.have_x||!slot.have_y)return {};
    const float x=std::clamp(static_cast<float>(slot.x-min_x_)/(max_x_-min_x_),0.0f,1.0f);
    const float y=std::clamp(static_cast<float>(slot.y-min_y_)/(max_y_-min_y_),0.0f,1.0f);
    const bool changed=!down_||x!=last_x_||y!=last_y_;
    primary_=selected;primary_id_=slot.id;down_=true;last_x_=x;last_y_=y;
    if(changed)return {{InputAction::Kind::Pointer,x,y,true,false}};
    return {};
}
} // namespace cfm
