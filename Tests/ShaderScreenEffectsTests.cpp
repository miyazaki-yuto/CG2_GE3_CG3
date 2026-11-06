#include "ShaderGraphEditor.h"
#include "ShaderGraphCompiler.h"
#include "VisualScriptAuthoring.h"
#include "Engine.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "AssetManager.h"
#include "Scene.h"
#include "ModelRendererComponent.h"
#include "Material.h"
#include "Source/Rendering/ShaderGraphPostFeature.h"
#include <d3d12sdklayers.h>
#include <crtdbg.h>
#include <iostream>
#include <array>
#include <cstring>
#include <fstream>
using E = ShaderGraphEditor;
using T = E::NodeType;
using V = E::ValueType;
using J = VisualScriptJson::JsonValue;
void Check(bool ok, const std::string& message) {
    if (!ok)
        throw std::runtime_error(message);
}
void Write(const std::string& file, const std::string& text) {
    std::string error;
    Check(VisualScriptAuthoring::WriteText(file, text, error), error);
}
J Parse(const std::string& text) {
    J root;
    std::string error;
    Check(VisualScriptJson::JsonParser(text).Parse(root, error), error);
    return root;
}
const char* Names[]{"CRT",      "LensDistortion", "ChromaticAberration", "Vignette", "FilmGrain",
                    "Pixelate", "HeatHaze",       "RadialBlur"};
E::Preset Preset(int i) {
    return static_cast<E::Preset>(static_cast<int>(E::Preset::CRT) + i);
}
void CPU() {
    for (int i = 0; i < 8; ++i) {
        E graph;
        graph.Initialize(nullptr);
        const auto before = graph.Serialize();
        graph.CreatePreset(Preset(i));
        Check(graph.GetSettings().domain == E::Domain::PostProcess, Names[i]);
        const auto built = graph.Serialize();
        Check(graph.Undo() && graph.Serialize() == before && graph.Redo() &&
                  graph.Serialize() == built,
              "Effect creation must be one Undo");
        Check(graph.Validate(), std::string(Names[i]) + ": " + graph.Status());
        std::string error;
        Check(!graph.GenerateComputeShader(error).empty() && error.empty(), error);
        unsigned count = 0;
        for (const auto& n : graph.GetNodes())
            if (E::IsParameter(n.type)) {
                ++count;
                Check(n.presentation.exposed && n.presentation.defaultsCaptured &&
                          !n.presentation.description.empty(),
                      "Missing easy controls/defaults");
            }
        Check(count <= 16, "Effect parameter buffer overflow");
    }
    std::cout
        << "PASS: 8 editable post graphs, one-step Undo/Redo, public controls/defaults, valid Compute programs and parameter budgets\n";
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

// Keep real GPU readbacks in the isolated test directory for visual inspection.
void SaveBitmap(const std::string& path, const std::vector<uint8_t>& pixels, int width,
                int height) {
    const uint32_t bytes = static_cast<uint32_t>(pixels.size());
    const BITMAPFILEHEADER file{0x4d42, static_cast<DWORD>(54 + bytes), 0, 0, 54};
    BITMAPINFOHEADER info{};
    info.biSize = 40;
    info.biWidth = width;
    info.biHeight = -height;
    info.biPlanes = 1;
    info.biBitCount = 32;
    info.biCompression = BI_RGB;
    info.biSizeImage = bytes;
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(&file), sizeof(file));
    output.write(reinterpret_cast<const char*>(&info), sizeof(info));
    for (size_t i = 0; i < pixels.size(); i += 4) {
        const char bgra[]{static_cast<char>(pixels[i + 2]), static_cast<char>(pixels[i + 1]),
                          static_cast<char>(pixels[i]), static_cast<char>(pixels[i + 3])};
        output.write(bgra, 4);
    }
}
void GPU(bool exporting) {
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
    if (!exporting)
        for (int i = 0; i < 8; ++i) {
            std::string text;
            Check(VisualScriptAuthoring::ReadText("Resources/Shaders/ScreenEffects/" +
                                                      std::string(Names[i]) + ".shadergraph.json",
                                                  text, error),
                  error);
            const auto feature = "Graph.Post." + Parse(text).object.at("graphId").string;
            Check(g->Renderer().HasFeature(feature) && !g->Renderer().Settings(feature).enabled,
                  "Shipped effect must be discovered and disabled before editing");
        }
    g->BeginDraw();
    g->SetMaterialAssets(assets);
    g->SetSsaoEnabled(false);
    g->SetBloomEnabled(false);
    g->SetAntiAliasingMode(AntiAliasingMode::None);
    Write(
        "Resources/Cube.obj",
        "v -0.5 -0.5 -0.5\nv 0.5 -0.5 -0.5\nv 0.5 0.5 -0.5\nv -0.5 0.5 -0.5\nv -0.5 -0.5 0.5\nv 0.5 -0.5 0.5\nv 0.5 0.5 0.5\nv -0.5 0.5 0.5\nf 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 8 7\nf 4 7 3\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n");
    auto model =
        assets->LoadModel(assets->ImportModel("Resources/Cube.obj", &error), false, &error);
    Check(model != nullptr, error);
    Scene scene;
    scene.SetRuntimeUpdateEnabled(false);
    scene.SetAssetManager(assets);
    auto* renderer = scene.CreateGameObject("Pattern").AddComponent<ModelRendererComponent>(
        model, g->LoadTexture("Resources/white.png"));
    E pattern;
    pattern.Initialize(g);
    pattern.SetGraphName("Pattern");
    int patternOutput = 0;
    for (const auto& n : pattern.GetNodes())
        if (pattern.IsMainOutput(n.type))
            patternOutput = n.id;
    const int position = pattern.AddNode(T::ObjectPosition), code = pattern.AddNode(T::CustomHLSL);
    Check(pattern.ConfigureCustomHLSL(
              code, {{"P", "位置", V::Vector3, E::Space::Object}}, V::Vector4,
              "return float4(.15+.8*frac(P*float3(7,11,13)+.5),1);", "", error) &&
              pattern.Connect(position, "Value", code, "P", error) &&
              pattern.Connect(code, "Value", patternOutput, "Color", error),
          error);
    Check(pattern.SaveGraph("Resources/Pattern.shadergraph.json") && pattern.SaveAndCompile(),
          pattern.Status());
    renderer->SetShaderMaterial(0, g->CreateMaterial("Pattern"));
    const auto pixels = [&](const std::string& feature, float time = 0.f, uint32_t size = 259) {
        auto texture =
            g->RenderMaterialPreview(scene, time, .4f, .15f, 2.2f, {.15f, .2f, .3f, 1}, 1, 2, false,
                                     "ScreenEffectTests", feature, error, size);
        Check(texture != nullptr, error);
        return ReadTexture(*g, texture);
    };
    const auto baseline = pixels("");
    SaveBitmap("Baseline.bmp", baseline, 259, 259);
    for (int i = 0; i < 8; ++i) {
        E graph;
        graph.Initialize(g);
        graph.SetAssets(assets);
        const std::string file =
            "Resources/Shaders/ScreenEffects/" + std::string(Names[i]) + ".shadergraph.json";
        if (exporting) {
            graph.CreatePreset(Preset(i));
            graph.SetGraphName("CG2_" + std::string(Names[i]));
            Check(graph.SaveGraph(file), graph.Status());
            Check(!assets->Import(file, AssetType::ShaderGraph, &error).empty(), error);
        } else
            Check(graph.LoadGraph(file), file + ": " + graph.Status());
        Check(graph.SaveAndCompile(), std::string(Names[i]) + ": " + graph.Status());
        const auto root = Parse(graph.Serialize());
        const auto feature = "Graph.Post." + root.object.at("graphId").string;
        Check(g->Renderer().SetEnabled(feature, false, error), error);
        const auto changed = pixels(feature);
        SaveBitmap(std::string(Names[i]) + ".bmp", changed, 259, 259);
        Check(changed != baseline, std::string(Names[i]) + ": effect did not change GPU pixels");
        const E::Node* amount = nullptr;
        for (const auto& n : graph.GetNodes())
            if (n.name == "効果の強さ" || n.name == "ピクセル化の強さ")
                amount = &n;
        Check(amount != nullptr, "Missing strength control");
        Check(g->Renderer().SetParameter(feature, amount->propertyId + ".0", 0, error), error);
        const auto neutral = pixels(feature);
        Check(neutral == baseline, std::string(Names[i]) + ": zero strength changed the source");
        Check(g->Renderer().SetParameter(feature, amount->propertyId + ".0", 1, error), error);
        Check(!g->Renderer().SetParameter(feature, amount->propertyId + ".0", 2, error),
              "Effect public range was not enforced");
        error.clear();
        if (Preset(i) == E::Preset::CRT || Preset(i) == E::Preset::FilmGrain ||
            Preset(i) == E::Preset::HeatHaze)
            Check(pixels(feature, .7f) != changed,
                  std::string(Names[i]) + ": animation did not advance");
        if (Preset(i) == E::Preset::LensDistortion) {
            const E::Node* lens = nullptr;
            for (const auto& n : graph.GetNodes())
                if (n.name == "レンズの歪み")
                    lens = &n;
            Check(lens != nullptr &&
                      g->Renderer().SetParameter(feature, lens->propertyId + ".0", -.2f, error),
                  error);
            Check(pixels(feature) != changed, "Signed lens distortion did not change direction");
        }
        Check(!pixels(feature, 0, 127).empty(), "Small/odd resolution failed");
        {
            const auto definition =
                "Resources/Shaders/ScreenEffects/CG2_" + std::string(Names[i]) + ".post.json";
            std::string text;
            Check(VisualScriptAuthoring::ReadText(definition, text, error), error);
            auto data = Parse(text);
            data.object["enabled"] = VisualScriptJson::Boolean(false);
            Write(definition, VisualScriptJson::Dump(data, true) + "\n");
            Check(Rendering::InstallShaderGraphPostFeature(g->Renderer(), definition, error),
                  error);
        }
        std::cout << "PASS: " << Names[i]
                  << " GPU appearance, zero strength, animation/ranges and odd resolution\n";
    }
    // A fresh renderer discovers the shipped assets without enabling them globally.
    Rendering::RenderPipeline fresh;
    fresh.Initialize(dx, g->GetShaderManager());
    for (int i = 0; i < 8; ++i) {
        std::string text;
        Check(VisualScriptAuthoring::ReadText("Resources/Shaders/ScreenEffects/" +
                                                  std::string(Names[i]) + ".shadergraph.json",
                                              text, error),
              error);
        const auto feature = "Graph.Post." + Parse(text).object.at("graphId").string;
        Check(fresh.HasFeature(feature) && !fresh.Settings(feature).enabled,
              "Bundled effect was enabled on startup");
    }
    g->EndDraw();
    g->FlushGpu();
    if (queue)
        for (UINT64 i = 0; i < queue->GetNumStoredMessages(); ++i) {
            SIZE_T bytes = 0;
            queue->GetMessage(i, nullptr, &bytes);
            std::vector<uint8_t> storage(bytes);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            queue->GetMessage(i, message, &bytes);
            Check(message->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                      message->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
                  message->pDescription);
        }
    std::cout << "PASS: bundled effect discovery, disabled defaults and no D3D12 errors\n";
}
int main(int argc, char** argv) {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        std::cout.setf(std::ios::unitbuf);
        CPU();
        if (argc > 1)
            GPU(std::string(argv[1]) == "--export");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
