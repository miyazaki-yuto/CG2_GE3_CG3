#include "GameScene.h"

#include "ExplosionActions.h"
#include "CharacterMotorComponent.h"
#include "DebugCamera.h"
#include "FrameProfiler.h"
#include "GameObject.h"
#include "GameSession.h"
#include "Graphics.h"
#include "InputManager.h"
#include "PlayerCameraRig.h"
#include "Scene.h"
#include "SceneManager.h"

namespace {
constexpr float kTriangleRotateSpeed = 0.6f; // 1秒あたりの回転量（ラジアン）
constexpr float kAimDistance = 500.0f;       // 画面の中心から狙う最大距離
} // namespace

void GameScene::Update(SceneManager& /*manager*/, SceneContext& context) {
    // ゲーム固有処理もPlay中だけ実行する。
    // Edit中はHierarchyやInspectorでSceneを編集しても、座標やゲーム状態が進まない。
    if (context.world.ShouldBeginRuntimeFrame()) {
        RotateSampleTriangles(context);
        UpdateShooting(context);
    }
    // Componentと将来のVisual ScriptノードはPlay Sceneだけを更新する。
    CG2_PROFILE("frame: scene update");
    context.world.Update(context.deltaTime);
}

void GameScene::RotateSampleTriangles(SceneContext& context) {
    if (GameObject* triangle = context.world.FindGameObject(context.sampleIds.triangles[0]);
        triangle != nullptr && triangle->GetName() == "Triangle 1") {
        triangle->GetTransform().GetLocalTransform().rotate.y -= kTriangleRotateSpeed * context.simulationDelta;
    }
    if (GameObject* triangle = context.world.FindGameObject(context.sampleIds.triangles[1]);
        triangle != nullptr && triangle->GetName() == "Triangle 2") {
        triangle->GetTransform().GetLocalTransform().rotate.x -= kTriangleRotateSpeed * context.simulationDelta;
    }
}

bool GameScene::CanShoot(SceneContext& context) const {
    if (context.world.GetGameSession() != nullptr && context.world.GetGameSession()->IsGamePaused()) {
        return false;
    }
    for (const auto& object : context.world.GetGameObjects()) {
        const auto* rig = object->GetComponent<PlayerCameraRig>();
        if (rig != nullptr && rig->IsEnabled() && object->IsActiveInHierarchy() && rig->settings.mode >= 2 &&
            rig->settings.lockPointer && !context.input->IsPointerCapturedBy(rig)) {
            return false;
        }
    }
    return true;
}

void GameScene::UpdateShooting(SceneContext& context) {
    if (context.input == nullptr || context.graphics == nullptr ||
        !context.input->IsMouseTriggered(MouseButton::Left) || !CanShoot(context)) {
        return;
    }
    DebugCamera* camera = context.graphics->GetDebugCamera();
    if (camera == nullptr) {
        return;
    }
    const Vector3 up{0.0f, 1.0f, 0.0f};
    const Vector3 eye = camera->GetPosition();
    Vector3 forward = camera->GetTarget() - eye;
    if (forward.Length() < 1e-5f) {
        return;
    }
    forward.Normalize();
    Vector3 right = Cross(up, forward);
    if (right.Length() < 1e-5f) {
        right = {1.0f, 0.0f, 0.0f};
    }
    right.Normalize();

    // プレイヤー（CharacterMotorを持つオブジェクト）が撃つ。自分の体には当てない。
    GameObject* player = nullptr;
    for (const auto& object : context.world.GetGameObjects()) {
        if (object->IsActiveInHierarchy() && object->GetComponent<CharacterMotorComponent>() != nullptr) {
            player = object.get();
            break;
        }
    }
    const GameObject::Id shooter = player != nullptr ? player->GetId() : 0;

    // 画面の中心に見えている物を狙い、銃口（目の少し右下）からそこへ向けて撃つ。
    Vector3 aim = eye + forward * kAimDistance;
    Scene::RaycastHit hit;
    if (context.world.Raycast(eye, forward, kAimDistance, hit, 0xFFFFFFFFu, false, shooter)) {
        aim = hit.point;
    }
    const Vector3 muzzle = player != nullptr ? eye + forward * 0.8f + right * 0.3f - up * 0.25f
                                             : eye + forward * 0.8f;
    Vector3 direction = aim - muzzle;
    if (direction.Length() < 0.5f) {
        direction = forward;
    }
    direction.Normalize();

    ExplosionActions::FireBullet(context.world, muzzle, direction, shooter);
}
