#include "cfm/ui.hpp"
#include "ui/ui_anim.h"
#include "ui/ui_md3.h"
#include "ui/ui_theme.h"
#include <algorithm>
#include <cfloat>
#include <cmath>

namespace cfm {
namespace {
constexpr float kCardHeight=148,kCardGap=12;
constexpr float kFieldHeight=112,kFieldStep=kFieldHeight+kCardGap;
void FittedText(ImDrawList* dl,ImFont* font,const char* value,float size,
                ImVec2 pos,float available,const ImVec4& color){
    const float width=font->CalcTextSizeA(size,FLT_MAX,0,value).x;
    Md3::Text(dl,font,size*std::min(1.0f,available/std::max(1.0f,width)),pos,color,value);
}
void Chrome(ImDrawList* dl,ImVec2 min,ImVec2 max,float rounding,float alpha){
    const auto& theme=UiTheme_Current();
    for(int i=4;i>=1;--i){const float spread=i*3.0f;
        dl->AddRectFilled({min.x-spread,min.y-spread+4},{max.x+spread,max.y+spread+4},
                          UiCol(ImVec4(0,0,0,0.018f*alpha)),rounding+spread);}
    dl->AddRectFilled(min,max,UiCol(theme.panel_bg,alpha),rounding);
    dl->AddRect(min,max,UiCol(theme.panel_border,alpha),rounding,0,1.8f);
}
bool Card(ImDrawList* dl,float x0,float x1,float y,ImFont* font,
         const char* title,const char* subtitle,bool& value,const char* id,float height=kCardHeight){
    const auto& m=Md3::M();
    const auto& theme=UiTheme_Current();
    Md3::Card(dl,{x0,y},{x1,y+height},18);
    const float available=x1-x0-32;
    const auto text=[&](const char* value,float size,float offset,const ImVec4& color){
        FittedText(dl,font,value,size,{x0+16,y+offset},available,color);
    };
    text(title,m.body_fs,14,theme.on_surface);
    text(subtitle,m.hint_fs,50,theme.on_surface_var);
    return Md3::Switch(dl,id,&value,{x1-16-m.switch_w,y+height-12-m.switch_h},m.switch_h);
}
bool SliderCard(ImDrawList* dl,float x0,float x1,float y,ImFont* font,
                const char* title,float& value,float low,float high,const char* id){
    Md3::Card(dl,{x0,y},{x1,y+kFieldHeight},18);
    FittedText(dl,font,title,20,{x0+18,y+10},x1-x0-36,UiTheme_Current().on_surface_var);
    return Md3::Slider(dl,id,&value,low,high,{x0+16,y+35},{x1-16,y+kFieldHeight-5},font,true);
}
bool DropdownCard(ImDrawList* dl,float x0,float x1,float y,ImFont* font,
                  const char* title,int& selected,const char* const* items,int count,const char* id,
                  const char* detail=nullptr){
    Md3::Card(dl,{x0,y},{x1,y+kFieldHeight},18);
    const float width=x1-x0-36;
    FittedText(dl,font,title,20,{x0+18,y+10},detail?width*0.28f:width,UiTheme_Current().on_surface_var);
    if(detail)FittedText(dl,font,detail,18,{x0+18+width*0.30f,y+11},width*0.70f,
                         UiTheme_Current().on_surface_var);
    return Md3::Dropdown(dl,id,&selected,items,count,{x0+18,y+36},{x1-18,y+kFieldHeight-5},font);
}
bool HomePage(ImDrawList* dl,float x0,float x1,float y,ImFont* font,AppConfig& config,
              OverlayMenu::ConfigAction& action,const std::string& message,
              OverlayMenu::ProcessAction& process_action,const std::string& process_message,
              const std::string& read_message){
    const auto& theme=UiTheme_Current();
    Md3::Text(dl,font,Md3::M().title_fs,{x0,y},theme.on_surface,"首页");
    Md3::Text(dl,font,Md3::M().label_fs,{x0,y+48},theme.on_surface_var,"坐标、进程与配置");y+=100;
    const float split=x0+(x1-x0-kCardGap)*0.5f,right=split+kCardGap;
    bool changed=false;
    // Put the camp selector first so it is immediately available when a
    // round swaps sides.  The selected value is shared by drawing and aim
    // target filtering, so it intentionally precedes coordinate/process
    // controls rather than being buried at the bottom of the page.
    // Faction selection is deliberately explicit.  The former local-player
    // relative mode made a side switch invalidate the target filter and was
    // removed from the user-facing menu.  Legacy configs that still contain
    // it are normalized to Defender on first render.
    if(config.draw.faction==FactionSelection::Opposite){
        config.draw.faction=FactionSelection::Defender;
        changed=true;
    }
    const bool infiltrator=config.draw.faction==FactionSelection::Infiltrator;
    Md3::Card(dl,{x0,y},{x1,y+kCardHeight},18);
    FittedText(dl,font,"绘制阵营",Md3::M().body_fs,{x0+16,y+12},x1-x0-32,theme.on_surface);
    FittedText(dl,font,infiltrator?"当前：潜伏者":"当前：保卫者",
               Md3::M().hint_fs,{x0+16,y+48},x1-x0-32,theme.on_surface_var);
    if(Md3::Button(dl,"##home_faction_toggle","切换",{x0+16,y+80},{x1-16,y+kCardHeight-12},font,true)){
        config.draw.faction=infiltrator?FactionSelection::Defender:FactionSelection::Infiltrator;
        changed=true;
    }
    y+=kCardHeight+kCardGap;
    const auto mode_card=[&](float left,float end,CoordinateMode mode,const char* title,
                             const char* subtitle,const char* id){
        Md3::Card(dl,{left,y},{end,y+kCardHeight},18);
        FittedText(dl,font,title,Md3::M().body_fs,{left+16,y+14},end-left-32,theme.on_surface);
        FittedText(dl,font,subtitle,Md3::M().hint_fs,{left+16,y+50},end-left-32,theme.on_surface_var);
        const bool selected=config.coordinate_mode==mode;
        const ImVec2 min{left+16,y+82},max{end-16,y+kCardHeight-12};
        if(Md3::Button(dl,id,selected?"已选择":"选择",min,max,font,selected)&&!selected){
            config.coordinate_mode=mode;changed=true;
        }
    };
    mode_card(x0,split,CoordinateMode::None,"无解密坐标","直接读取人物坐标","##coordinates_none");
    mode_card(right,x1,CoordinateMode::Udp,"UDP 解密","使用当前对局网络坐标","##coordinates_udp");
    y+=kCardHeight+kCardGap;
    // Keep the home page compact for the ordinary direct-read mode.  Once
    // UDP is selected, expose the compensation control immediately below
    // its mode card so users can tune it without searching another tab.
    if(config.coordinate_mode==CoordinateMode::Udp){
        Md3::Card(dl,{x0,y},{x1,y+kCardHeight},18);
        FittedText(dl,font,"UDP 网络绘制延迟",20,{x0+18,y+10},x1-x0-36,theme.on_surface);
        FittedText(dl,font,"补偿网络坐标领先 · 仅影响 UDP 绘制",18,{x0+18,y+42},x1-x0-36,theme.on_surface_var);
        float render_delay=static_cast<float>(config.udp_render_delay_ms);
        if(Md3::Slider(dl,"##udp_render_delay",&render_delay,0,300,
                       {x0+16,y+76},{x1-16,y+kCardHeight-5},font,true)){
            const auto next=static_cast<std::uint32_t>(std::clamp(static_cast<int>(std::lround(render_delay)),0,300));
            changed|=next!=config.udp_render_delay_ms;config.udp_render_delay_ms=next;
        }
        y+=kCardHeight+kCardGap;
    }
    const auto button=[&](float left,float end,const char* title,const char* label,const char* id){
        Md3::Card(dl,{left,y},{end,y+kCardHeight},18);
        FittedText(dl,font,title,Md3::M().body_fs,{left+16,y+14},end-left-32,theme.on_surface);
        const ImVec2 min{left+16,y+66},max{end-16,y+kCardHeight-16};
        const bool clicked=Md3::Button(dl,id,nullptr,min,max,font,true);
        const float width=font->CalcTextSizeA(Md3::M().body_fs,FLT_MAX,0,label).x;
        const float size=Md3::M().body_fs*std::min(1.0f,(max.x-min.x-16)/std::max(1.0f,width));
        const auto text=font->CalcTextSizeA(size,FLT_MAX,0,label);
        Md3::Text(dl,font,size,{(min.x+max.x-text.x)*0.5f,(min.y+max.y-text.y)*0.5f},theme.on_primary,label);
        return clicked;
    };
    if(button(x0,split,"重新获取游戏进程","重新读取游戏数据","##process_refresh"))
        process_action=OverlayMenu::ProcessAction::Refresh;
    if(button(right,x1,"结束当前进程","退出 HUANMIE-CFM","##process_exit"))
        process_action=OverlayMenu::ProcessAction::Exit;
    y+=kCardHeight+kCardGap;
    FittedText(dl,font,process_message.c_str(),22,{x0,y+12},x1-x0,theme.on_surface_var);y+=64;
    FittedText(dl,font,read_message.c_str(),22,{x0,y+12},x1-x0,theme.on_surface_var);y+=64;
    if(button(x0,split,"保存配置","保存当前设置","##config_save"))action=OverlayMenu::ConfigAction::Save;
    if(button(right,x1,"重置配置","恢复默认设置","##config_reset"))action=OverlayMenu::ConfigAction::Reset;
    y+=kCardHeight+kCardGap;
    FittedText(dl,font,message.c_str(),22,{x0,y+12},x1-x0,theme.on_surface_var);y+=64;
    FittedText(dl,font,kConfigPath,20,{x0,y},x1-x0,theme.on_surface_var);y+=64;
    bool automatic=config.frame_rate==0;
    if(Card(dl,x0,split,y,font,"设备最大帧率","启动时自动匹配屏幕（支持 120/144/165/240）",automatic,"##fps_auto")){
        config.frame_rate=automatic?0:60;changed=true;
    }
    if(!automatic){
        float fps=static_cast<float>(config.frame_rate);
        if(SliderCard(dl,right,x1,y,font,"绘制帧率",fps,30,240,"##draw_fps")){
            config.frame_rate=std::clamp(static_cast<int>(std::lround(fps)),30,240);changed=true;
        }
    }else{
        Md3::Card(dl,{right,y},{x1,y+kCardHeight},18);
        FittedText(dl,font,"绘制帧率",Md3::M().body_fs,{right+16,y+14},x1-right-32,theme.on_surface);
        FittedText(dl,font,"跟随设备 120/144/165/240 帧率；场景、骨骼、UDP 同步读取",Md3::M().hint_fs,{right+16,y+62},x1-right-32,theme.on_surface_var);
    }
    y+=kCardHeight+kCardGap;
    changed|=Card(dl,x0,x1,y,font,"个人战模式","所有其他玩家均为敌人",config.draw.free_for_all,"##home_free_for_all");
    return changed;
}
float AimContentHeight(const AimConfig&,const AimMenuStatus& status){
    // Reserve the optional manual-orientation row for every profile. The
    // selected profile can be changed while the page is open, so sizing from
    // the legacy/global orientation flag would clip a manual profile.
    return 100+2*(kCardHeight+kCardGap)+9*kFieldStep+44+2*(kCardHeight+kCardGap)+
        kFieldStep+(!status.gyro_available&&status.can_connect?84:0);
}
bool AimPage(ImDrawList* dl,float x0,float x1,float y,ImFont* font,
             AimConfig& aim,const AimMenuStatus& status,bool& connect_request,
             int& selected_weapon){
    const auto& theme=UiTheme_Current();
    const char* state=status.gyro_available?"陀螺仪已连接 · 菜单展开时暂停自瞄":
        status.can_connect?"陀螺仪未连接":"当前模式未启用陀螺仪";
    Md3::Text(dl,font,Md3::M().title_fs,{x0,y},theme.on_surface,"自瞄");
    FittedText(dl,font,state,Md3::M().label_fs,{x0,y+48},x1-x0,theme.on_surface_var);
    y+=100;
    const float split=x0+(x1-x0-kCardGap)*0.5f,right=split+kCardGap;
    bool changed=false;
    if(!status.gyro_available&&aim.enabled){aim.enabled=false;changed=true;}
    bool enabled=aim.enabled;
    if(Card(dl,x0,split,y,font,"启用自瞄",status.gyro_available?"陀螺仪控制视角":"等待陀螺仪连接",enabled,"##aim_enabled")&&
       status.gyro_available){aim.enabled=enabled;changed=true;}
    changed|=Card(dl,right,x1,y,font,"显示范围","准星中心 · 白色圆圈",aim.show_radius,"##aim_circle");
    y+=kCardHeight+kCardGap;
    static const char* weapons[] = {"主武器", "副武器"};
    selected_weapon=std::clamp(selected_weapon,0,1);
    if(DropdownCard(dl,x0,x1,y,font,"武器参数",selected_weapon,weapons,2,"##aim_weapon_profile",
                    "主武器与副武器分别保存独立自瞄参数；近战武器不启用自瞄圈"))changed=true;
    auto& profile=aim.EditWeaponProfile(static_cast<AimWeaponProfile>(selected_weapon));
    y+=kFieldStep;
    static const char* parts[]={"头部","胸部","腹部","最近部位"};
    int part=static_cast<int>(profile.part);
    if(DropdownCard(dl,x0,x1,y,font,"瞄准部位",part,parts,4,"##aim_part")){
        profile.part=static_cast<AimPart>(part);changed=true;
    }
    y+=kFieldStep;
    static const char* triggers[]={"强锁自瞄","开火自瞄","开镜自瞄","开镜或开火"};
    int trigger=static_cast<int>(profile.trigger);
    if(DropdownCard(dl,x0,split,y,font,"触发方式",trigger,triggers,4,"##aim_trigger")){
        profile.trigger=static_cast<AimTrigger>(trigger);changed=true;
    }
    static const char* priorities[]={"准星最近","距离最近"};
    int priority=profile.priority==AimPriority::Distance?1:0;
    if(DropdownCard(dl,right,x1,y,font,"瞄准优先级",priority,priorities,2,"##aim_priority")){
        profile.priority=priority?AimPriority::Distance:AimPriority::Crosshair;changed=true;
    }
    y+=kFieldStep;
    const auto display=ImGui::GetIO().DisplaySize;
    const float radius_limit=std::clamp(std::ceil(std::hypot(display.x,display.y)*0.5f),500.0f,10000.0f);
    changed|=SliderCard(dl,x0,split,y,font,"自瞄范围 · px",profile.radius_pixels,30,radius_limit,"##aim_radius");
    changed|=SliderCard(dl,right,x1,y,font,"最大距离 · m",profile.max_distance,1,300,"##aim_distance");
    y+=kFieldStep;
    changed|=SliderCard(dl,x0,split,y,font,"自瞄速度",profile.gyro.aim_speed,1,200,"##aim_speed");
    float sensitivity=static_cast<float>(profile.gyro.sensitivity);
    if(SliderCard(dl,right,x1,y,font,"陀螺灵敏度",sensitivity,10,400,"##aim_sensitivity")){
        const int next=std::clamp(static_cast<int>(std::lround(sensitivity)),10,400);
        changed|=next!=profile.gyro.sensitivity;profile.gyro.sensitivity=next;
    }
    y+=kFieldStep;
    changed|=SliderCard(dl,x0,split,y,font,"移动倍率",profile.gyro.multiplier,0.1f,4,"##aim_multiplier");
    changed|=Card(dl,right,x1,y,font,"掩体判断",profile.part==AimPart::Nearest?
        "露出部位 · 选择准星最近点":"所选部位优先 · 瞄准露出部位",profile.cover_check,"##aim_cover",kFieldHeight);
    y+=kFieldStep;
    changed|=Card(dl,x0,x1,y,font,"烟雾不瞄",profile.smoke_check&&!status.smoke_ready?
        "烟雾数据未就绪 · 暂停自瞄":"跳过烟雾内及被烟雾遮挡的目标",profile.smoke_check,"##aim_smoke",kFieldHeight);
    y+=kFieldStep;
    changed|=Card(dl,x0,x1,y,font,"弹道自瞄",profile.ballistic_aim&&!status.ballistic_ready?
        "弹道未就绪 · 开火时暂停自瞄":"开火时按实时射击方向补偿后坐力",profile.ballistic_aim,"##aim_ballistic",kFieldHeight);
    y+=kFieldStep;
    changed|=Card(dl,x0,x1,y,font,"曲线自瞄","每次锁定采用不同平滑曲线 · 接近目标自动收敛",
        profile.curve_aim,"##aim_curve",kFieldHeight);
    y+=kFieldStep;
    Md3::Text(dl,font,Md3::M().label_fs,{x0,y+8},theme.on_surface_var,"方向设置");y+=44;
    changed|=Card(dl,x0,split,y,font,"自动方向","跟随当前屏幕方向",profile.gyro.auto_orientation,"##aim_auto_orientation");
    changed|=Card(dl,right,x1,y,font,"反向 X","水平轴方向调整",profile.gyro.invert_x,"##aim_invert_x");
    y+=kCardHeight+kCardGap;
    changed|=Card(dl,x0,split,y,font,"反向 Y","垂直轴方向调整",profile.gyro.invert_y,"##aim_invert_y");
    changed|=Card(dl,right,x1,y,font,"交换 X / Y","手动方向模式生效",profile.gyro.swap_xy,"##aim_swap_xy");
    y+=kCardHeight+kCardGap;
    if(!profile.gyro.auto_orientation){
        static const char* rotations[]={"方向 0","方向 1","方向 2","方向 3"};
        changed|=DropdownCard(dl,x0,x1,y,font,"屏幕方向",profile.gyro.rotation,rotations,4,"##aim_orientation");
        y+=kFieldStep;
    }
    if(!status.gyro_available&&status.can_connect&&
       Md3::Button(dl,"##aim_connect","重新连接陀螺仪",{x0,y},{x1,y+72},font,true))connect_request=true;
    if(selected_weapon==static_cast<int>(AimWeaponProfile::Main))
        aim.SyncLegacyFromMainProfile();
    return changed;
}

float TriggerContentHeight(){return 100+160+124+84+64+5*124+84;}
bool TriggerPage(ImDrawList* dl,float x0,float x1,float y,ImFont* font,TriggerConfig& t,
                 const TriggerMenuStatus& status,bool& connect,int& adjusting,TriggerConfig& draft){
    const auto& theme=UiTheme_Current();
    Md3::Text(dl,font,Md3::M().title_fs,{x0,y},theme.on_surface,"扳机");
    FittedText(dl,font,status.supported?status.message.c_str():"当前驱动未提供触摸接口",Md3::M().label_fs,
               {x0,y+48},x1-x0,theme.on_surface_var);y+=100;
    const float split=x0+(x1-x0-kCardGap)*0.5f,right=split+kCardGap;bool changed=false;
    bool on=t.enabled;
    if(Card(dl,x0,split,y,font,"启用扳机","每次启动默认关闭 · 菜单内暂停",on,"##trigger_enabled")&&status.supported){t.enabled=on;changed=true;}
    changed|=Card(dl,right,x1,y,font,"显示触发范围","独立于自瞄范围",t.show_radius,"##trigger_radius_show");y+=160;
    changed|=Card(dl,x0,split,y,font,"松手开火","按住触发区开镜 · 对人自动松手",t.release_fire,"##trigger_release",kFieldHeight);
    changed|=Card(dl,right,x1,y,font,"显示触发键","按下变蓝 · 隐藏后仍拦截点击",t.show_activation,"##trigger_show_activation",kFieldHeight);y+=124;
    if(Md3::Button(dl,"##trigger_adjust_fire","调整开火位置",{x0,y},{split,y+72},font,true)){draft=t;adjusting=1;}
    if(Md3::Button(dl,"##trigger_adjust_activation","调整触发位置",{right,y},{x1,y+72},font,true)){draft=t;adjusting=2;}y+=84;
    FittedText(dl,font,t.fire_configured?(t.release_fire&&!t.activation_configured?"还需调整触发区；不能与开火区重叠":"位置已配置；首页可保存全部参数"):
               "请先调整开火位置，再开启扳机",22,{x0,y+12},x1-x0,theme.on_surface_var);y+=64;
    changed|=SliderCard(dl,x0,split,y,font,"触发范围 · px",t.radius_pixels,1,300,"##trigger_radius");
    changed|=SliderCard(dl,right,x1,y,font,"最大距离 · m",t.max_distance,1,500,"##trigger_distance");y+=124;
    const auto integer=[&](float l,float r,const char* title,int& value,int low,int high,const char* id){
        float v=static_cast<float>(value);if(SliderCard(dl,l,r,y,font,title,v,low,high,id)){value=std::lround(v);return true;}return false;};
    changed|=integer(x0,split,"目标确认时间 · ms",t.confirm_ms,0,500,"##trigger_confirm");
    changed|=integer(right,x1,"最小触发间隔 · ms",t.interval_ms,50,2000,"##trigger_interval");y+=124;
    changed|=Card(dl,x0,split,y,font,"普通模式点按","关闭为步枪持续按住；狙击不使用",t.tap_fire,"##trigger_tap",kFieldHeight);
    changed|=integer(right,x1,"点按 / 最短按住 · ms",t.tap_ms,20,500,"##trigger_tap_ms");y+=124;
    changed|=Card(dl,x0,split,y,font,"等待开镜就绪","松手开火模式生效",t.require_scope,"##trigger_scope",kFieldHeight);
    changed|=integer(right,x1,"开镜稳定时间 · ms",t.scope_delay_ms,0,1000,"##trigger_scope_delay");y+=124;
    changed|=Card(dl,x0,split,y,font,"烟雾不触发","未知烟雾数据不自动开火",t.smoke_check,"##trigger_smoke",kFieldHeight);
    changed|=Card(dl,right,x1,y,font,"掩体判断","只在已验证无遮挡部位触发",t.cover_check,"##trigger_cover",kFieldHeight);y+=124;
    if(status.supported&&Md3::Button(dl,"##trigger_connect","重新连接触摸",{x0,y},{x1,y+72},font,true))connect=true;
    return changed;
}
float TrackingContentHeight(){return 100+kCardHeight+kCardGap+9*kFieldStep+96;}
bool TrackingPage(ImDrawList* dl,float x0,float x1,float y,ImFont* font,TrackingConfig& tracking,
                  const TrackingMenuStatus& status){
    const auto& theme=UiTheme_Current();
    Md3::Text(dl,font,Md3::M().title_fs,{x0,y},theme.on_surface,"追踪");
    FittedText(dl,font,status.message.c_str(),Md3::M().label_fs,{x0,y+48},x1-x0,theme.on_surface_var);
    y+=100;
    const float split=x0+(x1-x0-kCardGap)*0.5f,right=split+kCardGap;bool changed=false;
    bool enabled=tracking.enabled;
    changed|=Card(dl,x0,split,y,font,"启用子弹追踪",
                  status.armed?"CPU 硬件断点已布置 · 独立于自瞄":
                  (status.supported?"等待有效射击数据 · 独立于自瞄":"可先开启，等待驱动／射击数据就绪"),
                  enabled,"##tracking_enabled");
    if(tracking.enabled!=enabled){tracking.enabled=enabled;changed=true;}
    changed|=Card(dl,right,x1,y,font,"显示追踪范围","黄色圆圈 · 仅用于调试范围",tracking.show_range,"##tracking_show_range");
    y+=kCardHeight+kCardGap;
    static const char* activations[]={"始终追踪","开火追踪","开镜追踪","开镜或开火"};
    int activation=static_cast<int>(tracking.activation);
    if(DropdownCard(dl,x0,x1,y,font,"追踪触发方式",activation,activations,4,"##tracking_activation",
                    "独立于自瞄开关 · 触发后仍检查目标与可见性")){
        tracking.activation=static_cast<AimTrigger>(activation);changed=true;
    }
    y+=kFieldStep;
    static const char* parts[]={"头部","胸部","腹部","最近部位"};
    int part=static_cast<int>(tracking.part);
    if(DropdownCard(dl,x0,x1,y,font,"CPU 硬件断点 · 追踪部位",part,parts,4,"##tracking_part",
                    "仅改本地射线方向，不改视角，不依赖自瞄开关")){
        tracking.part=static_cast<AimPart>(part);changed=true;
    }
    y+=kFieldStep;
    static const char* priorities[]={"准星最近","距离最近"};
    int priority=static_cast<int>(tracking.priority);
    if(DropdownCard(dl,x0,x1,y,font,"追踪优先级",priority,priorities,2,"##tracking_priority")){
        tracking.priority=static_cast<AimPriority>(priority);changed=true;
    }
    y+=kFieldStep;
    const auto display=ImGui::GetIO().DisplaySize;
    const float range_limit=std::clamp(std::ceil(std::hypot(display.x,display.y)*0.5f),500.0f,10000.0f);
    changed|=SliderCard(dl,x0,split,y,font,"追踪范围 · px",tracking.range_pixels,30,range_limit,"##tracking_range");
    changed|=SliderCard(dl,right,x1,y,font,"最大距离 · m",tracking.max_distance,1,300,"##tracking_distance");
    y+=kFieldStep;
    float probability=static_cast<float>(tracking.probability_percent);
    if(SliderCard(dl,x0,split,y,font,"射击批次概率 · %",probability,0,100,"##tracking_probability")){
        const int next=std::clamp(static_cast<int>(std::lround(probability)),0,100);
        changed|=next!=tracking.probability_percent;tracking.probability_percent=next;
    }
    float hold=static_cast<float>(tracking.hold_ms);
    if(SliderCard(dl,right,x1,y,font,"目标坐标有效期 · ms",hold,20,150,"##tracking_hold")){
        const int next=std::clamp(static_cast<int>(std::lround(hold)),20,150);
        changed|=next!=tracking.hold_ms;tracking.hold_ms=next;
    }
    y+=kFieldStep;
    changed|=Card(dl,x0,x1,y,font,"掩体判断",tracking.part==AimPart::Nearest?
        "PhysX 模型 · 选择准星最近的露出部位":"PhysX 模型 · 所选部位被挡时改选露出部位",
        tracking.cover_check,"##tracking_cover",kFieldHeight);
    y+=kFieldStep;
    changed|=Card(dl,x0,x1,y,font,"烟雾不瞄","烟雾内或被烟雾遮挡不追踪 · 数据未知时暂停",
        tracking.smoke_check,"##tracking_smoke",kFieldHeight);
    y+=kFieldStep;
    changed|=Card(dl,x0,x1,y,font,"预判追踪","自动补偿坐标年龄与更新间隔 · 预测落点仍检查遮挡",
        tracking.prediction_enabled,"##tracking_prediction",kFieldHeight);
    y+=kFieldStep;
    float adjustment=static_cast<float>(tracking.prediction_adjust_ms);
    if(SliderCard(dl,x0,x1,y,font,"预判微调 · ms（负值减少提前量）",adjustment,-50,50,"##tracking_prediction_adjust")){
        const int next=std::clamp(static_cast<int>(std::lround(adjustment)),-50,50);
        changed|=next!=tracking.prediction_adjust_ms;tracking.prediction_adjust_ms=next;
    }
    y+=kFieldStep;
    const std::string debug="射击采样 "+std::to_string(status.hits)+" · 方向替换 "+
        std::to_string(status.accepted)+" · 下游核对 "+std::to_string(status.verified);
    FittedText(dl,font,debug.c_str(),22,{x0,y+14},x1-x0,theme.on_surface_var);
    y+=64;
    const std::string detail="范围 "+std::to_string(static_cast<int>(std::lround(tracking.range_pixels)))+
        " px · 概率 "+std::to_string(tracking.probability_percent)+"% · 同一采样批次共用概率";
    FittedText(dl,font,detail.c_str(),20,{x0,y+6},x1-x0,theme.on_surface_var);
    return changed;
}
}
bool TriggerActivationFeedback::update(const TouchSnapshot& input,bool visible,std::uint64_t now){
    if(!initialized_||epoch_!=input.epoch){
        initialized_=true;epoch_=input.epoch;presses_=0;flashing_=false;
    }
    const bool pressed=input.activation_presses!=presses_;
    presses_=input.activation_presses;
    if(!visible||!input.available||!input.routing||input.calibration||
       now<input.timestamp_ms||now-input.timestamp_ms>60){flashing_=false;return false;}
    if(pressed){flash_ms_=now;flashing_=true;}
    // A DOWN+UP completed between rendered frames still gets a visible ack.
    // Long holds restore grey immediately on release; no touch is prolonged.
    if(flashing_&&(now<flash_ms_||now-flash_ms_>=80))flashing_=false;
    return input.captured||flashing_;
}
void DrawTriggerActivation(ImDrawList* dl,const TriggerConfig& config,ImVec2 display,bool highlighted){
    if(!dl||!config.enabled||!config.release_fire||!config.show_activation||
       !std::isfinite(display.x)||!std::isfinite(display.y)||display.x<=0||display.y<=0)return;
    const ImVec2 centre{config.activation_position.x*display.x,config.activation_position.y*display.y};
    const float short_side=std::min(display.x,display.y);
    dl->AddCircleFilled(centre,config.activation_button_radius*short_side,
        highlighted?IM_COL32(55,145,255,205):IM_COL32(128,128,128,130),64);
    dl->AddCircle(centre,config.activation_radius*short_side,
        highlighted?IM_COL32(145,210,255,245):IM_COL32(220,220,220,180),64,highlighted?3.0f:1.5f);
}
bool OverlayMenu::blocks_aim()const{return adjusting_||expanded_||UiAnim_Mode()!=PanelAnimMode::Hidden;}
bool OverlayMenu::draw(AppConfig& settings,const AimMenuStatus& aim_status,
                       const TextureInfo* logo,float dt,const TriggerMenuStatus& trigger_status,
                       const TrackingMenuStatus& tracking_status){
    if(adjusting_)return draw_adjustment(settings,trigger_status);
    auto& config=settings.draw;auto& aim=settings.aim;
    auto& io=ImGui::GetIO();
    UiAnim_SetExpanded(expanded_);UiAnim_Tick(dt);UiTheme_Tick(dt);
    const bool interactive=UiAnim_CanInteract(io.MouseDown[0],ImGui::IsMouseReleased(0));
    Md3::BeginFrame(dt,interactive);
    if(UiAnim_Mode()==PanelAnimMode::Hidden)return false;
    const float short_side=std::min(io.DisplaySize.x,io.DisplaySize.y),unit=short_side/1080.0f;
    const float base_w=short_side*0.88f,base_h=short_side*0.70f;
    const float width=std::min(io.DisplaySize.x-24,std::max(420*unit,base_w*settings.menu_scale));
    const float height=std::min(io.DisplaySize.y-24,std::max(480*unit,base_h*settings.menu_scale));
    const ImVec2 min{(io.DisplaySize.x-width)*0.5f,(io.DisplaySize.y-height)*0.5f};
    const ImVec2 max{min.x+width,min.y+height};
    const auto motion=UiAnim_EvalPanel(UiAnim_Mode(),UiAnim_T(),min,max);
    ImGui::SetNextWindowPos(min);ImGui::SetNextWindowSize({width,height});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0);
    ImGui::Begin("##cfm_drawing_menu",nullptr,ImGuiWindowFlags_NoDecoration|
        ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings|
        ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse|
        ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoNav);
    auto* dl=ImGui::GetWindowDrawList();
    Md3::CaptureDropdownInput();
    Chrome(dl,min,max,motion.rounding,motion.panel_alpha);dl->PushClipRect(min,max,true);
    const auto& theme=UiTheme_Current();
    const float pad=std::clamp(width*0.024f,12.0f,28.0f);
    float sidebar=std::clamp(width*0.24f,120.0f,220.0f);
    if(width<520)sidebar=std::clamp(width*0.28f,100.0f,180.0f);
    dl->AddRectFilled(min,{min.x+sidebar,max.y},UiCol(theme.sidebar_bg,motion.panel_alpha),
                      motion.rounding,ImDrawFlags_RoundCornersLeft);
    dl->AddLine({min.x+sidebar,min.y+12},{min.x+sidebar,max.y-12},UiCol(theme.divider,motion.panel_alpha),1.6f);
    const int side_vertex=dl->VtxBuffer.Size;
    const float icon_size=std::clamp(sidebar*0.52f,48.0f,110.0f);
    const ImVec2 icon_min{min.x+(sidebar-icon_size)*0.5f,min.y+pad+4};
    const ImVec2 icon_max{icon_min.x+icon_size,icon_min.y+icon_size};
    if(logo&&logo->DS){
        dl->AddRectFilled(icon_min,icon_max,UiCol(theme.surface_variant),icon_size*0.21f);
        dl->AddImageRounded(static_cast<ImTextureID>(logo->DS),icon_min,icon_max,{0,0},{1,1},IM_COL32_WHITE,icon_size*0.21f);
        dl->AddRect(icon_min,icon_max,UiCol(theme.outline,0.5f),icon_size*0.21f,2.0f,ImDrawFlags_None);
    }
    const float brand_size=std::clamp(sidebar*0.145f,13.0f,22.0f);
    // Keep the original four large navigation hit targets on very compact
    // panels.  A fifth 44 px row would otherwise move the existing entries
    // under the user's finger.  Full-size devices get the complete five-item
    // list.  Compact panels expose the fifth item as a small chip beside the
    // brand instead of hiding the page altogether.
    const float nav_min_y=icon_max.y+58,nav_max_y=max.y-pad;
    const bool compact_navigation=nav_max_y-nav_min_y<5*Md3::M().tab_item_h+4*12;
    if(compact_navigation){
        Md3::Text(dl,font_,brand_size,{min.x+12,icon_max.y+10},theme.on_surface,"CFM");
    }else{
        const auto brand=font_->CalcTextSizeA(brand_size,FLT_MAX,0,"HUANMIE-CFM");
        Md3::Text(dl,font_,brand_size,{min.x+(sidebar-brand.x)*0.5f,icon_max.y+10},theme.on_surface,"HUANMIE-CFM");
    }
    const char* tabs[]={"首页","绘制","自瞄","扳机","追踪"};
    if(Md3::TextTabList(dl,"##main_navigation",&tab_,tabs,compact_navigation?4:5,
                       {min.x,nav_min_y},{min.x+sidebar,nav_max_y},font_))
        Md3::ReplaySwitchAnimations();
    if(compact_navigation){
        const ImVec2 tracking_min{min.x+sidebar-74,icon_max.y+7};
        const ImVec2 tracking_max{min.x+sidebar-10,icon_max.y+49};
        if(Md3::Button(dl,"##compact_tracking","追踪",tracking_min,tracking_max,font_,tab_==4)){
            tab_=4;Md3::ReplaySwitchAnimations();
        }
    }
    UiAnim_ApplyLayer(dl,side_vertex,motion.sidebar_alpha,motion.sidebar_offset_y);
    const int content_vertex=dl->VtxBuffer.Size;
    const ImVec2 content_min{min.x+sidebar+pad,min.y+pad};
    const ImVec2 content_max{max.x-pad-4,max.y-pad-52};
    bool changed=false;
    const ImVec2 scroll_min=content_min;
    // HomePage keeps the faction selector as its first card. Keep the full
    // page extent so the lower process/configuration cards remain reachable on
    // the compact default panel.
    const float content_height=tab_==0?100+5*(kCardHeight+kCardGap)+256+kFieldHeight+
        (settings.coordinate_mode==CoordinateMode::Udp?(kCardHeight+kCardGap):0):
        tab_==1?100+4*(kCardHeight+kCardGap):tab_==2?AimContentHeight(aim,aim_status):
        tab_==3?TriggerContentHeight():TrackingContentHeight();
    static const char* scroll_ids[]={"##home_scroll","##drawing_scroll","##aim_scroll","##trigger_scroll","##tracking_scroll"};
    float y=Md3::ScrollArea(dl,scroll_ids[tab_],scroll_min,content_max,content_height,scroll_[tab_]);
    const float x0=scroll_min.x,x1=content_max.x-40;
    if(tab_==0)changed|=HomePage(dl,x0,x1,y,font_,settings,config_action_,config_message_,
                              process_action_,process_message_,read_message_);
    else if(tab_==2)changed|=AimPage(dl,x0,x1,y,font_,aim,aim_status,connect_gyro_,selected_weapon_profile_);
    else if(tab_==3){
        changed|=TriggerPage(dl,x0,x1,y,font_,settings.trigger,trigger_status,connect_touch_,adjusting_,adjustment_);
        if(adjusting_){adjustment_armed_=false;adjustment_message_.clear();}
    }
    else if(tab_==4)changed|=TrackingPage(dl,x0,x1,y,font_,settings.tracking,tracking_status);
    else {
    Md3::Text(dl,font_,Md3::M().title_fs,{x0,y},theme.on_surface,"绘制");
    Md3::Text(dl,font_,Md3::M().label_fs,{x0,y+48},theme.on_surface_var,"人物信息");y+=100;
    const float card_width=(x1-x0-kCardGap)*0.5f;
    const auto card=[&](int index,const char* title,const char* subtitle,bool& value,const char* id){
        const float left=x0+(index%2)*(card_width+kCardGap);
        changed|=Card(dl,left,left+card_width,y+(index/2)*(kCardHeight+kCardGap),font_,title,subtitle,value,id);
    };
    card(0,"人物方框","固定比例 · 随距离缩放",config.boxes,"##draw_boxes");
    card(1,"天线","屏幕顶部连接人物",config.top_lines,"##draw_top_lines");
    card(2,"骨骼","白色骨骼与空心头环",config.skeleton,"##draw_skeleton");
    card(3,"血量","方框右侧 · 绿色",config.health,"##draw_health");
    card(4,"护甲","方框左侧 · 橙色",config.armor,"##draw_armor");
    card(5,"名字","人物方框上方",config.names,"##draw_names");
    card(6,"距离","人物方框下方 · m",config.distances,"##draw_distances");
    card(7,"局内人数","顶部显示当前模式局内人数",config.enemy_count,"##draw_enemy_count");
    }
    Md3::ScrollAreaEnd(dl);Md3::EndFrameOverlays(dl,font_);
    UiAnim_ApplyLayer(dl,content_vertex,motion.content_alpha,motion.content_offset_y);
    const ImVec2 handle_max{max.x-4,max.y-4};
    const auto handle_color=UiCol(theme.on_surface_var,0.7f*motion.content_alpha);
    for(int i=0;i<3;++i){const float offset=14+i*9.0f;
        dl->AddLine({handle_max.x-10-offset,handle_max.y-10},
                    {handle_max.x-10,handle_max.y-10-offset},handle_color,3);}
    if(interactive){
        ImGui::SetCursorScreenPos({handle_max.x-56,handle_max.y-56});ImGui::InvisibleButton("##panel_resize",{56,56});
        if(ImGui::IsItemActivated()){resize_pointer_=io.MousePos;resize_scale_=settings.menu_scale;}
        if(ImGui::IsItemActive()){
            const float dx=io.MousePos.x-resize_pointer_.x,dy=io.MousePos.y-resize_pointer_.y;
            const float next=std::clamp(resize_scale_+dx/base_w+dy/base_h,0.8f,1.3f);
            changed|=next!=settings.menu_scale;settings.menu_scale=next;
        }
    }
    dl->PopClipRect();ImGui::SetCursorScreenPos(min);ImGui::Dummy({width,height});
    ImGui::End();ImGui::PopStyleVar(2);UiAnim_TransformPanel(dl,min,motion);return changed;
}

bool OverlayMenu::draw_adjustment(AppConfig& settings,const TriggerMenuStatus& status){
    auto& io=ImGui::GetIO();const float w=io.DisplaySize.x,h=io.DisplaySize.y;
    const float unit=std::min(w,h)/1080.f,pad=20*unit;
    // Put the control strip opposite the current key, so even a fire key at
    // the very bottom of the display remains reachable during calibration.
    const bool fire=adjusting_==1;
    auto& pos=fire?adjustment_.fire_position:adjustment_.activation_position;
    const bool toolbar_top=pos.y>=0.65f;
    const float bar_height=std::max(260*unit,132+100*unit);
    const float bar=toolbar_top?0:h-bar_height,bar_end=bar+bar_height;
    if(!status.calibration_ready)adjustment_armed_=false;
    else if(!io.MouseDown[0]&&!ImGui::IsMouseReleased(0))adjustment_armed_=true;
    const bool interactive=status.calibration_ready&&adjustment_armed_;
    Md3::BeginFrame(io.DeltaTime,interactive);
    ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({w,h});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0);
    ImGui::Begin("##trigger_calibration",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|
        ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoNav);
    auto* dl=ImGui::GetWindowDrawList();dl->AddRectFilled({0,0},{w,h},IM_COL32(90,90,90,155));
    auto& radius=fire?adjustment_.fire_button_radius:adjustment_.activation_button_radius;
    auto& touch=fire?adjustment_.fire_touch_radius:adjustment_.activation_radius;
    const float short_side=std::min(w,h);ImVec2 centre{pos.x*w,pos.y*h};
    const float r=radius*short_side,tr=touch*short_side;
    dl->AddCircleFilled(centre,r,IM_COL32(150,150,150,225),64);
    dl->AddCircle(centre,r,IM_COL32(235,235,235,255),64,2*unit);
    dl->AddCircle(centre,tr,IM_COL32(255,220,130,255),64,2*unit);
    dl->AddLine({centre.x-10*unit,centre.y},{centre.x+10*unit,centre.y},IM_COL32_WHITE,2);
    dl->AddLine({centre.x,centre.y-10*unit},{centre.x,centre.y+10*unit},IM_COL32_WHITE,2);
    const char* label=fire?"开火键":"触发键";
    FittedText(dl,font_,label,24*unit,{centre.x-r,centre.y+r+8*unit},r*2,{1,1,1,1});
    if(interactive){
        const float hit=std::max(r,tr);
        const float top=std::max(centre.y-hit,toolbar_top?bar_end:0.f);
        const float bottom=std::min(centre.y+hit,toolbar_top?h:bar);
        ImGui::SetCursorScreenPos({centre.x-hit,top});
        if(bottom>top)ImGui::InvisibleButton("##trigger_position_drag",{hit*2,bottom-top});
        if(bottom>top&&ImGui::IsItemActive()&&ImGui::IsMouseDragging(0,0)){
            pos.x=std::clamp(pos.x+io.MouseDelta.x/w,0.0f,1.0f);pos.y=std::clamp(pos.y+io.MouseDelta.y/h,0.0f,1.0f);
        }
    }
    const float text_y=toolbar_top?bar_end+pad:pad;
    FittedText(dl,font_,fire?"调整开火位置 · 拖动灰色按钮对齐游戏开火键":"调整触发位置 · 此区域接收手指按压，不穿透游戏",
        28*unit,{pad,text_y},w-2*pad,{1,1,1,1});
    FittedText(dl,font_,interactive?(fire?"驱动点击中心点；黄色触摸区用于手动开火避让":"黄色圆圈为实际拦截范围；外观隐藏不取消拦截"):
        "请松开全部手指，正在准备触摸隔离；暂勿拖动",20*unit,{pad,text_y+44*unit},w-2*pad,{1,1,1,1});
    dl->AddRectFilled({0,bar},{w,bar_end},IM_COL32(35,35,35,235));
    const float split=w*.5f;
    float visual=radius*100,area=touch*100;
    if(SliderCard(dl,pad,split-pad,bar+14*unit,font_,"按键显示半径 · 短边 %",visual,1,15,"##trigger_visual_size"))radius=visual/100;
    if(SliderCard(dl,split+pad,w-pad,bar+14*unit,font_,"触摸区域半径 · 短边 %",area,0.5f,15,"##trigger_touch_size"))touch=area/100;
    const float by=bar_end-90*unit,bw=(w-4*pad)/3;
    bool changed=false;
    if(Md3::Button(dl,"##trigger_position_save","确认位置",{pad,by},{pad+bw,by+64*unit},font_,true)){
        auto candidate=adjustment_;if(fire)candidate.fire_configured=true;else candidate.activation_configured=true;
        auto check=candidate;check.release_fire=candidate.fire_configured&&candidate.activation_configured;
        if(ValidateTriggerConfig(candidate)&&(!check.release_fire||TriggerLayoutValid(check,w,h))){
            settings.trigger=candidate;cancel_adjustment();changed=true;
        }else adjustment_message_="触发区与开火触摸区不能重叠，请移动位置或减小范围";
    }
    if(Md3::Button(dl,"##trigger_position_cancel","取消",{2*pad+bw,by},{2*pad+2*bw,by+64*unit},font_,false)){
        cancel_adjustment();
    }
    if(Md3::Button(dl,"##trigger_position_reset","重置位置",{3*pad+2*bw,by},{3*pad+3*bw,by+64*unit},font_,false)){
        TriggerConfig defaults;pos=fire?defaults.fire_position:defaults.activation_position;
        radius=fire?defaults.fire_button_radius:defaults.activation_button_radius;
        touch=fire?defaults.fire_touch_radius:defaults.activation_radius;
    }
    if(!adjustment_message_.empty())FittedText(dl,font_,adjustment_message_.c_str(),22*unit,{pad,text_y+80*unit},w-2*pad,{1,0.7f,0.5f,1});
    Md3::EndFrameOverlays(dl,font_);ImGui::End();ImGui::PopStyleVar(2);return changed;
}
} // namespace cfm
