#include "ShaderManager.h"
#include "ShaderGraphPostFeature.h"
#include "PostEffectPasses.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "TextureManager.h"
#include "AssetManager.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <filesystem>
#include <array>
#include <cmath>
#include <cstring>
namespace Rendering {
namespace {
std::string Text(const std::filesystem::path& p) {
    auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::filesystem::path Path(const std::string& s) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
const Json& Need(const Json& j, const char* key, Json::Type type) {
    const auto* v = j.Find(key);
    if (!v || v->type != type)
        throw std::runtime_error(std::string("Invalid post-process field: ") + key);
    return *v;
}
class GraphPostFeature final : public IRenderFeature {
    bool preview_ = false;
    PostScope defaultScope_ = PostScope::Scene;
    FeatureDescription description_;
    std::filesystem::path source_;
    std::array<float, 64> defaults_{};
    struct Parameter {
        std::string id;
        unsigned offset, count;
    };
    std::vector<Parameter> parameters_;
    std::vector<ShaderTextureDefinition> textures_;

  public:
    explicit GraphPostFeature(const std::filesystem::path& path) {
        std::string text, error;
        Json root;
        if (!VisualScriptAuthoring::ReadText(Text(path), text, error) ||
            !VisualScriptJson::JsonParser(text).Parse(root, error))
            throw std::runtime_error(error);
        if (const auto* preview = root.Find("preview");
            preview && preview->type == Json::Type::Boolean)
            preview_ = preview->boolean;
        description_.id = "Graph.Post." + Need(root, "featureId", Json::Type::String).string;
        description_.name = "画面効果: " + Need(root, "name", Json::Type::String).string;
        description_.enabled = true;
        if (const auto* enabled = root.Find("enabled")) {
            if (enabled->type != Json::Type::Boolean)
                throw std::runtime_error("Invalid post enabled flag");
            description_.enabled = enabled->boolean;
        }
        if (const auto* scope = root.Find("scope")) {
            if (scope->type != Json::Type::Number || scope->number < 0 || scope->number > 2 ||
                std::floor(scope->number) != scope->number)
                throw std::runtime_error("Invalid post scope");
            defaultScope_ = static_cast<PostScope>(static_cast<int>(scope->number));
        }
        source_ = path.parent_path() / Path(Need(root, "computeShader", Json::Type::String).string);
        for (const auto& p : Need(root, "parameters", Json::Type::Array).array) {
            const auto id = Need(p, "id", Json::Type::String).string;
            auto name = Need(p, "name", Json::Type::String).string;
            if (const auto* display = p.Find("displayName");
                display && display->type == Json::Type::String)
                name = display->string;
            const auto type = Need(p, "type", Json::Type::String).string;
            const auto offset = Need(p, "offset", Json::Type::Number).number;
            unsigned count = type == "float" ? 1 : type == "float2" ? 2 : type == "float3" ? 3 : 4;
            if (offset < 0 || offset > 240 || std::floor(offset) != offset ||
                static_cast<unsigned>(offset) % 16)
                throw std::runtime_error("Invalid post parameter offset");
            const auto* values = p.Find("default");
            if (!values)
                throw std::runtime_error("Missing post defaults");
            ShaderParameterPresentation ui;
            std::string uiError;
            if (!ShaderParameterUI::Read(p.Find("ui"), ui, uiError))
                throw std::runtime_error(uiError);
            const bool toggle = ui.control == ShaderParameterPresentation::Control::Toggle;
            const double minimum = toggle ? 0 : ui.range ? ui.minimum : -1000000;
            const double maximum = toggle ? 1 : ui.range ? ui.maximum : 1000000;
            const unsigned index = static_cast<unsigned>(offset) / 4;
            for (unsigned i = 0; i < count; ++i) {
                double v = 0;
                if (values->type == Json::Type::Number)
                    v = values->number;
                else if (values->type == Json::Type::Array && i < values->array.size() &&
                         values->array[i].type == Json::Type::Number)
                    v = values->array[i].number;
                else
                    throw std::runtime_error("Invalid post defaults");
                defaults_[index + i] = static_cast<float>(v);
                description_.parameters.push_back(
                    {id + "." + std::to_string(i),
                     count == 1
                         ? name
                         : name + "." + std::string(1, (type == "color" ? "RGBA" : "XYZW")[i]),
                     v, minimum, maximum, toggle});
            }
            parameters_.push_back({id, index, count});
        }
        const auto& textures = Need(root, "textures", Json::Type::Array);
        if (textures.array.size() > 8)
            throw std::runtime_error("Too many post textures");
        for (const auto& t : textures.array) {
            const auto slot = Need(t, "slot", Json::Type::Number).number;
            if (slot < 0 || slot >= 8 || std::floor(slot) != slot)
                throw std::runtime_error("Invalid post texture slot");
            textures_.push_back({Need(t, "id", Json::Type::String).string,
                                 Need(t, "name", Json::Type::String).string,
                                 Need(t, "guid", Json::Type::String).string,
                                 Need(t, "srgb", Json::Type::Boolean).boolean,
                                 static_cast<uint32_t>(slot)});
        }
    }
    bool EditorPreviewOnly() const override {
        return preview_;
    }
    bool IsScreenEffect() const override {
        return true;
    }
    FeatureDescription Describe() const override {
        return description_;
    }
    void Initialize(RenderDevice& device) override {
        auto program = device.shaders.Load(Text(source_), L"cs_6_0");
        if (!program.code)
            throw std::runtime_error(program.error);
    }
    void Build(RenderDevice& device, RenderGraph& graph, RenderView& view,
               const FeatureSettings& settings) override {
        if (settings.postWeight <= 0)
            return;
        const auto scope = settings.postScopeOverride ? settings.postScope : defaultScope_;
        const auto name =
            description_.id + (settings.postInstance.empty() ? "" : "." + settings.postInstance);
        const auto resourceName =
            settings.postInstance.empty() ? name : "Post.Instance." + settings.postInstance;
        const auto input =
            CapturePostInput(device, graph, view, scope, resourceName + "." + view.key);
        const auto original = settings.postOriginal
                                  ? PostInput{settings.postOriginal, settings.postOriginalId}
                                  : input;
        auto shader = device.shaders.Load(Text(source_), L"cs_6_0");
        if (!shader.code)
            throw std::runtime_error(shader.error);
        D3D12_DESCRIPTOR_RANGE ranges[5]{{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, 0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 8, 7, 0, 0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 2, 0, 0}};
        D3D12_ROOT_PARAMETER parameters[10]{};
        for (int i = 0; i < 4; ++i) {
            parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[i].DescriptorTable = {1, &ranges[i]};
        }
        parameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[4].Descriptor = {3, 0};
        parameters[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[5].Descriptor = {0, 0};
        parameters[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[6].Constants = {5, 0, 12};
        parameters[7].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[7].Constants = {6, 0, 4};
        parameters[8].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[8].DescriptorTable = {1, &ranges[4]};
        parameters[9].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[9].Constants = {8, 0, 4};
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        D3D12_ROOT_SIGNATURE_DESC rootDesc{};
        rootDesc.NumParameters = 10;
        rootDesc.pParameters = parameters;
        rootDesc.NumStaticSamplers = 1;
        rootDesc.pStaticSamplers = &sampler;
        auto root = device.pipelines.RootSignature("Graph.Post.Root", rootDesc);
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = root.Get();
        pipeline.CS = {shader.code->GetBufferPointer(), shader.code->GetBufferSize()};
        auto* pso = device.pipelines.Compute(description_.id, pipeline);
        auto desc = input.texture->desc;
        desc.format = desc.srv = DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.rtv = desc.dsv = DXGI_FORMAT_UNKNOWN;
        desc.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        auto output = device.resources.Texture(resourceName + "." + view.key, desc);
        auto id = view.Import(graph, output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, false);
        auto* textures = view.graphics->GetTextureManager();
        std::array<UINT, 4> slots;
        for (auto& slot : slots)
            slot = textures->ReserveFeatureSrv();
        const D3D12_CPU_DESCRIPTOR_HANDLE sources[]{input.texture->srvCPU, view.depth->srvCPU,
                                                    output->uavCPU, original.texture->srvCPU};
        for (int i = 0; i < 4; ++i)
            device.dx->GetDevice()->CopyDescriptorsSimple(
                1, textures->GetFeatureSrvCPU(slots[static_cast<size_t>(i)]), sources[i],
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const int white = view.graphics->LoadTexture("Resources/white.png");
        if (white < 0)
            throw std::runtime_error("Post-process fallback texture unavailable");
        std::array<int, 8> handles;
        handles.fill(white);
        auto* assets = device.legacyShaders->Assets();
        for (const auto& t : textures_) {
            if (t.guid.empty())
                continue;
            std::string error;
            const int handle = assets ? (t.srgb ? assets->LoadTexture(t.guid, &error)
                                                : assets->LoadLinearTexture(t.guid, &error))
                                      : -1;
            if (handle < 0)
                throw std::runtime_error("Post texture unresolved: " + t.guid + " " + error);
            handles[t.slot] = handle;
        }
        const auto images = textures->GraphTextureTable(handles);
        auto buffer = device.dx->AllocateDynamicBuffer(256);
        auto values = defaults_;
        for (const auto& p : parameters_)
            for (unsigned i = 0; i < p.count; ++i)
                values[p.offset + i] = static_cast<float>(
                    settings.Number(p.id + "." + std::to_string(i), values[p.offset + i]));
        std::memcpy(buffer.cpuAddress, values.data(), 256);
        auto material = device.dx->AllocateDynamicBuffer(sizeof(MaterialConstants));
        auto* m = static_cast<MaterialConstants*>(material.cpuAddress);
        *m = {};
        m->color = {1, 1, 1, 1};
        m->uvTransform = MakeIdentity4x4();
        std::array<float, 12> time{device.dx->shaderTime,
                                   device.dx->shaderDelta,
                                   0,
                                   0,
                                   view.cameraPosition.x,
                                   view.cameraPosition.y,
                                   view.cameraPosition.z,
                                   1,
                                   static_cast<float>(view.width),
                                   static_cast<float>(view.height),
                                   static_cast<float>(input.texture->desc.width),
                                   static_cast<float>(input.texture->desc.height)};
        std::array<float, 4> size{static_cast<float>(view.width), static_cast<float>(view.height),
                                  static_cast<float>(input.texture->desc.width),
                                  static_cast<float>(input.texture->desc.height)};
        const std::array<float, 4> depthParams{view.nearClip, view.farClip,
                                               view.orthographic ? 1.f : 0.f, 0};
        std::vector<ResourceUse> reads{
            {input.id, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Access::Read},
            {view.depthId, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Access::Read},
            {id, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, Access::Write}};
        if (original.id != input.id)
            reads.push_back(
                {original.id, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Access::Read});
        const auto parameterAddress = buffer.gpuAddress, materialAddress = material.gpuAddress;

        graph.AddPass(
            {name + ".Dispatch",
             PostStage(scope),
             reads,
             [=](auto* commands) {
                 ID3D12DescriptorHeap* heaps[]{textures->GetSrvHeap()};
                 commands->SetDescriptorHeaps(1, heaps);
                 commands->SetComputeRootSignature(root.Get());
                 commands->SetPipelineState(pso);
                 for (UINT i = 0; i < 3; ++i)
                     commands->SetComputeRootDescriptorTable(i,
                                                             textures->GetFeatureSrvGPU(slots[i]));
                 commands->SetComputeRootDescriptorTable(3, images);
                 commands->SetComputeRootConstantBufferView(4, parameterAddress);
                 commands->SetComputeRootConstantBufferView(5, materialAddress);
                 commands->SetComputeRoot32BitConstants(6, 12, time.data(), 0);
                 commands->SetComputeRoot32BitConstants(7, 4, size.data(), 0);
                 commands->SetComputeRootDescriptorTable(8, textures->GetFeatureSrvGPU(slots[3]));
                 commands->SetComputeRoot32BitConstants(9, 4, depthParams.data(), 0);
                 commands->Dispatch((static_cast<UINT>(size[0]) + 7) / 8,
                                    (static_cast<UINT>(size[1]) + 7) / 8, 1);
             },
             {}});
        CompositePost(device, graph, view, input, {output, id}, scope, resourceName,
                      settings.postWeight);
    }
};
} // namespace
std::shared_ptr<IRenderFeature> CreateShaderGraphPostFeature(const std::filesystem::path& path,
                                                             RenderDevice& device) {
    auto feature = std::make_shared<GraphPostFeature>(path);
    feature->Initialize(device);
    return feature;
}
bool InstallShaderGraphPostFeature(RenderPipeline& renderer, const std::filesystem::path& path,
                                   std::string& error) {
    try {
        return renderer.ReplaceFeature(std::make_unique<GraphPostFeature>(path), error);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
void LoadShaderGraphPostFeatures(RenderPipeline& renderer) {
    std::error_code ec;
    const std::filesystem::path root = "Resources";
    if (!std::filesystem::exists(root, ec))
        return;
    for (std::filesystem::recursive_directory_iterator
             it(root, std::filesystem::directory_options::skip_permission_denied, ec),
         end;
         it != end; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (it->is_regular_file() && it->path().filename().string().ends_with(".post.json")) {
            std::string error;
            if (!InstallShaderGraphPostFeature(renderer, it->path(), error))
                renderer.ReportAssetError(Text(it->path()) + ": " + error);
        }
    }
}
} // namespace Rendering
