#include "PlayModeManager.h"

#include "Graphics.h"
#include "Scene.h"
#include "LightComponent.h"
#include "AudioManager.h"
#include "VisualScriptComponent.h"
#include "SceneNavigator.h"
#include "AssetManager.h"
#include "ScenePreloader.h"
#include "TextureManager.h"
#include "VisualScriptAuthoring.h"
#include "GameSave.h"

#include <unordered_map>
#include <utility>

namespace {
void CaptureBreakpoints(const Scene& scene,const std::shared_ptr<SceneNavigationState>& navigation) {
    if(navigation==nullptr||navigation->currentGuid.empty()) { return; }
    auto& points=navigation->breakpoints[navigation->currentGuid];points.clear();
    for(const auto& object:scene.GetGameObjects()) { if(const auto* script=object->GetComponent<VisualScriptComponent>()) { points[object->GetId()]=script->GetBreakpoints(); } }
}
}
PlayModeManager::~PlayModeManager() = default;

void PlayModeManager::BeginPreload(const std::string& path, const std::string& guid,
                                   GameSession& session) {
    if (assetManager_ == nullptr || graphics_ == nullptr) {
        return;
    }
    std::string text;
    const auto navigation = session.GetSceneNavigation();
    if (navigation != nullptr && navigation->snapshots.contains(guid)) {
        text = navigation->snapshots.at(guid);
    } else {
        std::string ignored;
        if (!VisualScriptAuthoring::ReadText(path, text, ignored)) {
            return; // The normal load reports the problem.
        }
    }
    std::unordered_map<AssetGuid, AssetInfo> assets;
    for (int type = static_cast<int>(AssetType::Model);
         type <= static_cast<int>(AssetType::TuningPreset); ++type) {
        for (auto& asset : assetManager_->GetAssets(static_cast<AssetType>(type))) {
            assets.emplace(asset.guid, std::move(asset));
        }
    }
    if (!preloader_) {
        preloader_ = std::make_shared<ScenePreloader>();
    }
    preloader_->Start(std::move(text), std::move(assets), graphics_->GetTextureManager());
    session.loadingProgress = 0;
}

void PlayModeManager::Initialize(
    AssetManager* assetManager,
    Graphics* graphics,
    InputManager* inputManager,
    int defaultTextureHandle,
    std::string defaultTextureGuid) {
    graphics_ = graphics;
    assetManager_ = assetManager;
    sceneSerializer_.Initialize(
        assetManager,
        graphics,
        inputManager,
        defaultTextureHandle,
        std::move(defaultTextureGuid));
}

bool PlayModeManager::StartPlay(
    Scene& editScene,
    std::string& resultMessage, const std::string& playSnapshot, std::shared_ptr<SceneNavigationState> navigation) {
    if (IsPlaying()) {
        resultMessage = "Play Mode is already running.";
        return false;
    }

    // ファイルへ保存せず、現在編集中の状態をメモリ上のJSONへ退避する。
    // このJSONから実行用Sceneを作るため、GameObject IDや親子関係も維持される。
    std::string snapshot;
    if (!sceneSerializer_.SerializeToString(
        editScene, snapshot, resultMessage)) {
        return false;
    }

    // Edit SceneのLightなどが外部Managerへ登録されたまま複製すると二重登録になる。
    // enabledフラグは変更せず、実行時コールバックだけを一時停止する。
    editScene.SuspendRuntimeCallbacks();

    auto newPlayScene = std::make_unique<Scene>(editScene.GetName());
    if (!sceneSerializer_.DeserializeFromString(
        *newPlayScene, playSnapshot.empty() ? snapshot : playSnapshot, resultMessage)) {
        newPlayScene.reset(); editScene.ResumeRuntimeCallbacks();
        std::string ignored; sceneSerializer_.ApplySettingsFromJson(snapshot,ignored);
        return false;
    }

    if (navigation == nullptr) { navigation = editScene.GetGameSession()->GetSceneNavigation(); }
    auto frozen = navigation != nullptr ? std::make_shared<SceneNavigationState>(*navigation) : nullptr;
    if (frozen != nullptr) {
        frozen->requestedGuid.clear();
        if (!frozen->ApplyScripts(*newPlayScene, frozen->currentGuid, resultMessage)) {
            newPlayScene.reset(); editScene.ResumeRuntimeCallbacks(); std::string ignored; sceneSerializer_.ApplySettingsFromJson(snapshot,ignored); return false;
        }
    }
    newPlayScene->SetPrefabManager(editScene.GetPrefabManager());
    newPlayScene->SetMediaServices(editScene.GetAudioManager(), editScene.GetShaderManager());
    newPlayScene->SetGameSession(std::make_shared<GameSession>(*editScene.GetGameSession()));
    newPlayScene->GetGameSession()->SetSceneNavigation(std::move(frozen));
    // Pressing Play picks up translations edited since the last run.
    {
        std::string localizationError;
        if (!newPlayScene->GetGameSession()->GetLocalization().LoadDirectory("Resources/Localization", localizationError)) {
            newPlayScene->GetGameSession()->lastError = localizationError;
        }
    }
    newPlayScene->GetGameSession()->ClearSceneRequest();
    newPlayScene->GetGameSession()->Transition().Reset();
    transitionPath_.clear();
    transitionGuid_.clear();
    newPlayScene->GetGameSession()->ResetRuntimeFrame();
    newPlayScene->GetGameSession()->ResetDebugger();
    newPlayScene->SetRuntimeUpdateEnabled(true);
    editSceneSnapshot_ = std::move(snapshot);
    playScene_ = std::move(newPlayScene);
    mode_ = Mode::Play;
    resultMessage = "Play Mode started. Scene was cloned in memory.";
    return true;
}

bool PlayModeManager::ApplyPendingSceneChange(std::string& resultMessage, float unscaledDelta) {
    if (!IsPlaying() || playScene_ == nullptr || playScene_->HasPendingDebugFrame()) { return false; }
    auto session = playScene_->GetGameSession();
    auto& transition = session->Transition();
    const auto navigation = session->GetSceneNavigation();
    std::string path, guid;
    if (transition.Active()) {
        transition.Advance(unscaledDelta);
        if (transition.ReadyToReveal() || (transition.Initializing() && session->IsPaused())) {
            transition.Reveal();
            return false;
        }
        if (preloader_ && preloader_->Active()) {
            session->loadingProgress = preloader_->Progress();
        }
        if (!transition.ReadyToLoad())
            return false;
        // The cover is fully up. Keep drawing it until the files are ready.
        if (preloader_ && preloader_->Active() && !preloader_->Finished())
            return false;
        path = transitionPath_;
        guid = transitionGuid_;
        if (path.empty()) {
            transition.Reveal();
            return false;
        }
    } else {
        path = session->ConsumeSceneRequest();
        if (path.empty())
            return false;
        guid = navigation ? std::exchange(navigation->requestedGuid, {}) : std::string{};
        if (guid.empty() && navigation)
            for (const auto& [id, file] : navigation->paths)
                if (SceneNavigationState::PathKey(file) == SceneNavigationState::PathKey(path)) {
                    guid = id;
                    break;
                }
        SceneTransitionSettings settings;
        if (navigation) {
            auto found = navigation->project.transitions.find(navigation->currentGuid);
            if (found != navigation->project.transitions.end())
                settings = found->second;
        }
        if (settings.kind != SceneTransitionSettings::Kind::None) {
            transitionPath_ = path;
            transitionGuid_ = guid;
            BeginPreload(path, guid, *session);
            transition.Begin(settings);
            transition.Advance(unscaledDelta);
            if (transition.ReadyToReveal() || (transition.Initializing() && session->IsPaused())) {
                transition.Reveal();
                return false;
            }
            return false;
        }
    }
    if (preloader_) {
        preloader_->Reset();
    }
    session->loadingProgress = -1;
    if (graphics_)
        graphics_->FlushGpu();
    transitionPath_.clear();
    transitionGuid_.clear();
    CaptureBreakpoints(*playScene_,navigation);
    // Each load during the next scene's construction counts as a use of that texture.
    if (releaseUnusedAssets_ && graphics_ != nullptr && graphics_->GetTextureManager() != nullptr) {
        graphics_->GetTextureManager()->BeginGeneration();
    }
    auto next = std::make_unique<Scene>(); std::string previous;
    if (!sceneSerializer_.SerializeToString(*playScene_, previous, resultMessage)) {
        transition.Reveal();
        session->lastError = resultMessage;
        return false;
    }
    playScene_->SuspendRuntimeCallbacks();
    const bool cached = navigation != nullptr && navigation->snapshots.contains(guid);
    if (!(cached ? sceneSerializer_.DeserializeFromString(*next,navigation->snapshots.at(guid),resultMessage) : sceneSerializer_.Load(*next,path,resultMessage)) ||
        (navigation != nullptr && !navigation->ApplyScripts(*next,guid,resultMessage))) {
        next.reset(); playScene_->ResumeRuntimeCallbacks(); std::string ignored; sceneSerializer_.ApplySettingsFromJson(previous,ignored);
        transition.Reveal();
        session->lastError = resultMessage;
        return false;
    }
    for (const auto& object : next->GetGameObjects()) {
        for (const auto& component : object->GetComponents()) {
            if (auto* light = dynamic_cast<LightComponent*>(component.get())) { light->ApplyLight(); }
        }
    }
    next->SetPrefabManager(playScene_->GetPrefabManager());
    next->SetMediaServices(playScene_->GetAudioManager(),playScene_->GetShaderManager());
    GameSave::RememberScene(*playScene_);
    session->ResetTime();
    if (auto* audio = playScene_->GetAudioManager()) { audio->ResumeAllBuses(); }
    next->SetGameSession(session); next->SetRuntimeUpdateEnabled(true);
    playScene_ = std::move(next);
    if (graphics_ != nullptr && graphics_->GetTextureManager() != nullptr) {
        graphics_->GetTextureManager()->ClearPreparedTextures();
    }
    if (releaseUnusedAssets_ && assetManager_ != nullptr) {
        // The GPU was flushed above and the old scene is destroyed, so nothing still draws with them.
        assetManager_->ReleaseUnusedAssets();
    }
    if (releaseUnusedAssets_) {
        if (auto* audio = playScene_->GetAudioManager()) { audio->ReleaseUnusedSounds(); }
    }
    if (navigation != nullptr) { navigation->currentGuid = guid; }
    if (session->IsPaused())
        transition.Reveal();
    else
        transition.Prepare();
    session->lastError.clear();
    {
        std::string restoreError;
        if (!GameSave::RestoreScene(*playScene_, restoreError)) { session->lastError = restoreError; }
    }
    resultMessage = "Scene changed: " + path;
    return true;
}

void PlayModeManager::NotifyFramePresented() {
    if (IsPlaying() && playScene_)
        playScene_->GetGameSession()->Transition().MarkPresented();
}

bool PlayModeManager::StopPlay(
    Scene& editScene,
    std::string& resultMessage) {
    if (!IsPlaying() || playScene_ == nullptr) {
        resultMessage = "Play Mode is not running.";
        return false;
    }

    // 描画中のComponentをGPUが参照し終えてから、実行用Sceneを破棄する
    if (graphics_ != nullptr) {
        graphics_->FlushGpu();
    }
    // Breakpoints are editor configuration. Preserve changes made while playing,
    // while discarding game state and runtime-created objects as usual.
    struct Breakpoints { GameObject::Id owner; std::string path; std::set<int> nodes; };
    std::vector<Breakpoints> breakpoints;
    if (playScene_->GetName() == editScene.GetName()) {
        for (const auto& object : playScene_->GetGameObjects()) {
            if (const auto* script = object->GetComponent<VisualScriptComponent>()) {
                breakpoints.push_back({object->GetId(), script->GetScriptPath(), script->GetBreakpoints()});
            }
        }
    }
    const auto runtimeNavigation=playScene_->GetGameSession()->GetSceneNavigation();
    CaptureBreakpoints(*playScene_,runtimeNavigation);
    if(runtimeNavigation!=nullptr) {
        if(const auto editNavigation=editScene.GetGameSession()->GetSceneNavigation()) { editNavigation->breakpoints=runtimeNavigation->breakpoints; }
    }
    transitionPath_.clear();
    transitionGuid_.clear();
    playScene_->GetGameSession()->Transition().Reset();
    playScene_->CancelDebugFrame();
    if (auto* audio = playScene_->GetAudioManager()) { audio->SetPlaybackPaused(false); audio->ResumeAllBuses(); }
    playScene_->SetRuntimeUpdateEnabled(false);
    playScene_.reset();
    mode_ = Mode::Edit;

    // 開始前のスナップショットを復元する
    // これによりPlay中のTransform変更、Component追加、GameObject生成などは残らない
    if (!sceneSerializer_.DeserializeFromString(
        editScene, editSceneSnapshot_, resultMessage)) {
        // スナップショットはStartPlay時に検証済みだが、万一の失敗時も
        // Edit SceneのLightなどを再登録し、編集を継続できるようにする
        editScene.ResumeRuntimeCallbacks();
        editScene.SetRuntimeUpdateEnabled(false);
        editSceneSnapshot_.clear();
        return false;
    }

    for (const auto& config : breakpoints) {
        auto* object = editScene.FindGameObject(config.owner);
        auto* script = object != nullptr ? object->GetComponent<VisualScriptComponent>() : nullptr;
        if (script == nullptr || script->GetScriptPath() != config.path) { continue; }
        const auto old = script->GetBreakpoints();
        for (int id : old) { script->SetBreakpoint(id, false); }
        for (int id : config.nodes) { if (script->GetGraph().FindNode(id) != nullptr) { script->SetBreakpoint(id, true); } }
    }
    editScene.SetRuntimeUpdateEnabled(false);
    editSceneSnapshot_.clear();
    resultMessage = "Play Mode stopped. Runtime changes were discarded.";
    return true;
}

Scene& PlayModeManager::GetActiveScene(Scene& editScene) const {
    if (IsPlaying() && playScene_ != nullptr) {
        return *playScene_;
    }
    return editScene;
}
