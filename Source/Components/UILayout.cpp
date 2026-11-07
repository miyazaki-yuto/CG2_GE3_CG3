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
            if (const auto* component = parent->GetComponent<UIElementComponent>()) {
                auto rect = Resolve(*component, size);
                if (component->kind == UIElementComponent::Kind::ScrollView)
                    rect.y -= component->scrollY;
                return rect;
            }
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
bool UILayout::ClipRect(const UIElementComponent& ui, Rect& clip, const Vector3& canvas) {
    bool clipped = false;
    if (const auto* owner = ui.GetOwner())
        for (auto* parent = owner->GetParent(); parent; parent = parent->GetParent()) {
            const auto* view = parent->GetComponent<UIElementComponent>();
            if (!view || view->kind != UIElementComponent::Kind::ScrollView)
                continue;
            const auto rect = Resolve(*view, canvas);
            if (!clipped) {
                clip = rect;
                clipped = true;
                continue;
            }
            const float left = (std::max)(clip.x, rect.x), top = (std::max)(clip.y, rect.y);
            const float right = (std::min)(clip.x + clip.w, rect.x + rect.w);
            const float bottom = (std::min)(clip.y + clip.h, rect.y + rect.h);
            clip = {left, top, (std::max)(0.f, right - left), (std::max)(0.f, bottom - top)};
        }
    return clipped;
}
float UILayout::ContentHeight(const UIElementComponent& view, const Vector3& canvas) {
    if (view.contentHeight > 0)
        return view.contentHeight;
    float height = 0;
    if (const auto* owner = view.GetOwner()) {
        const float top = Resolve(view, canvas).y - view.scrollY;
        for (const auto* child : owner->GetChildren())
            if (const auto* ui = child->GetComponent<UIElementComponent>()) {
                const auto rect = Resolve(*ui, canvas);
                height = (std::max)(height, rect.y + rect.h - top);
            }
    }
    return height;
}
float UILayout::MaximumScroll(const UIElementComponent& view, const Vector3& canvas) {
    return (std::max)(0.f, ContentHeight(view, canvas) - Resolve(view, canvas).h);
}
void UILayout::SetScroll(UIElementComponent& view, float scrollY, const Vector3& canvas) {
    view.scrollY = std::clamp(scrollY, 0.f, MaximumScroll(view, canvas));
}
void UILayout::ScrollIntoView(const UIElementComponent& ui, const Vector3& canvas) {
    const auto* owner = ui.GetOwner();
    if (!owner)
        return;
    for (auto* parent = owner->GetParent(); parent; parent = parent->GetParent()) {
        auto* view = parent->GetComponent<UIElementComponent>();
        if (!view || view->kind != UIElementComponent::Kind::ScrollView)
            continue;
        const auto rect = Resolve(ui, canvas), area = Resolve(*view, canvas);
        if (rect.y < area.y)
            SetScroll(*view, view->scrollY - (area.y - rect.y), canvas);
        else if (rect.y + rect.h > area.y + area.h)
            SetScroll(*view, view->scrollY + (rect.y + rect.h - area.y - area.h), canvas);
    }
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
