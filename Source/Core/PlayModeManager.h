#pragma once

#include "SceneSerializer.h"

#include <memory>
#include <string>

class AssetManager;
class GameSession;
class ScenePreloader;
class Graphics;
class InputManager;
class Scene;
struct SceneNavigationState;

// Editor用Sceneとゲーム実行用Sceneを分離して管理する。
// Play開始時にJSONを介してSceneを複製し、停止時には複製を破棄する。
class PlayModeManager {
public:
    enum class Mode {
        Edit,
        Play
    };

    PlayModeManager() = default;
    ~PlayModeManager();

    PlayModeManager(const PlayModeManager&) = delete;
    PlayModeManager& operator=(const PlayModeManager&) = delete;

    void Initialize(
        AssetManager* assetManager,
        Graphics* graphics,
        InputManager* inputManager,
        int defaultTextureHandle,
        std::string defaultTextureGuid);

    bool StartPlay(Scene& editScene, std::string& resultMessage, const std::string& playSnapshot = {},
        std::shared_ptr<SceneNavigationState> navigation = nullptr);
    // Call at frame start after Graphics::BeginDraw, before borrowing the active Scene.
    bool ApplyPendingSceneChange(std::string& resultMessage, float unscaledDelta = 0);
    // Frees assets the next scene does not use. Off in the editor, whose edit scene and documents keep
    // texture numbers across play.
    void SetReleaseUnusedAssets(bool enabled) { releaseUnusedAssets_ = enabled; }
    void NotifyFramePresented();
    bool StopPlay(Scene& editScene, std::string& resultMessage);

    bool IsPlaying() const { return mode_ == Mode::Play; }
    Mode GetMode() const { return mode_; }

    // Edit中は編集用Scene、Play中は複製した実行用Sceneを返す。
    Scene& GetActiveScene(Scene& editScene) const;

private:
    SceneSerializer sceneSerializer_;
    void BeginPreload(const std::string& path, const std::string& guid, GameSession& session);
    Graphics* graphics_ = nullptr;
    AssetManager* assetManager_ = nullptr;
    bool releaseUnusedAssets_ = false;
    std::shared_ptr<ScenePreloader> preloader_;
    std::unique_ptr<Scene> playScene_;
    std::string editSceneSnapshot_;
    Mode mode_ = Mode::Edit;
    std::string transitionPath_, transitionGuid_;
};
