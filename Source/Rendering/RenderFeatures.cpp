#include "RenderFeatures.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "Scene.h"
#include "LightingManager.h"
#include "TextureManager.h"
#include "RayTracingScene.h"
#include "ShaderManager.h"
#include "ModelRendererComponent.h"
#include "Model.h"
#include "Material.h"
#include "DX12Utility.h"
#include <cstddef>
#include <cmath>
#include <algorithm>
#include <stdexcept>
namespace Rendering {
FeatureDescription StandardShadowFeature::Describe() const {
    return {"Engine.Shadows", "標準シャドウ", true, {}};
}
void StandardShadowFeature::Disabled(RenderDevice&, const RenderView& view) {
    auto* lights = view.graphics->GetLightingManager();
    lights->SetDirectionalShadow(nullptr, {10, 25, 60, 120}, false, 0, {1.f / 2048, 1.f / 2048},
                                 .0015f);
    lights->SetPointShadow({}, false, 0, .1f, 1, .003f, 1.f / 1024);
}
void StandardShadowFeature::Build(RenderDevice&, RenderGraph& graph, RenderView& view,
                                  const FeatureSettings&) {
    if (view.postOnly || !view.scene.source)
        return;
    auto* graphics = view.graphics;
    auto* scene = view.scene.source;
    graph.AddPass({"Engine.ShadowMaps",
                   Stage::Shadows,
                   {{view.shadowsId, D3D12_RESOURCE_STATE_COMMON, Access::Write}},
                   [graphics, scene](auto*) {
                       for (uint32_t i = 0; i < 4; ++i) {
                           if (!graphics->BeginDirectionalShadowDraw(i))
                               break;
                           scene->RenderShadow(graphics->GetDirectionalShadowViewProjection(i));
                           graphics->EndDirectionalShadowDraw(i);
                       }
                       for (uint32_t i = 0; i < 6; ++i) {
                           if (!graphics->BeginPointShadowDraw(i))
                               break;
                           scene->RenderShadow(graphics->GetPointShadowViewProjection(i));
                           graphics->EndPointShadowDraw(i);
                       }
                   },
                   {}});
}
FeatureDescription StandardRasterFeature::Describe() const {
    return {"Engine.Core.Raster", "通常描画", true, {}};
}
void StandardRasterFeature::Build(RenderDevice& device, RenderGraph& graph, RenderView& view,
                                  const FeatureSettings&) {
    if (view.postOnly)
        return;
    auto bindings = bindings_;
    auto vs = device.shaders.Load("Shaders/Object3d.VS.hlsl", L"vs_6_0"),
         ps = device.shaders.Load("Shaders/Object3d.PS.hlsl", L"ps_6_0"),
         instanced = device.shaders.Load("Shaders/Object3dInstanced.VS.hlsl", L"vs_6_0");
    if (vs.code && ps.code && (vs.generation != vsGeneration_ || ps.generation != psGeneration_)) {
        auto desc = device.legacyShaders->GetMaterialPipelineTemplate();
        desc.VS = {vs.code->GetBufferPointer(), vs.code->GetBufferSize()};
        desc.PS = {ps.code->GetBufferPointer(), ps.code->GetBufferSize()};
        for (size_t i = 0; i < kBlendModeCount; ++i) {
            desc.BlendState = DX12Utility::CreateBlendDesc(static_cast<BlendMode>(i));
            bindings.objects[i] =
                device.pipelines.Graphics("Engine.Raster." + std::to_string(i), desc);
        }
        auto transparent = bindings;
        transparent.instancedObjects = {};
        if (instanced.code) {
            auto instancedDesc = desc;
            instancedDesc.VS = {instanced.code->GetBufferPointer(), instanced.code->GetBufferSize()};
            for (size_t i = 0; i < kBlendModeCount; ++i) {
                instancedDesc.BlendState = DX12Utility::CreateBlendDesc(static_cast<BlendMode>(i));
                bindings.instancedObjects[i] = device.pipelines.Graphics(
                    "Engine.Raster.Instanced." + std::to_string(i), instancedDesc);
            }
        }
        bindings_ = bindings;
        desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        for (size_t i = 0; i < kBlendModeCount; ++i) {
            desc.BlendState = DX12Utility::CreateBlendDesc(static_cast<BlendMode>(i));
            transparent.objects[i] =
                device.pipelines.Graphics("Engine.Raster.Transparent." + std::to_string(i), desc);
        }
        transparentBindings_ = transparent;
        vsGeneration_ = vs.generation;
        psGeneration_ = ps.generation;
    }
    graph.AddPass({"Engine.Opaque",
                   Stage::Opaque,
                   {{view.shadowsId, D3D12_RESOURCE_STATE_COMMON, Access::Read},
                    {view.colorId, D3D12_RESOURCE_STATE_RENDER_TARGET, Access::Write},
                    {view.depthId, D3D12_RESOURCE_STATE_DEPTH_WRITE, Access::Write}},
                   [draw = view.drawOpaque, bindings](auto*) {
                       ScopedDrawPipelines scope(bindings);
                       draw();
                   },
                   {}});
    std::vector<ResourceUse> transparentUses{
        {view.colorId, D3D12_RESOURCE_STATE_RENDER_TARGET, Access::Write},
        {view.depthId, D3D12_RESOURCE_STATE_DEPTH_WRITE, Access::Write}};
    bool sceneRead = false;
    for (const auto& item : view.scene.models) {
        if (!item.source || !item.model)
            continue;
        for (uint32_t i = 0; i < item.model->GetMaterialCount(); ++i) {
            auto material = item.source->GetShaderMaterial(i);
            sceneRead |= material && material->Metadata().sceneRead;
        }
    }
    if (sceneRead) {
        auto colorDesc = view.color->desc, depthDesc = view.depth->desc;
        colorDesc.flags = depthDesc.flags = D3D12_RESOURCE_FLAG_NONE;
        colorDesc.rtv = colorDesc.dsv = depthDesc.rtv = depthDesc.dsv = DXGI_FORMAT_UNKNOWN;
        auto color = device.resources.Texture("SceneRead.Color." + view.key, colorDesc);
        auto depth = device.resources.Texture("SceneRead.Depth." + view.key, depthDesc);
        const auto colorId =
            view.Import(graph, color, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, false);
        const auto depthId =
            view.Import(graph, depth, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, false);
        graph.AddPass(
            {"Engine.SceneRead.Copy",
             Stage::BeforeTransparent,
             {{view.colorId, D3D12_RESOURCE_STATE_COPY_SOURCE, Access::Read},
              {view.depthId, D3D12_RESOURCE_STATE_COPY_SOURCE, Access::Read},
              {colorId, D3D12_RESOURCE_STATE_COPY_DEST, Access::Write},
              {depthId, D3D12_RESOURCE_STATE_COPY_DEST, Access::Write}},
             [source = view.color, sourceDepth = view.depth, color, depth](auto* commands) {
                 commands->CopyResource(color->native.Get(), source->native.Get());
                 commands->CopyResource(depth->native.Get(), sourceDepth->native.Get());
             },
             {}});
        auto* textures = view.graphics->GetTextureManager();
        auto colorSlot = textures->ReserveFeatureSrv(), depthSlot = textures->ReserveFeatureSrv();
        device.dx->GetDevice()->CopyDescriptorsSimple(1, textures->GetFeatureSrvCPU(colorSlot),
                                                      color->srvCPU,
                                                      D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        device.dx->GetDevice()->CopyDescriptorsSimple(1, textures->GetFeatureSrvCPU(depthSlot),
                                                      depth->srvCPU,
                                                      D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        bindings.sceneColor = textures->GetFeatureSrvGPU(colorSlot);
        bindings.sceneDepth = textures->GetFeatureSrvGPU(depthSlot);
        transparentUses.push_back(
            {colorId, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read});
        transparentUses.push_back(
            {depthId, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read});
    }
    if (view.scene.source && view.scene.source->UsesHierarchyDrawOrder())
        bindings.objects = transparentBindings_.objects;
    // See-through objects must draw back to front, one by one.
    bindings.instancedObjects = {};
    graph.AddPass({"Engine.TransparentAndSprites",
                   Stage::Transparent,
                   transparentUses,
                   [draw = view.drawTransparent, bindings](auto*) {
                       ScopedDrawPipelines scope(bindings);
                       draw();
                   },
                   {}});
}
FeatureDescription ToneMappingFeature::Describe() const {
    return {"Engine.Core.ToneMapping", "トーンマッピング", true, {}};
}
void ToneMappingFeature::Build(RenderDevice&, RenderGraph& graph, RenderView& view,
                               const FeatureSettings&) {
    graph.AddPass({"Engine.ToneMapping",
                   Stage::ToneMapping,
                   {{view.colorId, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read},
                    {view.depthId, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read},
                    {view.targetId, D3D12_RESOURCE_STATE_RENDER_TARGET, Access::Write}},
                   [draw = view.drawToneMapping](auto*) { draw(); },
                   {}});
}
FeatureDescription GameUIFeature::Describe() const {
    return {"Engine.Core.UI", "ゲームUI・エディターオーバーレイ", true, {}};
}
void GameUIFeature::Build(RenderDevice&, RenderGraph& graph, RenderView& view,
                          const FeatureSettings&) {
    graph.AddPass({"Engine.GameUI",
                   Stage::UI,
                   {{view.targetId, D3D12_RESOURCE_STATE_RENDER_TARGET, Access::Write},
                    {view.depthId, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read}},
                   [draw = view.drawUI](auto*) { draw(); },
                   {}});
}
FeatureDescription SpotShadowFeature::Describe() const {
    return {"Engine.SpotShadows",
            "スポットライトのシャドウ",
            true,
            {{"resolution", "解像度", 1024, 128, 4096, true},
             {"count", "最大対象数", 4, 1, 4, true},
             {"bias", "バイアス", .0015, .00001, .03, false}}};
}
namespace {
Matrix4x4 SpotMatrix(const SpotLight& light) {
    auto z = light.direction;
    z.Normalize();
    auto x = Cross(std::abs(z.y) > .99f ? Vector3{0, 0, 1} : Vector3{0, 1, 0}, z);
    x.Normalize();
    const auto y = Cross(z, x);
    auto m = MakeIdentity4x4();
    m.m[0][0] = x.x;
    m.m[1][0] = x.y;
    m.m[2][0] = x.z;
    m.m[3][0] = -Vector3::Dot(x, light.position);
    m.m[0][1] = y.x;
    m.m[1][1] = y.y;
    m.m[2][1] = y.z;
    m.m[3][1] = -Vector3::Dot(y, light.position);
    m.m[0][2] = z.x;
    m.m[1][2] = z.y;
    m.m[2][2] = z.z;
    m.m[3][2] = -Vector3::Dot(z, light.position);
    return Multiply(
        m, MakePerspectiveFovMatrix(
               (std::clamp)(2.f * std::acos((std::clamp)(light.cosOuterAngle, -.999f, .9999f)),
                            .01f, 3.13f),
               1, .05f, (std::max)(light.radius, .1f)));
}
} // namespace
void SpotShadowFeature::Disabled(RenderDevice&, const RenderView& view) {
    view.graphics->GetLightingManager()->SetSpotShadows(nullptr, nullptr, 0, 0, 0);
}
void SpotShadowFeature::Build(RenderDevice& device, RenderGraph& graph, RenderView& view,
                              const FeatureSettings& settings) {
    if (view.postOnly || !view.scene.source)
        return;
    auto shader = device.shaders.Load("Shaders/Features/SpotShadowDepth.VS.hlsl", L"vs_6_0");
    if (!shader.code)
        throw std::runtime_error(shader.error);
    D3D12_ROOT_PARAMETER rootParams[2]{};
    for (auto& p : rootParams) {
        p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        p.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    }
    rootParams[0].Descriptor = {0, 0};
    rootParams[1].Descriptor = {4, 0};
    D3D12_ROOT_SIGNATURE_DESC rootDesc{};
    rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    rootDesc.NumParameters = 2;
    rootDesc.pParameters = rootParams;
    auto root = device.pipelines.RootSignature("SpotShadow.Root", rootDesc);
    D3D12_INPUT_ELEMENT_DESC elements[]{
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0,
         static_cast<UINT>(offsetof(TextureVertexData, boneIndices)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,
         static_cast<UINT>(offsetof(TextureVertexData, boneWeights)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC shadowDesc{};
    shadowDesc.pRootSignature = root.Get();
    shadowDesc.VS = {shader.code->GetBufferPointer(), shader.code->GetBufferSize()};
    shadowDesc.InputLayout = {elements, 3};
    shadowDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    shadowDesc.SampleDesc.Count = 1;
    shadowDesc.SampleMask = UINT_MAX;
    shadowDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    shadowDesc.BlendState = DX12Utility::CreateBlendDesc(BlendMode::None);
    shadowDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    shadowDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    shadowDesc.RasterizerState.DepthClipEnable = TRUE;
    shadowDesc.RasterizerState.DepthBias = 500;
    shadowDesc.RasterizerState.SlopeScaledDepthBias = 1.f;
    shadowDesc.DepthStencilState.DepthEnable = TRUE;
    shadowDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    shadowDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    auto* shadowPipeline = device.pipelines.Graphics("SpotShadow.PSO", shadowDesc);
    auto* lights = view.graphics->GetLightingManager();
    Matrix4x4 matrices[4]{};
    int32_t indices[4]{-1, -1, -1, -1};
    uint32_t count = 0;
    const auto maximum = static_cast<uint32_t>(settings.Number("count", 4));
    for (uint32_t i = 0; i < kMaxSpotLights && count < maximum; ++i)
        if (const auto* light = lights->GetSpotLight(static_cast<int32_t>(i));
            light && light->enabled && light->intensity > 0 && light->radius > .05f &&
            light->direction.Length() > 0.0001f) {
            indices[count] = static_cast<int32_t>(i);
            matrices[count] = SpotMatrix(*light);
            ++count;
        }
    lights->SetSpotShadows(matrices, indices, count,
                           static_cast<float>(settings.Number("bias", .0015)),
                           1.f / static_cast<float>(settings.Number("resolution", 1024)));
    // A valid null/fallback view is installed at device initialization for scenes with no spots.
    if (!count)
        return;
    RenderTextureDesc desc;
    desc.width = desc.height = static_cast<uint32_t>(settings.Number("resolution", 1024));
    desc.layers = 4;
    desc.format = DXGI_FORMAT_R32_TYPELESS;
    desc.srv = DXGI_FORMAT_R32_FLOAT;
    desc.dsv = DXGI_FORMAT_D32_FLOAT;
    desc.flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    auto map = device.resources.Texture("SpotShadowMap", desc);
    const auto resource =
        view.Import(graph, map, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, false);
    device.dx->GetDevice()->CopyDescriptorsSimple(
        1,
        view.graphics->GetTextureManager()->GetFeatureSrvCPU(
            view.graphics->GetTextureManager()->GetSpotShadowSlot()),
        map->srvCPU, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    for (uint32_t i = 0; i < count; ++i) {
        auto* scene = view.scene.source;
        const auto matrix = matrices[i];
        graph.AddPass({"Engine.SpotShadow." + std::to_string(i),
                       Stage::Shadows,
                       {{resource, D3D12_RESOURCE_STATE_DEPTH_WRITE, Access::Write}},
                       [map, i, matrix, scene, root, shadowPipeline](auto* commands) {
                           DrawPipelineBindings bindings;
                           bindings.shadowRoot = root.Get();
                           bindings.shadow = shadowPipeline;
                           ScopedDrawPipelines scope(bindings);
                           const auto dsv = map->depthViews[i];
                           commands->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
                           commands->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0,
                                                           nullptr);
                           D3D12_VIEWPORT vp{0,
                                             0,
                                             static_cast<float>(map->desc.width),
                                             static_cast<float>(map->desc.height),
                                             0,
                                             1};
                           D3D12_RECT scissor{0, 0, static_cast<LONG>(map->desc.width),
                                              static_cast<LONG>(map->desc.height)};
                           commands->RSSetViewports(1, &vp);
                           commands->RSSetScissorRects(1, &scissor);
                           scene->RenderShadow(matrix);
                       },
                       {}});
    }
    // Opaque must read the map, including a state transition after all shadow slices.
    graph.AddPass({"Engine.SpotShadow.Ready",
                   Stage::BeforeOpaque,
                   {{resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read}},
                   [](auto*) {},
                   {}});
}
FeatureDescription ComputeColorFeature::Describe() const {
    return {"Engine.ComputeColor",
            "Computeカラー調整",
            false,
            {{"exposure", "露出補正", 0, -5, 5, false},
             {"saturation", "彩度", 1, 0, 2, false},
             {"red", "赤", 1, 0, 2, false},
             {"green", "緑", 1, 0, 2, false},
             {"blue", "青", 1, 0, 2, false}}};
}
void ComputeColorFeature::Build(RenderDevice& device, RenderGraph& graph, RenderView& view,
                                const FeatureSettings& settings) {
    auto shader = device.shaders.Load(shader_, L"cs_6_0");
    if (!shader.code)
        throw std::runtime_error(shader.error);
    D3D12_DESCRIPTOR_RANGE ranges[2]{};
    ranges[0] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    ranges[1] = {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER parameters[3]{};
    for (int i = 0; i < 2; ++i) {
        parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[i].DescriptorTable = {1, &ranges[i]};
    }
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[2].Constants = {0, 0, 8};
    D3D12_ROOT_SIGNATURE_DESC rootDesc{};
    rootDesc.NumParameters = 3;
    rootDesc.pParameters = parameters;
    auto root = device.pipelines.RootSignature("ComputeColor.Root", rootDesc);
    D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = root.Get();
    pso.CS = {shader.code->GetBufferPointer(), shader.code->GetBufferSize()};
    auto* pipeline = device.pipelines.Compute("ComputeColor.PSO", pso);
    RenderTextureDesc desc = view.color->desc;
    desc.format = desc.srv = DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.rtv = desc.dsv = DXGI_FORMAT_UNKNOWN;
    desc.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto output = device.resources.Texture("ComputeColor." + view.key, desc);
    const auto resource = view.Import(graph, output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, false);
    struct Constants {
        uint32_t width, height;
        float exposure, saturation, red, green, blue, pad;
    } constants{view.width,
                view.height,
                static_cast<float>(settings.Number("exposure")),
                static_cast<float>(settings.Number("saturation", 1)),
                static_cast<float>(settings.Number("red", 1)),
                static_cast<float>(settings.Number("green", 1)),
                static_cast<float>(settings.Number("blue", 1)),
                0};
    auto input = view.color;
    auto* resources = &device.resources;
    graph.AddPass({"Engine.ComputeColor.Dispatch",
                   Stage::BeforeToneMapping,
                   {{view.colorId, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Access::Read},
                    {resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, Access::Write}},
                   [resources, input, output, root, pipeline, constants](auto* commands) {
                       resources->Bind(commands);
                       commands->SetComputeRootSignature(root.Get());
                       commands->SetPipelineState(pipeline);
                       commands->SetComputeRootDescriptorTable(0, input->srvGPU);
                       commands->SetComputeRootDescriptorTable(1, output->uavGPU);
                       commands->SetComputeRoot32BitConstants(2, 8, &constants, 0);
                       commands->Dispatch((constants.width + 7) / 8, (constants.height + 7) / 8, 1);
                   },
                   {}});
    graph.AddPass({"Engine.ComputeColor.Copy",
                   Stage::BeforeToneMapping,
                   {{resource, D3D12_RESOURCE_STATE_COPY_SOURCE, Access::Read},
                    {view.colorId, D3D12_RESOURCE_STATE_COPY_DEST, Access::Write}},
                   [input, output](auto* commands) {
                       commands->CopyResource(input->native.Get(), output->native.Get());
                   },
                   {}});
}
void RegisterBuiltinFeatures(RenderPipeline& renderer) {
    const auto add = [&](std::unique_ptr<IRenderFeature> feature) {
        std::string error;
        if (!renderer.RegisterFeature(std::move(feature), &error))
            throw std::runtime_error(error);
    };
    add(std::make_unique<StandardShadowFeature>());
    add(std::make_unique<SpotShadowFeature>());
    add(std::make_unique<StandardRasterFeature>());
    add(std::make_unique<ComputeColorFeature>());
    add(std::make_unique<RayTracingReflectionFeature>());
    add(std::make_unique<ToneMappingFeature>());
    add(std::make_unique<GameUIFeature>());
}
} // namespace Rendering
