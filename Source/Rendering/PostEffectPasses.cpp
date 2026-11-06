#include "PostEffectPasses.h"
#include "DirectXCommon.h"
#include "Graphics.h"
#include "TextureManager.h"
#include "DX12Utility.h"
#include <algorithm>
#include <climits>
namespace Rendering {
Stage PostStage(PostScope scope) {
    return scope == PostScope::AfterUI    ? Stage::AfterUI
           : scope == PostScope::BeforeUI ? Stage::BeforeUI
                                          : Stage::BeforeToneMapping;
}
PostInput CapturePostInput(RenderDevice& device, RenderGraph& graph, RenderView& view,
                           PostScope scope, const std::string& key, bool force) {
    PostInput source{view.color, view.colorId};
    if (scope != PostScope::Scene)
        source = {device.resources.ExternalTexture(key + ".Final", view.targetNative.Get(),
                                                   view.targetFormat,
                                                   D3D12_RESOURCE_STATE_RENDER_TARGET),
                  view.targetId};
    if (scope == PostScope::Scene && !force)
        return source;
    auto desc = source.texture->desc;
    desc.flags = D3D12_RESOURCE_FLAG_NONE;
    desc.rtv = desc.dsv = DXGI_FORMAT_UNKNOWN;
    auto copy = device.resources.Texture(key + ".Input", desc);
    const auto id = view.Import(graph, copy, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, false);
    graph.AddPass({key + ".Capture",
                   PostStage(scope),
                   {{source.id, D3D12_RESOURCE_STATE_COPY_SOURCE, Access::Read},
                    {id, D3D12_RESOURCE_STATE_COPY_DEST, Access::Write}},
                   [source, copy](auto* commands) {
                       commands->CopyResource(copy->native.Get(), source.texture->native.Get());
                   },
                   {}});
    return {copy, id};
}
namespace {
std::array<UINT, 3> Descriptors(RenderDevice& device, TextureManager& textures,
                                const std::array<D3D12_CPU_DESCRIPTOR_HANDLE, 3>& handles) {
    std::array<UINT, 3> slots{};
    for (size_t i = 0; i < 3; ++i) {
        slots[i] = textures.ReserveFeatureSrv();
        device.dx->GetDevice()->CopyDescriptorsSimple(1, textures.GetFeatureSrvCPU(slots[i]),
                                                      handles[i],
                                                      D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    return slots;
}
} // namespace
void CompositePost(RenderDevice& device, RenderGraph& graph, RenderView& view,
                   const PostInput& input, const PostInput& processed, PostScope scope,
                   const std::string& key, float weight) {
    const auto stage = PostStage(scope);
    auto result = processed;
    auto* textures = view.graphics->GetTextureManager();
    weight = std::clamp(weight, 0.f, 1.f);
    if (scope == PostScope::Scene && weight < 1) {
        auto shader = device.shaders.Load("Shaders/Features/PostBlend.CS.hlsl", L"cs_6_0");
        if (!shader.code)
            throw std::runtime_error(shader.error);
        D3D12_DESCRIPTOR_RANGE ranges[3]{{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, 0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0}};
        D3D12_ROOT_PARAMETER parameters[4]{};
        for (int i = 0; i < 3; ++i) {
            parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[i].DescriptorTable = {1, &ranges[i]};
        }
        parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[3].Constants = {0, 0, 4};
        D3D12_ROOT_SIGNATURE_DESC rootDesc{};
        rootDesc.NumParameters = 4;
        rootDesc.pParameters = parameters;
        auto root = device.pipelines.RootSignature("Post.Blend.Root", rootDesc);
        D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = root.Get();
        pso.CS = {shader.code->GetBufferPointer(), shader.code->GetBufferSize()};
        auto* pipeline = device.pipelines.Compute("Post.Blend", pso);
        auto output = device.resources.Texture(key + ".Blend", processed.texture->desc);
        const auto id = view.Import(graph, output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, false);
        const auto slots = Descriptors(
            device, *textures, {input.texture->srvCPU, processed.texture->srvCPU, output->uavCPU});
        struct Constants {
            float weight;
            UINT width, height, pad;
        };
        const Constants values{weight, view.width, view.height, 0};
        graph.AddPass(
            {key + ".Blend",
             stage,
             {{input.id, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Access::Read},
              {processed.id, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Access::Read},
              {id, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, Access::Write}},
             [=](auto* commands) {
                 ID3D12DescriptorHeap* heaps[]{textures->GetSrvHeap()};
                 commands->SetDescriptorHeaps(1, heaps);
                 commands->SetComputeRootSignature(root.Get());
                 commands->SetPipelineState(pipeline);
                 for (UINT i = 0; i < 3; ++i)
                     commands->SetComputeRootDescriptorTable(i,
                                                             textures->GetFeatureSrvGPU(slots[i]));
                 commands->SetComputeRoot32BitConstants(3, 4, &values, 0);
                 commands->Dispatch((values.width + 7) / 8, (values.height + 7) / 8, 1);
             },
             {}});
        result = {output, id};
    }
    if (scope == PostScope::Scene) {
        graph.AddPass({key + ".Copy",
                       stage,
                       {{result.id, D3D12_RESOURCE_STATE_COPY_SOURCE, Access::Read},
                        {view.colorId, D3D12_RESOURCE_STATE_COPY_DEST, Access::Write}},
                       [target = view.color, source = result.texture](auto* commands) {
                           commands->CopyResource(target->native.Get(), source->native.Get());
                       },
                       {}});
        return;
    }
    auto vs = device.shaders.Load("Shaders/Features/PostFullscreen.VS.hlsl", L"vs_6_0"),
         ps = device.shaders.Load("Shaders/Features/PostComposite.PS.hlsl", L"ps_6_0");
    if (!vs.code || !ps.code)
        throw std::runtime_error(vs.error + ps.error);
    D3D12_DESCRIPTOR_RANGE ranges[2]{{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0},
                                     {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, 0}};
    D3D12_ROOT_PARAMETER parameters[3]{};
    for (int i = 0; i < 2; ++i) {
        parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[i].DescriptorTable = {1, &ranges[i]};
    }
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[2].Constants = {0, 0, 4};
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    D3D12_ROOT_SIGNATURE_DESC rootDesc{};
    rootDesc.NumParameters = 3;
    rootDesc.pParameters = parameters;
    rootDesc.NumStaticSamplers = 1;
    rootDesc.pStaticSamplers = &sampler;
    auto root = device.pipelines.RootSignature("Post.Composite.Root", rootDesc);
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = root.Get();
    pso.VS = {vs.code->GetBufferPointer(), vs.code->GetBufferSize()};
    pso.PS = {ps.code->GetBufferPointer(), ps.code->GetBufferSize()};
    pso.BlendState = DX12Utility::CreateBlendDesc(BlendMode::None);
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.DepthStencilState.DepthEnable = FALSE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.SampleMask = UINT_MAX;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = view.targetFormat;
    pso.SampleDesc.Count = 1;
    auto* pipeline =
        device.pipelines.Graphics("Post.Composite." + std::to_string(view.targetFormat), pso);
    const auto slots = Descriptors(
        device, *textures, {input.texture->srvCPU, result.texture->srvCPU, result.texture->srvCPU});
    const std::array<float, 4> values{
        weight, static_cast<float>(view.width) / input.texture->desc.width,
        static_cast<float>(view.height) / input.texture->desc.height, 0};
    auto* dx = device.dx;
    graph.AddPass(
        {key + ".Composite",
         stage,
         {{input.id, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read},
          {result.id, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, Access::Read},
          {view.targetId, D3D12_RESOURCE_STATE_RENDER_TARGET, Access::Write}},
         [=, bind = view.bindTarget, width = view.width, height = view.height](auto* commands) {
             bind();
             dx->SetViewportAndScissor(width, height);
             ID3D12DescriptorHeap* heaps[]{textures->GetSrvHeap()};
             commands->SetDescriptorHeaps(1, heaps);
             commands->SetGraphicsRootSignature(root.Get());
             commands->SetPipelineState(pipeline);
             commands->SetGraphicsRootDescriptorTable(0, textures->GetFeatureSrvGPU(slots[0]));
             commands->SetGraphicsRootDescriptorTable(1, textures->GetFeatureSrvGPU(slots[1]));
             commands->SetGraphicsRoot32BitConstants(2, 4, values.data(), 0);
             commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
             commands->DrawInstanced(3, 1, 0, 0);
         },
         {}});
}
} // namespace Rendering
