#pragma once
#include "AssetManager.h"
#include "BehaviorPreview.h"
#include "BehaviorResources.h"
#include "CameraComponent.h"
#include "DirectXCommon.h"
#include "Engine.h"
#include "Graphics.h"
#include "Material.h"
#include "MaterialAPI.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "SceneSerializer.h"
#include "ShaderGraphCompiler.h"
#include "ShaderGraphEditor.h"
#include "Source/Rendering/PostEffectPlayer.h"
#include "externals/imgui/imgui.h"
#include <cstring>
#include <d3d12sdklayers.h>
std::vector<uint8_t> ReadRGBA(Graphics &graphics,
                              const std::shared_ptr<Rendering::RenderTexture> &texture) {
    auto *dx = graphics.Renderer().Device().dx;
    auto *commands = dx->GetCommandList();
    const auto desc = texture->native->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    dx->GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    auto readback = graphics.Renderer().Device().resources.Buffer(
        bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_HEAP_TYPE_READBACK);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {texture->native.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                          D3D12_RESOURCE_STATE_COPY_SOURCE};
    commands->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = texture->native.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = footprint;
    commands->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    commands->ResourceBarrier(1, &barrier);
    graphics.EndDraw();
    graphics.FlushGpu();
    graphics.BeginDraw();
    void *data = nullptr;
    Check(SUCCEEDED(readback->Map(0, nullptr, &data)), "Palette readback");
    std::vector<uint8_t> result(static_cast<size_t>(desc.Width) * desc.Height * 4);
    for (UINT y = 0; y < desc.Height; ++y)
        std::memcpy(result.data() + static_cast<size_t>(y) * desc.Width * 4,
                    static_cast<const uint8_t *>(data) + footprint.Offset +
                        static_cast<size_t>(y) * footprint.Footprint.RowPitch,
                    static_cast<size_t>(desc.Width) * 4);
    readback->Unmap(0, nullptr);
    return result;
}
class DashPreview final : public Rendering::IRenderFeature {
  public:
    Rendering::PostEffectPlayer *player = nullptr;
    const CameraComponent *camera = nullptr;
    Rendering::RenderView::Kind kind = Rendering::RenderView::Kind::Game;
    bool EditorPreviewOnly() const override { return true; }
    bool IsScreenEffect() const override { return true; }
    Rendering::FeatureDescription Describe() const override {
        return {"Post.DashSample.Test", "Dash sample test", false, {}};
    }
    void Build(Rendering::RenderDevice &, Rendering::RenderGraph &graph,
               Rendering::RenderView &view, const Rendering::FeatureSettings &) override {
        const auto oldKind = view.kind;
        const auto *oldCamera = view.camera;
        view.kind = kind;
        view.camera = camera;
        player->Build(graph, view);
        view.kind = oldKind;
        view.camera = oldCamera;
    }
};

void GPU() {
    Engine engine;
    engine.Initialize(GetModuleHandle(nullptr), SW_HIDE);
    auto *graphics = engine.GetGraphics();
    auto *assets = engine.GetAssetManager();
    std::string error;
    auto *dx = graphics->Renderer().Device().dx;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
    dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&messages));
    if (messages) {
        messages->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, FALSE);
        messages->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, FALSE);
        messages->ClearStoredMessages();
    }
    AssetInfo libraryInfo;
    VisualScriptGraph library;
    for (const auto &info : assets->GetAssets(AssetType::VisualScript))
        if (info.filePath.find("SprintScreenBlur.vscript") != std::string::npos)
            libraryInfo = info;
    Check(!libraryInfo.guid.empty() && library.Load(libraryInfo.filePath, error),
          "Sprint behavior library not registered: " + error);
    const auto definition = library.GetBehaviors().front();
    VisualScriptGraph control;
    int call = control.AddBehaviorCall(definition).id;
    control.FindNode(call)->behaviorAsset = libraryInfo.guid;
    control.FindNode(call)->behaviorOverrides["camera"] = Number(17);
    control.FindNode(call)->behaviorOverrides["strength"] = Number(1);
    control.FindNode(call)->behaviorOverrides["attack"] = Number(0);
    const int event = control.AddNode(N::EventUpdate).id;
    Check(control.Connect(event, 0, call, 0), "Sprint behavior event");
    // Validate the actual Main Scene migration and its named shared asset reference.
    std::string sceneText;
    Check(VisualScriptAuthoring::ReadText("Resources/Scenes/MainScene.json", sceneText, error),
          error);
    Check(SceneSerializer::ValidateJson(sceneText, error), error);
    JsonValue main;
    Check(JsonParser(sceneText).Parse(main, error), error);
    bool sample = false;
    for (const auto &o : main.Find("gameObjects")->array)
        if (o.Find("id")->number == 18)
            for (const auto &c : o.Find("components")->array)
                if (c.Find("type")->string == "VisualScript") {
                    VisualScriptGraph data;
                    Check(data.LoadFromJson(c.Find("graphJson")->string, error), error);
                    Check(VisualScriptAuthoring::Validate(data).empty(),
                          "Main Scene purpose graph invalid");
                    for (const auto &n : data.GetNodes())
                        if (n.type == N::RunBehavior && n.behaviorAsset == libraryInfo.guid)
                            sample = true;
                }
    Check(sample, "Main Scene does not use the shared purpose node");
    Scene runtime;
    runtime.SetRuntimeUpdateEnabled(true);
    runtime.SetAssetManager(assets);
    runtime.SetMediaServices(engine.GetAudioManager(), graphics->GetShaderManager());
    auto *player = runtime.CreateGameObjectWithId(18, "Player");
    auto *body = player->AddComponent<RigidbodyComponent>();
    body->SetUseGravity(false);
    auto *motor = player->AddComponent<CharacterMotorComponent>();
    motor->settings.jumpEnabled = false;
    motor->Start();
    auto *camera = runtime.CreateGameObjectWithId(17, "Player Camera")
                       ->AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
    auto *script = player->AddComponent<VisualScriptComponent>();
    script->SetAssetManager(assets);
    script->GetGraph() = control;
    script->Start();
    Check(script->GetLastError().empty(), script->GetLastError());
    const auto frame = [&](bool sprint, bool direction, bool blocked, float dt = 1.f / 120) {
        runtime.PostEffects().Tick(dt);
        script->Update(dt);
        motor->SubmitMove(direction ? Vector3{0, 0, 1} : Vector3{}, sprint);
        motor->Step(dt);
        if (blocked)
            body->SetVelocity({});
        motor->PostPhysics();
        script->UpdateBehaviors(dt);
        Check(script->GetLastError().empty(), script->GetLastError());
    };
    frame(true, false, false);
    Check(!runtime.PostEffects().IsPlaying({}), "Standing sprint shows effect");
    frame(false, true, false);
    Check(!runtime.PostEffects().IsPlaying({}), "Walking shows sprint effect");
    frame(true, true, true);
    Check(!runtime.PostEffects().IsPlaying({}), "Blocked movement shows sprint effect");
    ShaderGraphEditor pattern;
    pattern.Initialize(graphics);
    pattern.SetGraphName("BehaviorTestPattern");
    const int uv = pattern.AddNode(ShaderGraphEditor::NodeType::UV),
              code = pattern.AddNode(ShaderGraphEditor::NodeType::CustomHLSL);
    Check(pattern.ConfigureCustomHLSL(code, {{"UV", "UV", ShaderGraphEditor::ValueType::Vector2}},
                                      ShaderGraphEditor::ValueType::Vector4,
                                      "return "
                                      "float4(.1+.8*frac(UV.x*23),.1+.8*frac(UV.y*19),.1+.8*step(."
                                      "5,frac((UV.x+UV.y)*17)),1);",
                                      "", error) &&
              pattern.Connect(uv, "Value", code, "UV", error) &&
              pattern.Connect(code, "Value", 4, "Color", error),
          error);
    Check(pattern.SaveGraph("Resources/BehaviorTestPattern.shadergraph.json") &&
              pattern.SaveAndCompile(),
          pattern.Status());
    Check(VisualScriptAuthoring::WriteText(
              "Resources/BehaviorPlane.obj",
              "v -1 -1 0\nv -1 1 0\nv 1 1 0\nv 1 -1 0\nvt 0 1\nvt 0 0\nvt 1 0\nvt 1 1\nf 1/1 2/2 "
              "3/3\nf 1/1 3/3 4/4\nf 3/3 2/2 1/1\nf 4/4 3/3 1/1\n",
              error),
          error);
    graphics->BeginDraw();
    graphics->SetBloomEnabled(false);
    graphics->SetSsaoEnabled(false);
    graphics->SetAntiAliasingMode(AntiAliasingMode::None);
    auto model = std::shared_ptr<Model>(graphics->CreateModel("Resources/BehaviorPlane.obj"));
    Check(model != nullptr, "Pattern model missing");
    Scene preview;
    preview.SetAssetManager(assets);
    auto &visual = preview.CreateGameObject("Pattern");
    visual.GetTransform().SetScale({4, 4, 1});
    auto *renderer = visual.AddComponent<ModelRendererComponent>(
        model, graphics->LoadTexture("Resources/white.png"));
    renderer->SetShaderMaterial(0, graphics->CreateMaterial("BehaviorTestPattern"));
    auto owned = std::make_unique<DashPreview>();
    auto *feature = owned.get();
    feature->player = &runtime.PostEffects();
    feature->camera = camera;
    Check(graphics->Renderer().RegisterFeature(std::move(owned), &error), error);
    const auto pixels = [&](bool effect) {
        auto image = graphics->RenderMaterialPreview(
            preview, 0, 0, 0, 3, {.1f, .1f, .1f, 1}, 1, 2, false, "BehaviorSample",
            effect ? "Post.DashSample.Test" : "", error, 128);
        Check(image != nullptr, error);
        return ReadRGBA(*graphics, image);
    };
    const auto original = pixels(false);
    frame(true, true, false);
    runtime.PostEffects().Tick(.12f);
    const auto blurred = pixels(true);
    size_t edges = 0;
    int center = 0;
    long long difference = 0;
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            int delta = 0;
            for (int c = 0; c < 3; ++c)
                delta += std::abs(int(blurred[(y * 128 + x) * 4 + c]) -
                                  int(original[(y * 128 + x) * 4 + c]));
            difference += delta;
            if (x >= 40 && x < 88 && y >= 40 && y < 88)
                center = (std::max)(center, delta);
            if ((x < 20 || x >= 108 || y < 20 || y >= 108) && delta > 5)
                ++edges;
        }
    Check(edges > 150 && center <= 3, "Purpose effect did not blur edges and preserve center");
    const auto instance = script->GetBehaviorStatus().at(call).instanceId;
    for (int i = 0; i < 240; ++i)
        frame(true, true, false);
    Check(runtime.PostEffects().ActiveCount() == 1 &&
              script->GetBehaviorStatus().at(call).instanceId == instance &&
              pixels(true) == blurred,
          "Sustained sprint restarted, flickered or stacked");
    feature->camera = nullptr;
    Check(pixels(true) == original, "Effect leaked into another camera");
    feature->camera = camera;
    feature->kind = Rendering::RenderView::Kind::EditorScene;
    Check(pixels(true) == original, "Effect leaked into Scene View");
    feature->kind = Rendering::RenderView::Kind::Game;
    frame(false, true, false);
    runtime.PostEffects().Tick(.11f);
    const auto fading = pixels(true);
    long long fade = 0;
    for (size_t i = 0; i < fading.size(); ++i)
        fade += std::abs(int(fading[i]) - int(original[i]));
    Check(fade < difference, "Condition exit did not fade");
    runtime.PostEffects().Tick(.12f);
    Check(!runtime.PostEffects().IsPlaying({}) && pixels(true) == original,
          "Ended purpose left effect running");
    frame(true, true, false);
    frame(false, true, false);
    frame(true, true, false);
    Check(runtime.PostEffects().ActiveCount() == 1, "Rapid reentry stacked the old generation");
    script->OnDisable();
    runtime.PostEffects().Tick(.3f);
    Check(!runtime.PostEffects().IsPlaying({}), "Disabled component left effect running");
    // Persistent C++ lease API: scopes and parameter tweens are independent.
    Rendering::PostPlayOptions options;
    options.camera = 17;
    options.channel = "lease.a";
    options.attack = 0;
    options.release = .2f;
    const auto asset = definition.parameters[1].defaultValue.string;
    const auto first = runtime.PostEffects().Hold(asset, 18, options, error);
    options.channel = "lease.b";
    const auto second = runtime.PostEffects().Hold(asset, 18, options, error);
    Check(first && second, error);
    auto effect = assets->Effects().Load(asset, error);
    Check(effect != nullptr, error);
    const auto parameters = assets->Effects().Parameters(*effect);
    Check(!parameters.empty(), "Effect parameters missing");
    const auto parameter = parameters.front();
    const double low = parameter.minimum + (parameter.maximum - parameter.minimum) * .2,
                 high = parameter.minimum + (parameter.maximum - parameter.minimum) * .8;
    Check(runtime.PostEffects().SetForRequest(first, parameter.key, low, error), error);
    double value = 0;
    Check(runtime.PostEffects().GetForRequest(second, parameter.key, value, error) &&
              value == parameter.value,
          "Scoped parameter changed another play");
    const auto tween =
        runtime.PostEffects().TweenForRequest(first, parameter.key, low, high, .1f, 1, error);
    Check(tween != 0, error);
    runtime.PostEffects().Tick(.05f);
    Check(runtime.PostEffects().GetForRequest(first, parameter.key, value, error) && value > low &&
              value < high,
          "Scoped tween did not advance");
    runtime.PostEffects().Release(first, 0, error);
    runtime.PostEffects().Tick(.01f);
    Check(runtime.PostEffects().RequestStatus(tween) ==
                  Rendering::PostEffectPlayer::Status::Cancelled &&
              runtime.PostEffects().RequestStatus(second) ==
                  Rendering::PostEffectPlayer::Status::Running,
          "Canceling old request affected another scope");
    runtime.PostEffects().Tick(90000);
    Check(runtime.PostEffects().RequestStatus(second) ==
              Rendering::PostEffectPlayer::Status::Running,
          "Held effect expired on a wall-clock limit");
    runtime.PostEffects().Release(first, 0, error);
    Check(runtime.PostEffects().RequestStatus(second) ==
              Rendering::PostEffectPlayer::Status::Running,
          "Stale generation release canceled new play");
    runtime.PostEffects().Release(second, 0, error);

    // The same material lease primitives are used by Visual Script and C++ calls.
    ShaderGraphEditor surface;
    surface.Initialize(graphics);
    surface.SetAssets(assets);
    surface.CreatePreset(ShaderGraphEditor::Preset::Basic);
    surface.SetGraphName("BehaviorLeaseSurface");
    const auto roughness = surface.FindNode(4)->propertyId;
    Check(surface.SaveGraph("Resources/BehaviorLeaseSurface.shadergraph.json") &&
              surface.SaveAndCompile(),
          surface.Status());
    auto material = graphics->CreateMaterial("BehaviorLeaseSurface");
    Check(material != nullptr, "Lease material");
    renderer->SetShaderMaterial(0, material);
    const auto scalar = [](float value) {
        return ShaderParameterValue{ShaderParameterType::Float, {value, 0, 0, 0}, 0};
    };
    ShaderParameterValue baseline;
    Check(EngineAPI::Materials::Get(visual, 0, roughness, baseline, error), error);
    auto restoreFirst = BehaviorResources::Material(visual, 10001, 0, roughness, scalar(.2f));
    Check(EngineAPI::Materials::Set(visual, 0, roughness, scalar(.2f), error), error);
    auto restoreSecond = BehaviorResources::Material(visual, 10002, 0, roughness, scalar(.9f));
    Check(EngineAPI::Materials::Set(visual, 0, roughness, scalar(.9f), error), error);
    restoreFirst();
    ShaderParameterValue current;
    Check(EngineAPI::Materials::Get(visual, 0, roughness, current, error) &&
              current.floats[0] == .9f,
          "Earlier cleanup overwrote newer material overlay");
    restoreSecond();
    Check(EngineAPI::Materials::Get(visual, 0, roughness, current, error) &&
              current.floats[0] == baseline.floats[0],
          "Material overlay resurrected an ended owner");
    auto restoreTween = BehaviorResources::Material(visual, 10003, 0, roughness, scalar(1));
    const auto materialTween =
        EngineAPI::Materials::Tween(visual, 0, roughness, scalar(0), scalar(1), 1, 0, error);
    Check(materialTween != 0, error);
    BehaviorResources::AttachTween(visual, 10003, 0, roughness, materialTween);
    renderer->TickMaterialTweens(.3f);
    restoreTween();
    renderer->TickMaterialTweens(2);
    Check(renderer->MaterialTweenStatus(materialTween) ==
                  ModelRendererComponent::TweenStatus::Cancelled &&
              EngineAPI::Materials::Get(visual, 0, roughness, current, error) &&
              current.floats[0] == baseline.floats[0],
          "Ended behavior left its material tween running");
    auto restoreExternal = BehaviorResources::Material(visual, 10004, 0, roughness, scalar(.2f));
    Check(EngineAPI::Materials::Set(visual, 0, roughness, scalar(.2f), error) &&
              EngineAPI::Materials::Set(visual, 0, roughness, scalar(.65f), error),
          error);
    restoreExternal();
    Check(EngineAPI::Materials::Get(visual, 0, roughness, current, error) &&
              current.floats[0] == .65f,
          "Cleanup erased a later external writer");
    renderer->ResetRuntimeMaterial(0);
    auto inherited = renderer->GetShaderMaterial(0);
    auto replacement = graphics->CreateMaterial("BehaviorTestPattern");
    renderer->SetRuntimeMaterial(0, replacement);
    auto restoreSlot =
        BehaviorResources::MaterialSlot(visual, 10005, 0, inherited, true, replacement);
    restoreSlot();
    Check(renderer->GetShaderMaterial(0) == inherited,
          "Whole slot did not resume material inheritance");
    renderer->ClearRuntimeMaterial(0);
    auto clearSlot = BehaviorResources::MaterialSlot(visual, 10006, 0, inherited, true, {});
    clearSlot();
    Check(renderer->GetShaderMaterial(0) == inherited,
          "Cleared slot did not restore authored shader");
    std::cout << "PASS: owned material overlays, independent generations, tween cancellation, "
                 "external writer preservation and whole-slot restoration\n";

    // Shared assets retain their local behavior/function dependencies under separate namespaces.
    VisualScriptGraph dependencies;
    int nestedCall = 0;
    Check(Behaviors::AddPreset(dependencies, 1, nestedCall, error), error);
    const auto nestedId = dependencies.FindNode(nestedCall)->behaviorId;
    auto &helper = dependencies.AddFunction("Inner helper");
    const auto helperId = helper.id;
    const int set = helper.graph.AddNode(N::SetPosition).id;
    helper.graph.FindNode(set)->vectorValue = {3, 0, 0};
    helper.graph.DisconnectInput(2, 0);
    Check(helper.graph.Connect(1, 0, set, 0) && helper.graph.Connect(set, 0, 2, 0),
          "Dependency function");
    auto &outer = dependencies.AddBehavior("Nested library", false);
    const auto outerId = outer.id;
    outer.defaultCondition = 4;
    const int fn = outer.graph.AddFunctionCall(*dependencies.FindFunction(helperId)).id,
              inner = outer.graph.AddBehaviorCall(*dependencies.FindBehavior(nestedId)).id;
    Check(outer.graph.Connect(1, 0, fn, 0) && outer.graph.Connect(fn, 0, inner, 0),
          "Nested library call");
    Check(dependencies.Save("Resources/NestedBehavior.vscript", error), error);
    const auto dependencyGuid =
        assets->ImportVisualScript("Resources/NestedBehavior.vscript", &error);
    Check(!dependencyGuid.empty(), error);
    VisualScriptGraph client;
    const int outerCall = client.AddBehaviorCall(*dependencies.FindBehavior(outerId)).id;
    client.FindNode(outerCall)->behaviorAsset = dependencyGuid;
    const int beginClient = client.AddNode(N::EventStart).id;
    client.Connect(beginClient, 0, outerCall, 0);
    Check(Behaviors::PrepareRuntime(client, assets, error), error);
    Check(client.FindBehavior(dependencyGuid + ":" + nestedId) &&
              client.FindFunction(dependencyGuid + ":" + helperId),
          "Shared dependencies were lost");
    VisualScriptRuntime nestedRuntime;
    nestedRuntime.ResetVariables(client);
    Check(nestedRuntime.ExecuteEvent(client, N::EventStart, visual, nullptr, 0, error) &&
              nestedRuntime.UpdateBehaviors(client, visual, nullptr, 0, error),
          error);
    Check(visual.GetTransform().GetPosition().x == 3, "Namespaced shared function did not run");
    nestedRuntime.StopBehaviors();
    VisualScriptGraph authoring;
    int originalCall = 0;
    Check(Behaviors::AddPreset(authoring, 1, originalCall, error), error);
    const auto originalId = authoring.FindNode(originalCall)->behaviorId;
    auto &wrapper = authoring.AddBehavior("Wrapper", false);
    const auto wrapperId = wrapper.id;
    const int localCall = wrapper.graph.AddBehaviorCall(*authoring.FindBehavior(originalId)).id;
    Check(Behaviors::CopyLocal(authoring, localCall, assets, error, wrapperId), error);
    Check(authoring.FindGraph(wrapperId)->FindNode(localCall)->behaviorId != originalId &&
              authoring.FindBehavior(originalId),
          "Nested copy changed shared definition");
    std::cout << "PASS: shared nested behavior/function dependencies and nested copy isolation\n";
    // Preview runs only the selected behavior against a private renderable.
    auto *source = player->AddComponent<ModelRendererComponent>(
        model, graphics->LoadTexture("Resources/white.png"));
    source->SetShaderMaterial(0, graphics->CreateMaterial("BehaviorTestPattern"));
    source->SetColor({.2f, .4f, .8f, .7f});
    VisualScriptGraph pulse;
    int pulseCall = 0;
    Check(Behaviors::AddPreset(pulse, 1, pulseCall, error), error);
    script->GetGraph() = pulse;
    const auto authored = script->GetGraph().ToJson();
    BehaviorPreview isolated;
    Check(
        isolated.Open(*script, script->GetGraph(), *script->GetGraph().FindNode(pulseCall), error),
        error);
    graphics->EndDraw();
    graphics->BeginDraw();
    isolated.Draw();
    graphics->EndDraw();
    graphics->BeginDraw();
    isolated.Draw();
    isolated.Stop();
    Check(source->GetColor().x == .2f && source->GetColor().w == .7f &&
              script->GetGraph().ToJson() == authored,
          "Preview changed original object or authored graph");
    graphics->EndDraw();
    graphics->FlushGpu();
    if (messages)
        for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
            SIZE_T bytes = 0;
            messages->GetMessage(i, nullptr, &bytes);
            std::vector<uint8_t> storage(bytes);
            auto *m = reinterpret_cast<D3D12_MESSAGE *>(storage.data());
            messages->GetMessage(i, m, &bytes);
            Check(m->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                      m->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
                  m->pDescription);
        }
    std::cout << "PASS: actual Main Scene/shared library, real motor sprint, held GPU effect/edge "
                 "mask, 240-frame continuity, camera isolation, exit/reentry/disable, scoped "
                 "parameters/tweens, infinite hold, isolated preview and clean D3D12 diagnostics\n";
}
