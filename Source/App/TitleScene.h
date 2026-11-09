#pragma once

#include "IScene.h"

// タイトル状態。ゲーム世界は止めたまま背景として表示し、決定入力を待つ。
// Enter・Space・パッドのAボタンでGameSceneへ進む。
class TitleScene final : public IScene {
public:
    const char* GetName() const override { return "Title"; }
    void Update(SceneManager& manager, SceneContext& context) override;
};
