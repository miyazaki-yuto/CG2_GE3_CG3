#pragma once

#include "SampleScene.h"

class Graphics;
class InputManager;
class Scene;
class SceneManager;

// 状態（シーン）が1フレームの処理に使う道具一式。Gameが毎フレーム用意して渡す。
struct SceneContext {
    // 今動いているゲーム世界（JSONから読み込んだScene）。
    Scene& world;
    InputManager* input = nullptr;
    const SampleScene::GameObjectIds& sampleIds;
    // Engineが実測した秒数。
    float deltaTime = 0.0f;
    // デバッグのコマ送り中は1/60秒に固定される。ゲームの動きにはこちらを使う。
    float simulationDelta = 0.0f;
    // 描画用カメラやパーティクルなど、Graphicsが持つ道具を使うときに参照する。
    Graphics* graphics = nullptr;
};

// StatePatternの「状態」の基底クラス。タイトル・ゲーム本編などをこのクラスの派生として作る。
// SceneManagerが今の状態を1つだけ持ち、ChangeSceneで別の状態オブジェクトへ入れ替える。
class IScene {
public:
    virtual ~IScene() = default;

    // ログ表示などに使う名前。
    virtual const char* GetName() const = 0;
    // この状態に切り替わった直後に1回だけ呼ばれる。
    virtual void Initialize(SceneManager& /*manager*/) {}
    // 毎フレーム呼ばれる。次の状態へ進むときはmanager.ChangeSceneを呼ぶ。
    virtual void Update(SceneManager& manager, SceneContext& context) = 0;
    // 別の状態へ切り替わる直前、またはPlay終了時に1回だけ呼ばれる。
    virtual void Finalize() {}
};
