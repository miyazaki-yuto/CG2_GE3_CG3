#include "GameScene.h"

#include "FrameProfiler.h"
#include "GameObject.h"
#include "Scene.h"
#include "SceneManager.h"

namespace {
constexpr float kTriangleRotateSpeed = 0.6f; // 1秒あたりの回転量（ラジアン）
} // namespace

void GameScene::Update(SceneManager& /*manager*/, SceneContext& context) {
    // ゲーム固有処理もPlay中だけ実行する。
    // Edit中はHierarchyやInspectorでSceneを編集しても、座標やゲーム状態が進まない。
    if (context.world.ShouldBeginRuntimeFrame()) {
        RotateSampleTriangles(context);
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
