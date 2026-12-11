#pragma once
#include <android/native_window.h>
#include <string>

namespace cfm::platform {

struct Surface {
    ANativeWindow* window = nullptr;
    int width = 0;
    int height = 0;
    // Android display orientation: 0, 1, 2, 3 = 0, 90, 180, 270 degrees.
    int rotation = 0;
};

// Creates an ordinary visible RGBA layer. Requires SurfaceFlinger privileges.
// All calls must occur on the same thread. Surface owns the returned window.
bool create_surface(Surface& surface);
std::string surface_error();
std::string surface_description();
// Release the EGL surface/context before releasing the native surface.
void destroy_surface(Surface& surface);
// Refresh display dimensions/orientation, retaining the native window.
// On a size change, the caller should destroy EGL, destroy/create the Surface,
// and initialize EGL again. Returns false only when the surface is invalid.
bool poll_surface(Surface& surface);
// Highest advertised display refresh in the supported 30..240 range.
// Called once at startup; returns 60 if the display service cannot report it.
int maximum_frame_rate();

} // namespace cfm::platform
