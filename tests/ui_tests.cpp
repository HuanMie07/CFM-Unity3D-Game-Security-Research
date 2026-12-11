#include "cfm/ui.hpp"
#include "ui/ui_anim.h"
#include "ui/ui_theme.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>

namespace {
void Reset(){UiAnim_SetExpanded(false);UiAnim_Tick(2);assert(UiAnim_Mode()==PanelAnimMode::Hidden);}
void Timing(){
    std::array<float,3> reference{};
    for(int fps:{30,60,120,144,165,240}){
        Reset();UiAnim_SetExpanded(true);float elapsed=0;
        for(int sample=0;sample<3;++sample){
            const float end=0.1f*(sample+1);
            while(elapsed<end-0.000001f){const float dt=std::fmin(1.0f/fps,end-elapsed);UiAnim_Tick(dt);elapsed+=dt;}
            if(fps==30)reference[sample]=UiAnim_T();else assert(std::abs(reference[sample]-UiAnim_T())<0.00002f);
        }
        UiAnim_Tick(1);assert(UiAnim_Mode()==PanelAnimMode::Visible);
        assert(!UiAnim_CanInteract(true,false));assert(!UiAnim_CanInteract(false,true));
        assert(UiAnim_CanInteract(false,false));
        UiAnim_SetExpanded(false);UiAnim_Tick(1);assert(UiAnim_Mode()==PanelAnimMode::Hidden);
    }
    for(int i=0;i<1500;++i){
        UiAnim_SetExpanded(i%2==0);UiAnim_Tick(0.001f*(1+(i*37)%80));
        const auto f=UiAnim_EvalPanel(UiAnim_Mode(),UiAnim_T(),{100,100},{850,720});
        assert(std::isfinite(f.min.x)&&f.max.x>f.min.x&&f.panel_alpha>=0&&f.panel_alpha<=1);
    }
    Reset();
}
void ActivationFeedback(){
    cfm::TriggerActivationFeedback feedback;cfm::TouchSnapshot input;
    input.available=true;input.routing=true;input.epoch=1;
    const auto update=[&](std::uint64_t now,bool visible=true){
        input.timestamp_ms=now;return feedback.update(input,visible,now);
    };
    assert(!update(1000));
    input.captured=true;input.activation_presses=1;assert(update(1010));
    assert(update(1200)); // Still blue after the synthetic fire key has released.
    input.captured=false;assert(!update(1201)); // Long hold releases immediately.
    input.captured=true;input.activation_presses=2;assert(update(1210));
    input.captured=false;assert(update(1211));assert(update(1289));assert(!update(1290));
    // DOWN and UP can both occur between render frames; the serial preserves feedback.
    input.activation_presses=3;assert(update(1300));assert(!update(1380));
    input.activation_presses=4;assert(update(1400));assert(!update(1480));
    // Hiding consumes feedback state, never draws it or replays an old flash.
    input.captured=true;input.activation_presses=5;assert(!update(1500,false));
    input.captured=false;assert(!update(1501));
    input.captured=true;input.activation_presses=6;assert(update(1510));
    assert(!update(1511,false));assert(update(1512)); // Showing a still-held finger is blue.
    input.captured=false;assert(!update(1513));
    // Input/route failure, calibration, epoch changes and stale timestamps clear colour.
    input.captured=true;input.activation_presses=7;assert(update(1520));
    input.routing=false;assert(!update(1521));input.routing=true;
    input.available=false;assert(!update(1522));input.available=true;
    input.calibration=true;assert(!update(1523));input.calibration=false;
    input.timestamp_ms=1524;assert(!feedback.update(input,true,1585));
    input.timestamp_ms=1586;assert(!feedback.update(input,true,1585));
    input.captured=false;++input.epoch;input.activation_presses=0;assert(!update(1590));
    // The first short press in a newly published routing epoch is not discarded.
    ++input.epoch;input.activation_presses=1;assert(update(1600));assert(!update(1680));
    input.activation_presses=2;assert(update(1700));assert(!update(1699));
}
void ActivationDrawing(){
    cfm::TriggerConfig config;config.enabled=true;config.release_fire=true;config.show_activation=true;
    const auto draw=[&](bool highlight,ImVec2 size=ImVec2(3040,1904)){
        ImGui::NewFrame();auto* dl=ImGui::GetBackgroundDrawList();
        const int before=dl->VtxBuffer.Size;
        cfm::DrawTriggerActivation(dl,config,size,highlight);
        const int count=dl->VtxBuffer.Size-before;
        if(count){
            const auto fill=highlight?IM_COL32(55,145,255,205):IM_COL32(128,128,128,130);
            const auto ring=highlight?IM_COL32(145,210,255,245):IM_COL32(220,220,220,180);
            bool found_fill=false,found_ring=false;
            for(int i=before;i<dl->VtxBuffer.Size;++i){const auto& v=dl->VtxBuffer[i];
                assert(std::isfinite(v.pos.x)&&std::isfinite(v.pos.y));
                found_fill|=v.col==fill;found_ring|=v.col==ring;
            }
            assert(found_fill&&found_ring);
        }
        ImGui::Render();return count;
    };
    assert(draw(false)>0);assert(draw(true)>0);
    assert(draw(false,{1280,720})>0);assert(draw(true,{1280,720})>0);
    config.show_activation=false;assert(draw(false)==0&&draw(true)==0);
    config.show_activation=true;config.release_fire=false;assert(draw(true)==0);
    config.release_fire=true;config.enabled=false;assert(draw(true)==0);
    config.enabled=true;assert(draw(true,{0,1904})==0);assert(draw(true,{NAN,1904})==0);
}
}
int main(){
    Timing();ActivationFeedback();ImGui::CreateContext();auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;io.DisplaySize={3040,1904};io.DeltaTime=1.0f/165;
    ImFont* font=cfm::InstallUiFonts();UiTheme_Apply(UiThemeMode::Light);
    unsigned char* pixels=nullptr;int w=0,h=0;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);io.Fonts->SetTexID(1);
    assert(pixels&&w>0&&h>0&&font->GetFontBaked(48)->FindGlyphNoFallback(0x7ed8));
    for(ImWchar c:{ImWchar(0x66f2),ImWchar(0x7ebf),ImWchar(0x7784),ImWchar(0x655b)})
        assert(font->GetFontBaked(48)->FindGlyphNoFallback(c)); // 曲线瞄敛
    ActivationDrawing();
    cfm::OverlayMenu menu(font);cfm::AppConfig settings;
    auto& config=settings.draw;auto& aim=settings.aim;
    cfm::AimMenuStatus aim_status{true,true};
    cfm::TriggerMenuStatus trigger_status{true,true,true,true,false,"test"};
    const auto frame=[&](){
        ImGui::NewFrame();const bool changed=menu.draw(settings,aim_status,nullptr,io.DeltaTime,trigger_status);ImGui::Render();
        const auto* data=ImGui::GetDrawData();
        for(int n=0;n<data->CmdListsCount;++n){
            const auto* dl=data->CmdLists[n];
            for(const auto& v:dl->VtxBuffer)assert(std::isfinite(v.pos.x)&&std::isfinite(v.pos.y));
            for(const auto& cmd:dl->CmdBuffer)assert(cmd.ClipRect.z>=cmd.ClipRect.x&&cmd.ClipRect.w>=cmd.ClipRect.y);
        }
        return changed;
    };
    const auto tap=[&](float x,float y){
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);io.AddMousePosEvent(x,y);frame();
        io.AddMouseButtonEvent(0,true);const bool changed=frame();
        io.AddMouseButtonEvent(0,false);frame();frame();return changed;
    };
    constexpr float page_offset=0;
    // HomePage now puts the faction selector before the coordinate/process
    // cards. Keep the first-card coordinate and shift all later home-card
    // hit targets by one card step.
    constexpr float home_card_shift=160.0f;
    for(int i=0;i<5;++i)frame();
    assert(!menu.blocks_aim());
    assert(!tap(1534,654+page_offset)&&config.boxes);
    menu.set_expanded(true);
    assert(menu.blocks_aim());
    // Opening while an old gameplay finger is held must not activate a row.
    io.AddMousePosEvent(1534,654+page_offset);io.AddMouseButtonEvent(0,true);
    for(int i=0;i<165;++i)frame();assert(config.boxes);
    io.AddMouseButtonEvent(0,false);frame();frame();
    assert(config.boxes&&!aim.enabled);
    assert(settings.coordinate_mode==cfm::CoordinateMode::None);
    assert(!tap(1534,654+page_offset+home_card_shift)&&settings.coordinate_mode==cfm::CoordinateMode::None);
    assert(tap(1900,654+page_offset+home_card_shift)&&settings.coordinate_mode==cfm::CoordinateMode::Udp);
    assert(!tap(1900,654+page_offset+home_card_shift)&&settings.coordinate_mode==cfm::CoordinateMode::Udp);
    assert(tap(1534,654+page_offset+home_card_shift)&&settings.coordinate_mode==cfm::CoordinateMode::None);
    assert(menu.take_process_action()==cfm::OverlayMenu::ProcessAction::None);
    assert(!tap(1534,814+page_offset+home_card_shift));assert(menu.take_process_action()==cfm::OverlayMenu::ProcessAction::Refresh);
    assert(menu.take_process_action()==cfm::OverlayMenu::ProcessAction::None);
    assert(!tap(1900,814+page_offset+home_card_shift));assert(menu.take_process_action()==cfm::OverlayMenu::ProcessAction::Exit);
    assert(menu.take_process_action()==cfm::OverlayMenu::ProcessAction::None);
    assert(menu.take_config_action()==cfm::OverlayMenu::ConfigAction::None);
    constexpr float read_status_height=64;
    assert(!tap(1534,1038+page_offset+read_status_height+home_card_shift));assert(menu.take_config_action()==cfm::OverlayMenu::ConfigAction::Save);
    assert(menu.take_config_action()==cfm::OverlayMenu::ConfigAction::None);
    assert(!tap(1900,1038+page_offset+read_status_height+home_card_shift));assert(menu.take_config_action()==cfm::OverlayMenu::ConfigAction::Reset);
    assert(config.boxes&&!aim.enabled);
    // The extra first home card places the frame-rate row just below the
    // compact panel viewport. Scroll to its switch before exercising it.
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,-20);frame();frame();
    constexpr float fps_switch_y=1195.0f;
    assert(tap(1534,fps_switch_y)&&settings.frame_rate==60);
    assert(tap(1534,fps_switch_y)&&settings.frame_rate==0);
    assert(!config.free_for_all);
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,-20);frame();frame();
    // The home page now includes the faction selector below personal-war;
    // after scrolling to the bottom the personal-war card is 112 px higher.
    constexpr float personal_switch_y=1388.0f;
    assert(tap(2050,personal_switch_y)&&config.free_for_all);
    assert(tap(2050,personal_switch_y)&&!config.free_for_all);
    tap(960,770); // Drawing navigation now follows Home.
    std::array<bool*,8> toggles{{&config.boxes,&config.top_lines,&config.skeleton,
        &config.health,&config.armor,&config.names,&config.distances,&config.enemy_count}};
    for(std::size_t card=0;card<toggles.size();++card){
        assert(tap(card%2?2050:1534,654+page_offset+160*(card/2)));assert(!*toggles[card]);
    }
    assert(!config.free_for_all);
    assert(!tap(1534,1294+page_offset)&&!config.free_for_all);
    // The new navigation keeps drawing settings and aim settings independent.
    assert(!tap(960,870));
    assert(tap(1534,654+page_offset)&&aim.enabled);
    assert(tap(2050,654+page_offset)&&aim.show_radius);
    // Select chest; the popup overlays the range sliders without changing them.
    const float old_radius=aim.radius_pixels,old_distance=aim.max_distance;
    tap(1650,883+page_offset);for(int i=0;i<90;++i)frame();
    assert(tap(1650,1000+page_offset)&&aim.part==cfm::AimPart::Chest);
    assert(aim.radius_pixels==old_radius&&aim.max_distance==old_distance);
    tap(1650,883+page_offset);for(int i=0;i<90;++i)frame();
    assert(tap(1650,1040+page_offset)&&aim.part==cfm::AimPart::Abdomen);
    assert(aim.radius_pixels==old_radius&&aim.max_distance==old_distance);
    tap(1650,883+page_offset);for(int i=0;i<90;++i)frame();
    assert(tap(1650,1080+page_offset)&&aim.part==cfm::AimPart::Nearest);
    assert(aim.radius_pixels==old_radius&&aim.max_distance==old_distance);
    tap(1650,883+page_offset);for(int i=0;i<90;++i)frame();
    assert(tap(1650,960+page_offset)&&aim.part==cfm::AimPart::Head);
    // Both new dropdowns are independently selectable and modal over sliders.
    tap(1500,1007+page_offset);for(int i=0;i<90;++i)frame();
    assert(tap(1500,1137+page_offset)&&aim.trigger==cfm::AimTrigger::Fire);
    assert(aim.radius_pixels==old_radius&&aim.max_distance==old_distance);
    tap(1990,1007+page_offset);for(int i=0;i<90;++i)frame();
    assert(tap(1990,1137+page_offset)&&aim.priority==cfm::AimPriority::Distance);
    assert(aim.radius_pixels==old_radius&&aim.max_distance==old_distance);
    assert(tap(1500,1130+page_offset)&&aim.radius_pixels!=old_radius);
    assert(tap(1582,1130+page_offset));
    const float full_screen_radius=std::ceil(std::hypot(io.DisplaySize.x,io.DisplaySize.y)*0.5f);
    assert(aim.radius_pixels==full_screen_radius&&aim.radius_pixels>500);
    aim.radius_pixels=old_radius;
    assert(!aim.cover_check);
    const auto old_part=aim.part;const auto old_trigger=aim.trigger;const auto old_priority=aim.priority;
    // The right-column cover switch shares the multiplier row, while all
    // original target/trigger selectors retain their independent state.
    assert(tap(2050,1379+page_offset)&&aim.cover_check);
    assert(aim.part==old_part&&aim.trigger==old_trigger&&aim.priority==old_priority);
    assert(tap(2050,1379+page_offset)&&!aim.cover_check);
    assert(!aim.smoke_check);
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,-2);frame();frame();
    assert(tap(2050,1311+page_offset)&&aim.smoke_check);
    assert(aim.part==old_part&&aim.trigger==old_trigger&&aim.priority==old_priority&&!aim.cover_check);
    aim_status.smoke_ready=true;frame();
    assert(tap(2050,1311+page_offset)&&!aim.smoke_check);
    assert(!aim.ballistic_aim);
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,-2);frame();frame();
    assert(tap(2050,1243+page_offset)&&aim.ballistic_aim);
    assert(aim.part==old_part&&aim.trigger==old_trigger&&aim.priority==old_priority&&!aim.smoke_check&&!aim.cover_check);
    aim_status.ballistic_ready=true;frame();
    assert(tap(2050,1243+page_offset)&&!aim.ballistic_aim);
    assert(!aim.curve_aim);
    assert(tap(2050,1367+page_offset)&&aim.curve_aim);
    assert(aim.WeaponProfile(cfm::AimWeaponProfile::Main).curve_aim&&
           !aim.WeaponProfile(cfm::AimWeaponProfile::Sidearm).curve_aim);
    assert(aim.part==old_part&&aim.trigger==old_trigger&&aim.priority==old_priority&&
           !aim.ballistic_aim&&!settings.tracking.enabled);
    assert(tap(2050,1367+page_offset)&&!aim.curve_aim);
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,20);frame();frame();
    tap(1650,759);for(int i=0;i<90;++i)frame();
    tap(1650,876); // Select sidearm; its curve switch must not change main.
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,-4);frame();frame();
    assert(tap(2050,1367)&&aim.WeaponProfile(cfm::AimWeaponProfile::Sidearm).curve_aim);
    assert(!aim.curve_aim&&!aim.WeaponProfile(cfm::AimWeaponProfile::Main).curve_aim);
    assert(tap(2050,1367)&&!aim.WeaponProfile(cfm::AimWeaponProfile::Sidearm).curve_aim);
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,20);frame();frame();
    tap(1650,759);for(int i=0;i<90;++i)frame();tap(1650,836); // Restore main profile.
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,-4);frame();frame();
    io.AddMouseWheelEvent(0,2);frame();frame();
    aim_status.gyro_available=false;
    frame();assert(!aim.enabled);
    assert(!tap(1534,654+page_offset)&&!aim.enabled);
    // Scroll far enough to reach the retry button, which queues one request.
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,-20);frame();frame();
    tap(1700,1050);assert(menu.take_gyro_connect_request());
    assert(!menu.take_gyro_connect_request());
    assert(tap(1534,810)&&!aim.gyro.auto_orientation);
    io.AddMouseWheelEvent(0,-20);frame();frame();
    tap(1650,1095);for(int i=0;i<90;++i)frame();
    assert(tap(1650,1290)&&aim.gyro.rotation==3);
    tap(960,770); // Return to drawing; its scroll position is independent.
    for(auto* value:toggles)assert(!*value);
    menu.set_expanded(false);
    assert(menu.blocks_aim());
    for(int i=0;i<165;++i)frame();
    assert(!menu.blocks_aim());
    assert(!tap(1534,654+page_offset)&&!config.boxes);
    menu.set_expanded(true);for(int i=0;i<165;++i)frame();
    tap(960,970); // Independent fourth navigation item.
    assert(!settings.trigger.enabled);assert(tap(1534,654)&&settings.trigger.enabled);
    assert(tap(1534,778)&&settings.trigger.release_fire);
    assert(tap(2050,778)&&!settings.trigger.show_activation);
    tap(1300,860);assert(menu.adjusting()&&menu.blocks_aim());
    const auto initial=settings.trigger.fire_position;
    assert(!tap(500,1800)&&menu.adjusting()); // Cannot save before exclusive input is ready.
    trigger_status.calibration_ready=true;frame();frame();
    const auto drag=[&](float x,float y,float to_x,float to_y){
        io.AddMousePosEvent(x,y);frame();io.AddMouseButtonEvent(0,true);frame();
        io.AddMousePosEvent(to_x,to_y);frame();io.AddMouseButtonEvent(0,false);frame();frame();
    };
    drag(initial.x*3040,initial.y*1904,2400,1050);
    assert(settings.trigger.fire_position.x==initial.x); // Draft remains private until confirm.
    assert(tap(500,1800)&&!menu.adjusting());assert(settings.trigger.fire_configured);
    assert(std::abs(settings.trigger.fire_position.x-2400.f/3040)<.002f);
    assert(std::abs(settings.trigger.fire_position.y-1050.f/1904)<.002f);
    tap(1850,860);assert(menu.adjusting());frame();frame();
    const auto activation=settings.trigger.activation_position;
    drag(activation.x*3040,activation.y*1904,2400,1050);
    assert(!tap(500,1800)&&menu.adjusting()); // Overlapping fire/capture zones are rejected.
    tap(1520,1800);assert(!menu.adjusting()&&!settings.trigger.activation_configured);
    assert(settings.trigger.activation_position.x==activation.x);
    tap(1850,860);assert(menu.adjusting());frame();frame();
    assert(tap(500,1800)&&settings.trigger.activation_configured&&!menu.adjusting());
    tap(1300,860);assert(menu.adjusting());frame();frame();
    drag(2400,1050,2400,1800); // Near-bottom key moves controls to top, preserving access.
    assert(tap(500,360)&&!menu.adjusting());assert(settings.trigger.fire_position.y>.9f);
    tap(1300,860);assert(menu.adjusting());frame();frame();tap(2600,360);frame();frame(); // reset draft
    assert(tap(500,1800)&&!menu.adjusting());assert(settings.trigger.fire_position.x==initial.x);
    // Tracking can be enabled before the first valid ballistic snapshot or
    // hardware-watchpoint capability check; the UI must keep the user's
    // choice instead of immediately reverting the switch.
    assert(!settings.tracking.enabled);
    tap(960,1070);assert(tap(1534,654)&&settings.tracking.enabled);
    assert(settings.tracking.cover_check&&settings.tracking.smoke_check&&settings.tracking.hold_ms==150);
    const bool aim_cover=aim.cover_check,aim_smoke=aim.smoke_check;
    const auto aim_priority=aim.priority;
    const float tracking_range=settings.tracking.range_pixels;
    const auto tracking_part=settings.tracking.part,aim_part=aim.part;
    const auto aim_trigger=aim.trigger;
    assert(settings.tracking.activation==cfm::AimTrigger::Always);
    for(int mode:{1,2,3,0}){
        tap(1650,759);for(int i=0;i<90;++i)frame();
        assert(tap(1650,836+40*mode)&&static_cast<int>(settings.tracking.activation)==mode);
        assert(settings.tracking.part==tracking_part&&aim.part==aim_part&&aim.trigger==aim_trigger);
        assert(settings.tracking.enabled&&settings.tracking.hold_ms==150);
    }
    tap(1650,1007);for(int i=0;i<90;++i)frame();
    assert(tap(1650,1124)&&settings.tracking.priority==cfm::AimPriority::Distance);
    assert(settings.tracking.range_pixels==tracking_range&&settings.tracking.hold_ms==150&&aim.priority==aim_priority);
    tap(1650,1007);for(int i=0;i<90;++i)frame();
    assert(tap(1650,1084)&&settings.tracking.priority==cfm::AimPriority::Crosshair);
    // The new activation row pushes smoke below the viewport. Scroll one row
    // before interacting with either visibility switch.
    io.AddMousePosEvent(1700,900);io.AddMouseWheelEvent(0,-124.f/96.f);frame();frame();
    assert(tap(2050,1255)&&!settings.tracking.cover_check);
    assert(tap(2050,1379)&&!settings.tracking.smoke_check);
    assert(aim.cover_check==aim_cover&&aim.smoke_check==aim_smoke);
    assert(tap(2050,1255)&&settings.tracking.cover_check);
    assert(tap(2050,1379)&&settings.tracking.smoke_check);
    tap(960,970);
    trigger_status.supported=false;settings.trigger.enabled=false;
    assert(!tap(1534,654)&&!settings.trigger.enabled);trigger_status.supported=true;
    tap(1300,860);assert(menu.adjusting());menu.set_expanded(false);assert(!menu.adjusting());
    for(int i=0;i<165;++i)frame();
    // A clipped row inside the panel border must not accept invisible taps.
    io.DisplaySize={1280,720};
    cfm::OverlayMenu small_menu(font);cfm::AppConfig small_settings;auto& small_config=small_settings.draw;
    small_menu.set_expanded(true);
    const auto small_frame=[&](){
        ImGui::NewFrame();const bool changed=small_menu.draw(small_settings,aim_status,nullptr,io.DeltaTime,trigger_status);
        ImGui::Render();return changed;
    };
    for(int i=0;i<165;++i)small_frame();
    io.AddMousePosEvent(445,420);small_frame();io.AddMouseButtonEvent(0,true);small_frame();
    io.AddMouseButtonEvent(0,false);small_frame();small_frame();
    io.AddMousePosEvent(615,520);small_frame();
    io.AddMouseButtonEvent(0,true);assert(!small_frame()&&small_config.boxes&&small_config.skeleton);
    io.AddMouseButtonEvent(0,false);small_frame();
    io.AddMousePosEvent(700,400);io.AddMouseWheelEvent(0,-10);small_frame();small_frame();
    // Both columns remain reachable when a smaller screen must scroll.
    io.AddMousePosEvent(615,432);small_frame();
    io.AddMouseButtonEvent(0,true);assert(small_frame()&&!small_config.distances);
    io.AddMouseButtonEvent(0,false);small_frame();small_frame();
    io.AddMousePosEvent(769,432);small_frame();
    io.AddMouseButtonEvent(0,true);assert(small_frame()&&!small_config.enemy_count);
    io.AddMouseButtonEvent(0,false);small_frame();
    // Free-for-all remains reachable on Home when the panel must scroll.
    io.AddMousePosEvent(445,346);small_frame();
    io.AddMouseButtonEvent(0,true);small_frame();
    io.AddMouseButtonEvent(0,false);small_frame();small_frame();
    io.AddMousePosEvent(700,400);io.AddMouseWheelEvent(0,-20);small_frame();small_frame();
    // The added faction selector increases the home scroll extent. Locate the
    // personal-war card in the bottom-scrolled compact page without baking a
    // second device-specific y coordinate into this regression test.
    bool toggled_personal=false;
    for(int y=120;y<=500&&!toggled_personal;y+=8){
        io.AddMousePosEvent(769,static_cast<float>(y));small_frame();
        io.AddMouseButtonEvent(0,true);small_frame();
        toggled_personal=small_config.free_for_all;
        io.AddMouseButtonEvent(0,false);small_frame();
    }
    assert(toggled_personal);
    // The fourth navigation entry stays inside a 1280x720 panel.
    io.AddMousePosEvent(445,516);small_frame();io.AddMouseButtonEvent(0,true);small_frame();
    io.AddMouseButtonEvent(0,false);small_frame();small_frame();
    io.AddMousePosEvent(615,376);small_frame();io.AddMouseButtonEvent(0,true);small_frame();
    io.AddMouseButtonEvent(0,false);small_frame();assert(small_settings.trigger.enabled);
    // Prediction and its signed adjustment remain reachable at the bottom
    // of the compact page. Scroll back by exactly the two added rows to
    // exercise the existing cover/smoke controls as well.
    io.AddMousePosEvent(485,277);small_frame();io.AddMouseButtonEvent(0,true);small_frame();
    io.AddMouseButtonEvent(0,false);small_frame();small_frame();
    io.AddMousePosEvent(700,400);io.AddMouseWheelEvent(0,-20);small_frame();small_frame();
    assert(!small_settings.tracking.prediction_enabled&&small_settings.tracking.prediction_adjust_ms==0);
    io.AddMousePosEvent(769,224);small_frame();io.AddMouseButtonEvent(0,true);small_frame();
    io.AddMouseButtonEvent(0,false);small_frame();assert(small_settings.tracking.prediction_enabled);
    io.AddMousePosEvent(700,348);small_frame();io.AddMouseButtonEvent(0,true);small_frame();
    io.AddMouseButtonEvent(0,false);small_frame();
    assert(small_settings.tracking.prediction_adjust_ms>=-50&&small_settings.tracking.prediction_adjust_ms<=50);
    assert(small_settings.tracking.hold_ms==150);
    io.AddMousePosEvent(700,400);io.AddMouseWheelEvent(0,248.f/96.f);small_frame();small_frame();
    io.AddMousePosEvent(769,348);small_frame();io.AddMouseButtonEvent(0,true);small_frame();
    io.AddMouseButtonEvent(0,false);small_frame();assert(!small_settings.tracking.smoke_check);
    io.AddMousePosEvent(769,224);small_frame();io.AddMouseButtonEvent(0,true);small_frame();
    io.AddMouseButtonEvent(0,false);small_frame();assert(!small_settings.tracking.cover_check);
    // On the compact panel the activation popup opens upward. Every choice
    // remains reachable and must not click through to the part/priority rows.
    io.AddMousePosEvent(700,400);io.AddMouseWheelEvent(0,20);small_frame();small_frame();
    io.AddMouseWheelEvent(0,-124.f/96.f);small_frame();small_frame();
    const auto small_part=small_settings.tracking.part;
    const auto small_priority=small_settings.tracking.priority;
    for(int mode:{1,2,3,0}){
        io.AddMousePosEvent(700,375);small_frame();io.AddMouseButtonEvent(0,true);small_frame();
        io.AddMouseButtonEvent(0,false);small_frame();for(int i=0;i<90;++i)small_frame();
        io.AddMousePosEvent(700,190.f+40*mode);small_frame();
        io.AddMouseButtonEvent(0,true);assert(small_frame());
        io.AddMouseButtonEvent(0,false);small_frame();small_frame();
        assert(static_cast<int>(small_settings.tracking.activation)==mode);
        assert(small_settings.tracking.part==small_part&&small_settings.tracking.priority==small_priority);
        assert(small_settings.tracking.prediction_enabled&&!small_settings.tracking.cover_check&&!small_settings.tracking.smoke_check);
    }
    io.DisplaySize={3040,1904};
    ImGui::DestroyContext();std::puts("ui_tests: all checks passed");
}
