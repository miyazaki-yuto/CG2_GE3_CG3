#include "SceneManager.h"

#include <Windows.h>

#include <string>
#include <utility>

SceneManager::~SceneManager() {
    Clear();
}

void SceneManager::ChangeScene(std::unique_ptr<IScene> nextScene) {
    nextScene_ = std::move(nextScene);
}

void SceneManager::Update(SceneContext& context) {
    ApplyPendingChange();
    if (currentScene_ != nullptr) {
        currentScene_->Update(*this, context);
    }
}

void SceneManager::Clear() {
    nextScene_.reset();
    if (currentScene_ != nullptr) {
        currentScene_->Finalize();
        currentScene_.reset();
    }
}

void SceneManager::ApplyPendingChange() {
    if (nextScene_ == nullptr) {
        return;
    }
    if (currentScene_ != nullptr) {
        currentScene_->Finalize();
    }
    currentScene_ = std::move(nextScene_);
    OutputDebugStringA((std::string("[SceneManager] ") + currentScene_->GetName() + "\n").c_str());
    currentScene_->Initialize(*this);
}
