#include "cfm/gyro.hpp"

#include <algorithm>
#include <cmath>

namespace cfm {
namespace {
constexpr float kRadiansToDegrees = 57.29578f;
constexpr float kHalfDegreesToRadians = 0.0087266f;

float SafeProjectionFov(float value) noexcept {
    return std::isfinite(value) && value > 10.0f && value < 180.0f
               ? value : 103.0f;
}

GyroOutput ApplyOrientation(float raw_x, float raw_y,
                            const GyroConfig& config) noexcept {
    const float sx = config.invert_x ? -1.0f : 1.0f;
    const float sy = config.invert_y ? -1.0f : 1.0f;
    GyroOutput out;
    if (config.rotation == 2) {
        out.x = sx * raw_x;
        out.y = -(raw_y * sy);
    } else if (config.rotation == 1) {
        out.x = -(raw_x * sx);
        out.y = -(raw_y * sy);
    } else {
        out.x = config.rotation ? sx * raw_x : -(raw_x * sx);
        out.y = sy * raw_y;
    }
    if (!config.auto_orientation && config.swap_xy) {
        std::swap(out.x, out.y);
    }
    out.valid = std::isfinite(out.x) && std::isfinite(out.y);
    return out.valid ? out : GyroOutput{};
}
}  // namespace

float GyroAnglePerPixel(float fov_degrees, float screen_width) noexcept {
    const float half_width = std::max(screen_width * 0.5f, 1.0f);
    const float angle_per_pixel =
        std::tan(SafeProjectionFov(fov_degrees) * kHalfDegreesToRadians) *
        kRadiansToDegrees / half_width;
    return std::max(angle_per_pixel, 0.0001f);
}

float GyroFovDivisor(float fov_degrees) noexcept {
    const float fov = std::isfinite(fov_degrees) ? fov_degrees : 103.0f;
    if (fov > 80.0f && fov <= 160.0f) return 2.5f;
    if (fov > 70.0f && fov <= 80.0f) return 2.0f;
    if (fov > 55.0f && fov <= 70.0f) return 1.6f;
    if (fov > 44.0f && fov <= 55.0f) return 1.3f;
    if (fov > 26.0f && fov <= 44.0f) return 0.7f;
    if (fov > 20.0f && fov <= 26.0f) return 0.5f;
    return 0.27f;
}

GyroOutput AngularErrorToGyro(float yaw_degrees, float pitch_degrees,
                            float screen_width, float fov_degrees,
                            const GyroConfig& config) noexcept {
    if (!std::isfinite(yaw_degrees) || !std::isfinite(pitch_degrees) ||
        !std::isfinite(screen_width) || screen_width <= 0.0f ||
        !std::isfinite(config.aim_speed) ||
        config.rotation < 0 || config.rotation > 3) {
        return {};
    }

    float raw_x = yaw_degrees;
    float raw_y = pitch_degrees;
    const float degrees_per_pixel = GyroAnglePerPixel(fov_degrees, screen_width);
    if (degrees_per_pixel > 0.0001f) {
        const float yaw_pixels = raw_x / degrees_per_pixel;
        const float pitch_pixels = raw_y / degrees_per_pixel;
        // hypot avoids intermediate overflow for large but finite inputs.
        const float length_pixels = std::hypot(yaw_pixels, pitch_pixels);
        const float cap_pixels = std::max(config.aim_speed, 0.1f);
        if (length_pixels > 1.0e-3f && length_pixels > cap_pixels) {
            const float scale = cap_pixels / length_pixels;
            raw_x *= scale;
            raw_y *= scale;
        }
    }

    const float divisor = GyroFovDivisor(fov_degrees);
    raw_x /= divisor;
    raw_y /= divisor;
    const float sensitivity_multiplier = config.sensitivity >= 1
        ? 100.0f / static_cast<float>(config.sensitivity) : 1.0f;
    const float multiplier = std::isfinite(config.multiplier)
        ? config.multiplier : 1.0f;
    raw_x *= sensitivity_multiplier * multiplier;
    raw_y *= sensitivity_multiplier * multiplier;
    return ApplyOrientation(raw_x, raw_y, config);
}

GyroOutput ProjectedTargetToGyro(float target_x, float target_y,
                               float screen_width, float screen_height,
                               float fov_degrees,
                               const GyroConfig& config) noexcept {
    return ProjectedReferenceToGyro(target_x,target_y,screen_width*0.5f,screen_height*0.5f,
                                   screen_width,screen_height,fov_degrees,config);
}
GyroOutput ProjectedReferenceToGyro(float target_x,float target_y,float reference_x,float reference_y,
                                  float screen_width,float screen_height,float fov_degrees,
                                  const GyroConfig& config) noexcept {
    if (!std::isfinite(target_x) || !std::isfinite(target_y) ||
        !std::isfinite(reference_x)||!std::isfinite(reference_y)||
        !std::isfinite(screen_width) || !std::isfinite(screen_height) ||
        screen_width <= 0.0f || screen_height <= 0.0f) {
        return {};
    }
    const float focal_length = (screen_width * 0.5f) /
        std::tan(SafeProjectionFov(fov_degrees) * kHalfDegreesToRadians);
    const float dx = target_x - screen_width * 0.5f;
    const float dy = target_y - screen_height * 0.5f;
    const float rx=reference_x-screen_width*0.5f,ry=reference_y-screen_height*0.5f;
    const float yaw=(std::atan2(dx,focal_length)-std::atan2(rx,focal_length))*kRadiansToDegrees;
    const float pitch=(std::atan2(-dy,std::hypot(focal_length,dx))-
                       std::atan2(-ry,std::hypot(focal_length,rx)))*kRadiansToDegrees;
    return AngularErrorToGyro(yaw, pitch, screen_width, fov_degrees, config);
}

}  // namespace cfm
