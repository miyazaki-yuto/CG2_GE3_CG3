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
#include "ShaderGraphGroups.h"
#include "Source/Rendering/PostEffectPlayer.h"
#include "PostEffectAPI.h"
#include "VisualScriptPostNodes.h"
#include "VisualScriptRuntime.h"
#include "CameraComponent.h"
#include "UIElementComponent.h"
#include "GameSession.h"
#include <limits>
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
namespace {
using namespace Rendering;
int Output(const E& graph) {
    for (const auto& n : graph.GetNodes())
        if (graph.IsMainOutput(n.type))
            return n.id;
    throw std::runtime_error("Missing output");
}
void DataTests() {
    std::string error;
    PostPlayOptions o;
    o.attack = .1f;
    o.hold = .2f;
    o.release = .3f;
    Check(o.Validate(error), error);
    Check(o.Weight(0) == 0 && o.Weight(.15f) == 1 && o.Weight(.6f) == 0, "Envelope endpoints");
    Check(o.Weight(.05f) > .49f && o.Weight(.05f) < .51f, "Smooth fade-in");
    o.curve = {{0, 0}, {.25f, 1}, {.5f, .1f}, {.75f, 1}, {1, 0}};
    Check(o.Validate(error) && o.Weight(o.Duration() * .25f) == 1, "Pulsing custom curve");
    o.curve[2].time = .25f;
    Check(!o.Validate(error), "Duplicate curve times accepted");
    o.curve.clear();
    o.attack = std::numeric_limits<float>::infinity();
    Check(!o.Validate(error), "Nonfinite durations");
    PostStackAsset stack;
    stack.scope = PostScope::AfterUI;
    stack.entries = {{"first", "graph-guid", true, .3f, {{"radius-id.0", 4}}},
                     {"second", "graph-guid", true, .7f, {}}};
    PostStackAsset decoded;
    Check(PostStackAsset::Read(stack.Serialize(), decoded, error) && stack == decoded, error);
    auto invalid = Parse(stack.Serialize());
    invalid.object["entries"].array[1].object["id"] = VisualScriptJson::String("first");
    const auto before = decoded;
    Check(!PostStackAsset::Read(VisualScriptJson::Dump(invalid), decoded, error) &&
              decoded == before,
          "Stack atomic duplicate ID validation");
    std::cout
        << "PASS: envelopes, pulse curves, finite/range validation and atomic stack roundtrip\n";
}
void GraphTests() {
    std::string error;
    const auto directory =
        std::filesystem::path(".local/Tests/PostGraphCPU") / std::to_string(GetCurrentProcessId());
    std::filesystem::create_directories(directory);
    E graph;
    graph.Initialize(nullptr);
    const int scalar = graph.AddNode(T::Float, 20, 20), other = graph.AddNode(T::Float, 20, 220),
              add = graph.AddNode(T::Add, 340, 20);
    graph.SetValue(scalar, {2, 0, 0, 0});
    graph.SetValue(other, {3, 0, 0, 0});
    Check(graph.Connect(scalar, "Value", add, "A", error) &&
              graph.Connect(other, "Value", add, "B", error) &&
              graph.Connect(add, "Value", Output(graph), "Color", error),
          error);
    graph.Select({scalar, add});
    const auto before = graph.Serialize();
    Check(graph.ExtractSelection(directory / "Extracted.shadersubgraph.json", error), error);
    const auto extracted = graph.Serialize();
    Check(graph.Undo() && graph.Serialize() == before && graph.Redo() &&
              graph.Serialize() == extracted,
          "Extraction must be one Undo");
    Check(graph.Validate(), graph.Status());
    Check(!graph.GenerateShader(error).empty() && error.empty(), error);
    E function;
    function.Initialize(nullptr);
    function.ResetFunctionGraph();
    int input = 0;
    for (const auto& n : function.GetNodes())
        if (n.type == T::FunctionInput)
            input = n.id;
    const int output = Output(function);
    Check(function.ConfigureFunctionPort(input, V::Float, E::Space::Generic, error) &&
              function.ConfigureFunctionPort(output, V::Float, E::Space::Generic, error),
          error);
    const int second = function.AddNode(T::FunctionOutput, 600, 280);
    Check(second != 0, "Cannot add second function output");
    Check(function.ConfigureFunctionPort(second, V::Vector3, E::Space::World, error), error);
    const int position = function.AddNode(T::WorldPosition);
    Check(function.Connect(position, "Value", second, "Value", error), error);
    const auto file = directory / "Multiple.shadersubgraph.json";
    Check(function.SaveGraph(file), function.Status());
    E caller;
    caller.Initialize(nullptr);
    const int call = caller.AddNode(T::Subgraph);
    Check(caller.SetSubgraph(call, file, error), error);
    auto ports = caller.OutputPins(*caller.FindNode(call));
    Check(ports.size() == 2 && ports[0].type == V::Float && ports[1].space == E::Space::World,
          "Multiple typed results");
    const auto stable = ports[0].name;
    Check(caller.Connect(call, stable, Output(caller), "Color", error), error);
    function.RenameNode(output, "Renamed Result");
    Check(function.SaveGraph(file) && caller.SetSubgraph(call, file, error), error);
    Check(caller.OutputPins(*caller.FindNode(call))[0].name == stable && caller.Validate(),
          caller.Status());
    Check(!caller.GenerateShader(error).empty() && error.empty(), error);
    const int colorCode = caller.AddNode(T::CustomHLSL);
    Check(caller.ConfigureCustomHLSL(colorCode, {{"P", "P", V::Vector3, E::Space::World}},
                                     V::Vector4, "return float4(P,1);", "", error) &&
              caller.Connect(call, ports[1].name, colorCode, "P", error) &&
              caller.Connect(colorCode, "Value", Output(caller), "Color", error) &&
              caller.Validate(),
          caller.Status());
    graph.Select(
        {scalar}); // IDs may have changed after extraction; use two surviving nodes instead.
    std::set<int> members;
    for (const auto& n : graph.GetNodes())
        if (!graph.IsMainOutput(n.type))
            members.insert(n.id);
    graph.Select(members);
    const auto beforeGroup = graph.Serialize();
    const auto group = graph.AddComment(0, 0, true);
    Check(!group.empty() && graph.Comments().size() == 1, "Group create");
    Check(graph.Undo() && graph.Serialize() == beforeGroup && graph.Redo(),
          "Group creation one Undo");
    const auto grouped = graph.Serialize();
    auto resized = graph.Comments().front();
    resized.width += 120;
    resized.height += 80;
    Check(graph.SetComment(resized, error) && graph.Undo() && graph.Serialize() == grouped,
          "Resize one Undo");
    resized = graph.Comments().front();
    resized.members.insert(999999);
    Check(!graph.SetComment(resized, error) && graph.Serialize() == grouped,
          "Invalid membership changed document");
    const auto old = graph.GetNodes();
    graph.MoveSelection(17, 31, false);
    for (const auto& n : graph.GetNodes())
        if (members.contains(n.id)) {
            auto i =
                std::find_if(old.begin(), old.end(), [&](const auto& p) { return p.id == n.id; });
            Check(n.x == i->x + 17 && n.y == i->y + 31, "Group move lost a member");
        }
    Check(graph.Undo() && graph.Serialize() == grouped, "Group movement Undo");
    graph.CopySelection();
    const auto count = graph.GetNodes().size();
    graph.Paste();
    if (!graph.Validate())
        for (const auto& d : graph.Diagnostics())
            std::cerr << "DIAG " << d.nodeId << ": " << d.message << "\n";
    Check(graph.Comments().size() == 2 && graph.GetNodes().size() == count + members.size() &&
              graph.Validate(),
          "Group copy/remap: frames=" + std::to_string(graph.Comments().size()) +
              " nodes=" + std::to_string(graph.GetNodes().size()) +
              " expected=" + std::to_string(count + members.size()) + " / " + graph.Status());
    const auto copied = graph.Serialize();
    Check(graph.SaveGraph(directory / "Groups.shadergraph.json"), graph.Status());
    E restored;
    restored.Initialize(nullptr);
    Check(restored.LoadGraph(directory / "Groups.shadergraph.json") &&
              restored.Serialize() == copied,
          "Group persistence");
    restored.SelectComments({restored.Comments().back().id});
    const auto nodeCount = restored.GetNodes().size();
    restored.DeleteSelection();
    Check(restored.GetNodes().size() == nodeCount && restored.Comments().size() == 1,
          "Frame-only deletion removed nodes");
    E relay;
    relay.Initialize(nullptr);
    const auto originalShader = relay.GenerateShader(error);
    const int source = relay.InputLink(*relay.FindNode(Output(relay)), 0).nodeId;
    const int route = relay.InsertReroute(source, "Value", Output(relay), "Color", 400, 100, error);
    Check(route && relay.Validate(), error);
    Check(relay.Undo() && relay.GenerateShader(error) == originalShader, "Relay insertion Undo");
    Check(relay.Redo() && relay.Validate(), relay.Status());
    Check(relay.SaveGraph(directory / "Relay.shadergraph.json") &&
              restored.LoadGraph(directory / "Relay.shadergraph.json") && restored.Validate(),
          restored.Status());
    VisualScriptGraph vs;
    auto& play = vs.AddNode(VisualScriptNodeType::PlayPostEffect);
    play.effectAsset = "graph-guid";
    play.effectOptions.curve = {{0, 1}, {.5f, .2f}, {1, 0}};
    Check(VisualScriptAuthoring::SetParameter(play, "Repeat", VisualScriptJson::Number(2), error),
          error);
    auto serialized = VisualScriptAuthoring::SerializeGraph(vs);
    VisualScriptGraph loaded;
    Check(VisualScriptAuthoring::DeserializeGraph(serialized, loaded, error) &&
              loaded.FindNode(play.id)->effectOptions == play.effectOptions,
          error);
    auto maxNode = play;
    maxNode.effectOptions.curve.clear();
    maxNode.effectOptions.attack = 86400;
    maxNode.effectOptions.hold = maxNode.effectOptions.release = 0;
    auto json = PostNodes::Write(maxNode);
    VisualScriptNode decodedNode;
    decodedNode.type = maxNode.type;
    Check(PostNodes::Read(decodedNode, json, error) &&
              decodedNode.effectOptions == maxNode.effectOptions,
          "Long-duration options must load atomically");
    int pin = -1;
    Check(VisualScriptAuthoring::ResolvePin(play.type, VisualScriptGraph::PinDirection::Output,
                                            "Completed", pin, error) &&
              pin == 1,
          error);
    std::cout
        << "PASS: typed multi-output/rename, extraction, groups, copy/Undo/save, reroutes and named VS schema\n";
}
std::string GraphAsset(AssetManager& assets, const std::string& filename) {
    std::string error;
    const auto id = assets.Import(filename, AssetType::ShaderGraph, &error);
    Check(!id.empty(), error);
    return id;
}
void MakeBlur(Graphics& graphics, AssetManager& assets, int direction, bool exporting) {
    std::string error;
    E graph;
    graph.Initialize(&graphics);
    graph.SetAssets(&assets);
    auto settings = graph.GetSettings();
    settings.domain = E::Domain::PostProcess;
    settings.blend = E::Blend::Opaque;
    graph.SetSettings(settings);
    const int out = Output(graph);
    graph.Select({1, 2, 3});
    graph.DeleteSelection();
    const int uv = graph.AddNode(T::ScreenUV), texel = graph.AddNode(T::TexelSize),
              radius = graph.AddNode(T::Float), dir = graph.AddNode(T::Vector2),
              multiply = graph.AddNode(T::Multiply), code = graph.AddNode(T::CustomHLSL);
    graph.RenameNode(radius, "ぼかし幅（ピクセル）");
    graph.RenameNode(dir, "ぼかす方向");
    graph.SetValue(radius, {3, 0, 0, 0});
    graph.SetValue(dir, direction == 0 ? std::array<float, 4>{1, 0, 0, 0}
                                       : std::array<float, 4>{0, 1, 0, 0});
    auto info = graph.FindNode(radius)->presentation;
    info.exposed = true;
    info.range = true;
    info.minimum = 0;
    info.maximum = 64;
    info.step = .01f;
    info.description = "1ピクセルの幅を使って解像度に依存しないぼかし幅を指定します。";
    Check(graph.ConfigureParameter(radius, info, error), error);
    Check(graph.Connect(texel, "Value", multiply, "A", error) &&
              graph.Connect(dir, "Value", multiply, "B", error),
          error);
    Check(
        graph.ConfigureCustomHLSL(
            code,
            {{"UV", "画面UV", V::Vector2},
             {"Step", "1ピクセルの移動", V::Vector2},
             {"Radius", "半径", V::Float}},
            V::Vector4,
            "float4 sum=0; const float w[5]={.0625,.25,.375,.25,.0625}; [unroll] for(int i=0;i<5;++i){float2 uv=UV+Step*Radius*(i-2); sum+=w[i]*gTexture.SampleLevel(gSampler,GraphSceneUV(uv,gGraphView),0);} return sum;",
            "", error) &&
            graph.Connect(uv, "Value", code, "UV", error) &&
            graph.Connect(multiply, "Value", code, "Step", error) &&
            graph.Connect(radius, "Value", code, "Radius", error) &&
            graph.Connect(code, "Value", out, "Color", error),
        error);
    graph.Select({uv, texel, dir, multiply, radius, code});
    graph.Arrange();
    graph.AddComment(0, 0, true);
    graph.SetGraphName(direction == 0 ? "CG2_BlurHorizontal" : "CG2_BlurVertical");
    graph.CaptureParameterDefaults();
    const std::string file = std::string("Resources/Shaders/ScreenEffects/") +
                             (direction == 0 ? "BlurHorizontal" : "BlurVertical") +
                             ".shadergraph.json";
    if (exporting || !std::filesystem::exists(file)) {
        Check(graph.SaveGraph(file) && graph.SaveAndCompile(), graph.Status());
        GraphAsset(assets, file);
        auto def = std::string("Resources/Shaders/ScreenEffects/") +
                   graph.GetNodes().front().name; // disabled below by graph ID lookup
        (void)def;
        std::string text;
        const auto jsonFile = std::string("Resources/Shaders/ScreenEffects/") +
                              (direction == 0 ? "CG2_BlurHorizontal" : "CG2_BlurVertical") +
                              ".post.json";
        Check(VisualScriptAuthoring::ReadText(jsonFile, text, error), error);
        auto data = Parse(text);
        data.object["enabled"] = VisualScriptJson::Boolean(false);
        Write(jsonFile, VisualScriptJson::Dump(data, true) + "\n");
    }
}
class TestStackFeature : public IRenderFeature {
  public:
    PostEffectService* service;
    std::shared_ptr<PostEffectDefinition> data;
    PostScope scope = PostScope::Scene;
    float weight = 1;
    PostEffectPlayer* player = nullptr;
    const CameraComponent* camera = nullptr;
    RenderView::Kind runtimeKind = RenderView::Kind::Game;
    TestStackFeature(PostEffectService* s, std::shared_ptr<PostEffectDefinition> d)
        : service(s), data(std::move(d)) {
    }
    bool EditorPreviewOnly() const override {
        return true;
    }
    bool IsScreenEffect() const override {
        return true;
    }
    FeatureDescription Describe() const override {
        return {"Post.SystemTest", "System test", false, {}};
    }
    void Build(RenderDevice&, RenderGraph& graph, RenderView& view,
               const FeatureSettings&) override {
        if (player) {
            const auto oldKind = view.kind;
            const auto* oldCamera = view.camera;
            view.kind = runtimeKind;
            view.camera = camera;
            player->Build(graph, view);
            view.kind = oldKind;
            view.camera = oldCamera;
        } else
            service->Build(*data, graph, view, weight, scope, "SystemTest");
    }
};
void SystemGPU(bool exporting) {
    Engine engine;
    engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
    auto* graphics = engine.GetGraphics();
    auto* assets = engine.GetAssetManager();
    auto* dx = graphics->Renderer().Device().dx;
    std::string error;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> queue;
    dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&queue));
    if (queue) {
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
        queue->ClearStoredMessages();
    }
    graphics->BeginDraw();
    graphics->SetMaterialAssets(assets);
    graphics->SetSsaoEnabled(false);
    graphics->SetBloomEnabled(false);
    graphics->SetAntiAliasingMode(AntiAliasingMode::None);
    MakeBlur(*graphics, *assets, 0, exporting);
    MakeBlur(*graphics, *assets, 1, exporting);
    const auto h = GraphAsset(*assets,
                              "Resources/Shaders/ScreenEffects/BlurHorizontal.shadergraph.json"),
               v = GraphAsset(*assets,
                              "Resources/Shaders/ScreenEffects/BlurVertical.shadergraph.json"),
               chromatic = GraphAsset(
                   *assets, "Resources/Shaders/ScreenEffects/ChromaticAberration.shadergraph.json"),
               crt = GraphAsset(*assets, "Resources/Shaders/ScreenEffects/CRT.shadergraph.json");
    E combine;
    combine.Initialize(graphics);
    combine.SetAssets(assets);
    auto settings = combine.GetSettings();
    settings.domain = E::Domain::PostProcess;
    settings.blend = E::Blend::Opaque;
    combine.SetSettings(settings);
    combine.Select({1, 2, 3});
    combine.DeleteSelection();
    const int original = combine.AddNode(T::OriginalSceneColor),
              processed = combine.AddNode(T::SceneColor), amount = combine.AddNode(T::Float),
              mix = combine.AddNode(T::Lerp);
    combine.SetValue(amount, {.7f, 0, 0, 0});
    combine.RenameNode(amount, "ぼかしの強さ");
    auto info = combine.FindNode(amount)->presentation;
    info.exposed = true;
    info.range = true;
    info.minimum = 0;
    info.maximum = 1;
    info.description = "元映像と2段階のぼかし結果を混ぜます。";
    Check(combine.ConfigureParameter(amount, info, error) &&
              combine.Connect(original, "Value", mix, "A", error) &&
              combine.Connect(processed, "Value", mix, "B", error) &&
              combine.Connect(amount, "Value", mix, "T", error) &&
              combine.Connect(mix, "Value", Output(combine), "Color", error),
          error);
    combine.Select({original, processed, amount, mix});
    combine.Arrange();
    combine.AddComment(0, 0, true);
    combine.SetGraphName("CG2_BlurComposite");
    combine.CaptureParameterDefaults();
    const std::string combineFile =
        "Resources/Shaders/ScreenEffects/BlurComposite.shadergraph.json";
    if (exporting || !std::filesystem::exists(combineFile)) {
        Check(combine.SaveGraph(combineFile) && combine.SaveAndCompile(), combine.Status());
        std::string text;
        const std::string def = "Resources/Shaders/ScreenEffects/CG2_BlurComposite.post.json";
        Check(VisualScriptAuthoring::ReadText(def, text, error), error);
        auto data = Parse(text);
        data.object["enabled"] = VisualScriptJson::Boolean(false);
        Write(def, VisualScriptJson::Dump(data, true) + "\n");
    }
    const auto composite = GraphAsset(*assets, combineFile);
    PostStackAsset blur;
    blur.entries = {{"horizontal", h}, {"vertical", v}, {"composite", composite}};
    std::string blurGuid;
    const auto stackFile = "Resources/Shaders/ScreenEffects/SoftFocus.poststack";
    if (exporting || !std::filesystem::exists(stackFile))
        Check(assets->Effects().Save(stackFile, blur, "", blurGuid, error), error);
    else
        blurGuid = assets->Import(stackFile, AssetType::PostStack, &error);
    Check(!blurGuid.empty(), error);
    auto definition = assets->Effects().Load(blurGuid, error);
    Check(definition && definition->data.entries.size() == 3, error);
    auto wrapper = std::make_unique<TestStackFeature>(&assets->Effects(), definition);
    auto* feature = wrapper.get();
    Check(graphics->Renderer().RegisterFeature(std::move(wrapper), &error), error);
    Scene scene;
    scene.SetAssetManager(assets);
    auto& owner = scene.CreateGameObject("Effect Owner");
    auto& camera = scene.CreateGameObject("Camera");
    camera.AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
    Write(
        "Resources/PostCube.obj",
        "v -0.5 -0.5 -0.5\nv 0.5 -0.5 -0.5\nv 0.5 0.5 -0.5\nv -0.5 0.5 -0.5\nv -0.5 -0.5 0.5\nv 0.5 -0.5 0.5\nv 0.5 0.5 0.5\nv -0.5 0.5 0.5\nf 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 8 7\nf 4 7 3\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n");
    auto model =
        assets->LoadModel(assets->ImportModel("Resources/PostCube.obj", &error), false, &error);
    Check(model != nullptr, error);
    auto* renderer = scene.CreateGameObject("Pattern").AddComponent<ModelRendererComponent>(
        model, graphics->LoadTexture("Resources/white.png"));
    E pattern;
    pattern.Initialize(graphics);
    pattern.SetGraphName("PostSystemPattern");
    const int pos = pattern.AddNode(T::ObjectPosition), code = pattern.AddNode(T::CustomHLSL);
    Check(pattern.ConfigureCustomHLSL(
              code, {{"P", "位置", V::Vector3, E::Space::Object}}, V::Vector4,
              "return float4(.15+.8*frac(P*float3(7,11,13)+.5),1);", "", error) &&
              pattern.Connect(pos, "Value", code, "P", error) &&
              pattern.Connect(code, "Value", Output(pattern), "Color", error),
          error);
    Check(pattern.SaveGraph("Resources/PostSystemPattern.shadergraph.json") &&
              pattern.SaveAndCompile(),
          pattern.Status());
    renderer->SetShaderMaterial(0, graphics->CreateMaterial("PostSystemPattern"));
    const auto pixels = [&](bool on) {
        auto texture =
            graphics->RenderMaterialPreview(scene, 0, .4f, .2f, 3, {.2f, .3f, .5f, 1}, 1, 2, false,
                                            "PostSystems", on ? "Post.SystemTest" : "", error, 131);
        Check(texture != nullptr, error);
        return ReadTexture(*graphics, texture);
    };
    const auto baseline = pixels(false);
    feature->weight = 0;
    Check(pixels(true) == baseline, "Zero universal strength changed pixels");
    feature->weight = 1;
    auto monochrome = assets->Effects().Load(crt, error);
    Check(monochrome != nullptr, error);
    feature->data = monochrome;
    for (auto scope : {PostScope::Scene, PostScope::BeforeUI, PostScope::AfterUI}) {
        feature->scope = scope;
        Check(pixels(true) != baseline, "Scope effect did not change GPU pixels");
        feature->weight = .4f;
        Check(pixels(true) != baseline, "Fractional strength did not blend");
        feature->weight = 1;
    }
    feature->data = definition;
    feature->scope = PostScope::Scene;
    const auto blurred = pixels(true);
    Check(blurred != baseline, "Multipass blur had no effect");
    SaveBitmap("PostSoftFocus.bmp", blurred, 131, 131);
    auto mixParameters = assets->Effects().Parameters(*definition);
    auto mixParam = std::find_if(mixParameters.begin(), mixParameters.end(),
                                 [](const auto& p) { return p.key.starts_with("composite/"); });
    Check(mixParam != mixParameters.end(), "Missing composite parameter");
    feature->data = std::make_shared<PostEffectDefinition>(*definition);
    feature->data->data.entries.back()
        .parameters[mixParam->key.substr(std::string("composite/").size())] = 0;
    Check(pixels(true) == baseline, "Original scene snapshot was changed by previous passes");
    feature->data = definition;
    auto repeated = std::make_shared<PostEffectDefinition>(*monochrome);
    repeated->data.entries = {{"first", crt}, {"second", crt}};
    feature->data = repeated;
    Check(pixels(true) != baseline, "Repeated graph instances failed");
    const auto lens =
        GraphAsset(*assets, "Resources/Shaders/ScreenEffects/LensDistortion.shadergraph.json");
    auto lensDefinition = assets->Effects().Load(lens, error);
    Check(lensDefinition != nullptr, error);
    auto order = std::make_shared<PostEffectDefinition>(*monochrome);
    order->graphs.insert(lensDefinition->graphs.begin(), lensDefinition->graphs.end());
    order->data.entries = {{"crt", crt}, {"lens", lens}};
    feature->data = order;
    const auto forward = pixels(true);
    std::reverse(order->data.entries.begin(), order->data.entries.end());
    Check(pixels(true) != forward, "Stack reordering did not change pixels");
    auto* panel = scene.CreateGameObject("Scope Panel")
                      .AddComponent<UIElementComponent>(UIElementComponent::Kind::Panel);
    panel->position = {0, 0, 0};
    panel->size = {1280, 720, 0};
    panel->color = {.2f, .9f, .3f, 1};
    const auto uiBaseline = pixels(false);
    const size_t center = (65u * 131u + 65u) * 4u;
    feature->data = monochrome;
    feature->scope = PostScope::BeforeUI;
    const auto beforeUI = pixels(true);
    Check(std::equal(uiBaseline.begin() + center, uiBaseline.begin() + center + 4,
                     beforeUI.begin() + center),
          "Before-UI scope modified UI");
    feature->scope = PostScope::AfterUI;
    const auto afterUI = pixels(true);
    Check(!std::equal(uiBaseline.begin() + center, uiBaseline.begin() + center + 4,
                      afterUI.begin() + center),
          "After-UI scope did not affect game UI");
    panel->visible = false;
    feature->scope = PostScope::Scene;
    feature->data = definition;
    const auto projectSettings = graphics->Renderer().SettingsJson();
    PostPlayOptions targetedGPU;
    targetedGPU.camera = camera.GetId();
    targetedGPU.hold = 5;
    targetedGPU.release = 0;
    Check(scene.PostEffects().Play(chromatic, owner.GetId(), targetedGPU, error) != 0, error);
    feature->player = &scene.PostEffects();
    feature->camera = camera.GetComponent<CameraComponent>();
    Check(pixels(true) != baseline, "Runtime effect not visible on requested camera");
    feature->camera = nullptr;
    Check(pixels(true) == baseline, "Runtime effect leaked to another camera");
    feature->camera = camera.GetComponent<CameraComponent>();
    feature->runtimeKind = RenderView::Kind::EditorScene;
    Check(pixels(true) == baseline, "Runtime effect leaked to editor scene view");
    feature->runtimeKind = RenderView::Kind::Game;
    scene.PostEffects().Tick(5);
    Check(pixels(true) == baseline && graphics->Renderer().SettingsJson() == projectSettings,
          "Completed runtime effect left changes");
    feature->player = nullptr;

    // Repeated requests must reuse render textures rather than grow the cache for each ID.
    PostPlayOptions loopOptions;
    loopOptions.hold = 1;
    loopOptions.release = 0;
    feature->player = &scene.PostEffects();
    feature->camera = nullptr;
    size_t textureCount = 0;
    for (int i = 0; i < 10; ++i) {
        Check(scene.PostEffects().Play(chromatic, owner.GetId(), loopOptions, error) != 0, error);
        Check(pixels(true) != baseline, "Repeated transient effect failed");
        if (i == 1)
            textureCount = graphics->Renderer().Device().resources.Textures().size();
        if (i > 1)
            Check(graphics->Renderer().Device().resources.Textures().size() == textureCount,
                  "Per-request GPU texture leak");
        scene.PostEffects().Tick(1);
    }
    feature->player = nullptr;
    const auto playerOptions = PostPlayOptions{};
    auto request =
        owner.GetScene()->PostEffects().Play(chromatic, owner.GetId(), playerOptions, error);
    Check(request && scene.PostEffects().IsPlaying(chromatic), error);
    scene.PostEffects().Tick(.1f);
    PostPlayOptions weaker = playerOptions;
    weaker.strength = .01f;
    weaker.repeat = PostRepeat::Stronger;
    auto ignored = scene.PostEffects().Play(chromatic, owner.GetId(), weaker, error);
    Check(ignored &&
              scene.PostEffects().RequestStatus(ignored) == PostEffectPlayer::Status::Cancelled &&
              scene.PostEffects().RequestStatus(request) == PostEffectPlayer::Status::Running,
          "Stronger repeat priority");
    auto replacement = scene.PostEffects().Play(chromatic, owner.GetId(), playerOptions, error);
    Check(replacement &&
              scene.PostEffects().RequestStatus(request) == PostEffectPlayer::Status::Cancelled,
          "Restart cancellation");
    scene.SetRuntimeUpdateEnabled(false);
    scene.Update(2);
    Check(scene.PostEffects().RequestStatus(replacement) == PostEffectPlayer::Status::Running,
          "Paused scene advanced post effect");
    scene.PostEffects().Tick(1);
    Check(scene.PostEffects().RequestStatus(replacement) == PostEffectPlayer::Status::Completed,
          "Completion");
    auto extend = playerOptions;
    extend.repeat = PostRepeat::Extend;
    auto first = scene.PostEffects().Play(chromatic, owner.GetId(), playerOptions, error);
    scene.PostEffects().Tick(.1f);
    auto extended = scene.PostEffects().Play(chromatic, owner.GetId(), extend, error);
    Check(first && extended &&
              scene.PostEffects().RequestStatus(first) == PostEffectPlayer::Status::Cancelled,
          error);
    scene.PostEffects().Tick(.26f);
    Check(scene.PostEffects().RequestStatus(extended) == PostEffectPlayer::Status::Running,
          "Extend lost remaining duration");
    scene.PostEffects().Tick(1);
    Check(scene.PostEffects().RequestStatus(extended) == PostEffectPlayer::Status::Completed,
          "Extend never completed");
    auto targeted = playerOptions;
    targeted.camera = camera.GetId();
    Check(EngineAPI::PostEffects::Play(owner, chromatic, targeted, error), error);
    Check(scene.PostEffects().IsPlaying(chromatic, camera.GetId()) &&
              !scene.PostEffects().IsPlaying(crt),
          "Camera filter");
    scene.PostEffects().Stop();
    const auto p = assets->Effects().Parameters(*definition).front();
    const double value = std::clamp(p.value + .1, p.minimum, p.maximum);
    Check(EngineAPI::PostEffects::Set(owner, blurGuid, 0, p.key, value, error), error);
    double actual = 0;
    Check(EngineAPI::PostEffects::Get(owner, blurGuid, 0, p.key, actual, error) && actual == value,
          error);
    auto tween =
        EngineAPI::PostEffects::Tween(owner, blurGuid, 0, p.key, value, p.minimum, .1f, 0, error);
    Check(tween != 0, error);
    scene.PostEffects().Tick(.1f);
    Check(scene.PostEffects().RequestStatus(tween) == PostEffectPlayer::Status::Completed &&
              EngineAPI::PostEffects::Get(owner, blurGuid, 0, p.key, actual, error) &&
              actual == p.minimum,
          "Tween completion/value");
    scene.PostEffects().Stop();
    Check(EngineAPI::PostEffects::Get(owner, blurGuid, 0, p.key, actual, error) &&
              actual == p.value,
          "Stop did not restore asset defaults");
    VisualScriptGraph vs;
    const int start = vs.AddNode(VisualScriptNodeType::EventStart).id,
              play = vs.AddNode(VisualScriptNodeType::PlayPostEffect).id,
              next = vs.AddNode(VisualScriptNodeType::PrintFloat).id,
              done = vs.AddNode(VisualScriptNodeType::PrintFloat).id;
    auto* n = vs.FindNode(play);
    n->effectAsset = chromatic;
    Check(vs.Connect(start, 0, play, 0, &error) && vs.Connect(play, 0, next, 0, &error) &&
              vs.Connect(play, 1, done, 0, &error),
          error);
    VisualScriptRuntime runtime;
    runtime.ResetVariables(vs);
    Check(runtime.ExecuteEvent(vs, VisualScriptNodeType::EventStart, owner, nullptr, 0, error),
          error);
    const auto visited = [&](int id) {
        return std::any_of(runtime.GetExecutionTrace().begin(), runtime.GetExecutionTrace().end(),
                           [&](const auto& t) {
                               return t.kind == VisualScriptRuntime::TraceKind::Node &&
                                      t.nodeId == id;
                           });
    };
    Check(visited(next) && !visited(done), "Next and Completed timing");
    scene.PostEffects().Tick(1);
    Check(runtime.Tick(vs, owner, nullptr, 1, error) && visited(done), error);
    runtime.ResetVariables(vs);
    Check(runtime.ExecuteEvent(vs, VisualScriptNodeType::EventStart, owner, nullptr, 0, error),
          error);
    scene.PostEffects().Stop();
    Check(runtime.Tick(vs, owner, nullptr, 1, error) && !visited(done),
          "Cancelled effect emitted old completion");
    auto* invalid = vs.FindNode(play);
    invalid->effectAsset = "missing-effect-guid";
    runtime.ResetVariables(vs);
    Check(!runtime.ExecuteEvent(vs, VisualScriptNodeType::EventStart, owner, nullptr, 0, error) &&
              !runtime.GetRuntimeErrors().empty(),
          "Missing effect did not report runtime error");
    Check(runtime.GetRuntimeErrors().back().ownerName == "Effect Owner" &&
              runtime.GetRuntimeErrors().back().nodeId == play,
          "Effect error lost object/node context");
    {
        Scene timing;
        timing.SetAssetManager(assets);
        auto session = std::make_shared<GameSession>();
        timing.SetGameSession(session);
        timing.SetRuntimeUpdateEnabled(true);
        auto& actor = timing.CreateGameObject("Timing");
        PostPlayOptions options;
        options.hold = .02f;
        options.release = 0;
        const auto id = timing.PostEffects().Play(chromatic, actor.GetId(), options, error);
        Check(id != 0, error);
        session->Pause();
        timing.Update(1);
        Check(timing.PostEffects().RequestStatus(id) == PostEffectPlayer::Status::Running,
              "Debugger pause advanced effect");
        session->RequestFrameStep();
        timing.Update(1);
        Check(timing.PostEffects().RequestStatus(id) == PostEffectPlayer::Status::Running,
              "Frame step advanced more than one frame");
        timing.Update(1);
        Check(timing.PostEffects().RequestStatus(id) == PostEffectPlayer::Status::Running,
              "Paused effect advanced after step");
        session->RequestFrameStep();
        timing.Update(1);
        Check(timing.PostEffects().RequestStatus(id) == PostEffectPlayer::Status::Completed,
              "Frame step did not advance effect");
        auto pending = timing.PostEffects().Play(chromatic, actor.GetId(), options, error);
        timing.DestroyGameObject(actor);
        timing.PostEffects().Tick(0);
        Check(timing.PostEffects().RequestStatus(pending) == PostEffectPlayer::Status::Cancelled,
              "Destroyed owner left effect running");
        timing.Clear();
        Check(!timing.HasPostEffects(), "Scene clear retained transient effects");
    }
    std::string source;
    Check(VisualScriptAuthoring::ReadText(stackFile, source, error), error);
    const auto revision = VisualScriptAuthoring::TextRevision(source);
    Write(stackFile, source + "\n");
    std::string id;
    Check(!assets->Effects().Save(stackFile, blur, revision, id, error),
          "External conflict was overwritten");
    Write(stackFile, source);
    graphics->EndDraw();
    graphics->FlushGpu();
    if (queue)
        for (UINT64 i = 0; i < queue->GetNumStoredMessages(); ++i) {
            SIZE_T size = 0;
            queue->GetMessage(i, nullptr, &size);
            std::vector<uint8_t> bytes(size);
            auto* m = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
            queue->GetMessage(i, m, &size);
            Check(m->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                      m->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
                  m->pDescription);
        }
    std::cout
        << "PASS: GPU scopes/strength/multipass, runtime repeat/pause/targeting/tween/stop, VS completion and conflict protection\n";
}
} // namespace
int main(int argc, char** argv) {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    std::cout.setf(std::ios::unitbuf);
    try {
        DataTests();
        GraphTests();
        if (argc > 1)
            SystemGPU(std::string(argv[1]) == "--export");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
