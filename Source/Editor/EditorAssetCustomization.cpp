#include "AssetCatalog.h"
#include "AssetCustomizationService.h"
#include "AssetManager.h"
#include "BehaviorModel.h"
#include "Editor.h"
#include "GameObject.h"
#include "Scene.h"
#include <algorithm>
#include <functional>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
namespace {
void TextBuffer(std::string text, char *buffer, size_t size) {
    std::fill_n(buffer, size, char{});
    std::copy_n(text.data(), (std::min)(text.size(), size - 1), buffer);
}
} // namespace
void Editor::RequestCustomizationSave(GameObject &root, uint64_t script) {
    customizationRoot_ = root.GetId();
    customizationScript_ = script ? script : root.GetId();
    customizationOpen_ = true;
    customizationScope_ = 0;
    customizationSwitch_ = true;
    customizationPlan_ = {};
    TextBuffer(root.GetName() + "_Custom", customizationName_.data(), customizationName_.size());
    TextBuffer(assetManager_
                   ? AssetPaths::Text(AssetPaths::From(assetManager_->GetAssetRootDirectory()) /
                                      "MyAssets")
                   : "Resources/MyAssets",
               customizationFolder_.data(), customizationFolder_.size());
}
void Editor::DrawCustomizationInspector(Scene &scene, GameObject &root) {
    if (!ImGui::CollapsingHeader("動作・アセットの改造###CustomizeAsset",
                                 ImGuiTreeNodeFlags_DefaultOpen))
        return;
    const bool locked = isPlaying_ || scene.HasPendingDebugFrame();
    ImGui::BeginDisabled(locked);
    std::vector<GameObject *> targets;
    std::function<void(GameObject &)> visit = [&](GameObject &object) {
        if (object.GetComponent<VisualScriptComponent>())
            targets.push_back(&object);
        for (auto *child : object.GetChildren())
            visit(*child);
    };
    visit(root);
    for (auto *object : targets) {
        auto *script = object->GetComponent<VisualScriptComponent>();
        ImGui::PushID(static_cast<int>(object->GetId()));
        ImGui::TextUnformatted(object->GetName().c_str());
        ImGui::TextDisabled("%s", script->CustomizationJson().empty() ? "元の処理"
                                                                      : "このオブジェクト用の改造");
        const auto open = [&](int call) {
            const auto originalState = script->CaptureAuthoringState();
            std::string before;
            if (!CaptureSceneSnapshot(scene, before))
                return;
            if (!AssetCustomizationService::Begin(*script, lastMessage_))
                return;
            std::string graph = "main";
            if (call) {
                auto *node = script->GetGraph().FindNode(call);
                if (node && !node->behaviorAsset.empty()) {
                    if (!Behaviors::CopyLocal(script->GetGraph(), call, assetManager_,
                                              lastMessage_)) {
                        script->RestoreAuthoringState(originalState);
                        return;
                    }
                    node = script->GetGraph().FindNode(call);
                }
                if (node)
                    graph = node->behaviorId;
            }
            selectedGameObjectId_ = object->GetId();
            scriptAssets_.Close();
            visualScriptEditor_.FocusBehaviorGraph(graph);
            focusScriptAssetRequested_ = true;
            CommitHistory(scene, "自分用の動作を編集", std::move(before), object->GetId());
        };
        if (ImGui::Button("動きを編集（自分用）###EditCustomBehavior")) {
            open(0);
            ImGui::PopID();
            ImGui::EndDisabled();
            return;
        }
        std::string sourceGuid = script->GetScriptGuid(), sourcePrefab;
        if (!script->CustomizationJson().empty()) {
            VisualScriptJson::JsonValue source;
            std::string error;
            if (VisualScriptJson::JsonParser(script->CustomizationJson()).Parse(source, error)) {
                if (const auto *guid = source.Find("guid"))
                    sourceGuid = guid->string;
                if (const auto *guid = source.Find("prefab"))
                    sourcePrefab = guid->string;
            }
        }
        if (!sourceGuid.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("共有元を編集"))
                if (scriptAssets_.Open(*assetManager_, scene, sourceGuid, lastMessage_))
                    focusScriptAssetRequested_ = true;
        } else if (!sourcePrefab.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("共有元Prefabを開く"))
                RequestOpenPrefab(sourcePrefab);
        }
        std::vector<std::pair<int, std::string>> calls;
        for (const auto &node : script->GetGraph().GetNodes())
            if (node.type == VisualScriptNodeType::RunBehavior)
                calls.push_back({node.id, node.name});
        for (const auto &[id, name] : calls) {
            ImGui::PushID(id);
            ImGui::TextUnformatted(name.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("内部を開く")) {
                open(id);
                ImGui::PopID();
                ImGui::PopID();
                ImGui::EndDisabled();
                return;
            }
            ImGui::PopID();
        }
        ImGui::PopID();
    }
    if (!targets.empty() && ImGui::Button("自分のアセットとして保存###SaveCustomAsset"))
        RequestCustomizationSave(root, targets.front()->GetId());
    if (targets.empty())
        ImGui::TextDisabled("Visual Scriptを持つオブジェクトを配置すると編集できます。");
    ImGui::EndDisabled();
}
void Editor::DrawCustomizationDialog(Scene &scene) {
    if (customizationOpen_) {
        ImGui::OpenPopup("改造版を保存###SaveCustomizedAsset");
        customizationOpen_ = false;
    }
    ImGui::SetNextWindowSize({700, 620}, ImGuiCond_FirstUseEver);
    if (!ImGui::BeginPopupModal("改造版を保存###SaveCustomizedAsset", nullptr,
                                ImGuiWindowFlags_NoSavedSettings))
        return;
    auto *root = scene.FindGameObject(customizationRoot_);
    const bool locked = isPlaying_ || scene.HasPendingDebugFrame() || !root || !assetManager_;
    ImGui::BeginDisabled(locked);
    bool changed = false;
    changed |= ImGui::InputText("名前", customizationName_.data(), customizationName_.size());
    changed |= ImGui::InputText("保存フォルダー", customizationFolder_.data(),
                                customizationFolder_.size());
    changed |= ImGui::RadioButton("オブジェクト一式（Prefab＋動作）", &customizationScope_, 0);
    changed |= ImGui::RadioButton("選択した動作（Visual Scriptのみ）", &customizationScope_, 1);
    if (customizationScope_ == 1 && root) {
        std::function<void(GameObject &)> choices = [&](GameObject &object) {
            if (object.GetComponent<VisualScriptComponent>()) {
                bool selected = customizationScript_ == object.GetId();
                if (ImGui::RadioButton(
                        (object.GetName() + "###Script" + std::to_string(object.GetId())).c_str(),
                        selected)) {
                    customizationScript_ = object.GetId();
                    changed = true;
                }
            }
            for (auto *child : object.GetChildren())
                choices(*child);
        };
        choices(*root);
    }
    changed |=
        ImGui::Checkbox("保存後、この配置を新しいアセットへ切り替える", &customizationSwitch_);
    if (changed)
        customizationPlan_ = {};
    if (ImGui::Button("作成内容を確認###PreviewCustomAsset") && root) {
        AssetCustomizationService::Options options;
        options.name = customizationName_.data();
        options.folder = customizationFolder_.data();
        options.hierarchy = customizationScope_ == 0;
        options.scriptObject = customizationScript_;
        options.switchInstance = customizationSwitch_;
        AssetCustomizationService::Preview(*root, *assetManager_, sceneSerializer_, options,
                                           customizationPlan_, lastMessage_);
    }
    ImGui::Separator();
    ImGui::BeginChild("CustomAssetPlan", {0, 240}, true);
    if (customizationPlan_.valid) {
        for (const auto &file : customizationPlan_.files.files)
            ImGui::TextWrapped("作成: %s", file.destination.c_str());
        for (const auto &warning : customizationPlan_.warnings)
            ImGui::TextWrapped("設定が必要: %s", warning.c_str());
    } else
        ImGui::TextWrapped("作成内容を確認すると、保存ファイルと配置時に必要な設定を表示します。元"
                           "のアセットは維持されます。");
    ImGui::EndChild();
    ImGui::BeginDisabled(!customizationPlan_.valid);
    if (ImGui::Button("保存###CommitCustomAsset") && root) {
        std::string before;
        if (CaptureSceneSnapshot(scene, before) &&
            AssetCustomizationService::Commit(*root, *assetManager_, sceneSerializer_,
                                              prefabManager_, customizationPlan_, lastMessage_)) {
            CommitHistory(scene, "改造版への参照を変更", std::move(before), selectedGameObjectId_);
            assetManager_->RefreshAssets();
            assetBrowser_.Reveal(customizationPlan_.files.rootDestination);
            lastMessage_ = "改造版を保存しました。シーンも保存してください。Undoでは保存済みのファ"
                           "イルを残します。";
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("キャンセル"))
        ImGui::CloseCurrentPopup();
    if (!lastMessage_.empty())
        ImGui::TextWrapped("%s", lastMessage_.c_str());
    ImGui::EndPopup();
}
#endif
