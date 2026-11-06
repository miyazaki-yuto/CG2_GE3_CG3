#pragma once

#ifdef USE_IMGUI
namespace EditorTheme {

// Apply after creating the ImGui context. Graph editors share these style colors.
void Apply();

// Rebuilds style sizes and fonts for the monitor scale (1.0 = 96 DPI). Call between frames.
// CG2_UI_SCALE in the environment overrides the monitor value, e.g. to preview 150%.
void ApplyDpiScale(float scale);

// Current scale. Fixed-pixel drawing multiplies by this; graph canvases fold it into their zoom.
float DpiScale();

} // namespace EditorTheme
#else
// Release has no editor UI, but shared document code still asks for the scale.
namespace EditorTheme {
inline float DpiScale() { return 1.0f; }
} // namespace EditorTheme
#endif
