#include "MaterialAssetService.h"
#include "AssetManager.h"
#include "Material.h"
#include "Graphics.h"
#include "ShaderGraphEditor.h"
#include "ShaderGraphCompiler.h"
#include <sstream>
#include "VisualScriptAuthoring.h"
#include <fstream>
namespace {
std::filesystem::path Path(const std::string& s) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
std::string Text(const std::filesystem::path& p) {
    auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
bool Read(const std::string& file, std::string& text, std::string& error) {
    std::error_code ec;
    if (std::filesystem::file_size(Path(file), ec) > 4u * 1024u * 1024u || ec) {
        error = "材質ファイルを読み込めません: " + file;
        return false;
    }
    return VisualScriptAuthoring::ReadText(file, text, error);
}
} // namespace
bool MaterialAssetService::ResolveShader(const MaterialAsset& data, std::string& shader,
                                         std::string& error) {
    if (!graphics_ || !graphics_->GetShaderManager()) {
        error = "描画環境が必要です。";
        return false;
    }
    if (data.shaderGraphGuid.empty()) {
        shader = data.shaderName;
        if (!graphics_->GetShaderManager()->GetMaterialPipelineState(shader)) {
            error = "登録されたシェーダーがありません: " + shader;
            return false;
        }
        return true;
    }
    auto& cache = graphs_[data.shaderGraphGuid];
    const auto now = std::chrono::steady_clock::now();
    if (now - cache.checked < std::chrono::milliseconds(500) && !cache.name.empty() &&
        graphics_->GetShaderManager()->GetMaterialPipelineState(cache.name)) {
        if (!cache.error.empty()) {
            error = cache.error;
            return false;
        }
        shader = cache.name;
        error.clear();
        return true;
    }
    cache.checked = now;
    error.clear();
    struct RememberError {
        Graph& cache;
        std::string& error;
        ~RememberError() {
            cache.error = error;
        }
    } remember{cache, error};
    const auto* record = assets_->FindAsset(data.shaderGraphGuid);
    if (!record || record->type != AssetType::ShaderGraph) {
        error = "材質のシェーダーグラフが見つかりません。";
        return false;
    }
    const auto path = record->filePath;
    std::string text;
    if (!Read(path, text, error))
        return false;
    ShaderGraphEditor graph;
    graph.Initialize(graphics_);
    graph.SetAssets(assets_);
    if (!graph.LoadGraph(Path(path)) ||
        graph.GetSettings().domain == ShaderGraphEditor::Domain::Function ||
        graph.GetSettings().domain == ShaderGraphEditor::Domain::PostProcess) {
        error = "モデル用のシェーダーグラフが必要です。 " + graph.Status();
        return false;
    }
    const auto revision = VisualScriptAuthoring::TextRevision(text + graph.ExternalRevision());
    if (cache.revision != revision ||
        !graphics_->GetShaderManager()->GetMaterialPipelineState(cache.name)) {
        const std::string name = graph.graphName_.data();
        auto* shaders = graphics_->GetShaderManager();
        auto definition = shaders->MaterialDefinitionPath(name);
        if (definition.empty()) {
            if (shaders->GetMaterialPipelineState(name)) {
                error = "同名のコードシェーダーが登録されています。グラフ名を変更してください。";
                return false;
            }
            definition = Path(path).parent_path() / Path(name + ".shader.json");
        }
        const auto directory = definition.parent_path();
        std::map<std::filesystem::path, std::string> writes, backups;
        std::vector<ShaderGraphEditor::Diagnostic> issues;
        writes[directory / Path(name + ".generated.VS.hlsl")] =
            ShaderGraphCompiler::Generate(graph, ShaderGraphCompiler::Stage::Vertex, issues);
        writes[directory / Path(name + ".generated.PS.hlsl")] =
            ShaderGraphCompiler::Generate(graph, ShaderGraphCompiler::Stage::Pixel, issues);
        writes[directory / Path(name + ".generated.Shadow.PS.hlsl")] =
            ShaderGraphCompiler::Generate(graph, ShaderGraphCompiler::Stage::ShadowPixel, issues);
        if (!issues.empty()) {
            error = issues.front().message;
            return false;
        }
        writes[definition] = graph.ShaderDefinition(directory);
        std::vector<std::filesystem::path> changed;
        const auto rollback = [&]() {
            for (const auto& file : changed) {
                std::string ignored;
                std::error_code ec;
                if (backups.contains(file))
                    VisualScriptAuthoring::WriteText(Text(file), backups.at(file), ignored);
                else
                    std::filesystem::remove(file, ec);
            }
        };
        for (const auto& [file, source] : writes) {
            std::string previous, ignored;
            if (VisualScriptAuthoring::ReadText(Text(file), previous, ignored)) {
                backups[file] = previous;
                if (previous == source)
                    continue;
            }
            if (!VisualScriptAuthoring::WriteText(Text(file), source, error)) {
                rollback();
                return false;
            }
            changed.push_back(file);
        }
        std::ostringstream log;
        if (!shaders->LoadShaderDefinition(definition, log, true)) {
            error = log.str() + shaders->GetLastError();
            rollback();
            return false;
        }
        cache.revision = revision;
        cache.name = name;
        cache.error.clear();
    }
    shader = cache.name;
    return true;
}
bool MaterialAssetService::Reload(const std::shared_ptr<MaterialAssetSource>& source) {
    try {
        const auto* record = assets_->FindAsset(source->guid);
        std::string text, error;
        if (!record || record->type != AssetType::Material ||
            !Read(record->filePath, text, error)) {
            source->error = error.empty() ? "材質アセットが見つかりません: " + source->guid : error;
            ++source->generation;
            return false;
        }
        MaterialAsset data;
        if (!MaterialAsset::Read(text, data, error)) {
            source->error = error;
            ++source->generation;
            return false;
        }
        std::string shader;
        if (!ResolveShader(data, shader, error)) {
            source->error = error;
            ++source->generation;
            return false;
        }
        const auto revision = VisualScriptAuthoring::TextRevision(text);
        if (source->revision != revision || source->shaderName != shader ||
            !source->error.empty()) {
            source->data = std::move(data);
            source->shaderName = shader;
            source->revision = revision;
            source->error.clear();
            ++source->generation;
        }
        return true;
    } catch (const std::exception& failure) {
        source->error = failure.what();
        ++source->generation;
        return false;
    }
}
std::shared_ptr<MaterialAssetSource> MaterialAssetService::Source(const std::string& guid,
                                                                  std::string& error) {
    auto it = sources_.find(guid);
    if (it == sources_.end()) {
        auto source = std::make_shared<MaterialAssetSource>();
        source->guid = guid;
        it = sources_.emplace(guid, source).first;
        Reload(source);
    }
    error = it->second->error;
    return it->second;
}
std::shared_ptr<Material> MaterialAssetService::Instantiate(const std::string& guid,
                                                            std::string& error) {
    auto source = Source(guid, error);
    auto material = std::make_shared<Material>(graphics_ ? graphics_->GetShaderManager() : nullptr,
                                               source->shaderName);
    material->BindAsset(source);
    return material;
}
bool MaterialAssetService::Save(const std::string& path, const MaterialAsset& data,
                                const std::string& expected, std::string& guid,
                                std::string& error) {
    try {
        MaterialAsset validated;
        if (!MaterialAsset::Read(data.Serialize(), validated, error))
            return false;
        if (!assets_->IsAssetPathAllowed(path) || Path(path).extension() != L".material") {
            error = "Resources内の.materialへ保存してください。";
            return false;
        }
        std::error_code ec;
        const bool exists = std::filesystem::exists(Path(path), ec);
        std::string previous;
        if (ec ||
            (exists && (expected.empty() || !Read(path, previous, error) ||
                        VisualScriptAuthoring::TextRevision(previous) != expected)) ||
            (!exists && !expected.empty())) {
            error =
                "材質に外部変更・削除、または同名ファイルがあります。再読み込みか別名保存を行ってください。";
            return false;
        }
        std::string shader;
        if (!ResolveShader(validated, shader, error))
            return false;
        const auto serialized = validated.Serialize();
        if (serialized != previous && !VisualScriptAuthoring::WriteText(path, serialized, error))
            return false;
        guid = assets_->Import(path, AssetType::Material, &error);
        if (guid.empty()) {
            std::string ignored;
            if (exists)
                VisualScriptAuthoring::WriteText(path, previous, ignored);
            else
                std::filesystem::remove(Path(path), ec);
            return false;
        }
        if (auto i = sources_.find(guid); i != sources_.end())
            Reload(i->second);
        error.clear();
        return true;
    } catch (const std::exception& failure) {
        error = failure.what();
        return false;
    }
}
void MaterialAssetService::Refresh(bool force) {
    const auto now = std::chrono::steady_clock::now();
    if (!force && now < nextPoll_)
        return;
    if (force)
        for (auto& [key, cache] : graphs_) {
            (void)key;
            cache.checked = {};
        }
    nextPoll_ = now + std::chrono::seconds(1);
    for (auto& [id, source] : sources_) {
        (void)id;
        Reload(source);
    }
}

std::vector<ShaderParameterDefinition> MaterialAssetService::Parameters(const std::string& guid,
                                                                        std::string& error) {
    auto source = Source(guid, error);
    return graphics_ ? graphics_->GetShaderManager()->GetParameterDefinitions(source->shaderName)
                     : std::vector<ShaderParameterDefinition>{};
}
std::vector<ShaderTextureDefinition> MaterialAssetService::Textures(const std::string& guid,
                                                                    std::string& error) {
    auto source = Source(guid, error);
    return graphics_
               ? graphics_->GetShaderManager()->GetMaterialMetadata(source->shaderName).textures
               : std::vector<ShaderTextureDefinition>{};
}
