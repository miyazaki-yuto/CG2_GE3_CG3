#pragma once
#include "ControllerSettings.h"
#include <functional>
#include <cstdint>
class Scene;
namespace ControllerSettingsUI {
using Visible = std::function<bool(const char*)>;
using Record = std::function<void(bool, const char*)>;
void Motor(CharacterMotorSettings& settings, const char* category = nullptr,
           const Record& record = {},bool showPlane=true,const Visible& visible={});
void Camera(PlayerCameraSettings& settings, const Record& record = {},bool showMode=true,const Visible& visible={});
void Object(Scene& scene, const char* label, uint64_t& id, const Record& record = {});
} // namespace ControllerSettingsUI
