#include "UILayout.h"
#include "UIElementComponent.h"
#include "GameObject.h"
#include "Scene.h"
#include <algorithm>
#include <cmath>
bool UICanvasSettings::IsValid() const {
    return width >= 16 && width <= 8192 && height >= 16 && height <= 8192 && scaleMode >= 0 &&
           scaleMode <= 2;
}
UILayout::Mapping UILayout::Map(const UICanvasSettings& settings, float width, float height) {
    const auto s = settings.IsValid() ? settings : UICanvasSettings{};
    width = (std::max)(1.f, width);
    height = (std::max)(1.f, height);
    Mapping map;
    map.logical = {static_cast<float>(s.width), static_cast<float>(s.height), 0};
    if (s.scaleMode == 0)
        map.scale = {width / s.width, height / s.height, 0};
    else {
        const float scale = (std::min)(width / s.width, height / s.height);
        map.scale = {scale, scale, 0};
        if (s.scaleMode == 2)
            map.logical = {width / scale, height / scale, 0};
        else
            map.offset = {(width - s.width * scale) * .5f, (height - s.height * scale) * .5f, 0};
    }
    map.content = {map.offset.x, map.offset.y, map.logical.x * map.scale.x,
                   map.logical.y * map.scale.y};
    return map;
}
UILayout::Mapping UILayout::Map(const Scene& scene, float width, float height) {
    return Map(scene.GetUICanvasSettings(), width, height);
}
Vector3 UILayout::CanvasSize(const UIElementComponent& ui) {
    const auto* owner = ui.GetOwner();
    const auto& s =
        owner && owner->GetScene() ? owner->GetScene()->GetUICanvasSettings() : UICanvasSettings{};
    return {static_cast<float>(s.width), static_cast<float>(s.height), 0};
}
UILayout::Rect UILayout::ParentRect(const UIElementComponent& ui, const Vector3& size) {
    if (auto* owner = ui.GetOwner())
        for (auto* parent = owner->GetParent(); parent; parent = parent->GetParent())
            if (const auto* component = parent->GetComponent<UIElementComponent>())
                return Resolve(*component, size);
    const auto canvas = size.x > 0 && size.y > 0 ? size : CanvasSize(ui);
    return {0, 0, canvas.x, canvas.y};
}
UILayout::Rect UILayout::Resolve(const UIElementComponent& ui, const Vector3& canvas) {
    const auto parent = ParentRect(ui, canvas);
    const float spanX = ui.anchorMax.x - ui.anchorMin.x, spanY = ui.anchorMax.y - ui.anchorMin.y;
    const float width = (std::max)(1.f, ui.size.x + spanX * parent.w),
                height = (std::max)(1.f, ui.size.y + spanY * parent.h);
    return {parent.x + parent.w * (ui.anchorMin.x + spanX * ui.pivot.x) + ui.position.x -
                width * ui.pivot.x,
            parent.y + parent.h * (ui.anchorMin.y + spanY * ui.pivot.y) + ui.position.y -
                height * ui.pivot.y,
            width, height};
}
void UILayout::SetRect(UIElementComponent& ui, const Rect& rect, const Vector3& canvas) {
    const auto parent = ParentRect(ui, canvas);
    const float spanX = ui.anchorMax.x - ui.anchorMin.x, spanY = ui.anchorMax.y - ui.anchorMin.y;
    ui.size.x = rect.w - spanX * parent.w;
    ui.size.y = rect.h - spanY * parent.h;
    ui.position.x =
        rect.x + rect.w * ui.pivot.x - parent.x - parent.w * (ui.anchorMin.x + spanX * ui.pivot.x);
    ui.position.y =
        rect.y + rect.h * ui.pivot.y - parent.y - parent.h * (ui.anchorMin.y + spanY * ui.pivot.y);
}
std::vector<UIElementComponent*> UILayout::Ordered(const Scene& scene, bool visibleOnly) {
    std::vector<UIElementComponent*> result;
    if (scene.UsesHierarchyDrawOrder()) {
        for (auto* object : scene.HierarchyBackToFront())
            if (auto* ui = object->GetComponent<UIElementComponent>();
                ui && (!visibleOnly || ui->IsVisible()))
                result.push_back(ui);
        return result;
    }
    for (const auto& object : scene.GetGameObjects())
        if (auto* ui = object->GetComponent<UIElementComponent>();
            ui && (!visibleOnly || ui->IsVisible()))
            result.push_back(ui);
    std::stable_sort(result.begin(), result.end(), [](const auto* a, const auto* b) {
        if (a->GetCanvasOrder() != b->GetCanvasOrder())
            return a->GetCanvasOrder() < b->GetCanvasOrder();
        const auto depth = [](auto* owner) {
            int n = 0;
            for (auto* p = owner->GetParent(); p; p = p->GetParent())
                ++n;
            return n;
        };
        const int ad = depth(a->GetOwner()), bd = depth(b->GetOwner());
        if (ad != bd)
            return ad < bd;
        return false;
    });
    return result;
}
