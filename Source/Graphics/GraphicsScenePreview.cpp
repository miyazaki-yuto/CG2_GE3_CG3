#include <cmath>
#include "Graphics.h"
#include "CameraComponent.h"
#include "DebugCamera.h"
#include "DirectXCommon.h"
#include "LightingManager.h"
#include "LightComponent.h"
#include "Scene.h"
#include "TextureManager.h"
#include "Sprite.h"
#include <cstring>
#include <stdexcept>

bool Graphics::CaptureScenePreview(Scene &scene, std::vector<uint8_t> &pixels, std::string &error) {
#ifdef USE_IMGUI
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame() ||
        isEditorViewportDrawing_) {
        error = "編集モードの安全なフレーム境界で撮影してください。";
        return false;
    }
    CameraComponent *camera = nullptr;
    for (const auto &object : scene.GetGameObjects()) {
        if (object->IsActiveInHierarchy() && !object->IsPendingDestroy()) {
            auto *candidate = object->GetComponent<CameraComponent>();
            if (candidate != nullptr && candidate->IsEnabled()) {
                camera = candidate;
                break;
            }
        }
    }
    if (camera == nullptr || debugCamera_ == nullptr) {
        error = "ゲーム用カメラがありません。";
        return false;
    }
    const auto target = debugCamera_->GetTarget();
    const float yaw = debugCamera_->GetYaw(), pitch = debugCamera_->GetPitch(),
                distance = debugCamera_->GetDistance(), fov = debugCamera_->GetFovY(),
                nearClip = debugCamera_->GetNearClip(), farClip = debugCamera_->GetFarClip();
    const bool ortho = debugCamera_->IsOrthographic();
    const uint32_t oldWidth = editorViewportTextureWidth_, oldHeight = editorViewportTextureHeight_;
    const auto restore = [&] {
        debugCamera_->Resize(oldWidth, oldHeight);
        editorCamera_->Resize(oldWidth, oldHeight);
        sprite_->Resize(oldWidth, oldHeight);
        debugCamera_->SetState(target, yaw, pitch, distance, ortho, fov, nearClip, farClip);
        if (lightingManager_ != nullptr) {
            lightingManager_->SetCameraPosition(debugCamera_->GetPosition());
        }
    };
    try {
        debugCamera_->SetState(camera->GetTarget(), camera->GetYaw(), camera->GetPitch(),
                               camera->GetDistance(), camera->IsOrthographic(), camera->GetFovY(),
                               camera->GetNearClip(), camera->GetFarClip());
        if (lightingManager_ != nullptr) {
            lightingManager_->SetCameraPosition(debugCamera_->GetPosition());
        }
        for (const auto &object : scene.GetGameObjects()) {
            if (object->IsActiveInHierarchy()) {
                if (auto *light = object->GetComponent<LightComponent>()) {
                    light->ApplyLight();
                }
            }
        }
        constexpr uint32_t width = 256, height = 144;
        if (!RenderSceneView(scene, width, height, false, Rendering::RenderView::Kind::Thumbnail))
            throw std::runtime_error(renderPipeline_->LastError());
        auto *texture = editorViewportTexture_.Get();
        auto *commands = dxCommon_->GetCommandList();
        const auto desc = texture->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT64 bytes = 0;
        dxCommon_->GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr,
                                                      &bytes);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = bytes;
        buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Microsoft::WRL::ComPtr<ID3D12Resource> readback;
        if (FAILED(dxCommon_->GetDevice()->CreateCommittedResource(
                &heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                IID_PPV_ARGS(&readback)))) {
            EndDraw();
            FlushGpu();
            BeginDraw();
            restore();
            error = "サムネイル読み戻しバッファを作成できません。";
            return false;
        }
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = texture;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        commands->ResourceBarrier(1, &barrier);
        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = texture;
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = readback.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        destination.PlacedFootprint = footprint;
        commands->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        commands->ResourceBarrier(1, &barrier);
        // Complete this render-only frame before reading pixels. Begin a fresh
        // frame for the editor, with its original target size and camera.
        EndDraw();
        FlushGpu();
        BeginDraw();
        restore();
        void *data = nullptr;
        if (FAILED(readback->Map(0, nullptr, &data))) {
            error = "サムネイルを読み戻せません。";
            return false;
        }
        pixels.resize(static_cast<size_t>(width) * height * 4);
        for (uint32_t y = 0; y < height; ++y) {
            std::memcpy(pixels.data() + static_cast<size_t>(y) * width * 4,
                        static_cast<const uint8_t *>(data) + footprint.Offset +
                            static_cast<size_t>(y) * footprint.Footprint.RowPitch,
                        width * 4);
        }
        readback->Unmap(0, nullptr);
        error.clear();
        return true;
    } catch (const std::exception &problem) {
        if (isEditorViewportDrawing_) {
            EndEditorViewportDraw();
        }
        EndDraw();
        FlushGpu();
        BeginDraw();
        restore();
        error = problem.what();
        return false;
    }
#else
    (void)scene;
    (void)pixels;
    error = "サムネイルはエディターで撮影します。";
    return false;
#endif
}
uint64_t Graphics::UploadScenePreview(const std::string &key, const std::vector<uint8_t> &pixels,
                                      int &textureHandle) {
    if (textureManager_ == nullptr || pixels.size() != 256u * 144u * 4u) {
        return 0;
    }
    if (textureHandle < 0) {
        textureHandle = textureManager_->LoadTextureFromRgbaMemory(
            key, pixels.data(), 256, 144, dxCommon_->GetCommandList(), true);
    } else if (!textureManager_->UpdateRgbaTexture(textureHandle, pixels.data(), 256, 144,
                                                   dxCommon_->GetCommandList())) {
        return 0;
    }
    return textureHandle >= 0 ? textureManager_->GetSrvHandleGPU(textureHandle).ptr : 0;
}

std::shared_ptr<Rendering::RenderTexture> Graphics::RenderMaterialPreview(
    Scene& scene, float time, float yaw, float pitch, float distance, const Vector4& background,
    float lightYaw, float intensity, bool environment, const std::string& key,
    const std::string& featureId, std::string& error, uint32_t resolution) {
    auto* camera = debugCamera_.get();
    auto* lights = lightingManager_.get();
    const auto lighting = lights->CaptureRenderState();
    const auto target = camera->GetTarget();
    const auto oldYaw = camera->GetYaw(), oldPitch = camera->GetPitch(),
               oldDistance = camera->GetDistance(), oldFov = camera->GetFovY(),
               nearClip = camera->GetNearClip(), farClip = camera->GetFarClip();
    const bool ortho = camera->IsOrthographic();
    const auto oldWidth = activeSceneRenderWidth_, oldHeight = activeSceneRenderHeight_;
    const float oldTime = dxCommon_->shaderTime, oldDelta = dxCommon_->shaderDelta;
    auto restore = [&]() {
        camera->SetState(target, oldYaw, oldPitch, oldDistance, ortho, oldFov, nearClip, farClip);
        camera->Resize(oldWidth ? oldWidth : windowWidth_, oldHeight ? oldHeight : windowHeight_);
        editorCamera_->Resize(oldWidth ? oldWidth : windowWidth_,
                              oldHeight ? oldHeight : windowHeight_);
        sprite_->Resize(oldWidth ? oldWidth : windowWidth_, oldHeight ? oldHeight : windowHeight_);
        activeSceneRenderWidth_ = oldWidth;
        activeSceneRenderHeight_ = oldHeight;
        lights->RestoreRenderState(lighting);
        dxCommon_->shaderTime = oldTime;
        dxCommon_->shaderDelta = oldDelta;
        materialPreviewDrawing_ = false;
        materialPreviewFeature_.clear();
    };
    try {
        LightingData preview{};
        preview.directionalLights[0].enabled = 1;
        preview.directionalLights[0].color = {1, 1, 1, 1};
        preview.directionalLights[0].direction = {std::sin(lightYaw) * .7f, -.7f,
                                                  std::cos(lightYaw) * .7f};
        preview.directionalLights[0].intensity = intensity;
        preview.environmentEnabled = environment && lights->GetEnvironmentTextureHandle() >= 0;
        preview.environmentIntensity = .5f;
        preview.lightingMode = static_cast<int>(LightingMode::PBR);
        camera->SetState({0, 0, 0}, yaw, pitch, distance, false, .65f, .05f, 500);
        preview.cameraPosition = camera->GetPosition();
        lights->RestoreRenderState(preview);
        dxCommon_->shaderTime = time;
        dxCommon_->shaderDelta = 0;
        materialPreviewDrawing_ = true;
        materialPreviewBackground_ = background;
        materialPreviewFeature_ = featureId;
        const UINT width =
                       (std::min)(std::clamp(resolution, 64u, 1024u), editorViewportTextureWidth_),
                   height =
                       (std::min)(std::clamp(resolution, 64u, 1024u), editorViewportTextureHeight_);
        if (!RenderSceneView(scene, width, height, false,
                             Rendering::RenderView::Kind::MaterialPreview))
            throw std::runtime_error(renderPipeline_->LastError());
        Rendering::RenderTextureDesc desc;
        desc.width = width;
        desc.height = height;
        desc.format = editorViewportTexture_->GetDesc().Format;
        desc.srv = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        auto output = renderPipeline_->Device().resources.Texture("MaterialPreview." + key, desc);
        auto* commands = dxCommon_->GetCommandList();
        D3D12_RESOURCE_BARRIER barriers[2]{};
        for (auto& b : barriers) {
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        }
        barriers[0].Transition = {
            editorViewportTexture_.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE};
        barriers[1].Transition = {output->native.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                  output->state, D3D12_RESOURCE_STATE_COPY_DEST};
        commands->ResourceBarrier(2, barriers);
        D3D12_TEXTURE_COPY_LOCATION source{}, destination{};
        source.pResource = editorViewportTexture_.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination.pResource = output->native.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_BOX region{0, 0, 0, width, height, 1};
        commands->CopyTextureRegion(&destination, 0, 0, 0, &source, &region);
        std::swap(barriers[0].Transition.StateBefore, barriers[0].Transition.StateAfter);
        barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        commands->ResourceBarrier(2, barriers);
        output->state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        restore();
        error.clear();
        return output;
    } catch (const std::exception& e) {
        restore();
        error = e.what();
        return {};
    }
}
