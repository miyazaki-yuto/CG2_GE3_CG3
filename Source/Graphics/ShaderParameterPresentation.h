#pragma once
#include "VisualScriptJson.h"
#include <array>
#include <string>

// Presentation only. It never changes runtime arithmetic or shader buffer layout.
struct ShaderParameterPresentation {
    enum class Control {
        Automatic,
        Drag,
        Slider,
        Toggle
    };
    bool exposed = true, range = false, showWhen = true, defaultsCaptured = false;
    std::string displayName, description, category, conditionId;
    float minimum = 0, maximum = 1, step = .01f;
    Control control = Control::Automatic;
    std::array<float, 4> defaultValue{1, 1, 1, 1};
    std::string defaultTexture;
    bool defaultSrgb = true;
    bool operator==(const ShaderParameterPresentation&) const = default;
};
namespace ShaderParameterUI {
bool Validate(const ShaderParameterPresentation& info, std::string& error);
VisualScriptJson::JsonValue Serialize(const ShaderParameterPresentation& info);
bool Read(const VisualScriptJson::JsonValue* json, ShaderParameterPresentation& info,
          std::string& error);
} // namespace ShaderParameterUI
