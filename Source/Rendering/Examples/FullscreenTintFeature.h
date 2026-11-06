#pragma once
#include <stdexcept>
#include <climits>
#include "Source/Rendering/RenderPipeline.h"
namespace Rendering::Examples {
// An independent graphics PSO/root signature. Register from project C++ with
// CG2_RENDER_FEATURE(Rendering::Examples::FullscreenTintFeature)
class FullscreenTintFeature final : public IRenderFeature {
  public:
    FeatureDescription Describe() const override {
        return {"Example.FullscreenTint",
                "C++拡張サンプル：画面への色合成",
                false,
                {{"red", "赤", 1, 0, 1, false},
                 {"green", "緑", 0, 0, 1, false},
                 {"blue", "青", 0, 0, 1, false},
                 {"alpha", "濃さ", .25, 0, 1, false}}};
    }
    void Build(RenderDevice& device, RenderGraph& graph, RenderView& view,
               const FeatureSettings& settings) override {
        auto vs = device.shaders.Load("Shaders/Features/ExampleTint.VS.hlsl", L"vs_6_0"),
             ps = device.shaders.Load("Shaders/Features/ExampleTint.PS.hlsl", L"ps_6_0");
        if (!vs.code || !ps.code)
            throw std::runtime_error(vs.error + ps.error);
        D3D12_ROOT_PARAMETER parameter{};
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameter.Constants = {0, 0, 4};
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC desc{};
        desc.NumParameters = 1;
        desc.pParameters = &parameter;
        auto root = device.pipelines.RootSignature("ExampleTint.Root", desc);
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = root.Get();
        pso.VS = {vs.code->GetBufferPointer(), vs.code->GetBufferSize()};
        pso.PS = {ps.code->GetBufferPointer(), ps.code->GetBufferSize()};
        pso.SampleMask = UINT_MAX;
        pso.SampleDesc.Count = 1;
        pso.NumRenderTargets = 1;
        pso.RTVFormats[0] = view.targetFormat;
        pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.RasterizerState.DepthClipEnable = TRUE;
        auto& blend = pso.BlendState.RenderTarget[0];
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        blend.BlendEnable = TRUE;
        blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        blend.BlendOp = D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlendAlpha = D3D12_BLEND_ZERO;
        blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        auto* pipeline = device.pipelines.Graphics("ExampleTint.PSO", pso);
        const Vector4 color{static_cast<float>(settings.Number("red", 1)),
                            static_cast<float>(settings.Number("green")),
                            static_cast<float>(settings.Number("blue")),
                            static_cast<float>(settings.Number("alpha", .25))};
        const auto bind = view.bindTarget;
        const auto width = view.width, height = view.height;
        graph.AddPass({"Example.FullscreenTint",
                       Stage::BeforeUI,
                       {{view.targetId, D3D12_RESOURCE_STATE_RENDER_TARGET, Access::Write}},
                       [root, pipeline, color, bind, width, height](auto* commands) {
                           bind();
                           commands->SetGraphicsRootSignature(root.Get());
                           commands->SetPipelineState(pipeline);
                           commands->SetGraphicsRoot32BitConstants(0, 4, &color, 0);
                           commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                           D3D12_VIEWPORT vp{
                               0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
                           D3D12_RECT rect{0, 0, static_cast<LONG>(width),
                                           static_cast<LONG>(height)};
                           commands->RSSetViewports(1, &vp);
                           commands->RSSetScissorRects(1, &rect);
                           commands->DrawInstanced(3, 1, 0, 0);
                       },
                       {}});
    }
};
} // namespace Rendering::Examples
