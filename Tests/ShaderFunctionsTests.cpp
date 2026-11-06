#include "EngineAPI.h"
#include "ShaderGraphEditor.h"
#include "ShaderGraphCompiler.h"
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

using E = ShaderGraphEditor;
using T = E::NodeType;
using V = E::ValueType;
using S = E::Space;
std::string Utf8(const std::filesystem::path& path) {
    auto s = path.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
void CPU() {
    const auto directory = std::filesystem::absolute(
        std::filesystem::path(".local/Tests") / ("functions-" + std::to_string(GetTickCount64())));
    std::filesystem::create_directories(directory);
    const auto path = directory / "Tint.shadersubgraph.json",
               outerPath = directory / "Outer.shadersubgraph.json";
    const auto include = directory / "Tint.hlsli";
    Write(Utf8(include), "float4 TintValue(float4 a){return a*float4(.2,.8,.4,1);}\n");
    std::string error;
    E function;
    function.ResetFunctionGraph();
    function.SetGraphName("TintFunction");
    const int code = function.AddNode(T::CustomHLSL);
    const auto original = function.Serialize();
    Check(function.ConfigureCustomHLSL(code, {{"A", "色", V::Vector4}}, V::Vector4,
                                       "return TintValue(A);", Utf8(include), error),
          error);
    Check(function.Undo() && function.Serialize() == original && function.Redo(),
          "Code edit one Undo");
    Check(function.Connect(1, "Value", code, "A", error) &&
              function.Connect(code, "Value", 2, "Value", error),
          error);
    Check(function.SaveGraph(path), function.Status());
    E caller;
    caller.Initialize(nullptr);
    auto settings = caller.GetSettings();
    settings.blend = E::Blend::Opaque;
    caller.SetSettings(settings);
    const int call = caller.AddNode(T::Subgraph);
    Check(caller.SetSubgraph(call, path, error), error);
    const auto key = caller.FindNode(call)->functionInputs[0].name;
    Check(caller.Connect(2, "Value", call, key, error) &&
              caller.Connect(call, "Value", 4, "Color", error),
          error);
    const auto beforeFailure = caller.Serialize();
    Check(!caller.SetSubgraph(call, directory / "Missing.json", error) &&
              caller.Serialize() == beforeFailure,
          "Failed import changed graph");
    Check(!caller.CanConnect(call, "Value", call, key, error), "Dynamic-pin self-cycle accepted");
    ShaderManager shaders;
    std::ostringstream log;
    shaders.Initialize(log);
    auto compile = [&](E& graph, const char* name) {
        for (const auto stage :
             {ShaderGraphCompiler::Stage::Pixel, ShaderGraphCompiler::Stage::Vertex,
              ShaderGraphCompiler::Stage::ShadowPixel}) {
            std::vector<E::Diagnostic> errors;
            auto source = ShaderGraphCompiler::Generate(graph, stage, errors);
            Check(!source.empty(), errors.empty() ? graph.Status() : errors.front().message);
            auto file =
                directory / (std::string(name) + std::to_string(static_cast<int>(stage)) + ".hlsl");
            Write(Utf8(file), source);
            Check(shaders.ReloadShader(file.wstring(),
                                       stage == ShaderGraphCompiler::Stage::Vertex ? L"vs_6_0"
                                                                                   : L"ps_6_0",
                                       log) != nullptr,
                  log.str());
        }
    };
    compile(caller, "Call");
    compile(function, "FunctionPreview");
    Check(function.RenameNode(1, "名前を変更") && function.SaveGraph(path), function.Status());
    Check(!caller.GenerateShader(error).empty(),
          "Input rename lost stable-ID connection: " + error);
    const int added = function.AddNode(T::FunctionInput);
    function.ConfigureFunctionPort(added, V::Float, S::Generic, error);
    Check(function.SaveGraph(path), function.Status());
    Check(caller.GenerateShader(error).empty() && !error.empty(), "Stale interface not detected");
    Check(caller.SetSubgraph(call, path, error), error);
    compile(caller, "Refreshed");
    E outer;
    outer.ResetFunctionGraph();
    const int nested = outer.AddNode(T::Subgraph);
    Check(outer.SetSubgraph(nested, path, error), error);
    Check(
        outer.Connect(1, "Value", nested, outer.FindNode(nested)->functionInputs[0].name, error) &&
            outer.Connect(nested, "Value", 2, "Value", error),
        error);
    Check(outer.SaveGraph(outerPath), outer.Status());
    E nestedCaller;
    nestedCaller.Initialize(nullptr);
    const int nestedCall = nestedCaller.AddNode(T::Subgraph);
    Check(nestedCaller.SetSubgraph(nestedCall, outerPath, error), error);
    Check(nestedCaller.Connect(nestedCall, "Value", 4, "Color", error), error);
    compile(nestedCaller, "Nested");
    const auto revision = caller.ExternalRevision();
    Write(Utf8(include), "float4 TintValue(float4 a){return a*float4(.8,.2,.4,1);}\n");
    auto stamp = std::filesystem::last_write_time(include);
    std::filesystem::last_write_time(include, stamp + std::chrono::seconds(2));
    Check(caller.ExternalRevision() != revision, "External include revision was ignored");
    const auto nestedInclude = directory / "Nested.hlsli";
    Write(Utf8(nestedInclude), "// initial nested include\n");
    Write(Utf8(include), "#include \"Nested.hlsli\"\nfloat4 TintValue(float4 a){return a;}\n");
    const auto nestedRevision = caller.ExternalRevision();
    auto nestedStamp = std::filesystem::last_write_time(nestedInclude);
    std::filesystem::last_write_time(nestedInclude, nestedStamp + std::chrono::seconds(2));
    Check(caller.ExternalRevision() != nestedRevision, "Nested include revision was ignored");

    const auto saved = directory / "Caller.shadergraph.json";
    Check(caller.SaveGraph(saved), caller.Status());
    E loaded;
    Check(loaded.LoadGraph(saved) && loaded.Serialize() == caller.Serialize(),
          "Function v4 roundtrip");
    caller.Select({call});
    auto beforePaste = caller.Serialize();
    caller.CopySelection();
    caller.Paste();
    Check(caller.Undo() && caller.Serialize() == beforePaste, "Subgraph paste undo");
    E cycle;
    cycle.ResetFunctionGraph();
    const auto cyclePath = directory / "Cycle.shadersubgraph.json";
    Check(cycle.SaveGraph(cyclePath), cycle.Status());
    const int self = cycle.AddNode(T::Subgraph);
    Check(cycle.SetSubgraph(self, cyclePath, error), error);
    Check(cycle.Connect(self, "Value", 2, "Value", error), error);
    Check(cycle.SaveGraph(cyclePath), cycle.Status());
    Check(cycle.GenerateShader(error).empty() && error.find("循環") != std::string::npos,
          "File recursion was accepted");
    E dynamic;
    dynamic.Initialize(nullptr);
    const int custom = dynamic.AddNode(T::CustomHLSL);
    auto before = dynamic.Serialize();
    Check(!dynamic.ConfigureCustomHLSL(custom, {{"bad-name", "A", V::Float}}, V::Float, "return 0;",
                                       "", error) &&
              dynamic.Serialize() == before,
          "Invalid HLSL signature mutated graph");
    Check(dynamic.ConfigureCustomHLSL(custom, {{"A", "A", V::Float}}, V::Float,
                                      "float sum=0; for(int i=0;i<3;++i) sum+=A; return sum;", "",
                                      error),
          error);
    Check(dynamic.Connect(custom, "Value", 4, "Color", error), error);
    compile(dynamic, "Loop");
    const int texture = dynamic.AddNode(T::TextureReference);
    Check(dynamic.ConfigureCustomHLSL(custom,
                                      {{"Image", "画像", V::Texture2D},
                                       {"UV", "UV", V::Vector2, S::Generic, {.5f, .5f, 0, 0}}},
                                      V::Vector4, "return Image.SampleLevel(gSampler,UV,0);", "",
                                      error),
          error);
    Check(dynamic.Connect(texture, "Value", custom, "Image", error), error);
    compile(dynamic, "TextureArgument");
    std::cout
        << "PASS: typed HLSL/texture/loop functions, nested subgraphs, fixed-ID rename, signature refresh, cycle rejection, external includes, v4 roundtrip and Undo\n";
}

int main(int argc, char**) {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        std::cout.setf(std::ios::unitbuf);
        CPU();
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

        E function;
        function.Initialize(g);
        function.ResetFunctionGraph();
        function.SetGraphName("ReusableTint");
        const int code = function.AddNode(T::CustomHLSL);
        Check(function.ConfigureCustomHLSL(code, {{"A", "色", V::Vector4}}, V::Vector4,
                                           "return A*float4(.2,.8,.4,1);", "", error),
              error);
        Check(function.Connect(1, "Value", code, "A", error) &&
                  function.Connect(code, "Value", 2, "Value", error),
              error);
        Check(function.SaveGraph("Resources/ReusableTint.shadersubgraph.json") &&
                  function.SaveAndCompile(),
              function.Status());
        E graph;
        graph.Initialize(g);
        graph.SetGraphName("FunctionMaterial");
        const int call = graph.AddNode(T::Subgraph);
        Check(graph.SetSubgraph(call, "Resources/ReusableTint.shadersubgraph.json", error), error);
        Check(
            graph.Connect(2, "Value", call, graph.FindNode(call)->functionInputs[0].name, error) &&
                graph.Connect(call, "Value", 4, "Color", error),
            error);
        Check(graph.SaveGraph("Resources/FunctionMaterial.shadergraph.json") &&
                  graph.SaveAndCompile(),
              graph.Status());
        auto material = g->CreateMaterial("FunctionMaterial");
        renderer->SetShaderMaterial(0, material);
        const auto preview = [&]() {
            auto image = g->RenderMaterialPreview(scene, 0, .4f, .25f, 5, {.02f, .02f, .02f, 1}, 1,
                                                  2, false, "Functions", "", error);
            Check(image != nullptr, error);
            return ReadTexture(*g, image);
        };
        const auto green = preview();
        Check(function.ConfigureCustomHLSL(code, {{"A", "色", V::Vector4}}, V::Vector4,
                                           "return A*float4(.8,.2,.4,1);", "", error) &&
                  function.SaveAndCompile(),
              function.Status());
        Check(graph.SaveAndCompile(), graph.Status());
        const auto red = preview();
        Check(red != green, "Shared function edit did not change GPU pixels");
        const auto generation = g->GetShaderManager()->GetShaderGeneration("FunctionMaterial");
        Check(function.ConfigureCustomHLSL(code, {{"A", "色", V::Vector4}}, V::Vector4,
                                           "return missing_value;", "", error) &&
                  function.SaveGraph("Resources/ReusableTint.shadersubgraph.json"),
              error);
        Check(!graph.SaveAndCompile() &&
                  g->GetShaderManager()->GetShaderGeneration("FunctionMaterial") == generation &&
                  preview() == red,
              "Invalid shared code replaced good material");
        Check(!graph.Diagnostics().empty() && graph.Diagnostics()[0].nodeId == call,
              "Subgraph compiler error did not point to call node");
        Check(function.ConfigureCustomHLSL(code, {{"A", "色", V::Vector4}}, V::Vector4,
                                           "return A*float4(.8,.2,.4,1);", "", error) &&
                  function.SaveAndCompile(),
              error);
        for (int example : {3, 4, 6}) {
            E sample;
            sample.Initialize(g);
            sample.CreateExample(example);
            sample.SetGraphName("FunctionExample" + std::to_string(example));
            Check(sample.SaveGraph("Resources/FunctionExample" + std::to_string(example) +
                                   ".shadergraph.json") &&
                      sample.SaveAndCompile(),
                  sample.Status());
            renderer->SetShaderMaterial(
                0, g->CreateMaterial("FunctionExample" + std::to_string(example)));
            Check(!preview().empty(), "Material example GPU render");
        }
        E glass;
        glass.Initialize(g);
        glass.CreateExample(5);
        glass.SetGraphName("Refraction");
        Check(glass.SaveGraph("Resources/Refraction.shadergraph.json") && glass.SaveAndCompile(),
              glass.Status());
        auto refraction = g->CreateMaterial("Refraction");
        Check(refraction && refraction->Metadata().sceneRead, "Background-read metadata missing");
        renderer->SetShaderMaterial(0, refraction);
        std::vector<uint8_t> pixels;
        Check(g->CaptureScenePreview(scene, pixels, error), error);
        const auto offset = pixels;
        bool copy = false;
        for (const auto& pass : g->Renderer().Statistics())
            if (pass.name == "Engine.SceneRead.Copy")
                copy = true;
        Check(copy, "No pre-transparent scene copy");
        Check(refraction->SetFloat2("Parameter3", 0, 0), "Find refraction offset parameter");
        Check(g->CaptureScenePreview(scene, pixels, error), error);
        Check(pixels != offset, "Refraction offset did not change background sampling");
        const int depth = glass.AddNode(T::SceneDepth);
        Check(glass.Connect(depth, "Value", 1, "Color", error), error);
        Check(glass.SaveAndCompile(), glass.Status());
        renderer->SetShaderMaterial(0, g->CreateMaterial("Refraction"));
        Check(g->CaptureScenePreview(scene, pixels, error), error);
        for (int selected : {1, code, 2}) {
            function.Select({selected});
            for (int frame = 0; frame < 10; ++frame) {
                g->EndDraw();
                g->BeginDraw();
                ImGui::GetCurrentContext()->Time += .05;
                ImGui::SetNextWindowPos(ImVec2(0, 0));
                ImGui::SetNextWindowSize(ImVec2(1200, 700));
                function.Draw();
            }
        }
        graph.Select({call});
        g->EndDraw();
        g->BeginDraw();
        graph.Draw();
        std::cout
            << "PASS: shared HLSL GPU updates/failure retention, node diagnostics, Fresnel/triplanar/toon, refraction/depth copies\n";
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
        std::cout << "PASS: shader function/material lifecycle and no D3D12 errors\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
