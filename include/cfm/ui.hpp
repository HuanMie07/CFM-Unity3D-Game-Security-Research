#pragma once
#include "cfm/config.hpp"
#include "cfm/touch.hpp"
#include "cfm/tracking.hpp"
#include "imgui.h"

namespace cfm {
struct TextureInfo { std::uint64_t DS=0; int w=0,h=0; };
ImFont* InstallUiFonts();
TextureInfo LoadBrandTexture();
void DestroyBrandTexture(TextureInfo&);
struct AimMenuStatus {
    bool gyro_available=false;
    bool can_connect=false;
    bool smoke_ready=false;
    bool ballistic_ready=false;
};
struct TriggerMenuStatus {
    bool supported=false,touch_ready=false,input_ready=false,foreground=false,calibration_ready=false;
    std::string message="扳机默认关闭";
};
using TrackingMenuStatus=TrackingStatus;
// Tracks the physical activation finger, never the synthetic fire-key state.
// The short visual pulse cannot delay release or issue a touch event.
class TriggerActivationFeedback {
public:
    bool update(const TouchSnapshot&,bool visible,std::uint64_t now_ms);
private:
    bool initialized_=false,flashing_=false;
    std::uint64_t epoch_=0,presses_=0,flash_ms_=0;
};
void DrawTriggerActivation(ImDrawList*,const TriggerConfig&,ImVec2 display,bool highlighted);
class OverlayMenu {
public:
    enum class ConfigAction { None, Save, Reset };
    enum class ProcessAction { None, Refresh, Exit };
    explicit OverlayMenu(ImFont* font):font_(font){}
    void set_expanded(bool value){expanded_=value;if(!value)cancel_adjustment();}
    bool expanded()const{return expanded_;}
    bool draw(AppConfig&,const AimMenuStatus&,const TextureInfo*,float dt,
              const TriggerMenuStatus& = {},const TrackingMenuStatus& = {});
    bool adjusting()const{return adjusting_!=0;}
    void cancel_adjustment(){adjusting_=0;adjustment_armed_=false;adjustment_message_.clear();}
    bool take_touch_connect_request(){const bool value=connect_touch_;connect_touch_=false;return value;}
    bool blocks_aim()const;
    bool take_gyro_connect_request(){const bool requested=connect_gyro_;connect_gyro_=false;return requested;}
    ConfigAction take_config_action(){const auto action=config_action_;config_action_=ConfigAction::None;return action;}
    void set_config_message(std::string message){config_message_=std::move(message);}
    ProcessAction take_process_action(){const auto action=process_action_;process_action_=ProcessAction::None;return action;}
    void set_process_message(std::string message){process_message_=std::move(message);}
    void set_read_message(std::string message){read_message_=std::move(message);}
private:
    ImFont* font_=nullptr;
    bool expanded_=false;
    float resize_scale_=0.8f;
    std::array<float,5> scroll_{};
    bool connect_touch_=false;
    int adjusting_=0;
    TriggerConfig adjustment_{};
    bool adjustment_armed_=false;
    std::string adjustment_message_;
    bool draw_adjustment(AppConfig&,const TriggerMenuStatus&);
    bool connect_gyro_=false;
    ImVec2 resize_pointer_{};
    int tab_=0;
    ConfigAction config_action_=ConfigAction::None;
    ProcessAction process_action_=ProcessAction::None;
    std::string config_message_="保存当前设置，下次启动自动恢复";
    std::string process_message_="重新获取当前游戏进程和数据";
    std::string read_message_="正在读取游戏数据";
    int selected_weapon_profile_=0;
};
} // namespace cfm
