#pragma once

namespace cfm {

// Values use the same 0..3 orientation convention as Top-Kernel.
struct GyroConfig {
    float aim_speed = 40.0f;       // Radius of the per-frame pixel-space cap.
    int sensitivity = 100;        // >=1 => 100 / sensitivity; <=0 => 1.
    float multiplier = 1.0f;      // No additional gain clamp.
    int rotation = 2;
    bool auto_orientation = true;
    bool invert_x = false;
    bool invert_y = false;
    bool swap_xy = false;         // Used only with manual orientation.
};

struct GyroOutput {
    float x = 0.0f;
    float y = 0.0f;
    bool valid = false;
};

float GyroAnglePerPixel(float fov_degrees, float screen_width) noexcept;
float GyroFovDivisor(float fov_degrees) noexcept;

// Pure arithmetic. The caller supplies valid camera-relative angular errors.
// Positive yaw is right; positive pitch is up. No device I/O or retained state.
GyroOutput AngularErrorToGyro(float yaw_degrees, float pitch_degrees,
                            float screen_width, float fov_degrees,
                            const GyroConfig& config) noexcept;

// Pixel-only adapter for a perspective projection with horizontal FOV and an
// upright camera. X goes right and Y goes down. It cannot reconstruct camera
// pitch/roll absent from a projected point; use AngularErrorToGyro when known.
GyroOutput ProjectedTargetToGyro(float target_x, float target_y,
                               float screen_width, float screen_height,
                               float fov_degrees,
                               const GyroConfig& config) noexcept;

// Angular target error relative to a measured firing direction, not a fixed
// screen centre. Both points belong to the same camera projection.
GyroOutput ProjectedReferenceToGyro(float target_x,float target_y,
                                  float reference_x,float reference_y,
                                  float screen_width,float screen_height,float fov_degrees,
                                  const GyroConfig& config) noexcept;

}  // namespace cfm
