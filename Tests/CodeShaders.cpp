#include "EngineAPI.h"
#include <limits>
#include "Engine.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "AssetManager.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "CameraComponent.h"
#include "LightComponent.h"
#include "LightingManager.h"
#include "ModelRendererComponent.h"
#include "Material.h"
#include "GameSession.h"
#include "VisualScriptAuthoring.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <d3d12sdklayers.h>
#include <crtdbg.h>
#include <fstream>
#include <sstream>
#include <iostream>
#include <cstring>
#include <cmath>
void Check(bool ok, const std::string& text) {
    if (!ok)
        throw std::runtime_error(text);
}
void Write(const std::string& path, const std::string& value) {
    std::string error;
    Check(VisualScriptAuthoring::WriteText(path, value, error), error);
}
void Bitmap(const char* path, bool blue) {
    unsigned char bmp[70]{};
    bmp[0] = 'B';
    bmp[1] = 'M';
    bmp[2] = 70;
    bmp[10] = 54;
    bmp[14] = 40;
    bmp[18] = 2;
    bmp[22] = 2;
    bmp[26] = 1;
    bmp[28] = 24;
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x) {
            auto* pixel = bmp + 54 + y * 8 + x * 3;
            pixel[0] = blue ? 180 : 40;
            pixel[1] = static_cast<unsigned char>(100 + x * 70);
            pixel[2] = blue ? 40 : 220;
        }
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bmp), sizeof(bmp));
}
std::vector<uint8_t> ReadTexture(Graphics& graphics,
                                 const std::shared_ptr<Rendering::RenderTexture>& texture) {
    auto* dx = graphics.Renderer().Device().dx;
    auto* commands = dx->GetCommandList();
    const auto desc = texture->native->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    dx->GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    auto readback = graphics.Renderer().Device().resources.Buffer(
        bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_HEAP_TYPE_READBACK);
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {texture->native.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE};
    commands->ResourceBarrier(1, &b);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = texture->native.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = footprint;
    commands->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    commands->ResourceBarrier(1, &b);
    graphics.EndDraw();
    graphics.FlushGpu();
    graphics.BeginDraw();
    void* data = nullptr;
    Check(SUCCEEDED(readback->Map(0, nullptr, &data)), "Preview readback");
    std::vector<uint8_t> result(static_cast<size_t>(desc.Width) * desc.Height * 4);
    for (UINT y = 0; y < desc.Height; ++y)
        std::memcpy(result.data() + static_cast<size_t>(y) * desc.Width * 4,
                    static_cast<const uint8_t*>(data) + footprint.Offset +
                        static_cast<size_t>(y) * footprint.Footprint.RowPitch,
                    static_cast<size_t>(desc.Width) * 4);
    readback->Unmap(0, nullptr);
    return result;
}
uint64_t Sum(const std::vector<uint8_t>& pixels, int channel) {
    uint64_t result = 0;
    for (size_t i = static_cast<size_t>(channel); i < pixels.size(); i += 4)
        result += pixels[i];
    return result;
}

void Validate() {
    using EngineAPI::MaterialShaderBuilder;
    auto d = MaterialShaderBuilder("Test/Typed")
                 .Pixel("Shaders/Code/Pulse.PS.hlsl")
                 .Color("Tint", 1, 1, 1)
                 .Float("Speed", 2)
                 .Float2("UV", 1, 2)
                 .Float3("Direction", 0, 1, 0)
                 .Int("Mode", 2)
                 .Bool("Enabled", true)
                 .Texture("Main")
                 .Build();
    std::string error;
    Check(ShaderManager::ValidateMaterialShader(d, error), error);
    Check(d.parameters[5].offset == 80 && d.parameters[5].defaultValue.integer == 1 &&
              d.metadata.textures[0].slot == 0,
          "Builder ABI packing");
    auto bad = d;
    bad.parameters[1].offset = 0;
    Check(!ShaderManager::ValidateMaterialShader(bad, error), "Overlap was accepted");
    bad = d;
    bad.parameters[1].id = bad.parameters[0].id;
    Check(!ShaderManager::ValidateMaterialShader(bad, error), "Duplicate ID was accepted");
    bad = d;
    bad.parameters[0].defaultValue.floats[0] = std::numeric_limits<float>::quiet_NaN();
    Check(!ShaderManager::ValidateMaterialShader(bad, error), "NaN was accepted");
    MaterialShaderBuilder full("Full");
    full.Pixel("test.hlsl");
    for (int i = 0; i < 16; ++i)
        full.Float("Value" + std::to_string(i), 1);
    Check(ShaderManager::ValidateMaterialShader(full.Build(), error), error);
    full.Float("Overflow", 0);
    Check(!ShaderManager::ValidateMaterialShader(full.Build(), error),
          "Buffer overflow was accepted");
    MaterialShaderBuilder textures("Textures");
    textures.Pixel("test.hlsl");
    for (int i = 0; i < 9; ++i)
        textures.Texture("T" + std::to_string(i));
    Check(!ShaderManager::ValidateMaterialShader(textures.Build(), error),
          "Texture overflow was accepted");
    std::cout << "PASS: C++ builder, HLSL register packing and descriptor validation\n";
}
int main(int argc, char**) {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        std::cout.setf(std::ios::unitbuf);
        Validate();
        if (argc < 2)
            return 0;
        Engine engine;
        engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
        auto* g = engine.GetGraphics();
        auto* assets = engine.GetAssetManager();
        auto* dx = g->Renderer().Device().dx;
        std::string error;
        Microsoft::WRL::ComPtr<ID3D12InfoQueue> queue;
        dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&queue));
        if (queue) {
            queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
            queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
            queue->ClearStoredMessages();
        }
        g->BeginDraw();
        g->SetSsaoEnabled(false);
        g->SetBloomEnabled(false);
        g->SetAntiAliasingMode(AntiAliasingMode::None);
        g->SetMaterialAssets(assets);
        Bitmap("Resources/A.bmp", false);
        Bitmap("Resources/B.bmp", true);
        const auto a = assets->ImportTexture("Resources/A.bmp", &error),
                   b = assets->ImportTexture("Resources/B.bmp", &error);
        Check(!a.empty() && !b.empty(), error);
        Write(
            "Resources/CubeV3.obj",
            "v -0.5 -0.5 -0.5\nv 0.5 -0.5 -0.5\nv 0.5 0.5 -0.5\nv -0.5 0.5 -0.5\nv -0.5 -0.5 0.5\nv 0.5 -0.5 0.5\nv 0.5 0.5 0.5\nv -0.5 0.5 0.5\nf 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 8 7\nf 4 7 3\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n");
        const auto modelGuid = assets->ImportModel("Resources/CubeV3.obj", &error);
        auto model = assets->LoadModel(modelGuid, false, &error);
        Check(model != nullptr, error);
        const int white = g->LoadTexture("Resources/white.png");
        Scene scene("Shader test");
        scene.SetAssetManager(assets);
        scene.SetRuntimeUpdateEnabled(false);
        auto& cube = scene.CreateGameObject("Cube");
        auto* renderer = cube.AddComponent<ModelRendererComponent>(model, white, modelGuid);
        cube.GetTransform().GetLocalTransform().translate = {0, 1, 0};
        auto& floor = scene.CreateGameObject("Floor");
        floor.GetTransform().GetLocalTransform().translate = {0, -.1f, 0};
        floor.GetTransform().GetLocalTransform().scale = {8, .2f, 8};
        floor.AddComponent<ModelRendererComponent>(model, white, modelGuid);
        auto* camera = scene.CreateGameObject("Camera").AddComponent<CameraComponent>(
            g->GetDebugCamera(), engine.GetInputManager(), g->GetLightingManager());
        camera->SetCameraState({0, .7f, 0}, .5f, .55f, 8, false, .6f, .05f, 100);
        auto& spot = scene.CreateGameObject("Spot");
        spot.GetTransform().GetLocalTransform().translate = {-2, 5, -1};
        spot.GetTransform().GetLocalTransform().rotate = {1.5707963f, 0, 0};
        auto* light = spot.AddComponent<LightComponent>(g->GetLightingManager(),
                                                        LightComponent::LightType::Spot);
        light->SetIntensity(4);
        light->SetRadius(14);
        light->SetInnerAngle(.65f);
        light->SetOuterAngle(.85f);
        light->ApplyLight();
        g->GetLightingManager()->SetLightingMode(LightingMode::PBR);
        g->GetLightingManager()->SetEnvironmentEnabled(false);

        auto* shaders = g->GetShaderManager();
        Check(shaders->CodeRegistrationErrors().empty(), "Startup material factory failed");
        for (const char* name : {"Code/Pulse", "Code/Wind"})
            Check(shaders->GetMaterialPipelineState(name) != nullptr,
                  std::string("Factory not loaded: ") + name);
        auto pulse = g->CreateMaterial("Code/Pulse");
        Check(pulse && pulse->SetFloat("Speed", 2), "Code material instance setup");
        renderer->SetShaderMaterial(0, pulse);
        const auto preview = [&](float time) {
            auto image = g->RenderMaterialPreview(scene, time, .4f, .25f, 5, {.02f, .02f, .02f, 1},
                                                  1, 2, false, "CodeTest", "", error);
            Check(image != nullptr, error);
            return ReadTexture(*g, image);
        };
        Check(preview(0) != preview(.785398f), "HLSL time constant did not animate code shader");
        auto wind = g->CreateMaterial("Code/Wind");
        Check(wind && wind->ShadowPipeline() && wind->SetTexture("MainTexture", a, true),
              "Wind shadow/texture bindings");
        renderer->SetShaderMaterial(0, wind);
        Check(renderer->HasVertexDeformation() && renderer->HasRayTracingUnsupportedMaterial(),
              "Code vertex deformation flags");
        Check(preview(0) != preview(.785398f), "Custom vertex shader did not deform");
        std::vector<uint8_t> pixels;
        auto capture = [&]() { Check(g->CaptureScenePreview(scene, pixels, error), error); };
        Check(g->Renderer().SetEnabled("Engine.SpotShadows", false, error), error);
        capture();
        auto noShadow = pixels;
        Check(g->Renderer().SetEnabled("Engine.SpotShadows", true, error), error);
        capture();
        size_t darkened = 0;
        for (size_t i = 0; i < pixels.size(); i += 4)
            if (static_cast<int>(noShadow[i]) - pixels[i] > 5)
                ++darkened;
        Check(darkened > 5, "Code-deformed material did not cast matching spot shadows");
        const auto opaque = pixels;
        Check(wind->SetFloat4("Tint", .2f, .8f, .35f, 0), "Code alpha setup");
        capture();
        Check(pixels != opaque, "Code cutout shader did not hide geometry/shadow");
        wind->SetFloat4("Tint", .2f, .8f, .35f, 1);
        SceneSerializer serializer;
        serializer.Initialize(assets, g, engine.GetInputManager(), white, {});
        std::string serialized;
        Check(serializer.SerializeToString(scene, serialized, error), error);
        Scene restored;
        Check(serializer.DeserializeFromString(restored, serialized, error, false), error);
        auto saved = restored.FindGameObject("Cube")
                         ->GetComponent<ModelRendererComponent>()
                         ->GetShaderMaterial(0);
        Check(saved && saved->GetShaderName() == "Code/Wind" &&
                  saved->TextureOverrides().at("MainTexture").guid == a,
              "Code material scene roundtrip");
        restored.Clear();
        std::cout
            << "PASS: startup registration, HLSL animation, PBR/deformed/cutout shadow and scene serialization\n";

        Write("Resources/HotColor.hlsli", "float3 HotColor(){return float3(1,0,0);}\n");
        Write("Resources/Hot.PS.hlsl", R"(
#include "../Shaders/ShaderSurface.hlsli"
#include "HotColor.hlsli"
cbuffer Parameters:register(b3){float4 Tint:packoffset(c0);}
float4 main(VertexShaderOutput input):SV_TARGET{return float4(HotColor()*Tint.rgb,1);}
)");
        auto definition = EngineAPI::MaterialShaderBuilder("Code/Hot")
                              .Pixel("Resources/Hot.PS.hlsl")
                              .Color("Tint", 1, 1, 1, 1, "tint-stable")
                              .Build();
        std::ostringstream log;
        Check(shaders->RegisterMaterialShader(definition, log),
              log.str() + shaders->GetLastError());
        auto hot = g->CreateMaterial("Code/Hot");
        renderer->SetShaderMaterial(0, hot);
        const auto red = preview(0);
        const auto generation = shaders->GetShaderGeneration("Code/Hot");
        Check(!shaders->RegisterMaterialShader(definition, log),
              "Duplicate code registration was accepted");
        Write(
            "Resources/Conflict.shader.json",
            R"({"name":"Code/Hot","vertexShader":"../Shaders/Object3d.VS.hlsl","pixelShader":"Hot.PS.hlsl"})");
        Check(!shaders->LoadShaderDefinition("Resources/Conflict.shader.json", log),
              "JSON silently overwrote code");
        auto change = [&](const char* text) {
            Write("Resources/HotColor.hlsli", text);
            auto time = std::filesystem::last_write_time("Resources/HotColor.hlsli");
            std::filesystem::last_write_time("Resources/HotColor.hlsli",
                                             time + std::chrono::seconds(2));
            Sleep(510);
            shaders->UpdateHotReload(log);
        };
        change("float3 HotColor(){return float3(0,1,0);}\n");
        Check(shaders->GetShaderGeneration("Code/Hot") == generation + 1 && preview(0) != red,
              "Include hot reload did not update pixels");
        auto* goodPSO = shaders->GetMaterialPipelineState("Code/Hot");
        auto green = preview(0);
        change("this is invalid HLSL\n");
        Check(shaders->GetShaderGeneration("Code/Hot") == generation + 1 &&
                  shaders->GetMaterialPipelineState("Code/Hot") == goodPSO && preview(0) == green,
              "Failed hot reload destroyed last good shader");
        change("float3 HotColor(){return float3(1,0,0);}\n");
        Check(shaders->GetShaderGeneration("Code/Hot") == generation + 2 && preview(0) == red,
              "Hot reload did not recover");
        Check(hot->SetFloat4("Tint", .4f, .5f, .6f, 1), "Individual override setup");
        definition.parameters[0].name = "RenamedTint";
        Check(shaders->RegisterMaterialShader(definition, log, true), log.str());
        Check(hot->GetParameter("RenamedTint") &&
                  hot->GetParameter("RenamedTint")->floats[0] == .4f,
              "Stable ID rename lost instance value");
        auto invalid = definition;
        invalid.metadata.vertexDeformed = true;
        Check(!shaders->RegisterMaterialShader(invalid, log, true),
              "Deformed shader without shadow was accepted");
        std::cout
            << "PASS: include hot reload, failure recovery, duplicate ownership, stable-ID instance values\n";
        scene.Clear();
        g->EndDraw();
        g->FlushGpu();
        if (queue)
            for (UINT64 i = 0; i < queue->GetNumStoredMessages(); ++i) {
                SIZE_T bytes = 0;
                queue->GetMessage(i, nullptr, &bytes);
                std::vector<uint8_t> data(bytes);
                auto* message = reinterpret_cast<D3D12_MESSAGE*>(data.data());
                queue->GetMessage(i, message, &bytes);
                Check(message->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                          message->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
                      message->pDescription);
            }
        std::cout << "PASS: code material lifecycle and no D3D12 errors\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
