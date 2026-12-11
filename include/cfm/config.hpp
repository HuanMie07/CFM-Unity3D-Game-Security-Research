#pragma once
#include "cfm/core.hpp"
#include "cfm/coordinate_mode.hpp"
#include "cfm/trigger.hpp"
#include <string>

namespace cfm {
inline constexpr const char* kAppDirectory="/data/adb/HuanMie-CFM";
inline constexpr const char* kConfigPath="/data/adb/HuanMie-CFM/config.json";
struct AppConfig {
    DrawConfig draw{};
    AimConfig aim{};
    TriggerConfig trigger{};
    TrackingConfig tracking{};
    CoordinateMode coordinate_mode=CoordinateMode::None;
    // UDP coordinates can arrive ahead of the rendered camera.  This value
    // only affects visual sampling; aim/trigger freshness remains strict.
    std::uint32_t udp_render_delay_ms=0;
    int frame_rate=0; // 0 follows the device's maximum drawing rate (up to 240 FPS).
    float menu_scale=0.8f;
};
enum class ConfigLoad { Missing, Loaded, Invalid };
bool ValidateConfig(const AppConfig&,std::string& error);
ConfigLoad LoadConfig(const std::string& path,AppConfig&,std::string& error);
bool SaveConfig(const std::string& path,const AppConfig&,std::string& error);
} // namespace cfm
