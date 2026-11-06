#include "ShaderGraphEditor.h"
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
using E = ShaderGraphEditor;
using T = E::NodeType;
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
int main() {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        std::cout.setf(std::ios::unitbuf);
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
        E graph;
        graph.Initialize(g);
        graph.SetAssets(assets);
        graph.SetGraphName("WaterPBR");
        auto settings = graph.GetSettings();
        settings.domain = E::Domain::PBR;
        settings.blend = E::Blend::AlphaClip;
        graph.SetSettings(settings);
        const auto link = [&](int source, int target, const char* pin) {
            Check(graph.Connect(source, "Value", target, pin, error), error);
        };
        const int texA = graph.AddNode(T::TextureReference),
                  texB = graph.AddNode(T::TextureReference),
                  sampleA = graph.AddNode(T::TextureSample),
                  sampleB = graph.AddNode(T::TextureSample), mix = graph.AddNode(T::Lerp),
                  factor = graph.AddNode(T::Float), opacity = graph.AddNode(T::Float);
        graph.RenameNode(opacity, "Opacity");
        graph.SetValue(opacity, {1, 0, 0, 0});
        graph.SetTexture(texA, a, true);
        graph.SetTexture(texB, b, false);
        graph.SetValue(factor, {.4f, 0, 0, 0});
        link(texA, sampleA, "Texture");
        link(texB, sampleB, "Texture");
        link(sampleA, mix, "A");
        link(sampleB, mix, "B");
        link(factor, mix, "T");
        link(mix, 4, "BaseColor");
        link(opacity, 4, "Alpha");
        const int time = graph.AddNode(T::Time), sine = graph.AddNode(T::Sine),
                  bias = graph.AddNode(T::Float), add = graph.AddNode(T::Add),
                  amplitude = graph.AddNode(T::Vector3), multiply = graph.AddNode(T::Multiply),
                  vertex = graph.AddNode(T::VertexOutput);
        graph.SetValue(bias, {1, 0, 0, 0});
        graph.SetValue(amplitude, {0, .25f, 0, 0});
        link(time, sine, "A");
        link(sine, add, "A");
        link(bias, add, "B");
        link(add, multiply, "A");
        link(amplitude, multiply, "B");
        link(multiply, vertex, "Offset");
        Check(graph.SaveGraph("Resources/WaterPBR.shadergraph.json"), graph.Status());
        Check(graph.SaveAndCompile(), graph.Status());
        auto material = g->CreateMaterial("WaterPBR");
        Check(material && material->ShadowPipeline() && material->Metadata().textures.size() == 2,
              "PBR/vertex/shadow/texture metadata");
        renderer->SetShaderMaterial(0, material);
        Check(renderer->HasVertexDeformation() && renderer->GetRenderOrder() == 0,
              "Graph render order or DXR exclusion");
        std::vector<uint8_t> pixels;
        const auto capture = [&]() {
            Check(g->CaptureScenePreview(scene, pixels, error), error);
            Check(g->Renderer().LastError().empty(), g->Renderer().LastError());
            for (const auto& status : g->Renderer().Status())
                Check(!status.requested || status.available, status.message);
        };
        Check(g->Renderer().SetEnabled("Engine.SpotShadows", false, error), error);
        capture();
        const auto unshadowed = pixels;
        Check(g->Renderer().SetEnabled("Engine.SpotShadows", true, error), error);
        capture();
        size_t darkened = 0;
        for (size_t i = 0; i < pixels.size(); i += 4)
            if (static_cast<int>(unshadowed[i]) - pixels[i] > 5)
                ++darkened;
        std::cout << "PBR graph shadow pixels=" << darkened << '\n';
        Check(darkened > 5, "Deformed graph did not cast a spot shadow");
        const auto opaque = pixels;
        Check(material->SetFloat("Opacity", 0), "Set alpha");
        capture();
        Check(pixels != opaque, "Graph alpha clip did not remove geometry/shadow");
        material->SetFloat("Opacity", 1);
        const auto lighting = g->GetLightingManager()->CaptureRenderState();
        const float runtimeTime = scene.GetGameSession()->shaderTime;
        auto image0 = g->RenderMaterialPreview(scene, 0, .4f, .25f, 5, {.02f, .02f, .02f, 1}, 1, 2,
                                               false, "Test", "", error);
        Check(image0 != nullptr, error);
        auto first = ReadTexture(*g, image0);
        auto image1 = g->RenderMaterialPreview(
            scene, 1.5707963f, .4f, .25f, 5, {.02f, .02f, .02f, 1}, 1, 2, false, "Test", "", error);
        Check(image1 != nullptr, error);
        auto second = ReadTexture(*g, image1);
        Check(first != second, "Time did not animate graph vertices");
        const auto restored = g->GetLightingManager()->CaptureRenderState();
        Check(std::memcmp(&lighting, &restored, sizeof(lighting)) == 0 &&
                  scene.GetGameSession()->shaderTime == runtimeTime && !renderer->HasStarted() &&
                  !camera->HasStarted(),
              "Preview changed lights/game time or ran gameplay");
        std::cout
            << "PASS: PBR and multi-texture sampling, deformed/cutout spot shadows, animated GPU preview and light/time/gameplay isolation\n";
        const auto textureId = graph.FindNode(texA)->propertyId;
        Check(material->SetTexture(textureId, b, false), "Texture instance override");
        material->SetFloat("Opacity", .7f);
        SceneSerializer serializer;
        serializer.Initialize(assets, g, engine.GetInputManager(), white, {});
        std::string saved;
        Check(serializer.SerializeToString(scene, saved, error), error);
        Check(graph.RenameNode(opacity, "AlphaStrength") && graph.SaveAndCompile(), graph.Status());
        Check(material->GetParameter("AlphaStrength") &&
                  std::abs(material->GetParameter("AlphaStrength")->floats[0] - .7f) < .001f,
              "Stable parameter ID did not preserve renamed value");
        Scene roundtrip;
        roundtrip.SetRuntimeUpdateEnabled(false);
        Check(serializer.DeserializeFromString(roundtrip, saved, error, false), error);
        auto restoredMaterial = roundtrip.FindGameObject("Cube")
                                    ->GetComponent<ModelRendererComponent>()
                                    ->GetShaderMaterial(0);
        Check(restoredMaterial && restoredMaterial->GetParameter("AlphaStrength") &&
                  std::abs(restoredMaterial->GetParameter("AlphaStrength")->floats[0] - .7f) <
                      .001f &&
                  restoredMaterial->TextureOverrides().at(textureId).guid == b &&
                  !restoredMaterial->TextureOverrides().at(textureId).srgb,
              "Renamed value/texture scene roundtrip");
        roundtrip.Clear();
        material->SetFloat("AlphaStrength", 1);
        std::cout
            << "PASS: stable-ID rename survives live reload and scene serialization; individual GUID/Linear texture override roundtrip\n";
        {
            E old;
            old.Initialize(g);
            old.SetGraphName("LegacyTint");
            Check(old.SaveGraph("Resources/LegacyTint.shadergraph.json") && old.SaveAndCompile(),
                  old.Status());
            VisualScriptJson::JsonValue definition, oldDocument;
            std::string text;
            Check(
                VisualScriptAuthoring::ReadText("Resources/LegacyTint.shader.json", text, error) &&
                    VisualScriptJson::JsonParser(text).Parse(definition, error),
                error);
            for (auto& parameter : definition.object["parameters"].array) {
                parameter.object.erase("id");
                parameter.object.erase("aliases");
            }
            Write("Resources/LegacyTint.shader.json", VisualScriptJson::Dump(definition, true));
            Check(VisualScriptJson::JsonParser(old.Serialize()).Parse(oldDocument, error), error);
            oldDocument.object["version"].number = 2;
            for (auto& node : oldDocument.object["nodes"].array) {
                const auto* original = old.FindNode(static_cast<int>(node.object["id"].number));
                for (const auto* field : {"inputA", "inputB", "inputC"}) {
                    VisualScriptJson::JsonValue value;
                    value.type = VisualScriptJson::JsonValue::Type::Number;
                    value.number = std::string(field) == "inputA"   ? original->inputA
                                   : std::string(field) == "inputB" ? original->inputB
                                                                    : original->inputC;
                    node.object[field] = value;
                }
            }
            Write("Resources/LegacyTint.shadergraph.json",
                  VisualScriptJson::Dump(oldDocument, true));
            std::ostringstream log;
            Check(g->GetShaderManager()->LoadShaderDefinition("Resources/LegacyTint.shader.json",
                                                              log, true),
                  log.str());
            auto previous = g->CreateMaterial("LegacyTint");
            Check(previous && previous->SetFloat4("Tint", .3f, .4f, .5f, 1), "Legacy value setup");
            Scene legacyScene;
            legacyScene.SetAssetManager(assets);
            legacyScene.CreateGameObject("Legacy")
                .AddComponent<ModelRendererComponent>(model, white, modelGuid)
                ->SetShaderMaterial(0, previous);
            std::string oldScene;
            Check(serializer.SerializeToString(legacyScene, oldScene, error), error);
            Check(old.LoadGraph("Resources/LegacyTint.shadergraph.json") &&
                      old.RenameNode(2, "RenamedTint") && old.SaveAndCompile(),
                  old.Status());
            const auto* value = previous->GetParameter("RenamedTint");
            Check(value && std::abs(value->floats[0] - .3f) < .001f,
                  "Legacy live value lost during first ID migration/rename");
            Scene migrated;
            Check(serializer.DeserializeFromString(migrated, oldScene, error, false), error);
            auto migratedMaterial = migrated.FindGameObject("Legacy")
                                        ->GetComponent<ModelRendererComponent>()
                                        ->GetShaderMaterial(0);
            Check(migratedMaterial && migratedMaterial->GetParameter("RenamedTint") &&
                      std::abs(migratedMaterial->GetParameter("RenamedTint")->floats[0] - .3f) <
                          .001f,
                  "Legacy saved value lost during first migration/rename");
            migrated.Clear();
            legacyScene.Clear();
            std::cout
                << "PASS: first migration from legacy graph and unnamed-ID material preserves live and saved values through rename\n";
        }
        E post;
        post.Initialize(g);
        post.SetAssets(assets);
        post.SetGraphName("CyanPost");
        settings = post.GetSettings();
        settings.domain = E::Domain::PostProcess;
        post.SetSettings(settings);
        const int color = post.AddNode(T::SceneColor), tint = post.AddNode(T::Color),
                  product = post.AddNode(T::Multiply);
        post.SetValue(tint, {.1f, 1, 1, 1});
        Check(post.Connect(color, "Value", product, "A", error) &&
                  post.Connect(tint, "Value", product, "B", error) &&
                  post.Connect(product, "Value", 4, "Color", error),
              error);
        Check(post.SaveGraph("Resources/CyanPost.shadergraph.json") && post.SaveAndCompile(),
              post.Status());
        VisualScriptJson::JsonValue postJson;
        Check(VisualScriptJson::JsonParser(post.Serialize()).Parse(postJson, error), error);
        const std::string feature = "Graph.Post." + postJson.object["graphId"].string;
        Check(g->Renderer().SetEnabled(feature, false, error), error);
        capture();
        const auto before = pixels;
        Check(g->Renderer().SetEnabled(feature, true, error), error);
        capture();
        Check(Sum(pixels, 0) < Sum(before, 0) * .9, "Graph Compute output not composited");
        bool dispatched = false;
        for (const auto& pass : g->Renderer().Statistics())
            if (pass.name == feature + ".Dispatch")
                dispatched = true;
        Check(dispatched, "Graph Compute pass missing");
        Check(g->Renderer().SetEnabled(feature, false, error), error);
        {
            ShaderManager cold;
            std::ostringstream log;
            cold.Initialize(log);
            const auto pipeline = g->GetShaderManager()->GetMaterialPipelineTemplate();
            cold.SetMaterialPipelineTemplate(dx->GetDevice(), pipeline.pRootSignature, pipeline);
            Check(cold.LoadShaderDefinitions("Resources", log, false) > 0 &&
                      cold.GetMaterialPipelineState("WaterPBR") != nullptr &&
                      cold.GetShadowPipelineState("WaterPBR") != nullptr,
                  "Cold material discovery outside Shaders folder");
            Rendering::RenderPipeline coldRenderer;
            coldRenderer.Initialize(dx, &cold);
            Check(coldRenderer.HasFeature(feature),
                  "Saved graph post effect was not discovered at startup");
        }
        // Actual editor preview, with enough UI time for the debounce to expire.
        for (int i = 0; i < 40; ++i) {
            g->EndDraw();
            g->BeginDraw();
            ImGui::GetCurrentContext()->Time += .05;
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImVec2(1200, 700));
            graph.Draw();
            for (auto* window : ImGui::GetCurrentContext()->Windows)
                if (std::string(window->Name).find("ShaderProperties") != std::string::npos)
                    ImGui::SetScrollY(window, window->ScrollMax.y);
        }
        bool editorImage = false;
        for (const auto& [name, texture] : g->Renderer().Device().resources.Textures()) {
            (void)texture;
            if (name.starts_with("MaterialPreview.") && name != "MaterialPreview.Test")
                editorImage = true;
        }
        Check(editorImage, "Debounced editor material preview never rendered");
        for (const auto& name : g->GetShaderManager()->GetShaderNames())
            Check(!name.starts_with("Preview."),
                  "Private preview material appeared in the game material catalog");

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
        std::cout
            << "PASS: registered graph Compute effect, HDR compositing, editor preview lifecycle and no D3D12 errors\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
