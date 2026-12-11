#include "cfm/gyro.hpp"

#include <cassert>
#include <cmath>
#include <limits>

namespace {
void Near(float actual, float expected, float tolerance = 0.0001f) {
    assert(std::isfinite(actual));
    assert(std::abs(actual - expected) <= tolerance);
}
}  // namespace

int main() {
    cfm::GyroConfig config;
    // The center must produce a valid, exact zero rather than a sticky command.
    auto zero = cfm::ProjectedTargetToGyro(1000, 500, 2000, 1000, 90, config);
    assert(zero.valid);
    Near(zero.x, 0);
    Near(zero.y, 0);

    // A 3:4 angular vector exceeds the speed budget; its direction is preserved
    // and its resulting magnitude equals the pixel cap converted to degrees.
    auto capped = cfm::AngularErrorToGyro(3, 4, 2000, 90, config);
    assert(capped.valid);
    Near(capped.x, 0.5500415f);
    Near(capped.y, -0.7333887f);
    Near(capped.x / -capped.y, 0.75f);
    Near(std::hypot(capped.x, capped.y), 0.9167359f);

    config.aim_speed = 1000;
    auto base = cfm::AngularErrorToGyro(1, 2, 2000, 90, config);
    Near(base.x, 0.4f);
    Near(base.y, -0.8f);
    config.sensitivity = 200;
    auto half = cfm::AngularErrorToGyro(1, 2, 2000, 90, config);
    Near(half.x, base.x * 0.5f);
    Near(half.y, base.y * 0.5f);
    config.sensitivity = 0;
    config.multiplier = 5.0f;  // Gain remains unclamped, as in the source.
    auto five = cfm::AngularErrorToGyro(1, 2, 2000, 90, config);
    Near(five.x, base.x * 5.0f);
    Near(five.y, base.y * 5.0f);
    config.multiplier = 1;

    // Orientation is a sign mapping, not the usual swap-at-90-degree rotation.
    const float expected_x[] = {-0.4f, -0.4f, 0.4f, 0.4f};
    const float expected_y[] = {0.8f, -0.8f, -0.8f, 0.8f};
    for (int rotation = 0; rotation < 4; ++rotation) {
        config.rotation = rotation;
        auto value = cfm::AngularErrorToGyro(1, 2, 2000, 90, config);
        Near(value.x, expected_x[rotation]);
        Near(value.y, expected_y[rotation]);
    }
    config.rotation = 2;
    config.swap_xy = true;
    auto auto_swap_ignored = cfm::AngularErrorToGyro(1, 2, 2000, 90, config);
    Near(auto_swap_ignored.x, base.x);
    config.auto_orientation = false;
    auto swapped = cfm::AngularErrorToGyro(1, 2, 2000, 90, config);
    Near(swapped.x, base.y);
    Near(swapped.y, base.x);
    config.swap_xy = false;
    config.invert_x = true;
    config.invert_y = true;
    auto inverted = cfm::AngularErrorToGyro(1, 2, 2000, 90, config);
    Near(inverted.x, -base.x);
    Near(inverted.y, -base.y);

    // Exact interval edges matter for zoomed camera settings.
    const float fovs[] = {20, 20.1f, 26, 26.1f, 44, 44.1f, 55, 55.1f,
                          70, 70.1f, 80, 80.1f, 160, 160.1f};
    const float divisors[] = {0.27f, 0.5f, 0.5f, 0.7f, 0.7f, 1.3f, 1.3f,
                              1.6f, 1.6f, 2, 2, 2.5f, 2.5f, 0.27f};
    for (unsigned i = 0; i < sizeof(fovs) / sizeof(fovs[0]); ++i) {
        Near(cfm::GyroFovDivisor(fovs[i]), divisors[i]);
    }

    config = {};
    config.aim_speed = 10000;
    // Perspective inverse: half-width off-center at horizontal FOV 90 = 45°.
    auto right = cfm::ProjectedTargetToGyro(2000, 500, 2000, 1000, 90, config);
    assert(right.valid);
    Near(right.x, 18.0f, 0.001f);
    Near(right.y, 0);
    auto above = cfm::ProjectedTargetToGyro(1000, 0, 2000, 1000, 90, config);
    assert(above.valid && above.y < 0);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    assert(!cfm::ProjectedTargetToGyro(nan, 0, 2000, 1000, 90, config).valid);
    assert(!cfm::ProjectedTargetToGyro(0, 0, 0, 1000, 90, config).valid);
    assert(!cfm::AngularErrorToGyro(nan, 0, 2000, 90, config).valid);
    auto default_fov = cfm::AngularErrorToGyro(1, 2, 2000, nan, config);
    auto explicit_fov = cfm::AngularErrorToGyro(1, 2, 2000, 103, config);
    assert(default_fov.valid);
    Near(default_fov.x, explicit_fov.x);
    Near(default_fov.y, explicit_fov.y);
    config.rotation = 4;
    assert(!cfm::AngularErrorToGyro(1, 2, 2000, 90, config).valid);
    return 0;
}
