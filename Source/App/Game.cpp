#include "Game.h"

#include "FrameProfiler.h"
#include "Diagnostics.h"
#include "Engine.h"
#include "TextureManager.h"
#include "AssetManager.h"
#include "AudioManager.h"
#include "CameraComponent.h"
#include "DebugCamera.h"
#include "DebugSelfTests.h"
#include "Graphics.h"
#include "InputManager.h"
#include "LightingManager.h"
#include "LightComponent.h"
#include "PrimitiveDrawer.h"
#include "PrimitiveRendererComponent.h"
#include "PrefabManager.h"
#include "PlayModeManager.h"
#include "Sprite.h"
#include "SpriteRendererComponent.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "CommonTypes.h"
#include <cassert>
#include <cmath>
#include <filesystem>
#include <utility>
#include <vector>

namespace {
// GUIDは各Assetの.metaに保存されている。起動コードにもパスを持たせないため、
// Resources内でファイルを移動してもAssetManagerの走査結果から解決できる。
const AssetGuid kUvCheckerTextureGuid = "003276da-7c56-46b8-bda5-b47d5934d004";
const AssetGuid kMonsterBallTextureGuid = "e4ddc1f4-e313-4d98-b05f-3b63e12cb113";
const AssetGuid kWhiteTextureGuid = "90ee89d6-3df7-4b61-9896-c2bf03ad3fc6";
const AssetGuid kCubeModelGuid = "e63290df-df47-4d6a-9547-df199eb8dc8e";
const AssetGuid kSkySphereModelGuid = "6325c2bb-97b9-460d-ab5d-42467e27e53a";
const AssetGuid kSkySphereTextureGuid = "cfe1e1aa-3f59-4684-b181-38dc03e9f66b";

// OBJモデルが周囲へ返す反射光の近似パラメーター。
// 色はmodelColorを使うため、モデルを赤くすると近くの物体にも赤い光が回り込む。
constexpr bool kEnableModelBounceLight = true;
constexpr float kModelBounceIntensity = 0.75f;
constexpr float kModelBounceRadius = 6.0f;
constexpr float kModelBounceDecay = 2.0f;
const Vector3 kModelBounceOffset = { 0.0f, 0.0f, 0.0f };

constexpr float kTriangleRotateSpeed = 0.6f; // 1秒あたりの回転量（ラジアン）

// Any player's pad or the keyboard can operate a menu.
void ProcessUINavigation(Scene& scene, const InputManager& input, const Vector3& canvas) {
    const auto direction = [&](const char* action) {
        for (int player = 0; player < InputManager::kMaximumPlayers; ++player) {
            if (input.IsActionTriggered(action, player)) {
                return input.GetActionValue(action, player) > 0 ? 1 : -1;
            }
        }
        return 0;
    };
    bool submit = false;
    for (int player = 0; player < InputManager::kMaximumPlayers && !submit; ++player) {
        submit = input.IsActionTriggered("UISubmit", player);
    }
    // The action's up is positive, while the canvas y grows downward.
    scene.NavigateUI(direction("UINavigateX"), -direction("UINavigateY"), submit, canvas);
}
} // namespace

Game::Game() = default;
Game::~Game() = default;

void Game::SetWindowTitle(const std::wstring& title) {
    windowTitle_ = title;
    if (engine_ != nullptr) {
        engine_->SetWindowTitle(title);
    }
}

bool Game::Initialize(HINSTANCE hInstance, int nCmdShow, const LaunchOptions& options) {
    options_ = options;
    remainingSmokeFrames_ = options.smokeFrames;

    engine_ = std::make_unique<Engine>();
    engine_->SetWindowTitle(windowTitle_);
    engine_->Initialize(hInstance, nCmdShow);

    graphics_ = engine_->GetGraphics();
    assetManager_ = engine_->GetAssetManager();
    prefabManager_ = engine_->GetPrefabManager();
    assert(assetManager_ != nullptr);
    assert(prefabManager_ != nullptr);
    debugCamera_ = graphics_->GetDebugCamera();
    editorCamera_ = graphics_->GetEditorCamera();
    lightingManager_ = graphics_->GetLightingManager();
    audioManager_ = engine_->GetAudioManager();
    inputManager_ = engine_->GetInputManager();

    // ゲーム内に存在するGameObjectをまとめて所有する最初のScene。
    mainScene_ = std::make_unique<Scene>("Main Scene");
    mainScene_->SetAssetManager(assetManager_);
    mainScene_->SetPrefabManager(prefabManager_);
    mainScene_->SetMediaServices(audioManager_, graphics_->GetShaderManager());
    // Named by the game's project settings, so two games never share saves.
    mainScene_->GetGameSession()->SetSaveDirectory(
        GameDataDirectory(engine_->GetGameInfo().company, engine_->GetGameInfo().DataFolder()) / L"Saves");
    if (std::filesystem::exists("Resources/ProjectGlobals.cfg")) {
        mainScene_->GetGameSession()->LoadFile("Resources/ProjectGlobals.cfg", mainScene_->GetGameSession()->lastError);
    }
    {
        std::string localizationError;
        auto& localization = mainScene_->GetGameSession()->GetLocalization();
        if (!localization.LoadDirectory("Resources/Localization", localizationError)) {
            Diagnostics::Report(Diagnostics::Severity::Warning, Diagnostics::Source::Project, "Localization: " + localizationError);
        }
        const std::string& language = engine_->GetDisplaySettings().language;
        // A language file removed by an update falls back to the default.
        if (!language.empty() && !localization.SetLanguage(language, localizationError)) {
            Diagnostics::Report(Diagnostics::Severity::Warning, Diagnostics::Source::Project, "Localization: " + localizationError);
        }
    }

    // Prefab内部でAssetが欠けた場合に使う既定テクスチャも設定する。
    whiteTextureGuid_ = kWhiteTextureGuid;
    assetManager_->LoadTexture(kUvCheckerTextureGuid);
    assetManager_->LoadTexture(kMonsterBallTextureGuid);
    whiteTextureHandle_ = assetManager_->LoadTexture(kWhiteTextureGuid);
    prefabManager_->Initialize(assetManager_, graphics_, inputManager_, whiteTextureHandle_, whiteTextureGuid_);
    playModeManager_ = std::make_unique<PlayModeManager>();
    playModeManager_->Initialize(assetManager_, graphics_, inputManager_, whiteTextureHandle_, whiteTextureGuid_);
    editor_ = std::make_unique<Editor>();
    editor_->Initialize(assetManager_, prefabManager_, graphics_, inputManager_, whiteTextureHandle_,
                        whiteTextureGuid_, kCubeModelGuid);

    BuildBuiltInScene();

#ifdef _DEBUG
    DebugSelfTests::RunPhysics();
    DebugSelfTests::RunVisualScript();
    DebugSelfTests::RunSkeletalAnimation();
    DebugSelfTests::RunPrefab(*mainScene_, *prefabManager_, *assetManager_);

    // 新規Sceneがパスを保存せず、GUIDだけを保存することを起動時に検証する。
    SceneSerializer assetSceneVerifier;
    assetSceneVerifier.Initialize(assetManager_, graphics_, inputManager_, whiteTextureHandle_, whiteTextureGuid_);
    std::string serializedScene;
    std::string serializeMessage;
    assert(assetSceneVerifier.SerializeToString(*mainScene_, serializedScene, serializeMessage));
    assert(serializedScene.find("\"modelGuid\"") != std::string::npos);
    assert(serializedScene.find("\"textureGuid\"") != std::string::npos);
    assert(serializedScene.find("\"modelPath\"") == std::string::npos);
    assert(serializedScene.find("\"texturePath\"") == std::string::npos);
    assert(lightingManager_ != nullptr);
    DebugSelfTests::RunPlayMode(*mainScene_, *playModeManager_, *lightingManager_);
#endif

    if (!LoadStartupScene()) {
        return false;
    }

#ifndef USE_IMGUI
    // JSONから復元したEdit Sceneを複製し、起動時からゲーム実行状態にする。
    if (!playModeManager_->StartPlay(*mainScene_, playModeMessage_)) {
        const std::string errorMessage = "Failed to start Play Mode.\n\n" + playModeMessage_;
        Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Engine, errorMessage);
        MessageBoxA(nullptr, errorMessage.c_str(), "CG2 Play Mode Error", MB_OK | MB_ICONERROR);
        return false;
    }
    inputManager_->LoadUserBindings(
        GameDataDirectory(engine_->GetGameInfo().company, engine_->GetGameInfo().DataFolder()) / L"Input.json");
    inputManager_->SetVibrationStrength(engine_->GetDisplaySettings().vibration);
#endif
    return true;
}

void Game::BuildBuiltInScene() {
    Scene& scene = *mainScene_;
    PrimitiveDrawer* primitiveDrawer = graphics_->GetPrimitiveDrawer();
    const int uvCheckerTextureHandle = assetManager_->LoadTexture(kUvCheckerTextureGuid);
    const int monsterBallTextureHandle = assetManager_->LoadTexture(kMonsterBallTextureGuid);

    // Graphicsが持つ描画用カメラをGameObjectへ接続する。
    // Blender風入力、Transform同期、スペキュラ用座標更新をComponentに任せる。
    GameObject& cameraGameObject = scene.CreateGameObject("Main Camera");
    cameraGameObject.AddComponent<CameraComponent>(debugCamera_, inputManager_, lightingManager_);

    // Sunは位置ではなくTransformの回転で照射方向を決める。
    GameObject& sunGameObject = scene.CreateGameObject("Sun");
    sunGameObject.GetTransform().GetLocalTransform().rotate = { 0.785398f, 0.0f, 0.0f };
    sunGameObject.AddComponent<LightComponent>(lightingManager_, LightComponent::LightType::Directional);

    // Point LightはGameObjectのtranslateが、そのまま光源位置になる。
    GameObject& pointLightGameObject = scene.CreateGameObject("Point Light");
    pointLightGameObject.GetTransform().GetLocalTransform().translate = { 0.0f, 2.0f, -3.0f };
    pointLightGameObject.AddComponent<LightComponent>(lightingManager_, LightComponent::LightType::Point);

    // 2灯目も同じLightingManagerへ別スロットとして登録される。
    GameObject& fillLightGameObject = scene.CreateGameObject("Blue Fill Light");
    fillLightGameObject.GetTransform().GetLocalTransform().translate = { -3.0f, 1.5f, 2.0f };
    LightComponent* initialFillLight =
        fillLightGameObject.AddComponent<LightComponent>(lightingManager_, LightComponent::LightType::Point);
    initialFillLight->GetColor() = { 0.3f, 0.55f, 1.0f, 1.0f };
    initialFillLight->SetIntensity(1.5f);
    initialFillLight->SetRadius(8.0f);

    // 同じモデルGUIDを複数回Loadしても、同じshared_ptr<Model>が返る。
    std::shared_ptr<Model> cubeModel = assetManager_->LoadModel(kCubeModelGuid);
#ifdef _DEBUG
    // 同一GUIDの再Loadが、同じGPUリソースを返すことを確認する。
    assert(assetManager_->LoadTexture(kUvCheckerTextureGuid) == uvCheckerTextureHandle);
    assert(assetManager_->LoadModel(kCubeModelGuid).get() == cubeModel.get());
#endif

    // 天球OBJは専用PSOで読み込む。MTLのmap_Kdからsky_sphere.pngのパスも取得する。
    std::shared_ptr<Model> skySphereModel = assetManager_->LoadModel(kSkySphereModelGuid, true);
    const int skySphereTextureHandle = assetManager_->LoadTexture(kSkySphereTextureGuid);
    if (lightingManager_ != nullptr && skySphereTextureHandle >= 0) {
        // 天球と同じ経緯度画像をIBLにも使うと、背景と物体の映り込みが自然につながる。
        lightingManager_->SetEnvironmentTextureAsset(skySphereTextureHandle, kSkySphereTextureGuid);
        lightingManager_->SetEnvironmentIntensity(0.25f);
        lightingManager_->SetEnvironmentEnabled(true);
    }

    // 三角形も1個ずつGameObjectとしてSceneに登録する。
    // 頂点、色、UV、テクスチャは各RendererComponentが独立して保持する。
    const PrimitiveRendererComponent::TriangleVertices vertices = {
        TextureVertexData{ { -0.5f, -0.5f, 0.0f, 1.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f } }, // 左下
        TextureVertexData{ {  0.0f,  0.5f, 0.0f, 1.0f }, { 0.5f, 0.0f }, { 0.0f, 0.0f, -1.0f } }, // 上
        TextureVertexData{ {  0.5f, -0.5f, 0.0f, 1.0f }, { 1.0f, 1.0f }, { 0.0f, 0.0f, -1.0f } }  // 右下
    };
    GameObject* triangles[2] = {
        &scene.CreateGameObject("Triangle 1"),
        &scene.CreateGameObject("Triangle 2")
    };
    for (int index = 0; index < 2; ++index) {
        sampleGameObjectIds_.triangles[index] = triangles[index]->GetId();
        triangles[index]->AddComponent<PrimitiveRendererComponent>(
            primitiveDrawer, PrimitiveRendererComponent::PrimitiveType::Triangle,
            uvCheckerTextureHandle, kUvCheckerTextureGuid)->SetTriangleVertices(vertices);
    }

    // スプライトの初期化
    GameObject& spriteGameObject = scene.CreateGameObject("Sprite");
    spriteGameObject.GetTransform().GetLocalTransform() = {
        { 100.0f, 100.0f, 1.0f }, // Scale
        { 0.0f, 0.0f, 0.0f },     // Rotate
        { 200.0f, 200.0f, 0.0f }  // Translate
    };
    spriteGameObject.AddComponent<SpriteRendererComponent>(
        graphics_->GetSprite(), uvCheckerTextureHandle, kUvCheckerTextureGuid);

    GameObject& sphereGameObject = scene.CreateGameObject("Sphere");
    sphereGameObject.GetTransform().GetLocalTransform() = {
        { 1.0f, 1.0f, 1.0f }, // Scale
        { 0.0f, 0.0f, 0.0f }, // Rotate
        { 2.0f, 0.0f, 0.0f }  // Translate
    };
    sphereGameObject.AddComponent<PrimitiveRendererComponent>(
        primitiveDrawer, PrimitiveRendererComponent::PrimitiveType::Sphere,
        monsterBallTextureHandle, kMonsterBallTextureGuid);

    GameObject& modelGameObject = scene.CreateGameObject("Cube Model");
    sampleGameObjectIds_.model = modelGameObject.GetId();
    modelGameObject.GetTransform().GetLocalTransform() = {
        { 0.75f, 0.75f, 0.75f },
        { 0.0f, 0.5f, 0.0f },
        { -1.5f, 0.0f, 0.0f }
    };
    modelGameObject.AddComponent<ModelRendererComponent>(
        std::move(cubeModel), uvCheckerTextureHandle, kCubeModelGuid, kUvCheckerTextureGuid);

    // 青いFill LightをCubeの子にして、Cubeの移動・回転・拡縮へ追従させる。
    // SetParentはローカル座標を維持するため、現在値がCube基準の相対位置になる。
    const bool fillLightParented = fillLightGameObject.SetParent(&modelGameObject);
    assert(fillLightParented);
    (void)fillLightParented;
#ifdef _DEBUG
    // Cubeの親を自分の子へ変更すると循環するため、必ず拒否される。
    const bool hierarchyCycleRejected = !modelGameObject.SetParent(&fillLightGameObject);
    assert(hierarchyCycleRejected);
#endif

    // 元のOBJは半径約1000なので、遠クリップ面(1000)の内側に収まるよう半径500相当にする。
    // translateは毎フレーム、デバッグカメラの座標に更新する。
    GameObject& skySphereGameObject = scene.CreateGameObject("Sky Sphere");
    sampleGameObjectIds_.skySphere = skySphereGameObject.GetId();
    skySphereGameObject.GetTransform().GetLocalTransform() = {
        { 0.5f, 0.5f, 0.5f },
        { 0.0f, 0.0f, 0.0f },
        { 0.0f, 0.0f, 0.0f }
    };
    const bool hasSkyTexture = skySphereTextureHandle >= 0;
    ModelRendererComponent* initialSkySphereRenderer = skySphereGameObject.AddComponent<ModelRendererComponent>(
        std::move(skySphereModel),
        hasSkyTexture ? skySphereTextureHandle : whiteTextureHandle_,
        kSkySphereModelGuid,
        hasSkyTexture ? kSkySphereTextureGuid : kWhiteTextureGuid);
    initialSkySphereRenderer->SetLightingEnabled(false);
    initialSkySphereRenderer->SetRenderOrder(RendererComponent::kSkyRenderOrder);
}

bool Game::LoadStartupScene() {
    // Debug EditorとRelease Gameの両方で、Editorから保存したSceneを
    // 起動Sceneとして読み込む。DebugはEdit Modeのまま開く。
    std::string startupSceneMessage;
    // The defaults loaded so far stay for the whole run; scene assets come and go after this.
    graphics_->GetTextureManager()->PinLoaded();
#ifndef USE_IMGUI
    playModeManager_->SetReleaseUnusedAssets(true);
#else
    playModeManager_->SetReleaseUnusedAssets(options_.releaseUnused);
#endif
    const bool startupSceneLoaded = SampleScene::LoadStartup(
        *mainScene_, *assetManager_, *graphics_, inputManager_,
        whiteTextureHandle_, whiteTextureGuid_, startupSceneMessage);
    if (!startupSceneLoaded) {
#ifdef USE_IMGUI
        // Editorでは新規Sceneを修正・保存できるよう、組み込みSceneを維持する。
        const std::string warningMessage = "Debug startup Scene load failed.\n\n" + startupSceneMessage +
                                           "\n\nThe built-in Scene will remain open.";
        Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Scene, warningMessage);
        MessageBoxA(nullptr, warningMessage.c_str(), "CG2 Scene Load Warning", MB_OK | MB_ICONWARNING);
        playModeMessage_ = startupSceneMessage;
#else
        // Releaseでは必要なSceneがない状態で実行を続けない。
        const std::string errorMessage = "Release Scene load failed.\n\n" + startupSceneMessage;
        Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Engine, errorMessage);
        if (options_.smokeFrames == 0) {
            MessageBoxA(nullptr, errorMessage.c_str(), "Scene Load Error", MB_OK | MB_ICONERROR);
        }
        return false;
#endif
    }

    if (options_.buildShaderCache || options_.checkScenes) {
        LoadAllScenesForValidation();
    }

    if (startupSceneLoaded) {
        // Sample game logicはIDでObjectを検索するため、保存JSONのIDへ接続し直す。
        // Objectが削除またはRenameされている場合は0にして、その処理だけを安全にSkipする。
        SampleScene::ResolveGameObjectIds(*mainScene_, sampleGameObjectIds_);
        playModeMessage_ = startupSceneMessage;
#ifdef USE_IMGUI
        // 起動前の組み込みScene用Selection／Undo履歴を残さない。
        editor_->ResetSceneContext(*mainScene_);
#endif
    }

#ifdef USE_IMGUI
    if (!editor_->InitializeComposition(
            *mainScene_, startupSceneMessage, "Resources/GameProject.json",
            startupSceneLoaded ? std::string{} : std::string{"Resources/Scenes/MainScene.json"})) {
        playModeMessage_ = startupSceneMessage;
    }
#endif
    return true;
}

void Game::LoadAllScenesForValidation() {
    // Materials compile when a scene loads, so loading every scene fills the cache with
    // what the game can use. Effects started later from scripts may still be missing.
    SceneSerializer cacheLoader;
    cacheLoader.Initialize(assetManager_, graphics_, inputManager_, whiteTextureHandle_, whiteTextureGuid_);
    GameProject project;
    std::string cacheMessage;
    if (project.Load("Resources/GameProject.json", cacheMessage)) {
        for (const auto& guid : project.GetState().sceneOrder) {
            Scene cacheScene;
            cacheScene.SetAssetManager(assetManager_);
            cacheScene.SetPrefabManager(prefabManager_);
            const auto path = assetManager_->GetAssetPath(guid);
            if (path.empty()) {
                sceneFailures_ += "Scene file is not registered: " + guid + "\n";
            } else if (!cacheLoader.Load(cacheScene, path, cacheMessage)) {
                Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Scene, cacheMessage,
                                    Diagnostics::Place{0, {}, {}, 0, {}, path});
                sceneFailures_ += path + ": " + cacheMessage + "\n";
            }
        }
    } else {
        sceneFailures_ += "Resources/GameProject.json: " + cacheMessage + "\n";
    }
    for (const auto& asset : assetManager_->GetAssets(AssetType::Material)) {
        assetManager_->LoadMaterial(asset.guid);
    }
}

void Game::Run() {
    OutputDebugStringA("Loop Start\n");
    while (engine_->ProcessMessage() && RunFrame()) {
    }
}

bool Game::RunFrame() {
    // The previous frame is finished. Keep the upload command list open for new scene assets.
    { CG2_PROFILE("frame: begin draw"); graphics_->BeginDraw(); }
    ProcessPlayModeRequests();

    //============//
    // ゲーム処理 //
    //============//

    // Engineが実測した秒数。速度に掛けることで、60FPSでも144FPSでも同じ速さになる。
    const float deltaTime = engine_->GetDeltaTime();
    Scene& activeScene = playModeManager_->GetActiveScene(*mainScene_);
    const bool isPlaying = playModeManager_->IsPlaying();

    const float simulationDelta = activeScene.GetGameSession()->HasDebugCommand() ? 1.0f / 60.0f : deltaTime;
    // ゲーム固有処理もPlay中だけ実行する。
    // Edit中はHierarchyやInspectorでSceneを編集しても、座標やゲーム状態が進まない。
    if (isPlaying && activeScene.ShouldBeginRuntimeFrame()) {
        UpdateSampleObjects(activeScene, simulationDelta);
    }

    UpdateCameras(activeScene, isPlaying);
    // Componentと将来のVisual ScriptノードはPlay Sceneだけを更新する。
    if (isPlaying) {
        inputManager_->SetVibrationSuspended(activeScene.GetGameSession()->IsGamePaused());
        { CG2_PROFILE("frame: scene update"); activeScene.Update(deltaTime); }
    }
    // .prefabが外部で変更された場合、同じGUIDの全インスタンスを更新する。
    if (!activeScene.HasPendingDebugFrame()) { prefabManager_->Update(activeScene); }

#ifdef USE_IMGUI
    EditorContext editorContext{ activeScene, isPlaying, playModeMessage_ };
    { CG2_PROFILE("frame: editor"); editor_->Draw(editorContext); }
#endif
    if (isPlaying && !activeScene.GetGameSession()->IsPaused() && inputManager_ != nullptr) {
        UpdateUI(activeScene, deltaTime);
    }
    UpdateFollowers(activeScene, isPlaying);

    //================//
    // -- 描画処理 -- //
    //================//
    Render(activeScene, isPlaying);
    playModeManager_->NotifyFramePresented();
    engine_->ApplyDisplayRequest(playModeManager_->GetActiveScene(*mainScene_).GetGameSession()->displayRequest);
    if (remainingSmokeFrames_ > 0 && --remainingSmokeFrames_ == 0) {
        return false;
    }

#ifdef USE_IMGUI
    // 現在のSceneをこのフレームで使い終えてから切り替える。
    // StopでPlay Sceneを破棄しても、上のactiveScene参照が残っていないため安全。
    pendingPlayRequest_ = editor_->ConsumePlayModeRequest();
    FrameProfiler::EndFrame();
#endif
    return true;
}

void Game::ProcessPlayModeRequests() {
#ifdef USE_IMGUI
    { CG2_PROFILE("frame: composition"); if (!playModeManager_->IsPlaying() && editor_->ProcessCompositionFrame(*mainScene_)) { SampleScene::ResolveGameObjectIds(*mainScene_, sampleGameObjectIds_); } }
    const Editor::PlayModeRequest playModeRequest = std::exchange(pendingPlayRequest_, Editor::PlayModeRequest::None);
    if (playModeRequest == Editor::PlayModeRequest::Start || playModeRequest == Editor::PlayModeRequest::StartStartup) {
        if (editor_->StartCompositionPlay(*playModeManager_, *mainScene_, playModeMessage_,
                                          playModeRequest == Editor::PlayModeRequest::StartStartup)) {
            // A separate personal file, so trying a key change in the editor is not shared.
            inputManager_->LoadUserBindings(".local/Editor/PlayerInput.json");
            editor_->ResetSceneContext(playModeManager_->GetActiveScene(*mainScene_));
        }
    } else if (playModeRequest == Editor::PlayModeRequest::Stop) {
        if (playModeManager_->StopPlay(*mainScene_, playModeMessage_)) {
            inputManager_->ClearUserBindings();
            inputManager_->StopVibration();
            inputManager_->SetVibrationSuspended(false);
            editor_->ResetSceneContext(*mainScene_);
        }
    }
#endif
    if (playModeManager_->ApplyPendingSceneChange(playModeMessage_, engine_->GetDeltaTime())) {
        SampleScene::ResolveGameObjectIds(playModeManager_->GetActiveScene(*mainScene_), sampleGameObjectIds_);
#ifdef USE_IMGUI
        editor_->ResetSceneContext(playModeManager_->GetActiveScene(*mainScene_));
#endif
    }
}

void Game::UpdateSampleObjects(Scene& activeScene, float simulationDelta) {
    if (GameObject* triangle = activeScene.FindGameObject(sampleGameObjectIds_.triangles[0]);
        triangle != nullptr && triangle->GetName() == "Triangle 1") {
        triangle->GetTransform().GetLocalTransform().rotate.y -= kTriangleRotateSpeed * simulationDelta;
    }
    if (GameObject* triangle = activeScene.FindGameObject(sampleGameObjectIds_.triangles[1]);
        triangle != nullptr && triangle->GetName() == "Triangle 2") {
        triangle->GetTransform().GetLocalTransform().rotate.x -= kTriangleRotateSpeed * simulationDelta;
    }
}

void Game::UpdateCameras(Scene& activeScene, bool isPlaying) {
    // ReleaseではImGuiが存在しないため常に操作を許可し、
    // DebugではImGui操作中だけカメラのマウス入力を止める。
    bool allowDebugCameraMouseControl = true;
#ifdef USE_IMGUI
    allowDebugCameraMouseControl = editor_->IsViewportHovered();
#endif
    if (!isPlaying) {
        // Edit Mode owns a separate Scene View camera. Copy only its
        // state to the render camera; never modify CameraComponent.
        // Map editing drives the camera from the walking player instead.
        if (editorCamera_ != nullptr && inputManager_ != nullptr && !editor_->IsMapEditing()) {
            editorCamera_->Update(*inputManager_, allowDebugCameraMouseControl);
        }
        if (editorCamera_ != nullptr && debugCamera_ != nullptr) {
            debugCamera_->SetState(
                editorCamera_->GetTarget(),
                editorCamera_->GetYaw(),
                editorCamera_->GetPitch(),
                editorCamera_->GetDistance(),
                editorCamera_->IsOrthographic(),
                editorCamera_->GetFovY(),
                editorCamera_->GetNearClip(),
                editorCamera_->GetFarClip());
            if (lightingManager_ != nullptr) {
                lightingManager_->SetCameraPosition(editorCamera_->GetPosition());
            }
        }
        return;
    }
    for (const std::unique_ptr<GameObject>& gameObject : activeScene.GetGameObjects()) {
        if (CameraComponent* cameraComponent = gameObject->GetComponent<CameraComponent>()) {
            cameraComponent->SetMouseControlEnabled(allowDebugCameraMouseControl);
            break;
        }
    }
}

void Game::UpdateUI(Scene& activeScene, float deltaTime) {
#ifdef USE_IMGUI
    const auto pointer = editor_->GetUICanvasPointer();
    activeScene.ProcessUIInput(
        pointer.x, pointer.y, inputManager_->IsMouseTriggered(MouseButton::Left),
        inputManager_->IsMouseReleased(MouseButton::Left), editor_->IsViewportHovered(),
        editor_->GetUICanvasLogicalSize(),
        static_cast<float>(inputManager_->GetMouseWheelDelta()) / WHEEL_DELTA);
    if (editor_->IsViewportHovered()) {
        ProcessUINavigation(activeScene, *inputManager_, editor_->GetUICanvasLogicalSize());
    }
#else
    // The mouse moves in window pixels; UI is laid out in render pixels.
    POINT pointer = inputManager_->GetMousePosition();
    pointer.x = std::lround(pointer.x * engine_->GetDisplaySettings().renderScale);
    pointer.y = std::lround(pointer.y * engine_->GetDisplaySettings().renderScale);
    const auto mapping = UILayout::Map(activeScene, static_cast<float>(graphics_->GetWindowWidth()),
                                       static_cast<float>(graphics_->GetWindowHeight()));
    const auto uiPointer = mapping.ToCanvas(static_cast<float>(pointer.x), static_cast<float>(pointer.y));
    activeScene.ProcessUIInput(uiPointer.x, uiPointer.y,
                               inputManager_->IsMouseTriggered(MouseButton::Left),
                               inputManager_->IsMouseReleased(MouseButton::Left),
                               mapping.content.Contains(static_cast<float>(pointer.x),
                                                        static_cast<float>(pointer.y)),
                               mapping.logical,
                               static_cast<float>(inputManager_->GetMouseWheelDelta()) / WHEEL_DELTA);
    ProcessUINavigation(activeScene, *inputManager_, mapping.logical);
#endif
    activeScene.UpdateUI(deltaTime);
}

void Game::UpdateFollowers(Scene& activeScene, bool isPlaying) {
    const bool running = isPlaying && !activeScene.GetGameSession()->IsPaused();

    // 反射元モデルの現在座標と色から、このフレームのBounceLightを生成する。
    // 同じ方法でGenerateBounceLightを複数回呼べば、別モデルも反射光源にできる。
    GameObject* currentModelObject = activeScene.FindGameObject(sampleGameObjectIds_.model);
    ModelRendererComponent* currentModelRenderer =
        currentModelObject != nullptr && currentModelObject->GetName() == "Cube Model"
        ? currentModelObject->GetComponent<ModelRendererComponent>()
        : nullptr;
    if (running && lightingManager_ != nullptr && currentModelObject != nullptr &&
        currentModelRenderer != nullptr && currentModelRenderer->GetModel() != nullptr &&
        kEnableModelBounceLight) {
        const Vector4& modelColor = currentModelRenderer->GetColor();
        const Vector3 modelWorldPosition = currentModelObject->GetTransform().GetWorldPosition();
        const Vector3 bouncePosition = {
            modelWorldPosition.x + kModelBounceOffset.x,
            modelWorldPosition.y + kModelBounceOffset.y,
            modelWorldPosition.z + kModelBounceOffset.z
        };
        const Color4 bounceColor = { modelColor.x, modelColor.y, modelColor.z, modelColor.w };
        lightingManager_->GenerateBounceLight(
            bouncePosition, bounceColor, kModelBounceIntensity, kModelBounceRadius, kModelBounceDecay);
    }

    // 天球の中心をカメラへ追従させる。実際の描画はModelRendererComponentが行う。
    if (running && debugCamera_ != nullptr) {
        if (GameObject* skySphereObject = activeScene.FindGameObject(sampleGameObjectIds_.skySphere);
            skySphereObject != nullptr && skySphereObject->GetName() == "Sky Sphere") {
            skySphereObject->GetTransform().GetLocalTransform().translate = debugCamera_->GetPosition();
        }
    }

    // Positioned sounds are heard from where the camera is looking.
    if (audioManager_ != nullptr && debugCamera_ != nullptr) {
        const Vector3 ears = debugCamera_->GetPosition();
        Vector3 forward = debugCamera_->GetTarget() - ears;
        if (forward.Length() > 0.0001f) {
            forward.Normalize();
            audioManager_->SetListener(ears, forward, {0.0f, 1.0f, 0.0f});
        }
    }
}

void Game::Render(Scene& activeScene, bool isPlaying) {
    CG2_PROFILE("frame: render + present");
    // DebugではScene/Game View用Textureへ描画し、ImGui::Imageで表示する。
#ifdef USE_IMGUI
    if (editor_->IsViewportVisible())
        graphics_->RenderSceneView(activeScene, editor_->GetViewportWidth(),
                                   editor_->GetViewportHeight(), editor_->IsSceneGridVisible(),
                                   isPlaying ? Rendering::RenderView::Kind::Game
                                             : Rendering::RenderView::Kind::EditorScene,
                                   [&] {
                                       if (!isPlaying)
                                           editor_->RenderSelectionOutline(activeScene);
                                   });
#else
    (void)isPlaying;
    graphics_->RenderSceneView(activeScene, graphics_->GetEditorViewportTextureWidth(),
                               graphics_->GetEditorViewportTextureHeight());
#endif
    // コマンドをGPUへ実行させ、描画済みバックバッファを画面へ表示する。
    graphics_->EndDraw();
}

void Game::Finalize() {
#ifdef USE_IMGUI
    if (playModeManager_->IsPlaying()) {
        playModeManager_->StopPlay(*mainScene_, playModeMessage_);
        editor_->ResetSceneContext(*mainScene_);
    }
    editor_->SavePersonalWorkspace(*mainScene_);
    editor_->FinishAutosave(*mainScene_);
#endif
}
