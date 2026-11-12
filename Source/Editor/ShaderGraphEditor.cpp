#include "EditorMaterialAssets.h"
#include "EditorCommands.h"
#include "EditorTheme.h"
#include "ShaderGraphEditor.h"
#include "Graphics.h"
#include "ShaderGraphCompiler.h"
#include "ShaderManager.h"
#include "AssetManager.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include <commdlg.h>
#pragma comment(lib, "Comdlg32.lib")
namespace {
std::filesystem::path Utf8Path(const std::string &value) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t *>(value.data()), value.size()));
}
constexpr float Width = 224, Height = 164;
std::filesystem::path OpenDialog() {
    std::array<wchar_t, 32768> selected{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFile = selected.data();
    dialog.nMaxFile = static_cast<DWORD>(selected.size());
    dialog.lpstrFilter = L"Shader Graph (*.shadergraph.json)\0*.shadergraph.json\0JSON "
                         L"(*.json)\0*.json\0\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? std::filesystem::path(selected.data())
                                     : std::filesystem::path{};
}
std::filesystem::path FunctionSaveDialog() {
    std::array<wchar_t, 32768> file{};
    OPENFILENAMEW d{};
    d.lStructSize = sizeof(d);
    d.lpstrFile = file.data();
    d.nMaxFile = static_cast<DWORD>(file.size());
    d.lpstrFilter = L"Shader subgraph (*.shadersubgraph.json)\0*.shadersubgraph.json\0";
    d.lpstrDefExt = L"shadersubgraph.json";
    d.lpstrInitialDir = L"Resources/Shaders/Functions";
    d.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
    return GetSaveFileNameW(&d) ? std::filesystem::path(file.data()) : std::filesystem::path{};
}
ImU32 NodeColor(ShaderGraphEditor::NodeType type) {
    using T = ShaderGraphEditor::NodeType;
    if (type == T::CustomHLSL || type == T::Subgraph || type == T::FunctionInput)
        return IM_COL32(79, 65, 89, 255);
    if (type == T::Output)
        return IM_COL32(79, 64, 88, 255);
    if (type == T::Texture || type == T::UV || type == T::Normal || type == T::WorldPosition)
        return IM_COL32(49, 74, 76, 255);
    if (type == T::Color || type == T::Float)
        return IM_COL32(72, 70, 49, 255);
    return IM_COL32(53, 63, 83, 255);
}
std::filesystem::path DefaultPath(const char *name) {
    return std::filesystem::path("Resources/Shaders/Generated") /
           Utf8Path(std::string(name) + ".shadergraph.json");
}
} // namespace
#endif
void ShaderGraphEditor::FocusNode(int id) {
    const auto *n = FindNode(id);
    if (!n)
        return;
    selection_ = {id};
    panX_ = canvasWidth_ * .5f - (n->x + 112) * zoom_;
    panY_ = canvasHeight_ * .5f - (n->y + 82) * zoom_;
}
void ShaderGraphEditor::Draw() {
#ifdef USE_IMGUI
    if (!ImGui::Begin("シェーダーグラフ###Shader Graph")) {
        ImGui::End();
        return;
    }
    if (openLinkRequested_) {
        openLinkRequested_ = false;
        OpenLinkedDocument(linkPath_, linkFocusNode_);
        linkFocusNode_ = 0;
    }
    if (!navigation_.empty()) {
        if (ImGui::Button("呼び出し元へ戻る"))
            BackToDocument();
        ImGui::SameLine();
    }
    const char* modes[]{"かんたん設定", "ノード編集", "コード・描画拡張"};
    for (int i = 0; i < 3; ++i) {
        if (i)
            ImGui::SameLine();
        if (ImGui::Selectable(modes[i], static_cast<int>(mode_) == i, 0,
                              ImVec2(i == 2 ? 150.f : 115.f, 0)))
            SetEditMode(static_cast<EditMode>(i));
    }
    ImGui::Separator();
    if (graphics_ && graphics_->GetShaderManager()) {
        const auto* shaders = graphics_->GetShaderManager();
        if ((!shaders->CodeRegistrationErrors().empty() || !shaders->GetLastError().empty()) &&
            ImGui::CollapsingHeader("シェーダー登録・コンパイルエラー###CodeShaderErrors")) {
            for (const auto& error : shaders->CodeRegistrationErrors())
                ImGui::TextWrapped("%s", error.c_str());
            if (!shaders->GetLastError().empty())
                ImGui::TextWrapped("%s", shaders->GetLastError().c_str());
        }
    }
    if ((mode_ == EditMode::Simple || (mode_ == EditMode::Advanced && advancedTab_ != 0)) &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        if (EditorCommands::Pressed("edit.undo"))
            Undo();
        if (EditorCommands::Pressed("edit.redo"))
            Redo();
        if (EditorCommands::Pressed("file.save"))
            SaveGraph(path_.empty() ? (settings_.domain == Domain::Function
                                           ? std::filesystem::path("Resources/Shaders/Functions") /
                                                 Utf8Path(std::string(graphName_.data()) +
                                                          ".shadersubgraph.json")
                                           : DefaultPath(graphName_.data()))
                                    : path_);
    }
    const auto nameBefore = Capture();
    ImGui::SetNextItemWidth(200);
    ImGui::InputText("グラフ名###Name", graphName_.data(), graphName_.size());
    if (ImGui::IsItemActivated()) {
        editBefore_ = nameBefore;
        editing_ = true;
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
        EndEdit();
    ImGui::SameLine();
    ImGui::TextUnformatted(IsDirty() ? "● 未保存" : "保存済み");
    const auto request = [&](int action) {
        pendingDocumentAction_ = action;
        if (IsDirty())
            ImGui::OpenPopup("未保存の変更###UnsavedShader");
        else {
            if (action == 1)
                ResetGraph();
            else if (action == 3)
                ResetFunctionGraph();
            else
                LoadGraph(pendingOpen_);
            pendingDocumentAction_ = 0;
        }
    };
    if (ImGui::Button("新規"))
        request(1);
    if (mode_ != EditMode::Simple) {
        ImGui::SameLine();
        if (ImGui::Button("新規サブグラフ"))
            request(3);
    }
    ImGui::SameLine();
    if (ImGui::Button("開く...")) {
        pendingOpen_ = OpenDialog();
        if (!pendingOpen_.empty())
            request(2);
    }
    ImGui::SameLine();
    if (ImGui::Button("グラフを保存"))
        SaveGraph(path_.empty()
                      ? (settings_.domain == Domain::Function
                             ? std::filesystem::path("Resources/Shaders/Functions") /
                                   Utf8Path(std::string(graphName_.data()) + ".shadersubgraph.json")
                             : DefaultPath(graphName_.data()))
                      : path_);
    if (mode_ != EditMode::Simple || settings_.domain == Domain::PostProcess) {
        ImGui::SameLine();
        if (ImGui::Button("保存して適用"))
            SaveAndCompile();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "この材質・画面効果を使っている場所の見た目を更新します。モデルへ新しく割り当てる場合は「モデルへ適用」を使います。");
    }
    if (settings_.domain == Domain::Unlit || settings_.domain == Domain::PBR) {
        ImGui::SameLine();
        ImGui::BeginDisabled(materialAssetLocked_);
        if (ImGui::Button("材質を作成")) {
            const auto path =
                EditorMaterialAssets::SaveDialog(std::string(graphName_.data()) + ".material");
            if (!path.empty()) {
                std::string guid;
                if (EditorMaterialAssets::CreateFromGraph(*this, path, guid, status_)) {
                    status_ = "材質を作成しました。アセットブラウザーから割り当てできます。";
                    if (materialCreated_)
                        materialCreated_(guid);
                }
            }
        }
        ImGui::EndDisabled();
    }
    if (mode_ != EditMode::Simple) {
        ImGui::SameLine();
        if (ImGui::Button("コンパイル検証"))
            Compile();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!applyHandler_ || (settings_.domain == Domain::Function ||
                                            settings_.domain == Domain::PostProcess));
    if (ImGui::Button("モデルへ適用"))
        ApplyToSelected();
    ImGui::EndDisabled();
    if (ImGui::BeginPopupModal("未保存の変更###UnsavedShader", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("現在のグラフに未保存の変更があります。");
        bool proceed = false;
        if (ImGui::Button("保存して続行"))
            proceed = SaveGraph(
                path_.empty()
                    ? (settings_.domain == Domain::Function
                           ? std::filesystem::path("Resources/Shaders/Functions") /
                                 Utf8Path(std::string(graphName_.data()) + ".shadersubgraph.json")
                           : DefaultPath(graphName_.data()))
                    : path_);
        ImGui::SameLine();
        if (ImGui::Button("破棄して続行"))
            proceed = true;
        ImGui::SameLine();
        if (ImGui::Button("キャンセル")) {
            pendingDocumentAction_ = 0;
            ImGui::CloseCurrentPopup();
        }
        if (proceed) {
            if (pendingDocumentAction_ == 1)
                ResetGraph();
            else if (pendingDocumentAction_ == 3)
                ResetFunctionGraph();
            else
                LoadGraph(pendingOpen_);
            pendingDocumentAction_ = 0;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (mode_ == EditMode::Simple) {
        if (ImGui::Button("作りたい見た目を選ぶ"))
            showPresets_ = !showPresets_;
        ImGui::SameLine();
        ImGui::BeginDisabled(undo_.empty());
        if (ImGui::Button("元に戻す"))
            Undo();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(redo_.empty());
        if (ImGui::Button("やり直す"))
            Redo();
        ImGui::EndDisabled();
        if (!status_.empty())
            ImGui::TextWrapped("%s", status_.c_str());
        if (showPresets_)
            DrawPresetPicker();
        else {
            const float side = std::clamp(ImGui::GetContentRegionAvail().x * .38f, 220.f, 420.f);
            ImGui::BeginChild("EasyParameters", ImVec2(side, 0), true);
            DrawEasySettings();
            DrawDiagnostics();
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("EasyPreview", ImVec2(0, 0), true);
            DrawPreview();
            ImGui::EndChild();
        }
        ImGui::End();
        return;
    }
    if (ImGui::Button("作例に置き換え..."))
        ImGui::OpenPopup("ShaderExamples");
    if (ImGui::BeginPopup("ShaderExamples")) {
        ImGui::TextDisabled("全体を置き換えます。1回のUndoで戻せます。");
        if (ImGui::MenuItem("画像2枚とノイズで動く水（PBR）"))
            CreateExample(0);
        if (ImGui::MenuItem("頂点の波（通常描画と影）"))
            CreateExample(1);
        if (ImGui::MenuItem("画面の色調（Compute）"))
            CreateExample(2);
        if (ImGui::MenuItem("フレネルのリムライト"))
            CreateExample(3);
        if (ImGui::MenuItem("地形のトライプラナー"))
            CreateExample(4);
        if (ImGui::MenuItem("背景をずらすガラス"))
            CreateExample(5);
        if (ImGui::MenuItem("自作HLSLのトゥーン階調"))
            CreateExample(6);
        ImGui::Separator();
        if (ImGui::MenuItem("爆発：火球（加算・頂点変形）"))
            CreateExample(7);
        if (ImGui::MenuItem("爆発：煙・キノコ雲（半透明・頂点変形）"))
            CreateExample(8);
        if (ImGui::MenuItem("爆発：溶岩の破片（PBR）"))
            CreateExample(9);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("ノードを追加 / Tab")) {
        searchSource_ = 0;
        query_.fill(0);
        searchIndex_ = 0;
        searchFocus_ = true;
        addX_ = (canvasWidth_ * .5f - panX_) / zoom_;
        addY_ = (canvasHeight_ * .5f - panY_) / zoom_;
        ImGui::OpenPopup("ノードを検索###ShaderNodeSearch");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(undo_.empty());
    if (ImGui::Button("元に戻す"))
        Undo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(redo_.empty());
    if (ImGui::Button("やり直す"))
        Redo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("整頓"))
        Arrange();
    ImGui::SameLine();
    if (ImGui::Button("全体表示 / F")) {
        float right = 0, bottom = 0, left = 0, top = 0;
        for (const auto &n : nodes_) {
            left = (std::min)(left, n.x);
            top = (std::min)(top, n.y);
            right = (std::max)(right, n.x + Width);
            bottom = (std::max)(bottom, n.y + NodeHeight(n));
        }
        zoom_ = std::clamp((std::min)((canvasWidth_ - 48) / (std::max)(right - left, 1.f),
                                      (canvasHeight_ - 48) / (std::max)(bottom - top, 1.f)),
                           .35f, 1.8f * EditorTheme::DpiScale());
        panX_ = 24 - left * zoom_;
        panY_ = 24 - top * zoom_;
    }
    ImGui::Checkbox("グリッド", &grid_);
    ImGui::SameLine();
    ImGui::Checkbox("吸着", &snap_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(75);
    ImGui::SliderInt("間隔", &gridSize_, 8, 64);
    ImGui::SameLine();
    ImGui::Text("%.0f%% / %zu ノード / 選択 %zu", zoom_ * 100, nodes_.size(), selection_.size());
    ImGui::TextDisabled("Ctrl+ホイール:ズーム  中ドラッグ:移動  "
                        "空白ドラッグ:範囲選択  Shift:追加選択  Alt:吸着解除");
    if (!status_.empty())
        ImGui::TextWrapped("%s", status_.c_str());
    if (searchRequested_) {
        searchRequested_ = false;
        ImGui::OpenPopup("ノードを検索###ShaderNodeSearch");
    }
    DrawSearch();
    const float side = std::clamp(ImGui::GetContentRegionAvail().x * .3f, 240.f, 380.f);
    ImGui::BeginChild("ShaderProperties", ImVec2(side, 0), true);
    DrawMaterialSettings();
    DrawInspector();
    DrawConnectionHelp();
    DrawDiagnostics();
    DrawPreview();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("ShaderGraphCanvas", ImVec2(0, 0), true,
                      mode_ == EditMode::Advanced
                          ? ImGuiWindowFlags_None
                          : ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (mode_ == EditMode::Advanced && ImGui::BeginTabBar("AdvancedShaderTabs")) {
        const char* tabs[]{"ノード", "HLSL", "診断・描画拡張"};
        for (int i = 0; i < 3; ++i) {
            const auto flags = selectAdvancedTab_ && advancedTab_ == i
                                   ? ImGuiTabItemFlags_SetSelected
                                   : ImGuiTabItemFlags_None;
            if (ImGui::BeginTabItem(tabs[i], nullptr, flags)) {
                if (!selectAdvancedTab_)
                    advancedTab_ = i;
                if (i == 0)
                    DrawCanvas();
                else if (i == 1) {
                    auto* node = selection_.size() == 1
                                     ? const_cast<Node*>(FindNode(*selection_.begin()))
                                     : nullptr;
                    if (node && node->type == NodeType::CustomHLSL)
                        DrawCodeInspector(*node);
                    else
                        ImGui::TextWrapped("自作HLSLノードを選ぶとコードを編集できます。");
                    if (ImGui::CollapsingHeader("生成コード",
                                                !node || node->type != NodeType::CustomHLSL
                                                    ? ImGuiTreeNodeFlags_DefaultOpen
                                                    : 0)) {
                        ImGui::Combo("ステージ", &generatedStage_,
                                     "Pixel\0Vertex\0Shadow\0Compute\0");
                        if (ImGui::Button("生成HLSLを更新")) {
                            std::vector<Diagnostic> errors;
                            generatedSource_ = ShaderGraphCompiler::Generate(
                                *this, static_cast<ShaderGraphCompiler::Stage>(generatedStage_),
                                errors);
                            diagnostics_ = std::move(errors);
                        }
                        ImGui::SameLine();
                        if (ImGui::Button("コピー"))
                            ImGui::SetClipboardText(generatedSource_.c_str());
                        generatedCodeEditor_.DrawReadOnly(
                            "GeneratedCode", generatedSource_,
                            (std::max)(120.f, ImGui::GetContentRegionAvail().y));
                    }
                } else
                    DrawAdvancedTools();
                ImGui::EndTabItem();
            }
        }
        selectAdvancedTab_ = false;
        ImGui::EndTabBar();
    } else if (mode_ != EditMode::Advanced)
        DrawCanvas();
    ImGui::EndChild();
    ImGui::End();
#endif
}
void ShaderGraphEditor::DrawSearch() {
#ifdef USE_IMGUI
    ImGui::SetNextWindowSize(ImVec2(470, 400), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(330, 240), ImVec2(1000, 1000));
    if (!ImGui::BeginPopup("ノードを検索###ShaderNodeSearch"))
        return;
    if (!searchSource_ && ImGui::Button("コメント枠を追加")) {
        AddComment(addX_, addY_);
        ImGui::CloseCurrentPopup();
    }
    if (searchFocus_) {
        ImGui::SetKeyboardFocusHere();
        searchFocus_ = false;
    }
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##Query", "日本語・英語・関連語", query_.data(), query_.size()))
        searchIndex_ = 0;
    auto normal = Search(query_.data());
    if (settings_.domain != Domain::Function)
        std::erase(normal, NodeType::FunctionOutput);
    const auto candidates = searchSource_
                                ? ConnectionCandidates(searchSource_, searchPin_, query_.data())
                                : std::vector<AddCandidate>{};
    const size_t count = searchSource_ ? candidates.size() : normal.size();
    if (searchSource_)
        ImGui::TextWrapped("%sから接続できる入力を選びます。", searchPin_.c_str());
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
        ++searchIndex_;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
        --searchIndex_;
    searchIndex_ = std::clamp(searchIndex_, 0, (std::max)(0, static_cast<int>(count) - 1));
    int selected = count && ImGui::IsKeyPressed(ImGuiKey_Enter) ? searchIndex_ : -1;
    ImGui::TextDisabled("%zu 件 / ↑↓ 選択 / Enter 追加 / Esc キャンセル", count);
    ImGui::BeginChild("Results", ImVec2(0, 0));
    for (size_t i = 0; i < count; ++i) {
        const auto type = searchSource_ ? candidates[i].type : normal[i];
        const auto& info = Info(type);
        const auto label = (searchSource_ ? candidates[i].label
                                          : std::string(info.label) + " [" + info.category + "]") +
                           "##" + std::to_string(i);
        if (ImGui::Selectable(label.c_str(), static_cast<int>(i) == searchIndex_))
            selected = static_cast<int>(i);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s\n%s", info.description, ConnectionExample(type));
    }
    ImGui::EndChild();
    if (selected >= 0) {
        if (searchSource_) {
            std::string error;
            if (!AddConnectedNode(candidates[selected], searchSource_, searchPin_, addX_, addY_,
                                  error))
                status_ = error;
        } else
            AddNode(normal[selected], addX_, addY_);
        searchSource_ = 0;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
#endif
}
void ShaderGraphEditor::DrawInspector() {
#ifdef USE_IMGUI
    DrawCommentInspector();
    ImGui::TextUnformatted("ノードの設定");
    ImGui::Separator();
    if (selection_.size() != 1) {
        ImGui::Text("%zu 個を選択中", selection_.size());
        ImGui::TextWrapped("ノードを選ぶと、値・名前・接続を編集できます。");
        return;
    }
    const int id = *selection_.begin();
    auto it = std::find_if(nodes_.begin(), nodes_.end(), [&](const auto &n) { return n.id == id; });
    if (it == nodes_.end())
        return;
    auto &node = *it;
    const auto &info = Info(node.type);
    ImGui::Text("%s / ID %d", info.label, id);
    ImGui::TextWrapped("%s", info.description);
    auto before = Capture();
    std::array<char, 256> name{};
    std::copy_n(node.name.data(), (std::min)(node.name.size(), name.size() - 1), name.data());
    if (ImGui::InputText("名前", name.data(), name.size()) && name[0])
        node.name = name.data();
    if (ImGui::IsItemActivated()) {
        editBefore_ = before;
        editing_ = true;
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
        EndEdit();
    before = Capture();
    if (node.type == NodeType::Color)
        ImGui::ColorEdit4("カラー", node.value.data());
    else if (node.type == NodeType::Float)
        ImGui::DragFloat("数値", node.value.data(), .01f, -1000000, 1000000, "%.3f",
                         ImGuiSliderFlags_AlwaysClamp);
    if (node.type == NodeType::Color || node.type == NodeType::Float) {
        if (ImGui::IsItemActivated()) {
            editBefore_ = before;
            editing_ = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
            EndEdit();
        ImGui::TextWrapped("公開名: %s", ParameterName(node).c_str());
    }
    if (node.type == NodeType::Vector2 || node.type == NodeType::Vector3 ||
        node.type == NodeType::Vector4) {
        before = Capture();
        if (node.type == NodeType::Vector2)
            ImGui::DragFloat2("値", node.value.data(), .01f);
        else if (node.type == NodeType::Vector3)
            ImGui::DragFloat3("値", node.value.data(), .01f);
        else
            ImGui::DragFloat4("値", node.value.data(), .01f);
        if (ImGui::IsItemActivated()) {
            editBefore_ = before;
            editing_ = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
            EndEdit();
    }
    if (node.type == NodeType::TextureReference) {
        std::array<char, 128> guid{};
        std::copy_n(node.textureGuid.data(), (std::min)(node.textureGuid.size(), guid.size() - 1),
                    guid.data());
        before = Capture();
        if (ImGui::InputText("画像GUID", guid.data(), guid.size()))
            node.textureGuid = guid.data();
        if (ImGui::IsItemActivated()) {
            editBefore_ = before;
            editing_ = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
            EndEdit();
        if (ImGui::BeginDragDropTarget()) {
            if (const auto* payload = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
                if (payload->DataSize > 0 && payload->DataSize <= 128) {
                    const auto* data = static_cast<const char*>(payload->Data);
                    const auto length = strnlen_s(data, static_cast<size_t>(payload->DataSize));
                    const std::string asset(data, length);
                    const auto* record = assets_ ? assets_->FindAsset(asset) : nullptr;
                    if (record && record->type == AssetType::Texture)
                        SetTexture(id, asset, node.srgb);
                    else
                        status_ = "画像アセットをドロップしてください。";
                }
            }
            ImGui::EndDragDropTarget();
        }
        bool srgb = node.srgb;
        if (ImGui::Checkbox("sRGB（色画像）", &srgb))
            SetTexture(id, node.textureGuid, srgb);
        if (assets_) {
            const auto path = assets_->GetAssetPath(node.textureGuid);
            ImGui::TextWrapped("%s", path.empty() ? "画像未設定 / 見つかりません" : path.c_str());
        }
    }
    DrawFunctionInspector(node);
    DrawParameterAuthoring(node);
    ImGui::TextWrapped("接続例: %s", ConnectionExample(node.type));
    for (const auto& output : OutputPins(node)) {
        ImGui::TextWrapped("%s: %s", output.label.c_str(),
                           TypeDescription(output.type, output.space));
        if (ImGui::SmallButton(("この出力をプレビュー##" + output.name).c_str()))
            SetPreviewChannel(PreviewChannel::Node, id, output.name);
    }
    const auto pins = InputPins(node);
    for (size_t i = 0; i < pins.size(); ++i) {
        const auto link = InputLink(node, static_cast<int>(i));
        const auto* current = FindNode(link.nodeId);
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo(pins[i].label.c_str(), current
                                                         ? (current->name + "." + link.pin).c_str()
                                                         : "未接続 / 既定値")) {
            std::string error;
            if (ImGui::Selectable("接続を解除", link.nodeId == 0))
                Connect(0, "Value", id, pins[i].name, error);
            for (const auto& candidate : nodes_)
                for (const auto& output : OutputPins(candidate)) {
                    const bool valid =
                        CanConnect(candidate.id, output.name, id, pins[i].name, error);
                    ImGui::BeginDisabled(!valid);
                    const auto label = candidate.name + "." + output.label + "##" +
                                       std::to_string(candidate.id) + output.name;
                    if (ImGui::Selectable(label.c_str(),
                                          candidate.id == link.nodeId && output.name == link.pin))
                        Connect(candidate.id, output.name, id, pins[i].name, error);
                    ImGui::EndDisabled();
                }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
    if (!IsMainOutput(node.type) && ImGui::Button("選択ノードを削除"))
        DeleteSelection();

#endif
}
void ShaderGraphEditor::DrawDiagnostics() {
#ifdef USE_IMGUI
    ImGui::Separator();
    if (ImGui::Button("接続を検証"))
        Validate();
    for (size_t i = 0; i < diagnostics_.size(); ++i) {
        const auto &d = diagnostics_[i];
        ImGui::PushID(static_cast<int>(i));
        if (d.nodeId &&
            ImGui::SmallButton(("ノード " + std::to_string(d.nodeId) + " へ移動").c_str()))
            OpenError(d);
        ImGui::TextWrapped("%s", d.message.c_str());
        ImGui::PopID();
    }

#endif
}
void ShaderGraphEditor::DrawCanvas() {
#ifdef USE_IMGUI
    const auto origin = ImGui::GetCursorScreenPos();
    const auto avail = ImGui::GetContentRegionAvail();
    canvasX_ = origin.x;
    canvasY_ = origin.y;
    canvasWidth_ = (std::max)(1.f, avail.x);
    canvasHeight_ = (std::max)(1.f, avail.y);
    ImGui::InvisibleButton("Canvas", ImVec2(canvasWidth_, canvasHeight_),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const auto &io = ImGui::GetIO();
    const auto mouse = io.MousePos;
    auto point = [&](float x, float y) {
        return ImVec2(origin.x + panX_ + x * zoom_, origin.y + panY_ + y * zoom_);
    };
    auto socket = [&](const Node& n, int input) {
        return point(n.x + (input < 0 ? Width : 0), n.y + 64 + (input < 0 ? 0 : input * 28.f));
    };
    auto outputSocket = [&](const Node& n, const std::string& pin) {
        const auto outputs = OutputPins(n);
        size_t index = 0;
        for (size_t i = 0; i < outputs.size(); ++i)
            if (outputs[i].name == pin)
                index = i;
        return point(n.x + Width, n.y + 64 + index * 28.f);
    };
    auto nodeHeight = [&](const Node& n) {
        return (std::max)(Height, 84.f + static_cast<float>((std::max)(InputPins(n).size(),
                                                                       OutputPins(n).size())) *
                                             28.f);
    };

    if (hovered && !moving_ && !selecting_) {
        if (io.KeyCtrl && io.MouseWheel != 0) {
            const float old = zoom_;
            zoom_ = std::clamp(zoom_ * std::pow(1.15f, io.MouseWheel), .35f, 1.8f * EditorTheme::DpiScale());
            panX_ = (mouse.x - origin.x) - (mouse.x - origin.x - panX_) * zoom_ / old;
            panY_ = (mouse.y - origin.y) - (mouse.y - origin.y - panY_) * zoom_ / old;
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
            panX_ += io.MouseDelta.x;
            panY_ += io.MouseDelta.y;
        }
    }
    if (focused && resizingComment_.empty() && !moving_ && !selecting_ && !draggingSource_ &&
        !io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        if (EditorCommands::Pressed("edit.undo"))
            Undo();
        if (EditorCommands::Pressed("edit.redo"))
            Redo();
        if (EditorCommands::Pressed("sg.selectAll")) {
            selection_.clear();
            for (const auto &n : nodes_)
                selection_.insert(n.id);
        }
        if (EditorCommands::Pressed("sg.group") && !selection_.empty())
            AddComment(0, 0, true);
        if (EditorCommands::Pressed("sg.copy"))
            CopySelection();
        if (EditorCommands::Pressed("sg.paste"))
            Paste();
        if (EditorCommands::Pressed("sg.duplicate")) {
            CopySelection();
            Paste();
        }
        if (EditorCommands::Pressed("sg.delete"))
            DeleteSelection();
        if (EditorCommands::Pressed("sg.frame")) {
            float l = 0, t = 0, r = 1, b = 1;
            for (const auto &n : nodes_) {
                l = (std::min)(l, n.x);
                t = (std::min)(t, n.y);
                r = (std::max)(r, n.x + Width);
                b = (std::max)(b, n.y + NodeHeight(n));
            }
            for (const auto& f : comments_) {
                l = (std::min)(l, f.x);
                t = (std::min)(t, f.y);
                r = (std::max)(r, f.x + f.width);
                b = (std::max)(b, f.y + f.height);
            }
            zoom_ = std::clamp(
                (std::min)((canvasWidth_ - 48) / (r - l), (canvasHeight_ - 48) / (b - t)), .35f,
                1.8f * EditorTheme::DpiScale());
            panX_ = 24 - l * zoom_;
            panY_ = 24 - t * zoom_;
        }
        if (EditorCommands::Pressed("file.save"))
            SaveGraph(path_.empty() ? (settings_.domain == Domain::Function
                                           ? std::filesystem::path("Resources/Shaders/Functions") /
                                                 Utf8Path(std::string(graphName_.data()) +
                                                          ".shadersubgraph.json")
                                           : DefaultPath(graphName_.data()))
                                    : path_);
    }
    const auto nearSocket = [&](ImVec2 p) {
        return std::abs(mouse.x - p.x) < 10 * zoom_ && std::abs(mouse.y - p.y) < 10 * zoom_;
    };
    int hitNode = 0, hitSource = 0, hitTarget = 0, hitInput = 0;
    std::string hitSourcePin = "Value";
    if (hovered)
        for (auto it = nodes_.rbegin(); it != nodes_.rend(); ++it) {
            const auto &n = *it;
            for (const auto& output : OutputPins(n))
                if (!hitSource && nearSocket(outputSocket(n, output.name))) {
                    hitSource = n.id;
                    hitSourcePin = output.name;
                }
            for (int i = 0; i < static_cast<int>(InputPins(n).size()); ++i)
                if (!hitTarget && nearSocket(socket(n, i))) {
                    hitTarget = n.id;
                    hitInput = i;
                }
            const auto p = point(n.x, n.y);
            if (!hitNode && mouse.x >= p.x && mouse.x <= p.x + Width * zoom_ && mouse.y >= p.y &&
                mouse.y <= p.y + nodeHeight(n) * zoom_)
                hitNode = n.id;
        }
    if (hitSource) {
        for (const auto& p : OutputPins(*FindNode(hitSource)))
            if (p.name == hitSourcePin)
                ImGui::SetTooltip("%s: %s", p.label.c_str(), TypeDescription(p.type, p.space));
    } else if (hitTarget) {
        const auto pins = InputPins(*FindNode(hitTarget));
        const auto& p = pins[hitInput];
        std::string reason;
        if (draggingSource_ &&
            !CanConnect(draggingSource_, draggingPin_, hitTarget, p.name, reason))
            ImGui::SetTooltip("%s\n%s", TypeDescription(p.type, p.space), reason.c_str());
        else
            ImGui::SetTooltip("%s: %s%s", p.label.c_str(), TypeDescription(p.type, p.space),
                              InputLink(*FindNode(hitTarget), hitInput).nodeId
                                  ? "\n既存の接続を置き換えます。"
                                  : "");
    }
    std::string hitComment;
    int hitEdges = 0;
    if (hovered && !hitNode && !hitSource && !hitTarget)
        for (auto i = comments_.rbegin(); i != comments_.rend(); ++i) {
            const auto a = point(i->x, i->y), b = point(i->x + i->width, i->y + i->height);
            if (mouse.x < a.x - 6 || mouse.x > b.x + 6 || mouse.y < a.y - 6 || mouse.y > b.y + 6)
                continue;
            const bool title = mouse.x >= a.x && mouse.x <= b.x && mouse.y >= a.y + 6 &&
                               mouse.y <= a.y + 30 * zoom_;
            int edges =
                (std::abs(mouse.x - a.x) < 6 ? 1 : 0) | (std::abs(mouse.x - b.x) < 6 ? 2 : 0) |
                (std::abs(mouse.y - a.y) < 6 ? 4 : 0) | (std::abs(mouse.y - b.y) < 6 ? 8 : 0);
            if (title || edges) {
                hitComment = i->id;
                hitEdges = title ? 0 : edges;
                break;
            }
        }
    bool insertedRelay = false;
    if (hovered && !hitNode && hitComment.empty() &&
        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        int target = 0, source = 0;
        std::string input, pin;
        float best = 49;
        for (const auto& n : nodes_)
            for (size_t i = 0; i < InputPins(n).size(); ++i) {
                const auto l = InputLink(n, static_cast<int>(i));
                const auto* s = FindNode(l.nodeId);
                if (!s)
                    continue;
                const auto a = outputSocket(*s, l.pin), b = socket(n, static_cast<int>(i));
                const float reach = (std::max)(45.f, std::abs(b.x - a.x) * .4f);
                ImVec2 previous = a;
                for (int segment = 1; segment <= 32; ++segment) {
                    const float t = segment / 32.f, u = 1 - t;
                    ImVec2 p{u * u * u * a.x + 3 * u * u * t * (a.x + reach) +
                                 3 * u * t * t * (b.x - reach) + t * t * t * b.x,
                             u * u * u * a.y + 3 * u * u * t * a.y + 3 * u * t * t * b.y +
                                 t * t * t * b.y};
                    const float dx = p.x - previous.x, dy = p.y - previous.y;
                    const float w =
                        std::clamp(((mouse.x - previous.x) * dx + (mouse.y - previous.y) * dy) /
                                       (dx * dx + dy * dy + 1e-6f),
                                   0.f, 1.f);
                    const float dist = std::pow(mouse.x - previous.x - dx * w, 2.f) +
                                       std::pow(mouse.y - previous.y - dy * w, 2.f);
                    if (dist < best) {
                        best = dist;
                        source = l.nodeId;
                        pin = l.pin;
                        target = n.id;
                        input = InputPins(n)[i].name;
                    }
                    previous = p;
                }
            }
        if (target) {
            insertedRelay = InsertReroute(source, pin, target, input,
                                          (mouse.x - origin.x - panX_) / zoom_ - 112,
                                          (mouse.y - origin.y - panY_) / zoom_ - 64, status_) != 0;
            selecting_ = false;
        }
    }
    if (hovered && !insertedRelay && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (!hitComment.empty()) {
            if (!io.KeyShift) {
                selection_.clear();
                selectedComments_.clear();
            }
            if (io.KeyShift && selectedComments_.contains(hitComment))
                selectedComments_.erase(hitComment);
            else
                selectedComments_.insert(hitComment);
            BeginEdit();
            mouseStartX_ = mouse.x;
            mouseStartY_ = mouse.y;
            if (hitEdges) {
                resizingComment_ = hitComment;
                resizeEdges_ = hitEdges;
            } else
                moving_ = true;
        } else if (hitSource) {
            draggingSource_ = hitSource;
            draggingPin_ = hitSourcePin;
            selection_ = {hitSource};
        } else if (!hitTarget) {
            if (hitNode) {
                if (io.KeyShift) {
                    if (selection_.contains(hitNode))
                        selection_.erase(hitNode);
                    else
                        selection_.insert(hitNode);
                } else if (!selection_.contains(hitNode)) {
                    selection_ = {hitNode};
                    selectedComments_.clear();
                }
                if (selection_.contains(hitNode)) {
                    BeginEdit();
                    moving_ = true;
                    mouseStartX_ = mouse.x;
                    mouseStartY_ = mouse.y;
                }
            } else {
                if (!io.KeyShift)
                    selectedComments_.clear();
                boxBefore_ = io.KeyShift ? selection_ : std::set<int>{};
                selection_ = boxBefore_;
                selecting_ = true;
                mouseStartX_ = mouse.x;
                mouseStartY_ = mouse.y;
            }
        }
    }
    if (!resizingComment_.empty()) {
        auto i = std::find_if(comments_.begin(), comments_.end(),
                              [&](const auto& f) { return f.id == resizingComment_; });
        auto old = std::find_if(editBefore_.comments.begin(), editBefore_.comments.end(),
                                [&](const auto& f) { return f.id == resizingComment_; });
        if (i != comments_.end() && old != editBefore_.comments.end()) {
            const float dx = (mouse.x - mouseStartX_) / zoom_,
                        dy = (mouse.y - mouseStartY_) / zoom_;
            float l = old->x, t = old->y, r = l + old->width, b = t + old->height;
            if (resizeEdges_ & 1)
                l = (std::min)(l + dx, r - 160);
            if (resizeEdges_ & 2)
                r = (std::max)(r + dx, l + 160);
            if (resizeEdges_ & 4)
                t = (std::min)(t + dy, b - 100);
            if (resizeEdges_ & 8)
                b = (std::max)(b + dy, t + 100);
            i->x = std::clamp(l, -1e6f, 1e6f);
            i->y = std::clamp(t, -1e6f, 1e6f);
            i->width = std::clamp(r - l, 160.f, 1e6f);
            i->height = std::clamp(b - t, 100.f, 1e6f);
        }
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            resizingComment_.clear();
            EndEdit();
        }
    }
    if (moving_) {
        float dx = (mouse.x - mouseStartX_) / zoom_, dy = (mouse.y - mouseStartY_) / zoom_;
        if (!selectedComments_.empty() && snap_ && !io.KeyAlt) {
            dx = std::round(dx / gridSize_) * gridSize_;
            dy = std::round(dy / gridSize_) * gridSize_;
        }
        const auto movement = MovementNodes();
        for (auto& n : nodes_)
            if (movement.contains(n.id)) {
                const auto old = std::find_if(editBefore_.nodes.begin(), editBefore_.nodes.end(),
                                              [&](const auto &a) { return a.id == n.id; });
                if (old != editBefore_.nodes.end()) {
                    n.x = std::clamp(old->x + dx, -1000000.f, 1000000.f);
                    n.y = std::clamp(old->y + dy, -1000000.f, 1000000.f);
                    if (selectedComments_.empty() && snap_ && !io.KeyAlt &&
                        std::hypot(mouse.x - mouseStartX_, mouse.y - mouseStartY_) >=
                            io.MouseDragThreshold) {
                        n.x = std::round(n.x / gridSize_) * gridSize_;
                        n.y = std::round(n.y / gridSize_) * gridSize_;
                    }
                }
            }
        for (auto& f : comments_)
            if (selectedComments_.contains(f.id)) {
                auto old = std::find_if(editBefore_.comments.begin(), editBefore_.comments.end(),
                                        [&](const auto& p) { return p.id == f.id; });
                if (old != editBefore_.comments.end()) {
                    f.x = std::clamp(old->x + dx, -1e6f, 1e6f);
                    f.y = std::clamp(old->y + dy, -1e6f, 1e6f);
                }
            }
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            moving_ = false;
            EndEdit();
        }
    }
    if (selecting_) {
        selection_ = boxBefore_;
        const float l = (std::min)(mouseStartX_, mouse.x), r = (std::max)(mouseStartX_, mouse.x),
                    t = (std::min)(mouseStartY_, mouse.y), b = (std::max)(mouseStartY_, mouse.y);
        for (const auto &n : nodes_) {
            const auto p = point(n.x, n.y);
            if (p.x <= r && p.x + Width * zoom_ >= l && p.y <= b &&
                p.y + nodeHeight(n) * zoom_ >= t)
                selection_.insert(n.id);
        }
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
            selecting_ = false;
    }
    if (draggingSource_ && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        if (hitTarget) {
            std::string error;
            const auto pins = InputPins(*FindNode(hitTarget));
            if (Connect(draggingSource_, draggingPin_, hitTarget,
                        pins[static_cast<size_t>(hitInput)].name, error))
                status_ = "接続しました（既存の入力接続は置換します）。";
            else {
                status_ = error;
                failedSource_ = draggingSource_;
                failedPin_ = draggingPin_;
                failedTarget_ = hitTarget;
                failedInput_ = pins[static_cast<size_t>(hitInput)].name;
                failedReason_ = error;
            }
        } else if (hovered && !hitNode) {
            searchSource_ = draggingSource_;
            searchPin_ = draggingPin_;
            addX_ = (mouse.x - origin.x - panX_) / zoom_;
            addY_ = (mouse.y - origin.y - panY_) / zoom_;
            query_.fill(0);
            searchIndex_ = 0;
            searchFocus_ = searchRequested_ = true;
        }
        draggingSource_ = 0;
    }
    if (focused && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        if (moving_ || !resizingComment_.empty()) {
            resizingComment_.clear();
            Restore(editBefore_);
            editing_ = false;
        }
        moving_ = selecting_ = false;
        draggingSource_ = 0;
    }
    if (hovered &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsKeyPressed(ImGuiKey_Tab))) {
        if (hitTarget && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            std::string error;
            Connect(0, hitTarget, hitInput, error);
        } else if (hitNode && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            if (!selection_.contains(hitNode))
                selection_ = {hitNode};
            ImGui::OpenPopup("ノード操作###ShaderContext");
        } else {
            searchSource_ = 0;
            addX_ = (mouse.x - origin.x - panX_) / zoom_;
            addY_ = (mouse.y - origin.y - panY_) / zoom_;
            query_.fill(0);
            searchIndex_ = 0;
            searchFocus_ = true;
            searchRequested_ = true;
        }
    }
    if (ImGui::BeginPopup("ノード操作###ShaderContext")) {
        if (ImGui::MenuItem("コピー", "Ctrl+C"))
            CopySelection();
        if (ImGui::MenuItem("複製", "Ctrl+D")) {
            CopySelection();
            Paste();
        }
        if (ImGui::MenuItem("削除", "Delete"))
            DeleteSelection();
        if (ImGui::MenuItem("選択をグループ化", "Ctrl+G"))
            AddComment(addX_, addY_, true);
        if (ImGui::MenuItem("選択部分をサブグラフ化")) {
            const auto path = FunctionSaveDialog();
            if (!path.empty())
                ExtractSelection(path, status_);
        }
        if (ImGui::MenuItem("選択を整頓"))
            Arrange();
        ImGui::EndPopup();
    }
    auto *draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, ImVec2(origin.x + canvasWidth_, origin.y + canvasHeight_), true);
    draw->AddRectFilled(origin, ImVec2(origin.x + canvasWidth_, origin.y + canvasHeight_),
                        IM_COL32(19, 20, 23, 255));
    if (grid_) {
        const float step = gridSize_ * zoom_;
        for (float x = std::fmod(panX_, step); x < canvasWidth_; x += step)
            draw->AddLine(ImVec2(origin.x + x, origin.y),
                          ImVec2(origin.x + x, origin.y + canvasHeight_),
                          IM_COL32(34, 36, 41, 255));
        for (float y = std::fmod(panY_, step); y < canvasHeight_; y += step)
            draw->AddLine(ImVec2(origin.x, origin.y + y),
                          ImVec2(origin.x + canvasWidth_, origin.y + y), IM_COL32(34, 36, 41, 255));
    }
    for (const auto& f : comments_) {
        const auto a = point(f.x, f.y), b = point(f.x + f.width, f.y + f.height);
        draw->AddRectFilled(a, b, (f.color & 0x00ffffffu) | 0x16000000u, 5 * zoom_);
        draw->AddRectFilled(a, ImVec2(b.x, a.y + 30 * zoom_), (f.color & 0x00ffffffu) | 0x70000000u,
                            5 * zoom_);
        draw->AddRect(a, b,
                      selectedComments_.contains(f.id) ? IM_COL32(218, 187, 110, 255) : f.color,
                      5 * zoom_, 0, selectedComments_.contains(f.id) ? 2.f : 1.f);
        draw->PushClipRect(a, b, true);
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize() * zoom_ / EditorTheme::DpiScale(),
                      ImVec2(a.x + 10 * zoom_, a.y + 6 * zoom_), IM_COL32(225, 227, 232, 255),
                      f.title.c_str());
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize() * zoom_ / EditorTheme::DpiScale(),
                      ImVec2(a.x + 12 * zoom_, a.y + 38 * zoom_), IM_COL32(169, 176, 188, 255),
                      f.description.c_str(), nullptr, (f.width - 24) * zoom_);
        draw->PopClipRect();
    }
    const auto link = [&](ImVec2 a, ImVec2 b, ImU32 color) {
        const float reach = (std::max)(45.f, std::abs(b.x - a.x) * .4f);
        draw->AddBezierCubic(a, ImVec2(a.x + reach, a.y), ImVec2(b.x - reach, b.y), b, color,
                             2 * zoom_);
    };
    for (const auto& n : nodes_)
        for (size_t i = 0; i < InputPins(n).size(); ++i) {
            const auto connection = InputLink(n, static_cast<int>(i));
            if (const auto* source = FindNode(connection.nodeId))
                link(outputSocket(*source, connection.pin), socket(n, static_cast<int>(i)),
                     IM_COL32(126, 151, 166, 255));
        }

    if (const auto *source = FindNode(draggingSource_))
        link(outputSocket(*source, draggingPin_), mouse, IM_COL32(216, 186, 108, 255));
    for (const auto &n : nodes_) {
        const auto p = point(n.x, n.y);
        const auto right = point(n.x + Width, n.y + nodeHeight(n));
        bool error = std::any_of(diagnostics_.begin(), diagnostics_.end(),
                                 [&](const auto &d) { return d.nodeId == n.id; });
        draw->AddRectFilled(p, right, IM_COL32(29, 31, 35, 255), 5 * zoom_);
        draw->AddRectFilled(p, ImVec2(right.x, p.y + 28 * zoom_), NodeColor(n.type), 5 * zoom_);
        draw->AddRect(p, right,
                      error                       ? IM_COL32(224, 96, 86, 255)
                      : selection_.contains(n.id) ? IM_COL32(213, 183, 109, 255)
                                                  : IM_COL32(59, 62, 68, 255),
                      5 * zoom_, 0, selection_.contains(n.id) ? 2.f : 1.f);
        const auto text = [&](float x, float y, const std::string &s, ImU32 color) {
            draw->AddText(ImGui::GetFont(), ImGui::GetFontSize() * zoom_ / EditorTheme::DpiScale(), point(n.x + x, n.y + y),
                          color, s.c_str(), nullptr, Width * zoom_ - 20 * zoom_);
        };
        text(10, 5, Info(n.type).label, IM_COL32(228, 230, 234, 255));
        text(10, 32, n.name, IM_COL32(168, 173, 182, 255));
        if (n.type == NodeType::Float)
            text(12, 120, std::to_string(n.value[0]), IM_COL32(200, 200, 200, 255));
        for (const auto& output : OutputPins(n)) {
            const auto center = outputSocket(n, output.name);
            draw->AddCircleFilled(center, 6 * zoom_,
                                  output.type == ValueType::Texture2D
                                      ? IM_COL32(185, 132, 176, 255)
                                      : IM_COL32(129, 168, 179, 255));
            if (OutputPins(n).size() > 1)
                draw->AddText(ImGui::GetFont(), ImGui::GetFontSize() * zoom_ / EditorTheme::DpiScale(),
                              ImVec2(center.x - 64 * zoom_, center.y - 7 * zoom_),
                              IM_COL32(190, 196, 204, 255), output.label.c_str());
        }
        const auto inputs = InputPins(n);
        for (size_t i = 0; i < inputs.size(); ++i) {
            std::string ignored;
            const bool candidate = draggingSource_ && CanConnect(draggingSource_, draggingPin_,
                                                                 n.id, inputs[i].name, ignored);
            draw->AddCircleFilled(socket(n, static_cast<int>(i)), 6 * zoom_,
                                  candidate ? IM_COL32(119, 201, 138, 255)
                                            : IM_COL32(129, 151, 165, 255));
            text(12, 56 + static_cast<float>(i) * 28, inputs[i].label,
                 IM_COL32(189, 195, 204, 255));
        }
    }
    if (selecting_) {
        const ImVec2 a((std::min)(mouse.x, mouseStartX_), (std::min)(mouse.y, mouseStartY_)),
            b((std::max)(mouse.x, mouseStartX_), (std::max)(mouse.y, mouseStartY_));
        draw->AddRectFilled(a, b, IM_COL32(130, 161, 182, 28));
        draw->AddRect(a, b, IM_COL32(130, 161, 182, 220));
    }
    draw->PopClipRect();
#endif
}

void ShaderGraphEditor::DrawMaterialSettings() {
#ifdef USE_IMGUI
    if (!ImGui::CollapsingHeader("グラフと描画設定", ImGuiTreeNodeFlags_DefaultOpen))
        return;
    auto settings = settings_;
    int domain = static_cast<int>(settings.domain), blend = static_cast<int>(settings.blend);
    bool changed = false;
    const char* domains[]{"Unlit（色）", "PBR（照明）", "画面効果", "サブグラフ（関数）"};
    if (ImGui::Combo("種類", &domain, domains, 4)) {
        settings.domain = static_cast<Domain>(domain);
        changed = true;
    }
    if (settings.domain == Domain::PostProcess)
        changed |= ImGui::Combo("適用範囲", &settings.postScope,
                                "ゲーム映像（HDR）\0UIの前\0ゲームUIを含む\0");
    const char* blends[]{"不透明", "切り抜き", "透明", "加算"};
    if (ImGui::Combo("描画方式", &blend, blends, 4)) {
        settings.blend = static_cast<Blend>(blend);
        settings.depthWrite = blend < 2;
        changed = true;
    }
    changed |= ImGui::Checkbox("両面描画", &settings.twoSided);
    changed |= ImGui::Checkbox("深度を書き込む", &settings.depthWrite);
    if (settings.blend == Blend::AlphaClip) {
        const auto before = Capture();
        ImGui::SliderFloat("切り抜き閾値", &settings_.cutoff, 0, 1);
        if (ImGui::IsItemActivated()) {
            editBefore_ = before;
            editing_ = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
            EndEdit();
        settings.cutoff = settings_.cutoff;
    }
    if (changed)
        SetSettings(settings);
    unsigned bytes = 0, images = 0;
    bool deformed = false;
    for (const auto& n : nodes_) {
        if (n.type == NodeType::Float || n.type == NodeType::Color || n.type == NodeType::Vector2 ||
            n.type == NodeType::Vector3 || n.type == NodeType::Vector4)
            bytes += settings_.domain == Domain::Function ? 0 : 16;
        images += n.type == NodeType::TextureReference;
        deformed |= n.type == NodeType::VertexOutput;
    }
    ImGui::Text("公開値: %u / 256 バイト  画像: %u / 8", bytes, images);
    if (deformed)
        ImGui::TextWrapped("頂点変形は通常描画と影へ反映します。DXRの静的反射からは除外します。");
#endif
}
