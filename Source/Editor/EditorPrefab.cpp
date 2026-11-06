#include "Editor.h"
#include "EditorCommands.h"
#include "PrefabManager.h"
#include "Scene.h"
#include "Graphics.h"
#include "DebugCamera.h"
#include "PrefabInstanceComponent.h"
#include "VisualScriptAuthoring.h"
#include "PrefabEdit.h"
#include <filesystem>
#include <algorithm>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
#ifdef USE_IMGUI
bool Editor::RequestOpenPrefab(const std::string &guid) {
    if (!prefabManager_ || isPlaying_ || guid.empty() || prefabDocuments_.IsOpen()) {
        lastMessage_ = "再生または現在のPrefab編集を終了してください。";
        return false;
    }
    pendingPrefabGuid_ = guid;
    return true;
}
void Editor::AfterPrefabFilesChanged(Scene &scene) {
    if (!prefabManager_)
        return;
    prefabManager_->NotifyFilesChanged();
    std::string error;
    if (!prefabDocuments_.IsOpen() && !prefabManager_->SynchronizeScene(scene, error))
        lastMessage_ = error;
    if (compositionEnabled_ && !documents_.RefreshPrefabDocuments(*prefabManager_, {}, error))
        lastMessage_ = error;
}
bool Editor::ProcessPrefabFrame(Scene &scene) {
    if (!prefabManager_ || isPlaying_ || scene.IsRuntimeUpdateEnabled() ||
        scene.HasPendingDebugFrame())
        return false;
    if (pendingPrefabOperationRoot_) {
        const auto id = std::exchange(pendingPrefabOperationRoot_, 0);
        auto *root = scene.FindGameObject(id);
        if (!root)
            return false;
        if (!pendingPrefabPinPath_.empty()) {
            const auto path = std::exchange(pendingPrefabPinPath_, {});
            std::string before;
            if (CaptureSceneSnapshot(scene, before) &&
                prefabManager_->PinProperty(*root, path, lastMessage_))
                CommitHistory(scene, "Prefab個別値を固定", std::move(before),
                              selectedGameObjectId_);
        } else
            ExecutePrefabOperation(scene, *root, pendingPrefabOperation_,
                                   std::exchange(pendingPrefabChangeIds_, {}));
        return true;
    }
    if (pendingPrefabClose_) {
        pendingPrefabClose_ = false;
        const auto guid = prefabDocuments_.Active()->guid;
        prefabDocuments_.Active()->history = history_;
        prefabDocuments_.Active()->selection = selectedGameObjectId_;
        prefabScriptViews_[guid] = visualScriptEditor_;
        if (!prefabDocuments_.Close(scene, *prefabManager_, lastMessage_) &&
            prefabDocuments_.IsOpen())
            return false;
        history_ = sceneHistoryBeforePrefab_;
        selectedGameObjectId_ = sceneSelectionBeforePrefab_;
        visualScriptEditor_ = sceneScriptViewBeforePrefab_;
        if (graphics_ && graphics_->GetEditorCamera() && cameraBeforePrefab_.valid) {
            const auto &c = cameraBeforePrefab_;
            graphics_->GetEditorCamera()->SetState(c.target, c.yaw, c.pitch, c.distance,
                                                   c.orthographic, c.fov, c.nearClip, c.farClip);
        }
        hierarchyAction_ = {};
        focusSceneViewRequested_ = true;
        return true;
    }
    if (pendingPrefabGuid_.empty())
        return false;
    const auto guid = std::exchange(pendingPrefabGuid_, {});
    if (compositionEnabled_ && !CaptureComposition(scene, lastMessage_))
        return false;
    sceneHistoryBeforePrefab_ = history_;
    sceneSelectionBeforePrefab_ = selectedGameObjectId_;
    sceneScriptViewBeforePrefab_ = visualScriptEditor_;
    if (graphics_ && graphics_->GetEditorCamera()) {
        const auto *c = graphics_->GetEditorCamera();
        cameraBeforePrefab_ = {c->GetTarget(),   c->GetYaw(),         c->GetPitch(),
                               c->GetDistance(), c->GetFovY(),        c->GetNearClip(),
                               c->GetFarClip(),  c->IsOrthographic(), true};
    }
    if (!prefabDocuments_.Open(scene, *prefabManager_, guid, lastMessage_))
        return false;
    history_ = prefabDocuments_.Active()->history;
    selectedGameObjectId_ = prefabDocuments_.Active()->selection;
    auto view = prefabScriptViews_.find(guid);
    visualScriptEditor_ = view == prefabScriptViews_.end() ? VisualScriptEditor{} : view->second;
    if (graphics_ && graphics_->GetEditorCamera())
        graphics_->GetEditorCamera()->SetState({}, 0, 0.3f, 8, false, 0.45f, 0.1f, 1000);
    prefabDirtyPoll_ = 0;
    hierarchyAction_ = {};
    focusSceneViewRequested_ = true;
    lastMessage_ = "Prefabを編集中です。シーンへ戻っても未保存の編集を保持します。";
    return true;
}
bool Editor::ExecutePrefabOperation(Scene &scene, GameObject &root, int operation,
                                    const std::vector<std::string> &changes) {
    if (!prefabManager_)
        return false;
    PrefabManager::Preview preview;
    const auto op = operation == 0   ? PrefabManager::EditOperation::Apply
                    : operation == 1 ? PrefabManager::EditOperation::Revert
                                     : PrefabManager::EditOperation::Unpack;
    if (!prefabManager_->PreviewEdit(scene, root, op, changes, preview, lastMessage_))
        return false;
    return CommitPrefabPreview(scene, preview);
}
bool Editor::CommitPrefabPreview(Scene &scene, const PrefabManager::Preview &preview) {
    const auto operation = preview.operation == PrefabManager::EditOperation::Apply    ? 0
                           : preview.operation == PrefabManager::EditOperation::Revert ? 1
                                                                                       : 2;
    std::string before, after;
    if (!CaptureSceneSnapshot(scene, before))
        return false;
    std::vector<PrefabFileChange> files;
    if (!prefabManager_->CommitEdit(scene, preview, files, lastMessage_))
        return false;
    if (!files.empty())
        AfterPrefabFilesChanged(scene);
    if (!CaptureSceneSnapshot(scene, after))
        return false;
    history_.CommitFiles(operation == 0   ? "Prefabへ適用"
                         : operation == 1 ? "Prefabから復元"
                                          : "Prefab接続を解除",
                         std::move(before), std::move(after), selectedGameObjectId_,
                         std::move(files));
    prefabChangesPoll_ = 0;
    lastMessage_ = "Prefabの変更を反映しました。Ctrl+Zで元に戻せます。";
    return true;
}
void Editor::DrawPrefabDocumentBar(Scene &scene) {
#ifdef USE_IMGUI
    auto *doc = prefabDocuments_.Active();
    if (!doc || !prefabManager_)
        return;
    if (ImGui::GetTime() >= prefabDirtyPoll_) {
        prefabDirtyPoll_ = ImGui::GetTime() + 0.3;
        prefabDirty_ = prefabDocuments_.Dirty(scene, *prefabManager_);
    }
    ImGui::TextWrapped("Prefab編集中: %s %s", doc->path.c_str(), prefabDirty_ ? "●" : "");
    if (ImGui::Button("シーンへ戻る###ClosePrefab"))
        pendingPrefabClose_ = true;
    ImGui::SameLine();
    if (ImGui::Button("保存###SavePrefabDocument") ||
        (!EditorCommands::IsDocumentScope(EditorCommands::Get().FocusScope()) &&
         EditorCommands::Pressed("file.save"))) {
        std::string before, after;
        std::vector<PrefabFileChange> files;
        if (CaptureSceneSnapshot(scene, before) &&
            prefabDocuments_.Save(scene, *prefabManager_, files, lastMessage_)) {
            CaptureSceneSnapshot(scene, after);
            history_.CommitFiles("Prefab元データを保存", std::move(before), std::move(after),
                                 selectedGameObjectId_, std::move(files));
            prefabDirtyPoll_ = 0;
            AfterPrefabFilesChanged(scene);
            lastMessage_ = "Prefabを保存しました。シーンは自動保存していません。";
        }
    }
    if (ImGui::Button("変更を破棄／外部を再読込...###ReloadPrefab"))
        ImGui::OpenPopup("Prefab変更を破棄###ConfirmReloadPrefab");
    if (ImGui::BeginPopupModal("Prefab変更を破棄###ConfirmReloadPrefab", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("このPrefabの未保存の編集を破棄して、ファイルから読み込みます。");
        if (ImGui::Button("破棄して再読込###ConfirmReload")) {
            if (prefabDocuments_.Reload(scene, *prefabManager_, lastMessage_)) {
                history_ = doc->history;
                selectedGameObjectId_ = doc->selection;
                visualScriptEditor_ = VisualScriptEditor{};
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("キャンセル###CancelReload"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::TextWrapped("%s", lastMessage_.c_str());
#else
    (void)scene;
#endif
}
void Editor::DrawPrefabPropertyActions(GameObject &object, const std::string &component,
                                       const std::string &field) {
    if (prefabDocuments_.IsOpen() || !prefabManager_ || isPlaying_)
        return;
    auto *root = &object;
    while (root && !root->GetComponent<PrefabInstanceComponent>())
        root = root->GetParent();
    if (!root)
        return;
    // Preserve the original item's identity; queued edits run after all inspectors finish.
    std::string propertyPath = PrefabOverrideService::Path({"objects", object.GetPrefabObjectId()});
    if (!component.empty())
        propertyPath += PrefabOverrideService::Path({"components", component});
    if (!field.empty())
        propertyPath += "/" + field;
    if (prefabChangesOwner_ == root->GetId() &&
        std::any_of(prefabVisibleChanges_.begin(), prefabVisibleChanges_.end(), [&](const auto &c) {
            return c.path == propertyPath || c.path.starts_with(propertyPath + "/");
        })) {
        const auto p = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x - 4, ImGui::GetItemRectMin().y + 4),
                                                    3, IM_COL32(225, 177, 83, 255));
    }
    ImGui::PushID(component.c_str());
    ImGui::PushID(field.c_str());
    if (ImGui::BeginPopupContextItem("PrefabPropertyActions")) {
        std::vector<PrefabOverrideService::Change> changes;
        std::string revision;
        std::string path = PrefabOverrideService::Path({"objects", object.GetPrefabObjectId()});
        if (!component.empty())
            path += PrefabOverrideService::Path({"components", component});
        if (!field.empty())
            path += "/" + field;
        std::vector<std::string> selected;
        if (prefabManager_->GetChanges(*root, changes, revision, lastMessage_))
            for (const auto &c : changes)
                if (c.path == path || c.path.starts_with(path + "/"))
                    selected.push_back(c.id);
        ImGui::TextUnformatted("Prefabの個別変更");
        if (ImGui::MenuItem("この変更をPrefabへ適用###ApplyPrefabProperty", nullptr, false,
                            !selected.empty())) {
            pendingPrefabOperationRoot_ = root->GetId();
            pendingPrefabOperation_ = 0;
            pendingPrefabChangeIds_ = selected;
        }
        if (ImGui::MenuItem("この変更を復元###RevertPrefabProperty", nullptr, false,
                            !selected.empty())) {
            pendingPrefabOperationRoot_ = root->GetId();
            pendingPrefabOperation_ = 1;
            pendingPrefabChangeIds_ = selected;
        }
        if (!field.empty() && ImGui::MenuItem("現在の値を個別設定として固定###PinPrefabProperty")) {
            pendingPrefabOperationRoot_ = root->GetId();
            pendingPrefabPinPath_ = path;
        }
        if (ImGui::MenuItem("すべての変更を表示###ShowPrefabChanges"))
            showPrefabChanges_ = true;
        ImGui::EndPopup();
    }
    ImGui::PopID();
    ImGui::PopID();
}

bool Editor::ClonePrefabScript(VisualScriptComponent &script) {
    auto *doc = prefabDocuments_.Active();
    if (!doc || !script.GetOwner())
        return false;
    auto path = std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t *>(doc->path.data()), doc->path.size()));
    const auto stem = path.stem().string() + "_" + std::to_string(script.GetOwner()->GetId());
    auto target = path.parent_path() / (stem + ".vscript");
    int index = 1;
    while (std::filesystem::exists(target))
        target = path.parent_path() / (stem + "_" + std::to_string(index++) + ".vscript");
    const auto bytes = target.generic_u8string();
    const std::string name(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    std::string before;
    if (!CaptureSceneSnapshot(*script.GetOwner()->GetScene(), before))
        return false;
    if (!VisualScriptAuthoring::WriteText(name, script.GetGraph().ToJson(), lastMessage_))
        return false;
    auto state = script.CaptureAuthoringState();
    state.path = name;state.guid.clear();if(assetManager_)state.guid=assetManager_->ImportVisualScript(name,&lastMessage_);
    state.savedGraphJson = state.graph.ToJson();
    state.baselineFileText = state.savedGraphJson;
    state.baselineKnown = true;
    state.baselineExists = true;
    if (!script.RestoreAuthoringState(state)) {
        lastMessage_ = script.GetLastError();
        return false;
    }
    CommitHistory(*script.GetOwner()->GetScene(), "Prefab用スクリプトを複製", std::move(before),
                  selectedGameObjectId_);
    return true;
}

#else
bool Editor::RequestOpenPrefab(const std::string &) {
    return false;
}
#endif
