#include "Graphics.h"
#include "DirectXCommon.h"
#include "TextureManager.h"
#include "Sprite.h"
#include "Scene.h"
#include <algorithm>
#include <stdexcept>
uint64_t Graphics::DrawUIEditorPreview(const Scene& scene, uint32_t width, uint32_t height,
                                       uint32_t previewWidth, uint32_t previewHeight) {
#ifdef USE_IMGUI
    if (!uiEditorTexture_) {
        auto* device = dxCommon_->GetDevice();
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = desc.Height = 2048;
        desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{};
        clear.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        clear.Color[0] = .035f;
        clear.Color[1] = .04f;
        clear.Color[2] = .05f;
        clear.Color[3] = 1;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                   &clear, IID_PPV_ARGS(&uiEditorTexture_))))
            throw std::runtime_error("UI preview texture creation failed.");
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heapDesc.NumDescriptors = 1;
        if (FAILED(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&uiEditorRtv_))))
            throw std::runtime_error("UI preview RTV creation failed.");
        D3D12_RENDER_TARGET_VIEW_DESC rtv{};
        rtv.Format = clear.Format;
        rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        device->CreateRenderTargetView(uiEditorTexture_.Get(), &rtv,
                                       uiEditorRtv_->GetCPUDescriptorHandleForHeapStart());
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = clear.Format;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(uiEditorTexture_.Get(), &srv,
                                         textureManager_->GetUIEditorSrvCPU());
    }
    width = std::clamp(width, 1u, 2048u);
    height = std::clamp(height, 1u, 2048u);
    auto* commands = dxCommon_->GetCommandList();
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = uiEditorTexture_.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    commands->ResourceBarrier(1, &barrier);
    const auto rtv = uiEditorRtv_->GetCPUDescriptorHandleForHeapStart();
    commands->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    const float clear[] = {.035f, .04f, .05f, 1};
    commands->ClearRenderTargetView(rtv, clear, 0, nullptr);
    dxCommon_->SetViewportAndScissor(width, height);
    auto mapping = UILayout::Map(scene, static_cast<float>(previewWidth ? previewWidth : width),
                                 static_cast<float>(previewHeight ? previewHeight : height));
    const float sx = static_cast<float>(width) / (previewWidth ? previewWidth : width),
                sy = static_cast<float>(height) / (previewHeight ? previewHeight : height);
    mapping.scale.x *= sx;
    mapping.scale.y *= sy;
    mapping.offset.x *= sx;
    mapping.offset.y *= sy;
    mapping.content.x *= sx;
    mapping.content.y *= sy;
    mapping.content.w *= sx;
    mapping.content.h *= sy;
    uiEditorRenderer_.Draw(scene, *uiSprite_, *textureManager_, commands, width, height, &mapping);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    commands->ResourceBarrier(1, &barrier);
    dxCommon_->BindSwapChainRenderTarget();
    dxCommon_->SetViewportAndScissor(windowWidth_, windowHeight_);
    return textureManager_->GetUIEditorSrvGPU().ptr;
#else
    (void)scene;
    (void)width;
    (void)height;
    (void)previewWidth;
    (void)previewHeight;
    return 0;
#endif
}
