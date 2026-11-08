#include "Editor.h"
#include "FrameProfiler.h"
#include "AssetManager.h"
#include "CameraComponent.h"
#include "DebugCamera.h"
#include "Graphics.h"
#include "PlayModeManager.h"
#include "Scene.h"
#include "SceneNavigator.h"
#include "VisualScriptAuthoring.h"
#include "LightingManager.h"
#include <algorithm>
#include <filesystem>
#include <chrono>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

namespace {
std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}
void PathBuffer(std::array<char, 260>& buffer, const std::string& path) {
    buffer.fill(0);
    std::copy_n(path.data(), (std::min)(path.size(), buffer.size() - 1), buffer.data());
}
} // namespace
bool Editor::InitializeComposition(Scene& scene, std::string& error, const std::string& projectPath,
                                   const std::string& initialPath) {
    if (assetManager_ == nullptr) {
        error = "AssetManagerが必要です。";
        return false;
    }
    documents_.Initialize(&sceneSerializer_, assetManager_, graphics_, inputManager_);
    gameProject_.SetPath(projectPath);
    std::error_code ec;
    const auto path = std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(projectPath.data()), projectPath.size()));
    std::string active;
    if (std::filesystem::exists(path, ec)) {
        if (!gameProject_.Load(projectPath, error)) {
            compositionError_ = error;
            return false;
        }
        active = gameProject_.GetState().startupSceneGuid;
        if (!initialPath.empty()) {
            active = assetManager_->ImportScene(initialPath, &error);
        }
    } else {
        const std::string file =
            initialPath.empty() ? "Resources/Scenes/MainScene.json" : initialPath;
        active = assetManager_->ImportScene(file, &error);
        if (active.empty() || !gameProject_.Add(active, error)) {
            compositionError_ = error;
            return false;
        }
        const auto directory =
            std::filesystem::path(
                std::u8string(reinterpret_cast<const char8_t*>(file.data()), file.size()))
                .parent_path();
        std::vector<std::string> candidates;
        for (std::filesystem::directory_iterator it(directory, ec), end; it != end && !ec;
             it.increment(ec)) {
            if (it->is_regular_file() && it->path().extension() == ".json") {
                candidates.push_back(Utf8(it->path()));
            }
        }
        std::sort(candidates.begin(), candidates.end());
        for (const auto& candidate : candidates) {
            std::string ignored;
            const auto guid = assetManager_->ImportScene(candidate, &ignored);
            if (!guid.empty() && !gameProject_.Contains(guid)) {
                gameProject_.Add(guid, ignored);
            }
        }
    }
    if (active.empty()) {
        active = assetManager_->ImportScene("Resources/Scenes/MainScene.json", &error);
    }
    if (active.empty() || !documents_.Adopt(scene, active, error)) {
        compositionError_ = error;
        return false;
    }
    for (const auto& guid : gameProject_.GetState().sceneOrder) {
        std::string ignored;
        documents_.Track(guid, ignored);
    }
    compositionEnabled_ = true;
    InitializeTeamWorkspace(scene);
    nextAutosave_ = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count() + 60.0;
    // A copy of a scene this project does not have, such as one left by a deleted branch, cannot be
    // restored, so it is removed instead of being asked about at every start.
    for (auto& entry : EditorAutosave::List(teamRoot_)) {
        std::string ignored;
        if (documents_.Track(entry.guid, ignored)) {
            autosaveRecovery_.push_back(std::move(entry));
        } else {
            EditorAutosave::Remove(teamRoot_, entry.guid);
        }
    }
    compositionError_.clear();
    PathBuffer(scenePath_, documents_.Find(active)->path);
    documents_.Find(active)->history = history_;
    documents_.Find(active)->selection = selectedGameObjectId_;
    scene.GetGameSession()->SetSceneNavigation(documents_.Navigation(gameProject_));
    thumbnailRequested_ = true;
    error.clear();
    return true;
}
bool Editor::CaptureComposition(Scene& scene, std::string& error) {
    if(prefabDocuments_.IsOpen()){error="Prefab編集を終了してください。";return false;}
    if (!compositionEnabled_) {
        error = "ゲーム構成を初期化してください。";
        return false;
    }
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame()) {
        error = "再生を停止してから編集データを保存してください。";
        return false;
    }
#ifdef USE_IMGUI
    CommitUIHistory(scene);
    CommitParameterHistory(scene);
    if (transformGizmoActive_) {
        if (auto* object = scene.FindGameObject(transformGizmoGameObjectId_)) {
            EndTransformGizmo(scene, *object, false);
        }
    }
#endif
    if (uiEditorView_.Active())
        uiEditorView_.Finish(*this, scene, true);
    if (!documents_.Capture(scene, error)) {
        return false;
    }
    if (auto* document = documents_.Find(documents_.ActiveGuid())) {
        document->history = history_;
        document->selection = selectedGameObjectId_;
        if (graphics_ != nullptr && graphics_->GetEditorCamera() != nullptr) {
            const auto* camera = graphics_->GetEditorCamera();
            document->camera = {
                camera->GetTarget(),   camera->GetYaw(),         camera->GetPitch(),
                camera->GetDistance(), camera->GetFovY(),        camera->GetNearClip(),
                camera->GetFarClip(),  camera->IsOrthographic(), true};
        }
        documentViews_[document->guid] = visualScriptEditor_;
        uiDocumentViews_[document->guid] = uiEditorView_.view;
    }
    return true;
}
bool Editor::RequestCompositionScene(const std::string& guid) {
    if (!compositionEnabled_ || isPlaying_ || prefabDocuments_.IsOpen()) {
        lastMessage_ = "再生を停止してからシーンを切り替えてください。";
        return false;
    }
    if (!gameProject_.Contains(guid)) {
        lastMessage_ = "シーンが構成にありません。";
        return false;
    }
    pendingCompositionGuid_ = guid;
    pendingDiscardScene_ = false;
    return true;
}
bool Editor::RequestOpenScene(const std::string& path) {
    if (!compositionEnabled_ || assetManager_ == nullptr || isPlaying_) {
        return false;
    }
    std::string error;
    const auto guid = assetManager_->ImportScene(path, &error);
    if (guid.empty() || !documents_.Track(guid, error) ||
        (!gameProject_.Contains(guid) && !gameProject_.Add(guid, error))) {
        lastMessage_ = error;
        return false;
    }
    return RequestCompositionScene(guid);
}
bool Editor::ProcessCompositionFrame(Scene& scene) {
#ifdef USE_IMGUI
    bool teamChanged = false;
    { CG2_PROFILE("composition: team"); teamChanged = ProcessTeamFrame(scene); }
    const bool templateChanged = ApplyPendingSceneTemplate(scene);
    bool assetChanged = false;
    { CG2_PROFILE("composition: assets"); assetChanged = ProcessAssetFrame(scene) || teamChanged || templateChanged; }
    if(ProcessPrefabFrame(scene))return true;
    if(prefabDocuments_.IsOpen())return assetChanged;
    const auto pollTime=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if(prefabManager_&&compositionEnabled_&&pollTime>=nextPrefabDocumentPoll_){
        nextPrefabDocumentPoll_=pollTime+1.0;std::string error;
        CG2_PROFILE("composition: prefab poll");
        if(!documents_.RefreshPrefabDocuments(*prefabManager_,{},error,true))lastMessage_=error;
    }
    if (!compositionEnabled_ || scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame() ||
        isPlaying_) {
        return assetChanged;
    }
    bool changed = assetChanged;
    if (ProcessAutosaveRecovery(scene)) {
        changed = true;
    }
    { CG2_PROFILE("composition: autosave"); RunAutosave(scene); }
    if (!pendingCompositionGuid_.empty()) {
        const auto guid = std::exchange(pendingCompositionGuid_, {});
        std::string error;
        const bool discard = pendingDiscardScene_;
        if (CaptureComposition(scene, error) && documents_.Activate(scene, guid, error, discard)) {
            if (discard) {
                documentViews_.erase(guid);
            }
            pendingDiscardScene_ = false;
            RestoreTeamSceneWorkspace(scene, guid);
            const auto* document = documents_.Find(guid);
            selectedGameObjectId_ = document->selection;
            history_ = document->history;
            uiEditorView_.RestoreView(uiDocumentViews_.contains(guid) ? uiDocumentViews_.at(guid)
                                                                      : UIEditorView::ViewState{},
                                      document->selection);
            const auto view = documentViews_.find(guid);
            visualScriptEditor_ =
                view != documentViews_.end() ? view->second : VisualScriptEditor{};
            if (graphics_ != nullptr && graphics_->GetEditorCamera() != nullptr) {
                const auto& camera = document->camera;
                if (camera.valid) {
                    graphics_->GetEditorCamera()->SetState(
                        camera.target, camera.yaw, camera.pitch, camera.distance,
                        camera.orthographic, camera.fov, camera.nearClip, camera.farClip);
                } else {
                    for (const auto& object : scene.GetGameObjects()) {
                        const auto* playCamera = object->GetComponent<CameraComponent>();
                        if (playCamera != nullptr) {
                            graphics_->GetEditorCamera()->SetState(
                                playCamera->GetTarget(), playCamera->GetYaw(),
                                playCamera->GetPitch(), playCamera->GetDistance(),
                                playCamera->IsOrthographic(), playCamera->GetFovY(),
                                playCamera->GetNearClip(), playCamera->GetFarClip());
                            break;
                        }
                    }
                }
            }
            PathBuffer(scenePath_, document->path);
            hierarchyAction_ = {};
            renamingGameObjectId_ = 0;
            transformBeforeSnapshot_.clear();
            transformEditingGameObjectId_ = 0;
            if (selectedGameObjectId_ != 0 &&
                scene.FindGameObject(selectedGameObjectId_) == nullptr) {
                selectedGameObjectId_ = 0;
            }
            thumbnailRequested_ = true;
            focusSceneViewRequested_ = true;
            compositionError_.clear();
            lastMessage_ = "シーンを切り替えました: " + scene.GetName();
            changed = true;
        } else {
            lastMessage_ = compositionError_ = error;
            pendingDiscardScene_ = false;
        }
    }
    scene.GetGameSession()->SetSceneNavigation(documents_.Navigation(gameProject_));
    if (thumbnailRequested_ && graphics_ != nullptr) {
        thumbnailRequested_ = false;
        std::string error;
        if (!thumbnails_.Capture(documents_.ActiveGuid(), scene, *graphics_, error) &&
            error != "ゲーム用カメラがありません。") {
            lastMessage_ = error;
        }
    }
    if (!pendingThumbnailGuids_.empty() && graphics_ != nullptr) {
        const auto guid = pendingThumbnailGuids_.front();
        pendingThumbnailGuids_.erase(pendingThumbnailGuids_.begin());
        std::string error;
        if (!CaptureCompositionPreview(scene, guid, error) &&
            error != "ゲーム用カメラがありません。") {
            lastMessage_ = error;
        }
    }
    return changed;
#else
    (void)scene;
    return false;
#endif
}
bool Editor::SaveCompositionScene(Scene& scene, bool all, bool overwrite) {
    std::string error;
    projectCheckRequested_ = true; // The saved files are what the project check reads.
    if(!scriptAssets_.Synchronize(scene,error)){lastMessage_=error;return false;}
    if(all&&!scriptAssets_.SaveAll(error)){lastMessage_=error;return false;}
    if(!scriptAssets_.Synchronize(scene,error)||(compositionEnabled_&&!scriptAssets_.SynchronizeShared(documents_,error))){lastMessage_=error;return false;}
    if (!CaptureComposition(scene, error)) {
        lastMessage_ = error;
        return false;
    }
    const bool saved = all ? documents_.SaveAll(scene, gameProject_, error)
                           : documents_.Save(documents_.ActiveGuid(), error, overwrite);
    lastMessage_ = saved ? (all ? "構成と変更したシーン・Visual Scriptを保存しました。"
                                : "シーンを保存しました。")
                         : error;
    if (saved)
        SaveTeamWorkspace(scene);
    thumbnailRequested_ = saved;
    if (saved && all) {
        for (const auto& [guid, document] : documents_.Documents()) {
            if (document.loaded && guid != documents_.ActiveGuid() && gameProject_.Contains(guid)) {
                RequestCompositionThumbnail(guid);
            }
        }
    }
    return saved;
}
bool Editor::StartCompositionPlay(PlayModeManager& play, Scene& editScene, std::string& error,
                                  bool startup) {
    if (!compositionEnabled_) {
        return play.StartPlay(editScene, error);
    }
    if (!CaptureComposition(editScene, error)) {
        return false;
    }
    auto navigation = documents_.Freeze(gameProject_, error);
    if (navigation == nullptr) {
        return false;
    }
    const auto guid = startup ? gameProject_.GetState().startupSceneGuid : documents_.ActiveGuid();
    const auto source = navigation->snapshots.find(guid);
    if (source == navigation->snapshots.end()) {
        error = "構成内のシーンを選択してください。";
        return false;
    }
    navigation->currentGuid = guid;
    return play.StartPlay(editScene, error, source->second, std::move(navigation));
}
void Editor::RestoreCompositionEditor(Scene& scene) {
    auto* document = documents_.Find(documents_.ActiveGuid());
    if (document == nullptr) {
        return;
    }
    if (const auto navigation = scene.GetGameSession()->GetSceneNavigation()) {
        documents_.ImportBreakpoints(*navigation);
    }
    history_ = document->history;
    selectedGameObjectId_ = document->selection;
    uiEditorView_.RestoreView(uiDocumentViews_.contains(document->guid)
                                  ? uiDocumentViews_.at(document->guid)
                                  : UIEditorView::ViewState{},
                              document->selection);
    const auto view = documentViews_.find(document->guid);
    visualScriptEditor_ = view != documentViews_.end() ? view->second : VisualScriptEditor{};
    std::string ignored;
    documents_.RestoreScripts(scene, ignored);
    PathBuffer(scenePath_, document->path);
    if (graphics_ != nullptr && graphics_->GetEditorCamera() != nullptr && document->camera.valid) {
        const auto& camera = document->camera;
        graphics_->GetEditorCamera()->SetState(camera.target, camera.yaw, camera.pitch,
                                               camera.distance, camera.orthographic, camera.fov,
                                               camera.nearClip, camera.farClip);
    }
    scene.GetGameSession()->SetSceneNavigation(documents_.Navigation(gameProject_));
}

void Editor::RequestCompositionThumbnail(const std::string& guid) {
    if (isPlaying_ || !compositionEnabled_ || !gameProject_.Contains(guid)) {
        return;
    }
    if (guid == documents_.ActiveGuid()) {
        thumbnailRequested_ = true;
        return;
    }
    if (std::find(pendingThumbnailGuids_.begin(), pendingThumbnailGuids_.end(), guid) ==
        pendingThumbnailGuids_.end()) {
        pendingThumbnailGuids_.push_back(guid);
    }
}
bool Editor::CaptureCompositionPreview(Scene& scene, const std::string& guid, std::string& error) {
    if (graphics_ == nullptr || scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame()) {
        error = "編集モードで撮影してください。";
        return false;
    }
    if (guid == documents_.ActiveGuid()) {
        return thumbnails_.Capture(guid, scene, *graphics_, error);
    }
    std::string snapshot;
    if (!documents_.Snapshot(guid, snapshot, error) || !CaptureComposition(scene, error)) {
        return false;
    }
    const auto* camera = graphics_->GetDebugCamera();
    const auto target = camera->GetTarget();
    const auto yaw = camera->GetYaw(), pitch = camera->GetPitch(), distance = camera->GetDistance(),
               fov = camera->GetFovY(), nearClip = camera->GetNearClip(),
               farClip = camera->GetFarClip();
    const bool ortho = camera->IsOrthographic();
    graphics_->FlushGpu();
    scene.SuspendRuntimeCallbacks();
    Scene preview;
    const bool result = sceneSerializer_.DeserializeFromString(preview, snapshot, error) &&
                        thumbnails_.Capture(guid, preview, *graphics_, error);
    graphics_->FlushGpu();
    preview.Clear();
    scene.ResumeRuntimeCallbacks();
    std::string ignored;
    sceneSerializer_.ApplySettingsFromJson(documents_.Find(documents_.ActiveGuid())->working,
                                           ignored);
    graphics_->GetDebugCamera()->SetState(target, yaw, pitch, distance, ortho, fov, nearClip,
                                          farClip);
    if (graphics_->GetLightingManager() != nullptr) {
        graphics_->GetLightingManager()->SetCameraPosition(
            graphics_->GetDebugCamera()->GetPosition());
    }
    return result;
}
bool Editor::ApplyPendingSceneTemplate(Scene& scene) {
#ifndef USE_IMGUI
    (void)scene;
    return false;
#else
    if (!pendingSceneTemplate_ || isPlaying_ || assetManager_ == nullptr) {
        return false;
    }
    auto pending = std::move(*pendingSceneTemplate_);
    pendingSceneTemplate_.reset();
    if (!ApplyAssetFilePlan(scene, std::move(pending.result.plan))) {
        return false; // ApplyAssetFilePlan has said why in lastMessage_.
    }
    assetBrowser_.Refresh();
    std::string first, error;
    for (const auto& file : pending.result.scenes) {
        const auto guid = assetManager_->ImportScene(file.path, &error);
        if (guid.empty() || !documents_.Track(guid, error) || (!gameProject_.Contains(guid) && !gameProject_.Add(guid, error))) {
            lastMessage_ = "シーンのファイルは作りましたが、ゲーム構成に入れられませんでした: " + error;
            return true;
        }
        if (file.first) {
            // A title screen leads the game: first in the composition, and optionally where it starts.
            if (!gameProject_.Move(guid, 0, error) || (pending.makeStartup && !gameProject_.SetStartup(guid, error))) {
                lastMessage_ = error;
            }
        }
        if (first.empty()) {
            first = guid;
        }
    }
    if (!first.empty()) {
        RequestCompositionScene(first);
    }
    lastMessage_ = "ひな形からシーンを作りました。再生ボタンで動きを確かめてください。ゲーム構成を保存すると並び順も残ります。";
    return true;
#endif
}
