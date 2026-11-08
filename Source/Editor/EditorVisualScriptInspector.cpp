#include "Editor.h"
#include "VisualScriptComponent.h"
#include "GameObject.h"
#include "Scene.h"
#include "AssetManager.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <set>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

void Editor::RecordScriptParameterEdit(VisualScriptComponent& script,
                                       const VisualScriptParameterState& before, bool changed) {
    auto* scene = script.GetOwner() ? script.GetOwner()->GetScene() : nullptr;
    if (!scene || isPlaying_)
        return;
    if (parameterBeforeSnapshot_.empty() && (changed || ImGui::IsItemActivated())) {
        const auto after = script.GetParameterState();
        std::string error;
        script.RestoreParameterState(before, error);
        CaptureSceneSnapshot(*scene, parameterBeforeSnapshot_);
        script.RestoreParameterState(after, error);
        parameterSelectionBefore_ = selectedGameObjectId_;
    }
    if (!parameterBeforeSnapshot_.empty() &&
        (ImGui::IsItemDeactivatedAfterEdit() || (!ImGui::IsAnyItemActive() && changed)))
        CommitParameterHistory(*scene);
}
void Editor::CommitParameterHistory(Scene& scene) {
    if (parameterBeforeSnapshot_.empty())
        return;
    CommitHistory(scene, "Visual Scriptの個別設定を変更", std::move(parameterBeforeSnapshot_),
                  parameterSelectionBefore_);
    parameterBeforeSnapshot_.clear();
}

void Editor::DrawVisualScriptInspector(VisualScriptComponent& script) {
    auto* owner = script.GetOwner();
    auto* scene = owner ? owner->GetScene() : nullptr;
    std::string locked;
    const bool editable = !isPlaying_ && script.CanEditInitialValues(locked);
    std::array<char, 260> path{};
    const auto& currentPath = script.GetScriptPath();
    std::copy_n(currentPath.data(), (std::min)(currentPath.size(), path.size() - 1), path.data());
    ImGui::BeginDisabled(!editable);
    if(bool paused=script.RunsWhilePaused();ImGui::Checkbox("一時停止中も動かす###VisualScriptRunsWhilePaused",&paused))script.SetRunsWhilePaused(paused);
    ImGui::SetItemTooltip("ポーズメニューなど、時間を止めている間も動かすスクリプトで使います。Delayやタイマーも実時間で進みます。");
    if(currentPath.empty())ImGui::TextWrapped("このグラフはシーン／Prefab内に保存されます。外部.vscriptへ保存する場合はパスを指定してください。");
    ImGui::TextUnformatted("ファイル");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("###VisualScriptPath", path.data(), path.size()))
        script.SetScriptPath(path.data());
    if (ImGui::Button("保存###SaveVisualScriptInspector"))
        lastMessage_ = script.SaveGraph() ? (currentPath.empty()?"埋め込みグラフです。シーン／Prefabを保存してください。":"Visual Scriptを保存しました。") : script.GetLastError();
    ImGui::SameLine();
    if (ImGui::Button("読み込み###LoadVisualScriptInspector"))
        lastMessage_ =
            script.LoadGraph() ? "Visual Scriptを読み込みました。" : script.GetLastError();
    ImGui::EndDisabled();
    DrawAssetDropTarget(script,EditorAssetActions::Target::Script);
    if (const auto* state =
            VisualScriptRuntime::ResolveState(script.GetGraph(), script.GetCurrentStateId())) {
        ImGui::Text("現在の状態: %s (%.2f秒)", state->name.c_str(), script.GetStateTime());
    }

    script.MigrateLegacyParameters();
    const auto before = script.GetParameterState();
    const auto record = [&](bool changed) { RecordScriptParameterEdit(script, before, changed); };
    const auto set = [&](const std::string& id, const VisualScriptParameterValue& value) {
        std::string error;
        const bool result = script.SetInitialValue(id, value, error);
        if (!result)
            lastMessage_ = error;
        return result;
    };
    std::vector<std::string> warnings;
    const auto effective = script.ResolveInitialValues(&warnings);
    ImGui::SeparatorText("公開変数");
    if (!editable)
        ImGui::TextDisabled("再生中の初期設定は変更できません。実行時の値は下に表示します。");
    ImGui::BeginDisabled(!editable);
    if (ImGui::SmallButton("全て既定値へ###ResetAllScriptParameters")) {
        std::string error;
        record(script.ResetInitialValues(error));
    }
    std::set<std::string> categories;
    for (const auto& v : script.GetGraph().GetVariables())
        if (v.metadata.exposed)
            categories.insert(v.metadata.category);
    for (const auto& category : categories) {
        if (!category.empty())
            ImGui::SeparatorText(category.c_str());
        for (const auto& v : script.GetGraph().GetVariables()) {
            if (!v.metadata.exposed || v.metadata.category != category)
                continue;
            const auto id = VisualScriptParameters::VariableId(v);
            const auto state = script.GetParameterState();
            const bool overridden = state.overrides.contains(id);
            const auto value = effective.at(v.name);
            ImGui::PushID(id.c_str());
            const auto label = (v.metadata.displayName.empty() ? v.name : v.metadata.displayName) +
                               (overridden ? " *" : "");
            ImGui::TextUnformatted(label.c_str());
            if(ImGui::IsItemHovered()&&!v.metadata.description.empty()){ImGui::BeginTooltip();ImGui::TextWrapped("%s",v.metadata.description.c_str());ImGui::EndTooltip();}
            ImGui::SetNextItemWidth((std::max)(100.f, ImGui::GetContentRegionAvail().x - 80));
            bool changed = false;
            switch (v.type) {
            case VisualScriptValueType::Float: {
                float number = value.number;
                if (v.metadata.hasRange) {
                    if (ImGui::SliderFloat("###InitialValue", &number, v.metadata.minimum,
                                           v.metadata.maximum)) {
                        const double minimum = v.metadata.minimum, step = v.metadata.step;
                        const double snapped =
                            minimum +
                            std::round((static_cast<double>(number) - minimum) / step) * step;
                        number = static_cast<float>(
                            std::clamp(snapped, minimum, static_cast<double>(v.metadata.maximum)));
                        changed = set(id, VisualScriptParameterValue::Float(number));
                    }
                } else if (ImGui::DragFloat("###InitialValue", &number, v.metadata.step))
                    changed = set(id, VisualScriptParameterValue::Float(number));
                break;
            }
            case VisualScriptValueType::Boolean: {
                bool boolean = value.boolean;
                if (ImGui::Checkbox("###InitialValue", &boolean))
                    changed = set(id, VisualScriptParameterValue::Boolean(boolean));
                break;
            }
            case VisualScriptValueType::Vector3: {
                auto vector = value.vector;
                if (ImGui::DragFloat3("###InitialValue", &vector.x, v.metadata.step))
                    changed = set(id, VisualScriptParameterValue::Vector(vector));
                break;
            }
            case VisualScriptValueType::GameObject: {
                const auto* object = scene ? scene->FindGameObject(value.objectId) : nullptr;
                if (ImGui::BeginCombo("###InitialValue", object           ? object->GetName().c_str()
                                                     : value.objectId ? "参照切れ"
                                                                      : "未設定")) {
                    if (ImGui::Selectable("未設定", value.objectId == 0))
                        changed = set(id, VisualScriptParameterValue::Object(0));
                    if (scene)
                        for (const auto& target : scene->GetGameObjects()) {
                            const auto option =
                                target->GetName() + "##" + std::to_string(target->GetId());
                            if (ImGui::Selectable(option.c_str(),
                                                  target->GetId() == value.objectId))
                                changed =
                                    set(id, VisualScriptParameterValue::Object(target->GetId()));
                        }
                    ImGui::EndCombo();
                }
                break;
            }
            default:
                break;
            }
            if (ImGui::IsItemHovered() && !v.metadata.description.empty()) {
                ImGui::BeginTooltip();
                ImGui::TextWrapped("%s", v.metadata.description.c_str());
                ImGui::EndTooltip();
            }
            record(changed);
            DrawPrefabPropertyActions(*owner,script.GetPrefabComponentId(),"parameters/"+id);
            ImGui::SameLine();
            ImGui::BeginDisabled(!overridden);
            if (ImGui::SmallButton("戻す###ResetInitialValue")) {
                std::string error;
                record(script.ResetInitialValue(id, error));
            }
            ImGui::EndDisabled();
            ImGui::TextDisabled("%s", overridden                          ? "個別設定"
                                      : state.prefabDefaults.contains(id) ? "Prefabから継承"
                                                                          : "グラフの初期値");
            ImGui::PopID();
        }
    }
    ImGui::TextDisabled("* はこのGameObjectだけの設定。数値が同じでも上書きを保持します。");
    if (!warnings.empty()) {
        ImGui::SeparatorText("未適用の設定");
        for (const auto& warning : warnings)
            ImGui::TextWrapped("%s", warning.c_str());
        for (const auto& [id, value] : script.GetParameterState().overrides) {
            const auto* variable = script.GetGraph().FindVariableById(id);
            std::string error;
            if (variable && variable->metadata.exposed &&
                VisualScriptParameters::ValidateValue(*variable, value, error))
                continue;
            ImGui::PushID(id.c_str());
            ImGui::TextWrapped("%s", id.c_str());
            if (ImGui::SmallButton("この個別設定を削除"))
                record(script.ResetInitialValue(id, error));
            ImGui::PopID();
        }
    }
    if (ImGui::CollapsingHeader("個別設定の編集API###InitialParameterAPI")) {
        if (parameterPreviewOwner_ != (owner ? owner->GetId() : 0)) {
            parameterPreview_ = {};
            parameterPreviewOwner_ = owner ? owner->GetId() : 0;
        }
        if (ImGui::Button("設定JSONをコピー###CopyInitialParameterContext"))
            ImGui::SetClipboardText(script.ExportParameterContext().c_str());
        ImGui::SameLine();
        if (ImGui::Button("貼り付け###PasteInitialParameterPatch")) {
            const char* text = ImGui::GetClipboardText();
            if (text && std::strlen(text) < parameterPatchText_.size()) {
                parameterPatchText_.fill(0);
                std::copy_n(text, std::strlen(text), parameterPatchText_.data());
                parameterPreview_ = {};
            } else
                lastMessage_ = "編集JSONは16383バイト以内にしてください。";
        }
        if (ImGui::InputTextMultiline("編集JSON###InitialParameterPatch",
                                      parameterPatchText_.data(), parameterPatchText_.size(),
                                      ImVec2(-1, 140)))
            parameterPreview_ = {};
        if (ImGui::Button("検証・プレビュー###PreviewInitialParameters")) {
            if (!script.PreviewParameterPatch(parameterPatchText_.data(), parameterPreview_,
                                              lastMessage_))
                parameterPreview_ = {};
        }
        for (const auto& change : parameterPreview_.changes)
            ImGui::TextWrapped("%s", change.c_str());
        ImGui::BeginDisabled(!parameterPreview_.valid);
        if (ImGui::Button("一括適用###ApplyInitialParameters")) {
            record(script.ApplyParameterPatch(parameterPreview_, lastMessage_));
            parameterPreview_ = {};
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("キャンセル###CancelInitialParameters"))
            parameterPreview_ = {};
    }
    for (auto& node : script.GetGraph().GetNodes())
        if (node.type == VisualScriptNodeType::SpawnPrefab && assetManager_) {
            ImGui::PushID(node.id);
            const auto label = node.name + " / Prefab";
            const auto current = assetManager_->GetAssetPath(node.stringValue);
            if (ImGui::BeginCombo(label.c_str(),
                                  current.empty() ? "Prefabを選択" : current.c_str())) {
                if (ImGui::Selectable("未設定", node.stringValue.empty()))
                    node.stringValue.clear();
                for (const auto& asset : assetManager_->GetAssets(AssetType::Prefab))
                    if (ImGui::Selectable((asset.filePath + "##" + asset.guid).c_str(),
                                          node.stringValue == asset.guid))
                        node.stringValue = asset.guid;
                ImGui::EndCombo();
            }
            ImGui::PopID();
        }
    ImGui::EndDisabled();
    if (isPlaying_ && ImGui::CollapsingHeader("実行時の値###RuntimeScriptParameters"))
        for (const auto& [name, value] : script.GetRuntimeVariables()) {
            switch (value.type) {
            case VisualScriptValueType::Float:
                ImGui::Text("%s: %.6g", name.c_str(), static_cast<double>(value.number));
                break;
            case VisualScriptValueType::Boolean:
                ImGui::Text("%s: %s", name.c_str(), value.boolean ? "true" : "false");
                break;
            case VisualScriptValueType::Vector3:
                ImGui::Text(
                    "%s: (%.3f, %.3f, %.3f)", name.c_str(), static_cast<double>(value.vector.x),
                    static_cast<double>(value.vector.y), static_cast<double>(value.vector.z));
                break;
            case VisualScriptValueType::GameObject:
                ImGui::Text("%s: %s", name.c_str(),
                            value.objectId ? value.objectName.c_str() : "未設定");
                break;
            default:
                break;
            }
        }
    ImGui::TextDisabled("ノード数: %zu / 前回実行: %d", script.GetGraph().GetNodes().size(),
                        script.GetLastExecutionCount());
    if (const auto* runtimeError = script.GetLastRuntimeError())
        ImGui::TextWrapped("%s", VisualScriptRuntime::FormatRuntimeError(*runtimeError).c_str());
    else if (!script.GetLastError().empty())
        ImGui::TextWrapped("エラー: %s", script.GetLastError().c_str());
}
#else
void Editor::DrawVisualScriptInspector(VisualScriptComponent&) {
}
#endif
