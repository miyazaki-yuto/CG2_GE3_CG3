#include "TitleScene.h"

#include "GameScene.h"
#include "InputManager.h"
#include "SceneManager.h"

void TitleScene::Update(SceneManager& manager, SceneContext& context) {
    if (context.input == nullptr) {
        return;
    }
    // UISubmitはEnterキーとパッドのAボタン。誰のパッドでも始められる。
    bool start = context.input->IsKeyTriggered(VK_SPACE);
    for (int player = 0; player < InputManager::kMaximumPlayers && !start; ++player) {
        start = context.input->IsActionTriggered("UISubmit", player);
    }
    if (start) {
        manager.ChangeScene<GameScene>();
    }
}
