#include "EngineAPI.h"
#include "MaterialAssetService.h"
#include "VisualScriptMaterialNodes.h"
#include "VisualScriptMaterialUI.h"
#include "EditorMaterialAssets.h"
#include "EditorAssetActions.h"
#include "Engine.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "AssetManager.h"
#include "Material.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "ModelRendererComponent.h"
#include "PrefabManager.h"
#include "EditorHistory.h"
#include "VisualScriptRuntime.h"
#include "VisualScriptAuthoring.h"
#include "ShaderGraphEditor.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <d3d12sdklayers.h>
#include <crtdbg.h>
#include <fstream>
#include <sstream>
#include <iostream>
#include <limits>
#include <cmath>
using N = VisualScriptNodeType;
using S = ShaderParameterType;
using J = VisualScriptJson::JsonValue;
void Check(bool v, const std::string& text) {
    if (!v)
        throw std::runtime_error(text);
}
void Write(const std::string& path, const std::string& text) {
    std::string error;
    Check(VisualScriptAuthoring::WriteText(path, text, error), error);
}
std::string Read(const std::string& path) {
    std::string s, error;
    Check(VisualScriptAuthoring::ReadText(path, s, error), error);
    return s;
}
ShaderParameterValue Float(float n) {
    return {S::Float, {n, 0, 0, 0}, 0};
}
float Value(const std::shared_ptr<Material>& material, const std::string& id) {
    const auto* v = material->FindParameter(id);
    Check(v != nullptr, "Parameter missing: " + id);
    return v->floats[0];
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

void CPU() {
    MaterialAsset a;
    a.shaderName = "Code.Test";
    a.values.parameters["id"] = {"Speed", Float(1)};
    a.values.textures["tex"] = {"image-guid", false};
    std::string error;
    MaterialAsset b;
    Check(MaterialAsset::Read(a.Serialize(), b, error) && a.Serialize() == b.Serialize(), error);
    MaterialAsset compact;
    Check(
        MaterialAsset::Read(
            R"({"format":"CG2Material","version":1,"shaderGraphGuid":"graph-id","parameters":[{"id":"speed","type":"Float","value":0.5},{"id":"tint","type":"Color","value":[1,0.2,0.3,1]}],"textures":[{"id":"image","guid":"image-id","srgb":true}]})",
            compact, error) &&
            compact.values.parameters.at("speed").value.floats[0] == .5f &&
            compact.values.parameters.at("tint").value.type == S::Float4,
        "Compact material format");
    const auto original = b.Serialize();
    auto bad = a.Serialize();
    auto p = bad.find("\"Float\"");
    bad.replace(p, 7, "\"Unknown\"");
    Check(!MaterialAsset::Read(bad, b, error) && b.Serialize() == original,
          "Malformed asset mutated result");
    a.values.parameters["id"].value.floats[0] = (std::numeric_limits<float>::infinity)();
    bool rejected = false;
    try {
        rejected = !MaterialAsset::Read(a.Serialize(), b, error);
    } catch (const std::exception&) {
        rejected = true;
    }
    Check(rejected, "Nonfinite asset accepted");
    for (int i = static_cast<int>(N::AssignMaterialAsset);
         i <= static_cast<int>(N::PreloadMaterialTextures); ++i) {
        const auto type = static_cast<N>(i);
        VisualScriptGraph graph;
        graph.Clear();
        auto& n = graph.AddNode(type);
        const int id = n.id;
        n.materialBasis = "base";
        n.materialSlotName = "Body";
        n.materialImage = "texture";
        n.stringValue = "fixed-id";
        for (const auto& parameter : VisualScriptAuthoring::GetParameters(type))
            Check(VisualScriptAuthoring::SetParameter(
                      n, parameter.id, VisualScriptAuthoring::GetParameter(n, parameter), error),
                  std::string(VisualScriptGraph::GetNodeTypeName(type)) + ": " + error);
        VisualScriptGraph read;
        Check(read.LoadFromJson(graph.ToJson(), error) &&
                  read.FindNode(id)->materialBasis == "base" &&
                  read.FindNode(id)->materialSlotName == "Body",
              error);
        for (auto direction :
             {VisualScriptGraph::PinDirection::Input, VisualScriptGraph::PinDirection::Output}) {
            const auto pins = direction == VisualScriptGraph::PinDirection::Input
                                  ? VisualScriptGraph::GetInputPins(type)
                                  : VisualScriptGraph::GetOutputPins(type);
            for (int k = 0; k < static_cast<int>(pins.size()); ++k) {
                int resolved = -1;
                const auto name = VisualScriptAuthoring::GetPinName(type, direction, k);
                Check(
                    !name.empty() &&
                        VisualScriptAuthoring::ResolvePin(type, direction, name, resolved, error) &&
                        resolved == k,
                    "Named material pin roundtrip");
            }
        }
    }
    VisualScriptGraph legacy;
    auto& n = legacy.AddNode(N::SetMaterialFloat);
    Check(VisualScriptAuthoring::SetParameter(n, "Parameter", VisualScriptJson::String("Speed"),
                                              error) &&
              n.stringValue == "Speed",
          "Legacy Float edit API");
    std::cout
        << "PASS: material schema/atomic rejection, 19 node schemas/named pins, stable settings and legacy Float authoring\n";
}
void GPU() {
    Engine engine;
    engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
    auto* g = engine.GetGraphics();
    auto* assets = engine.GetAssetManager();
    auto* shaders = g->GetShaderManager();
    auto* dx = g->Renderer().Device().dx;
    auto& service = assets->Materials();
    std::string error;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> queue;
    dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&queue));
    if (queue) {
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
        queue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
        queue->ClearStoredMessages();
    }
    g->BeginDraw();
    g->SetMaterialAssets(assets);
    g->SetSsaoEnabled(false);
    g->SetBloomEnabled(false);
    g->SetAntiAliasingMode(AntiAliasingMode::None);
    ShaderGraphEditor graph;
    graph.Initialize(g);
    graph.SetAssets(assets);
    graph.CreatePreset(ShaderGraphEditor::Preset::Basic);
    graph.SetGraphName("ReusableGraph");
    const auto color = graph.FindNode(2)->propertyId, rough = graph.FindNode(4)->propertyId;
    const int v2 = graph.AddNode(ShaderGraphEditor::NodeType::Vector2),
              v3 = graph.AddNode(ShaderGraphEditor::NodeType::Vector3),
              v4 = graph.AddNode(ShaderGraphEditor::NodeType::Vector4),
              texture = graph.AddNode(ShaderGraphEditor::NodeType::TextureReference);
    const auto image = graph.FindNode(texture)->propertyId;
    const int sample = graph.AddNode(ShaderGraphEditor::NodeType::TextureSample),
              multiply = graph.AddNode(ShaderGraphEditor::NodeType::Multiply);
    Check(graph.Connect(texture, "Value", sample, "Texture", error) &&
              graph.Connect(2, "Value", multiply, "A", error) &&
              graph.Connect(sample, "Value", multiply, "B", error) &&
              graph.Connect(multiply, "Value", 1, "BaseColor", error),
          error);
    Check(graph.SaveGraph("Resources/Water.shadergraph.json"), graph.Status());
    std::string guid;
    Check(EditorMaterialAssets::CreateFromGraph(graph, "Resources/Water.material", guid, error),
          error);
    auto source = service.Source(guid, error);
    Check(source && !source->data.shaderGraphGuid.empty() && error.empty(), error);
    const auto shader = source->shaderName;
    const auto generation = shaders->GetShaderGeneration(shader);
    const auto stamp = std::filesystem::last_write_time("Resources/Water.material");
    std::string savedGuid;
    Check(service.Save("Resources/Water.material", source->data, source->revision, savedGuid,
                       error) &&
              savedGuid == guid &&
              std::filesystem::last_write_time("Resources/Water.material") == stamp,
          "No-op material save changed file/GUID");
    auto a = assets->LoadMaterial(guid, &error), b = assets->LoadMaterial(guid, &error);
    Check(a && b && a != b && error.empty(), error);
    auto edited = source->data;
    edited.values.parameters[rough] = {"Roughness", Float(.2f)};
    Check(service.Save("Resources/Water.material", edited, source->revision, savedGuid, error),
          error);
    Check(Value(b, rough) == .2f, "Shared default not inherited");
    Check(a->SetParameter(rough, Float(.2f), error), error);
    edited.values.parameters[rough].value = Float(.8f);
    Check(service.Save("Resources/Water.material", edited, source->revision, savedGuid, error),
          error);
    Check(Value(a, rough) == .2f && Value(b, rough) == .8f &&
              a->LocalOverrides().parameters.contains(rough),
          "Explicit equal override lost");
    a->ResetParameter(rough);
    Check(Value(a, rough) == .8f, "Local reset did not inherit shared value");
    Write(
        "Resources/Cube.obj",
        "v -0.5 -0.5 -0.5\nv 0.5 -0.5 -0.5\nv 0.5 0.5 -0.5\nv -0.5 0.5 -0.5\nv -0.5 -0.5 0.5\nv 0.5 -0.5 0.5\nv 0.5 0.5 0.5\nv -0.5 0.5 0.5\nf 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 8 7\nf 4 7 3\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n");
    const auto modelGuid = assets->ImportModel("Resources/Cube.obj", &error);
    auto model = assets->LoadModel(modelGuid, false, &error);
    Check(model != nullptr, error);
    const int white = g->LoadTexture("Resources/white.png");
    Scene scene("Materials");
    scene.SetAssetManager(assets);
    scene.SetRuntimeUpdateEnabled(false);
    scene.SetMediaServices(nullptr, shaders);
    auto& oa = scene.CreateGameObject("A");
    auto& ob = scene.CreateGameObject("B");
    oa.GetTransform().GetLocalTransform().translate = {-.8f, 0, 0};
    ob.GetTransform().GetLocalTransform().translate = {.8f, 0, 0};
    auto* ra = oa.AddComponent<ModelRendererComponent>(model, white, modelGuid);
    auto* rb = ob.AddComponent<ModelRendererComponent>(model, white, modelGuid);
    ra->SetShaderMaterial(0, a);
    rb->SetShaderMaterial(0, b);
    SceneSerializer serializer;
    serializer.Initialize(assets, g, engine.GetInputManager(), white, {});
    std::string before, after;
    Check(serializer.SerializeToString(scene, before, error), error);
    Scene dropScene;
    Check(serializer.DeserializeFromString(dropScene, before, error, false), error);
    EditorHistory history;
    history.Initialize(&serializer);
    std::string dropBefore;
    Check(history.Capture(dropScene, dropBefore, error), error);
    auto* dropObject = dropScene.FindGameObject("A");
    const auto dropId = dropObject->GetId();
    auto* dropRenderer = dropObject->GetComponent<ModelRendererComponent>();
    dropRenderer->SetShaderMaterial(0, nullptr);
    Check(history.Capture(dropScene, dropBefore, error), error);
    EditorAssetActions::Request drop;
    drop.target = EditorAssetActions::Target::MaterialAsset;
    drop.guid = guid;
    drop.object = dropId;
    drop.component = dropRenderer->GetPrefabComponentId();
    drop.material = 0;
    uint64_t created = 0;
    Check(
        EditorAssetActions::Execute(dropScene, *assets, nullptr, drop, white, "", created, error) &&
            history.Commit(dropScene, "Assign material", dropBefore, dropId, dropId, error),
        error);
    uint64_t selection = dropId;
    Check(history.Undo(dropScene, selection, error) &&
              !dropScene.FindGameObject(dropId)
                   ->GetComponent<ModelRendererComponent>()
                   ->GetAuthoredShaderMaterial(0) &&
              selection == dropId,
          "Material assignment undo/selection");
    Check(history.Redo(dropScene, selection, error) &&
              dropScene.FindGameObject(dropId)
                      ->GetComponent<ModelRendererComponent>()
                      ->GetAuthoredShaderMaterial(0)
                      ->AssetGuid() == guid,
          "Material assignment redo");
    const auto preview = [&]() {
        auto image = g->RenderMaterialPreview(scene, 0, .2f, .15f, 4.8f, {.01f, .01f, .01f, 1}, 1,
                                              2, false, "MaterialTests", "", error);
        Check(image != nullptr, error);
        return ReadTexture(*g, image);
    };
    const auto oldPixels = preview();
    ShaderParameterValue red{S::Float4, {1, .03f, .02f, 1}, 0};
    Check(EngineAPI::Materials::Set(oa, 0, color, red, error), error);
    auto runtime = ra->GetShaderMaterial(0);
    const auto newPixels = preview();
    Check(oldPixels != newPixels && ra->GetShaderMaterial(0) != a && rb->GetShaderMaterial(0) == b,
          "Runtime render/instance isolation");
    for (int i = 0; i < 20; ++i)
        Check(EngineAPI::Materials::Set(oa, 0, rough, Float(.4f), error), error);
    Check(ra->GetShaderMaterial(0) == runtime && Value(b, rough) == .8f &&
              shaders->GetShaderGeneration(shader) == generation,
          "Per-frame copies or recompiles");
    Check(serializer.SerializeToString(scene, after, error) && before == after,
          "Runtime values leaked into authored scene");
    Scene copy;
    Check(serializer.DeserializeFromString(copy, after, error, false), error);
    Check(copy.FindGameObject("A")
                  ->GetComponent<ModelRendererComponent>()
                  ->GetShaderMaterial(0)
                  ->AssetGuid() == guid,
          "Material reference roundtrip");
    Check(EngineAPI::Materials::Reset(oa, 0, rough, error) &&
              Value(ra->GetShaderMaterial(0), rough) == .8f,
          error);
    Bitmap("Resources/Blue.bmp", true);
    const auto blue = assets->ImportTexture("Resources/Blue.bmp", &error);
    Check(EngineAPI::Materials::SetImage(oa, 0, image, blue, false, error) &&
              ra->GetShaderMaterial(0)->TextureOverrides().at(image).guid == blue &&
              !b->TextureOverrides().contains(image),
          error);
    const auto texturedPixels = preview();
    Check(texturedPixels != newPixels, "Runtime texture change did not affect GPU sampling");
    auto& plain = scene.CreateGameObject("Plain");
    auto* plainRenderer = plain.AddComponent<ModelRendererComponent>(model, white, modelGuid);
    Check(EngineAPI::Materials::Assign(plain, 0, guid, error) &&
              EngineAPI::Materials::Set(plain, 0, rough, Float(.9f), error) &&
              !plainRenderer->GetAuthoredShaderMaterial(0),
          "Assign/update material on a standard model");
    Check(EngineAPI::Materials::Reset(plain, 0, "", error) && !plainRenderer->GetShaderMaterial(0),
          "Reset runtime material binding");
    VisualScriptGraph script;
    script.Clear();
    const int start = script.AddNode(N::EventStart).id;
    auto& set = script.AddNode(N::SetMaterialColor);
    set.stringValue = color;
    set.vectorValue = {.1f, .7f, .3f};
    set.floatValue = .75f;
    const int setId = set.id;
    Check(script.Connect(start, 0, setId, 0, &error), error);
    VisualScriptRuntime vm;
    vm.ResetVariables(script);
    Check(vm.ExecuteEvent(script, N::EventStart, oa, nullptr, .016f, error), error);
    ShaderParameterValue current;
    Check(EngineAPI::Materials::Get(oa, 0, color, current, error) && current.floats[1] == .7f &&
              current.floats[3] == .75f,
          "Visual Script Color set");
    const std::vector<std::pair<N, std::string>> vectors{
        {N::SetMaterialVector2, graph.FindNode(v2)->propertyId},
        {N::SetMaterialVector3, graph.FindNode(v3)->propertyId},
        {N::SetMaterialVector4, graph.FindNode(v4)->propertyId}};
    for (const auto& [type, id] : vectors) {
        script.Clear();
        const int event = script.AddNode(N::EventStart).id;
        auto& node = script.AddNode(type);
        node.stringValue = id;
        node.vectorValue = {2, 3, 4};
        node.floatValue = 5;
        const int action = node.id;
        Check(script.Connect(event, 0, action, 0, &error), error);
        vm.ResetVariables(script);
        Check(vm.ExecuteEvent(script, N::EventStart, oa, nullptr, .016f, error), error);
        Check(EngineAPI::Materials::Get(oa, 0, id, current, error) && current.floats[0] == 2 &&
                  current.floats[1] == 3,
              "Vector node");
    }
    script.Clear();
    auto& variable = script.AddVariable(VisualScriptValueType::Vector3);
    variable.name = "Result";
    const int event = script.AddNode(N::EventStart).id;
    auto& get = script.AddNode(N::GetMaterialColor);
    get.stringValue = color;
    const int getId = get.id;
    auto& store = script.AddNode(N::SetVector3Variable);
    store.stringValue = "Result";
    const int storeId = store.id;
    Check(script.Connect(event, 0, storeId, 0, &error) &&
              script.Connect(getId, 0, storeId, 1, &error),
          error);
    vm.ResetVariables(script);
    Check(vm.ExecuteEvent(script, N::EventStart, oa, nullptr, .016f, error) &&
              vm.GetRuntimeVariables(&oa).at("Result").vector.y == .7f,
          "Color getter/pin values");
    script.Clear();
    script.AddVariable(VisualScriptValueType::Float).name = "Done";
    const int begin = script.AddNode(N::EventStart).id;
    auto& tween = script.AddNode(N::TweenMaterialFloat);
    tween.stringValue = rough;
    tween.boolValue = false;
    tween.floatValue = 0;
    tween.floatValueB = 1;
    tween.materialDuration = .6f;
    const int tweenId = tween.id;
    auto& done = script.AddNode(N::SetFloatVariable);
    done.stringValue = "Done";
    done.floatValue = 1;
    const int doneId = done.id;
    Check(script.Connect(begin, 0, tweenId, 0, &error) &&
              script.Connect(tweenId, 1, doneId, 0, &error),
          error);
    vm.ResetVariables(script);
    Check(vm.ExecuteEvent(script, N::EventStart, oa, nullptr, 0, error), error);
    ra->TickMaterialTweens(0);
    Check(vm.Tick(script, oa, nullptr, 0, error) && Value(ra->GetShaderMaterial(0), rough) == 0,
          "Pause advanced tween");
    ra->TickMaterialTweens(.3f);
    Check(vm.Tick(script, oa, nullptr, .3f, error) &&
              std::abs(Value(ra->GetShaderMaterial(0), rough) - .5f) < .001f &&
              vm.GetRuntimeVariables(&oa).at("Done").number == 0,
          "Tween half/early completion");
    ra->TickMaterialTweens(.3f);
    Check(vm.Tick(script, oa, nullptr, .3f, error) &&
              vm.GetRuntimeVariables(&oa).at("Done").number == 1,
          "Tween completion did not resume");
    vm.ResetVariables(script);
    Check(vm.ExecuteEvent(script, N::EventStart, oa, nullptr, 0, error) &&
              EngineAPI::Materials::Set(oa, 0, rough, Float(.25f), error),
          error);
    ra->TickMaterialTweens(1);
    Check(vm.Tick(script, oa, nullptr, 1, error) &&
              vm.GetRuntimeVariables(&oa).at("Done").number == 0 &&
              Value(ra->GetShaderMaterial(0), rough) == .25f,
          "Cancelled tween delivered stale completion");
    ShaderParameterValue whiteColor{S::Float4, {1, 1, 1, 1}, 0},
        clearColor{S::Float4, {0, 0, 0, 0}, 0};
    const auto request =
        EngineAPI::Materials::Tween(oa, 0, color, whiteColor, clearColor, 1, 0, error);
    Check(request != 0, error);
    ra->TickMaterialTweens(.5f);
    Check(EngineAPI::Materials::Get(oa, 0, color, current, error) && current.floats[0] == .5f &&
              current.floats[3] == .5f,
          "Color tween");
    auto invalid = script;
    invalid.FindNode(tweenId)->stringValue = "missing-fixed-id";
    vm.ResetVariables(invalid);
    Check(!vm.ExecuteEvent(invalid, N::EventStart, oa, nullptr, 0, error) &&
              !vm.GetRuntimeErrors().empty(),
          "Material runtime error not captured");
    Write(
        "Resources/Typed.PS.hlsl",
        "#include \"../Shaders/Object3d.hlsli\"\nfloat4 main(VertexShaderOutput input):SV_TARGET0{return float4(1,1,1,1);}\n");
    auto typed = EngineAPI::MaterialShaderBuilder("TypedAsset")
                     .Pixel("Resources/Typed.PS.hlsl")
                     .Bool("Enabled", false, "bool-id")
                     .Int("Mode", 0, "int-id")
                     .Build();
    std::ostringstream compiler;
    Check(shaders->RegisterMaterialShader(typed, compiler),
          compiler.str() + shaders->GetLastError());
    MaterialAsset typedAsset;
    typedAsset.shaderName = "TypedAsset";
    std::string typedGuid;
    Check(service.Save("Resources/Typed.material", typedAsset, "", typedGuid, error), error);
    ra->SetShaderMaterial(0, assets->LoadMaterial(typedGuid, &error));
    for (const auto kind : {N::SetMaterialBoolean, N::SetMaterialInteger}) {
        script.Clear();
        const int beginId = script.AddNode(N::EventStart).id;
        auto& action = script.AddNode(kind);
        action.stringValue = kind == N::SetMaterialBoolean ? "bool-id" : "int-id";
        action.floatValue = 42;
        action.boolValue = true;
        const int id = action.id;
        Check(script.Connect(beginId, 0, id, 0, &error), error);
        vm.ResetVariables(script);
        Check(vm.ExecuteEvent(script, N::EventStart, oa, nullptr, 0, error), error);
        Check(EngineAPI::Materials::Get(oa, 0, kind == N::SetMaterialBoolean ? "bool-id" : "int-id",
                                        current, error) &&
                  current.integer == (kind == N::SetMaterialBoolean ? 1 : 42),
              "Typed Boolean/Integer set");
    }
    for (const auto kind : {N::GetMaterialBoolean, N::GetMaterialInteger}) {
        script.Clear();
        const bool boolean = kind == N::GetMaterialBoolean;
        script.AddVariable(boolean ? VisualScriptValueType::Boolean : VisualScriptValueType::Float)
            .name = "TypedResult";
        const int beginId = script.AddNode(N::EventStart).id;
        auto& getNode = script.AddNode(kind);
        getNode.stringValue = boolean ? "bool-id" : "int-id";
        const int getNodeId = getNode.id;
        auto& storeNode = script.AddNode(boolean ? N::SetBooleanVariable : N::SetFloatVariable);
        storeNode.stringValue = "TypedResult";
        const int storeNodeId = storeNode.id;
        Check(script.Connect(beginId, 0, storeNodeId, 0, &error) &&
                  script.Connect(getNodeId, 0, storeNodeId, 1, &error),
              error);
        vm.ResetVariables(script);
        Check(vm.ExecuteEvent(script, N::EventStart, oa, nullptr, 0, error), error);
        const auto v = vm.GetRuntimeVariables(&oa).at("TypedResult");
        Check(boolean ? v.boolean : v.number == 42, "Typed getter");
    }
    ra->SetShaderMaterial(0, a);
    // Prefab inheritance, per-property updates, equal-value overrides, child objects and reset.
    Scene templates("Template");
    templates.SetAssetManager(assets);
    templates.SetRuntimeUpdateEnabled(false);
    auto& root = templates.CreateGameObject("Enemy");
    auto* templateRenderer = root.AddComponent<ModelRendererComponent>(model, white, modelGuid);
    auto templateMaterial = assets->LoadMaterial(guid, &error);
    templateMaterial->SetParameter(rough, Float(.3f), error);
    templateRenderer->SetShaderMaterial(0, templateMaterial);
    auto& child = templates.CreateGameObject("Child");
    child.SetParent(&root, false);
    child.AddComponent<ModelRendererComponent>(model, white, modelGuid)
        ->SetShaderMaterial(0, assets->LoadMaterial(guid, &error));
    PrefabManager prefabs;
    prefabs.Initialize(assets, g, engine.GetInputManager(), white, {});
    const auto prefab = prefabs.SavePrefab(root, "Resources/Enemy.prefab", error);
    Check(!prefab.empty(), error);
    auto* instance = prefabs.Instantiate(scene, prefab, nullptr, error);
    Check(instance != nullptr, error);
    const auto instanceId = instance->GetId();
    auto instanceMaterial =
        instance->GetComponent<ModelRendererComponent>()->GetAuthoredShaderMaterial(0);
    Check(Value(instanceMaterial, rough) == .3f && instanceMaterial->LocalOverrides().Empty() &&
              instanceMaterial->InheritedOverrides().parameters.contains(rough),
          "Prefab defaults not inherited");
    Check(instanceMaterial->SetParameter(rough, Float(.3f), error) &&
              instanceMaterial->SetParameter(color, red, error),
          error);
    templateMaterial->SetParameter(rough, Float(.6f), error);
    templateMaterial->SetParameter(color, whiteColor, error);
    Check(prefabs.SavePrefab(root, "Resources/Enemy.prefab", error) == prefab, error);
    instance = prefabs.RefreshInstance(scene, *instance, error);
    Check(instance && instance->GetId() == instanceId, error);
    instanceMaterial =
        instance->GetComponent<ModelRendererComponent>()->GetAuthoredShaderMaterial(0);
    Check(Value(instanceMaterial, rough) == .3f &&
              instanceMaterial->FindParameter(color)->floats[1] == .03f,
          "Prefab refresh lost explicit values");
    instanceMaterial->ResetParameter(rough);
    EditorMaterialAssets::ForgetPrefabOverride(
        *instance, instance->GetComponent<ModelRendererComponent>()->GetPrefabComponentId(), 0,
        "parameters", rough);
    instance = prefabs.RefreshInstance(scene, *instance, error);
    Check(instance &&
              Value(instance->GetComponent<ModelRendererComponent>()->GetAuthoredShaderMaterial(0),
                    rough) == .6f,
          "Prefab reset did not inherit updated value");
    // Raw external edits keep the last valid source, and stale saves are rejected.
    const auto good = Read("Resources/Water.material");
    const auto revision = source->revision;
    Write("Resources/Water.material", "{broken");
    service.Refresh(true);
    Check(!source->error.empty() && Value(b, rough) == .8f,
          "Broken external data replaced valid material");
    Check(!service.Save("Resources/Water.material", source->data, revision, savedGuid, error),
          "External conflict overwritten");
    Write("Resources/Water.material", good);
    service.Refresh(true);
    Check(source->error.empty(), source->error);
    // A graph asset may move while keeping its GUID, including a fresh material service.
    std::filesystem::create_directories("Resources/Moved");
    std::filesystem::rename("Resources/Water.shadergraph.json",
                            "Resources/Moved/Water.shadergraph.json");
    std::filesystem::rename("Resources/Water.shadergraph.json.meta",
                            "Resources/Moved/Water.shadergraph.json.meta");
    assets->RefreshAssets();
    MaterialAssetService fresh(assets, g);
    auto moved = fresh.Instantiate(guid, error);
    Check(moved && error.empty() && moved->FindParameter(rough), "Graph GUID relocation: " + error);
    ShaderGraphEditor renamed;
    renamed.Initialize(g);
    renamed.SetAssets(assets);
    Check(renamed.LoadGraph("Resources/Moved/Water.shadergraph.json") &&
              renamed.RenameNode(4, "RenamedRoughness") &&
              renamed.SaveGraph("Resources/Moved/Water.shadergraph.json"),
          renamed.Status());
    service.Refresh(true);
    Check(source->error.empty() && Value(b, rough) == .8f, "Stable parameter ID lost after rename");
    EditorMaterialAssets editor;
    editor.Initialize(assets, g);
    Check(editor.Open(guid, error), error);
    for (int frame = 0; frame < 4; ++frame) {
        g->EndDraw();
        g->BeginDraw();
        ImGui::SetNextWindowSize({1100, 720});
        editor.Draw(false, model, [](const auto&) {});
    }
    Check(ImGui::FindWindowByName("材質###Material Asset") != nullptr,
          "Material editor did not open");
    g->EndDraw();
    g->FlushGpu();
    if (queue)
        for (UINT64 i = 0; i < queue->GetNumStoredMessages(); ++i) {
            SIZE_T bytes = 0;
            queue->GetMessage(i, nullptr, &bytes);
            std::vector<uint8_t> buffer(bytes);
            auto* m = reinterpret_cast<D3D12_MESSAGE*>(buffer.data());
            queue->GetMessage(i, m, &bytes);
            Check(m->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                      m->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
                  m->pDescription);
        }
    std::cout
        << "PASS: asset creation/no-op save, layered defaults/equal overrides, GPU appearance, per-instance runtime updates without copies/recompiles, scene persistence, typed VS nodes/getters/tweens/cancellation/errors, prefab inheritance/refresh/reset, conflict recovery, graph GUID move/rename, material editor and no D3D12 errors\n";
}
int main(int argc, char**) {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    try {
        std::cout.setf(std::ios::unitbuf);
        CPU();
        if (argc > 1)
            GPU();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
