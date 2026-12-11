#include "cfm/config.hpp"
#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>

int main(){
    char temp[]="/tmp/huanmie-config-XXXXXX";const char* folder=::mkdtemp(temp);assert(folder);
    const std::string file=std::string(folder)+"/HuanMie-CFM/config.json";
    cfm::AppConfig current;std::string error;
    assert(current.coordinate_mode==cfm::CoordinateMode::None);
    assert(!current.aim.smoke_check);
    assert(!current.aim.ballistic_aim);
    assert(!current.tracking.prediction_enabled&&current.tracking.prediction_adjust_ms==0);
    assert(current.tracking.activation==cfm::AimTrigger::Always);
    assert(!current.aim.curve_aim&&!current.aim.WeaponProfile(cfm::AimWeaponProfile::Main).curve_aim);
    assert(current.tracking.cover_check&&current.tracking.smoke_check&&current.tracking.hold_ms==150&&
           current.tracking.priority==cfm::AimPriority::Crosshair);
    assert(!current.trigger.enabled&&!current.trigger.fire_configured&&!current.trigger.activation_configured);
    assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Missing&&error.empty());
    cfm::AppConfig saved;
    saved.draw={false,false,false,false,false,false,false,false,true};
    saved.draw.faction=cfm::FactionSelection::Infiltrator;
    auto& a=saved.aim;a.enabled=true;a.show_radius=true;a.cover_check=true;a.smoke_check=true;
    a.ballistic_aim=true;
    a.curve_aim=true;
    a.part=cfm::AimPart::Nearest;a.trigger=cfm::AimTrigger::ScopeOrFire;a.priority=cfm::AimPriority::Distance;
    a.radius_pixels=1600;a.max_distance=81;a.max_frame_age_ms=80;
    a.gyro={123,222,2.25f,1,false,true,true,true};
    a.InitializeWeaponProfiles();
    auto& main_profile=a.EditWeaponProfile(cfm::AimWeaponProfile::Main);
    auto& sidearm_profile=a.EditWeaponProfile(cfm::AimWeaponProfile::Sidearm);
    auto& melee_profile=a.EditWeaponProfile(cfm::AimWeaponProfile::Melee);
    main_profile.part=cfm::AimPart::Head;main_profile.trigger=cfm::AimTrigger::Always;
    main_profile.radius_pixels=321;main_profile.gyro.sensitivity=111;
    sidearm_profile.part=cfm::AimPart::Chest;sidearm_profile.trigger=cfm::AimTrigger::Fire;
    sidearm_profile.radius_pixels=432;sidearm_profile.max_distance=123;
    sidearm_profile.gyro.multiplier=1.75f;
    sidearm_profile.curve_aim=false;
    melee_profile.part=cfm::AimPart::Nearest;melee_profile.trigger=cfm::AimTrigger::Scope;
    melee_profile.radius_pixels=543;melee_profile.max_frame_age_ms=90;
    melee_profile.gyro.auto_orientation=false;melee_profile.gyro.rotation=2;
    saved.frame_rate=144;saved.menu_scale=1.1f;
    saved.coordinate_mode=cfm::CoordinateMode::Udp;
    saved.udp_render_delay_ms=120;
    auto& t=saved.trigger;t.enabled=true;t.release_fire=true;t.tap_fire=true;t.show_radius=false;
    t.cover_check=t.smoke_check=true;t.require_scope=false;t.fire_configured=t.activation_configured=true;t.show_activation=false;
    t.fire_position={.8f,.6f};t.activation_position={.2f,.6f};t.fire_button_radius=.07f;t.fire_touch_radius=.06f;
    t.activation_button_radius=.05f;t.activation_radius=.09f;t.radius_pixels=35;t.max_distance=200;
    t.confirm_ms=50;t.interval_ms=200;t.tap_ms=65;t.scope_delay_ms=100;
    auto& tracking=saved.tracking;
    tracking.enabled=true;tracking.show_range=true;
    tracking.cover_check=false;tracking.smoke_check=true;tracking.priority=cfm::AimPriority::Distance;
    tracking.trigger=cfm::TrackingTrigger::CpuHardwareBreakpoint;
    tracking.activation=cfm::AimTrigger::Scope;
    tracking.range_pixels=333;tracking.max_distance=222;
    tracking.probability_percent=73;tracking.hold_ms=120;
    tracking.prediction_enabled=true;tracking.prediction_adjust_ms=-25;
    assert(cfm::SaveConfig(file,saved,error)&&error.empty());
    struct stat st{};assert(!::stat(file.c_str(),&st)&&(st.st_mode&0777)==0600);
    assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
    assert(current.coordinate_mode==cfm::CoordinateMode::Udp);
    assert(current.udp_render_delay_ms==120);
    const auto& restored=current.trigger;
    assert(restored.enabled&&restored.release_fire&&restored.tap_fire&&!restored.show_radius&&restored.cover_check&&restored.smoke_check);
    assert(!restored.require_scope&&restored.fire_configured&&restored.activation_configured&&!restored.show_activation);
    assert(restored.fire_position.x==t.fire_position.x&&restored.fire_position.y==t.fire_position.y&&
        restored.activation_position.x==t.activation_position.x&&restored.activation_position.y==t.activation_position.y);
    assert(restored.fire_button_radius==t.fire_button_radius&&restored.fire_touch_radius==t.fire_touch_radius&&
        restored.activation_button_radius==t.activation_button_radius&&restored.activation_radius==t.activation_radius);
    assert(restored.radius_pixels==35&&restored.max_distance==200&&restored.confirm_ms==50&&restored.interval_ms==200&&restored.tap_ms==65&&restored.scope_delay_ms==100);
    assert(current.tracking.enabled&&current.tracking.show_range&&
           current.tracking.trigger==cfm::TrackingTrigger::CpuHardwareBreakpoint&&
           current.tracking.range_pixels==333&&current.tracking.max_distance==222&&
           current.tracking.probability_percent==73&&current.tracking.hold_ms==120);
    assert(!current.tracking.cover_check&&current.tracking.smoke_check&&current.tracking.priority==cfm::AimPriority::Distance);
    assert(current.tracking.prediction_enabled&&current.tracking.prediction_adjust_ms==-25);
    assert(current.tracking.activation==cfm::AimTrigger::Scope);
    assert(!current.draw.skeleton&&!current.draw.boxes&&!current.draw.top_lines&&!current.draw.health);
    assert(!current.draw.armor&&!current.draw.names&&!current.draw.distances&&!current.draw.enemy_count&&current.draw.free_for_all);
    assert(current.draw.faction==cfm::FactionSelection::Infiltrator);
    assert(current.aim.enabled&&current.aim.show_radius&&current.aim.cover_check);
    assert(current.aim.smoke_check);
    assert(current.aim.ballistic_aim);
    assert(current.aim.curve_aim);
    assert(current.aim.part==a.part&&current.aim.trigger==a.trigger&&current.aim.priority==a.priority);
    assert(current.aim.radius_pixels==1600&&current.aim.max_distance==81&&current.aim.max_frame_age_ms==80);
    const auto& g=current.aim.gyro;
    assert(g.aim_speed==123&&g.sensitivity==222&&g.multiplier==2.25f&&g.rotation==1&&!g.auto_orientation);
    assert(g.invert_x&&g.invert_y&&g.swap_xy&&
           current.frame_rate==144&&current.menu_scale==1.1f);
    assert(current.aim.weapon_profiles_initialized);
    const auto restored_main=current.aim.WeaponProfile(cfm::AimWeaponProfile::Main);
    const auto restored_sidearm=current.aim.WeaponProfile(cfm::AimWeaponProfile::Sidearm);
    const auto restored_melee=current.aim.WeaponProfile(cfm::AimWeaponProfile::Melee);
    assert(restored_main.curve_aim&&!restored_sidearm.curve_aim&&restored_melee.curve_aim);
    assert(restored_main.part==cfm::AimPart::Head&&restored_main.trigger==cfm::AimTrigger::Always&&
           restored_main.radius_pixels==321&&restored_main.gyro.sensitivity==111);
    assert(restored_sidearm.part==cfm::AimPart::Chest&&restored_sidearm.trigger==cfm::AimTrigger::Fire&&
           restored_sidearm.radius_pixels==432&&restored_sidearm.max_distance==123&&
           restored_sidearm.gyro.multiplier==1.75f);
    assert(restored_melee.part==cfm::AimPart::Nearest&&restored_melee.trigger==cfm::AimTrigger::Scope&&
           restored_melee.radius_pixels==543&&restored_melee.max_frame_age_ms==90&&
           !restored_melee.gyro.auto_orientation&&restored_melee.gyro.rotation==2);
    // Malformed and out-of-range files must not partially apply settings.
    for(const char* text:{"{", "{\"schema_version\":99}",
        "{\"schema_version\":1,\"drawing\":{\"boxes\":true},\"aim\":{\"part\":\"invalid\"}}",
        "{\"schema_version\":1,\"drawing\":{\"boxes\":\"false\"}}",
        "{\"schema_version\":1,\"display\":{\"frame_rate\":29}}",
        "{\"schema_version\":1,\"display\":{\"frame_rate\":60.5}}",
        "{\"schema_version\":1,\"coordinates\":{\"mode\":\"unknown\"}}",
        "{\"schema_version\":1,\"coordinates\":{\"mode\":true}}",
        "{\"schema_version\":1,\"coordinates\":{\"render_delay_ms\":-1}}",
        "{\"schema_version\":1,\"coordinates\":{\"render_delay_ms\":301}}",
        "{\"schema_version\":1,\"drawing\":{\"faction\":\"unknown\"}}",
        "{\"schema_version\":1,\"aim\":{\"smoke_check\":1}}",
        "{\"schema_version\":1,\"aim\":{\"smoke_check\":\"true\"}}",
        "{\"schema_version\":1,\"aim\":{\"ballistic_aim\":1}}",
        "{\"schema_version\":1,\"aim\":{\"ballistic_aim\":\"true\"}}",
        "{\"schema_version\":1,\"aim\":{\"curve_aim\":1}}",
        "{\"schema_version\":1,\"aim\":{\"curve_aim\":\"true\"}}",
        "{\"schema_version\":1,\"aim\":{\"curve_aim\":null}}",
        "{\"schema_version\":1,\"aim\":{\"weapons\":{\"main\":{\"curve_aim\":0}}}}",
        "{\"schema_version\":1,\"aim\":{\"weapons\":{\"sidearm\":{\"curve_aim\":\"false\"}}}}",
        "{\"schema_version\":1,\"aim\":{\"max_frame_age_ms\":-1}}",
        "{\"schema_version\":1,\"trigger\":{\"enabled\":1}}",
        "{\"schema_version\":1,\"trigger\":{\"release_fire\":\"true\"}}",
        "{\"schema_version\":1,\"trigger\":{\"activation_x\":-0.1}}",
        "{\"schema_version\":1,\"trigger\":{\"tap_ms\":1}}",
        "{\"schema_version\":1,\"trigger\":{\"confirm_ms\":1.5}}",
        "{\"schema_version\":1,\"trigger\":{\"fire_touch_radius\":0}}",
        "{\"schema_version\":1,\"tracking\":{\"trigger\":\"unknown\"}}",
        "{\"schema_version\":1,\"tracking\":{\"activation\":\"unknown\"}}",
        "{\"schema_version\":1,\"tracking\":{\"activation\":1}}",
        "{\"schema_version\":1,\"tracking\":{\"activation\":true}}",
        "{\"schema_version\":1,\"tracking\":{\"activation\":null}}",
        "{\"schema_version\":1,\"tracking\":{\"activation\":{}}}",
        "{\"schema_version\":1,\"tracking\":{\"cover_check\":1}}",
        "{\"schema_version\":1,\"tracking\":{\"cover_check\":\"true\"}}",
        "{\"schema_version\":1,\"tracking\":{\"smoke_check\":null}}",
        "{\"schema_version\":1,\"tracking\":{\"smoke_check\":\"false\"}}",
        "{\"schema_version\":1,\"tracking\":{\"priority\":\"unknown\"}}",
        "{\"schema_version\":1,\"tracking\":{\"priority\":1}}",
        "{\"schema_version\":1,\"tracking\":{\"prediction_enabled\":1}}",
        "{\"schema_version\":1,\"tracking\":{\"prediction_adjust_ms\":51}}",
        "{\"schema_version\":1,\"tracking\":{\"prediction_adjust_ms\":-51}}",
        "{\"schema_version\":1,\"tracking\":{\"prediction_adjust_ms\":1.5}}",
        "{\"schema_version\":1,\"tracking\":{\"probability_percent\":101}}",
        "{\"schema_version\":1,\"tracking\":{\"hold_ms\":0}}",
        "{\"schema_version\":1,\"tracking\":{\"range_pixels\":0}}"}){
        std::ofstream(file)<<text;
        assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Invalid&&!error.empty());
        assert(!current.draw.boxes&&current.frame_rate==144&&current.aim.part==cfm::AimPart::Nearest);
        assert(current.coordinate_mode==cfm::CoordinateMode::Udp);
        assert(current.aim.smoke_check);
        assert(current.aim.curve_aim&&current.aim.WeaponProfile(cfm::AimWeaponProfile::Main).curve_aim);
        assert(current.draw.faction==cfm::FactionSelection::Infiltrator);
        assert(current.tracking.enabled&&current.tracking.probability_percent==73&&current.tracking.hold_ms==120);
        assert(!current.tracking.cover_check&&current.tracking.smoke_check&&current.tracking.priority==cfm::AimPriority::Distance);
        assert(current.tracking.activation==cfm::AimTrigger::Scope);
    }
    assert(cfm::SaveConfig(file,saved,error));
    auto bad=saved;bad.aim.radius_pixels=std::numeric_limits<float>::infinity();
    assert(!cfm::SaveConfig(file,bad,error));
    bad=saved;bad.coordinate_mode=static_cast<cfm::CoordinateMode>(3);
    assert(!cfm::SaveConfig(file,bad,error));
    assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded&&current.aim.radius_pixels==1600);
    for(bool cover:{false,true})for(bool smoke:{false,true})
    for(auto priority:{cfm::AimPriority::Crosshair,cfm::AimPriority::Distance}){
        auto choice=saved;choice.tracking.cover_check=cover;choice.tracking.smoke_check=smoke;choice.tracking.priority=priority;
        assert(cfm::SaveConfig(file,choice,error)&&cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
        assert(current.tracking.cover_check==cover&&current.tracking.smoke_check==smoke&&current.tracking.priority==priority);
        assert(current.aim.cover_check&&current.aim.smoke_check&&current.tracking.hold_ms==120);
    }
    bad=saved;bad.tracking.priority=static_cast<cfm::AimPriority>(2);assert(!cfm::SaveConfig(file,bad,error));
    for(int invalid:{-1,4}){
        bad=saved;bad.tracking.activation=static_cast<cfm::AimTrigger>(invalid);
        assert(!cfm::SaveConfig(file,bad,error));
    }
    for(auto activation:{cfm::AimTrigger::Always,cfm::AimTrigger::Fire,cfm::AimTrigger::Scope,cfm::AimTrigger::ScopeOrFire}){
        auto choice=saved;choice.tracking.activation=activation;
        assert(cfm::SaveConfig(file,choice,error)&&cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
        assert(current.tracking.activation==activation&&current.tracking.trigger==cfm::TrackingTrigger::CpuHardwareBreakpoint);
        assert(current.aim.trigger==cfm::AimTrigger::ScopeOrFire&&
               current.aim.WeaponProfile(cfm::AimWeaponProfile::Main).trigger==cfm::AimTrigger::Always&&
               current.aim.WeaponProfile(cfm::AimWeaponProfile::Sidearm).trigger==cfm::AimTrigger::Fire);
        assert(current.tracking.prediction_enabled&&current.tracking.prediction_adjust_ms==-25&&current.tracking.hold_ms==120);
        std::ifstream input(file);const std::string text((std::istreambuf_iterator<char>(input)),{});
        assert(text.find(std::string("\"activation\": \"")+cfm::AimTriggerName(activation)+"\"")!=std::string::npos);
    }
    // Missing activation always migrates to Always, not the destination's previous setting
    // or the retired implementation-selector value "fire-pulse".
    for(const char* text:{
        R"({"schema_version":1,"tracking":{"enabled":true,"hold_ms":150}})",
        R"({"schema_version":1,"tracking":{"trigger":"fire-pulse"}})",
        R"({"schema_version":1,"tracking":{"trigger":"cpu-hardware-breakpoint"}})"}){
        current.tracking.activation=cfm::AimTrigger::Fire;
        std::ofstream(file)<<text;
        assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
        assert(current.tracking.activation==cfm::AimTrigger::Always&&
               current.tracking.trigger==cfm::TrackingTrigger::CpuHardwareBreakpoint);
    }
    for(int adjustment:{-50,0,50}){
        auto choice=saved;choice.tracking.prediction_adjust_ms=adjustment;
        assert(cfm::SaveConfig(file,choice,error)&&cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
        assert(current.tracking.prediction_enabled&&current.tracking.prediction_adjust_ms==adjustment);
    }
    // The retired decode_mode key cannot activate the newly selected path.
    for(const char* mode:{"algorithm","udp","none"}){
        std::ofstream(file)<<"{\"schema_version\":1,\"coordinates\":{\"decode_mode\":\""<<mode<<"\"}}";
        assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
        assert(current.coordinate_mode==cfm::CoordinateMode::None);
        assert(!current.aim.smoke_check); // A legacy config has no smoke key.
        assert(!current.aim.ballistic_aim);
        assert(!current.aim.curve_aim&&!current.aim.ForWeapon(cfm::WeaponType::Sidearm).curve_aim);
        assert(current.tracking.cover_check&&current.tracking.smoke_check&&current.tracking.hold_ms==150&&
               current.tracking.priority==cfm::AimPriority::Crosshair);
        assert(!current.trigger.enabled&&!current.trigger.fire_configured&&!current.trigger.activation_configured);
    }
    // r18 profiles lack the new optional key; loading must not inherit a
    // previously enabled curve from the destination object.
    std::ofstream(file)<<R"({"schema_version":1,"aim":{"weapons":{"main":{"radius_pixels":350},"sidearm":{"radius_pixels":180}}}})";
    assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
    assert(!current.aim.curve_aim&&!current.aim.ForWeapon(cfm::WeaponType::Main).curve_aim&&
           !current.aim.ForWeapon(cfm::WeaponType::Sidearm).curve_aim);
    std::ofstream(file)<<R"({"schema_version":1,"aim":{"curve_aim":true}})";
    assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
    assert(current.aim.ForWeapon(cfm::WeaponType::Main).curve_aim&&current.aim.ForWeapon(cfm::WeaponType::Sidearm).curve_aim);
    std::ofstream(file)<<"{\"schema_version\":1,\"coordinates\":{\"mode\":\"algorithm\"},\"aim\":{\"enabled\":true},\"trigger\":{\"enabled\":true}}";
    assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
    assert(current.coordinate_mode==cfm::CoordinateMode::Udp&&!current.aim.enabled&&!current.trigger.enabled);
    // An atomic replacement also leaves no temporary files after completion.
    assert(cfm::SaveConfig(file,cfm::AppConfig{},error));
    assert(cfm::LoadConfig(file,current,error)==cfm::ConfigLoad::Loaded);
    assert(current.draw.boxes&&current.frame_rate==0&&!current.aim.enabled&&current.menu_scale==0.8f);
    assert(current.draw.faction==cfm::FactionSelection::Defender);
    assert(current.tracking.cover_check&&current.tracking.smoke_check&&current.tracking.hold_ms==150);
    assert(current.coordinate_mode==cfm::CoordinateMode::None);
    std::ifstream encoded(file);const std::string contents((std::istreambuf_iterator<char>(encoded)),{});
    assert(contents.find("\"mode\": \"none\"")!=std::string::npos&&contents.find("decode_mode")==std::string::npos);
    for(const auto& entry:std::filesystem::directory_iterator(std::filesystem::path(file).parent_path()))
        assert(entry.path().filename()=="config.json");
    assert(!cfm::SaveConfig(file+"/impossible",saved,error));
    std::filesystem::remove_all(folder);
    std::puts("config_tests: all checks passed");
}
