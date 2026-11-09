#pragma once

#include <Windows.h>

#include "CommandLineTools.h"
#include "Editor.h"
#include "SampleScene.h"
#include "SceneManager.h"

#include <memory>
#include <string>

class AssetManager;
class AudioManager;
class DebugCamera;
class Engine;
class Graphics;
class InputManager;
class LightingManager;
class PlayModeManager;
class PrefabManager;
class Scene;

// エンジン・Scene・Editor・Play Modeを持ち、起動からゲームループ、終了処理までを担当するクラス。
class Game {
public:
    Game();
    ~Game();

    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    // エンジンを起動し、最初のSceneを用意する。続行できない場合はfalseを返す。
    bool Initialize(HINSTANCE hInstance, int nCmdShow, const LaunchOptions& options);
    // ウィンドウ上部に出る題名を変える。Initialize前に呼べば、その題名でウィンドウを作る。
    void SetWindowTitle(const std::wstring& title);
    // ウィンドウが閉じられるか、スモークテストのフレーム数に達するまでフレームを回す。
    void Run();
    // Play中なら止め、Editorの作業状態を保存する。
    void Finalize();

    // --check-scenes / --build-shader-cache で読み込めなかったSceneの一覧。
    const std::string& GetSceneFailures() const { return sceneFailures_; }

private:
    // 組み込みSceneへ、カメラ・ライト・三角形・スプライト・球・モデル・天球を配置する。
    void BuildBuiltInScene();
    // 保存済みの起動Sceneを読み込む。Releaseで読み込めない場合はfalseを返す。
    bool LoadStartupScene();
    // ゲームが使う全Sceneとマテリアルを読み込み、失敗をsceneFailures_へ記録する。
    void LoadAllScenesForValidation();

    // 1フレーム分の処理。終了すべき場合はfalseを返す。
    bool RunFrame();
    void ProcessPlayModeRequests();
    // Play開始時の最初の状態（通常はタイトル）を予約する。
    void StartFirstScene();
    void UpdateCameras(Scene& activeScene, bool isPlaying);
    void UpdateUI(Scene& activeScene, float deltaTime);
    void UpdateFollowers(Scene& activeScene, bool isPlaying);
    void Render(Scene& activeScene, bool isPlaying);

    LaunchOptions options_;
    std::wstring windowTitle_;

    // 破棄は宣言の逆順で行われるため、Editor → PlayModeManager → Scene → Engineの順に解放される。
    std::unique_ptr<Engine> engine_;
    std::unique_ptr<Scene> mainScene_;
    std::unique_ptr<PlayModeManager> playModeManager_;
    std::unique_ptr<Editor> editor_;
    // Play中の状態（タイトル・ゲーム本編など）をStatePatternで切り替える。最初に破棄される。
    SceneManager sceneManager_;

    // Engine・Graphicsが所有するクラスを借りる。生成・破棄はそれぞれが担当する。
    Graphics* graphics_ = nullptr;
    AssetManager* assetManager_ = nullptr;
    PrefabManager* prefabManager_ = nullptr;
    DebugCamera* debugCamera_ = nullptr;
    DebugCamera* editorCamera_ = nullptr;
    LightingManager* lightingManager_ = nullptr;
    AudioManager* audioManager_ = nullptr;
    InputManager* inputManager_ = nullptr;

    // 組み込みSceneのGUIDとテクスチャ。起動Sceneの読み込みにも使う。
    int whiteTextureHandle_ = -1;
    std::string whiteTextureGuid_;

    SampleScene::GameObjectIds sampleGameObjectIds_{};
    std::string playModeMessage_ = "Edit Mode: press Play to clone and run the Scene.";
    std::string sceneFailures_;
    int remainingSmokeFrames_ = 0;
#ifdef USE_IMGUI
    Editor::PlayModeRequest pendingPlayRequest_ = Editor::PlayModeRequest::None;
#endif
};
