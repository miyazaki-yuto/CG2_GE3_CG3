#include "UIElementComponent.h"
#include "GameObject.h"
bool UIElementComponent::IsVisible() const {
    if (!visible || !IsEnabled() || GetOwner() == nullptr || GetOwner()->IsPendingDestroy() || !GetOwner()->IsActiveInHierarchy()) { return false; }
    for (auto* parent = GetOwner()->GetParent(); parent != nullptr; parent = parent->GetParent()) {
        const auto* ui = parent->GetComponent<UIElementComponent>();
        if (ui != nullptr && (!ui->visible || !ui->IsEnabled())) { return false; }
    }
    return true;
}
Vector3 UIElementComponent::GetCanvasPosition() const {
    const auto rect = UILayout::Resolve(*this);
    return {rect.x, rect.y, 0};
}
int UIElementComponent::GetCanvasOrder() const {
    int result = order;
    if (GetOwner() != nullptr) {
        for (auto* parent = GetOwner()->GetParent(); parent != nullptr; parent = parent->GetParent()) {
            if (const auto* ui = parent->GetComponent<UIElementComponent>()) { result += ui->order; }
        }
    }
    return result;
}
bool UIElementComponent::Contains(float x, float y, const Vector3& canvas) const {
    return IsVisible() && UILayout::Resolve(*this, canvas).Contains(x, y);
}

UIElementComponent::State UIElementComponent::CaptureState() const {
    return {kind,         position,       size,      color,     textColor, text,
            clickEvent,   fontSize,       value,     maximum,   order,     visible,
            interactable, textAppearance, anchorMin, anchorMax, pivot};
}
void UIElementComponent::RestoreState(const State& state) {
    kind=state.kind;position=state.position;size=state.size;color=state.color;textColor=state.textColor;text=state.text;clickEvent=state.clickEvent;
    fontSize = state.fontSize;
    value = state.value;
    maximum = state.maximum;
    order = state.order;
    visible = state.visible;
    interactable = state.interactable;
    textAppearance = state.appearance;
    anchorMin = state.anchorMin;
    anchorMax = state.anchorMax;
    pivot = state.pivot;
}
