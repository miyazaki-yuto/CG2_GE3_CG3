#pragma once
#include "Vector3.h"
#include <cstdint>
#include <vector>
class Scene;
class UIElementComponent;
struct UICanvasSettings {
    int width = 1280, height = 720;
    // 0 retains the old independently stretched axes; 1 fits with bars; 2 expands the logical
    // canvas.
    int scaleMode = 0;
    bool IsValid() const;
};
namespace UILayout {
struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool Contains(float px, float py) const {
        return px >= x && py >= y && px < x + w && py < y + h;
    }
};
struct Mapping {
    Vector3 logical{1280, 720, 0}, scale{1, 1, 0}, offset{};
    Rect content;
    Vector3 ToCanvas(float x, float y) const {
        return {(x - offset.x) / scale.x, (y - offset.y) / scale.y, 0};
    }
    Rect ToPixels(const Rect& r) const {
        return {offset.x + r.x * scale.x, offset.y + r.y * scale.y, r.w * scale.x, r.h * scale.y};
    }
};
Mapping Map(const UICanvasSettings& settings, float width, float height);
Mapping Map(const Scene& scene, float width, float height);
Vector3 CanvasSize(const UIElementComponent& ui);
Rect ParentRect(const UIElementComponent& ui, const Vector3& canvas = {});
Rect Resolve(const UIElementComponent& ui, const Vector3& canvas = {});
void SetRect(UIElementComponent& ui, const Rect& rect, const Vector3& canvas = {});
std::vector<UIElementComponent*> Ordered(const Scene& scene, bool visibleOnly = true);
} // namespace UILayout
