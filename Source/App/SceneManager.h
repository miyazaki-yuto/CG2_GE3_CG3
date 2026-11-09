#pragma once

#include "IScene.h"

#include <memory>

// StatePatternの「文脈」にあたるクラス。今の状態（IScene）を1つ持ち、処理をその状態へ任せる。
// 切り替えは予約だけ行い、次のUpdateの最初に入れ替える。
// こうすると、状態のUpdate中に自分自身が破棄されることがない。
class SceneManager {
public:
    SceneManager() = default;
    ~SceneManager();

    SceneManager(const SceneManager&) = delete;
    SceneManager& operator=(const SceneManager&) = delete;

    // 次の状態を予約する。同じフレームに何度呼んでも、最後に呼んだものだけが使われる。
    void ChangeScene(std::unique_ptr<IScene> nextScene);
    template <class T>
    void ChangeScene() {
        ChangeScene(std::make_unique<T>());
    }

    // 予約があれば入れ替えてから、今の状態のUpdateを呼ぶ。
    void Update(SceneContext& context);
    // 今の状態を終了させ、何も持たない状態に戻す。
    void Clear();

    bool HasScene() const { return currentScene_ != nullptr || nextScene_ != nullptr; }
    IScene* GetCurrentScene() const { return currentScene_.get(); }

private:
    void ApplyPendingChange();

    std::unique_ptr<IScene> currentScene_;
    std::unique_ptr<IScene> nextScene_;
};
