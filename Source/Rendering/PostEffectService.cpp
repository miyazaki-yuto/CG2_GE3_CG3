#include "PostEffectService.h"
#include "PostEffectPasses.h"
#include "ShaderGraphPostFeature.h"
#include "ShaderGraphEditor.h"
#include "AssetManager.h"
#include "Graphics.h"
#include "VisualScriptAuthoring.h"
#include <filesystem>
#include <cmath>
namespace {
using J = VisualScriptJson::JsonValue;
std::filesystem::path Path(const std::string& text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}
std::string Text(const std::filesystem::path& path) {
    const auto s = path.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::filesystem::path CacheKey(std::string revision) {
    std::replace(revision.begin(), revision.end(), ':', '_');
    return Path(revision);
}
bool Read(const std::string& path, std::string& text, std::string& error) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(Path(path), ec);
    if (ec || size > 4u * 1024u * 1024u) {
        error = "画面効果ファイルを読み込めません: " + path;
        return false;
    }
    return VisualScriptAuthoring::ReadText(path, text, error);
}
class StackFeature final : public Rendering::IRenderFeature {
    Rendering::PostEffectService* service_;
    std::string guid_, name_;

  public:
    StackFeature(Rendering::PostEffectService* service, std::string guid, std::string name)
        : service_(service), guid_(std::move(guid)), name_(std::move(name)) {
    }
    bool IsScreenEffect() const override {
        return true;
    }
    Rendering::FeatureDescription Describe() const override {
        return {"Post.Stack." + guid_, "画面効果セット: " + name_, false, {}};
    }
    void Build(Rendering::RenderDevice&, Rendering::RenderGraph& graph, Rendering::RenderView& view,
               const Rendering::FeatureSettings&) override {
        std::string error;
        auto asset = service_->Load(guid_, error);
        if (!asset)
            throw std::runtime_error(error);
        service_->Build(*asset, graph, view, 1, asset->data.scope, "Stack." + guid_);
    }
};
} // namespace
namespace Rendering {
std::shared_ptr<PostEffectGraph> PostEffectService::Graph(const std::string& guid,
                                                          std::string& error) {
    auto& cached = graphs_[guid];
    const auto now = std::chrono::steady_clock::now();
    if (now - cached.checked < std::chrono::milliseconds(500)) {
        error = cached.error;
        return error.empty() ? cached.graph : nullptr;
    }
    cached.checked = now;
    const auto fail = [&](const std::string& issue) -> std::shared_ptr<PostEffectGraph> {
        cached.error = error = issue;
        return {};
    };
    try {
        const auto* record = assets_ ? assets_->FindAsset(guid) : nullptr;
        std::string source;
        if (!record || record->type != AssetType::ShaderGraph ||
            !Read(record->filePath, source, error))
            return fail(error.empty() ? "画面効果グラフが見つかりません: " + guid : error);
        if (!graphics_)
            return fail("描画環境が必要です。");
        const auto sourceRevision = VisualScriptAuthoring::TextRevision(source);
        if (!cached.document || cached.sourceRevision != sourceRevision) {
            auto document = std::make_shared<ShaderGraphEditor>();
            document->Initialize(graphics_);
            document->SetAssets(assets_);
            if (!document->LoadGraph(Path(record->filePath)) ||
                document->GetSettings().domain != ShaderGraphEditor::Domain::PostProcess)
                return fail("画面効果用のシェーダーグラフが必要です。 " + document->Status());
            cached.document = std::move(document);
            cached.sourceRevision = sourceRevision;
        }
        auto& graph = *cached.document;
        const auto revision =
            VisualScriptAuthoring::TextRevision(source + graph.ExternalRevision());
        if (cached.graph && cached.graph->revision == revision) {
            cached.error.clear();
            error.clear();
            return cached.graph;
        }
        const auto directory = std::filesystem::absolute(".local/PostGraphs") /
                               CacheKey(VisualScriptAuthoring::TextRevision(guid)) /
                               CacheKey(revision);
        const std::string name = graph.graphName_.data();
        const auto cs = graph.GenerateComputeShader(error);
        if (!error.empty() || cs.empty())
            return fail(error);
        const auto definition = graph.ShaderDefinition(directory);
        if (!VisualScriptAuthoring::WriteText(Text(directory / Path(name + ".generated.CS.hlsl")),
                                              cs, error) ||
            !VisualScriptAuthoring::WriteText(Text(directory / Path(name + ".post.json")),
                                              definition, error))
            return fail(error);
        auto result = std::make_shared<PostEffectGraph>();
        result->guid = guid;
        result->revision = revision;
        if (!VisualScriptJson::JsonParser(definition).Parse(result->definition, error))
            return fail(error);
        result->feature = CreateShaderGraphPostFeature(directory / Path(name + ".post.json"),
                                                       graphics_->Renderer().Device());
        cached.graph = result;
        cached.error.clear();
        error.clear();
        return result;
    } catch (const std::exception& issue) {
        return fail(issue.what());
    }
}
std::shared_ptr<PostEffectDefinition> PostEffectService::Load(const std::string& guid,
                                                              std::string& error) {
    auto& cached = definitions_[guid];
    const auto now = std::chrono::steady_clock::now();
    const auto revision = assets_ ? assets_->GetRevision() : 0;
    if (cached.assetsRevision == revision &&
        now - cached.checked < std::chrono::milliseconds(500)) {
        error = cached.error;
        return cached.value;
    }
    cached.checked = now;
    cached.assetsRevision = revision;
    cached.value = LoadUncached(guid, cached.error);
    error = cached.error;
    return cached.value;
}
std::shared_ptr<PostEffectDefinition> PostEffectService::LoadUncached(const std::string& guid,
                                                                      std::string& error) {
    const auto* record = assets_ ? assets_->FindAsset(guid) : nullptr;
    if (!record) {
        error = "画面効果のアセットが見つかりません: " + guid;
        return {};
    }
    auto result = std::make_shared<PostEffectDefinition>();
    result->guid = guid;
    if (record->type == AssetType::ShaderGraph)
        result->data.entries.push_back({"graph", guid, true, 1, {}});
    else if (record->type == AssetType::PostStack) {
        std::string source;
        if (!Read(record->filePath, source, error) ||
            !PostStackAsset::Read(source, result->data, error))
            return {};
        result->revision = VisualScriptAuthoring::TextRevision(source);
    } else {
        error = "画面効果グラフか画面効果セットを指定してください。";
        return {};
    }
    for (const auto& entry : result->data.entries) {
        auto graph = Graph(entry.graph, error);
        if (!graph)
            return {};
        result->graphs[entry.graph] = graph;
        result->revision += graph->revision;
        const auto description = graph->feature->Describe();
        for (const auto& [key, value] : entry.parameters) {
            auto p = std::find_if(description.parameters.begin(), description.parameters.end(),
                                  [&](const auto& v) { return v.name == key; });
            if (p == description.parameters.end() || !std::isfinite(value) || value < p->minimum ||
                value > p->maximum || (p->integer && std::floor(value) != value)) {
                error = "セットのパラメーターが存在しないか、型・範囲が変わっています: " + key;
                return {};
            }
        }
    }
    if (record->type == AssetType::ShaderGraph) {
        const auto* scope = result->graphs.at(guid)->definition.Find("scope");
        if (scope)
            result->data.scope = static_cast<PostScope>(static_cast<int>(scope->number));
    }
    error.clear();
    return result;
}
bool PostEffectService::Save(const std::string& path, const PostStackAsset& data,
                             const std::string& revision, std::string& guid, std::string& error) {
    try {
        PostStackAsset validated;
        if (!PostStackAsset::Read(data.Serialize(), validated, error))
            return false;
        if (!assets_->IsAssetPathAllowed(path) || Path(path).extension() != L".poststack") {
            error = "Resources内の.poststackへ保存してください。";
            return false;
        }
        for (const auto& entry : data.entries) {
            auto graph = Graph(entry.graph, error);
            if (!graph)
                return false;
            const auto d = graph->feature->Describe();
            for (const auto& [key, value] : entry.parameters) {
                const auto found = std::find_if(d.parameters.begin(), d.parameters.end(),
                                                [&](const auto& p) { return p.name == key; });
                if (found == d.parameters.end() || value < found->minimum ||
                    value > found->maximum || (found->integer && std::floor(value) != value)) {
                    error = "無効な画面効果パラメーター: " + key;
                    return false;
                }
            }
        }
        std::error_code ec;
        const bool exists = std::filesystem::exists(Path(path), ec);
        std::string previous;
        if (ec ||
            (exists && (revision.empty() || !Read(path, previous, error) ||
                        VisualScriptAuthoring::TextRevision(previous) != revision)) ||
            (!exists && !revision.empty())) {
            error =
                "画面効果セットに外部変更・削除・同名ファイルがあります。再読み込みか別名保存を行ってください。";
            return false;
        }
        const auto text = data.Serialize();
        if (text != previous && !VisualScriptAuthoring::WriteText(path, text, error))
            return false;
        guid = assets_->Import(path, AssetType::PostStack, &error);
        if (guid.empty()) {
            std::string ignored;
            if (exists)
                VisualScriptAuthoring::WriteText(path, previous, ignored);
            else
                std::filesystem::remove(Path(path), ec);
            return false;
        }
        installedRevision_ = ~0ull;
        error.clear();
        return true;
    } catch (const std::exception& issue) {
        error = issue.what();
        return false;
    }
}
std::vector<PostEffectParameter> PostEffectService::Parameters(
    const PostEffectDefinition& asset) const {
    std::vector<PostEffectParameter> result;
    const bool single = asset.data.entries.size() == 1 && asset.data.entries[0].id == "graph";
    for (size_t index = 0; index < asset.data.entries.size(); ++index) {
        const auto& entry = asset.data.entries[index];
        auto graph = asset.graphs.find(entry.graph);
        if (graph == asset.graphs.end())
            continue;
        for (const auto& p : graph->second->feature->Describe().parameters) {
            auto value = entry.parameters.find(p.name);
            result.push_back({single ? p.name : entry.id + "/" + p.name,
                              (single ? "" : std::to_string(index + 1) + " ") + p.label,
                              value == entry.parameters.end() ? p.value : value->second, p.minimum,
                              p.maximum, p.integer});
        }
    }
    return result;
}
bool PostEffectService::ResolveParameter(const PostEffectDefinition& asset, const std::string& key,
                                         PostEffectParameter& out, std::string& error) const {
    std::vector<PostEffectParameter> matches;
    for (const auto& p : Parameters(asset)) {
        const auto slash = p.key.find('/');
        const auto shortKey = slash == std::string::npos ? p.key : p.key.substr(slash + 1);
        if (p.key == key || shortKey == key || shortKey == key + ".0" || p.label == key ||
            (slash != std::string::npos && p.label.substr(p.label.find(' ') + 1) == key))
            matches.push_back(p);
    }
    if (matches.size() != 1) {
        error = matches.empty()
                    ? "画面効果の項目が見つかりません: " + key
                    : "同じ項目が複数あります。セットの項目IDも指定してください: " + key;
        return false;
    }
    out = matches[0];
    error.clear();
    return true;
}
void PostEffectService::Build(const PostEffectDefinition& asset, RenderGraph& graph,
                              RenderView& view, float strength, PostScope scope,
                              const std::string& instance,
                              const std::map<std::string, double>& overrides) {
    if (strength <= 0)
        return;
    const auto original = CapturePostInput(graphics_->Renderer().Device(), graph, view, scope,
                                           instance + "." + view.key + ".Original", true);
    const bool single = asset.data.entries.size() == 1 && asset.data.entries[0].id == "graph";
    size_t pass = 0;
    for (const auto& entry : asset.data.entries) {
        const auto slot = pass++;
        if (!entry.enabled || entry.strength <= 0)
            continue;
        auto g = asset.graphs.at(entry.graph);
        FeatureSettings settings;
        settings.postScope = scope;
        settings.postScopeOverride = true;
        settings.postWeight = std::clamp(strength * entry.strength, 0.f, 1.f);
        settings.postInstance = instance + ".Pass" + std::to_string(slot);
        settings.postOriginal = original.texture;
        settings.postOriginalId = original.id;
        for (const auto& p : g->feature->Describe().parameters)
            settings.parameters[p.name] = p.value;
        for (const auto& [key, value] : entry.parameters)
            settings.parameters[key] = value;
        for (const auto& [key, value] : overrides) {
            const auto prefix = entry.id + "/";
            if (single)
                settings.parameters[key] = value;
            else if (key.starts_with(prefix))
                settings.parameters[key.substr(prefix.size())] = value;
        }
        g->feature->Build(graphics_->Renderer().Device(), graph, view, settings);
    }
}
const std::vector<std::pair<std::string, std::string>>& PostEffectService::Candidates() {
    const auto now = std::chrono::steady_clock::now();
    if (assets_ && (catalogRevision_ != assets_->GetRevision() ||
                    now - catalogChecked_ >= std::chrono::milliseconds(500))) {
        catalogRevision_ = assets_->GetRevision();
        catalogChecked_ = now;
        candidates_.clear();
        for (auto type : {AssetType::PostStack, AssetType::ShaderGraph})
            for (const auto& a : assets_->GetAssets(type)) {
                if (type == AssetType::ShaderGraph) {
                    std::string text, error;
                    J json;
                    if (!Read(a.filePath, text, error) ||
                        !VisualScriptJson::JsonParser(text).Parse(json, error))
                        continue;
                    const auto* settings = json.Find("settings");
                    const auto* domain = settings ? settings->Find("domain") : nullptr;
                    if (!domain || domain->type != J::Type::Number || domain->number != 2)
                        continue;
                }
                candidates_.push_back({a.guid, a.filePath});
            }
    }
    return candidates_;
}
void PostEffectService::InstallAssets() {
    if (!graphics_ || !assets_ || installedRevision_ == assets_->GetRevision())
        return;
    installedRevision_ = assets_->GetRevision();
    for (const auto& asset : assets_->GetAssets(AssetType::PostStack)) {
        const auto id = "Post.Stack." + asset.guid;
        if (graphics_->Renderer().HasFeature(id))
            continue;
        std::string error;
        if (!graphics_->Renderer().RegisterFeature(
                std::make_unique<StackFeature>(this, asset.guid, Text(Path(asset.filePath).stem())),
                &error))
            graphics_->Renderer().ReportAssetError(error);
    }
}
void PostEffectService::Refresh() {
    catalogChecked_ = {};
    for (auto& [key, cached] : definitions_) {
        (void)key;
        cached.checked = {};
    }
    for (auto& [key, cached] : graphs_) {
        (void)key;
        cached.checked = {};
    }
    InstallAssets();
}
} // namespace Rendering
