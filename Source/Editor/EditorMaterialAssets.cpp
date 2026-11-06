#include "EditorMaterialAssets.h"
#include "EditorCommands.h"
#include "ShaderParameterControls.h"
#include "AssetManager.h"
#include "MaterialAssetService.h"
#include "Material.h"
#include "Graphics.h"
#include "VisualScriptAuthoring.h"
#include "PrefabInstanceComponent.h"
#include "PrefabOverrideService.h"
#include "GameObject.h"
#include <algorithm>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include <commdlg.h>
#endif
namespace {
std::string Text(const std::filesystem::path& p) {
    auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
} // namespace
void EditorMaterialAssets::Initialize(AssetManager* a, Graphics* g) {
    assets_ = a;
    graphics_ = g;
    preview_.Initialize(g);
    preview_.SetAssets(a);
    preview_.SetEditMode(ShaderGraphEditor::EditMode::Simple);
}
std::string EditorMaterialAssets::SaveDialog(const std::string& name) {
#ifdef USE_IMGUI
    std::array<wchar_t, 32768> path{};
    auto p = std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(name.data()), name.size()));
    const auto w = p.wstring();
    std::copy_n(w.data(), (std::min)(w.size(), path.size() - 1), path.data());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = path.data();
    dialog.nMaxFile = static_cast<DWORD>(path.size());
    dialog.lpstrFilter = L"Material (*.material)\0*.material\0";
    dialog.lpstrDefExt = L"material";
    dialog.lpstrInitialDir = L"Resources";
    dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
    return GetSaveFileNameW(&dialog) ? Text(std::filesystem::path(path.data())) : std::string{};
#else
    (void)name;
    return {};
#endif
}
bool EditorMaterialAssets::CreateFromGraph(ShaderGraphEditor& graph, const std::string& path,
                                           std::string& guid, std::string& error) {
    if (!graph.assets_ || graph.settings_.domain == ShaderGraphEditor::Domain::Function ||
        graph.settings_.domain == ShaderGraphEditor::Domain::PostProcess) {
        error = "モデル用のシェーダーグラフが必要です。";
        return false;
    }
    if (!graph.SaveAndCompile()) {
        error = graph.Status();
        return false;
    }
    const auto graphGuid = graph.assets_->Import(Text(graph.path_), AssetType::ShaderGraph, &error);
    if (graphGuid.empty())
        return false;
    MaterialAsset data;
    data.shaderGraphGuid = graphGuid;
    return graph.assets_->Materials().Save(path, data, "", guid, error);
}
bool EditorMaterialAssets::SaveAppearance(const Material& material, const std::string& path,
                                          std::string& error) {
    MaterialAsset data;
    data.shaderName = material.GetShaderName();
    if (!material.AssetGuid().empty()) {
        auto source = assets_->Materials().Source(material.AssetGuid(), error);
        if (!source || !error.empty())
            return false;
        data = source->data;
    }
    data.values = material.CaptureEffective();
    std::string guid;
    if (!assets_->Materials().Save(path, data, "", guid, error))
        return false;
    return Open(guid, error);
}
void EditorMaterialAssets::Restore(const MaterialAsset& value) {
    data_ = value;
    if (previewMaterial_)
        previewMaterial_->SetInheritance({}, data_.values);
}
bool EditorMaterialAssets::Load(const std::string& guid, std::string& error) {
    const auto* asset = assets_ ? assets_->FindAsset(guid) : nullptr;
    if (!asset || asset->type != AssetType::Material) {
        error = "材質アセットが見つかりません。";
        return false;
    }
    const auto path = asset->filePath;
    std::string text, shader;
    MaterialAsset data;
    if (!VisualScriptAuthoring::ReadText(path, text, error) ||
        !MaterialAsset::Read(text, data, error) ||
        !assets_->Materials().ResolveShader(data, shader, error))
        return false;
    auto material = graphics_->CreateMaterial(shader);
    if (!material) {
        error = "材質プレビューを作成できません。";
        return false;
    }
    guid_ = guid;
    path_ = path;
    revision_ = VisualScriptAuthoring::TextRevision(text);
    data_ = saved_ = data;
    previewMaterial_ = std::move(material);
    previewMaterial_->SetInheritance({}, data_.values);
    undo_.clear();
    redo_.clear();
    open_ = focus_ = true;
    editing_ = false;
    message_.clear();
    return true;
}
bool EditorMaterialAssets::Open(const std::string& guid, std::string& error) {
    if (open_ && guid == guid_) {
        focus_ = true;
        return true;
    }
    if (open_ && data_.Serialize() != saved_.Serialize()) {
        pending_ = guid;
        focus_ = true;
        error = "材質に未保存の変更があります。材質ウィンドウで保存・破棄を選択してください。";
        return false;
    }
    return Load(guid, error);
}
void EditorMaterialAssets::Record(const MaterialAsset& before) {
    if (before.Serialize() == data_.Serialize())
        return;
    undo_.push_back(before);
    if (undo_.size() > 100)
        undo_.erase(undo_.begin());
    redo_.clear();
}
bool EditorMaterialAssets::ImportOverrides(const Material& material, std::string& error) {
    if (material.AssetGuid().empty()) {
        error = "共有材質への参照が必要です。";
        return false;
    }
    if (!Open(material.AssetGuid(), error))
        return false;
    import_ = material.LocalOverrides();
    importParameters_.clear();
    importTextures_.clear();
    showImport_ = true;
    return true;
}
void EditorMaterialAssets::ForgetPrefabOverride(GameObject& object, const std::string& component,
                                                uint32_t slot, const std::string& kind,
                                                const std::string& id) {
    for (auto* root = &object; root; root = root->GetParent())
        if (auto* instance = root->GetComponent<PrefabInstanceComponent>()) {
            std::string error;
            std::vector<PrefabOverrideService::Patch> patches;
            if (!PrefabOverrideService::Deserialize(instance->GetOverridesJson(), patches, error))
                return;
            const auto prefix = PrefabOverrideService::Path(
                {"objects", object.GetPrefabObjectId(), "components", component, "shaderMaterials",
                 std::to_string(slot), "binding", "values", kind, id});
            std::erase_if(patches, [&](const auto& p) {
                return p.path == prefix || p.path.starts_with(prefix + "/");
            });
            instance->SetTracking(instance->GetBaselineJson(),
                                  PrefabOverrideService::Serialize(patches),
                                  instance->GetSourceRevision());
            return;
        }
}
void EditorMaterialAssets::Draw(bool locked, std::shared_ptr<Model> model,
                                const std::function<void(const std::string&)>& openGraph) {
#ifdef USE_IMGUI
    if (!open_)
        return;
    if (const auto* current = assets_->FindAsset(guid_);
        current && current->type == AssetType::Material)
        path_ = current->filePath;
    if (focus_) {
        ImGui::SetNextWindowFocus();
        focus_ = false;
    }
    bool visible = true;
    if (!ImGui::Begin("材質###Material Asset", &visible)) {
        ImGui::End();
        return;
    }
    if (!visible) {
        if (data_.Serialize() == saved_.Serialize())
            open_ = false;
        else
            pending_ = "@close";
    }
    if (!locked && ImGui::GetTime() >= nextDiskCheck_) {
        nextDiskCheck_ = ImGui::GetTime() + 1;
        std::string disk, issue;
        if (!VisualScriptAuthoring::ReadText(path_, disk, issue))
            message_ = issue;
        else if (VisualScriptAuthoring::TextRevision(disk) != revision_) {
            if (data_.Serialize() == saved_.Serialize() && !editing_ && !ImGui::IsAnyItemActive()) {
                if (!Load(guid_, issue))
                    message_ = issue;
            } else
                message_ =
                    "外部で材質が変更されました。編集中の内容は保持しています。別名保存か再読み込みで解決してください。";
        }
    }
    const auto save = [&]() {
        std::string guid;
        if (!assets_->Materials().Save(path_, data_, revision_, guid, message_))
            return false;
        guid_ = guid;
        std::string text;
        if (!VisualScriptAuthoring::ReadText(path_, text, message_))
            return false;
        revision_ = VisualScriptAuthoring::TextRevision(text);
        saved_ = data_;
        message_ = "共有材質を保存しました。継承している個体へ反映します。";
        return true;
    };
    if (!locked && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        if (EditorCommands::Pressed("file.save"))
            save();
        if (EditorCommands::Pressed("edit.redo") && !redo_.empty()) {
            undo_.push_back(data_);
            auto value = redo_.back();
            redo_.pop_back();
            Restore(value);
        } else if (EditorCommands::Pressed("edit.undo") && !undo_.empty()) {
            redo_.push_back(data_);
            auto value = undo_.back();
            undo_.pop_back();
            Restore(value);
        }
    }
    ImGui::TextWrapped("%s%s", path_.c_str(),
                       data_.Serialize() != saved_.Serialize() ? " ● 未保存" : "");
    ImGui::TextWrapped("共有材質の編集です。この材質の値を継承している個体へ反映されます。");
    ImGui::BeginDisabled(locked);
    if (ImGui::Button("保存###SaveMaterial"))
        save();
    ImGui::SameLine();
    if (ImGui::Button("別名保存")) {
        const auto path = SaveDialog();
        if (!path.empty()) {
            std::string guid;
            if (assets_->Materials().Save(path, data_, "", guid, message_)) {
                saved_ = data_;
                Load(guid, message_);
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("再読み込み"))
        pending_ = guid_;
    ImGui::SameLine();
    ImGui::BeginDisabled(undo_.empty());
    if (ImGui::Button("元に戻す")) {
        redo_.push_back(data_);
        auto value = undo_.back();
        undo_.pop_back();
        Restore(value);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(redo_.empty());
    if (ImGui::Button("やり直す")) {
        undo_.push_back(data_);
        auto value = redo_.back();
        redo_.pop_back();
        Restore(value);
    }
    ImGui::EndDisabled();
    if (!data_.shaderGraphGuid.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("グラフを編集"))
            openGraph(data_.shaderGraphGuid);
    }
    if (!pending_.empty())
        ImGui::OpenPopup("未保存の材質###MaterialUnsaved");
    if (ImGui::BeginPopupModal("未保存の材質###MaterialUnsaved", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped(
            "現在の編集を保存してから進むか、破棄して読み込みます。外部変更がある場合は別名保存でも退避できます。");
        bool proceed = false;
        if (ImGui::Button("保存して続行"))
            proceed = save();
        ImGui::SameLine();
        if (ImGui::Button("破棄して続行"))
            proceed = true;
        ImGui::SameLine();
        if (ImGui::Button("保留")) {
            pending_.clear();
            ImGui::CloseCurrentPopup();
        }
        if (proceed) {
            auto target = pending_;
            pending_.clear();
            if (target == "@close")
                open_ = false;
            else
                Load(target, message_);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (showImport_) {
        ImGui::Separator();
        ImGui::TextUnformatted("共有材質へ取り込む項目を選択");
        for (const auto& [id, p] : import_.parameters) {
            bool check = importParameters_.contains(id);
            if (ImGui::Checkbox((p.name + "##import" + id).c_str(), &check)) {
                if (check)
                    importParameters_.insert(id);
                else
                    importParameters_.erase(id);
            }
        }
        for (const auto& [id, t] : import_.textures) {
            (void)t;
            bool check = importTextures_.contains(id);
            if (ImGui::Checkbox(("画像 " + id).c_str(), &check)) {
                if (check)
                    importTextures_.insert(id);
                else
                    importTextures_.erase(id);
            }
        }
        if (ImGui::Button("選択した項目を取り込む")) {
            const auto before = data_;
            for (const auto& id : importParameters_)
                data_.values.parameters[id] = import_.parameters.at(id);
            for (const auto& id : importTextures_)
                data_.values.textures[id] = import_.textures.at(id);
            Record(before);
            Restore(data_);
            showImport_ = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("取り込みをやめる"))
            showImport_ = false;
    }
    if (!message_.empty())
        ImGui::TextWrapped("%s", message_.c_str());
    const float side = std::clamp(ImGui::GetContentRegionAvail().x * .42f, 220.f, 430.f);
    ImGui::BeginChild("MaterialParameters", ImVec2(side, 0), true);
    if (previewMaterial_) {
        const float multiplier = ShaderParameterControls::PrecisionToolbar(precision_);
        const auto parameterVisible = [&](const ShaderParameterPresentation& ui) {
            if (!ui.exposed)
                return false;
            if (ui.conditionId.empty())
                return true;
            const auto* value = previewMaterial_->FindParameter(ui.conditionId);
            return value && ((value->type == ShaderParameterType::Int ||
                                      value->type == ShaderParameterType::Bool
                                  ? value->integer != 0
                                  : value->floats[0] != 0) == ui.showWhen);
        };
        std::string category;
        for (const auto& p : previewMaterial_->GetParameterDefinitions()) {
            if (!parameterVisible(p.ui))
                continue;
            if (p.ui.category != category) {
                category = p.ui.category;
                if (!category.empty()) {
                    ImGui::Separator();
                    ImGui::TextUnformatted(category.c_str());
                }
            }
            ImGui::PushID(p.id.c_str());
            auto* current = previewMaterial_->FindParameter(p.id.empty() ? p.name : p.id);
            if (!current) {
                ImGui::PopID();
                continue;
            }
            auto value = *current;
            const auto label = p.ui.displayName.empty()
                                   ? p.displayName.empty() ? p.name : p.displayName
                                   : p.ui.displayName;
            ImGui::TextUnformatted(label.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled(data_.values.parameters.contains(p.id) ? "● 材質の設定"
                                                                       : "グラフを継承");
            ShaderParameterControls::Edit edit;
            if (p.type == ShaderParameterType::Int) {
                edit.changed = ImGui::InputInt("値", &value.integer);
                edit.activated = ImGui::IsItemActivated();
            } else if (p.type == ShaderParameterType::Bool) {
                bool v = value.integer != 0;
                edit.changed = ImGui::Checkbox("値", &v);
                value.integer = v ? 1 : 0;
                edit.activated = ImGui::IsItemActivated();
            } else {
                const int count = p.type == ShaderParameterType::Float    ? 1
                                  : p.type == ShaderParameterType::Float2 ? 2
                                  : p.type == ShaderParameterType::Float3 ? 3
                                                                          : 4;
                edit = ShaderParameterControls::Draw(
                    value.floats, count, p.color || (count == 3 && p.ui.category == "色"), p.ui,
                    multiplier);
            }
            if (edit.activated) {
                if (editing_)
                    Record(editBefore_);
                editBefore_ = data_;
                editing_ = true;
            }
            if (edit.changed) {
                if (!editing_) {
                    editBefore_ = data_;
                    editing_ = true;
                }
                if (previewMaterial_->SetParameter(p.id.empty() ? p.name : p.id, value, message_))
                    data_.values = previewMaterial_->LocalOverrides();
            }
            if (editing_ && !ImGui::IsAnyItemActive()) {
                Record(editBefore_);
                editing_ = false;
            }
            if (edit.accepted && edit.error.empty() && !edit.changed)
                message_.clear();
            if (!edit.error.empty())
                message_ = edit.error;
            if (ImGui::SmallButton("グラフの既定値へ戻す")) {
                auto snapshot = data_;
                previewMaterial_->ResetParameter(p.id);
                data_.values = previewMaterial_->LocalOverrides();
                Record(snapshot);
            }
            ImGui::PopID();
        }
        for (const auto& t : previewMaterial_->TextureDefinitions()) {
            if (!parameterVisible(t.ui))
                continue;
            ImGui::PushID(t.id.c_str());
            auto current = data_.values.textures.find(t.id);
            const auto guid =
                current == data_.values.textures.end() ? t.guid : current->second.guid;
            bool srgb = current == data_.values.textures.end() ? t.srgb : current->second.srgb;
            const auto label = t.ui.displayName.empty() ? t.name : t.ui.displayName;
            ImGui::TextUnformatted(label.c_str());
            ImGui::Button((guid.empty() ? "画像をドロップ" : guid).c_str(), ImVec2(-1, 28));
            if (ImGui::BeginDragDropTarget()) {
                if (const auto* p = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
                    if (p->DataSize > 1 && p->DataSize <= 129) {
                        const std::string drop(
                            static_cast<const char*>(p->Data),
                            strnlen_s(static_cast<const char*>(p->Data), p->DataSize));
                        const auto* a = assets_->FindAsset(drop);
                        if (a && a->type == AssetType::Texture) {
                            auto snapshot = data_;
                            previewMaterial_->SetTexture(t.id, drop, srgb);
                            data_.values = previewMaterial_->LocalOverrides();
                            Record(snapshot);
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }
            if (ImGui::Checkbox("sRGB", &srgb)) {
                auto snapshot = data_;
                previewMaterial_->SetTexture(t.id, guid, srgb);
                data_.values = previewMaterial_->LocalOverrides();
                Record(snapshot);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("既定画像へ戻す")) {
                auto snapshot = data_;
                previewMaterial_->ResetTexture(t.id);
                data_.values = previewMaterial_->LocalOverrides();
                Record(snapshot);
            }
            ImGui::PopID();
        }
        for (const auto& issue : previewMaterial_->Unapplied())
            ImGui::TextWrapped("未適用: %s", issue.c_str());
        if (!previewMaterial_->LastError().empty())
            ImGui::TextWrapped("画像: %s", previewMaterial_->LastError().c_str());
    }
    ImGui::EndChild();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginChild("MaterialPreview", ImVec2(0, 0), true);
    preview_.SetPreviewModel(std::move(model));
    preview_.SetPreviewMaterial(previewMaterial_);
    preview_.DrawPreview();
    ImGui::EndChild();
    ImGui::End();
#else
    (void)locked;
    (void)model;
    (void)openGraph;
#endif
}
