#include "Editor.h"
#include "AssetManager.h"
#include "EditorInspectorUtilities.h"
#include "Graphics.h"
#include "Material.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "ShaderManager.h"
#include "Scene.h"
#include <algorithm>
#include <array>
#include <memory>
#include <utility>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

using namespace EditorInspectorUtilities;

void Editor::DrawModelRendererInspector(ModelRendererComponent& modelRenderer) {
    DrawColor(modelRenderer.GetColor());
    DrawPrefabPropertyActions(*modelRenderer.GetOwner(),modelRenderer.GetPrefabComponentId(),"color");
    DrawUVTransform(modelRenderer.GetUVTransform());
    bool lighting = modelRenderer.IsLightingEnabled();
    if (ImGui::Checkbox("ライティング###Lighting", &lighting)) {
        modelRenderer.SetLightingEnabled(lighting);
    }
    bool frustumCulling = modelRenderer.IsFrustumCullingEnabled();
    if (ImGui::Checkbox(
            "視錐台カリング###FrustumCulling", &frustumCulling)) {
        modelRenderer.SetFrustumCullingEnabled(frustumCulling);
    }
    if (assetManager_ != nullptr && ImGui::TreeNode("LOD（遠くで軽いモデルに切り替え）###ModelLods")) {
        auto levels = modelRenderer.GetLodLevels();
        bool changed = false;
        int removed = -1;
        for (size_t i = 0; i < levels.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::TextWrapped("%s", assetManager_->GetAssetPath(levels[i].modelGuid).c_str());
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
            if (ImGui::DragFloat("距離###LodDistance", &levels[i].distance, 0.5f, 0.0f, 100000.0f, "%.1f"))
                changed = true;
            ImGui::SameLine();
            if (ImGui::SmallButton("削除###RemoveLod"))
                removed = static_cast<int>(i);
            ImGui::PopID();
        }
        if (removed >= 0) {
            levels.erase(levels.begin() + removed);
            changed = true;
        }
        if (ImGui::BeginCombo("モデルを追加###AddLod", "選択してください")) {
            for (const auto& asset : assetManager_->GetAssets(AssetType::Model)) {
                if (asset.guid != modelRenderer.GetModelGuid() &&
                    ImGui::Selectable(asset.filePath.c_str())) {
                    if (auto model = assetManager_->LoadModel(asset.guid)) {
                        const float next = levels.empty() ? 20.0f : levels.back().distance * 2.0f;
                        levels.push_back({asset.guid, std::move(model), next});
                        changed = true;
                    }
                }
            }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("カメラからの距離がこの値を超えると切り替えます。アニメーション中は元のモデルを使います。");
        if (changed)
            modelRenderer.SetLodLevels(std::move(levels));
        ImGui::TreePop();
    }
    if (Model* model = modelRenderer.GetModel()) {
        const std::string modelPath = assetManager_ != nullptr
            ? assetManager_->GetAssetPath(modelRenderer.GetModelGuid())
            : std::string{};
        ImGui::TextWrapped(
            "モデルGUID: %s", modelRenderer.GetModelGuid().c_str());
        ImGui::TextWrapped("モデル: %s", modelPath.c_str());
        ImGui::Text(
            "頂点: %u  インデックス: %u  ノード: %u  ボーン: %u",
            model->GetVertexCount(), model->GetIndexCount(),
            model->GetNodeCount(), model->GetBoneCount());
        for (const auto& warning : model->GetImportWarnings()) ImGui::TextWrapped("取り込み: %s", warning.c_str());
        if (model->GetAnimationCount() > 0) {
            ImGui::SeparatorText("アニメーション");
            auto& scene = *modelRenderer.GetOwner()->GetScene();
            const bool locked = isPlaying_ || scene.HasPendingDebugFrame();
            if (!locked && modelRenderer.animationPreviewPlaying)
                modelRenderer.PreviewAnimation(ImGui::GetIO().DeltaTime);
            auto initial = modelRenderer.GetAnimationInitialSettings();
            const auto record = [&](bool changed) {
                const auto before = modelRenderer.GetAnimationInitialSettings();
                if (changed) {
                    std::string error;
                    if (!modelRenderer.SetAnimationInitialSettings(initial, error)) {
                        lastMessage_ = error;
                        return;
                    }
                }
                const auto after = modelRenderer.GetAnimationInitialSettings();
                TrackControllerEdit(
                    modelRenderer, changed,
                    [&] {
                        std::string error;
                        modelRenderer.SetAnimationInitialSettings(before, error, false);
                    },
                    [&] {
                        std::string error;
                        modelRenderer.SetAnimationInitialSettings(after, error, false);
                    });
            };
            const auto clipCombo = [&](const char* label, std::string& clip, bool allowDefault) {
                bool changed = false;
                const int current = model->FindAnimationIndex(clip);
                const auto* active = current >= 0 ? model->GetAnimation(static_cast<uint32_t>(current)) : nullptr;
                if (ImGui::BeginCombo(label, clip.empty() ? "既定のクリップ" : active ? active->name.c_str() : clip.c_str())) {
                    if (allowDefault && ImGui::Selectable("既定（先頭のクリップ）", clip.empty())) {
                        clip.clear();
                        changed = true;
                    }
                    for (uint32_t i = 0; i < model->GetAnimationCount(); ++i) {
                        const auto* candidate = model->GetAnimation(i);
                        if (candidate &&
                            ImGui::Selectable(candidate->name.c_str(), static_cast<int>(i) == current)) {
                            clip = candidate->id.empty() ? candidate->name : candidate->id;
                            changed = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                return changed;
            };
            ImGui::BeginDisabled(locked);
            if (ImGui::CollapsingHeader("保存する初期設定###InitialAnimation",
                                        ImGuiTreeNodeFlags_DefaultOpen)) {
                record(clipCombo("初期クリップ###InitialAnimationClip", initial.clip, true));
                record(ImGui::Checkbox("開始時に再生###AnimationAutoPlay", &initial.autoPlay));
                record(ImGui::Checkbox("初期ループ###InitialAnimationLoop", &initial.loop));
                record(ImGui::DragFloat("初期再生速度###InitialAnimationSpeed", &initial.speed,
                                        .01f, 0, 100, "%.2f", ImGuiSliderFlags_AlwaysClamp));
                record(ImGui::DragFloat("既定ブレンド秒数###DefaultAnimationBlend",
                                        &initial.blendSeconds, .01f, 0, 60, "%.2f",
                                        ImGuiSliderFlags_AlwaysClamp));
            }
            auto& clip = modelRenderer.animationPreviewClip;
            auto& options = modelRenderer.animationPreviewOptions;
            if (clip.empty()) {
                clip = model->GetAnimation(0)->name;
                options.blendSeconds = initial.blendSeconds;
                options.speed = initial.speed;
                options.loop = initial.loop;
            }
            clipCombo("遷移先クリップ###AnimationClip", clip, false);
            ImGui::DragFloat("ブレンド秒数###AnimationBlendSeconds", &options.blendSeconds, .01f, 0,
                             60, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::DragFloat("再生速度###PlaybackSpeed", &options.speed, .01f, 0, 100, "%.2f",
                             ImGuiSliderFlags_AlwaysClamp);
            ImGui::SliderFloat("開始位置###AnimationStartNormalized", &options.startNormalized, 0,
                               1);
            ImGui::Checkbox("ループ###LoopAnimation", &options.loop);
            ImGui::Checkbox("同じクリップも再開始###RestartAnimation", &options.restart);
            if (ImGui::Button("クロスフェードを確認###PreviewCrossFade")) {
                std::string error;
                if (modelRenderer.CrossFade(clip, options, error))
                    modelRenderer.animationPreviewPlaying = true;
                else
                    lastMessage_ = error;
            }
            if (ImGui::Button("再生###PlayAnimation")) {
                modelRenderer.ResumeAnimation();
                modelRenderer.animationPreviewPlaying = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("一時停止###PauseAnimation")) {
                modelRenderer.PauseAnimation();
                modelRenderer.animationPreviewPlaying = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("停止###StopAnimation"))
                modelRenderer.StopAnimation();
            if (ImGui::Button("初期状態へ戻す###ResetAnimationPreview")) {
                std::string error;
                modelRenderer.SetAnimationInitialSettings(initial, error);
            }
            if (ImGui::CollapsingHeader("速度ブレンドのプレビュー###PreviewBlend1D")) {
                auto& samples = modelRenderer.animationPreviewSamples;
                for (size_t i = 0; i < samples.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i));
                    clipCombo("クリップ###SampleClip", samples[i].clip, false);
                    ImGui::DragFloat("しきい値###SampleThreshold", &samples[i].threshold, .05f);
                    ImGui::PopID();
                }
                bool changed = ImGui::DragFloat("速度パラメーター###AnimationBlendParameter",
                                                &modelRenderer.animationPreviewParameter, .05f);
                bool start = ImGui::Button("速度ブレンドを確認###StartPreviewBlend1D");
                if (start || (changed && modelRenderer.GetAnimationPlayer().IsBlend1D())) {
                    std::string error;
                    auto blendOptions = options;
                    blendOptions.restart = start && options.restart;
                    if (modelRenderer.BlendAnimation1D(
                            samples, modelRenderer.animationPreviewParameter, blendOptions, error))
                        modelRenderer.animationPreviewPlaying = true;
                    else
                        lastMessage_ = error;
                }
            }
            float time = modelRenderer.GetAnimationTime();
            if (ImGui::SliderFloat("アニメーション時間###AnimationTime", &time, 0,
                                   (std::max)(.0001f, modelRenderer.GetCurrentAnimationDuration()),
                                   "%.3f s"))
                modelRenderer.SetAnimationTime(time);
            ImGui::EndDisabled();
            const auto& player = modelRenderer.GetAnimationPlayer();
            ImGui::Text("現在: %s", player.ClipName().c_str());
            ImGui::Text("時間: %.3f / %.3f 秒", player.Time(), player.Duration());
            if (player.Transitioning()) {
                ImGui::Text("遷移: %s → %s", player.SourceName().c_str(),
                            player.ClipName().c_str());
                ImGui::Text("ブレンド: %.3f / %.3f 秒", player.BlendElapsed(),
                            player.BlendSeconds());
                ImGui::ProgressBar(player.BlendWeight());
            }
            ImGui::Text("再生要求ID: %llu", static_cast<unsigned long long>(player.RequestId()));
            if (!modelRenderer.GetAnimationError().empty())
                ImGui::TextWrapped("%s", modelRenderer.GetAnimationError().c_str());
        }
    }
    if (ImGui::Button("モデルを選択...###SelectModel")) {
        const std::string path = OpenAssetFileDialog(AssetType::Model);
        if (!path.empty() && assetManager_ != nullptr) {
            std::string error;
            const AssetGuid guid = assetManager_->ImportModel(path, &error);
            const bool skySphere = modelRenderer.GetModel() != nullptr &&
                modelRenderer.GetModel()->IsSkySphere();
            std::shared_ptr<Model> model = guid.empty()
                ? nullptr
                : assetManager_->LoadModel(guid, skySphere, &error);
            if (model != nullptr) {
                modelRenderer.SetModel(std::move(model), guid);
                lastMessage_ = "モデルアセットを変更しました。";
            } else {
                lastMessage_ = error;
            }
        }
    }

    DrawAssetDropTarget(modelRenderer,EditorAssetActions::Target::Model);

    const std::string fallbackPath = assetManager_ != nullptr
        ? assetManager_->GetAssetPath(
            modelRenderer.GetFallbackTextureGuid())
        : std::string{};
    ImGui::TextWrapped(
        "代替テクスチャGUID: %s",
        modelRenderer.GetFallbackTextureGuid().c_str());
    ImGui::TextWrapped("代替テクスチャ: %s", fallbackPath.c_str());
    if (ImGui::Button("代替テクスチャを選択...###SelectFallbackTexture")) {
        const std::string path = OpenAssetFileDialog(AssetType::Texture);
        if (!path.empty() && assetManager_ != nullptr) {
            std::string error;
            const AssetGuid guid = assetManager_->ImportTexture(path, &error);
            const int handle = guid.empty()
                ? -1 : assetManager_->LoadTexture(guid, &error);
            if (handle >= 0) {
                modelRenderer.SetFallbackTextureAsset(handle, guid);
                lastMessage_ = "代替テクスチャアセットを変更しました。";
            } else {
                lastMessage_ = error;
            }
        }
    }

    DrawAssetDropTarget(modelRenderer,EditorAssetActions::Target::FallbackTexture);
    if (Model* model = modelRenderer.GetModel()) {
        ImGui::SeparatorText("マテリアルテクスチャ");
        ImGui::TextWrapped(
            "インポートした各マテリアルのベースカラーテクスチャを上書きできます。");
        for (uint32_t materialIndex = 0;
            materialIndex < model->GetMaterialCount();
            ++materialIndex) {
            if (!model->IsMaterialUsed(materialIndex)) {
                continue;
            }

            const ModelMaterial* material = model->GetMaterial(materialIndex);
            if (material == nullptr) {
                continue;
            }

            ImGui::PushID(static_cast<int>(materialIndex));
            const std::string& overrideGuid =
                modelRenderer.GetMaterialTextureGuid(materialIndex);
            const std::string overridePath =
                assetManager_ != nullptr && !overrideGuid.empty()
                ? assetManager_->GetAssetPath(overrideGuid)
                : std::string{};

            ImGui::Text("スロット %u: %s", materialIndex, material->name.c_str());

            DrawAssetDropTarget(modelRenderer, EditorAssetActions::Target::MaterialAsset,
                                materialIndex);
            std::shared_ptr<Material> shaderMaterial =
                modelRenderer.GetShaderMaterial(materialIndex);
            const char* currentShader = shaderMaterial != nullptr
                ? shaderMaterial->GetShaderName().c_str()
                : "（標準エンジンマテリアル）";
            if (ImGui::BeginCombo("シェーダー###Shader", currentShader)) {
                if (ImGui::Selectable(
                        "（標準エンジンマテリアル）",
                        shaderMaterial == nullptr)) {
                    modelRenderer.ClearShaderMaterial(materialIndex);
                    shaderMaterial.reset();
                    lastMessage_ = "標準マテリアルに戻しました。";
                }
                if (graphics_ != nullptr &&
                    graphics_->GetShaderManager() != nullptr) {
                    for (const std::string& shaderName :
                        graphics_->GetShaderManager()->GetShaderNames()) {
                        const bool selected =
                            shaderMaterial != nullptr &&
                            shaderMaterial->GetShaderName() == shaderName;
                        if (ImGui::Selectable(
                                shaderName.c_str(), selected)) {
                            shaderMaterial =
                                graphics_->CreateMaterial(shaderName);
                            modelRenderer.SetShaderMaterial(
                                materialIndex, shaderMaterial);
                            lastMessage_ =
                                "マテリアルシェーダーを変更しました: " + shaderName;
                        }
                    }
                }
                ImGui::EndCombo();
            }

            if (shaderMaterial != nullptr) {
                ImGui::Indent();
                if (isPlaying_)
                    ImGui::TextDisabled("実行時の値（読み取り専用）");
                ImGui::BeginDisabled(isPlaying_);
                if (!shaderMaterial->AssetGuid().empty()) {
                    const auto path = assetManager_
                                          ? assetManager_->GetAssetPath(shaderMaterial->AssetGuid())
                                          : std::string{};
                    ImGui::TextWrapped("材質: %s", path.empty()
                                                       ? shaderMaterial->AssetGuid().c_str()
                                                       : path.c_str());
                    if (ImGui::Button("材質アセットを開く"))
                        materialAssets_.Open(shaderMaterial->AssetGuid(), lastMessage_);
                    if (ImGui::Button("個別設定を共有材質へ取り込む..."))
                        materialAssets_.ImportOverrides(*shaderMaterial, lastMessage_);
                }
                if (ImGui::Button("現在の見た目を別の材質として保存")) {
                    const auto path = EditorMaterialAssets::SaveDialog();
                    if (!path.empty())
                        materialAssets_.SaveAppearance(*shaderMaterial, path, lastMessage_);
                }
                ImGui::EndDisabled();
                for (const auto& issue : shaderMaterial->Unapplied())
                    ImGui::TextWrapped("未適用: %s", issue.c_str());
                const auto definitions = shaderMaterial->GetParameterDefinitions();
                const auto visible = [&](const ShaderParameterPresentation& ui) {
                    if (!ui.exposed)
                        return false;
                    if (ui.conditionId.empty())
                        return true;
                    for (const auto& p : definitions)
                        if ((p.id.empty() ? p.name : p.id) == ui.conditionId) {
                            const auto* v = shaderMaterial->GetParameter(p.name);
                            if (!v)
                                return false;
                            const bool enabled = p.type == ShaderParameterType::Bool ||
                                                         p.type == ShaderParameterType::Int
                                                     ? v->integer != 0
                                                     : v->floats[0] != 0;
                            return enabled == ui.showWhen;
                        }
                    return false;
                };
                std::string category;
                for (const ShaderParameterDefinition& parameter : definitions) {
                    if (!visible(parameter.ui))
                        continue;
                    if (parameter.ui.category != category) {
                        category = parameter.ui.category;
                        if (!category.empty()) {
                            ImGui::Separator();
                            ImGui::TextUnformatted(category.c_str());
                        }
                    }

                    const ShaderParameterValue* currentValue =
                        shaderMaterial->GetParameter(parameter.name);
                    if (currentValue == nullptr) {
                        continue;
                    }
                    const auto label = !parameter.ui.displayName.empty() ? parameter.ui.displayName
                                       : parameter.displayName.empty()   ? parameter.name
                                                                         : parameter.displayName;
                    ImGui::PushID((parameter.id.empty() ? parameter.name : parameter.id).c_str());
                    std::array<float, 4> values = currentValue->floats;
                    const auto& ui = parameter.ui;
                    if (!shaderMaterial->AssetGuid().empty()) {
                        const auto id = parameter.id.empty() ? parameter.name : parameter.id;
                        ImGui::TextDisabled(
                            shaderMaterial->LocalOverrides().parameters.contains(id) ? "● 個別設定"
                            : shaderMaterial->InheritedOverrides().parameters.contains(id)
                                ? "Prefabを継承"
                                : "材質を継承");
                    }
                    ImGui::BeginDisabled(isPlaying_);
                    const bool range = ui.range && ui.minimum <= ui.maximum;
                    const auto flags = range ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
                    const auto minimum = range ? ui.minimum : 0, maximum = range ? ui.maximum : 0;
                    using Control = ShaderParameterPresentation::Control;
                    if (parameter.type == ShaderParameterType::Float) {
                        bool changed = false;
                        if (ui.control == Control::Toggle) {
                            bool v = values[0] != 0;
                            changed = ImGui::Checkbox(label.c_str(), &v);
                            if (changed)
                                values[0] = v ? 1.f : 0.f;
                        } else if (range && (ui.control == Control::Slider ||
                                             ui.control == Control::Automatic))
                            changed = ImGui::SliderFloat(label.c_str(), values.data(), minimum,
                                                         maximum, "%.3f", flags);
                        else
                            changed = ImGui::DragFloat(label.c_str(), values.data(), ui.step,
                                                       minimum, maximum, "%.3f", flags);
                        if (changed)
                            shaderMaterial->SetFloat(parameter.name, values[0]);
                    } else if (parameter.type == ShaderParameterType::Float2) {
                        if (ImGui::DragFloat2(label.c_str(), values.data(), ui.step, minimum,
                                              maximum, "%.3f", flags))
                            shaderMaterial->SetFloat2(parameter.name, values[0], values[1]);
                    } else if (parameter.type == ShaderParameterType::Float3) {
                        if (ImGui::DragFloat3(label.c_str(), values.data(), ui.step, minimum,
                                              maximum, "%.3f", flags))
                            shaderMaterial->SetFloat3(parameter.name, values[0], values[1],
                                                      values[2]);
                    } else if (parameter.type == ShaderParameterType::Float4) {
                        if (parameter.color
                                ? ImGui::ColorEdit4(label.c_str(), values.data())
                                : ImGui::DragFloat4(label.c_str(), values.data(), ui.step, minimum,
                                                    maximum, "%.3f", flags))
                            shaderMaterial->SetFloat4(parameter.name, values[0], values[1],
                                                      values[2], values[3]);
                    } else if (parameter.type == ShaderParameterType::Int) {
                        int value = currentValue->integer;
                        if (ImGui::InputInt(label.c_str(), &value)) {
                            shaderMaterial->SetInt(
                                parameter.name, value);
                        }
                    } else if (parameter.type == ShaderParameterType::Bool) {
                        bool value = currentValue->integer != 0;
                        if (ImGui::Checkbox(label.c_str(), &value)) {
                            shaderMaterial->SetBool(
                                parameter.name, value);
                        }
                    }
                    if (ImGui::IsItemHovered() && !ui.description.empty())
                        ImGui::SetTooltip("%s", ui.description.c_str());
                    if (ImGui::SmallButton("材質の既定値へ戻す")) {
                        if (!shaderMaterial->AssetGuid().empty()) {
                            const auto id = parameter.id.empty() ? parameter.name : parameter.id;
                            shaderMaterial->ResetParameter(id);
                            if (auto* object = modelRenderer.GetOwner())
                                EditorMaterialAssets::ForgetPrefabOverride(
                                    *object, modelRenderer.GetPrefabComponentId(), materialIndex,
                                    "parameters", id);
                        } else {
                            const auto& v = parameter.defaultValue;
                            switch (parameter.type) {
                            case ShaderParameterType::Float:
                                shaderMaterial->SetFloat(parameter.name, v.floats[0]);
                                break;
                            case ShaderParameterType::Float2:
                                shaderMaterial->SetFloat2(parameter.name, v.floats[0], v.floats[1]);
                                break;
                            case ShaderParameterType::Float3:
                                shaderMaterial->SetFloat3(parameter.name, v.floats[0], v.floats[1],
                                                          v.floats[2]);
                                break;
                            case ShaderParameterType::Float4:
                                shaderMaterial->SetFloat4(parameter.name, v.floats[0], v.floats[1],
                                                          v.floats[2], v.floats[3]);
                                break;
                            case ShaderParameterType::Int:
                                shaderMaterial->SetInt(parameter.name, v.integer);
                                break;
                            case ShaderParameterType::Bool:
                                shaderMaterial->SetBool(parameter.name, v.integer != 0);
                                break;
                            }
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                for (const auto& texture : shaderMaterial->TextureDefinitions()) {
                    if (!visible(texture.ui))
                        continue;
                    if (texture.ui.category != category) {
                        category = texture.ui.category;
                        if (!category.empty()) {
                            ImGui::Separator();
                            ImGui::TextUnformatted(category.c_str());
                        }
                    }

                    ImGui::PushID(texture.id.c_str());
                    ImGui::BeginDisabled(isPlaying_);
                    if (!shaderMaterial->AssetGuid().empty())
                        ImGui::TextDisabled(
                            shaderMaterial->LocalOverrides().textures.contains(texture.id)
                                ? "● 個別設定"
                            : shaderMaterial->InheritedOverrides().textures.contains(texture.id)
                                ? "Prefabを継承"
                                : "材質を継承");
                    auto guid = texture.guid;
                    bool srgb = texture.srgb;
                    if (auto it = shaderMaterial->TextureOverrides().find(texture.id);
                        it != shaderMaterial->TextureOverrides().end()) {
                        guid = it->second.guid;
                        srgb = it->second.srgb;
                    }
                    const auto path =
                        assetManager_ ? assetManager_->GetAssetPath(guid) : std::string{};
                    ImGui::Button(
                        ((texture.ui.displayName.empty() ? texture.name : texture.ui.displayName) +
                         ": " + (path.empty() ? "画像をドロップ" : path))
                            .c_str());
                    if (ImGui::IsItemHovered() && !texture.ui.description.empty())
                        ImGui::SetTooltip("%s", texture.ui.description.c_str());
                    if (ImGui::BeginDragDropTarget()) {
                        if (const auto* payload = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
                            if (payload->DataSize > 0 && payload->DataSize <= 128) {
                                const auto* data = static_cast<const char*>(payload->Data);
                                const std::string dropped(
                                    data, strnlen_s(data, static_cast<size_t>(payload->DataSize)));
                                const auto* asset =
                                    assetManager_ ? assetManager_->FindAsset(dropped) : nullptr;
                                if (asset && asset->type == AssetType::Texture)
                                    shaderMaterial->SetTexture(texture.id, dropped, srgb);
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }
                    if (ImGui::Checkbox("sRGB", &srgb))
                        shaderMaterial->SetTexture(texture.id, guid, srgb);
                    ImGui::SameLine();
                    if (ImGui::SmallButton("既定値へ戻す")) {
                        shaderMaterial->ResetTexture(texture.id);
                        if (auto* object = modelRenderer.GetOwner())
                            EditorMaterialAssets::ForgetPrefabOverride(
                                *object, modelRenderer.GetPrefabComponentId(), materialIndex,
                                "textures", texture.id);
                    }
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                ImGui::Text("描画順: %d", modelRenderer.GetRenderOrder());
                if (!shaderMaterial->LastError().empty())
                    ImGui::TextWrapped("%s", shaderMaterial->LastError().c_str());
                if (shaderMaterial->Metadata().alphaClip &&
                    !shaderMaterial->Metadata().vertexDeformed)
                    ImGui::TextWrapped("切り抜き材質は現在のDXR反射の対象外です。");
                if (shaderMaterial->Metadata().vertexDeformed)
                    ImGui::TextWrapped("頂点変形: 影に対応 / DXR静的反射の対象外");
                ImGui::Unindent();
            }
            ImGui::TextWrapped(
                "ベースカラーテクスチャ: %s",
                material->texturePath.empty()
                ? "(none - fallback is used)"
                : material->texturePath.c_str());
            ImGui::TextWrapped(
                "上書き: %s",
                overridePath.empty()
                ? "(Use MTL Texture)"
                : overridePath.c_str());

            if (ImGui::Button("テクスチャを選択...###SelectMaterialTexture")) {
                const std::string path =
                    OpenAssetFileDialog(AssetType::Texture);
                if (!path.empty() && assetManager_ != nullptr) {
                    std::string error;
                    const AssetGuid guid =
                        assetManager_->ImportTexture(path, &error);
                    const int handle = guid.empty()
                        ? -1 : assetManager_->LoadTexture(guid, &error);
                    if (handle >= 0) {
                        modelRenderer.SetMaterialTextureAsset(
                            materialIndex, handle, guid);
                        lastMessage_ = "マテリアルテクスチャを変更しました。";
                    } else {
                        lastMessage_ = error;
                    }
                }
            }
            DrawAssetDropTarget(modelRenderer,EditorAssetActions::Target::MaterialTexture,materialIndex);
            ImGui::SameLine();
            ImGui::BeginDisabled(overrideGuid.empty());
            if (ImGui::Button("MTLテクスチャを使用###UseMtlTexture")) {
                modelRenderer.ClearMaterialTextureAsset(materialIndex);
                lastMessage_ = "マテリアルテクスチャの上書きを解除しました。";
            }
            ImGui::EndDisabled();

            const std::string& normalOverrideGuid =
                modelRenderer.GetMaterialNormalTextureGuid(materialIndex);
            const std::string normalOverridePath =
                assetManager_ != nullptr && !normalOverrideGuid.empty()
                ? assetManager_->GetAssetPath(normalOverrideGuid)
                : std::string{};
            ImGui::TextWrapped(
                "法線マップ: %s",
                material->normalTexturePath.empty()
                ? "(none)"
                : material->normalTexturePath.c_str());
            ImGui::TextWrapped(
                "法線マップ上書き: %s",
                normalOverridePath.empty()
                ? "(Use MTL Normal Map)"
                : normalOverridePath.c_str());
            if (ImGui::Button("法線マップを選択...###SelectNormalMap")) {
                const std::string path =
                    OpenAssetFileDialog(AssetType::Texture);
                if (!path.empty() && assetManager_ != nullptr) {
                    std::string error;
                    const AssetGuid guid =
                        assetManager_->ImportTexture(path, &error);
                    const int handle = guid.empty()
                        ? -1
                        : assetManager_->LoadLinearTexture(guid, &error);
                    if (handle >= 0) {
                        modelRenderer.SetMaterialNormalTextureAsset(
                            materialIndex, handle, guid);
                        lastMessage_ = "マテリアルの法線マップを変更しました。";
                    } else {
                        lastMessage_ = error;
                    }
                }
            }
            DrawAssetDropTarget(modelRenderer,EditorAssetActions::Target::NormalTexture,materialIndex);
            ImGui::SameLine();
            ImGui::BeginDisabled(normalOverrideGuid.empty());
            if (ImGui::Button("MTL法線マップを使用###UseMtlNormalMap")) {
                modelRenderer.ClearMaterialNormalTextureAsset(
                    materialIndex);
                lastMessage_ = "法線マップの上書きを解除しました。";
            }
            ImGui::EndDisabled();

            ImGui::Text(
                "PBR: メタリック %.3f／ラフネス %.3f",
                material->metallic,
                material->roughness);
            ImGui::TextWrapped(
                "メタリック・ラフネスマップ: %s",
                material->metallicRoughnessTexturePath.empty()
                ? "(none)"
                : material->metallicRoughnessTexturePath.c_str());
            bool overridePbr =
                modelRenderer.IsMaterialPbrOverridden(materialIndex);
            if (ImGui::Checkbox(
                    "メタリック／ラフネスを上書き###OverridePbr", &overridePbr)) {
                modelRenderer.SetMaterialPbrOverridden(
                    materialIndex, overridePbr);
                lastMessage_ = overridePbr
                    ? "マテリアルPBRの上書きを有効にしました。"
                    : "マテリアルPBR値をMTLの標準値へ戻しました。";
            }
            if (overridePbr) {
                float metallic =
                    modelRenderer.GetMaterialMetallic(materialIndex);
                if (ImGui::SliderFloat(
                        "メタリック###Metallic", &metallic, 0.0f, 1.0f)) {
                    modelRenderer.SetMaterialMetallic(
                        materialIndex, metallic);
                }
                float roughness =
                    modelRenderer.GetMaterialRoughness(materialIndex);
                if (ImGui::SliderFloat(
                        "ラフネス###Roughness", &roughness, 0.04f, 1.0f)) {
                    modelRenderer.SetMaterialRoughness(
                        materialIndex, roughness);
                }
            }

            // OFFでは上部のModel Renderer共通UVを使い、
            // ONにしたSlotだけ独立したScale／Rotation／Positionを表示する。
            bool overrideUV =
                modelRenderer.IsMaterialUVTransformOverridden(
                    materialIndex);
            if (ImGui::Checkbox("UVトランスフォームを上書き###OverrideUVTransform", &overrideUV)) {
                modelRenderer.SetMaterialUVTransformOverridden(
                    materialIndex, overrideUV);
                lastMessage_ = overrideUV
                    ? "マテリアルUVトランスフォームの上書きを有効にしました。"
                    : "モデルレンダラーのUVトランスフォームを使用します。";
            }
            if (overrideUV) {
                DrawUVTransform(
                    modelRenderer.GetMaterialUVTransform(materialIndex));
            } else {
                ImGui::TextDisabled(
                    "上のモデルレンダラーUVトランスフォームを使用します。");
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }
}
#endif
