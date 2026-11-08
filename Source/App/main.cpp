#include <Windows.h>
#include "FrameProfiler.h"
#include "Diagnostics.h"
#include "Engine.h"
#include "TeamWorkspace.h"
#include "VisualScriptAuthoring.h"
#include "TextureManager.h"
#include <shellapi.h>
#include "AssetManager.h"
#include "AudioManager.h"
#include "CameraComponent.h"
#include "DebugCamera.h"
#include "DebugSelfTests.h"
#include "Editor.h"
#include "Graphics.h"
#include "InputManager.h"
#include "LightingManager.h"
#include "LightComponent.h"
#include "PrimitiveDrawer.h"
#include "PrimitiveRendererComponent.h"
#include "PrefabManager.h"
#include "PlayModeManager.h"
#include "SampleScene.h"
#include "Sprite.h"
#include "SpriteRendererComponent.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "CommonTypes.h"
#include "GamePackage.h"
#include "ShaderManager.h"
#include <cassert>
#include <cmath>
#include <string_view>
#include <vector>
#include <utility>
#include <filesystem>

#ifdef _DEBUG
#include <dxgi1_6.h>
#include <dxgidebug.h>
#pragma comment(lib, "dxguid.lib")
#endif

namespace {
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

int WINAPI WinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE /*hPrevInstance*/, _In_ LPSTR /*lpCmdLine*/, _In_ int nCmdShow)
{
    // Headless validation must run before COM, window creation or asset import.
    int argumentCount = 0;
    auto** arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    if (arguments && argumentCount >= 2 &&
        std::wstring_view(arguments[1]) == L"--register-missing-meta") {
        const auto root =
            argumentCount >= 3 ? TeamWorkspace::Text(std::filesystem::path(arguments[2])) : ".";
        const auto report = TeamWorkspace::RegisterMissingMeta(root);
        const auto json = report.ToJson();
        std::string error;
        bool written = true;
        if (argumentCount >= 5 && std::wstring_view(arguments[3]) == L"--report")
            written = VisualScriptAuthoring::WriteText(
                TeamWorkspace::Text(std::filesystem::path(arguments[4])), json, error);
        DWORD count = 0;
        const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
        if (output && output != INVALID_HANDLE_VALUE)
            WriteFile(output, json.data(), static_cast<DWORD>(json.size()), &count, nullptr);
        LocalFree(arguments);
        return report.Ok() && written ? 0 : 2;
    }
    if (arguments && argumentCount >= 2 &&
        std::wstring_view(arguments[1]) == L"--validate-project") {
        const auto root =
            argumentCount >= 3 ? TeamWorkspace::Text(std::filesystem::path(arguments[2])) : ".";
        const auto report = TeamWorkspace::ValidateProject(root);
        const auto json = report.ToJson();
        bool written = true;
        std::string error;
        if (argumentCount >= 5 && std::wstring_view(arguments[3]) == L"--report")
            written = VisualScriptAuthoring::WriteText(
                TeamWorkspace::Text(std::filesystem::path(arguments[4])), json, error);
        DWORD count = 0;
        const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
        if (output && output != INVALID_HANDLE_VALUE)
            WriteFile(output, json.data(), static_cast<DWORD>(json.size()), &count, nullptr);
        LocalFree(arguments);
        return report.Ok() && written ? 0 : 2;
    }
    if (arguments && argumentCount >= 5 && std::wstring_view(arguments[1]) == L"--merge-documents") {
        // CG2.exe --merge-documents <base> <ours> <theirs>. On success ours holds the result, as a
        // Git merge driver expects. Exit code 1 means a real conflict and ours is left unchanged.
        std::string base, ours, theirs, error;
        const auto oursPath = TeamWorkspace::Text(std::filesystem::path(arguments[3]));
        int code = 2;
        if (VisualScriptAuthoring::ReadText(TeamWorkspace::Text(std::filesystem::path(arguments[2])), base, error) &&
            VisualScriptAuthoring::ReadText(oursPath, ours, error) &&
            VisualScriptAuthoring::ReadText(TeamWorkspace::Text(std::filesystem::path(arguments[4])), theirs, error)) {
            const auto merged = TeamWorkspace::MergeDocuments(base, ours, theirs);
            if (merged.conflicts.empty()) {
                code = VisualScriptAuthoring::WriteText(oursPath, merged.text, error) ? 0 : 2;
            } else {
                code = 1;
                error.clear();
                for (const auto& conflict : merged.conflicts)
                    error += conflict + "\n";
            }
        }
        DWORD count = 0;
        const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
        if (output && output != INVALID_HANDLE_VALUE && !error.empty())
            WriteFile(output, error.data(), static_cast<DWORD>(error.size()), &count, nullptr);
        LocalFree(arguments);
        return code;
    }
    if (arguments && argumentCount >= 4 && std::wstring_view(arguments[1]) == L"--pack-resources") {
        // CG2.exe --pack-resources <root> <output.pak> [folder...]. Defaults to the game's data folders.
        std::vector<std::string> folders;
        for (int i = 4; i < argumentCount; ++i)
            folders.push_back(TeamWorkspace::Text(std::filesystem::path(arguments[i])));
        if (folders.empty())
            folders = {"Resources", "Shaders"};
        std::string error;
        const bool packed = GamePackage::Pack(arguments[2], folders, arguments[3], error);
        if (!packed)
            OutputDebugStringA((error + "\n").c_str());
        LocalFree(arguments);
        return packed ? 0 : 2;
    }
    // --smoke-test [frames]: run hidden, exit normally after that many frames. Any failure
    // becomes a nonzero exit code instead of a dialog, so build machines can use it.
    // --build-shader-cache: also load every scene and write compiled shaders to Shaders/Cache.
    // --check-scenes: also load every scene of the game; a scene that fails makes the exit code 3.
    int smokeFrames = 0;
    bool buildShaderCache = false, checkScenes = false, releaseUnused = false;
    for (int i = 1; arguments && i < argumentCount; ++i) {
        if (std::wstring_view(arguments[i]) == L"--smoke-test") {
            smokeFrames = i + 1 < argumentCount ? _wtoi(arguments[i + 1]) : 0;
            if (smokeFrames <= 0)
                smokeFrames = 60;
        } else if (std::wstring_view(arguments[i]) == L"--release-unused") {
            releaseUnused = true; // Tests the release build's behavior in the editor.
        } else if (std::wstring_view(arguments[i]) == L"--check-scenes") {
            checkScenes = true;
            if (smokeFrames == 0)
                smokeFrames = 10;
        } else if (std::wstring_view(arguments[i]) == L"--build-shader-cache") {
            buildShaderCache = true;
            if (smokeFrames == 0)
                smokeFrames = 10;
        }
    }
    if (arguments)
        LocalFree(arguments);
    if (smokeFrames > 0)
        nCmdShow = SW_HIDE;
    ShaderManager::SetCacheRecording(buildShaderCache);
#ifndef USE_IMGUI
    {
        std::string runtimeError;
        if (!GamePackage::PrepareRuntime(runtimeError)) {
            if (smokeFrames == 0)
                MessageBoxA(nullptr, runtimeError.c_str(), "Game data error", MB_OK | MB_ICONERROR);
            return -1;
        }
    }
#endif
    // クラッシュダンプの登録
    SetUnhandledExceptionFilter(Engine::ExportDump);
    std::string sceneFailures;

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
		return -1;
	}

	// エンジンの起動とゲームループ
	{
		Engine engine;
		engine.Initialize(hInstance, nCmdShow);

		Graphics* graphics = engine.GetGraphics();
		AssetManager* assetManager = engine.GetAssetManager();
		PrefabManager* prefabManager = engine.GetPrefabManager();
		assert(assetManager != nullptr);
		assert(prefabManager != nullptr);
		// Graphicsが所有する描画クラスを借りる。生成・破棄はGraphicsが担当する。
		PrimitiveDrawer* primitiveDrawer = graphics->GetPrimitiveDrawer();
		DebugCamera* debugCamera = graphics->GetDebugCamera();
		DebugCamera* editorCamera = graphics->GetEditorCamera();
		Sprite* sprite = graphics->GetSprite();
		LightingManager* lightingManager = graphics->GetLightingManager();
		AudioManager* audioManager = engine.GetAudioManager();
		InputManager* inputManager = engine.GetInputManager();

		// ゲーム内に存在するGameObjectをまとめて所有する最初のScene。
		Scene mainScene("Main Scene");
        mainScene.SetAssetManager(assetManager);
        mainScene.SetPrefabManager(prefabManager);
        mainScene.SetMediaServices(audioManager, graphics->GetShaderManager());
        // Named by the game's project settings, so two games never share saves.
        mainScene.GetGameSession()->SetSaveDirectory(
            GameDataDirectory(engine.GetGameInfo().company, engine.GetGameInfo().DataFolder()) / L"Saves");
        if (std::filesystem::exists("Resources/ProjectGlobals.cfg")) {
            mainScene.GetGameSession()->LoadFile("Resources/ProjectGlobals.cfg",mainScene.GetGameSession()->lastError);
        }
        {
            std::string localizationError;
            auto& localization = mainScene.GetGameSession()->GetLocalization();
            if (!localization.LoadDirectory("Resources/Localization", localizationError)) {
                Diagnostics::Report(Diagnostics::Severity::Warning, Diagnostics::Source::Project, "Localization: " + localizationError);
            }
            const std::string& language = engine.GetDisplaySettings().language;
            // A language file removed by an update falls back to the default.
            if (!language.empty() && !localization.SetLanguage(language, localizationError)) {
                Diagnostics::Report(Diagnostics::Severity::Warning, Diagnostics::Source::Project, "Localization: " + localizationError);
            }
        }


		// Graphicsが持つ描画用カメラをGameObjectへ接続する。
		// Blender風入力、Transform同期、スペキュラ用座標更新をComponentに任せる。
		GameObject& cameraGameObject =
			mainScene.CreateGameObject("Main Camera");
		cameraGameObject.AddComponent<CameraComponent>(
			debugCamera, inputManager, lightingManager);

		// Sunは位置ではなくTransformの回転で照射方向を決める。
		GameObject& sunGameObject = mainScene.CreateGameObject("Sun");
		TransformData& sunTransform =
			sunGameObject.GetTransform().GetLocalTransform();
		sunTransform.rotate = { 0.785398f, 0.0f, 0.0f };
		sunGameObject.AddComponent<LightComponent>(
			lightingManager, LightComponent::LightType::Directional);

		// Point LightはGameObjectのtranslateが、そのまま光源位置になる。
		GameObject& pointLightGameObject =
			mainScene.CreateGameObject("Point Light");
		TransformData& pointLightTransform =
			pointLightGameObject.GetTransform().GetLocalTransform();
		pointLightTransform.translate = { 0.0f, 2.0f, -3.0f };
		pointLightGameObject.AddComponent<LightComponent>(
			lightingManager, LightComponent::LightType::Point);

		// 2灯目も同じLightingManagerへ別スロットとして登録される。
		GameObject& fillLightGameObject =
			mainScene.CreateGameObject("Blue Fill Light");
		TransformData& fillLightTransform =
			fillLightGameObject.GetTransform().GetLocalTransform();
		fillLightTransform.translate = { -3.0f, 1.5f, 2.0f };
		LightComponent* initialFillLight =
			fillLightGameObject.AddComponent<LightComponent>(
				lightingManager, LightComponent::LightType::Point);
		initialFillLight->GetColor() = { 0.3f, 0.55f, 1.0f, 1.0f };
		initialFillLight->SetIntensity(1.5f);
		initialFillLight->SetRadius(8.0f);

		PrimitiveRendererComponent::TriangleVertices vertices = {
			TextureVertexData{ { -0.5f, -0.5f, 0.0f, 1.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f } }, // 左下
			TextureVertexData{ {  0.0f,  0.5f, 0.0f, 1.0f }, { 0.5f, 0.0f }, { 0.0f, 0.0f, -1.0f } }, // 上
			TextureVertexData{ {  0.5f, -0.5f, 0.0f, 1.0f }, { 1.0f, 1.0f }, { 0.0f, 0.0f, -1.0f } }  // 右下
		};

		// GUIDは各Assetの.metaに保存されている。起動コードにもパスを持たせないため、
		// Resources内でファイルを移動してもAssetManagerの走査結果から解決できる。
		const AssetGuid uvCheckerTextureGuid =
			"003276da-7c56-46b8-bda5-b47d5934d004";
		const AssetGuid monsterBallTextureGuid =
			"e4ddc1f4-e313-4d98-b05f-3b63e12cb113";
		const AssetGuid whiteTextureGuid =
			"90ee89d6-3df7-4b61-9896-c2bf03ad3fc6";
		const AssetGuid cubeModelGuid =
			"e63290df-df47-4d6a-9547-df199eb8dc8e";
		const AssetGuid skySphereModelGuid =
			"6325c2bb-97b9-460d-ab5d-42467e27e53a";
		const AssetGuid skySphereTextureGuid =
			"cfe1e1aa-3f59-4684-b181-38dc03e9f66b";
		const int uvCheckerTextureHandle =
			assetManager->LoadTexture(uvCheckerTextureGuid);
		const int monsterBallTextureHandle =
			assetManager->LoadTexture(monsterBallTextureGuid);
		const int whiteTextureHandle =
			assetManager->LoadTexture(whiteTextureGuid);
		// Prefab内部でAssetが欠けた場合に使う既定テクスチャも設定する。
		prefabManager->Initialize(
			assetManager,
			graphics,
			inputManager,
			whiteTextureHandle,
			whiteTextureGuid);
		PlayModeManager playModeManager;
		playModeManager.Initialize(
			assetManager,
			graphics,
			inputManager,
			whiteTextureHandle,
			whiteTextureGuid);

		Editor editor;
		editor.Initialize(
			assetManager,
			prefabManager,
			graphics,
			inputManager,
			whiteTextureHandle,
			whiteTextureGuid,
			cubeModelGuid);

		// 同じモデルGUIDを複数回Loadしても、同じshared_ptr<Model>が返る。
		std::shared_ptr<Model> cubeModel =
			assetManager->LoadModel(cubeModelGuid);
#ifdef _DEBUG
		// 同一GUIDの再Loadが、同じGPUリソースを返すことを確認する。
		assert(assetManager->LoadTexture(uvCheckerTextureGuid) ==
			uvCheckerTextureHandle);
		assert(assetManager->LoadModel(cubeModelGuid).get() == cubeModel.get());
#endif

		// 天球OBJは専用PSOで読み込む。MTLのmap_Kdからsky_sphere.pngのパスも取得する。
		std::shared_ptr<Model> skySphereModel =
			assetManager->LoadModel(skySphereModelGuid, true);
		const int skySphereTextureHandle =
			assetManager->LoadTexture(skySphereTextureGuid);
		if (lightingManager != nullptr && skySphereTextureHandle >= 0) {
			// 天球と同じ経緯度画像をIBLにも使うと、背景と物体の映り込みが自然につながる。
			lightingManager->SetEnvironmentTextureAsset(
				skySphereTextureHandle,
				skySphereTextureGuid);
			lightingManager->SetEnvironmentIntensity(0.25f);
			lightingManager->SetEnvironmentEnabled(true);
		}

		// 三角形も1個ずつGameObjectとしてSceneに登録する。
		// 頂点、色、UV、テクスチャは各RendererComponentが独立して保持する。
		GameObject& triangleGameObject1 =
			mainScene.CreateGameObject("Triangle 1");
		GameObject& triangleGameObject2 =
			mainScene.CreateGameObject("Triangle 2");
		SampleScene::GameObjectIds sampleGameObjectIds{};
		sampleGameObjectIds.triangles[0] = triangleGameObject1.GetId();
		sampleGameObjectIds.triangles[1] = triangleGameObject2.GetId();
		PrimitiveRendererComponent* initialTriangleRenderers[2] = {
			triangleGameObject1.AddComponent<PrimitiveRendererComponent>(
				primitiveDrawer,
				PrimitiveRendererComponent::PrimitiveType::Triangle,
				uvCheckerTextureHandle,
				uvCheckerTextureGuid),
			triangleGameObject2.AddComponent<PrimitiveRendererComponent>(
				primitiveDrawer,
				PrimitiveRendererComponent::PrimitiveType::Triangle,
				uvCheckerTextureHandle,
				uvCheckerTextureGuid)
		};
		initialTriangleRenderers[0]->SetTriangleVertices(vertices);
		initialTriangleRenderers[1]->SetTriangleVertices(vertices);
		// 三角形ごとに独立したUV変換を持たせる。

		// スプライトの初期化
		GameObject& spriteGameObject = mainScene.CreateGameObject("Sprite");
		TransformData& spriteTransform =
			spriteGameObject.GetTransform().GetLocalTransform();
		spriteTransform = {
			{ 100.0f, 100.0f, 1.0f }, // Scale 
			{ 0.0f, 0.0f, 0.0f },     // Rotate
			{ 200.0f, 200.0f, 0.0f }  // Translate 
		};
		spriteGameObject.AddComponent<SpriteRendererComponent>(
			sprite, uvCheckerTextureHandle, uvCheckerTextureGuid);

		GameObject& sphereGameObject = mainScene.CreateGameObject("Sphere");
		TransformData& sphereTransform =
			sphereGameObject.GetTransform().GetLocalTransform();
		sphereTransform = {
			{ 1.0f, 1.0f, 1.0f }, // Scale 
			{ 0.0f, 0.0f, 0.0f }, // Rotate
			{ 2.0f, 0.0f, 0.0f }  // Translate
		};
		sphereGameObject.AddComponent<PrimitiveRendererComponent>(
			primitiveDrawer,
			PrimitiveRendererComponent::PrimitiveType::Sphere,
			monsterBallTextureHandle,
			monsterBallTextureGuid);

		GameObject& modelGameObject = mainScene.CreateGameObject("Cube Model");
		sampleGameObjectIds.model = modelGameObject.GetId();
		TransformData& modelTransform =
			modelGameObject.GetTransform().GetLocalTransform();
		modelTransform = {
			{ 0.75f, 0.75f, 0.75f },
			{ 0.0f, 0.5f, 0.0f },
			{ -1.5f, 0.0f, 0.0f }
		};
		modelGameObject.AddComponent<ModelRendererComponent>(
			std::move(cubeModel),
			uvCheckerTextureHandle,
			cubeModelGuid,
			uvCheckerTextureGuid);

		// 青いFill LightをCubeの子にして、Cubeの移動・回転・拡縮へ追従させる。
		// SetParentはローカル座標を維持するため、現在値がCube基準の相対位置になる。
		const bool fillLightParented =
			fillLightGameObject.SetParent(&modelGameObject);
		assert(fillLightParented);
		(void)fillLightParented;
#ifdef _DEBUG
		// Cubeの親を自分の子へ変更すると循環するため、必ず拒否される。
		const bool hierarchyCycleRejected =
			!modelGameObject.SetParent(&fillLightGameObject);
		assert(hierarchyCycleRejected);
#endif

		// OBJモデルが周囲へ返す反射光の近似パラメーター。
		// 色はmodelColorを使うため、モデルを赤くすると近くの物体にも赤い光が回り込む。
		constexpr bool kEnableModelBounceLight = true;
		constexpr float kModelBounceIntensity = 0.75f;
		constexpr float kModelBounceRadius = 6.0f;
		constexpr float kModelBounceDecay = 2.0f;
		const Vector3 kModelBounceOffset = { 0.0f, 0.0f, 0.0f };

		// 元のOBJは半径約1000なので、遠クリップ面(1000)の内側に収まるよう半径500相当にする。
		// translateは毎フレーム、デバッグカメラの座標に更新する。
		GameObject& skySphereGameObject =
			mainScene.CreateGameObject("Sky Sphere");
		sampleGameObjectIds.skySphere = skySphereGameObject.GetId();
		TransformData& skySphereTransform =
			skySphereGameObject.GetTransform().GetLocalTransform();
		skySphereTransform = {
			{ 0.5f, 0.5f, 0.5f },
			{ 0.0f, 0.0f, 0.0f },
			{ 0.0f, 0.0f, 0.0f }
		};
		const int skySphereFallbackTextureHandle =
			skySphereTextureHandle >= 0
			? skySphereTextureHandle
			: whiteTextureHandle;
		const AssetGuid& skySphereFallbackTextureGuid =
			skySphereTextureHandle >= 0
			? skySphereTextureGuid
			: whiteTextureGuid;
		ModelRendererComponent* initialSkySphereRenderer =
			skySphereGameObject.AddComponent<ModelRendererComponent>(
				std::move(skySphereModel),
				skySphereFallbackTextureHandle,
				skySphereModelGuid,
				skySphereFallbackTextureGuid);
		initialSkySphereRenderer->SetLightingEnabled(false);
		initialSkySphereRenderer->SetRenderOrder(
			RendererComponent::kSkyRenderOrder);

#ifdef _DEBUG
		DebugSelfTests::RunPhysics();
		DebugSelfTests::RunVisualScript();
		DebugSelfTests::RunSkeletalAnimation();
		DebugSelfTests::RunPrefab(
			mainScene, *prefabManager, *assetManager);

		// 新規Sceneがパスを保存せず、GUIDだけを保存することを起動時に検証する。
		SceneSerializer assetSceneVerifier;
		assetSceneVerifier.Initialize(
			assetManager,
			graphics,
			inputManager,
			whiteTextureHandle,
			whiteTextureGuid);
		std::string serializedScene;
		std::string serializeMessage;
		assert(assetSceneVerifier.SerializeToString(
			mainScene, serializedScene, serializeMessage));
		assert(serializedScene.find("\"modelGuid\"") != std::string::npos);
		assert(serializedScene.find("\"textureGuid\"") != std::string::npos);
		assert(serializedScene.find("\"modelPath\"") == std::string::npos);
		assert(serializedScene.find("\"texturePath\"") == std::string::npos);
		assert(lightingManager != nullptr);
		DebugSelfTests::RunPlayMode(
			mainScene, playModeManager, *lightingManager);
#endif

		std::string playModeMessage =
			"Edit Mode: press Play to clone and run the Scene.";
		// Debug EditorとRelease Gameの両方で、Editorから保存したSceneを
		// 起動Sceneとして読み込む。DebugはEdit Modeのまま開く。
		std::string startupSceneMessage;
		// The defaults loaded so far stay for the whole run; scene assets come and go after this.
		graphics->GetTextureManager()->PinLoaded();
#ifndef USE_IMGUI
		(void)releaseUnused;
		playModeManager.SetReleaseUnusedAssets(true);
#else
		playModeManager.SetReleaseUnusedAssets(releaseUnused);
#endif
		const bool startupSceneLoaded = SampleScene::LoadStartup(
			mainScene,
			*assetManager,
			*graphics,
			inputManager,
			whiteTextureHandle,
			whiteTextureGuid,
			startupSceneMessage);
		if (!startupSceneLoaded) {
#ifdef USE_IMGUI
			// Editorでは新規Sceneを修正・保存できるよう、組み込みSceneを維持する。
			const std::string warningMessage =
				"Debug startup Scene load failed.\n\n" +
				startupSceneMessage +
				"\n\nThe built-in Scene will remain open.";
			Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Scene, warningMessage);
			MessageBoxA(
				nullptr,
				warningMessage.c_str(),
				"CG2 Scene Load Warning",
				MB_OK | MB_ICONWARNING);
			playModeMessage = startupSceneMessage;
#else
			// Releaseでは必要なSceneがない状態で実行を続けない。
			const std::string errorMessage =
				"Release Scene load failed.\n\n" + startupSceneMessage;
			Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Engine, errorMessage);
			if (smokeFrames == 0) {
				MessageBoxA(
					nullptr,
					errorMessage.c_str(),
					"Scene Load Error",
					MB_OK | MB_ICONERROR);
			}
			return -1;
#endif
		}

		if (buildShaderCache || checkScenes) {
			// Materials compile when a scene loads, so loading every scene fills the cache with
			// what the game can use. Effects started later from scripts may still be missing.
			SceneSerializer cacheLoader;
			cacheLoader.Initialize(assetManager, graphics, inputManager, whiteTextureHandle, whiteTextureGuid);
			GameProject project;
			std::string cacheMessage;
			if (project.Load("Resources/GameProject.json", cacheMessage)) {
				for (const auto& guid : project.GetState().sceneOrder) {
					Scene cacheScene;
					cacheScene.SetAssetManager(assetManager);
					cacheScene.SetPrefabManager(prefabManager);
					const auto path = assetManager->GetAssetPath(guid);
					if (path.empty()) {
						sceneFailures += "Scene file is not registered: " + guid + "\n";
					} else if (!cacheLoader.Load(cacheScene, path, cacheMessage)) {
						Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Scene, cacheMessage, Diagnostics::Place{0, {}, {}, 0, {}, path});
						sceneFailures += path + ": " + cacheMessage + "\n";
					}
				}
			} else {
				sceneFailures += "Resources/GameProject.json: " + cacheMessage + "\n";
			}
			for (const auto& asset : assetManager->GetAssets(AssetType::Material)) {
				assetManager->LoadMaterial(asset.guid);
			}
		}

		if (startupSceneLoaded) {
			// Sample game logicはIDでObjectを検索するため、保存JSONのIDへ接続し直す。
			// Objectが削除またはRenameされている場合は0にして、その処理だけを安全にSkipする。
			SampleScene::ResolveGameObjectIds(
				mainScene, sampleGameObjectIds);
			playModeMessage = startupSceneMessage;
#ifdef USE_IMGUI
			// 起動前の組み込みScene用Selection／Undo履歴を残さない。
			editor.ResetSceneContext(mainScene);
#endif
		}

#ifdef USE_IMGUI
        if (!editor.InitializeComposition(mainScene,startupSceneMessage,"Resources/GameProject.json",startupSceneLoaded ? std::string{} : std::string{"Resources/Scenes/MainScene.json"})) {
            playModeMessage = startupSceneMessage;
        }
        Editor::PlayModeRequest pendingPlayRequest = Editor::PlayModeRequest::None;
#endif

#ifndef USE_IMGUI
		// JSONから復元したEdit Sceneを複製し、起動時からゲーム実行状態にする。
		if (!playModeManager.StartPlay(mainScene, playModeMessage)) {
			const std::string errorMessage =
				"Failed to start Play Mode.\n\n" + playModeMessage;
			Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Engine, errorMessage);
			MessageBoxA(
				nullptr,
				errorMessage.c_str(),
				"CG2 Play Mode Error",
				MB_OK | MB_ICONERROR);
			return -1;
		}
		inputManager->LoadUserBindings(GameDataDirectory(engine.GetGameInfo().company, engine.GetGameInfo().DataFolder()) / L"Input.json");
		inputManager->SetVibrationStrength(engine.GetDisplaySettings().vibration);
#endif

		OutputDebugStringA("Loop Start\n");

		while (engine.ProcessMessage())
		{
            // The previous frame is finished. Keep the upload command list open for new scene assets.
            { CG2_PROFILE("frame: begin draw"); graphics->BeginDraw(); }
#ifdef USE_IMGUI
            { CG2_PROFILE("frame: composition"); if (!playModeManager.IsPlaying() && editor.ProcessCompositionFrame(mainScene)) { SampleScene::ResolveGameObjectIds(mainScene,sampleGameObjectIds); } }
			const Editor::PlayModeRequest playModeRequest = std::exchange(pendingPlayRequest, Editor::PlayModeRequest::None);
			if (playModeRequest == Editor::PlayModeRequest::Start || playModeRequest == Editor::PlayModeRequest::StartStartup) {
				if (editor.StartCompositionPlay(playModeManager, mainScene, playModeMessage, playModeRequest == Editor::PlayModeRequest::StartStartup)) {
					// A separate personal file, so trying a key change in the editor is not shared.
					inputManager->LoadUserBindings(".local/Editor/PlayerInput.json");
					editor.ResetSceneContext(
						playModeManager.GetActiveScene(mainScene));
				}
			} else if (playModeRequest == Editor::PlayModeRequest::Stop) {
				if (playModeManager.StopPlay(mainScene, playModeMessage)) {
					inputManager->ClearUserBindings();
					inputManager->StopVibration();
					inputManager->SetVibrationSuspended(false);
					editor.ResetSceneContext(mainScene);
				}
			}
#endif
            if (playModeManager.ApplyPendingSceneChange(playModeMessage, engine.GetDeltaTime())) {
                SampleScene::ResolveGameObjectIds(playModeManager.GetActiveScene(mainScene),sampleGameObjectIds);
#ifdef USE_IMGUI
                editor.ResetSceneContext(playModeManager.GetActiveScene(mainScene));
#endif
            }

            //============//
            // ゲーム処理 //
            //============//

            // Engineが実測した秒数。速度に掛けることで、60FPSでも144FPSでも同じ速さになる。
			const float deltaTime = engine.GetDeltaTime();
			Scene& activeScene = playModeManager.GetActiveScene(mainScene);
			const bool isPlaying = playModeManager.IsPlaying();

            const float simulationDelta = activeScene.GetGameSession()->HasDebugCommand() ? 1.0f / 60.0f : deltaTime;
			// ゲーム固有処理もPlay中だけ実行する。
			// Edit中はHierarchyやInspectorでSceneを編集しても、座標やゲーム状態が進まない。
			if (isPlaying && activeScene.ShouldBeginRuntimeFrame()) {
			constexpr float kTriangleRotateSpeed = 0.6f; // 1秒あたりの回転量（ラジアン）
			if (GameObject* triangle =
				activeScene.FindGameObject(sampleGameObjectIds.triangles[0]);
				triangle != nullptr && triangle->GetName() == "Triangle 1") {
				triangle->GetTransform().GetLocalTransform().rotate.y -=
					kTriangleRotateSpeed * simulationDelta;
			}
			if (GameObject* triangle =
				activeScene.FindGameObject(sampleGameObjectIds.triangles[1]);
				triangle != nullptr && triangle->GetName() == "Triangle 2") {
				triangle->GetTransform().GetLocalTransform().rotate.x -=
					kTriangleRotateSpeed * simulationDelta;
			}


			}

			//================//
			// -- 描画処理 -- //
			//================//
			// 1. バックバッファをクリアし、描画コマンドの記録を開始する。


			// ReleaseではImGuiが存在しないため常に操作を許可し、
			// DebugではImGui操作中だけカメラのマウス入力を止める。
			bool allowDebugCameraMouseControl = true;
#ifdef USE_IMGUI
			allowDebugCameraMouseControl = editor.IsViewportHovered();
#endif
			if (!isPlaying) {
				// Edit Mode owns a separate Scene View camera. Copy only its
				// state to the render camera; never modify CameraComponent.
				// Map editing drives the camera from the walking player instead.
				if (editorCamera != nullptr && inputManager != nullptr && !editor.IsMapEditing()) {
					editorCamera->Update(
						*inputManager, allowDebugCameraMouseControl);
				}
				if (editorCamera != nullptr && debugCamera != nullptr) {
					debugCamera->SetState(
						editorCamera->GetTarget(),
						editorCamera->GetYaw(),
						editorCamera->GetPitch(),
						editorCamera->GetDistance(),
						editorCamera->IsOrthographic(),
						editorCamera->GetFovY(),
						editorCamera->GetNearClip(),
						editorCamera->GetFarClip());
					if (lightingManager != nullptr) {
						lightingManager->SetCameraPosition(
							editorCamera->GetPosition());
					}
				}
			} else {
				for (const std::unique_ptr<GameObject>& gameObject :
					activeScene.GetGameObjects()) {
					if (CameraComponent* cameraComponent =
						gameObject->GetComponent<CameraComponent>()) {
						cameraComponent->SetMouseControlEnabled(
							allowDebugCameraMouseControl);
						break;
					}
				}
			}
			// Componentと将来のVisual ScriptノードはPlay Sceneだけを更新する。
			if (isPlaying) {
				inputManager->SetVibrationSuspended(activeScene.GetGameSession()->IsGamePaused());
				{ CG2_PROFILE("frame: scene update"); activeScene.Update(deltaTime); }
			}
			// .prefabが外部で変更された場合、同じGUIDの全インスタンスを更新する。
			if (!activeScene.HasPendingDebugFrame()) { prefabManager->Update(activeScene); }

#ifdef USE_IMGUI
			EditorContext editorContext{
				activeScene,
				isPlaying,
				playModeMessage
			};
			{ CG2_PROFILE("frame: editor"); editor.Draw(editorContext); }
            if (isPlaying && !activeScene.GetGameSession()->IsPaused() && inputManager != nullptr) {
                const auto pointer = editor.GetUICanvasPointer();
                activeScene.ProcessUIInput(
                    pointer.x, pointer.y, inputManager->IsMouseTriggered(MouseButton::Left),
                    inputManager->IsMouseReleased(MouseButton::Left), editor.IsViewportHovered(),
                    editor.GetUICanvasLogicalSize(),
                    static_cast<float>(inputManager->GetMouseWheelDelta()) / WHEEL_DELTA);
                if (editor.IsViewportHovered()) {
                    ProcessUINavigation(activeScene, *inputManager, editor.GetUICanvasLogicalSize());
                }
                activeScene.UpdateUI(deltaTime);
            }
#else
            if (isPlaying && !activeScene.GetGameSession()->IsPaused() && inputManager != nullptr) {
                // The mouse moves in window pixels; UI is laid out in render pixels.
                POINT pointer = inputManager->GetMousePosition();
                pointer.x = std::lround(pointer.x * engine.GetDisplaySettings().renderScale);
                pointer.y = std::lround(pointer.y * engine.GetDisplaySettings().renderScale);
                const auto mapping =
                    UILayout::Map(activeScene, static_cast<float>(graphics->GetWindowWidth()),
                                  static_cast<float>(graphics->GetWindowHeight()));
                const auto uiPointer =
                    mapping.ToCanvas(static_cast<float>(pointer.x), static_cast<float>(pointer.y));
                activeScene.ProcessUIInput(uiPointer.x, uiPointer.y,
                                           inputManager->IsMouseTriggered(MouseButton::Left),
                                           inputManager->IsMouseReleased(MouseButton::Left),
                                           mapping.content.Contains(static_cast<float>(pointer.x),
                                                                    static_cast<float>(pointer.y)),
                                           mapping.logical,
                                           static_cast<float>(inputManager->GetMouseWheelDelta()) / WHEEL_DELTA);
                ProcessUINavigation(activeScene, *inputManager, mapping.logical);
                activeScene.UpdateUI(deltaTime);
            }
#endif

			// 反射元モデルの現在座標と色から、このフレームのBounceLightを生成する。
			// 同じ方法でGenerateBounceLightを複数回呼べば、別モデルも反射光源にできる。
			GameObject* currentModelObject =
				activeScene.FindGameObject(sampleGameObjectIds.model);
			ModelRendererComponent* currentModelRenderer =
				currentModelObject != nullptr &&
				currentModelObject->GetName() == "Cube Model"
				? currentModelObject->GetComponent<ModelRendererComponent>()
				: nullptr;
			if (isPlaying && !activeScene.GetGameSession()->IsPaused() && lightingManager != nullptr && currentModelObject != nullptr &&
				currentModelRenderer != nullptr &&
				currentModelRenderer->GetModel() != nullptr && kEnableModelBounceLight) {
				const Vector4& modelColor = currentModelRenderer->GetColor();
				const Vector3 modelWorldPosition =
					currentModelObject->GetTransform().GetWorldPosition();
				const Vector3 bouncePosition = {
					modelWorldPosition.x + kModelBounceOffset.x,
					modelWorldPosition.y + kModelBounceOffset.y,
					modelWorldPosition.z + kModelBounceOffset.z
				};
				const Color4 bounceColor = {
					modelColor.x, modelColor.y, modelColor.z, modelColor.w
				};
				lightingManager->GenerateBounceLight(
					bouncePosition,
					bounceColor,
					kModelBounceIntensity,
					kModelBounceRadius,
					kModelBounceDecay);
			}

			// 天球の中心をカメラへ追従させる。実際の描画はModelRendererComponentが行う。
			if (isPlaying && !activeScene.GetGameSession()->IsPaused() && debugCamera != nullptr) {
				if (GameObject* skySphereObject =
					activeScene.FindGameObject(sampleGameObjectIds.skySphere);
					skySphereObject != nullptr &&
					skySphereObject->GetName() == "Sky Sphere") {
					skySphereObject->GetTransform().GetLocalTransform().translate =
						debugCamera->GetPosition();
				}
			}

			// Positioned sounds are heard from where the camera is looking.
			if (audioManager != nullptr && debugCamera != nullptr) {
				const Vector3 ears = debugCamera->GetPosition();
				Vector3 forward = debugCamera->GetTarget() - ears;
				if (forward.Length() > 0.0001f) {
					forward.Normalize();
					audioManager->SetListener(ears, forward, {0.0f, 1.0f, 0.0f});
				}
			}

			// DebugではScene/Game View用Textureへ描画し、ImGui::Imageで表示する。
            { CG2_PROFILE("frame: render + present");
#ifdef USE_IMGUI
            if (editor.IsViewportVisible())
                graphics->RenderSceneView(activeScene, editor.GetViewportWidth(),
                                          editor.GetViewportHeight(), editor.IsSceneGridVisible(),
                                          isPlaying ? Rendering::RenderView::Kind::Game
                                                    : Rendering::RenderView::Kind::EditorScene,
                                          [&] {
                                              if (!isPlaying)
                                                  editor.RenderSelectionOutline(activeScene);
                                          });
#else
            graphics->RenderSceneView(activeScene, graphics->GetEditorViewportTextureWidth(),
                                      graphics->GetEditorViewportTextureHeight());
#endif


			// 3. コマンドをGPUへ実行させ、描画済みバックバッファを画面へ表示する。
			graphics->EndDraw();
            }
            playModeManager.NotifyFramePresented();
            engine.ApplyDisplayRequest(
                playModeManager.GetActiveScene(mainScene).GetGameSession()->displayRequest);
            if (smokeFrames > 0 && --smokeFrames == 0) {
                break;
            }

#ifdef USE_IMGUI
			// 現在のSceneをこのフレームで使い終えてから切り替える。
			// StopでPlay Sceneを破棄しても、上のactiveScene参照が残っていないため安全。
            pendingPlayRequest = editor.ConsumePlayModeRequest();
            FrameProfiler::EndFrame();
#endif

		}
#ifdef USE_IMGUI
        if (playModeManager.IsPlaying()) {
            playModeManager.StopPlay(mainScene, playModeMessage);
            editor.ResetSceneContext(mainScene);
        }
        editor.SavePersonalWorkspace(mainScene);
        editor.FinishAutosave(mainScene);
#endif
    }

#ifdef _DEBUG
	Microsoft::WRL::ComPtr<IDXGIDebug1> dxgiDebug;
	if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiDebug)))) {
		// 生き残っているオブジェクトを詳細に出力ウィンドウに表示する
		dxgiDebug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_ALL);
	}
#endif

	CoUninitialize();
	if (checkScenes) {
		// Written even when empty, so a stale report from an earlier run cannot be mistaken for this one.
		std::error_code directoryError;
		std::filesystem::create_directories(".local/Validation", directoryError);
		std::ofstream(".local/Validation/SceneCheck.txt", std::ios::binary) << sceneFailures;
		if (!sceneFailures.empty())
			return 3;
	}
	return 0;
}
