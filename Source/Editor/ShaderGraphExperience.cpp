#include "ShaderGraphEditor.h"
#include "ShaderParameterControls.h"
#include "Graphics.h"
#include "ShaderManager.h"
#include "AssetManager.h"
#include "Source/Rendering/RenderPipeline.h"
#include <algorithm>
#include <cstring>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <Windows.h>
#include <shellapi.h>
#endif
namespace {
using E = ShaderGraphEditor;
using T = E::NodeType;
using V = E::ValueType;
using C = ShaderParameterPresentation::Control;
std::string Text(const std::filesystem::path& p) {
    auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::filesystem::path Path(const std::string& s) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
} // namespace
void E::DrawPresetPicker() {
#ifdef USE_IMGUI
    ImGui::TextUnformatted("何を作りますか？");
    ImGui::TextWrapped(
        "作例を選び、色・画像・動きから調整できます。ノードとコードの編集にも切り替えられます。");
    const char* names[]{
        "普通の材質",       "金属",        "動く水",   "ガラス",       "トゥーン",
        "縁を光らせる",     "地形",        "頂点の波", "画面の色調",   "CRT・ブラウン管",
        "レンズ歪み",       "色収差",      "周辺減光", "フィルム粒子", "ピクセル化",
        "陽炎・水中の揺れ", "放射状ブラー"};
    const char* details[]{"色と表面の粗さを設定",
                          "金属らしさ・磨き具合を調整",
                          "画像と模様を時間で動かす",
                          "半透明・色収差・UVの歪み・ガラス色を調整",
                          "HLSLで段階的な陰影を作る",
                          "フレネルで輪郭を発光",
                          "UVに頼らず3方向から投影",
                          "頂点を動かし、影にも反映",
                          "ゲーム画面全体の色を調整",
                          "画面の湾曲・走査線・RGBマスク・ちらつき",
                          "樽型／糸巻き型のレンズ歪みとズーム",
                          "画面の中心からRGBをずらす",
                          "画面の周辺を暗く／指定色にする",
                          "時間で動くモノクロ／カラーの粒子",
                          "画面を指定したピクセル幅で粗くする",
                          "時間でUVを揺らして熱気や水中を表現",
                          "中心から広がる8サンプルのぼかし"};
    const float width = (std::max)(130.f, (ImGui::GetContentRegionAvail().x - 20) / 3);
    for (int i = 0; i <= static_cast<int>(Preset::RadialBlur); ++i) {
        if (i == 0)
            ImGui::SeparatorText("材質・頂点の表現");
        if (i == 8)
            ImGui::SeparatorText("画面全体の演出");
        ImGui::PushID(i);
        if ((i < 8 ? i : i - 8) % 3)
            ImGui::SameLine();
        if (ImGui::Button(names[i], ImVec2(width, 68)))
            CreatePreset(static_cast<Preset>(i));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", details[i]);
        ImGui::PopID();
    }
    ImGui::TextDisabled(
        "現在のグラフを置き換えます。1回のUndoで元に戻せます。ファイルへの保存は別操作です。");
    ImGui::TextWrapped(
        "画面効果は「保存して適用」後、ライティングの「描画機能」でON/OFFできます。Resources/Shaders/ScreenEffectsにも編集可能な作例を用意しています。");
    if (ImGui::Button("現在のグラフを調整する"))
        showPresets_ = false;
#endif
}
void E::DrawTextureControl(Node& node) {
#ifdef USE_IMGUI
    const auto label =
        node.presentation.displayName.empty() ? node.name : node.presentation.displayName;
    const auto path = assets_ ? assets_->GetAssetPath(node.textureGuid) : std::string{};
    ImGui::TextUnformatted(label.c_str());
    const std::string filename =
        path.empty() ? "画像をここへドロップ" : Text(Path(path).filename());
    ImGui::Button((filename + "###EasyImageDrop").c_str(), ImVec2(-1, 30));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", path.empty() ? "アセットブラウザーから画像をドラッグしてください。"
                                             : path.c_str());
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
            if (payload->DataSize > 0 && payload->DataSize <= 128) {
                const auto* data = static_cast<const char*>(payload->Data);
                const std::string guid(data,
                                       strnlen_s(data, static_cast<size_t>(payload->DataSize)));
                const auto* asset = assets_ ? assets_->FindAsset(guid) : nullptr;
                if (asset && asset->type == AssetType::Texture)
                    SetTexture(node.id, guid, node.srgb);
                else
                    status_ = "画像アセットをドロップしてください。";
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (ImGui::SmallButton("画像を外す"))
        SetTexture(node.id, "", node.srgb);
    ImGui::SameLine();
    if (ImGui::SmallButton("初期値へ戻す"))
        ResetPresentedValues(node.id);
#else
    (void)node;
#endif
}
void E::DrawEasySettings() {
#ifdef USE_IMGUI
    if (settings_.domain == Domain::Function) {
        ImGui::TextWrapped(
            "サブグラフの入力と処理はノード編集で設定します。呼び出した材質では公開項目をかんたんに調整できます。");
        if (ImGui::Button("ノード編集を開く"))
            SetEditMode(EditMode::Nodes);
        return;
    }
    ImGui::TextUnformatted("公開されている調整項目");
    const float multiplier = ShaderParameterControls::PrecisionToolbar(easyPrecision_);
    if (ImGui::Button("すべて初期値へ戻す"))
        ResetPresentedValues();
    std::map<std::string, std::vector<int>> groups;
    for (const auto& n : nodes_)
        if (ParameterVisible(n.id))
            groups[n.type == T::Vector3 && n.name == "リムの色" ? "色"
                   : n.presentation.category.empty()            ? "調整項目"
                                                                : n.presentation.category]
                .push_back(n.id);
    if (groups.empty()) {
        ImGui::TextWrapped(
            "公開項目がありません。ノード編集で数値・色・画像を選び、「かんたん設定へ公開」を有効にできます。");
    }
    for (const auto& [group, ids] : groups) {
        if (!ImGui::CollapsingHeader(group.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
            continue;
        for (int id : ids) {
            auto* n = const_cast<Node*>(FindNode(id));
            if (!n)
                continue;
            ImGui::PushID(n->propertyId.c_str());
            if (n->type == T::TextureReference)
                DrawTextureControl(*n);
            else {
                const auto before = Capture();
                const auto& ui = n->presentation;
                const auto label = ui.displayName.empty() ? n->name : ui.displayName;
                ImGui::TextUnformatted(label.c_str());
                auto value = n->value;
                const int components = n->type == T::Float     ? 1
                                       : n->type == T::Vector2 ? 2
                                       : n->type == T::Vector3 ? 3
                                                               : 4;
                const auto edit = ShaderParameterControls::Draw(
                    value, components,
                    n->type == T::Color ||
                        (n->type == T::Vector3 && (ui.category == "色" || n->name == "リムの色")),
                    ui, multiplier);
                if (edit.activated) {
                    if (editing_)
                        EndEdit();
                    editBefore_ = before;
                    editing_ = true;
                }
                if (edit.changed) {
                    if (!editing_) {
                        editBefore_ = before;
                        editing_ = true;
                    }
                    n->value = value;
                }
                if (editing_ && !ImGui::IsAnyItemActive())
                    EndEdit();
                if (edit.accepted && edit.error.empty())
                    status_ = "入力を反映しました。";
                if (!edit.error.empty())
                    status_ = edit.error;
                if (ImGui::SmallButton("初期値へ戻す"))
                    ResetPresentedValues(id);
            }
            if (!n->presentation.description.empty())
                ImGui::TextDisabled("%s", n->presentation.description.c_str());
            ImGui::Separator();
            ImGui::PopID();
        }
    }
    if (ImGui::Button("ノードで詳しく編集"))
        SetEditMode(EditMode::Nodes);
#endif
}
void E::DrawParameterAuthoring(Node& n) {
#ifdef USE_IMGUI
    if (!IsParameter(n.type) || settings_.domain == Domain::Function)
        return;
    if (!ImGui::CollapsingHeader("かんたん設定への公開", ImGuiTreeNodeFlags_DefaultOpen))
        return;
    auto before = Capture();
    auto& ui = n.presentation;
    if (ImGui::Checkbox("かんたん設定へ公開", &ui.exposed))
        Record(before);
    const auto editText = [&](const char* label, std::string& value, size_t capacity) {
        std::vector<char> buffer(capacity);
        std::copy_n(value.data(), (std::min)(value.size(), buffer.size() - 1), buffer.data());
        before = Capture();
        if (ImGui::InputText(label, buffer.data(), buffer.size()))
            value = buffer.data();
        if (ImGui::IsItemActivated()) {
            editBefore_ = before;
            editing_ = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
            EndEdit();
    };
    editText("表示名", ui.displayName, 256);
    editText("説明", ui.description, 2049);
    editText("分類", ui.category, 129);
    if (n.type != T::TextureReference && n.type != T::Color) {
        before = Capture();
        if (ImGui::Checkbox("範囲を指定", &ui.range))
            Record(before);
        const auto number = [&](const char* label, float& value) {
            before = Capture();
            ImGui::DragFloat(label, &value, .01f);
            if (ImGui::IsItemActivated()) {
                editBefore_ = before;
                editing_ = true;
            }
            if (ImGui::IsItemDeactivatedAfterEdit())
                EndEdit();
        };
        if (ui.range) {
            number("最小値", ui.minimum);
            number("最大値", ui.maximum);
        }
        number("編集刻み", ui.step);
        const char* controls[]{"自動", "ドラッグ", "スライダー", "チェックボックス（0/1）"};
        int control = static_cast<int>(ui.control);
        before = Capture();
        if (ImGui::Combo("入力方式", &control, controls, n.type == T::Float ? 4 : 2)) {
            ui.control = static_cast<C>(control);
            Record(before);
        }
    }
    std::string condition = "常に表示";
    for (const auto& value : nodes_)
        if (value.propertyId == ui.conditionId)
            condition = value.presentation.displayName.empty() ? value.name
                                                               : value.presentation.displayName;
    if (ImGui::BeginCombo("表示条件", condition.c_str())) {
        if (ImGui::Selectable("常に表示", ui.conditionId.empty())) {
            before = Capture();
            ui.conditionId.clear();
            Record(before);
        }
        for (const auto& value : nodes_)
            if (value.type == T::Float && value.id != n.id) {
                if (ImGui::Selectable((value.name + "##" + value.propertyId).c_str(),
                                      value.propertyId == ui.conditionId)) {
                    auto info = ui;
                    info.conditionId = value.propertyId;
                    std::string error;
                    if (!ConfigureParameter(n.id, info, error))
                        status_ = error;
                    break;
                }
            }
        ImGui::EndCombo();
    }
    if (!ui.conditionId.empty()) {
        int when = ui.showWhen ? 0 : 1;
        before = Capture();
        if (ImGui::Combo("条件の値", &when, "ON・0以外のとき\0OFF・0のとき\0")) {
            ui.showWhen = when == 0;
            Record(before);
        }
    }
    ImGui::TextWrapped(
        "初期値は「初期値へ戻す」で使う値です。ゲーム中の変数の範囲を制限する設定ではありません。");
    if (ImGui::SmallButton("現在の値を初期値として記憶"))
        CaptureParameterDefaults(n.id);
    ImGui::SameLine();
    if (ImGui::SmallButton("初期値へ戻す###AuthorReset"))
        ResetPresentedValues(n.id);
    if (n.type != T::TextureReference) {
        before = Capture();
        ImGui::DragFloat4("保存した初期値", ui.defaultValue.data(), ui.step);
        if (ImGui::IsItemActivated()) {
            editBefore_ = before;
            editing_ = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            ui.defaultsCaptured = true;
            EndEdit();
        }
    }
#else
    (void)n;
#endif
}
void E::DrawConnectionHelp() {
#ifdef USE_IMGUI
    if (!failedSource_ || !failedTarget_)
        return;
    const auto* src = FindNode(failedSource_);
    const auto* dst = FindNode(failedTarget_);
    if (!src || !dst) {
        failedSource_ = failedTarget_ = 0;
        return;
    }
    ImGui::Separator();
    ImGui::TextUnformatted("接続の案内");
    ImGui::TextWrapped("%s → %s", src->name.c_str(), dst->name.c_str());
    ImGui::TextWrapped("%s", failedReason_.c_str());
    const auto repair = SuggestedRepair(failedSource_, failedPin_, failedTarget_, failedInput_);
    const char* label = repair == ConnectionRepair::SampleTexture ? "画像を読むノードを挟んで接続"
                        : repair == ConnectionRepair::NormalSpace ? "法線の空間を変換して接続"
                                                                  : "成分を分離・結合して接続";
    if (repair != ConnectionRepair::None && ImGui::Button(label)) {
        std::string error;
        if (RepairConnection(failedSource_, failedPin_, failedTarget_, failedInput_, error)) {
            status_ = "接続を修正しました。1回のUndoで元に戻せます。";
            failedSource_ = failedTarget_ = 0;
        } else
            status_ = error;
    }
    if (repair == ConnectionRepair::ExtractComponents)
        ImGui::TextWrapped(
            "数値1つにはX/R、2成分にはXY、3成分にはRGBを使います。不足するZは0、Wは1です。");
    if (ImGui::SmallButton("案内を閉じる"))
        failedSource_ = failedTarget_ = 0;
#endif
}
void E::DrawCodeInspector(Node& n) {
#ifdef USE_IMGUI
    if (n.type != T::CustomHLSL)
        return;
    std::vector<std::string> symbols;
    for (const auto& input : n.functionInputs)
        symbols.push_back(input.name);
    ImGui::Text("%s / HLSL本体", n.name.c_str());
    ImGui::TextWrapped("入力名を変数として使用します。returnで結果を返してください。");
    const auto before = Capture();
    const float height = std::clamp(ImGui::GetContentRegionAvail().y - 100.f, 180.f, 650.f);
    const auto result = codeEditor_.Draw("##HLSLBody", n.hlslCode, symbols,
                                         graphId_ + ":" + std::to_string(n.id), height);
    if (result.activated) {
        editBefore_ = before;
        editing_ = true;
    }
    if (result.deactivated)
        EndEdit();
    if (result.changed && !result.activated && !result.deactivated && !editing_)
        Record(before);
    ImGui::TextDisabled("%d行 %d列 / Ctrl+Space:補完 / Tab:インデント", result.line, result.column);
    if (ImGui::Button("コードをコンパイル検証"))
        Compile();
#else
    (void)n;
#endif
}
void E::OpenError(const Diagnostic& error) {
    if (error.nodeId)
        FocusNode(error.nodeId);
    const auto* n = FindNode(error.nodeId);
    if (n && n->type == T::CustomHLSL) {
        SetEditMode(EditMode::Advanced);
        advancedTab_ = 1;
        selectAdvancedTab_ = true;
        codeEditor_.RequestLine((std::max)(1, error.line - 1));
    } else if (mode_ == EditMode::Simple)
        SetEditMode(EditMode::Nodes);
}
void E::DrawAdvancedTools() {
#ifdef USE_IMGUI
    ImGui::TextUnformatted("コンパイルと描画の診断");
    unsigned bytes = 0, images = 0;
    for (const auto& n : nodes_) {
        if (IsParameter(n.type) && n.type != T::TextureReference && !n.internalLiteral)
            bytes += 16;
        images += n.type == T::TextureReference;
    }
    ImGui::Text("公開バッファ %u / 256 bytes / 画像 %u / 8 / ノード %zu / 512", bytes, images,
                nodes_.size());
    if (ImGui::Button("全ステージを検証"))
        Compile();
    ImGui::SameLine();
    if (ImGui::Button("生成HLSLを更新"))
        Validate();
    if (!status_.empty())
        ImGui::TextWrapped("%s", status_.c_str());
    if (ImGui::CollapsingHeader("サブグラフの使用箇所", ImGuiTreeNodeFlags_DefaultOpen)) {
        std::filesystem::path file = path_;
        if (selection_.size() == 1) {
            const auto* selected = FindNode(*selection_.begin());
            if (selected && selected->type == T::Subgraph)
                file = Path(selected->subgraphPath);
        }
        if (!file.empty()) {
            ImGui::TextWrapped("対象: %s", Text(file).c_str());
            if (ImGui::Button("使用箇所を検索"))
                usages_ = FindSubgraphUsages(file);
            for (size_t i = 0; i < usages_.size(); ++i) {
                const auto& usage = usages_[i];
                ImGui::PushID(static_cast<int>(i));
                const auto label =
                    (usage.unsaved ? "● " : "") + Text(usage.path) + " / " + usage.name;
                if (ImGui::Selectable(label.c_str())) {
                    if (usage.path.empty())
                        FocusNode(usage.nodeId);
                    else {
                        linkPath_ = usage.path;
                        linkFocusNode_ = usage.nodeId;
                        openLinkRequested_ = true;
                    }
                }
                ImGui::PopID();
            }
        }
    }
    if (graphics_) {
        auto& renderer = graphics_->Renderer();
        if (ImGui::CollapsingHeader("直近の描画処理・GPU時間", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::TextDisabled(
                "直近に描画したビューの結果です。材質プレビューの処理も含まれます。");
            if (ImGui::BeginTable("RenderPassTimes", 3,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
                ImGui::TableSetupColumn("処理");
                ImGui::TableSetupColumn("CPU ms");
                ImGui::TableSetupColumn("GPU ms");
                ImGui::TableHeadersRow();
                for (const auto& p : renderer.Statistics()) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(p.name.c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%.3f", p.cpuMilliseconds);
                    ImGui::TableNextColumn();
                    if (p.gpuMilliseconds >= 0)
                        ImGui::Text("%.3f", p.gpuMilliseconds);
                    else
                        ImGui::TextUnformatted("--");
                }
                ImGui::EndTable();
            }
        }
        if (ImGui::CollapsingHeader("描画リソース・画像")) {
            ImGui::Text("管理画像 %.1f MiB", renderer.Device().resources.Bytes() / 1048576.);
            for (const auto& [name, texture] : renderer.Device().resources.Textures()) {
                const auto label = name + " (" + std::to_string(texture->desc.width) + " x " +
                                   std::to_string(texture->desc.height) + ")";
                if (ImGui::Selectable(label.c_str()))
                    renderer.SelectPreview(name);
            }
            if (ImGui::Button("描画機能ウィンドウを見る")) {
                if (auto* window = ImGui::FindWindowByName("描画機能###Render Features")) {
                    ImGui::FocusWindow(window);
                    if (window->DockNode && window->DockNode->TabBar)
                        window->DockNode->TabBar->NextSelectedTabId = window->TabId;
                }
            }
        }
        for (const auto& s : renderer.Status())
            if (!s.available || !s.message.empty())
                ImGui::TextWrapped("%s: %s", s.name.c_str(), s.message.c_str());
    }
    ImGui::Separator();
    ImGui::TextWrapped(
        "C++のRender Featureは独自の描画先・パイプライン・複数パスを追加できます。C++変更はVisual Studioで再ビルドします。");
    if (ImGui::Button("描画拡張APIの手順を開く")) {
        auto path = std::filesystem::absolute("Source/Rendering/RenderFeatures.md");
        ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
#endif
}
