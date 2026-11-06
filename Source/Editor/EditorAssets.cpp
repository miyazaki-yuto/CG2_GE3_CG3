#include "MaterialAssetService.h"
#include "ModelRendererComponent.h"
#include "Editor.h"
#include "AssetManager.h"
#include "Scene.h"
#include "DebugCamera.h"
#include "Graphics.h"
#include "TransformComponent.h"
#include "VisualScriptComponent.h"
#include "PrefabInstanceComponent.h"
#include <Windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
namespace {
std::string PayloadGuid(const ImGuiPayload* payload) {
    if (!payload || payload->DataSize < 2 || payload->DataSize > 256)
        return {};
    const auto* data = static_cast<const char*>(payload->Data);
    if (data[payload->DataSize - 1] != '\0')
        return {};
    return {data, static_cast<size_t>(payload->DataSize - 1)};
}
} // namespace
void Editor::DrawAssetDropTarget(Component& component, EditorAssetActions::Target target,
                                 uint32_t material) {
    if (!component.GetOwner())
        return;
    ImGui::PushID(component.GetPrefabComponentId().c_str());
    ImGui::PushID(static_cast<int>(target));
    ImGui::PushID(static_cast<int>(material));
    const char* label =
        target == EditorAssetActions::Target::Model           ? "モデルをここへドロップ"
        : target == EditorAssetActions::Target::Script        ? "Visual Scriptをここへドロップ"
        : target == EditorAssetActions::Target::Font          ? "フォントをここへドロップ"
        : target == EditorAssetActions::Target::MaterialAsset ? "材質をここへドロップ"
        : target == EditorAssetActions::Target::NormalTexture ? "法線マップをここへドロップ"
                                                              : "画像をここへドロップ";
    ImGui::BeginDisabled(isPlaying_ || component.GetOwner()->GetScene()->HasPendingDebugFrame());
    ImGui::Button(label, ImVec2(-1, 0));
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload(
                "CG2_ASSET_GUID", ImGuiDragDropFlags_AcceptBeforeDelivery)) {
            const auto guid = PayloadGuid(payload);
            const auto* record = assetManager_ ? assetManager_->FindAsset(guid) : nullptr;
            const bool valid = record && EditorAssetActions::CanUse(record->type, target);
            if (!valid) {
                ImGui::BeginTooltip();
                ImGui::TextUnformatted("この欄に対応しない種類です。");
                ImGui::EndTooltip();
            }
            if (valid && payload->IsDelivery()) {
                EditorAssetActions::Request request;
                request.target = target;
                request.guid = guid;
                request.object = component.GetOwner()->GetId();
                request.component = component.GetPrefabComponentId();
                request.material = material;
                if (target == EditorAssetActions::Target::MaterialAsset)
                    if (auto* renderer = dynamic_cast<ModelRendererComponent*>(&component);
                        renderer && renderer->GetModel())
                        if (const auto* m = renderer->GetModel()->GetMaterial(material))
                            request.slotName = m->name;
                assetRequests_.push_back(std::move(request));
            }
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::EndDisabled();
    ImGui::PopID();
    ImGui::PopID();
    ImGui::PopID();
}
void Editor::AcceptAssetCreationDrop(uint64_t parent, const Vector3& position, bool worldPosition) {
    if (isPlaying_ || !assetManager_)
        return;
    if (const auto* payload = ImGui::AcceptDragDropPayload(
            "CG2_ASSET_GUID", ImGuiDragDropFlags_AcceptBeforeDelivery)) {
        const auto guid = PayloadGuid(payload);
        const auto* record = assetManager_->FindAsset(guid);
        const bool valid =
            record && EditorAssetActions::CanUse(record->type, EditorAssetActions::Target::Create);
        if (!valid) {
            ImGui::BeginTooltip();
            ImGui::TextUnformatted("モデルまたはPrefabをドロップしてください。");
            ImGui::EndTooltip();
        } else if (payload->IsDelivery()) {
            EditorAssetActions::Request request;
            request.guid = guid;
            request.parent = parent;
            request.position = position;
            request.atWorldPosition = worldPosition;
            assetRequests_.push_back(std::move(request));
        }
    }
}
void Editor::DrawAssetViewportDrop(Scene& scene, float left, float top, float width, float height) {
    if (isPlaying_ || scene.HasPendingDebugFrame() || !graphics_ || !graphics_->GetEditorCamera() ||
        !ImGui::GetDragDropPayload())
        return;
    const auto guid = PayloadGuid(ImGui::GetDragDropPayload());
    if (!ImGui::GetDragDropPayload()->IsDataType("CG2_ASSET_GUID"))
        return;
    const auto* record = assetManager_ ? assetManager_->FindAsset(guid) : nullptr;
    if (record && record->type == AssetType::Material) {
        if (ImGui::BeginDragDropTarget()) {
            if (const auto* p = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
                if (p->IsDelivery()) {
                    const auto previous = selectedGameObjectId_;
                    PickGameObjectAtViewport(scene, ImGui::GetMousePos().x - left,
                                             ImGui::GetMousePos().y - top, width, height);
                    const auto picked = selectedGameObjectId_;
                    selectedGameObjectId_ = previous;
                    const auto* object = scene.FindGameObject(picked);
                    const auto* renderer =
                        object ? object->GetComponent<ModelRendererComponent>() : nullptr;
                    if (renderer && renderer->GetModel()) {
                        pendingMaterialObject_ = picked;
                        pendingMaterialGuid_ = guid;
                        pendingMaterialPopup_ = true;
                    } else
                        lastMessage_ = "材質をモデルの上へドロップしてください。";
                }
            }
            ImGui::EndDragDropTarget();
        }
        return;
    }
    if (!record || !EditorAssetActions::CanUse(record->type, EditorAssetActions::Target::Create))
        return;
    const auto* camera = graphics_->GetEditorCamera();
    const auto mouse = ImGui::GetMousePos();
    const float x = (mouse.x - left) / width * 2 - 1, y = 1 - (mouse.y - top) / height * 2;
    const auto inverse = Inverse(camera->GetViewProjectionMatrix());
    const auto nearPosition = Transform({x, y, 0}, inverse),
               farPosition = Transform({x, y, 1}, inverse);
    const auto origin = camera->IsOrthographic() ? nearPosition : camera->GetPosition();
    auto direction = farPosition - origin;
    direction.Normalize();
    Vector3 position;
    Scene::RaycastHit hit;
    if (scene.Raycast(origin, direction, camera->GetFarClip(), hit))
        position = hit.point;
    else {
        float distance = camera->GetDistance();
        if (std::abs(direction.y) > 0.00001f) {
            const float plane = -origin.y / direction.y;
            if (plane > 0 && plane < camera->GetFarClip())
                distance = plane;
        }
        position = origin + direction * distance;
    }
    if (ImGui::BeginDragDropTarget()) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddCircle(mouse, 12, IM_COL32(230, 190, 90, 255), 16, 2);
            char text[128];
            std::snprintf(text, sizeof(text), "(%.2f, %.2f, %.2f)", position.x, position.y,
                          position.z);
            draw->AddText(ImVec2(mouse.x + 16, mouse.y + 8), IM_COL32_WHITE, text);
        }
        AcceptAssetCreationDrop(0, position, true);
        ImGui::EndDragDropTarget();
    }
}
void Editor::DrawMaterialSlotPopup(Scene& scene) {
    ImGui::PushID("ViewportMaterialDrop");
    if (pendingMaterialPopup_) {
        pendingMaterialPopup_ = false;
        ImGui::OpenPopup("割り当て先の材質スロット");
    }
    if (ImGui::BeginPopup("割り当て先の材質スロット")) {
        auto* object = scene.FindGameObject(pendingMaterialObject_);
        auto* renderer = object ? object->GetComponent<ModelRendererComponent>() : nullptr;
        ImGui::TextUnformatted("材質を割り当てるスロットを選択");
        if (!isPlaying_ && !scene.HasPendingDebugFrame() && renderer && renderer->GetModel())
            for (uint32_t i = 0; i < renderer->GetModel()->GetMaterialCount(); ++i) {
                const auto* m = renderer->GetModel()->GetMaterial(i);
                if (m && ImGui::MenuItem((std::to_string(i) + ": " + m->name).c_str())) {
                    EditorAssetActions::Request request;
                    request.target = EditorAssetActions::Target::MaterialAsset;
                    request.guid = pendingMaterialGuid_;
                    request.object = object->GetId();
                    request.component = renderer->GetPrefabComponentId();
                    request.material = i;
                    request.slotName = m->name;
                    assetRequests_.push_back(std::move(request));
                }
            }
        if (ImGui::MenuItem("キャンセル"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopID();
}
void Editor::AfterAssetFilesChanged(Scene& scene, const AssetFileOperations::Plan* plan,
                                    bool redo) {
    if (!assetManager_)
        return;
    assetManager_->RefreshAssets();
    std::vector<AssetPathChange> changes;
    if (plan)
        for (const auto& file : plan->files)
            if (!file.copy && !file.replace &&
                AssetPaths::From(file.destination).extension() == L".vscript") {
                const auto from = redo ? file.source : file.destination,
                           to = redo ? file.destination : file.source;
                const auto guid = assetManager_->FindGuidByPath(to);
                if (!guid.empty())
                    changes.push_back({guid, from, to});
            }
    if (plan && compositionEnabled_)
        documents_.RelocateAssets(changes, *plan, redo);
    prefabDocuments_.RelocateAssets(*assetManager_, changes, plan, redo);
    scriptAssets_.Relocate(*assetManager_);
    assetBrowser_.Refresh();
    for (const auto& object : scene.GetGameObjects())
        for (const auto& component : object->GetComponents())
            if (auto* script = dynamic_cast<VisualScriptComponent*>(component.get())) {
                script->SetAssetManager(assetManager_);
                for (const auto& change : changes)
                    if (script->GetScriptGuid() == change.guid ||
                        AssetPaths::Key(script->GetScriptPath()) == AssetPaths::Key(change.from))
                        script->RelocateScript(change.guid, change.to);
                script->GetScriptPath();
            }
    for (const auto& object : scene.GetGameObjects())
        if (auto* prefab = object->GetComponent<PrefabInstanceComponent>())
            prefab->SetTracking(
                AssetReferenceMigration::Rewrite(prefab->GetBaselineJson(), changes),
                AssetReferenceMigration::Rewrite(prefab->GetOverridesJson(), changes),
                prefab->GetSourceRevision());
}
bool Editor::ApplyAssetFilePlan(Scene& scene, AssetFileOperations::Plan plan) {
    std::string before, after;
    if (!CaptureSceneSnapshot(scene, before))
        return false;
    if (compositionEnabled_)
        for (const auto& [guid, document] : documents_.Documents()) {
            if (!document.diskKnown)
                continue;
            bool touched = false;
            for (const auto& file : plan.files)
                if (AssetPaths::Key(file.source) == AssetPaths::Key(document.path)) {
                    touched = true;
                    break;
                }
            if (touched && documents_.HasExternalChange(guid)) {
                lastMessage_ = "参照を更新するシーンに外部変更があります。先にシーンの競合を解決し"
                               "てください。";
                return false;
            }
        }
    if (!AssetFileOperations::Apply(plan, *assetManager_, lastMessage_))
        return false;
    AfterAssetFilesChanged(scene, &plan, true);
    if (!CaptureSceneSnapshot(scene, after))
        return false;
    history_.CommitAssetFiles(plan.label, std::move(before), std::move(after),
                              selectedGameObjectId_, std::move(plan));
    lastMessage_ = "ファイル操作を反映しました。Ctrl+Zで元に戻せます。";
    return true;
}
bool Editor::ProcessAssetFrame(Scene& scene) {
    if (!assetManager_)
        return false;
    assetBrowser_.Tick();
    if (isPlaying_ || scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame())
        return false;
    assetManager_->Materials().Refresh();
    bool changed = false;
    std::string syncError;
    if (!scriptAssets_.Synchronize(scene, syncError)) {
        lastMessage_ = syncError;
        return false;
    }
    if (compositionEnabled_ && !scriptAssets_.SynchronizeShared(documents_, syncError)) {
        lastMessage_ = syncError;
        return false;
    }
    AssetBrowser::Action action;
    while (assetBrowser_.PopAction(action)) {
        if (action.type == AssetBrowser::ActionType::ReimportModel) {
            if (ModelImportService::Apply(*assetManager_, action.modelImport, lastMessage_)) {
                for (const auto& object : scene.GetGameObjects())
                    for (const auto& component : object->GetComponents())
                        if (auto* renderer = dynamic_cast<ModelRendererComponent*>(component.get()))
                            renderer->SynchronizeModelImport();
                assetBrowser_.Refresh();
                assetBrowser_.Previews().Request(action.guid, true);
                lastMessage_ = "モデルを再取り込みしました。配置と個別設定は保持しています。";
            }
            assetBrowser_.SetMessage(lastMessage_);
            continue;
        }
        if (action.type == AssetBrowser::ActionType::NewPostStack) {
            postEffectsEditor_.New();
            continue;
        }
        if (action.type == AssetBrowser::ActionType::ShowLocation) {
            const auto path = AssetPaths::From(action.path);
            const auto args = std::wstring(L"/select,\"") + path.wstring() + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
            continue;
        }
        if (action.type == AssetBrowser::ActionType::FileOperation) {
            const auto destination = action.files.rootDestination;
            const bool applied = ApplyAssetFilePlan(scene, std::move(action.files));
            changed = applied || changed;
            if (applied && std::filesystem::is_regular_file(AssetPaths::From(destination))) assetBrowser_.Reveal(destination);
            assetBrowser_.SetMessage(lastMessage_);
            continue;
        }
        const auto* record = assetManager_->FindAsset(action.guid);
        if (!record) {
            lastMessage_ = "アセットが見つかりません。";
            continue;
        }
        const auto asset = *record;
        if(asset.type==AssetType::AssetGuide||asset.type==AssetType::Event||asset.type==AssetType::Starter||asset.type==AssetType::TuningPreset)coauthorEditor_.Open(*this,asset.guid);
        else if (asset.type == AssetType::PostStack)
            postEffectsEditor_.Open(asset.guid, lastMessage_);
        else if (asset.type == AssetType::Material)
            materialAssets_.Open(asset.guid, lastMessage_);
        else if (asset.type == AssetType::ShaderGraph)
            shaderGraphEditor_.OpenLinkedDocument(AssetPaths::From(asset.filePath));
        else if (asset.type == AssetType::Prefab)
            RequestOpenPrefab(asset.guid);
        else if (asset.type == AssetType::Scene) {
            if (prefabDocuments_.IsOpen())
                lastMessage_ = "Prefab編集を終了してからシーンを開いてください。";
            else if (compositionEnabled_)
                RequestOpenScene(asset.filePath);
            else {
                std::string before;
                if (CaptureSceneSnapshot(scene, before) &&
                    sceneSerializer_.Load(scene, asset.filePath, lastMessage_)) {
                    ClearHistory();
                    selectedGameObjectId_ = 0;
                    changed = true;
                }
            }
        } else if (asset.type == AssetType::VisualScript) {
            if (scriptAssets_.Open(*assetManager_, scene, asset.guid, lastMessage_)) {
                focusSceneViewRequested_ = false;
                focusScriptAssetRequested_ = true;
            }
        } else
            assetBrowser_.OpenPreview(asset.guid);
    }
    while (!assetRequests_.empty()) {
        auto request = std::move(assetRequests_.front());
        assetRequests_.pop_front();
        const auto* asset = assetManager_->FindAsset(request.guid);
        if (prefabDocuments_.IsOpen() && request.target == EditorAssetActions::Target::Create &&
            asset && asset->type == AssetType::Prefab) {
            lastMessage_ = "Prefab編集内への入れ子のPrefab配置は未対応です。";
            continue;
        }
        std::string before;
        const auto selection = selectedGameObjectId_;
        if (!CaptureSceneSnapshot(scene, before))
            continue;
        uint64_t created = 0;
        if (EditorAssetActions::Execute(scene, *assetManager_, prefabManager_, request,
                                        defaultTextureHandle_, defaultTextureGuid_, created,
                                        lastMessage_)) {
            if (created)
                selectedGameObjectId_ = created;
            CommitHistory(scene, created ? "アセットを配置" : "アセットを割り当て",
                          std::move(before), selection);
            lastMessage_ = "アセットを反映しました。";
            changed = true;
        }
        assetBrowser_.SetMessage(lastMessage_);
    }
    std::string error;
    assetBrowser_.Previews().Process(*assetManager_, graphics_, prefabManager_, scene, error);
    if (!error.empty())
        assetBrowser_.SetMessage(error);
    return changed;
}
#else
bool Editor::ProcessAssetFrame(Scene& scene) {
    (void)scene;
    return false;
}
#endif
