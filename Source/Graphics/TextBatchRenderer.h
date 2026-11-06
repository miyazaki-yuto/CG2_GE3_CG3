#pragma once
#include "CommonTypes.h"
#include <d3d12.h>
#include <wrl.h>
#include <string>
#include <vector>
class DirectXCommon;
class TextureManager;

struct UITextInstance {
    Vector4 rect{}, uv{}, fill{}, outline{}, shadow{}, effects{}, options{};
};
class TextBatchRenderer {
public:
    bool Initialize(DirectXCommon* graphics, std::string& error);
    bool Draw(const std::vector<UITextInstance>& instances, int texture, TextureManager& textures,
              ID3D12GraphicsCommandList* commands, uint32_t width, uint32_t height,
              std::string& error, float canvasWidth = 1280, float canvasHeight = 720);

  private:
    DirectXCommon* graphics_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline_;
};
