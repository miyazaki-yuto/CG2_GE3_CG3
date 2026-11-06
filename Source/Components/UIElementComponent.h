#pragma once
#include "Component.h"
#include "CommonTypes.h"
#include "UITextAppearance.h"
#include "UILayout.h"
#include <string>

// Screen-space game UI, independent of ImGui. Positions use a 1280 x 720 canvas.
class UIElementComponent final : public Component {
public:
    enum class Kind { Text, Button, Gauge, Panel };
    explicit UIElementComponent(Kind initialKind = Kind::Text) : kind(initialKind) {}
    Kind kind = Kind::Text;
    Vector3 anchorMin{}, anchorMax{}, pivot{};
    Vector3 position{32,32,0};
    Vector3 size{240,48,0};
    Vector4 color{0.12f,0.14f,0.18f,0.95f};
    Vector4 textColor{1,1,1,1};
    std::string text = "Text";
    std::string clickEvent = "Click";
    float fontSize = 24;
    UITextAppearance textAppearance;
    float value = 100;
    float maximum = 100;
    int order = 0;
    bool visible = true;
    bool interactable = true;
    struct State {
        Kind kind;Vector3 position,size;Vector4 color,textColor;std::string text,clickEvent;
        float fontSize, value, maximum;
        int order;
        bool visible, interactable;
        UITextAppearance appearance;
        Vector3 anchorMin{}, anchorMax{}, pivot{};
    };
    State CaptureState() const;
    void RestoreState(const State& state);
    bool IsVisible() const;
    Vector3 GetCanvasPosition() const;
    int GetCanvasOrder() const;
    bool Contains(float x, float y, const Vector3& canvas = {}) const;
};
