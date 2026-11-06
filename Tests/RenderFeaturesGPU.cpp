#include "EngineAPI.h"
#include "Engine.h"
#include "AssetManager.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "DebugCamera.h"
#include "CameraComponent.h"
#include "LightComponent.h"
#include "LightingManager.h"
#include "ModelRendererComponent.h"
#include "Source/Rendering/Examples/FullscreenTintFeature.h"
#include "TextureManager.h"
#include "externals/imgui/imgui.h"
#include <d3d12sdklayers.h>
#include <crtdbg.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <chrono>
CG2_RENDER_FEATURE(Rendering::Examples::FullscreenTintFeature)
using namespace Rendering;
void Check(bool value, const std::string& message) {
    if (!value)
        throw std::runtime_error(message);
}
uint64_t Sum(const std::vector<uint8_t>& pixels, int channel) {
    uint64_t sum = 0;
    for (size_t i = static_cast<size_t>(channel); i < pixels.size(); i += 4)
        sum += pixels[i];
    return sum;
}
int main() {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        Engine engine;
        engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
        auto* g = engine.GetGraphics();
        auto* assets = engine.GetAssetManager();
        auto& renderer = g->Renderer();
        std::string error;
        std::cout.setf(std::ios::unitbuf);
        std::cout << "DXR tier=" << static_cast<int>(renderer.Device().capabilities.rayTracing)
                  << "\n";
        auto* dx = renderer.Device().dx;
        Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
        dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&info));
        if (info) {
            info->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
            info->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
            info->ClearStoredMessages();
        }
        g->BeginDraw();
        g->SetSsaoEnabled(false);
        g->SetBloomEnabled(false);
        g->SetAntiAliasingMode(AntiAliasingMode::None);
        Scene scene;
        scene.SetRuntimeUpdateEnabled(false);
        scene.SetAssetManager(assets);
        auto& cameraObject = scene.CreateGameObject("Camera");
        auto* camera = cameraObject.AddComponent<CameraComponent>(
            g->GetDebugCamera(), engine.GetInputManager(), g->GetLightingManager());
        camera->SetCameraState({0, .6f, 0}, .5f, .55f, 9, false, .6f, .1f, 100);
        auto& player = scene.CreateGameObject("Cube");
        std::ofstream cube("Resources/Cube.obj");
        cube
            << "v -0.5 -0.5 -0.5\nv 0.5 -0.5 -0.5\nv 0.5 0.5 -0.5\nv -0.5 0.5 -0.5\nv -0.5 -0.5 0.5\nv 0.5 -0.5 0.5\nv 0.5 0.5 0.5\nv -0.5 0.5 0.5\nf 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 8 7\nf 4 7 3\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n";
        cube.close();
        const auto modelGuid = assets->ImportModel("Resources/Cube.obj", &error);
        Check(!modelGuid.empty(), error);
        auto model = assets->LoadModel(modelGuid, false, &error);
        Check(model && model->GetRayTracingTriangles().size() == 36,
              "Static DXR mesh positions missing: " + error);
        const int white = g->LoadTexture("Resources/white.png");
        auto* objectRenderer = player.AddComponent<ModelRendererComponent>(model, white, modelGuid);
        player.GetTransform().GetLocalTransform().translate = {0, 1, 0};
        player.GetTransform().GetLocalTransform().scale = {1, 2, 1};
        objectRenderer->SetColor({.8f, .2f, .1f, 1});
        auto& floor = scene.CreateGameObject("Floor");
        floor.GetTransform().GetLocalTransform().translate = {0, -.1f, 0};
        floor.GetTransform().GetLocalTransform().scale = {8, .2f, 8};
        auto* floorRenderer = floor.AddComponent<ModelRendererComponent>(model, white, modelGuid);
        floorRenderer->SetColor({.8f, .8f, .8f, 1});
        auto& lightObject = scene.CreateGameObject("Spot");
        lightObject.GetTransform().GetLocalTransform().translate = {-2, 5, -1};
        lightObject.GetTransform().GetLocalTransform().rotate = {1.5707963f, 0, 0};
        auto* light = lightObject.AddComponent<LightComponent>(g->GetLightingManager(),
                                                               LightComponent::LightType::Spot);
        light->SetIntensity(3);
        light->SetRadius(14);
        light->SetInnerAngle(.65f);
        light->SetOuterAngle(.85f);
        light->ApplyLight();
        g->GetLightingManager()->SetLightingMode(LightingMode::Lambert);
        g->GetLightingManager()->SetEnvironmentEnabled(false);
        std::vector<uint8_t> pixels;
        const auto capture = [&]() {
            Check(g->CaptureScenePreview(scene, pixels, error), error);
            Check(renderer.LastError().empty(), renderer.LastError());
        };
        Check(renderer.SetEnabled("Engine.SpotShadows", false, error), error);
        capture();
        const auto unshadowed = pixels;
        Check(renderer.SetEnabled("Engine.SpotShadows", true, error), error);
        capture();
        const auto shadowed = pixels;
        size_t darkened = 0;
        for (size_t i = 0; i < pixels.size(); i += 4)
            if (static_cast<int>(unshadowed[i]) - pixels[i] > 8)
                ++darkened;
        std::cout << "Spot shadow darkened pixels=" << darkened << "\n";
        Check(darkened > 10, "Spot shadow map did not affect model shading");
        Check(renderer.SetEnabled("Engine.ComputeColor", true, error) &&
                  renderer.SetParameter("Engine.ComputeColor", "red", 0, error),
              error);
        capture();
        for (const auto& status : renderer.Status())
            Check(status.available || !status.requested, status.message);
        Check(Sum(pixels, 0) < Sum(shadowed, 0) * .5, "Compute output not composited into HDR");
        Check(renderer.SetEnabled("Engine.ComputeColor", false, error), error);
        Check(renderer.SetEnabled("Example.FullscreenTint", true, error) &&
                  renderer.SetParameter("Example.FullscreenTint", "alpha", .6, error),
              error);
        capture();
        Check(Sum(pixels, 0) > Sum(shadowed, 0), "Independent graphics PSO did not run");
        Check(renderer.SetEnabled("Example.FullscreenTint", false, error), error);
        renderer.SelectPreview("SpotShadowMap", 0);
        capture();
        Check(renderer.PreviewTexture() != nullptr, "Depth array preview missing");
        // DXIL library compilation works regardless of this machine's DXR capability.
        auto library =
            renderer.Device().shaders.Load("Shaders/Features/Reflection.RT.hlsl", L"lib_6_3", L"");
        Check(library.code != nullptr, library.error);
        Check(renderer.SetEnabled("Engine.RayTracingReflections", true, error), error);
        capture();
        bool rayPass = false, fallback = false;
        for (const auto& pass : renderer.Statistics())
            if (pass.name == "DXR.Reflections")
                rayPass = true;
        for (const auto& status : renderer.Status())
            if (status.id == "Engine.RayTracingReflections" && !status.available) {
                fallback = true;
                std::cout << "DXR message=" << status.message << "\n";
            }
        if (renderer.Device().capabilities.rayTracing != D3D12_RAYTRACING_TIER_NOT_SUPPORTED) {
            Check(rayPass && !fallback, "Supported DXR did not execute");
            Check(pixels != shadowed, "DXR dispatch did not change the image");
        } else
            Check(fallback && !rayPass, "Unsupported DXR did not fall back");
        const auto tier = renderer.Device().capabilities.rayTracing;
        renderer.Device().capabilities.rayTracing = D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
        capture();
        bool forcedFallback = false;
        for (const auto& status : renderer.Status())
            if (status.id == "Engine.RayTracingReflections")
                forcedFallback = !status.available;
        Check(forcedFallback, "Capability fallback was not applied");
        renderer.Device().capabilities.rayTracing = tier;
        // Deliberate shader failure keeps the prior valid shader/PSO alive.
        Check(renderer.SetEnabled("Engine.RayTracingReflections", false, error) &&
                  renderer.SetEnabled("Engine.ComputeColor", true, error),
              error);
        capture();
        std::string source;
        Check(VisualScriptAuthoring::ReadText("Shaders/Features/ColorGrade.CS.hlsl", source, error),
              error);
        Check(VisualScriptAuthoring::WriteText("Shaders/Features/ColorGrade.CS.hlsl",
                                               "not valid HLSL", error),
              error);
        std::this_thread::sleep_for(std::chrono::milliseconds(550));
        capture();
        bool compileError = false;
        for (const auto& [key, program] : renderer.Device().shaders.Diagnostics())
            if (key.find("ColorGrade") != std::string::npos)
                compileError = !program.error.empty() && program.code != nullptr;
        Check(compileError, "Bad reload did not retain last valid shader");
        Check(
            VisualScriptAuthoring::WriteText("Shaders/Features/ColorGrade.CS.hlsl", source, error),
            error);
        std::this_thread::sleep_for(std::chrono::milliseconds(550));
        capture();
        Check(!objectRenderer->HasStarted() && !camera->HasStarted(),
              "Render-only preview ran gameplay Start");
        bool timed = false;
        for (const auto& p : renderer.Statistics())
            if (p.gpuMilliseconds >= 0 && p.gpuMilliseconds < 1000)
                timed = true;
        Check(timed, "GPU timestamps did not become available");
        g->EndDraw();
        g->FlushGpu();
        dx->Resize(800, 600);
        g->Resize(800, 600);
        g->BeginDraw();
        capture();
        // Render a real editor frame: the scene texture is sampled by ImGui while
        // ImGui itself must write to the swap-chain buffer, not that texture.
        for (const auto kind : {RenderView::Kind::EditorScene, RenderView::Kind::Game}) {
            Check(g->RenderSceneView(scene, 256, 144, false, kind), renderer.LastError());
            auto* draw = ImGui::GetForegroundDrawList();
            draw->AddImage(static_cast<ImTextureID>(
                               static_cast<uintptr_t>(g->GetEditorViewportTextureId())),
                           ImVec2(40, 40), ImVec2(296, 184));
            draw->AddRectFilled(ImVec2(4, 4), ImVec2(24, 24), IM_COL32(255, 0, 255, 255));
            Microsoft::WRL::ComPtr<ID3D12Resource> presented;
            Check(SUCCEEDED(dx->GetSwapChain()->GetBuffer(
                      dx->GetSwapChain()->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&presented))),
                  "Cannot inspect the editor back buffer");
            g->EndDraw();
            g->FlushGpu();
            g->BeginDraw();
            const auto desc = presented->GetDesc();
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
            UINT64 bytes = 0;
            dx->GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr,
                                                   &bytes);
            auto readback = renderer.Device().resources.Buffer(
                bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST,
                D3D12_HEAP_TYPE_READBACK);
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = presented.Get();
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            auto* commands = dx->GetCommandList();
            commands->ResourceBarrier(1, &barrier);
            D3D12_TEXTURE_COPY_LOCATION backBufferSource{}, backBufferDestination{};
            backBufferSource.pResource = presented.Get();
            backBufferSource.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            backBufferDestination.pResource = readback.Get();
            backBufferDestination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            backBufferDestination.PlacedFootprint = footprint;
            commands->CopyTextureRegion(&backBufferDestination, 0, 0, 0, &backBufferSource, nullptr);
            std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
            commands->ResourceBarrier(1, &barrier);
            g->EndDraw();
            g->FlushGpu();
            g->BeginDraw();
            void* data = nullptr;
            Check(SUCCEEDED(readback->Map(0, nullptr, &data)), "Back-buffer readback failed");
            const auto* pixel = static_cast<const uint8_t*>(data) + footprint.Offset +
                                10 * footprint.Footprint.RowPitch + 10 * 4;
            const bool visible = pixel[0] > 240 && pixel[1] < 15 && pixel[2] > 240;
            readback->Unmap(0, nullptr);
            Check(visible, "Editor ImGui was not drawn to the main window after scene/game view");
        }
        std::cout << "PASS: editor ImGui remains visible on the swap chain after scene/game view\n";
        scene.Clear();
        g->EndDraw();
        g->FlushGpu();
        if (info)
            for (UINT64 i = 0; i < info->GetNumStoredMessages(); ++i) {
                SIZE_T bytes = 0;
                info->GetMessage(i, nullptr, &bytes);
                std::vector<uint8_t> storage(bytes);
                auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
                info->GetMessage(i, message, &bytes);
                Check(message->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                          message->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
                      message->pDescription);
            }
        std::cout
            << "PASS: real GPU shadows, compute/HDR composition, registered independent graphics PSO, texture preview, DXR library and supported/fallback path, last-good hot reload, no gameplay callbacks or D3D12 errors\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
