#include "cfm/platform.hpp"
#include "native_surface_bridge.hpp"
#include <android/log.h>
#include <chrono>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <regex>
#include <string>
#include <unordered_map>

namespace cfm::platform {
namespace {
struct SurfaceState {
    void* control = nullptr;
    std::chrono::steady_clock::time_point last_poll{};
};
std::unordered_map<ANativeWindow*, SurfaceState> states;

bool read_display(Surface& surface) {
    detail::DisplayState display;
    if (!detail::NativeSurfaceBridge::instance().display(display)) return false;
    surface.width = display.size.width;
    surface.height = display.size.height;
    surface.rotation = display.rotation;
    return true;
}
} // namespace

std::string surface_error(){return detail::NativeSurfaceBridge::instance().error();}
std::string surface_description(){return detail::NativeSurfaceBridge::instance().description();}

bool create_surface(Surface& surface) {
    if (surface.window) return false;
    if (!read_display(surface)) {
        __android_log_print(ANDROID_LOG_ERROR, "CFMOverlay", "Cannot query display: %s",surface_error().c_str());
        return false;
    }
    void* control = nullptr;
    auto* window = detail::NativeSurfaceBridge::instance().create(
        "CFM Native Overlay", surface.width, surface.height, control);
    if (!window) {
        __android_log_print(ANDROID_LOG_ERROR, "CFMOverlay", "Cannot create RGBA surface: %s",surface_error().c_str());
        return false;
    }
    surface.window = window;
    states.emplace(window, SurfaceState{control, std::chrono::steady_clock::now()});
    return true;
}

void destroy_surface(Surface& surface) {
    const auto found = states.find(surface.window);
    if (found != states.end()) {
        detail::NativeSurfaceBridge::instance().destroy(surface.window, found->second.control);
        states.erase(found);
    }
    surface = {};
}

bool poll_surface(Surface& surface) {
    const auto found = states.find(surface.window);
    if (!surface.window || found == states.end()) return false;
    const auto now = std::chrono::steady_clock::now();
    if (now - found->second.last_poll >= std::chrono::milliseconds(100)) {
        found->second.last_poll = now;
        // A transient display query failure retains the last valid dimensions.
        read_display(surface);
    }
    return true;
}

int maximum_frame_rate() {
    FILE* pipe=popen("/system/bin/dumpsys display", "r");
    if (!pipe) return 60;
    std::string report;
    char buffer[4096];
    while (const auto count=fread(buffer,1,sizeof(buffer),pipe)) {
        if (report.size()<2*1024*1024) report.append(buffer,count);
    }
    const int status=pclose(pipe);
    if (status!=0) return 60;
    const std::regex arrays("supportedRefreshRates\\s*[:=]?\\s*\\[([^\\]]+)\\]",
                            std::regex_constants::icase);
    const std::regex number("[0-9]+(?:\\.[0-9]+)?");
    double highest=0;
    const auto consider=[&](const std::string& values) {
        for (std::sregex_iterator it(values.begin(),values.end(),number),end;it!=end;++it) {
            const double value=std::stod(it->str());
            if (std::isfinite(value)&&value>=30&&value<=240) highest=std::max(highest,value);
        }
    };
    for (std::sregex_iterator it(report.begin(),report.end(),arrays),end;it!=end;++it)
        consider((*it)[1].str());
    if (!highest) {
        const std::regex fallback("(?:peak-refresh-rate|peakRefreshRate|renderFrameRate)\\s*[:=]\\s*([0-9]+(?:\\.[0-9]+)?)",
                                  std::regex_constants::icase);
        for (std::sregex_iterator it(report.begin(),report.end(),fallback),end;it!=end;++it)
            consider((*it)[1].str());
    }
    return highest?std::clamp(static_cast<int>(std::lround(highest)),30,240):60;
}

} // namespace cfm::platform
