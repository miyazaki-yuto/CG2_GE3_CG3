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
    // 左クリックで、プレイヤーから画面の中心へ向けて爆発する弾を撃つ。
    void UpdateShooting(SceneContext& context);
    // 最初のクリックはカメラがマウスを捕まえるのに使われるので、そのときは撃たない。
    bool CanShoot(SceneContext& context) const;
};
