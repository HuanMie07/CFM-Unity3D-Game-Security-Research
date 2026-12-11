#pragma once

#include "imgui.h"

enum class PanelAnimMode : int {
    Hidden = 0,
    Entering,
    Visible,
    Exiting
};

struct PanelAnimFrame {
    ImVec2 min{};
    ImVec2 max{};
    float scale = 1.0f;
    float rounding = 0.0f;
    float panel_alpha = 0.0f;
    float sidebar_alpha = 0.0f;
    float content_alpha = 0.0f;
    float sidebar_offset_y = 0.0f;
    float content_offset_y = 0.0f;
};

PanelAnimMode UiAnim_Mode();
// Openness is shared by both directions: zero is hidden, one is visible.
float UiAnim_T();
void UiAnim_Tick(float dt);
void UiAnim_SetExpanded(bool expanded);
void UiAnim_RequestExpand();
void UiAnim_RequestCollapse();
bool UiAnim_IsAnimating();
bool UiAnim_CanInteract(bool pointer_down, bool pointer_released);

PanelAnimFrame UiAnim_EvalPanel(
    PanelAnimMode mode,
    float progress,
    const ImVec2& panel_min,
    const ImVec2& panel_max);

void UiAnim_ApplyLayer(ImDrawList* dl, int first_vertex, float alpha, float offset_y);
// Call after End(): transform the panel's own draw list, including its scissors.
void UiAnim_TransformPanel(
    ImDrawList* dl, const ImVec2& layout_min, const PanelAnimFrame& frame);

float UiAnim_Clamp(float v, float lo, float hi);
float UiAnim_Lerp(float a, float b, float t);
ImVec2 UiAnim_Lerp2(const ImVec2& a, const ImVec2& b, float t);
float UiAnim_Smooth01(float t);
