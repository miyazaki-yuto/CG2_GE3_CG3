#include "UIElementComponent.h"
#include "GameObject.h"
#include <algorithm>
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
    UILayout::Rect clip;
    if (UILayout::ClipRect(*this, clip, canvas) && !clip.Contains(x, y)) { return false; }
    return IsVisible() && UILayout::Resolve(*this, canvas).Contains(x, y);
}

namespace {
Vector4 Lerp(const Vector4& a, const Vector4& b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
}
} // namespace

void UIElementComponent::AdvanceShown(int buttonState, float deltaTime) {
    const float limit = maximum > 0 ? maximum : 1.0f;
    const float target = std::clamp(value, 0.0f, limit);
    const auto& wanted = style.button.states[static_cast<size_t>(std::clamp(buttonState, 0, UIButtonStyle::StateCount - 1))];
    if (!shown_.started) {
        shown_.started = true;
        shown_.state = buttonState;
        shown_.from = shown_.button = wanted;
        shown_.gaugeValue = shown_.trailValue = shown_.lastValue = target;
        return;
    }
    if (buttonState != shown_.state) {
        shown_.from = shown_.button;
        shown_.state = buttonState;
        shown_.elapsed = 0;
    }
    shown_.elapsed += deltaTime;
    const float t = style.button.transition > 0 ? (std::min)(1.0f, shown_.elapsed / style.button.transition) : 1.0f;
    shown_.button.tint = Lerp(shown_.from.tint, wanted.tint, t);
    shown_.button.textTint = Lerp(shown_.from.textTint, wanted.textTint, t);
    shown_.button.scale = shown_.from.scale + (wanted.scale - shown_.from.scale) * t;
    shown_.button.imageGuid = wanted.imageGuid;

    const auto& gauge = style.gauge;
    if (gauge.smoothSpeed > 0) {
        const float step = gauge.smoothSpeed * limit * deltaTime;
        shown_.gaugeValue = shown_.gaugeValue < target ? (std::min)(target, shown_.gaugeValue + step)
                                                       : (std::max)(target, shown_.gaugeValue - step);
    } else {
        shown_.gaugeValue = target;
    }
    if (target < shown_.lastValue) { shown_.trailWait = gauge.trailDelay; }
    shown_.lastValue = target;
    if (target >= shown_.trailValue) {
        shown_.trailValue = target;
    } else if (shown_.trailWait > 0) {
        shown_.trailWait -= deltaTime;
    } else {
        shown_.trailValue = (std::max)(target, shown_.trailValue - gauge.trailSpeed * limit * deltaTime);
    }
}

UIButtonState UIElementComponent::ShownButton() const {
    if (previewState >= 0 && previewState < UIButtonStyle::StateCount) {
        return style.button.states[static_cast<size_t>(previewState)];
    }
    if (shown_.started) { return shown_.button; }
    return style.button.states[interactable ? UIButtonStyle::Normal : UIButtonStyle::Disabled];
}
float UIElementComponent::ShownGaugeValue() const {
    return shown_.started ? shown_.gaugeValue : std::clamp(value, 0.0f, maximum > 0 ? maximum : 1.0f);
}
float UIElementComponent::ShownTrailValue() const {
    return shown_.started ? shown_.trailValue : ShownGaugeValue();
}
void UIElementComponent::SnapGauge() {
    const float target = std::clamp(value, 0.0f, maximum > 0 ? maximum : 1.0f);
    shown_.gaugeValue = shown_.trailValue = shown_.lastValue = target;
    shown_.trailWait = 0;
}

UIElementComponent::State UIElementComponent::CaptureState() const {
    return {kind,         position,       size,      color,     textColor, text,
            clickEvent,   fontSize,       value,     maximum,   order,     visible,
            interactable, textAppearance, anchorMin, anchorMax, pivot,  contentHeight, style};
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
    contentHeight = state.contentHeight;
    style = state.style;
    anchorMin = state.anchorMin;
    anchorMax = state.anchorMax;
    pivot = state.pivot;
}
