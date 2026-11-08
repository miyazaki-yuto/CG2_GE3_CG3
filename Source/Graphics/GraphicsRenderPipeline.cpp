#include "ShaderManager.h"
#include "Diagnostics.h"
#include "Graphics.h"
#include "Sprite.h"
#include "DirectXCommon.h"
#include "DebugCamera.h"
#include "TextureManager.h"
#include "LightingManager.h"
#include "Scene.h"
#include "GameSession.h"
#include "CameraComponent.h"
#include "ModelRendererComponent.h"
#include <algorithm>
#include <limits>
#include <stdexcept>
void Graphics::InitializeRenderFeatures() {
    D3D12_SHADER_RESOURCE_VIEW_DESC nullSpot{};
    nullSpot.Format = DXGI_FORMAT_R32_FLOAT;
    nullSpot.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    nullSpot.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    nullSpot.Texture2DArray.ArraySize = 4;
    nullSpot.Texture2DArray.MipLevels = 1;
    for (UINT frame = 0; frame < 2; ++frame) {
        textureManager_->BeginFeatureFrame(frame);
        dxCommon_->GetDevice()->CreateShaderResourceView(nullptr, &nullSpot,
                                                         textureManager_->GetFeatureSrvCPU(0));
    }
    renderPipeline_ = std::make_unique<Rendering::RenderPipeline>();
    renderPipeline_->Initialize(dxCommon_, shaderManager_.get());
}
void Graphics::BindFinalRenderTarget() {
#ifdef USE_IMGUI
    auto handle = editorViewportRtvHeap_->GetCPUDescriptorHandleForHeapStart();
    dxCommon_->GetCommandList()->OMSetRenderTargets(1, &handle, FALSE, nullptr);
#else
    dxCommon_->BindSwapChainRenderTarget();
#endif
}
void Graphics::DrawFinalUI(const Scene* scene, bool grid) {
    BindFinalRenderTarget();
#ifdef USE_IMGUI
    if (grid)
        DrawSceneGrid();
#else
    (void)grid;
#endif
    if (scene) {
        auto* commands = dxCommon_->GetCommandList();
        gameUIRenderer_.Draw(*scene, *uiSprite_, *textureManager_, commands,
                             activeSceneRenderWidth_, activeSceneRenderHeight_);
        gameUIRenderer_.DrawTransition(*scene, *uiSprite_, *textureManager_, commands,
                                       activeSceneRenderWidth_, activeSceneRenderHeight_);
    }
}
bool Graphics::RenderSceneView(Scene& scene, uint32_t width, uint32_t height, bool grid,
                               Rendering::RenderView::Kind kind, std::function<void()> overlay) {
    if (isEditorViewportDrawing_)
        throw std::logic_error("Cannot start a view while another target is active.");
    return ExecuteRenderView(&scene, width, height, grid, kind, false, std::move(overlay));
}
bool Graphics::ExecuteRenderView(Scene* scene, uint32_t width, uint32_t height, bool grid,
                                 Rendering::RenderView::Kind kind, bool postOnly,
                                 std::function<void()> overlay) {
    if (!renderPipeline_)
        throw std::logic_error("Render feature pipeline is not initialized.");
    if (kind != Rendering::RenderView::Kind::MaterialPreview)
        dxCommon_->shaderTime =
            scene && scene->GetGameSession() ? scene->GetGameSession()->shaderTime : 0;
    if (kind != Rendering::RenderView::Kind::MaterialPreview)
        dxCommon_->shaderDelta =
            scene && scene->GetGameSession() ? scene->GetGameSession()->shaderDelta : 0;
    if (kind == Rendering::RenderView::Kind::Thumbnail)
        dxCommon_->shaderTime = dxCommon_->shaderDelta = 0;
    const auto spotSlot = textureManager_->ReserveFeatureSrv();
    textureManager_->SetSpotShadowSlot(spotSlot);
    D3D12_SHADER_RESOURCE_VIEW_DESC nullSpot{};
    nullSpot.Format = DXGI_FORMAT_R32_FLOAT;
    nullSpot.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    nullSpot.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    nullSpot.Texture2DArray.ArraySize = 4;
    nullSpot.Texture2DArray.MipLevels = 1;
    dxCommon_->GetDevice()->CreateShaderResourceView(nullptr, &nullSpot,
                                                     textureManager_->GetFeatureSrvCPU(spotSlot));
    Rendering::RenderView view;
    view.graphics = this;
    view.kind = kind;
    if (kind == Rendering::RenderView::Kind::MaterialPreview)
        view.previewFeature = materialPreviewFeature_;
    view.postOnly = postOnly;
    view.grid = grid;
    view.key = kind == Rendering::RenderView::Kind::Thumbnail         ? "thumbnail"
               : kind == Rendering::RenderView::Kind::MaterialPreview ? "material-preview"
                                                                      : "viewport";
    view.width = (std::clamp)(width, 1u, editorViewportTextureWidth_);
    view.height = (std::clamp)(height, 1u, editorViewportTextureHeight_);
    debugCamera_->Resize(view.width, view.height);
    editorCamera_->Resize(view.width, view.height);
    sprite_->Resize(view.width, view.height);
    activeSceneRenderWidth_ = view.width;
    activeSceneRenderHeight_ = view.height;
    view.cameraPosition = debugCamera_->GetPosition();
    view.viewProjection = debugCamera_->GetViewProjectionMatrix();
    view.nearClip = debugCamera_->GetNearClip();
    view.farClip = debugCamera_->GetFarClip();
    view.orthographic = debugCamera_->IsOrthographic();
    view.scene.source = scene;
    if (scene && kind != Rendering::RenderView::Kind::EditorScene)
        for (const auto& object : scene->GetGameObjects())
            if (object->IsActiveInHierarchy() && !object->IsPendingDestroy())
                if (const auto* camera = object->GetComponent<CameraComponent>();
                    camera && camera->IsEnabled()) {
                    view.camera = camera;
                    break;
                }
    if (scene)
        for (const auto& object : scene->GetGameObjects()) {
            if (!object->IsActiveInHierarchy() || object->IsPendingDestroy())
                continue;
            for (const auto& c : object->GetComponents())
                if (const auto* model = dynamic_cast<ModelRendererComponent*>(c.get());
                    model && model->IsEnabled() && model->GetModel() &&
                    !model->GetModel()->IsSkySphere()) {
                    Rendering::RenderItem item{object->GetId(),
                                               object->GetTransform().GetWorldMatrix(),
                                               model->GetColor(),
                                               model->GetSharedModel(),
                                               model,
                                               model->GetRenderPose()};
                    view.scene.models.push_back(item);
                    if (model->GetModel()->GetBoneCount() ||
                        model->GetModel()->GetAnimationCount()) {
                        ++view.scene.skippedAnimated;
                        continue;
                    }
                    view.scene.staticModels.push_back(std::move(item));
                }
        }
    for (uint32_t i = 0; i < kMaxDirectionalLights; ++i)
        if (const auto* light = lightingManager_->GetDirectionalLight(static_cast<int32_t>(i));
            light && light->enabled)
            view.scene.directionalLights.push_back({i, *light});
    for (uint32_t i = 0; i < kMaxPointLights; ++i)
        if (const auto* light = lightingManager_->GetPointLight(static_cast<int32_t>(i));
            light && light->enabled)
            view.scene.pointLights.push_back({i, *light});
    for (uint32_t i = 0; i < kMaxSpotLights; ++i)
        if (const auto* light = lightingManager_->GetSpotLight(static_cast<int32_t>(i));
            light && light->enabled)
            view.scene.spotLights.push_back({i, *light});
    auto& resources = renderPipeline_->Device().resources;
    view.color = resources.ExternalTexture(
        "Scene.HDR." + view.key, sceneHdrTexture_.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT,
        postOnly ? D3D12_RESOURCE_STATE_RENDER_TARGET : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    view.depth = resources.ExternalTexture("Scene.Depth." + view.key, dxCommon_->GetDepthBuffer(),
                                           DXGI_FORMAT_R24_UNORM_X8_TYPELESS,
                                           D3D12_RESOURCE_STATE_DEPTH_WRITE);
#ifdef USE_IMGUI
    view.targetNative = editorViewportTexture_;
#else
    dxCommon_->GetSwapChain()->GetBuffer(dxCommon_->GetSwapChain()->GetCurrentBackBufferIndex(),
                                         IID_PPV_ARGS(&view.targetNative));
    view.targetInitial = view.targetFinal = D3D12_RESOURCE_STATE_RENDER_TARGET;
#endif
    view.bindTarget = [this] { BindFinalRenderTarget(); };
    view.targetFormat = dxCommon_->GetBackBufferFormat();
    view.drawOpaque = [&, this] {
        BeginEditorViewportDraw(view.width, view.height);
        if (scene)
            scene->RenderRange((std::numeric_limits<int>::min)(),
                               RendererComponent::kTransparentRenderOrder);
    };
    view.drawTransparent = [&, this] {
        if (scene)
            scene->RenderRange(RendererComponent::kTransparentRenderOrder,
                               (std::numeric_limits<int>::max)());
        if (overlay)
            overlay();
    };
    view.drawToneMapping = [this] {
        BindFinalRenderTarget();
        DrawToneMapping();
    };
    view.drawUI = [this, scene, grid] { DrawFinalUI(scene, grid); };
    graphRecording_ = true;
    std::string error;
    const bool success = renderPipeline_->Render(view, error);
    graphRecording_ = false;
    isEditorViewportDrawing_ = false;
    if (!success)
        Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Engine, "Render graph: " + error);
    return success;
}

void Graphics::SetMaterialAssets(AssetManager* assets) {
    if (shaderManager_)
        shaderManager_->SetAssets(assets);
}
