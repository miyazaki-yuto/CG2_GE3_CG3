#include "EditorTheme.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

#include <algorithm>
#include <cstdlib>

namespace EditorTheme {

void Apply() {
    ImGui::StyleColorsDark();

    // Match the native title bar (#131417); slightly lighter surfaces indicate interaction.
    const auto color = [](unsigned int rgb, float alpha = 1.0f) {
        return ImVec4(
            static_cast<float>((rgb >> 16) & 0xff) / 255.0f,
            static_cast<float>((rgb >> 8) & 0xff) / 255.0f,
            static_cast<float>(rgb & 0xff) / 255.0f,
            alpha);
    };
    ImVec4* colors = ImGui::GetStyle().Colors;
    colors[ImGuiCol_Text] = color(0xE6E8EB);
    colors[ImGuiCol_TextDisabled] = color(0x85888F);
    colors[ImGuiCol_WindowBg] = color(0x131417);
    colors[ImGuiCol_ChildBg] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_PopupBg] = color(0x1B1C20);
    colors[ImGuiCol_Border] = color(0x282A2E);
    colors[ImGuiCol_BorderShadow] = color(0x131417, 0.0f);
    colors[ImGuiCol_FrameBg] = color(0x1E2024);
    colors[ImGuiCol_FrameBgHovered] = color(0x2C2E32);
    colors[ImGuiCol_FrameBgActive] = color(0x393B40);
    colors[ImGuiCol_TitleBg] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_TitleBgActive] = colors[ImGuiCol_TitleBg];
    colors[ImGuiCol_TitleBgCollapsed] = colors[ImGuiCol_TitleBg];
    colors[ImGuiCol_MenuBarBg] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_ScrollbarBg] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_ScrollbarGrab] = color(0x3E4045);
    colors[ImGuiCol_ScrollbarGrabHovered] = color(0x53555B);
    colors[ImGuiCol_ScrollbarGrabActive] = color(0x6C6F76);
    colors[ImGuiCol_Button] = color(0x24262A);
    colors[ImGuiCol_ButtonHovered] = color(0x34363B);
    colors[ImGuiCol_ButtonActive] = color(0x45484E);
    colors[ImGuiCol_Header] = color(0x292B30);
    colors[ImGuiCol_HeaderHovered] = colors[ImGuiCol_ButtonHovered];
    colors[ImGuiCol_HeaderActive] = colors[ImGuiCol_ButtonActive];
    colors[ImGuiCol_Separator] = colors[ImGuiCol_Border];
    colors[ImGuiCol_Tab] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_TabHovered] = colors[ImGuiCol_ButtonHovered];
    colors[ImGuiCol_TabActive] = color(0x282A2E);
    colors[ImGuiCol_TabUnfocused] = colors[ImGuiCol_Tab];
    colors[ImGuiCol_TabUnfocusedActive] = color(0x1E2024);
    colors[ImGuiCol_DockingEmptyBg] = colors[ImGuiCol_WindowBg];
    colors[ImGuiCol_TableHeaderBg] = color(0x1B1C20);
    colors[ImGuiCol_TableBorderStrong] = colors[ImGuiCol_Border];
    colors[ImGuiCol_TableBorderLight] = color(0x282A2E, 0.65f);
    colors[ImGuiCol_TableRowBg] = color(0x131417, 0.0f);
    colors[ImGuiCol_TableRowBgAlt] = color(0x282A2E, 0.25f);
    colors[ImGuiCol_CheckMark] = color(0xCCD0D7);
    colors[ImGuiCol_SliderGrab] = color(0x666A73);
    colors[ImGuiCol_SliderGrabActive] = color(0xA2A7B0);
    colors[ImGuiCol_SeparatorHovered] = colors[ImGuiCol_SliderGrab];
    colors[ImGuiCol_SeparatorActive] = colors[ImGuiCol_SliderGrabActive];
    colors[ImGuiCol_ResizeGrip] = color(0x666A73, 0.25f);
    colors[ImGuiCol_ResizeGripHovered] = color(0x8A909B, 0.70f);
    colors[ImGuiCol_ResizeGripActive] = colors[ImGuiCol_SliderGrabActive];
    colors[ImGuiCol_DockingPreview] = color(0x8A909B, 0.45f);
    colors[ImGuiCol_TextSelectedBg] = color(0x666A73, 0.55f);
    colors[ImGuiCol_PlotLines] = color(0xA2A7B0);
    colors[ImGuiCol_PlotLinesHovered] = color(0xE6E8EB);
    colors[ImGuiCol_PlotHistogram] = color(0x8A909B);
    colors[ImGuiCol_PlotHistogramHovered] = color(0xCCD0D7);
    colors[ImGuiCol_DragDropTarget] = colors[ImGuiCol_CheckMark];
    colors[ImGuiCol_NavHighlight] = colors[ImGuiCol_CheckMark];
    colors[ImGuiCol_NavWindowingHighlight] = color(0xE6E8EB, 0.70f);
    colors[ImGuiCol_NavWindowingDimBg] = color(0x131417, 0.60f);
    colors[ImGuiCol_ModalWindowDimBg] = color(0x131417, 0.75f);

    // Everything above is neutral grey. One accent marks what currently takes input.
    const ImVec4 accent = color(0x4C8DFF);
    const ImVec4 accentSurface = color(0x2B4A7A);
    colors[ImGuiCol_TabActive] = accentSurface;
    colors[ImGuiCol_TitleBgActive] = accentSurface;
    colors[ImGuiCol_CheckMark] = accent;
    colors[ImGuiCol_SliderGrabActive] = accent;
    colors[ImGuiCol_SeparatorHovered] = accent;
    colors[ImGuiCol_SeparatorActive] = accent;
    colors[ImGuiCol_ResizeGripActive] = accent;
    colors[ImGuiCol_DragDropTarget] = accent;
    colors[ImGuiCol_NavHighlight] = accent;
    colors[ImGuiCol_DockingPreview] = color(0x4C8DFF, 0.45f);
    colors[ImGuiCol_TextSelectedBg] = color(0x4C8DFF, 0.40f);
}

void ApplyDpiScale(float scale) {
    if (char* value = nullptr; _dupenv_s(&value, nullptr, "CG2_UI_SCALE") == 0 && value != nullptr) {
        const float requested = static_cast<float>(std::atof(value));
        std::free(value);
        if (requested > 0.0f) {
            scale = requested;
        }
    }
    scale = std::clamp(scale, 0.5f, 4.0f);
    // ScaleAllSizes multiplies what is there, so start again from unscaled sizes.
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    Apply();
    style.FontSizeBase = 18.0f;
    style.FontScaleDpi = scale;
    style.ScaleAllSizes(scale);
}

float DpiScale() {
    return ImGui::GetCurrentContext() != nullptr ? ImGui::GetStyle().FontScaleDpi : 1.0f;
}

} // namespace EditorTheme
#endif
