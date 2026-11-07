#pragma once
#include "Component.h"
#include "CommonTypes.h"
#include "UITextAppearance.h"
#include "UILayout.h"
#include "UIStyle.h"
#include <string>

// Screen-space game UI, independent of ImGui. Positions use a 1280 x 720 canvas.
class UIElementComponent final : public Component {
public:
    // A ScrollView clips its children and moves them with the wheel or pad focus.
    enum class Kind { Text, Button, Gauge, Panel, ScrollView, Image };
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
    float contentHeight = 0; // ScrollView only. 0 fits the children automatically.
    float scrollY = 0;       // ScrollView only. Changes during play and is not saved in the scene.
    UIStyle style;
    int visibleCharacters = -1; // For a typewriter effect. Below 0 shows everything. Not saved.
    int previewState = -1;      // UI Editor only: shows a button state without playing. Not saved.

    // What is on screen during play, moving toward the settings above.
    struct Shown {
        bool started = false;
        int state = UIButtonStyle::Normal;
        UIButtonState from, button;
        float elapsed = 0;
        float gaugeValue = 0, trailValue = 0, trailWait = 0, lastValue = 0;
    };
    // One frame of play. Stays correct when the game is paused because it uses real time.
    void AdvanceShown(int buttonState, float deltaTime);
    UIButtonState ShownButton() const;
    float ShownGaugeValue() const;
    float ShownTrailValue() const;
    void SnapGauge();
    const Shown& GetShown() const { return shown_; }
    struct State {
        Kind kind;Vector3 position,size;Vector4 color,textColor;std::string text,clickEvent;
        float fontSize, value, maximum;
        int order;
        bool visible, interactable;
        UITextAppearance appearance;
        Vector3 anchorMin{}, anchorMax{}, pivot{};
        float contentHeight = 0;
        UIStyle style;
    };
    State CaptureState() const;
    void RestoreState(const State& state);
    bool IsVisible() const;
    Vector3 GetCanvasPosition() const;
    int GetCanvasOrder() const;
    bool Contains(float x, float y, const Vector3& canvas = {}) const;
private:
    Shown shown_;
};
