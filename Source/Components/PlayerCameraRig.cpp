#include "PlayerCameraRig.h"
#include "GameObject.h"
#include "Scene.h"
#include "CameraComponent.h"
#include "CharacterMotorComponent.h"
#include "InputManager.h"
#include <algorithm>
#include <cmath>
void PlayerCameraRig::Remap(const std::unordered_map<uint64_t, uint64_t>& ids) {
    for (auto* id : {&targetId, &cameraId, &visualId})
        if (ids.contains(*id))
            *id = ids.at(*id);
}
bool PlayerCameraRig::Initialize() {
    if (initialized_)
        return true;
    auto* owner = GetOwner();
    if (!owner || !owner->IsActiveInHierarchy() || !IsEnabled() ||
        !owner->GetScene()->IsRuntimeUpdateEnabled())
        return false;
    auto& scene = *owner->GetScene();
    auto* target = scene.FindGameObject(targetId ? targetId : owner->GetId());
    auto* camera = scene.FindGameObject(cameraId);
    if (!target || !camera || !camera->GetComponent<CameraComponent>())
        return false;
    std::string error;
    if (!settings.Validate(error))
        return false;
    const auto m = target->GetTransform().GetWorldMatrix();
    yaw_ = std::atan2(m.m[2][0], m.m[2][2]);
    const auto cm = camera->GetTransform().GetWorldMatrix();
    Vector3 forward{cm.m[2][0], cm.m[2][1], cm.m[2][2]};
    forward.Normalize();
    if (settings.mode >= 2) {
        yaw_ = std::atan2(forward.x, forward.z);
        pitch_ = (std::clamp)(-std::asin((std::clamp)(forward.y, -1.f, 1.f)), settings.minPitch,
                              settings.maxPitch);
    } else
        pitch_ = 0;
    follow_ = target->GetTransform().GetWorldPosition() + Vector3{0, settings.height, 0};
    ownsView_ = scene.CameraViews().Acquire(scene, owner->GetId(), cameraId);
    if (!ownsView_)
        return false;
    if (settings.mode == 3)
        if (auto* visual = scene.FindGameObject(visualId)) {
            visualWasActive_ = visual->IsActive();
            visual->SetActive(false);
        }
    initialized_ = true;
    return true;
}
void PlayerCameraRig::Start() {
    if (settings.automaticUpdate)
        Initialize();
}
bool PlayerCameraRig::IsViewActive() const {
    return GetOwner() && GetOwner()->IsActiveInHierarchy() && !GetOwner()->IsPendingDestroy() &&
           IsEnabled() && GetOwner()->GetScene()->CameraViews().IsActive(GetOwner()->GetId());
}
void PlayerCameraRig::ReleasePointer() {
    if (input_)
        input_->ReleasePointer(this);
    input_ = nullptr;
}
void PlayerCameraRig::OnDisable() {
    ReleasePointer();
    if (auto* owner = GetOwner()) {
        auto& scene = *owner->GetScene();
        if (initialized_ && settings.mode == 3)
            if (auto* visual = scene.FindGameObject(visualId))
                visual->SetActive(visualWasActive_);
        if (ownsView_)
            scene.CameraViews().Release(scene, owner->GetId());
    }
    updateRequested_ = false;
    initialized_ = ownsView_ = false;
}
bool PlayerCameraRig::ReadLook(InputManager& input, float dt, const Vector3* mouseDelta,
                               const Vector3* stickInput) {
    if (!Initialize() || !IsViewActive()) {
        ReleasePointer();
        return false;
    }
    if (settings.mode < 2)
        return true;
    if (input.IsKeyTriggered(VK_ESCAPE))
        ReleasePointer();
    if (!settings.lockPointer)
        ReleasePointer();
    bool captured = false;
    if (settings.lockPointer && !input.IsPointerCapturedBy(this) &&
        input.IsMouseTriggered(MouseButton::Left) && !input.IsKeyPressed(VK_ESCAPE))
        if (input.CapturePointer(this)) {
            input_ = &input;
            captured = true;
        }
    const bool mouse = settings.lockPointer ? input.IsPointerCapturedBy(this)
                                            : input.IsPointerInGameArea() &&
                                                  input.IsMousePressed(MouseButton::Right);
    const auto raw = input.GetMouseDelta();
    const auto rawStick = input.GetRightStick();
    const Vector3 delta =
        mouse && !captured
            ? (mouseDelta ? *mouseDelta
                          : Vector3{static_cast<float>(raw.x), static_cast<float>(raw.y), 0})
            : Vector3{};
    const Vector3 stick = stickInput ? *stickInput : Vector3{rawStick.x, rawStick.y, 0};
    yaw_ = std::remainder(yaw_ + static_cast<float>(delta.x) * settings.sensitivity +
                              stick.x * settings.stickSpeed * dt,
                          6.283185307f);
    pitch_ = (std::clamp)(pitch_ + (static_cast<float>(delta.y) * settings.sensitivity -
                                    stick.y * settings.stickSpeed * dt) *
                                       (settings.invertY ? -1.f : 1.f),
                          settings.minPitch, settings.maxPitch);
    return settings.mode != 3 || mouse || input.IsGamepadConnected();
}
bool PlayerCameraRig::RequestUpdate(InputManager* input, float dt, const Vector3* mouseDelta,
                                    const Vector3* stick) {
    if (!std::isfinite(dt) || dt < 0)
        return false;
    updateRequested_ = true;
    if (input)
        return ReadLook(*input, dt, mouseDelta, stick);
    return Initialize() && IsViewActive() && settings.mode != 3;
}
void PlayerCameraRig::LateStep(float dt) {
    if(auto* motor=GetOwner()?GetOwner()->GetComponent<CharacterMotorComponent>():nullptr;motor&&motor->graphDriven)return;
    const bool requested = updateRequested_;
    updateRequested_ = false;
    if (!settings.automaticUpdate && !requested) {
        OnDisable();
        return;
    }
    if (!Initialize() || !IsViewActive()) {
        ReleasePointer();
        return;
    }
    auto& scene = *GetOwner()->GetScene();
    auto* target = scene.FindGameObject(targetId ? targetId : GetOwner()->GetId());
    auto* object = scene.FindGameObject(cameraId);
    auto* camera = object ? object->GetComponent<CameraComponent>() : nullptr;
    if (!target || !camera || !camera->IsEnabled() || !target->IsActiveInHierarchy()) {
        ReleasePointer();
        return;
    }
    std::string error;
    if (!settings.Validate(error))
        return;
    Vector3 desired = target->GetTransform().GetWorldPosition() + Vector3{0, settings.height, 0};
    if (auto* motor = target->GetComponent<CharacterMotorComponent>())
        desired = desired + motor->GetState().velocity * settings.lookAhead;
    if (settings.mode < 2) {
        const auto d = desired - follow_;
        desired.x =
            follow_.x +
            (std::abs(d.x) > settings.deadZoneX ? d.x - std::copysign(settings.deadZoneX, d.x) : 0);
        desired.y =
            follow_.y +
            (std::abs(d.y) > settings.deadZoneY ? d.y - std::copysign(settings.deadZoneY, d.y) : 0);
    }
    if (settings.boundsEnabled) {
        desired.x = (std::clamp)(desired.x, settings.minX, settings.maxX);
        desired.y = (std::clamp)(desired.y, settings.minY, settings.maxY);
        desired.z = (std::clamp)(desired.z, settings.minZ, settings.maxZ);
    }
    const float alpha =
        settings.sharpness == 0 ? 1 : 1 - std::exp(-settings.sharpness * (std::max)(dt, 0.f));
    follow_ = follow_ + (desired - follow_) * alpha;
    if (settings.boundsEnabled) {
        follow_.x = (std::clamp)(follow_.x, settings.minX, settings.maxX);
        follow_.y = (std::clamp)(follow_.y, settings.minY, settings.maxY);
        follow_.z = (std::clamp)(follow_.z, settings.minZ, settings.maxZ);
    }
    const Vector3 forward{std::sin(yaw_) * std::cos(pitch_), -std::sin(pitch_),
                          std::cos(yaw_) * std::cos(pitch_)};
    const Vector3 right{std::cos(yaw_), 0, -std::sin(yaw_)};
    Vector3 position =
        settings.mode == 3
            ? target->GetTransform().GetWorldPosition() + Vector3{0, settings.eyeHeight, 0}
        : settings.mode < 2 ? follow_ + Vector3{0, 0, -settings.distance}
                            : follow_ - forward * settings.distance + right * settings.shoulder;
    if (settings.mode == 2 && settings.avoidObstacles) {
        auto direction = position - follow_;
        const float distance = direction.Length();
        if (distance > .001f) {
            direction = direction * (1 / distance);
            float nearest = distance;
            const Vector3 up{0, 1, 0};
            for (const auto offset :
                 {Vector3{}, right * settings.collisionRadius, right * (-settings.collisionRadius),
                  up * settings.collisionRadius, up * (-settings.collisionRadius)}) {
                Scene::RaycastHit hit;
                if (scene.Raycast(follow_ + offset, direction, distance, hit, 0xFFFFFFFFu, false,
                                  target->GetId()))
                    nearest = (std::min)(nearest, (std::max)(.05f, hit.distance - .1f));
            }
            position = follow_ + direction * nearest;
        }
    }
    const auto scale = object->GetTransform().GetLocalScale();
    object->GetTransform().SetWorldMatrix(MakeAffineMatrix(
        {1, 1, 1}, settings.mode < 2 ? Vector3{} : Vector3{pitch_, yaw_, 0}, position));
    object->GetTransform().SetLocalScale(scale);
    camera->SetInputEnabled(false);
    camera->SetProjectionSettings(settings.mode < 2, settings.mode < 2 ? .55f : settings.fov, .03f,
                                  1000);
    // Projection stores the orbit distance; use the current pose immediately for this frame.
    camera->SetCameraState(settings.mode == 3 ? position + forward : follow_, -yaw_,
                           settings.mode < 2 ? 0 : pitch_,
                           settings.mode == 3 ? 1 : settings.distance, settings.mode < 2,
                           settings.mode < 2 ? .55f : settings.fov, .03f, 1000);
    camera->CaptureOwnerTransform();
}
