#include "Editor.h"
#include "Scene.h"
#include "UIElementComponent.h"
#include "AssetManager.h"
#include "Graphics.h"
#include "VisualScriptComponent.h"
#include "EditorInspectorUtilities.h"
#include <algorithm>
#include <array>
#include <filesystem>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
void Editor::RecordUIEdit(UIElementComponent& ui, const UIElementComponent::State& before,
                          bool changed) {
    auto* owner = ui.GetOwner();
    auto* scene = owner != nullptr ? owner->GetScene() : nullptr;
    if (scene == nullptr || isPlaying_) {
        return;
    }
    if (uiBeforeSnapshot_.empty() && (ImGui::IsItemActivated() || changed)) {
        const auto after = ui.CaptureState();
        ui.RestoreState(before);
        CaptureSceneSnapshot(*scene, uiBeforeSnapshot_);
        ui.RestoreState(after);
        uiEditingObjectId_ = owner->GetId();
        uiSelectionBefore_ = selectedGameObjectId_;
    }
    if (!uiBeforeSnapshot_.empty() &&
        (ImGui::IsItemDeactivatedAfterEdit() || (!ImGui::IsAnyItemActive() && changed))) {
        CommitUIHistory(*scene);
    }
}
void Editor::CommitUIHistory(Scene& scene) {
    if (uiBeforeSnapshot_.empty()) {
        return;
    }
    CommitHistory(scene, "ゲームUIを変更", std::move(uiBeforeSnapshot_), uiSelectionBefore_);
    uiBeforeSnapshot_.clear();
    uiEditingObjectId_ = 0;
}
void Editor::DrawUIInspector(UIElementComponent& ui) {
    auto* owner = ui.GetOwner();
    auto* scene = owner ? owner->GetScene() : nullptr;
    ImGui::BeginDisabled(isPlaying_ || (scene && scene->HasPendingDebugFrame()));
    const auto before = ui.CaptureState();
    const auto record = [&](bool changed) { RecordUIEdit(ui, before, changed); };
    const char* kinds[] = {"Text", "Button", "Gauge", "Panel", "ScrollView", "Image"};
    int kind = static_cast<int>(ui.kind);
    const bool changedKind = ImGui::Combo("UI種類###Kind", &kind, kinds, 6);
    if (changedKind) {
        ui.kind = static_cast<UIElementComponent::Kind>(kind);
    }
    record(changedKind);
    ImGui::TextDisabled("位置とサイズはCanvas上の矩形です。アンカー変更時も配置を保ちます。");
    auto resolved = UILayout::Resolve(ui);
    Vector3 position{resolved.x, resolved.y, 0}, size{resolved.w, resolved.h, 0};
    const bool moved = ImGui::DragFloat2("位置###UIPosition", &position.x, 1);
    if (moved) {
        resolved.x = position.x;
        resolved.y = position.y;
        UILayout::SetRect(ui, resolved);
    }
    record(moved);
    const bool resized = ImGui::DragFloat2("サイズ###UISize", &size.x, 1, 1, 10000);
    if (resized) {
        resolved.w = size.x;
        resolved.h = size.y;
        UILayout::SetRect(ui, resolved);
    }
    record(resized);
    const char* anchors[] = {"左上", "上中央", "右上", "左中央",   "中央",     "右中央",
                             "左下", "下中央", "右下", "横に伸縮", "縦に伸縮", "四辺へ伸縮"};
    if (ImGui::BeginCombo("アンカー###UIAnchor", "プリセットを選択")) {
        for (int i = 0; i < 12; ++i)
            if (ImGui::Selectable(anchors[i])) {
                const auto rect = UILayout::Resolve(ui);
                ui.anchorMin = ui.anchorMax = ui.pivot = {};
                if (i < 9)
                    ui.anchorMin = ui.anchorMax = ui.pivot = {static_cast<float>(i % 3) * .5f,
                                                              static_cast<float>(i / 3) * .5f, 0};
                else {
                    ui.anchorMax = {i == 10 ? 0.f : 1.f, i == 9 ? 0.f : 1.f, 0};
                }
                UILayout::SetRect(ui, rect);
                record(true);
            }
        ImGui::EndCombo();
    }
    const auto layoutEdit = [&](const char* label, Vector3& value) {
        const auto rect = UILayout::Resolve(ui);
        const bool changed =
            ImGui::DragFloat2(label, &value.x, .01f, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        if (changed) {
            ui.anchorMax.x = (std::max)(ui.anchorMax.x, ui.anchorMin.x);
            ui.anchorMax.y = (std::max)(ui.anchorMax.y, ui.anchorMin.y);
            UILayout::SetRect(ui, rect);
        }
        record(changed);
    };
    layoutEdit("アンカー最小###UIAnchorMin", ui.anchorMin);
    layoutEdit("アンカー最大###UIAnchorMax", ui.anchorMax);
    layoutEdit("ピボット###UIPivot", ui.pivot);
    record(ImGui::Checkbox("表示###UIVisible", &ui.visible));
    const bool hierarchyOrder = ui.GetOwner() && ui.GetOwner()->GetScene() &&
                                ui.GetOwner()->GetScene()->UsesHierarchyDrawOrder();
    ImGui::BeginDisabled(hierarchyOrder);
    const bool changedOrder = ImGui::InputInt("描画順###UIOrder", &ui.order);
    ImGui::EndDisabled();
    if (hierarchyOrder)
        ImGui::TextDisabled("描画順はヒエラルキーで管理（上ほど手前）");
    ui.order = std::clamp(ui.order, -10000, 10000);
    record(changedOrder);
    if (ui.kind != UIElementComponent::Kind::Text) {
        record(ImGui::ColorEdit4("背景色###UIColor", &ui.color.x));
    }
    if (ui.kind == UIElementComponent::Kind::ScrollView) {
        record(ImGui::DragFloat("中身の高さ###UIContentHeight", &ui.contentHeight, 1, 0, 100000));
        ImGui::TextDisabled("0で子の配置から自動計算します。子はこの枠で切り取られます。");
    }
    record(ImGui::ColorEdit4("文字 / ゲージ色###UITextColor", &ui.textColor.x));
    if (ui.kind == UIElementComponent::Kind::Text || ui.kind == UIElementComponent::Kind::Button) {
        auto& style = ui.textAppearance;
        std::array<char, 8193> text{};
        std::copy_n(ui.text.data(), (std::min)(ui.text.size(), text.size() - 1), text.data());
        const bool changedText =
            ImGui::InputTextMultiline("文字###UIText", text.data(), text.size(), ImVec2(-1, 70));
        if (changedText) {
            ui.text = text.data();
        }
        record(changedText);
        record(ImGui::DragFloat("文字サイズ###UIFont", &ui.fontSize, .5f, 8, 128));
        std::string fontLabel =
            style.fontGuid.empty() ? "既定フォント（メイリオ）" : style.fontGuid;
        if (assetManager_ != nullptr && !style.fontGuid.empty()) {
            const auto path = assetManager_->GetAssetPath(style.fontGuid);
            if (!path.empty()) {
                const auto utf8 =
                    std::filesystem::path(
                        std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()))
                        .stem()
                        .u8string();
                fontLabel.assign(reinterpret_cast<const char*>(utf8.data()), utf8.size());
            }
        }
        bool changedFont = false;
        if (ImGui::BeginCombo("フォント###UIFontAsset", fontLabel.c_str())) {
            if (ImGui::Selectable("既定フォント（メイリオ）", style.fontGuid.empty())) {
                style.fontGuid.clear();
                changedFont = true;
            }
            if (assetManager_ != nullptr) {
                for (const auto& asset : assetManager_->GetAssets(AssetType::Font)) {
                    if (ImGui::Selectable((asset.filePath + "##" + asset.guid).c_str(),
                                          style.fontGuid == asset.guid)) {
                        style.fontGuid = asset.guid;
                        changedFont = true;
                    }
                }
            }
            ImGui::EndCombo();
        }
        record(changedFont);
        if (ImGui::Button("フォントを登録...###ImportUIFont")) {
            const auto path = EditorInspectorUtilities::OpenAssetFileDialog(AssetType::Font);
            if (!path.empty() && assetManager_ != nullptr) {
                std::string error;
                const auto guid = assetManager_->ImportFont(path, &error);
                if (guid.empty()) {
                    lastMessage_ = error;
                } else {
                    style.fontGuid = guid;
                    record(true);
                }
            }
        }
        DrawAssetDropTarget(ui,EditorAssetActions::Target::Font);
        ImGui::TextDisabled("Resources内の.ttf / .otfを登録できます。");
        const char* weights[] = {"Thin (100)", "Extra Light (200)", "Light (300)",
                                 "標準 (400)", "Medium (500)",      "Semi Bold (600)",
                                 "太字 (700)", "Extra Bold (800)",  "Black (900)"};
        int weight = std::clamp(style.fontWeight / 100 - 1, 0, 8);
        const bool changedWeight = ImGui::Combo("書体の太さ###UIFontWeight", &weight, weights, 9);
        if (changedWeight) {
            style.fontWeight = (weight + 1) * 100;
        }
        record(changedWeight);
        record(ImGui::Checkbox("斜体###UIFontItalic", &style.italic));
        ImGui::SeparatorText("縁取り");
        record(ImGui::Checkbox("縁取りを表示###UIOutlineEnabled", &style.outlineEnabled));
        ImGui::BeginDisabled(!style.outlineEnabled);
        record(ImGui::ColorEdit4("縁取り色###UIOutlineColor", &style.outlineColor.x));
        record(ImGui::DragFloat("縁取りの太さ###UIOutlineWidth", &style.outlineWidth, .1f, 0, 12));
        ImGui::EndDisabled();
        ImGui::SeparatorText("シャドウ");
        record(ImGui::Checkbox("影を表示###UIShadowEnabled", &style.shadowEnabled));
        ImGui::BeginDisabled(!style.shadowEnabled);
        record(ImGui::ColorEdit4("影の色###UIShadowColor", &style.shadowColor.x));
        float offset[2] = {style.shadowOffsetX, style.shadowOffsetY};
        const bool changedOffset =
            ImGui::DragFloat2("影の位置###UIShadowOffset", offset, .1f, -32, 32);
        if (changedOffset) {
            style.shadowOffsetX = offset[0];
            style.shadowOffsetY = offset[1];
        }
        record(changedOffset);
        record(
            ImGui::DragFloat("影のぼかし###UIShadowSoftness", &style.shadowSoftness, .1f, 0, 12));
        ImGui::EndDisabled();
        ImGui::TextDisabled("小さい文字の縁・ぼかし幅は文字サイズの30%を上限に描画します。");
        if (graphics_ != nullptr && !graphics_->GetUIError().empty()) {
            ImGui::TextWrapped("%s", graphics_->GetUIError().c_str());
        }
    }
    if (ui.kind == UIElementComponent::Kind::Button) {
        record(ImGui::Checkbox("クリック可能###UIInteractable", &ui.interactable));
        std::array<char, 129> name{};
        std::copy_n(ui.clickEvent.data(), (std::min)(ui.clickEvent.size(), name.size() - 1),
                    name.data());
        const bool changed =
            ImGui::InputText("イベント名###UIClickEvent", name.data(), name.size());
        if (changed) {
            ui.clickEvent = name.data();
        }
        record(changed);
        ImGui::TextWrapped("同じGameObjectのVisual Scriptでボタンクリックを受信します。");
    }
    if (owner) {
        if (auto* script = owner->GetComponent<VisualScriptComponent>()) {
            (void)script;
            if (ImGui::Button("Visual Scriptを開く###OpenUIScript")) {
                scriptAssets_.Close();
                focusScriptAssetRequested_ = true;
                focusSceneViewRequested_ = false;
            }
        } else if (ui.kind == UIElementComponent::Kind::Button && !isPlaying_ &&
                   ImGui::Button("クリック処理を追加###AddUIClickScript")) {
            std::string snapshot;
            if (scene && CaptureSceneSnapshot(*scene, snapshot)) {
                auto* addedScript = owner->AddComponent<VisualScriptComponent>(inputManager_);
                addedScript->GetGraph().Clear();
                auto& event =
                    addedScript->GetGraph().AddNode(VisualScriptNodeType::EventButtonClick, 64, 64);
                event.stringValue = ui.clickEvent;
                CommitHistory(*scene, "UIのクリック処理を追加", std::move(snapshot),
                              selectedGameObjectId_);
                scriptAssets_.Close();
                focusScriptAssetRequested_ = true;
                focusSceneViewRequested_ = false;
            }
        }
    }
    if (ui.kind == UIElementComponent::Kind::Gauge) {
        record(ImGui::DragFloat("値###UIGaugeValue", &ui.value, 1));
        record(ImGui::DragFloat("最大値###UIGaugeMax", &ui.maximum, 1, .001f, 1000000));
    }
    DrawUIStyleInspector(ui, record);
    ImGui::EndDisabled();
}

void Editor::DrawGameSettings(Scene& scene) {
    if (!ImGui::Begin("ゲーム設定###Game Settings")) {
        ImGui::End();
        return;
    }
    auto session = scene.GetGameSession();
    if (!session) {
        ImGui::End();
        return;
    }
    if (compositionEnabled_ && ImGui::CollapsingHeader("ゲームの情報（配布用）###GameInfo")) {
        ImGui::BeginDisabled(isPlaying_);
        GameInfo info = gameProject_.GetState().info;
        bool changed = false;
        const auto text = [&changed](const char* label, std::string& value) {
            std::array<char, 260> buffer{};
            std::copy_n(value.data(), (std::min)(value.size(), buffer.size() - 1), buffer.data());
            if (ImGui::InputText(label, buffer.data(), buffer.size())) {
                value = buffer.data();
                changed = true;
            }
        };
        text("ゲーム名###GameName", info.name);
        text("会社・サークル名###GameCompany", info.company);
        text("アイコン (.ico)###GameIcon", info.iconPath);
        changed |= ImGui::InputInt("ウィンドウの幅###GameWidth", &info.windowWidth);
        changed |= ImGui::InputInt("ウィンドウの高さ###GameHeight", &info.windowHeight);
        changed |= ImGui::Checkbox("全画面で起動###GameFullscreen", &info.startFullscreen);
        ImGui::TextDisabled("Release版のタイトルと、セーブ・設定の保存先に使います。");
        std::string infoError;
        if (changed && !gameProject_.SetInfo(info, infoError))
            lastMessage_ = infoError;
        ImGui::EndDisabled();
        ImGui::Separator();
    }
    ImGui::TextWrapped("共有変数はシーン変更で保持されます。初期値はEditで設定し、プロジェクト初期"
                       "値を保存してください。");
    ImGui::BeginDisabled(isPlaying_);
    if (ImGui::Button("プロジェクト初期値を保存")) {
        if (session->SaveFile("Resources/ProjectGlobals.cfg", lastMessage_)) {
            lastMessage_ = "共有変数の初期値を保存しました。";
        }
    }
    if (ImGui::Button("初期値を再読み込み")) {
        auto loaded = std::make_shared<GameSession>();
        loaded->SetSaveDirectory(session->GetSaveDirectory());
        loaded->GetLocalization() = session->GetLocalization();
        if (loaded->LoadFile("Resources/ProjectGlobals.cfg", lastMessage_)) {
            scene.SetGameSession(loaded);
            session = loaded;
        }
    }
    ImGui::EndDisabled();
    static std::array<char, 129> newName{};
    static int newType = 0;
    ImGui::InputText("共有変数名###NewGlobal", newName.data(), newName.size());
    const char* types[] = {"float", "bool", "Vector3"};
    ImGui::Combo("型###NewGlobalType", &newType, types, 3);
    if (ImGui::Button("共有変数を追加") && newName[0] != 0) {
        SharedGameValue value;
        value.type = newType == 1   ? SharedGameValue::Type::Boolean
                     : newType == 2 ? SharedGameValue::Type::Vector3
                                    : SharedGameValue::Type::Float;
        if (session->Find(newName.data()) != nullptr) {
            lastMessage_ = "同名の共有変数があります。";
        } else if (session->Set(newName.data(), value, lastMessage_)) {
            newName.fill(0);
        }
    }
    std::string remove;
    auto values = session->GetValues();
    for (auto& [name, value] : values) {
        ImGui::PushID(name.c_str());
        ImGui::TextUnformatted(name.c_str());
        ImGui::SameLine();
        bool changed = false;
        if (value.type == SharedGameValue::Type::Boolean) {
            changed = ImGui::Checkbox("###Value", &value.boolean);
        } else if (value.type == SharedGameValue::Type::Float) {
            changed = ImGui::DragFloat("###Value", &value.number, 0.1f);
        } else {
            changed = ImGui::DragFloat3("###Value", &value.vector.x, 0.1f);
        }
        if (changed) {
            session->Set(name, value, lastMessage_);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("削除")) {
            remove = name;
        }
        ImGui::PopID();
    }
    if (!remove.empty()) {
        session->Remove(remove);
    }
    if (!session->lastError.empty()) {
        ImGui::TextWrapped("実行時エラー: %s", session->lastError.c_str());
    }
    const auto utf8 = session->GetSaveDirectory().generic_u8string();
    const std::string path(reinterpret_cast<const char*>(utf8.data()), utf8.size());
    ImGui::TextWrapped("セーブ先: %s", path.c_str());
    ImGui::End();
}
#else
void Editor::DrawUIInspector(UIElementComponent&) {
}
void Editor::DrawGameSettings(Scene&) {
}
#endif
