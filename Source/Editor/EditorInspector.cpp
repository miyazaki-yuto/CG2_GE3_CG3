#include "PlayerControlsGraph.h"
#include "Editor.h"
#include "CharacterMotorComponent.h"
#include "PlayerCameraRig.h"

#include "EditorInspectorUtilities.h"

#include "AssetManager.h"
#include "CameraComponent.h"
#include "ColliderComponent.h"
#include "Component.h"
#include "GameObject.h"
#include "Graphics.h"
#include "LightComponent.h"
#include "Material.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "ParticleEmitterComponent.h"
#include "PrefabInstanceComponent.h"
#include "PrefabManager.h"
#include "PrimitiveRendererComponent.h"
#include "RendererComponent.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "ShaderManager.h"
#include "SpriteRendererComponent.h"
#include "TransformComponent.h"
#include "VisualScriptComponent.h"
#include "AssetGuideComponent.h"
#include "NativeScriptComponent.h"
#include "PrefabEdit.h"
#include "UIElementComponent.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iterator>
#include <memory>
#include <utility>
#include <functional>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

namespace {

const char* GetComponentName(const Component& component) {
    if(dynamic_cast<const AssetGuideComponent*>(&component))return "設定ガイド###AssetGuideComponent";
    if (dynamic_cast<const UIElementComponent*>(&component) != nullptr) { return "ゲームUI###Game UI"; }
    if (dynamic_cast<const TransformComponent*>(&component) != nullptr) {
        return "トランスフォーム###Transform";
    }
    if (dynamic_cast<const ModelRendererComponent*>(&component) != nullptr) {
        return "モデルレンダラー###Model Renderer";
    }
    if (dynamic_cast<const SpriteRendererComponent*>(&component) != nullptr) {
        return "スプライトレンダラー###Sprite Renderer";
    }
    if (dynamic_cast<const PrimitiveRendererComponent*>(&component) != nullptr) {
        return "プリミティブレンダラー###Primitive Renderer";
    }
    if (dynamic_cast<const ParticleEmitterComponent*>(&component) != nullptr) {
        return "パーティクルエミッター###Particle Emitter";
    }
    if (dynamic_cast<const PrefabInstanceComponent*>(&component) != nullptr) {
        return "Prefabインスタンス###Prefab Instance";
    }
    if (dynamic_cast<const CameraComponent*>(&component) != nullptr) {
        return "カメラ###Camera";
    }
    if (dynamic_cast<const LightComponent*>(&component) != nullptr) {
        return "ライト###Light";
    }
    if(dynamic_cast<const CharacterMotorComponent*>(&component))return "共通移動###CharacterMotor";
    if(dynamic_cast<const PlayerCameraRig*>(&component))return "プレイヤーカメラ###PlayerCameraRig";
    if (dynamic_cast<const ColliderComponent*>(&component) != nullptr) {
        return "コライダー###Collider";
    }
    if (dynamic_cast<const RigidbodyComponent*>(&component) != nullptr) {
        return "リジッドボディ###Rigidbody";
    }
    if (dynamic_cast<const VisualScriptComponent*>(&component) != nullptr) {
        return "ビジュアルスクリプト###Visual Script";
    }
    if (dynamic_cast<const EngineAPI::NativeScriptComponent*>(&component) != nullptr) { return "C++スクリプト###Native Script"; }
    return "コンポーネント###Component";
}


void DrawNativeScript(EngineAPI::NativeScriptComponent& script) {
    using namespace EngineAPI;
    Scene* scene = script.GetOwner()->GetScene();
    ImGui::TextWrapped("C++ソースを変更したら、Visual Studioで再ビルドしてください。");
    ImGui::BeginDisabled(scene->IsRuntimeUpdateEnabled() || scene->HasPendingDebugFrame());
    const auto* current = ScriptRegistry::Find(script.GetScriptType());
    const std::string caption = current != nullptr ? current->displayName : script.GetScriptType();
    if (ImGui::BeginCombo("スクリプト型###NativeScriptType", caption.c_str())) {
        for (const auto& id : ScriptRegistry::List()) {
            const auto* type = ScriptRegistry::Find(id);
            if (ImGui::Selectable((type->displayName + "##" + id).c_str(), id == script.GetScriptType())) { script.SetScriptType(id); }
        }
        ImGui::EndCombo();
    }
    ImGui::TextWrapped("登録ID: %s", script.GetScriptType().c_str());
    for (const auto& [name, value] : script.GetProperties().Values()) {
        ImGui::PushID(name.c_str());
        if (const auto* flag = std::get_if<bool>(&value)) { bool v = *flag; if (ImGui::Checkbox(name.c_str(), &v)) { script.GetProperties().Set(name, v); } }
        else if (const auto* number = std::get_if<float>(&value)) { float v = *number; if (ImGui::DragFloat(name.c_str(), &v, 0.05f)) { script.GetProperties().Set(name, v); } }
        else if (const auto* vector = std::get_if<Vector3>(&value)) { Vector3 v = *vector; if (ImGui::DragFloat3(name.c_str(), &v.x, 0.05f)) { script.GetProperties().Set(name, v); } }
        else if (const auto* text = std::get_if<std::string>(&value)) {
            std::vector<char> buffer(8193); std::copy(text->begin(), text->end(), buffer.begin());
            if (ImGui::InputText(name.c_str(), buffer.data(), buffer.size())) { script.GetProperties().Set(name, std::string(buffer.data())); }
        } else if (const auto* reference = std::get_if<ObjectReference>(&value)) {
            const auto* target = scene->FindGameObject(reference->id);
            const std::string label = target != nullptr ? target->GetName() + " #" + std::to_string(reference->id) : reference->id == 0 ? "なし" : "参照先がありません";
            if (ImGui::BeginCombo(name.c_str(), label.c_str())) {
                if (ImGui::Selectable("なし", reference->id == 0)) { script.GetProperties().Set(name, ObjectReference{}); }
                for (const auto& object : scene->GetGameObjects()) {
                    if (object->IsPendingDestroy()) { continue; }
                    const auto option = object->GetName() + " #" + std::to_string(object->GetId());
                    if (ImGui::Selectable(option.c_str(), reference->id == object->GetId())) { script.GetProperties().Set(name, ObjectReference{object->GetId()}); }
                }
                ImGui::EndCombo();
            }
        }
        ImGui::PopID();
    }
    ImGui::EndDisabled();
    if (!script.IsAvailable()) { ImGui::TextWrapped("この型は未登録です。ソースと登録IDを確認してください。設定は保存時にも保持されます。"); }
    if (!script.GetLastError().empty()) { ImGui::TextWrapped("%s", script.GetLastError().c_str()); }
}

} // namespace

using namespace EditorInspectorUtilities;

void Editor::DrawInspector(Scene& scene) {
    ImGui::Begin("インスペクター###Inspector");
    GameObject* selected = scene.FindGameObject(selectedGameObjectId_);
    if (selected == nullptr) {
        if (compositionEnabled_&&!prefabDocuments_.IsOpen()) {
            const auto& guid = documents_.ActiveGuid();
            ImGui::Text("シーン: %s", scene.GetName().c_str());
            ImGui::TextWrapped("GUID: %s", guid.c_str());
            if (const auto* document = documents_.Find(guid)) { ImGui::TextWrapped("%s", document->path.c_str()); }
            ImGui::TextUnformatted(documents_.IsDirty(guid) ? "未保存の編集があります。" : "保存済み");
            ImGui::BeginDisabled(isPlaying_ || !gameProject_.Contains(guid));
            if (ImGui::Button("起動シーンに指定###InspectorSetStartup")) { gameProject_.SetStartup(guid,lastMessage_); }
            if (ImGui::Button("シーンを保存###InspectorSaveScene")) { SaveCompositionScene(scene,false); }
            if (ImGui::Button("プレビューを更新###InspectorRefreshPreview")) { thumbnailRequested_=true; }
            ImGui::EndDisabled();
        }
        if(!lastMessage_.empty()) { ImGui::TextWrapped("%s",lastMessage_.c_str()); }
        ImGui::TextWrapped("ヒエラルキーでGameObjectを選択すると、オブジェクトを編集できます。");
        ImGui::End();
        return;
    }

    if (isPlaying_) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored({1.0f, 0.66f, 0.25f, 1.0f},
                           "再生中です。ここで変えた値は、停止すると再生前に戻ります。残したい部品は「停止しても、この値を残す」をオンにしてください。");
        ImGui::PopTextWrapPos();
        ImGui::Separator();
    }
    std::array<char, 128> nameBuffer{};
    const std::string& currentName = selected->GetName();
    const size_t copyLength = (std::min)(
        currentName.size(), nameBuffer.size() - 1);
    std::copy_n(currentName.data(), copyLength, nameBuffer.data());
    if (ImGui::InputText("名前###Name", nameBuffer.data(), nameBuffer.size())) {
        selected->SetName(nameBuffer.data());
    }
    DrawPrefabPropertyActions(*selected,"","name");
    const bool details = EditorExperience::ShowsObjectDetails(experience_);
    if (details) ImGui::Text("ID: %llu", static_cast<unsigned long long>(selected->GetId()));
    ImGui::Text(
        "親: %s",
        selected->GetParent() != nullptr
        ? selected->GetParent()->GetName().c_str()
         : "なし");
    if (details && assetManager_ != nullptr && ImGui::Button("アセットを更新###RefreshAssets")) {
        assetManager_->RefreshAssets();
        lastMessage_ = "アセットデータベースを更新しました。登録数: " +
            std::to_string(assetManager_->GetAssetCount());
    }

    if (DrawPrefabInspector(scene, *selected)) {
        // Apply/RevertはGameObjectを同じIDの新しい実体へ差し替える。
        // このフレームでは古いselectedポインタを以降使用しない。
        ImGui::End();
        return;
    }

    coauthorEditor_.Inspector(*this,scene,*selected);
    DrawCustomizationInspector(scene,*selected);
    std::array<char, 128> tag{};
    std::copy_n(selected->GetTag().data(), (std::min)(selected->GetTag().size(), tag.size()-1), tag.data());
    if (ImGui::InputText("タグ###Tag", tag.data(), tag.size())) { selected->SetTag(tag.data()); }
    DrawPrefabPropertyActions(*selected,"","tag");
    if (details) {
        int layer = static_cast<int>(selected->GetLayer());
        if (ImGui::SliderInt("レイヤー###Layer", &layer, 0, 31)) { selected->SetLayer(static_cast<uint32_t>(layer)); }
        DrawPrefabPropertyActions(*selected,"","layer");
    }
    bool saveState = selected->GetSaveState();
    if (ImGui::Checkbox("セーブする###SaveState", &saveState)) { selected->SetSaveState(saveState); }
    ImGui::SetItemTooltip("位置・回転・拡大率・表示状態・スクリプト変数を、シーンを移動しても覚え、セーブにも書き込みます。");
    DrawTransformInspector(scene, *selected);

    Component* removeTarget = nullptr;
    EngineAPI::NativeScriptComponent* convertControls = nullptr;
    for (const std::unique_ptr<Component>& component : selected->GetComponents()) {
        if (component.get() == &selected->GetTransform() ||
            dynamic_cast<PrefabInstanceComponent*>(component.get()) != nullptr) {
            continue;
        }

        ImGui::PushID(component.get());
        const bool opened =
            ImGui::CollapsingHeader(GetComponentName(*component), ImGuiTreeNodeFlags_DefaultOpen);
        DrawPrefabPropertyActions(*selected, component->GetPrefabComponentId(), "");
        if (opened) {
            DrawKeepValueToggle(*selected, component->GetPrefabComponentId());
            bool enabled = component->IsEnabled();
            if (ImGui::Checkbox("有効###Enabled", &enabled)) {
                component->SetEnabled(enabled);
            }
            if (prefabDocuments_.IsOpen())
                if (auto* script = dynamic_cast<VisualScriptComponent*>(component.get())) {
                    if (script->GetScriptPath().empty())
                        ImGui::TextWrapped(
                            "この操作グラフはPrefab内に保存されます。ノードを編集してPrefabを保存してください。");
                    else
                        ImGui::TextWrapped(
                            ".vscriptは共有ファイルです。個別の処理にする場合は複製してください。");
                    if (ImGui::SmallButton(
                            script->GetScriptPath().empty()
                                ? ".vscriptファイルへ書き出す###ClonePrefabScript"
                                : "このPrefab用にスクリプトを複製###ClonePrefabScript"))
                        ClonePrefabScript(*script);
                }
            DrawComponentInspector(*component);
            if (auto* native = dynamic_cast<EngineAPI::NativeScriptComponent*>(component.get());
                native && PlayerControlsGraph::IsController(native->GetScriptType())) {
                ImGui::TextWrapped(
                    "操作を編集可能なノードへ変換できます。既存のVisual Scriptは埋め込みコピーへ統合し、元の.vscriptは保持します。");
                ImGui::BeginDisabled(isPlaying_ || scene.HasPendingDebugFrame());
                if (ImGui::Button("操作をノードへ変換###ConvertControlsToNodes"))
                    convertControls = native;
                ImGui::EndDisabled();
            }
            if (ImGui::Button("コンポーネントを削除###RemoveComponent")) {
                removeTarget = component.get();
            }
        }
        ImGui::PopID();
    }

    // vectorを走査し終わってから削除し、Iteratorの無効化を防ぐ。
    if (removeTarget != nullptr) {
        std::string beforeSnapshot;
        const uint64_t selectionBefore = selectedGameObjectId_;
        const std::string componentName = GetComponentName(*removeTarget);
        if (CaptureSceneSnapshot(scene, beforeSnapshot)) {
            // ModelなどのGPUリソースをComponentが所有している可能性がある。
            if (graphics_ != nullptr) {
                graphics_->FlushGpu();
            }
            if (selected->RemoveComponent(removeTarget)) {
                lastMessage_ = "コンポーネントを削除しました。";
                CommitHistory(scene, componentName + "を削除", std::move(beforeSnapshot),
                              selectionBefore);
            }
        }
    }

    if (convertControls && removeTarget != convertControls) {
        std::string before;
        if (CaptureSceneSnapshot(scene, before) && PlayerControlsGraph::ConvertToEmbeddedGraph(
                                                       *selected, *convertControls, lastMessage_)) {
            CommitHistory(scene, "操作テンプレートをノードへ変換", std::move(before),
                          selectedGameObjectId_);
            lastMessage_ =
                "操作を編集可能なノードへ変換しました。シーン／Prefabを保存してください。";
        }
    }
    DrawAddComponent(*selected, scene);
    if (!lastMessage_.empty()) {
        ImGui::TextWrapped("%s", lastMessage_.c_str());
    }
    ImGui::End();
}

bool Editor::DrawPrefabInspector(Scene &scene, GameObject &gameObject) {
    ImGui::SeparatorText("Prefab");
    GameObject *root = &gameObject;
    while (root && !root->GetComponent<PrefabInstanceComponent>())
        root = root->GetParent();
    auto *prefab = root ? root->GetComponent<PrefabInstanceComponent>() : nullptr;
    if (prefabDocuments_.IsOpen()) {
        ImGui::TextDisabled("Prefabの元データを編集中です。Ctrl+Sで保存します。");
    } else if (prefab && prefabManager_) {
        if (prefabChangesOwner_ != root->GetId() || ImGui::GetTime() >= prefabChangesPoll_) {
            if (prefabChangesOwner_ != root->GetId())
                selectedPrefabChanges_.clear();
            prefabChangesOwner_ = root->GetId();
            prefabChangesPoll_ = ImGui::GetTime() + 0.3;
            std::string revision;
            prefabManager_->GetChanges(*root, prefabVisibleChanges_, revision, lastMessage_);
        }
        ImGui::TextWrapped("元Prefab: %s",
                           assetManager_
                               ? assetManager_->GetAssetPath(prefab->GetPrefabGuid()).c_str()
                               : prefab->GetPrefabGuid().c_str());
        ImGui::BeginDisabled(isPlaying_ || scene.HasPendingDebugFrame());
        bool autoUpdate = prefab->IsAutoUpdateEnabled();
        if (ImGui::Checkbox("自動更新###AutoUpdate", &autoUpdate)) {
            std::string before;
            if (CaptureSceneSnapshot(scene, before)) {
                prefab->SetAutoUpdateEnabled(autoUpdate);
                CommitHistory(scene, "Prefab自動更新", std::move(before), selectedGameObjectId_);
            }
        }
        if (ImGui::Button("Prefabを開く###OpenPrefab"))
            RequestOpenPrefab(prefab->GetPrefabGuid());
        ImGui::SameLine();
        if (ImGui::Button("Prefabから更新###RefreshPrefab")) {
            std::string before;
            if (CaptureSceneSnapshot(scene, before) &&
                prefabManager_->RefreshInstance(scene, *root, lastMessage_)) {
                CommitHistory(scene, "Prefabから更新", std::move(before), selectedGameObjectId_);
                ImGui::EndDisabled();
                return true;
            }
        }
        if (ImGui::Button("全変更をPrefabへ適用###ApplyToPrefab")) {
            const bool changed = ExecutePrefabOperation(scene, *root, 0, {});
            ImGui::EndDisabled();
            return changed;
        }
        if (ImGui::Button("全変更を復元（配置を維持）###RevertFromPrefab")) {
            const bool changed = ExecutePrefabOperation(scene, *root, 1, {});
            ImGui::EndDisabled();
            return changed;
        }
        if (ImGui::Button("Prefab接続を解除###UnpackPrefab")) {
            const bool changed = ExecutePrefabOperation(scene, *root, 2, {});
            ImGui::EndDisabled();
            return changed;
        }
        if (showPrefabChanges_) {
            ImGui::SetNextItemOpen(true);
            showPrefabChanges_ = false;
        }
        if (ImGui::TreeNode("変更点を表示・選択###PrefabChanges")) {
            const auto &changes = prefabVisibleChanges_;
            {
                if (prefabChangesOwner_ != root->GetId()) {
                    selectedPrefabChanges_.clear();
                    prefabChangesOwner_ = root->GetId();
                }
                ImGui::TextWrapped(
                    "位置・回転は配置として維持します。適用する場合だけ選択してください。");
                if (ImGui::Button("通常の変更を全選択###SelectPrefabChanges")) {
                    selectedPrefabChanges_.clear();
                    for (const auto &c : changes)
                        if (!c.placement)
                            selectedPrefabChanges_.insert(c.id);
                }
                ImGui::SameLine();
                if (ImGui::Button("選択解除###ClearPrefabChanges"))
                    selectedPrefabChanges_.clear();
                const bool changeTable =
                    ImGui::BeginTable("PrefabChangeValues", 3,
                                      ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
                                          ImGuiTableFlags_RowBg);
                if (changeTable) {
                    ImGui::TableSetupColumn("項目");
                    ImGui::TableSetupColumn("Prefab");
                    ImGui::TableSetupColumn("この個体");
                    ImGui::TableHeadersRow();
                }
                for (const auto &c : changes) {
                    if (changeTable) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                    }
                    ImGui::PushID(c.id.c_str());
                    bool selected = selectedPrefabChanges_.contains(c.id);
                    std::string label = (c.unapplied   ? "[未適用] "
                                         : c.placement ? "[配置] "
                                                       : "● ") +
                                        c.label;
                    if (ImGui::Checkbox(label.c_str(), &selected)) {
                        if (selected)
                            selectedPrefabChanges_.insert(c.id);
                        else
                            selectedPrefabChanges_.erase(c.id);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(c.property.c_str());
                        ImGui::TextWrapped("Prefab: %s", VisualScriptJson::Dump(c.prefab).c_str());
                        ImGui::TextWrapped("個体: %s", VisualScriptJson::Dump(c.instance).c_str());
                        if (c.unapplied)
                            ImGui::TextWrapped("%s", c.reason.c_str());
                        ImGui::EndTooltip();
                    }
                    if (changeTable) {
                        ImGui::TableSetColumnIndex(1);
                        ImGui::TextWrapped("%s", VisualScriptJson::Dump(c.prefab).c_str());
                        ImGui::TableSetColumnIndex(2);
                        ImGui::TextWrapped("%s", VisualScriptJson::Dump(c.instance).c_str());
                    }
                    ImGui::PopID();
                }
                if (changeTable)
                    ImGui::EndTable();
                std::vector<std::string> selected;
                for (const auto &c : changes)
                    if (selectedPrefabChanges_.contains(c.id))
                        selected.push_back(c.id);
                ImGui::BeginDisabled(selected.empty());
                int operation = -1;
                if (ImGui::Button("選択を適用###ApplySelectedPrefab"))
                    operation = 0;
                ImGui::SameLine();
                if (ImGui::Button("選択を復元###RevertSelectedPrefab"))
                    operation = 1;
                ImGui::EndDisabled();
                if (operation >= 0) {
                    const bool changed = ExecutePrefabOperation(scene, *root, operation, selected);
                    ImGui::TreePop();
                    ImGui::EndDisabled();
                    return changed;
                }
            }
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("Prefab編集API（C++／AI共通）###PrefabEditingAPI")) {
            if (ImGui::Button("コンテキストをコピー###CopyPrefabContext")) {
                const auto text =
                    EngineAPI::PrefabEdit::Describe(*prefabManager_, *root, lastMessage_);
                if (!text.empty())
                    ImGui::SetClipboardText(text.c_str());
            }
            ImGui::SameLine();
            if (ImGui::Button("仕様をコピー###CopyPrefabSchema"))
                ImGui::SetClipboardText(PrefabManager::ExportEditSchema().c_str());
            ImGui::InputTextMultiline("編集JSON###PrefabPatch", prefabPatchText_.data(),
                                      prefabPatchText_.size(), ImVec2(-1, 140));
            if (ImGui::Button("検証・プレビュー###PreviewPrefabPatch"))
                prefabManager_->PreviewPatch(scene, *root, prefabPatchText_.data(),
                                             prefabEditPreview_, lastMessage_);
            const bool valid =
                prefabEditPreview_.valid && prefabEditPreview_.rootId == root->GetId();
            ImGui::BeginDisabled(!valid);
            if (ImGui::Button("一括適用###ApplyPrefabPatch")) {
                const auto preview = prefabEditPreview_;
                prefabEditPreview_ = {};
                const bool changed = CommitPrefabPreview(scene, preview);
                ImGui::EndDisabled();
                ImGui::TreePop();
                ImGui::EndDisabled();
                return changed;
            }
            ImGui::EndDisabled();
            if (valid) {
                ImGui::Text("検証済みの変更: %zu件 / ファイル: %zu",
                            prefabEditPreview_.changes.size(), prefabEditPreview_.files.size());
                for (const auto &file : prefabEditPreview_.files)
                    ImGui::TextWrapped("%s", file.path.c_str());
                ImGui::TextWrapped(
                    "適用時にも個体とPrefabの版を検証します。変更は1回のUndoで戻せます。");
            }
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("同じ値を個別設定として固定###PinPrefabProperty")) {
            PrefabOverrideService::Json model;
            std::vector<std::string> explicitValues;
            if (PrefabOverrideService::Capture(*root, sceneSerializer_, model, explicitValues,
                                               lastMessage_)) {
                std::function<void(const PrefabOverrideService::Json &, const std::string &)> show =
                    [&](const auto &value, const std::string &path) {
                        const auto parts = PrefabOverrideService::Parts(path);
                        if (value.type == PrefabOverrideService::Json::Type::Object &&
                            !(parts.size() > 4 && parts[4] == "parameters" && parts.size() == 6)) {
                            for (const auto &[key, item] : value.object) {
                                if (key == "lighting" || key == "type" || key == "prefabObjectId" ||
                                    key == "componentOrder" || key == "order")
                                    continue;
                                show(item, path + PrefabOverrideService::Path({key}));
                            }
                        } else if (parts.size() >= 3 && parts[0] == "objects") {
                            ImGui::PushID(path.c_str());
                            const auto caption =
                                parts.back() + " = " + VisualScriptJson::Dump(value);
                            if (ImGui::SmallButton(caption.c_str())) {
                                std::string before;
                                if (CaptureSceneSnapshot(scene, before) &&
                                    prefabManager_->PinProperty(*root, path, lastMessage_))
                                    CommitHistory(scene, "Prefab個別値を固定", std::move(before),
                                                  selectedGameObjectId_);
                            }
                            ImGui::PopID();
                        }
                    };
                show(model, "");
            }
            ImGui::TreePop();
        }
        ImGui::EndDisabled();
    } else
        ImGui::TextDisabled("Prefabインスタンスではありません。");

    ImGui::BeginDisabled(isPlaying_);
    const bool saveAsPrefab = ImGui::Button("Prefabとして保存...###SaveAsPrefab");
    ImGui::EndDisabled();
    if (saveAsPrefab) {
        const std::string filePath = OpenPrefabSaveDialog();
        if (!filePath.empty() && prefabManager_ != nullptr) {
            std::string beforeSnapshot;
            const uint64_t selectionBefore = selectedGameObjectId_;
            if (CaptureSceneSnapshot(scene, beforeSnapshot)) {
                const std::string guid =
                    prefabManager_->SavePrefab(gameObject, filePath, lastMessage_);
                if (!guid.empty()) {
                    CommitHistory(scene, "Prefabを作成", std::move(beforeSnapshot),
                                  selectionBefore);
                }
            }
        }
    }

    ImGui::SameLine();
    const bool instantiateAsChild = ImGui::Button("子として生成...###InstantiateAsChild");
    ImGui::SameLine();
    const bool instantiateAsRoot = ImGui::Button("ルートに生成...###InstantiateAsRoot");
    if (instantiateAsChild || instantiateAsRoot) {
        const std::string filePath = OpenAssetFileDialog(AssetType::Prefab);
        if (!filePath.empty() && assetManager_ != nullptr && prefabManager_ != nullptr) {
            std::string importError;
            const std::string guid = assetManager_->ImportPrefab(filePath, &importError);
            if (guid.empty()) {
                lastMessage_ = importError;
            } else {
                std::string beforeSnapshot;
                const uint64_t selectionBefore = selectedGameObjectId_;
                if (CaptureSceneSnapshot(scene, beforeSnapshot)) {
                    GameObject *instance = prefabManager_->Instantiate(
                        scene, guid, instantiateAsChild ? &gameObject : nullptr, lastMessage_);
                    if (instance != nullptr) {
                        selectedGameObjectId_ = instance->GetId();
                        CommitHistory(scene, "Prefabを生成", std::move(beforeSnapshot),
                                      selectionBefore);
                    }
                }
            }
        }
    }
    if (isPlaying_) {
        ImGui::TextDisabled("プレイモード中はPrefabの適用・保存を使用できません。");
    }
    return false;
}

void Editor::DrawTransformInspector(Scene &scene, GameObject &gameObject) {
    if (!ImGui::CollapsingHeader("トランスフォーム###Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }
    DrawKeepValueToggle(gameObject, "transform");

    TransformData &transform = gameObject.GetTransform().GetLocalTransform();
    const bool positionChanged =
        ImGui::DragFloat3("ローカル位置###LocalPosition", &transform.translate.x, 0.05f);
    if (positionChanged) {
        if (CameraComponent *camera = gameObject.GetComponent<CameraComponent>()) {
            camera->CaptureOwnerTransform();
        }
    }
    HandleTransformHistoryItem(scene, gameObject);
    DrawPrefabPropertyActions(gameObject,"","transform/position");
    const bool rotationChanged = ImGui::DragFloat3(
        "ローカル回転###LocalRotation", &transform.rotate.x,
        0.01f, -3.141592f, 3.141592f);
    if (rotationChanged) {
        if (CameraComponent* camera =
            gameObject.GetComponent<CameraComponent>()) {
            camera->CaptureOwnerTransform();
        }
    }
    HandleTransformHistoryItem(scene, gameObject);
    DrawPrefabPropertyActions(gameObject,"","transform/rotation");
    ImGui::DragFloat3(
        "ローカルスケール###LocalScale", &transform.scale.x, 0.01f, 0.001f, 1000.0f);
    HandleTransformHistoryItem(scene, gameObject);
    DrawPrefabPropertyActions(gameObject,"","transform/scale");

    const Vector3 worldPosition =
        gameObject.GetTransform().GetWorldPosition();
    ImGui::Text(
        "ワールド位置: %.3f, %.3f, %.3f",
        worldPosition.x, worldPosition.y, worldPosition.z);
}

void Editor::HandleTransformHistoryItem(
    Scene& scene,
    GameObject& gameObject) {
    if (ImGui::IsItemActivated()) {
        std::string snapshot;
        if (CaptureSceneSnapshot(scene, snapshot)) {
            transformBeforeSnapshot_ = std::move(snapshot);
            transformEditingGameObjectId_ = gameObject.GetId();
            transformSelectionBefore_ = selectedGameObjectId_;
        }
    }

    if (transformEditingGameObjectId_ != gameObject.GetId()) {
        return;
    }

    if (ImGui::IsItemDeactivatedAfterEdit()) {
        lastMessage_ = "トランスフォームを変更しました。";
        CommitHistory(
            scene,
            "トランスフォームを変更",
            std::move(transformBeforeSnapshot_),
            transformSelectionBefore_);
        transformBeforeSnapshot_.clear();
        transformEditingGameObjectId_ = 0;
    } else if (ImGui::IsItemDeactivated()) {
        // クリックしただけで値が変わらなかった場合は履歴を作らない。
        transformBeforeSnapshot_.clear();
        transformEditingGameObjectId_ = 0;
    }
}

void Editor::DrawComponentInspector(Component& component) {
    if(auto* motor=dynamic_cast<CharacterMotorComponent*>(&component)){DrawCharacterMotorInspector(*motor);return;}
    if(auto* rig=dynamic_cast<PlayerCameraRig*>(&component)){DrawPlayerCameraRigInspector(*rig);return;}
    if (auto* ui = dynamic_cast<UIElementComponent*>(&component)) { DrawUIInspector(*ui); return; }
    if (auto* renderer = dynamic_cast<RendererComponent*>(&component)) {
        DrawRendererInspector(*renderer);
    }
    if (auto* modelRenderer = dynamic_cast<ModelRendererComponent*>(&component)) {
        DrawModelRendererInspector(*modelRenderer);
        return;
    }
    if (auto* spriteRenderer = dynamic_cast<SpriteRendererComponent*>(&component)) {
        DrawSpriteRendererInspector(*spriteRenderer);
        return;
    }
    if (auto* primitiveRenderer = dynamic_cast<PrimitiveRendererComponent*>(&component)) {
        DrawPrimitiveRendererInspector(*primitiveRenderer);
        return;
    }
    if (auto* emitter = dynamic_cast<ParticleEmitterComponent*>(&component)) {
        DrawParticleEmitterInspector(*emitter);
        return;
    }
    if (auto* prefab = dynamic_cast<PrefabInstanceComponent*>(&component)) {
        DrawPrefabInstanceInspector(*prefab);
        return;
    }
    if (auto* light = dynamic_cast<LightComponent*>(&component)) {
        DrawLightInspector(*light);
        return;
    }
    if (auto* camera = dynamic_cast<CameraComponent*>(&component)) {
        DrawCameraInspector(*camera);
        return;
    }
    if (auto* collider = dynamic_cast<ColliderComponent*>(&component)) {
        DrawColliderInspector(*collider);
        return;
    }
    if (auto* rigidbody = dynamic_cast<RigidbodyComponent*>(&component)) {
        DrawRigidbodyInspector(*rigidbody);
        return;
    }
    if (auto* native = dynamic_cast<EngineAPI::NativeScriptComponent*>(&component)) { DrawNativeScript(*native); return; }
    if (auto* script = dynamic_cast<VisualScriptComponent*>(&component)) {
        DrawVisualScriptInspector(*script);
    }
}

void Editor::DrawAddComponent(GameObject& gameObject, Scene& scene) {
    ImGui::SeparatorText("コンポーネントを追加");
    const char* componentTypes[] = {
        "モデルレンダラー",
        "スプライトレンダラー",
        "三角形レンダラー",
        "球レンダラー",
        "平行光源",
        "点光源",
        "カメラ",
        "パーティクルエミッター",
        "スポットライト",
        "Sphereコライダー",
        "AABBコライダー",
        "OBBコライダー",
        "リジッドボディ",
        "ビジュアルスクリプト",
        "UI Text", "UI Button", "UI Gauge", "UI Panel", "C++スクリプト", "共通移動", "プレイヤーカメラ", "UI ScrollView", "UI Image"
    };
    // The simple view lists what a first game needs; the rest is one click away in the "表示" menu.
    if (!EditorExperience::ShowsComponent(experience_, addComponentType_)) addComponentType_ = 9; // Sphere collider.
    if (ImGui::BeginCombo("コンポーネント種類###ComponentType", componentTypes[addComponentType_])) {
        for (int i = 0; i < static_cast<int>(std::size(componentTypes)); ++i) {
            if (!EditorExperience::ShowsComponent(experience_, i)) continue;
            if (ImGui::Selectable(componentTypes[i], i == addComponentType_)) addComponentType_ = i;
            if (i == addComponentType_) ImGui::SetItemDefaultFocus();
        }
        if (experience_ == EditorExperience::Level::Simple) ImGui::TextDisabled("ほかの種類は「表示」メニューで標準にすると出ます。");
        ImGui::EndCombo();
    }

    if (addComponentType_ == 0) {
        const std::string modelPath = assetManager_ != nullptr
            ? assetManager_->GetAssetPath(addModelGuid_)
            : std::string{};
        ImGui::TextWrapped("モデル: %s", modelPath.c_str());
        ImGui::TextWrapped("GUID: %s", addModelGuid_.c_str());
        if (ImGui::Button("モデルを選択...###SelectModel")) {
            const std::string path = OpenAssetFileDialog(AssetType::Model);
            if (!path.empty() && assetManager_ != nullptr) {
                std::string error;
                const AssetGuid guid = assetManager_->ImportModel(path, &error);
                if (!guid.empty()) {
                    addModelGuid_ = guid;
                    lastMessage_ = "モデルアセットを選択しました。";
                } else {
                    lastMessage_ = error;
                }
            }
        }
    }

    if (!ImGui::Button("コンポーネントを追加###AddComponent")) {
        return;
    }

    lastMessage_.clear();
    if (addComponentType_ < 18 && (graphics_ == nullptr || assetManager_ == nullptr)) {
        lastMessage_ = "GraphicsまたはAssetManagerを利用できません。";
        return;
    }

    std::string beforeSnapshot;
    const uint64_t selectionBefore = selectedGameObjectId_;
    if (!CaptureSceneSnapshot(scene, beforeSnapshot)) {
        return;
    }

    switch (addComponentType_) {
    case 0: {
        std::string error;
        std::shared_ptr<Model> model = assetManager_->LoadModel(
            addModelGuid_, false, &error);
        if (model == nullptr) {
            lastMessage_ = error;
            return;
        }
        gameObject.AddComponent<ModelRendererComponent>(
            std::move(model),
            defaultTextureHandle_,
            addModelGuid_,
            defaultTextureGuid_);
        break;
    }
    case 1:
        gameObject.AddComponent<SpriteRendererComponent>(
            graphics_->GetSprite(),
            defaultTextureHandle_,
            defaultTextureGuid_);
        break;
    case 2:
        gameObject.AddComponent<PrimitiveRendererComponent>(
            graphics_->GetPrimitiveDrawer(),
            PrimitiveRendererComponent::PrimitiveType::Triangle,
            defaultTextureHandle_,
            defaultTextureGuid_);
        break;
    case 3:
        gameObject.AddComponent<PrimitiveRendererComponent>(
            graphics_->GetPrimitiveDrawer(),
            PrimitiveRendererComponent::PrimitiveType::Sphere,
            defaultTextureHandle_,
            defaultTextureGuid_);
        break;
    case 4:
        gameObject.AddComponent<LightComponent>(
            graphics_->GetLightingManager(),
            LightComponent::LightType::Directional);
        break;
    case 5:
        gameObject.AddComponent<LightComponent>(
            graphics_->GetLightingManager(),
            LightComponent::LightType::Point);
        break;
    case 6: {
        bool cameraExists = false;
        for (const std::unique_ptr<GameObject>& object :
            scene.GetGameObjects()) {
            if (object->GetComponent<CameraComponent>() != nullptr) {
                cameraExists = true;
                break;
            }
        }
        if (cameraExists) {
            lastMessage_ = "CameraComponentは現在1つだけ使用できます。";
            return;
        }
        gameObject.AddComponent<CameraComponent>(
            graphics_->GetDebugCamera(),
            inputManager_,
            graphics_->GetLightingManager());
        break;
    }
    case 7:
        gameObject.AddComponent<ParticleEmitterComponent>(
            graphics_->GetParticleDrawer(),
            defaultTextureHandle_,
            defaultTextureGuid_);
        break;
    case 8:
        gameObject.AddComponent<LightComponent>(
            graphics_->GetLightingManager(),
            LightComponent::LightType::Spot);
        break;
    case 9:
    case 10:
    case 11:
        gameObject.AddComponent<ColliderComponent>(
            graphics_->GetPrimitiveDrawer(),
            defaultTextureHandle_,
            static_cast<ColliderComponent::ColliderType>(addComponentType_ - 9));
        break;
    case 12:
        if (gameObject.GetComponent<RigidbodyComponent>() != nullptr) {
            lastMessage_ = "Rigidbodyは1つのGameObjectに1つまでです。";
            return;
        }
        gameObject.AddComponent<RigidbodyComponent>();
        break;
    case 13: {
        if (gameObject.GetComponent<VisualScriptComponent>() != nullptr) {
            lastMessage_ = "Visual Scriptは1つのGameObjectに1つまでです。";
            return;
        }
        const std::string pathBase =
            "Resources/VisualScripts/VisualScript_" +
            std::to_string(gameObject.GetId());
        std::string scriptPath = pathBase + ".vscript";
        int suffix = 1;
        while (std::filesystem::exists(scriptPath)) {
            scriptPath = pathBase + "_" + std::to_string(suffix++) +
                ".vscript";
        }
        auto* script = gameObject.AddComponent<VisualScriptComponent>(
            inputManager_, scriptPath);
        if(gameObject.GetComponent<CharacterMotorComponent>()){auto& graph=script->GetGraph();graph.Clear();graph.AddNode(VisualScriptNodeType::EventUpdate,40,80);graph.AddNode(VisualScriptNodeType::EventCharacterJumped,360,80);graph.AddNode(VisualScriptNodeType::EventCharacterLanded,680,80);auto& frame=graph.AddCommentFrame(20,20);frame.title="共通移動とゲーム固有の処理";frame.description="共通移動ノードで要求を送れます。独自のダッシュ条件を作る場合はC++スクリプト側の自動ダッシュを無効にしてください。";frame.memberNodeIds={graph.GetNodes()[0].id,graph.GetNodes()[1].id,graph.GetNodes()[2].id};frame.moveMembers=true;graph.FitCommentFrame(frame.id);}
        if (!script->SaveGraph()) {
            lastMessage_ = script->GetLastError();
            return;
        }
        break;
    }
    case 14:
    case 15:
    case 16:
    case 17: {
        if (gameObject.GetComponent<UIElementComponent>() != nullptr) { lastMessage_ = "UI Elementは1つまでです。"; return; }
        auto* ui = gameObject.AddComponent<UIElementComponent>(static_cast<UIElementComponent::Kind>(addComponentType_-14));
        if (ui->kind == UIElementComponent::Kind::Button) {
            ui->text = "Button";
            ui->style.text.h = UITextLayout::HAlign::Center;
            ui->style.text.v = UITextLayout::VAlign::Middle;
        }
        break;
    }
    case 18: {
        const auto types = EngineAPI::ScriptRegistry::List();
        if (types.empty()) { lastMessage_ = "C++スクリプトが未登録です。ScriptRegistry::Registerで登録してください。"; return; }
        gameObject.AddComponent<EngineAPI::NativeScriptComponent>(inputManager_, types.front());
        break;
    }
    case 21:
    case 22: {
        if (gameObject.GetComponent<UIElementComponent>() != nullptr) { lastMessage_ = "UI Elementは1つまでです。"; return; }
        auto* ui = gameObject.AddComponent<UIElementComponent>(addComponentType_ == 21 ? UIElementComponent::Kind::ScrollView : UIElementComponent::Kind::Image);
        if (ui->kind == UIElementComponent::Kind::Image) { ui->color = {1, 1, 1, 1}; }
        break;
    }
    case 19:
        if(!gameObject.GetComponent<CharacterMotorComponent>()){gameObject.AddComponent<CharacterMotorComponent>();if(!gameObject.GetComponent<RigidbodyComponent>())gameObject.AddComponent<RigidbodyComponent>();}break;
    case 20:
        if(!gameObject.GetComponent<PlayerCameraRig>()){auto* rig=gameObject.AddComponent<PlayerCameraRig>();rig->targetId=gameObject.GetId();}break;
    default:
        return;
    }

    lastMessage_ = "コンポーネントを追加しました。";
    CommitHistory(
        scene,
        std::string(componentTypes[addComponentType_]) + "を追加",
        std::move(beforeSnapshot),
        selectionBefore);
}
#endif
