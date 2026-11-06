#pragma once
#include "Component.h"
#include "ControllerSettings.h"
#include "Vector3.h"
#include <cstdint>
#include <unordered_map>
class InputManager;
class PlayerCameraRig final : public Component {
  public:
    PlayerCameraSettings settings;
    uint64_t targetId = 0, cameraId = 0, visualId = 0;
    void Remap(const std::unordered_map<uint64_t, uint64_t>& ids);
    void Start() override;
    void OnDisable() override;
    void OnDestroy() override {
        OnDisable();
    }
    bool ReadLook(InputManager& input, float deltaTime, const Vector3* mouseDelta = nullptr,
                  const Vector3* stick = nullptr);
    bool RequestUpdate(InputManager* input, float deltaTime, const Vector3* mouseDelta = nullptr,
                       const Vector3* stick = nullptr);
    void ReleasePointer();
    bool IsViewActive() const;
    float Yaw() const {
        return yaw_;
    }
    void LateStep(float deltaTime);

  private:
    bool Initialize();
    float yaw_ = 0, pitch_ = 0;
    Vector3 follow_{};
    bool updateRequested_ = false;
    bool initialized_ = false, visualWasActive_ = false, ownsView_ = false;
    InputManager* input_ = nullptr;
};
