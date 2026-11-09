#pragma once

#include "IScene.h"

// ゲーム本編の状態。ゲーム世界（Component・物理・スクリプト）を毎フレーム進める。
// ゲーム固有の処理はここへ書く。
class GameScene final : public IScene {
public:
    const char* GetName() const override { return "Game"; }
    void Update(SceneManager& manager, SceneContext& context) override;

private:
    // サンプルの三角形を回す。
    void RotateSampleTriangles(SceneContext& context);
};
