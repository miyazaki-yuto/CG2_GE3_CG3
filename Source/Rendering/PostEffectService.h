#pragma once
#include "PostEffectData.h"
#include "RenderPipeline.h"
#include <chrono>
class AssetManager;
class Graphics;
class ShaderGraphEditor;
namespace Rendering {
struct PostEffectGraph {
    std::string guid, revision;
    std::shared_ptr<IRenderFeature> feature;
    VisualScriptJson::JsonValue definition;
};
struct PostEffectDefinition {
    std::string guid, revision;
    PostStackAsset data;
    std::map<std::string, std::shared_ptr<PostEffectGraph>> graphs;
};
struct PostEffectParameter {
    std::string key, label;
    double value = 0, minimum = 0, maximum = 1;
    bool integer = false;
};
class PostEffectService {
  public:
    PostEffectService(AssetManager* assets, Graphics* graphics)
        : assets_(assets), graphics_(graphics) {
    }
    std::shared_ptr<PostEffectGraph> Graph(const std::string& guid, std::string& error);
    std::shared_ptr<PostEffectDefinition> Load(const std::string& guid, std::string& error);
    bool Save(const std::string& path, const PostStackAsset& data, const std::string& revision,
              std::string& guid, std::string& error);
    std::vector<PostEffectParameter> Parameters(const PostEffectDefinition& asset) const;
    bool ResolveParameter(const PostEffectDefinition& asset, const std::string& key,
                          PostEffectParameter& out, std::string& error) const;
    void Build(const PostEffectDefinition& asset, RenderGraph& graph, RenderView& view,
               float strength, PostScope scope, const std::string& instance,
               const std::map<std::string, double>& overrides = {});
    const std::vector<std::pair<std::string, std::string>>& Candidates();
    void InstallAssets();
    void Refresh();

  private:
    AssetManager* assets_;
    Graphics* graphics_;
    uint64_t installedRevision_ = ~0ull;
    struct GraphCache {
        std::shared_ptr<PostEffectGraph> graph;
        std::string error, sourceRevision;
        std::shared_ptr<ShaderGraphEditor> document;
        std::chrono::steady_clock::time_point checked{};
    };
    std::map<std::string, GraphCache> graphs_;
    struct DefinitionCache {
        std::shared_ptr<PostEffectDefinition> value;
        std::string error;
        std::chrono::steady_clock::time_point checked{};
        uint64_t assetsRevision = ~0ull;
    };
    std::map<std::string, DefinitionCache> definitions_;
    std::shared_ptr<PostEffectDefinition> LoadUncached(const std::string& guid, std::string& error);
    std::vector<std::pair<std::string, std::string>> candidates_;
    std::chrono::steady_clock::time_point catalogChecked_{};
    uint64_t catalogRevision_ = ~0ull;
};
} // namespace Rendering
