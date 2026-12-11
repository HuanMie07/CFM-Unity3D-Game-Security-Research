#include "ui/ui_anim.h"

#include <cmath>

namespace {

PanelAnimMode g_mode = PanelAnimMode::Hidden;
float g_t = 0.0f;
float g_velocity = 0.0f;
bool g_wait_for_release = true;

constexpr float kEnterFrequency = 24.0f;
constexpr float kExitFrequency = 30.0f;

float Reveal(float openness, float start, float end) {
    const float t = UiAnim_Clamp((openness - start) / (end - start), 0.0f, 1.0f);
    return UiAnim_Clamp(t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f), 0.0f, 1.0f);
}

} // namespace

PanelAnimMode UiAnim_Mode() {
    return g_mode;
}

float UiAnim_T() {
    return g_t;
}

bool UiAnim_IsAnimating() {
    return g_mode == PanelAnimMode::Entering ||
           g_mode == PanelAnimMode::Exiting;
}

bool UiAnim_CanInteract(bool pointer_down, bool pointer_released) {
    if (g_mode != PanelAnimMode::Visible) {
        g_wait_for_release = true;
        return false;
    }
    if (!pointer_down && !pointer_released) g_wait_for_release = false;
    return !g_wait_for_release;
}

void UiAnim_SetExpanded(bool expanded) {
    if (expanded) {
        if (g_mode != PanelAnimMode::Visible) {
            g_mode = PanelAnimMode::Entering;
            g_wait_for_release = true;
        }
    } else if (g_mode != PanelAnimMode::Hidden) {
        g_mode = PanelAnimMode::Exiting;
        g_wait_for_release = true;
    }
}

void UiAnim_RequestExpand() {
    UiAnim_SetExpanded(true);
}

void UiAnim_RequestCollapse() {
    UiAnim_SetExpanded(false);
}

void UiAnim_Tick(float dt) {
    if (!UiAnim_IsAnimating() || !std::isfinite(dt) || dt <= 0.0f) return;

    const bool entering = g_mode == PanelAnimMode::Entering;
    const float target = entering ? 1.0f : 0.0f;
    const float omega = entering ? kEnterFrequency : kExitFrequency;
    dt = std::fmin(dt, 2.0f);
    // Exact critically damped integration retains velocity on reversal and
    // advances by elapsed time, including low-FPS frames.
    const float error = g_t - target;
    const float momentum = g_velocity + omega * error;
    const float decay = std::exp(-omega * dt);
    g_t = target + (error + momentum * dt) * decay;
    g_velocity = (g_velocity - omega * momentum * dt) * decay;
    g_t = UiAnim_Clamp(g_t, 0.0f, 1.0f);
    if (std::fabs(g_t - target) > 0.0004f || std::fabs(g_velocity) > 0.01f) return;

    g_t = target;
    g_velocity = 0.0f;
    g_mode = entering ? PanelAnimMode::Visible : PanelAnimMode::Hidden;
}

float UiAnim_Clamp(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

float UiAnim_Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

ImVec2 UiAnim_Lerp2(const ImVec2& a, const ImVec2& b, float t) {
    return ImVec2(
        UiAnim_Lerp(a.x, b.x, t),
        UiAnim_Lerp(a.y, b.y, t));
}

float UiAnim_Smooth01(float t) {
    t = UiAnim_Clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

PanelAnimFrame UiAnim_EvalPanel(
    PanelAnimMode mode,
    float progress,
    const ImVec2& panel_min,
    const ImVec2& panel_max) {
    PanelAnimFrame frame{};
    const float panel_w = panel_max.x - panel_min.x;
    const float panel_h = panel_max.y - panel_min.y;
    const ImVec2 center(
        (panel_min.x + panel_max.x) * 0.5f,
        (panel_min.y + panel_max.y) * 0.5f);
    const float short_side = panel_w < panel_h ? panel_w : panel_h;
    const float panel_rounding =
        UiAnim_Clamp(short_side * 0.06f, 18.0f, 36.0f);

    const float t = mode == PanelAnimMode::Visible ? 1.0f
        : (mode == PanelAnimMode::Hidden ? 0.0f : UiAnim_Clamp(progress, 0.0f, 1.0f));
    const float unit = UiAnim_Clamp(short_side / 650.0f, 0.65f, 1.8f);
    frame.scale = UiAnim_Lerp(0.925f, 1.0f, t);
    const float offset_y = (1.0f - t) * 28.0f * unit;
    frame.rounding = panel_rounding + (1.0f - t) * 8.0f * unit;
    frame.panel_alpha = Reveal(t, 0.0f, 0.68f);
    frame.sidebar_alpha = Reveal(t, 0.10f, 0.90f);
    frame.content_alpha = Reveal(t, 0.24f, 0.97f);
    frame.sidebar_offset_y = (1.0f - frame.sidebar_alpha) * 8.0f * unit;
    frame.content_offset_y = (1.0f - frame.content_alpha) * 16.0f * unit;

    const float current_w = panel_w * frame.scale;
    const float current_h = panel_h * frame.scale;
    const ImVec2 current_center(center.x, center.y + offset_y);
    frame.min = ImVec2(
        current_center.x - current_w * 0.5f,
        current_center.y - current_h * 0.5f);
    frame.max = ImVec2(
        current_center.x + current_w * 0.5f,
        current_center.y + current_h * 0.5f);
    return frame;
}

void UiAnim_ApplyLayer(ImDrawList* dl, int first_vertex, float alpha, float offset_y) {
    if (!dl || (alpha >= 1.0f && offset_y == 0.0f)) return;
    alpha = UiAnim_Clamp(alpha, 0.0f, 1.0f);
    for (int i = first_vertex; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& vertex = dl->VtxBuffer[i];
        vertex.pos.y += offset_y;
        const ImU32 old_alpha = (vertex.col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
        const ImU32 new_alpha = static_cast<ImU32>(old_alpha * alpha + 0.5f);
        vertex.col = (vertex.col & ~IM_COL32_A_MASK) | (new_alpha << IM_COL32_A_SHIFT);
    }
}

void UiAnim_TransformPanel(
    ImDrawList* dl, const ImVec2& layout_min, const PanelAnimFrame& frame) {
    if (!dl || frame.scale == 1.0f) return;
    const ImVec2 offset(
        frame.min.x - layout_min.x * frame.scale,
        frame.min.y - layout_min.y * frame.scale);
    for (ImDrawVert& vertex : dl->VtxBuffer) {
        vertex.pos.x = vertex.pos.x * frame.scale + offset.x;
        vertex.pos.y = vertex.pos.y * frame.scale + offset.y;
    }
    for (ImDrawCmd& command : dl->CmdBuffer) {
        command.ClipRect.x = command.ClipRect.x * frame.scale + offset.x;
        command.ClipRect.y = command.ClipRect.y * frame.scale + offset.y;
        command.ClipRect.z = command.ClipRect.z * frame.scale + offset.x;
        command.ClipRect.w = command.ClipRect.w * frame.scale + offset.y;
    }
}
