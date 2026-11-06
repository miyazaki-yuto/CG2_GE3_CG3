#include "VisualScriptControlNodes.h"
#include "CameraComponent.h"
#include "CharacterMotorComponent.h"
#include "GameObject.h"
#include "InputManager.h"
#include "PlayerCameraRig.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "VisualScriptRuntime.h"
#include <algorithm>
#include <cmath>
namespace {

VisualScriptRuntime::Value MakeBoolean(bool value) {
  VisualScriptRuntime::Value result{};
  result.type = VisualScriptValueType::Boolean;
  result.boolean = value;
  return result;
}

VisualScriptRuntime::Value MakeFloat(float value) {
  VisualScriptRuntime::Value result{};
  result.type = VisualScriptValueType::Float;
  result.number = value;
  return result;
}

VisualScriptRuntime::Value MakeVector(const Vector3 &value) {
  VisualScriptRuntime::Value result{};
  result.type = VisualScriptValueType::Vector3;
  result.vector = value;
  return result;
}

VisualScriptRuntime::Value MakeGameObject(GameObject *value) {
  VisualScriptRuntime::Value result{};
  result.type = VisualScriptValueType::GameObject;
  result.gameObject = value;
  result.objectId = value != nullptr ? value->GetId() : 0;
  return result;
}

} // namespace
namespace ControlNodes {
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
bool IsNode(N t) {
  return t >= N::EventInputUpdate && t <= N::PublishBodyState;
}
const char *Name(N t) {
  switch (t) {
  case N::GetWorldPosition:
    return "GetWorldPosition";
  case N::DotVector3:
    return "DotVector3";
  case N::ReadBodyAcceleration:
    return "ReadBodyAcceleration";
  case N::ReadBodyImpulse:
    return "ReadBodyImpulse";
  case N::ResolveControllerReference:
    return "ResolveControllerReference";
  case N::SetWorldRotation:
    return "SetWorldRotation";
  case N::ObjectForward:
    return "ObjectForward";
  case N::Atan2Float:
    return "Atan2Float";
  case N::AsinFloat:
    return "AsinFloat";

  case N::EventInputUpdate:
    return "EventInputUpdate";
  case N::EventBeforePhysics:
    return "EventBeforePhysics";
  case N::EventAfterPhysics:
    return "EventAfterPhysics";
  case N::EventCameraUpdate:
    return "EventCameraUpdate";
  case N::BooleanNot:
    return "BooleanNot";
  case N::BooleanOr:
    return "BooleanOr";
  case N::VectorComponents:
    return "VectorComponents";
  case N::VectorLength:
    return "VectorLength";
  case N::MinimumFloat:
    return "MinimumFloat";
  case N::MaximumFloat:
    return "MaximumFloat";
  case N::AbsoluteFloat:
    return "AbsoluteFloat";
  case N::SinFloat:
    return "SinFloat";
  case N::CosFloat:
    return "CosFloat";
  case N::ExponentialFloat:
    return "ExponentialFloat";
  case N::ApproachFloat:
    return "ApproachFloat";
  case N::SelectFloat:
    return "SelectFloat";
  case N::SelectVector:
    return "SelectVector";
  case N::ResolvePlayerCamera:
    return "ResolvePlayerCamera";
  case N::ResolvePlayerVisual:
    return "ResolvePlayerVisual";
  case N::PointerCaptured:
    return "PointerCaptured";
  case N::ViewIsActive:
    return "ViewIsActive";
  case N::SetPointerCapture:
    return "SetPointerCapture";
  case N::AcquireCameraView:
    return "AcquireCameraView";
  case N::ApplyCameraPose:
    return "ApplyCameraPose";
  case N::CommitBodyVelocity:
    return "CommitBodyVelocity";
  case N::PublishBodyState:
    return "PublishBodyState";
  default:
    return "Unknown";
  }
}
const std::vector<VisualScriptPinDefinition> &Inputs(N t) {
  switch (t) {
  case N::GetWorldPosition: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"対象", T::GameObject}};
    return p;
  }
  case N::DotVector3: {
    static const std::vector<VisualScriptPinDefinition> p{{"A", T::Vector3},
                                                          {"B", T::Vector3}};
    return p;
  }
  case N::ReadBodyAcceleration: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::ReadBodyImpulse: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::ResolveControllerReference: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::SetWorldRotation: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"実行", T::Execution}, {"対象", T::GameObject}, {"回転", T::Vector3}};
    return p;
  }
  case N::ObjectForward: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"対象", T::GameObject}};
    return p;
  }
  case N::Atan2Float: {
    static const std::vector<VisualScriptPinDefinition> p{{"Y", T::Float},
                                                          {"X", T::Float}};
    return p;
  }
  case N::AsinFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }

  case N::EventInputUpdate: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::EventBeforePhysics: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::EventAfterPhysics: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::EventCameraUpdate: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::BooleanNot: {
    static const std::vector<VisualScriptPinDefinition> p{{"条件", T::Boolean}};
    return p;
  }
  case N::BooleanOr: {
    static const std::vector<VisualScriptPinDefinition> p{{"A", T::Boolean},
                                                          {"B", T::Boolean}};
    return p;
  }
  case N::VectorComponents: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"ベクトル", T::Vector3}};
    return p;
  }
  case N::VectorLength: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"ベクトル", T::Vector3}};
    return p;
  }
  case N::MinimumFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"A", T::Float},
                                                          {"B", T::Float}};
    return p;
  }
  case N::MaximumFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"A", T::Float},
                                                          {"B", T::Float}};
    return p;
  }
  case N::AbsoluteFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::SinFloat: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"ラジアン", T::Float}};
    return p;
  }
  case N::CosFloat: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"ラジアン", T::Float}};
    return p;
  }
  case N::ExponentialFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::ApproachFloat: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"現在", T::Float}, {"目標", T::Float}, {"最大変化量", T::Float}};
    return p;
  }
  case N::SelectFloat: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"条件", T::Boolean}, {"成立", T::Float}, {"不成立", T::Float}};
    return p;
  }
  case N::SelectVector: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"条件", T::Boolean}, {"成立", T::Vector3}, {"不成立", T::Vector3}};
    return p;
  }
  case N::ResolvePlayerCamera: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::ResolvePlayerVisual: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::PointerCaptured: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::ViewIsActive: {
    static const std::vector<VisualScriptPinDefinition> p{};
    return p;
  }
  case N::SetPointerCapture: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"実行", T::Execution}, {"捕捉する", T::Boolean}};
    return p;
  }
  case N::AcquireCameraView: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"実行", T::Execution}, {"カメラ", T::GameObject}};
    return p;
  }
  case N::ApplyCameraPose: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"実行", T::Execution},   {"カメラ", T::GameObject},
        {"注視点", T::Vector3},   {"左右角", T::Float},
        {"上下角", T::Float},     {"距離", T::Float},
        {"平行投影", T::Boolean}, {"視野角", T::Float}};
    return p;
  }
  case N::CommitBodyVelocity: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"実行", T::Execution}, {"速度", T::Vector3}};
    return p;
  }
  case N::PublishBodyState: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"実行", T::Execution},       {"ダッシュ中", T::Boolean},
        {"スプリント中", T::Boolean}, {"速度", T::Float},
        {"待ち時間", T::Float},       {"移動中", T::Boolean}};
    return p;
  }
  default: {
    static const std::vector<VisualScriptPinDefinition> p;
    return p;
  }
  }
}
const std::vector<VisualScriptPinDefinition> &Outputs(N t) {
  switch (t) {
  case N::GetWorldPosition: {
    static const std::vector<VisualScriptPinDefinition> p{{"位置", T::Vector3}};
    return p;
  }
  case N::DotVector3: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::ReadBodyAcceleration: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"加速度", T::Vector3}};
    return p;
  }
  case N::ReadBodyImpulse: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"速度変化", T::Vector3}};
    return p;
  }
  case N::ResolveControllerReference: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"対象", T::GameObject}};
    return p;
  }
  case N::SetWorldRotation: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  case N::ObjectForward: {
    static const std::vector<VisualScriptPinDefinition> p{{"方向", T::Vector3}};
    return p;
  }
  case N::Atan2Float: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"ラジアン", T::Float}};
    return p;
  }
  case N::AsinFloat: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"ラジアン", T::Float}};
    return p;
  }

  case N::EventInputUpdate: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  case N::EventBeforePhysics: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  case N::EventAfterPhysics: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  case N::EventCameraUpdate: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  case N::BooleanNot: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Boolean}};
    return p;
  }
  case N::BooleanOr: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Boolean}};
    return p;
  }
  case N::VectorComponents: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"X", T::Float}, {"Y", T::Float}, {"Z", T::Float}};
    return p;
  }
  case N::VectorLength: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::MinimumFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::MaximumFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::AbsoluteFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::SinFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::CosFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::ExponentialFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::ApproachFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::SelectFloat: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Float}};
    return p;
  }
  case N::SelectVector: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Vector3}};
    return p;
  }
  case N::ResolvePlayerCamera: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"対象", T::GameObject}};
    return p;
  }
  case N::ResolvePlayerVisual: {
    static const std::vector<VisualScriptPinDefinition> p{
        {"対象", T::GameObject}};
    return p;
  }
  case N::PointerCaptured: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Boolean}};
    return p;
  }
  case N::ViewIsActive: {
    static const std::vector<VisualScriptPinDefinition> p{{"値", T::Boolean}};
    return p;
  }
  case N::SetPointerCapture: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  case N::AcquireCameraView: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  case N::ApplyCameraPose: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  case N::CommitBodyVelocity: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  case N::PublishBodyState: {
    static const std::vector<VisualScriptPinDefinition> p{{"次", T::Execution}};
    return p;
  }
  default: {
    static const std::vector<VisualScriptPinDefinition> p;
    return p;
  }
  }
}
} // namespace ControlNodes

bool VisualScriptRuntime::EvaluateControl(const VisualScriptGraph &graph,
                                          const VisualScriptNode &node,
                                          int outputPinIndex, GameObject &owner,
                                          InputManager *inputManager,
                                          float deltaTime, int &budget,
                                          int depth, Value &result,
                                          std::string &error) {
  using N = VisualScriptNodeType;
  bool valid = true;
  const auto read = [&](int index, Value fallback) {
    Value v;
    if (!ReadInput(graph, node, index, fallback, owner, inputManager, deltaTime,
                   budget, depth, v, error))
      valid = false;
    return v;
  };
  const auto f = [&](int i) {
    return read(i, MakeFloat(node.floatValue)).number;
  };
  const auto b = [&](int i) {
    return read(i, MakeBoolean(node.boolValue)).boolean;
  };
  const auto v = [&](int i) {
    return read(i, MakeVector(node.vectorValue)).vector;
  };
  switch (node.type) {
  case N::ResolveControllerReference: {
    auto *m = owner.GetComponent<CharacterMotorComponent>();
    auto *target = m && m->referenceId
                       ? owner.GetScene()->FindGameObject(m->referenceId)
                       : &owner;
    result = MakeGameObject(target);
    break;
  }
  case N::DotVector3: {
    const auto a = v(0), c = v(1);
    result = MakeFloat(Vector3::Dot(a, c));
    break;
  }
  case N::ReadBodyAcceleration:
  case N::ReadBodyImpulse: {
    auto *body = owner.GetComponent<RigidbodyComponent>();
    if (!body) {
      error = "Rigidbodyがありません。";
      return false;
    }
    result = MakeVector(node.type == N::ReadBodyAcceleration
                            ? body->GetPendingAcceleration()
                            : body->GetGraphImpulse());
    break;
  }
  case N::GetWorldPosition: {
    auto target = read(0, MakeGameObject(&owner));
    if (!target.gameObject) {
      error = "位置を取得する対象がありません。";
      return false;
    }
    result = MakeVector(target.gameObject->GetTransform().GetWorldPosition());
    break;
  }
  case N::ObjectForward: {
    auto target = read(0, MakeGameObject(&owner));
    if (!target.gameObject) {
      error = "前方向の対象がありません。";
      return false;
    }
    const auto m = target.gameObject->GetTransform().GetWorldMatrix();
    Vector3 forward{m.m[2][0], m.m[2][1], m.m[2][2]};
    forward.Normalize();
    result = MakeVector(forward);
    break;
  }
  case N::Atan2Float: {
    const auto y = f(0), x = f(1);
    result = MakeFloat(std::atan2(y, x));
    break;
  }
  case N::AsinFloat:
    result = MakeFloat(std::asin(std::clamp(f(0), -1.f, 1.f)));
    break;
  case N::BooleanNot:
    result = MakeBoolean(!b(0));
    break;
  case N::BooleanOr: {
    const bool a = b(0), other = b(1);
    result = MakeBoolean(a || other);
    break;
  }
  case N::VectorComponents: {
    auto a = v(0);
    result = MakeFloat(outputPinIndex == 0   ? a.x
                       : outputPinIndex == 1 ? a.y
                                             : a.z);
    break;
  }
  case N::VectorLength:
    result = MakeFloat(v(0).Length());
    break;
  case N::MinimumFloat: {
    const auto a = f(0), c = f(1);
    result = MakeFloat((std::min)(a, c));
    break;
  }
  case N::MaximumFloat: {
    const auto a = f(0), c = f(1);
    result = MakeFloat((std::max)(a, c));
    break;
  }
  case N::AbsoluteFloat:
    result = MakeFloat(std::abs(f(0)));
    break;
  case N::SinFloat:
    result = MakeFloat(std::sin(f(0)));
    break;
  case N::CosFloat:
    result = MakeFloat(std::cos(f(0)));
    break;
  case N::ExponentialFloat:
    result = MakeFloat(std::exp(f(0)));
    break;
  case N::ApproachFloat: {
    const float a = f(0), c = f(1), d = (std::max)(0.f, f(2));
    result = MakeFloat(a + std::clamp(c - a, -d, d));
    break;
  }
  case N::SelectFloat: {
    const bool choose = b(0);
    result = read(choose ? 1 : 2, MakeFloat(node.floatValue));
    break;
  }
  case N::SelectVector: {
    const bool choose = b(0);
    result = read(choose ? 1 : 2, MakeVector(node.vectorValue));
    break;
  }
  case N::ResolvePlayerCamera:
  case N::ResolvePlayerVisual: {
    auto *rig = owner.GetComponent<PlayerCameraRig>();
    const auto id = rig ? (node.type == N::ResolvePlayerCamera ? rig->cameraId
                                                               : rig->visualId)
                        : 0;
    result = MakeGameObject(id && owner.GetScene()
                                ? owner.GetScene()->FindGameObject(id)
                                : nullptr);
    break;
  }
  case N::PointerCaptured:
    result =
        MakeBoolean(inputManager && inputManager->IsPointerCapturedBy(this));
    break;
  case N::ViewIsActive:
    result =
        MakeBoolean(owner.GetScene() &&
                    owner.GetScene()->CameraViews().IsActive(owner.GetId()));
    break;
  default:
    error = "このノードに値出力はありません。";
    return false;
  }
  if (result.type == VisualScriptValueType::Float &&
      !std::isfinite(result.number)) {
    error = "計算結果が有限値ではありません。";
    return false;
  }
  return valid;
}
bool VisualScriptRuntime::ExecuteControl(const VisualScriptGraph &graph,
                                         const VisualScriptNode &node,
                                         GameObject &owner,
                                         InputManager *inputManager,
                                         float deltaTime, int &budget,
                                         std::string &error) {
  using N = VisualScriptNodeType;
  bool valid = true;
  const auto read = [&](int i, Value fallback) {
    Value v;
    if (!ReadInput(graph, node, i, fallback, owner, inputManager, deltaTime,
                   budget, 0, v, error))
      valid = false;
    return v;
  };
  const auto f = [&](int i) {
    return read(i, MakeFloat(node.floatValue)).number;
  };
  const auto b = [&](int i) {
    return read(i, MakeBoolean(node.boolValue)).boolean;
  };
  const auto v = [&](int i) {
    return read(i, MakeVector(node.vectorValue)).vector;
  };
  if (node.type == N::SetWorldRotation) {
    auto target = read(1, MakeGameObject(&owner));
    const auto rotation = v(2);
    if (!valid)
      return false;
    if (!target.gameObject) {
      error = "回転を設定する対象がありません。";
      return false;
    }
    auto &transform = target.gameObject->GetTransform();
    const auto scale = transform.GetLocalScale();
    transform.SetWorldMatrix(
        MakeAffineMatrix({1, 1, 1}, rotation, transform.GetWorldPosition()));
    transform.SetLocalScale(scale);
  } else if (node.type == N::SetPointerCapture) {
    bool capture = b(1);
    if (!valid)
      return false;
    if (inputManager) {
      if (capture) {
        if (owner.GetScene()->CameraViews().IsActive(owner.GetId()))
          inputManager->CapturePointer(this);
      } else
        inputManager->ReleasePointer(this);
    }
  } else if (node.type == N::AcquireCameraView) {
    auto target = read(1, MakeGameObject(nullptr));
    if (!valid)
      return false;
    if (!target.gameObject ||
        !target.gameObject->GetComponent<CameraComponent>()) {
      error = "カメラが指定されていません。";
      return false;
    }
    if (!owner.GetScene()->CameraViews().Acquire(
            *owner.GetScene(), owner.GetId(), target.gameObject->GetId())) {
      error = "カメラを取得できません。";
      return false;
    }
    ownsControlCamera_ = true;
  } else if (node.type == N::ApplyCameraPose) {
    auto target = read(1, MakeGameObject(nullptr));
    const auto position = v(2);
    const auto yaw = f(3), pitch = f(4), distance = f(5);
    const bool ortho = b(6);
    const auto fov = f(7);
    if (!valid)
      return false;
    auto *camera = target.gameObject
                       ? target.gameObject->GetComponent<CameraComponent>()
                       : nullptr;
    if (!camera) {
      error = "視点を設定するカメラがありません。";
      return false;
    }
    if (!std::isfinite(yaw) || !std::isfinite(pitch) ||
        !std::isfinite(distance) || !std::isfinite(fov) ||
        !std::isfinite(position.x) || !std::isfinite(position.y) ||
        !std::isfinite(position.z)) {
      error = "カメラの値が不正です。";
      return false;
    }
    camera->SetInputEnabled(false);
    camera->SetScriptCameraState(position, yaw, pitch, distance, ortho, fov);
  } else if (node.type == N::CommitBodyVelocity) {
    const auto velocity = v(1);
    if (!valid)
      return false;
    auto *motor = owner.GetComponent<CharacterMotorComponent>();
    auto *body = owner.GetComponent<RigidbodyComponent>();
    if (!motor || !motor->graphDriven || !body || !body->IsEnabled() ||
        body->GetBodyType() != RigidbodyComponent::BodyType::Dynamic) {
      error = "ノード制御モードの共通移動とRigidbodyが必要です。";
      return false;
    }
    if (!std::isfinite(velocity.x) || !std::isfinite(velocity.y) ||
        !std::isfinite(velocity.z)) {
      error = "速度が有限値ではありません。";
      return false;
    }
    if (!owner.GetScene()->IsBeforePhysicsPhase() ||
        !body->ClaimGraphCommit(
            owner.GetScene()->GetGameSession()->GetRuntimeFrame())) {
      error = "速度の確定は物理更新前に、1個体につき1フレーム1回だけ行ってくだ"
              "さい。";
      return false;
    }
    body->SetUseGravity(false);
    body->ConsumeGraphForces();
    body->SetVelocity(velocity);
  } else if (node.type == N::PublishBodyState) {
    const bool dash = b(1), sprint = b(2);
    const auto speed = f(3), cooldown = f(4);
    const bool moving = b(5);
    if (!valid)
      return false;
    auto *motor = owner.GetComponent<CharacterMotorComponent>();
    if (!motor || !motor->graphDriven) {
      error = "ノード制御モードの共通移動が必要です。";
      return false;
    }
    motor->PublishGraphState(dash, sprint, speed, cooldown, moving);
  } else {
    error = "このノードに実行入力はありません。";
    return false;
  }
  return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime,
                       budget, error);
}
void VisualScriptRuntime::ReleaseControlResources(GameObject *owner,
                                                  InputManager *input) {
  if (input)
    input->ReleasePointer(this);
  if (ownsControlCamera_ && owner && owner->GetScene())
    owner->GetScene()->CameraViews().Release(*owner->GetScene(),
                                             owner->GetId());
  ownsControlCamera_ = false;
}
void VisualScriptRuntime::ReleaseControlPointer(InputManager *input) {
  if (input)
    input->ReleasePointer(this);
}
