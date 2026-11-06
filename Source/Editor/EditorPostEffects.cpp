#include "EditorPostEffects.h"
#include "AssetManager.h"
#include "AssetCatalog.h"
#include "Graphics.h"
#include "TeamWorkspace.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <cmath>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
namespace {
using namespace Rendering;
class DraftFeature final : public IRenderFeature {
    PostEffectService* service_;
    std::string id_;
    std::shared_ptr<std::shared_ptr<PostEffectDefinition>> data_;

  public:
    DraftFeature(PostEffectService* s, std::string id,
                 std::shared_ptr<std::shared_ptr<PostEffectDefinition>> d)
        : service_(s), id_(std::move(id)), data_(std::move(d)) {
    }
    bool EditorPreviewOnly() const override {
        return true;
    }
    bool IsScreenEffect() const override {
        return true;
    }
    FeatureDescription Describe() const override {
        return {id_, "画面効果セットのプレビュー", false, {}};
    }
    void Build(RenderDevice&, RenderGraph& graph, RenderView& view,
               const FeatureSettings&) override {
        if (*data_)
            service_->Build(**data_, graph, view, 1, (*data_)->data.scope, id_);
    }
};
} // namespace
void EditorPostEffects::Initialize(AssetManager* a, Graphics* g) {
    assets_ = a;
    graphics_ = g;
    preview_.Initialize(g);
    preview_.SetAssets(a);
    preview_.SetEditMode(ShaderGraphEditor::EditMode::Simple);
    previewData_ = std::make_shared<std::shared_ptr<Rendering::PostEffectDefinition>>();
    featureId_ = "Post.StackPreview." + TeamWorkspace::NewIdentity();
    std::string error;
    if (g && !g->Renderer().RegisterFeature(
                 std::make_unique<DraftFeature>(&a->Effects(), featureId_, previewData_), &error))
        error_ = error;
}
bool EditorPostEffects::Load(const std::string& guid, std::string& error) {
    const auto* asset = assets_ ? assets_->FindAsset(guid) : nullptr;
    std::string text;
    Rendering::PostStackAsset data;
    if (!asset || asset->type != AssetType::PostStack) {
        error = "画面効果セットがありません。";
        return false;
    }
    if (!VisualScriptAuthoring::ReadText(asset->filePath, text, error) ||
        !Rendering::PostStackAsset::Read(text, data, error))
        return false;
    guid_ = guid;
    path_ = asset->filePath;
    data_ = saved_ = std::move(data);
    revision_ = VisualScriptAuthoring::TextRevision(text);
    std::snprintf(pathInput_.data(), pathInput_.size(), "%s", path_.c_str());
    undo_.clear();
    redo_.clear();
    previewRevision_.clear();
    open_ = true;
    error_.clear();
    return true;
}
bool EditorPostEffects::Open(const std::string& guid, std::string& error) {
    if (open_ && data_ != saved_) {
        pending_ = guid;
        error = "未保存の画面効果セットを保存・破棄してから切り替えてください。";
        error_ = error;
        return false;
    }
    return Load(guid, error);
}
void EditorPostEffects::New() {
    if (open_ && data_ != saved_) {
        newPending_ = true;
        error_ = "未保存のセットがあります。保存・破棄してから新規作成してください。";
        return;
    }
    data_ = saved_ = {};
    guid_.clear();
    path_.clear();
    revision_.clear();
    undo_.clear();
    redo_.clear();
    std::snprintf(pathInput_.data(), pathInput_.size(),
                  "Resources/Shaders/ScreenEffects/NewEffect.poststack");
    previewRevision_.clear();
    open_ = true;
    error_.clear();
}
bool EditorPostEffects::Save(bool copy) {
    const std::string path = pathInput_.data();
    const bool same = !path_.empty() && AssetPaths::Key(path) == AssetPaths::Key(path_);
    std::string guid;
    if (!assets_->Effects().Save(path, data_, same && !copy ? revision_ : "", guid, error_))
        return false;
    std::string text;
    if (!VisualScriptAuthoring::ReadText(path, text, error_))
        return false;
    guid_ = guid;
    path_ = path;
    revision_ = VisualScriptAuthoring::TextRevision(text);
    saved_ = data_;
    return true;
}
void EditorPostEffects::Preview() {
    auto next = std::make_shared<Rendering::PostEffectDefinition>();
    std::string error;
    if (!Rendering::PostStackAsset::Read(data_.Serialize(), next->data, error)) {
        error_ = error;
        return;
    }
    for (const auto& e : data_.entries) {
        auto g = assets_->Effects().Graph(e.graph, error);
        if (!g) {
            error_ = error;
            return;
        }
        for (const auto& [key, value] : e.parameters) {
            const auto params = g->feature->Describe().parameters;
            auto p = std::find_if(params.begin(), params.end(),
                                  [&](const auto& v) { return v.name == key; });
            if (p == params.end() || value < p->minimum || value > p->maximum) {
                error_ = "プレビューできない項目: " + key;
                return;
            }
        }
        next->graphs[e.graph] = g;
    }
    *previewData_ = next;
    preview_.SetPostPreview(featureId_);
    error_.clear();
}
void EditorPostEffects::Draw(bool locked,
                             const std::function<void(const std::string&)>& openGraph) {
#ifdef USE_IMGUI
    if (!open_)
        return;
    ImGui::SetNextWindowSize(ImVec2(820, 720), ImGuiCond_FirstUseEver);
    bool show = true;
    if (!ImGui::Begin("画面効果セット###PostEffectStack", &show)) {
        ImGui::End();
        if (!show && data_ == saved_)
            open_ = false;
        return;
    }
    ImGui::TextWrapped(
        "上から順に適用します。ここでの変更は、このセットを使うすべてのカメラ・演出の共通設定です。");
    ImGui::BeginDisabled(locked);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("###PostPath", pathInput_.data(), pathInput_.size());
    if (ImGui::Button("保存"))
        Save(false);
    ImGui::SameLine();
    if (ImGui::Button("別名保存"))
        Save(true);
    ImGui::SameLine();
    if (ImGui::Button("再読み込み") && !guid_.empty()) {
        if (data_ != saved_)
            error_ =
                "未保存の変更があります。「変更を破棄」で元に戻してから再読み込みしてください。";
        else
            Load(guid_, error_);
    }
    ImGui::SameLine();
    if (ImGui::Button("変更を破棄")) {
        data_ = saved_;
        undo_.clear();
        redo_.clear();
        error_.clear();
    }
    ImGui::BeginDisabled(undo_.empty());
    if (ImGui::Button("元に戻す")) {
        redo_.push_back(data_);
        data_ = undo_.back();
        undo_.pop_back();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(redo_.empty());
    if (ImGui::Button("やり直す")) {
        undo_.push_back(data_);
        data_ = redo_.back();
        redo_.pop_back();
    }
    ImGui::EndDisabled();
    if ((!pending_.empty() || newPending_) && data_ == saved_) {
        if (newPending_) {
            newPending_ = false;
            New();
        } else {
            const auto next = pending_;
            pending_.clear();
            Load(next, error_);
        }
    }
    const auto before = data_;
    int scope = static_cast<int>(data_.scope);
    if (ImGui::Combo("適用範囲", &scope, "ゲーム映像（HDR）\0UIの前\0ゲームUIを含む\0"))
        data_.scope = static_cast<Rendering::PostScope>(scope);
    if (ImGui::BeginCombo("効果を追加", "シェーダーグラフを選択")) {
        for (const auto& [guid, path] : assets_->Effects().Candidates()) {
            const auto* a = assets_->FindAsset(guid);
            if (a && a->type == AssetType::ShaderGraph && ImGui::Selectable(path.c_str())) {
                if (data_.entries.size() < 32)
                    data_.entries.push_back({TeamWorkspace::NewIdentity(), guid});
                else
                    error_ = "セットは32項目までです。";
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* p = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID"))
            if (p->DataSize > 1 && p->DataSize <= 129) {
                const std::string guid(static_cast<const char*>(p->Data),
                                       static_cast<size_t>(p->DataSize - 1));
                const auto* a = assets_->FindAsset(guid);
                if (a && a->type == AssetType::ShaderGraph && data_.entries.size() < 32)
                    data_.entries.push_back({TeamWorkspace::NewIdentity(), guid});
            }
        ImGui::EndDragDropTarget();
    }
    int remove = -1, from = -1, to = -1;
    for (int i = 0; i < static_cast<int>(data_.entries.size()); ++i) {
        auto& e = data_.entries[i];
        ImGui::PushID(e.id.c_str());
        const auto path = assets_->GetAssetPath(e.graph);
        const auto label = std::to_string(i + 1) + "  " + (path.empty() ? e.graph : path);
        bool expanded = ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("CG2_POST_ORDER", &i, sizeof(i));
            ImGui::TextUnformatted(label.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto* p = ImGui::AcceptDragDropPayload("CG2_POST_ORDER"))
                if (p->DataSize == sizeof(int)) {
                    from = *static_cast<const int*>(p->Data);
                    to = i;
                }
            ImGui::EndDragDropTarget();
        }
        if (expanded) {
            ImGui::Checkbox("有効", &e.enabled);
            ImGui::SameLine();
            if (ImGui::SmallButton("上へ") && i > 0) {
                from = i;
                to = i - 1;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("下へ") && i + 1 < static_cast<int>(data_.entries.size())) {
                from = i;
                to = i + 1;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("削除"))
                remove = i;
            ImGui::SameLine();
            if (ImGui::SmallButton("グラフを開く"))
                openGraph(e.graph);
            ImGui::SliderFloat("強さ", &e.strength, 0, 1, "%.4f");
            std::string issue;
            auto g = assets_->Effects().Graph(e.graph, issue);
            if (g) {
                for (const auto& p : g->feature->Describe().parameters) {
                    double v = e.parameters.contains(p.name) ? e.parameters.at(p.name) : p.value;
                    ImGui::PushID(p.name.c_str());
                    ImGui::SetNextItemWidth(180);
                    if (ImGui::InputDouble(p.label.c_str(), &v, .001, .1, "%.9g")) {
                        if (std::isfinite(v) && v >= p.minimum && v <= p.maximum &&
                            (!p.integer || std::floor(v) == v))
                            e.parameters[p.name] = v;
                        else
                            error_ = "値の範囲・型を確認してください: " + p.label;
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("戻す"))
                        e.parameters.erase(p.name);
                    ImGui::PopID();
                }
                std::string removeParameter;
                for (const auto& [key, value] : e.parameters) {
                    (void)value;
                    const auto params = g->feature->Describe().parameters;
                    if (std::none_of(params.begin(), params.end(),
                                     [&](const auto& p) { return p.name == key; })) {
                        ImGui::TextWrapped("未適用: %s（項目が削除・変更されています）",
                                           key.c_str());
                        ImGui::SameLine();
                        if (ImGui::SmallButton(("解除##" + key).c_str()))
                            removeParameter = key;
                    }
                }
                if (!removeParameter.empty())
                    e.parameters.erase(removeParameter);
            } else
                ImGui::TextWrapped("%s", issue.c_str());
        }
        ImGui::PopID();
    }
    if (remove >= 0)
        data_.entries.erase(data_.entries.begin() + remove);
    else if (from >= 0 && to >= 0 && from != to && from < static_cast<int>(data_.entries.size())) {
        auto value = data_.entries[from];
        data_.entries.erase(data_.entries.begin() + from);
        data_.entries.insert(data_.entries.begin() + to, std::move(value));
    }
    if (before != data_ && !editing_) {
        editBefore_ = before;
        editing_ = true;
    }
    if (editing_ && !ImGui::IsAnyItemActive()) {
        if (editBefore_ != data_) {
            undo_.push_back(editBefore_);
            redo_.clear();
            if (undo_.size() > 100)
                undo_.erase(undo_.begin());
        }
        editing_ = false;
    }
    ImGui::EndDisabled();
    if (locked)
        ImGui::TextDisabled("再生中は共有セットを編集できません。");
    const auto revision = data_.Serialize();
    const double now = ImGui::GetTime();
    if (revision != previewRevision_) {
        previewRevision_ = revision;
        previewDeadline_ = now + .3;
    }
    if (previewDeadline_ > 0 && now >= previewDeadline_) {
        previewDeadline_ = 0;
        Preview();
    }
    if (ImGui::Button("プレビューを更新")) {
        assets_->Effects().Refresh();
        Preview();
    }
    preview_.DrawEmbeddedPreview();
    if (data_ != saved_)
        ImGui::TextUnformatted("● 未保存");
    if (!error_.empty())
        ImGui::TextWrapped("%s", error_.c_str());
    if (!show) {
        if (data_ != saved_)
            error_ = "未保存の変更があります。保存するか変更を破棄してください。";
        else
            open_ = false;
    }
    ImGui::End();
#else
    (void)locked;
    (void)openGraph;
#endif
}
