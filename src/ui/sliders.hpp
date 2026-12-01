#pragma once
// Sliders whose number can be typed: a plain click (no drag) opens the slider's own text box, dragging still slides.
// A slider is hard to stop on one exact value (user, 2026-10-14). ImGui only offers Ctrl+click for that.
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <string>
#include <vector>

namespace widgets {
namespace detail {
inline ImGuiID g_pressed = 0;  // slider pressed with the mouse, not released yet
inline float g_before = 0;     // its value before the press (the click itself moves the value)

// After the slider call: a click released without dragging puts the value back and asks ImGui to open the text box
// of that slider on the next frame (activation with "prefer input", what Enter or Ctrl+click do).
inline bool ClickToType(ImGuiID id, bool typing, float old, float& value) {
    if (typing) return false;
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_pressed = id;
        g_before = old;
    }
    if (g_pressed != id || !ImGui::IsItemDeactivated()) return false;
    g_pressed = 0;
    const ImGuiIO& io = ImGui::GetIO();
    if (io.MouseDragMaxDistanceSqr[0] >= io.MouseDragThreshold * io.MouseDragThreshold) return false;
    value = g_before;
    ImGui::ActivateItemByID(id);
    GImGui->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
    return true;
}
}

inline bool SliderFloat(const char* label, float* v, float min, float max, const char* format, ImGuiSliderFlags flags = 0) {
    const ImGuiID id = ImGui::GetID(label);
    const bool typing = ImGui::TempInputIsActive(id);
    const float old = *v;
    bool changed = ImGui::SliderFloat(label, v, min, max, format, ImGuiSliderFlags_AlwaysClamp | flags);
    if (detail::ClickToType(id, typing, old, *v)) changed = true;
    return changed;
}

inline bool SliderInt(const char* label, int* v, int min, int max) {
    const ImGuiID id = ImGui::GetID(label);
    const bool typing = ImGui::TempInputIsActive(id);
    const int old = *v;
    bool changed = ImGui::SliderInt(label, v, min, max, "%d", ImGuiSliderFlags_AlwaysClamp);
    float value = static_cast<float>(*v);
    if (detail::ClickToType(id, typing, static_cast<float>(old), value)) {
        *v = static_cast<int>(value);
        changed = true;
    }
    return changed;
}

// The per-character sub-tab bars (user, 2026-12-01: "lower the font of the character sub-tabs so that every character fits the page; now I
// must move with the arrows"): their labels' font shrunk to fit the bar's width (down to 60 %), the tabs shrunk further if still too wide
// (ImGuiTabBarFlags_FittingPolicyShrink). CharacterTabScale gives the font's share for these labels; BeginCharacterTabBar opens the bar with
// it, TabItem then draws each tab's label with it (its content at the normal size), EndCharacterTabBar closes it.
namespace detail {
inline float g_tabFont = 0.0f;  // the labels' font size (unscaled), 0: the normal one
}
inline float CharacterTabScale(const std::vector<std::string>& labels) {
    const ImGuiStyle& style = ImGui::GetStyle();
    float need = 0.0f;
    for (const std::string& label : labels) {
        const size_t cut = label.find("##");
        const std::string shown = cut == std::string::npos ? label : label.substr(0, cut);
        need += ImGui::CalcTextSize(shown.c_str()).x + style.FramePadding.x * 2.0f + style.ItemInnerSpacing.x;
    }
    const float avail = ImGui::GetContentRegionAvail().x;
    return need > 0.0f ? std::clamp(avail / need, 0.6f, 1.0f) : 1.0f;
}
inline bool BeginCharacterTabBar(const char* id, float scale) {
    const float size = ImGui::GetStyle().FontSizeBase * scale;
    ImGui::PushFont(nullptr, size);
    const bool open = ImGui::BeginTabBar(id, ImGuiTabBarFlags_FittingPolicyShrink);
    ImGui::PopFont();
    detail::g_tabFont = open ? size : 0.0f;
    return open;
}
inline bool TabItem(const char* label) {
    const float size = detail::g_tabFont;
    if (size > 0.0f) ImGui::PushFont(nullptr, size);
    const bool open = ImGui::BeginTabItem(label);
    if (size > 0.0f) ImGui::PopFont();
    return open;
}
inline void EndCharacterTabBar() {
    detail::g_tabFont = 0.0f;
    ImGui::EndTabBar();
}
}
