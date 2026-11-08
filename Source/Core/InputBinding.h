#pragma once
#include <optional>
#include <vector>
// Shared saved input descriptions; independent of devices and editor UI.
enum class InputActionSource {
    Key,
    MouseButton,
    GamepadButton,
    LeftStickX,
    LeftStickY,
    RightStickX,
    RightStickY,
    LeftTrigger,
    RightTrigger,
    MouseDeltaX,
    MouseDeltaY,
    MouseWheel
};
struct InputActionBinding {
    InputActionSource source = InputActionSource::Key;
    int code = 0;
    float scale = 1.0f;
    bool operator==(const InputActionBinding&) const = default;
};
using InputBindingOverride = std::optional<std::vector<InputActionBinding>>;
