#include "TextBatchRenderer.h"
#include "DirectXCommon.h"
#include "TextureManager.h"
#include <d3dcompiler.h>
#include <cstring>
#include <limits>
#pragma comment(lib, "d3dcompiler.lib")

bool TextBatchRenderer::Initialize(DirectXCommon* graphics, std::string& error) {
    if (pipeline_ != nullptr) {
        return true;
    }
    graphics_ = graphics;
    if (graphics_ == nullptr) {
        error = "テキスト描画デバイスを利用できません。";
        return false;
    }
    D3D12_DESCRIPTOR_RANGE range{};
    range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors = 1;
    range.BaseShaderRegister = 0;
    range.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    D3D12_ROOT_PARAMETER parameters[2]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants = {0, 0, 4};
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable = {1, &range};
    parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    // Pictures marked as dot art read through this one, so they stay sharp when enlarged.
    D3D12_STATIC_SAMPLER_DESC samplers[2] = {sampler, sampler};
    samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    samplers[1].ShaderRegister = 1;
    D3D12_ROOT_SIGNATURE_DESC rootDesc{};
    rootDesc.NumParameters = 2;
    rootDesc.pParameters = parameters;
    rootDesc.NumStaticSamplers = 2;
    rootDesc.pStaticSamplers = samplers;
    rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    Microsoft::WRL::ComPtr<ID3DBlob> rootBlob, problem, vertex, pixel;
    if (FAILED(D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rootBlob,
                                           &problem)) ||
        FAILED(graphics_->GetDevice()->CreateRootSignature(
            0, rootBlob->GetBufferPointer(), rootBlob->GetBufferSize(), IID_PPV_ARGS(&root_)))) {
        error = "テキストのルートシグネチャを作成できません。";
        return false;
    }
    for (int shader = 0; shader < 2; ++shader) {
        auto& blob = shader == 0 ? vertex : pixel;
        const HRESULT result = D3DCompileFromFile(
            shader == 0 ? L"Shaders/UIText.VS.hlsl" : L"Shaders/UIText.PS.hlsl", nullptr,
            D3D_COMPILE_STANDARD_FILE_INCLUDE, "main", shader == 0 ? "vs_5_1" : "ps_5_1",
            D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &problem);
        if (FAILED(result)) {
            error = problem != nullptr
                        ? std::string(static_cast<const char*>(problem->GetBufferPointer()),
                                      problem->GetBufferSize())
                        : "テキストシェーダーを読み込めません。";
            return false;
        }
    }
    D3D12_INPUT_ELEMENT_DESC layout[7]{};
    const char* semantics[] = {"RECT", "TEXCOORD", "COLOR", "COLOR", "COLOR", "EFFECT", "OPTIONS"};
    const UINT indices[] = {0, 0, 0, 1, 2, 0, 0};
    for (UINT i = 0; i < 7; ++i) {
        layout[i] = {semantics[i],
                     indices[i],
                     DXGI_FORMAT_R32G32B32A32_FLOAT,
                     0,
                     i * 16,
                     D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA,
                     1};
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = root_.Get();
    desc.VS = {vertex->GetBufferPointer(), vertex->GetBufferSize()};
    desc.PS = {pixel->GetBufferPointer(), pixel->GetBufferSize()};
    desc.InputLayout = {layout, 7};
    desc.BlendState.RenderTarget[0].BlendEnable = TRUE;
    desc.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
    desc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    desc.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
    desc.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    desc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    desc.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
    desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable = TRUE;
    desc.DepthStencilState.DepthEnable = FALSE;
    desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    desc.DepthStencilState.StencilEnable = FALSE;
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    desc.SampleDesc.Count = 1;
    if (FAILED(
            graphics_->GetDevice()->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline_)))) {
        error = "テキスト描画パイプラインを作成できません。";
        return false;
    }
    return true;
}
bool TextBatchRenderer::Draw(const std::vector<UITextInstance>& instances, int texture,
                             TextureManager& textures, ID3D12GraphicsCommandList* commands,
                             uint32_t width, uint32_t height, std::string& error, float canvasWidth,
                             float canvasHeight) {
    if (instances.empty()) {
        return true;
    }
    if (pipeline_ == nullptr || graphics_ == nullptr || texture < 0 || width == 0 || height == 0 ||
        instances.size() > 16384) {
        error = "テキスト描画データが不正です。";
        return false;
    }
    static_assert(sizeof(UITextInstance) == 112);
    const auto allocation =
        graphics_->AllocateDynamicBuffer(instances.size() * sizeof(UITextInstance), 16);
    std::memcpy(allocation.cpuAddress, instances.data(), allocation.sizeInBytes);
    D3D12_VERTEX_BUFFER_VIEW view{allocation.gpuAddress, static_cast<UINT>(allocation.sizeInBytes),
                                  sizeof(UITextInstance)};
    ID3D12DescriptorHeap* heaps[] = {textures.GetSrvHeap()};
    commands->SetDescriptorHeaps(1, heaps);
    commands->SetGraphicsRootSignature(root_.Get());
    commands->SetPipelineState(pipeline_.Get());
    const float constants[4] = {canvasWidth, canvasHeight, static_cast<float>(width),
                                static_cast<float>(height)};
    commands->SetGraphicsRoot32BitConstants(0, 4, constants, 0);
    commands->SetGraphicsRootDescriptorTable(1, textures.GetSrvHandleGPU(texture));
    commands->IASetVertexBuffers(0, 1, &view);
    commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    commands->DrawInstanced(6, static_cast<UINT>(instances.size()), 0, 0);
    return true;
}
