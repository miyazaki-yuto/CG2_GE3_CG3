#include "NodeControlTemplates.h"
#include "AssetBrowser.h"
#include "ControllerSettingsUI.h"
#include <algorithm>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
void AssetBrowser::Reveal(const std::string& path) {
    folder_ = AssetPaths::Text(AssetPaths::From(path).parent_path());
    search_.fill(0);
    type_ = -1;
    selected_ = path;
    Refresh();
}
void AssetBrowser::TemplateDialog(bool locked) {
#ifdef USE_IMGUI
    if (templateDialog_) {
        templateWindowOpen_ = true;
        templateDialog_ = false;
        ImGui::SetNextWindowFocus();
    }
    if (!templateWindowOpen_)
        return;
    ImGui::SetNextWindowSize({720, 660}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("操作テンプレートを作成###GameplayTemplate", &templateWindowOpen_)) {
        ImGui::End();
        return;
    }
    ImGui::BeginDisabled(locked);
    ImGui::InputText("名前###GameplayName", templateName_.data(), templateName_.size());
    ImGui::TextWrapped("保存先: %s", folder_.c_str());
    ImGui::BeginChild("TemplateSettings", ImVec2(0, -140), true);
    if (ImGui::BeginTabBar("ControllerOptions")) {
        if (ImGui::BeginTabItem("種類")) {
            const char* types[] = {PlayerControls::Name(PlayerControls::Kind::TopDown2D),
                                   PlayerControls::Name(PlayerControls::Kind::Platformer2D),
                                   PlayerControls::Name(PlayerControls::Kind::Movement3D),
                                   PlayerControls::Name(PlayerControls::Kind::FirstPerson3D)};
            int kind = static_cast<int>(templateOptions_.kind);
            if (ImGui::Combo("種類###GameplayKind", &kind, types, 4)) {
                templateOptions_.kind = static_cast<PlayerControls::Kind>(kind);
                GameplayTemplates::ApplyKindDefaults(templateOptions_);
                const char* names[] = {"Player2D", "Platformer2D", "Player3D", "FirstPerson3D"};
                templateName_.fill(0);
                std::copy_n(names[kind], std::char_traits<char>::length(names[kind]),
                            templateName_.data());
            }
            ImGui::TextWrapped(
                "入力・移動・ジャンプ・ダッシュ・カメラを編集可能なVisual Scriptとして生成します。配置後はノードの接続やInspectorで調整できます。");
            ImGui::TextWrapped(
                "WASD / 左スティックで移動、Space / Aでジャンプ、Shift / L3で走行、Q / Bでダッシュ。入力設定から変更できます。");
            ImGui::TextWrapped(
                "一人称はゲームビューをクリックしてマウス操作を開始し、Escで解放します。固定を外すと右ドラッグで操作します。");
            ImGui::EndTabItem();
        }
        for (const auto* category : {"移動", "ジャンプ", "ダッシュ", "当たり判定"})
            if (ImGui::BeginTabItem(category)) {
                const auto fields=NodeControlTemplates::PublishedFields(*assets_,static_cast<int>(templateOptions_.kind));
                ControllerSettingsUI::Motor(templateOptions_.motor, category,{},false,[&](const char* id){return fields.contains(std::string("Motor.")+id);});
                if (std::string(category) == "当たり判定") {
                    ImGui::Checkbox("カプセル形状###TemplateCapsule",
                                    &templateOptions_.capsuleCollider);
                    ImGui::DragFloat("半径###TemplateCapsuleRadius",
                                     &templateOptions_.capsuleRadius, .01f, .05f, 5, "%.2f",
                                     ImGuiSliderFlags_AlwaysClamp);
                    templateOptions_.capsuleHeight = (std::max)(templateOptions_.capsuleHeight,
                                                                2 * templateOptions_.capsuleRadius);
                    ImGui::DragFloat("全高###TemplateCapsuleHeight",
                                     &templateOptions_.capsuleHeight, .01f,
                                     2 * templateOptions_.capsuleRadius, 10, "%.2f",
                                     ImGuiSliderFlags_AlwaysClamp);
                }
                ImGui::EndTabItem();
            }
        if (ImGui::BeginTabItem("カメラ")) {
            ImGui::Checkbox("追従カメラを含める###GameplayCamera", &templateOptions_.includeCamera);
            ImGui::BeginDisabled(!templateOptions_.includeCamera);
            const auto fields=NodeControlTemplates::PublishedFields(*assets_,static_cast<int>(templateOptions_.kind));
            ControllerSettingsUI::Camera(templateOptions_.camera,{},false,[&](const char* id){return fields.contains(std::string("Camera.")+id);});
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("見た目")) {
            const auto slot = [&](const char* label, std::string& guid, AssetType type) {
                const auto path = assets_->GetAssetPath(guid);
                ImGui::TextWrapped("%s: %s", label, path.empty() ? "標準の見た目" : path.c_str());
                ImGui::PushID(label);
                ImGui::Button("アセットをここへドロップ", ImVec2(-1, 40));
                if (ImGui::BeginDragDropTarget()) {
                    if (const auto* payload = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
                        if (payload->DataSize > 1 && payload->DataSize < 256 &&
                            static_cast<const char*>(payload->Data)[payload->DataSize - 1] ==
                                '\0') {
                            const std::string id(static_cast<const char*>(payload->Data));
                            const auto* asset = assets_->FindAsset(id);
                            if (asset && asset->type == type)
                                guid = id;
                            else
                                message_ = "この欄に対応しない種類です。";
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                if (ImGui::SmallButton("標準へ戻す"))
                    guid.clear();
                ImGui::PopID();
            };
            slot("モデル", templateOptions_.modelGuid, AssetType::Model);
            slot("2D画像／代替画像", templateOptions_.textureGuid, AssetType::Texture);
            ImGui::DragFloat("モデル倍率###ControllerModelScale", &templateOptions_.modelScale,
                             .01f, .01f, 100, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::TextWrapped(
                "見た目はVisualオブジェクトへ配置します。当たり判定の大きさは配置後に調整できます。");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
    ImGui::TextWrapped(
        "Prefabは作成後にドラッグして配置します。テスト用シーンには床とカメラを含め、現在のシーンは保持します。");
    const auto create = [&](bool scene) {
        templateOptions_.name = templateName_.data();
        AssetFileOperations::Plan plan;
        const bool ok =
            scene ? GameplayTemplates::PreviewTestScene(*assets_, folder_, templateOptions_, plan,
                                                        message_)
                  : GameplayTemplates::Preview(*assets_, folder_, templateOptions_, plan, message_);
        if (ok) {
            actions_.push_back(
                {ActionType::FileOperation, {}, plan.rootDestination, std::move(plan)});
            templateWindowOpen_ = false;
        }
    };
    if (ImGui::Button("テスト用シーンを作成###CreateControllerScene"))
        create(true);
    ImGui::SameLine();
    if (ImGui::Button("Prefabを作成###CreateGameplayPrefab"))
        create(false);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("キャンセル###CancelGameplayPrefab"))
        templateWindowOpen_ = false;
    if (!message_.empty())
        ImGui::TextWrapped("%s", message_.c_str());
    ImGui::End();
#else
    (void)locked;
#endif
}
