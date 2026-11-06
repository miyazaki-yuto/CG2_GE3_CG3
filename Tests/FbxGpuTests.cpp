#include "AnimationPlayer.h"
#include "AssetManager.h"
#include "CameraComponent.h"
#include "DirectXCommon.h"
#include "Engine.h"
#include "Graphics.h"
#include "LightComponent.h"
#include "Model.h"
#include "ModelImport.h"
#include "ModelRendererComponent.h"
#include "PrefabManager.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "TeamWorkspace.h"
#include "TransformComponent.h"
#include "UIElementComponent.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptComponent.h"
#include <crtdbg.h>
#include <cstring>
#include <d3d12sdklayers.h>
#include <filesystem>
#include <fstream>
#include <iostream>
void Check(bool ok, const std::string &error) {
  if (!ok)
    throw std::runtime_error(error);
}
std::string Read(const std::string &p) {
  std::string s, e;
  Check(VisualScriptAuthoring::ReadText(p, s, e), e);
  return s;
}
void Write(const std::string &p, const std::string &s) {
  std::string e;
  Check(VisualScriptAuthoring::WriteText(p, s, e), e);
}
std::vector<uint8_t>
Pixels(Graphics &graphics,
       const std::shared_ptr<Rendering::RenderTexture> &image) {
  auto *dx = graphics.Renderer().Device().dx;
  const auto desc = image->native->GetDesc();
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  UINT64 bytes = 0;
  dx->GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr,
                                         nullptr, &bytes);
  auto buffer = graphics.Renderer().Device().resources.Buffer(
      bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST,
      D3D12_HEAP_TYPE_READBACK);
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition = {image->native.Get(),
                        D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_COPY_SOURCE};
  dx->GetCommandList()->ResourceBarrier(1, &barrier);
  D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
  src.pResource = image->native.Get();
  src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  dst.pResource = buffer.Get();
  dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  dst.PlacedFootprint = footprint;
  dx->GetCommandList()->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
  std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
  dx->GetCommandList()->ResourceBarrier(1, &barrier);
  try {
    graphics.EndDraw();
  } catch (...) {
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> q;
    dx->GetDevice()->QueryInterface(IID_PPV_ARGS(&q));
    if (q)
      for (UINT64 i = 0; i < q->GetNumStoredMessages(); ++i) {
        SIZE_T n = 0;
        q->GetMessage(i, nullptr, &n);
        std::vector<uint8_t> d(n);
        auto *m = reinterpret_cast<D3D12_MESSAGE *>(d.data());
        q->GetMessage(i, m, &n);
        std::cerr << m->pDescription << std::endl;
      }
    throw;
  }
  graphics.FlushGpu();
  graphics.BeginDraw();
  void *data = nullptr;
  Check(SUCCEEDED(buffer->Map(0, nullptr, &data)), "GPU readback");
  std::vector<uint8_t> pixels(static_cast<size_t>(desc.Width) * desc.Height *
                              4);
  for (UINT row = 0; row < desc.Height; ++row)
    std::memcpy(pixels.data() + static_cast<size_t>(row) * desc.Width * 4,
                static_cast<const uint8_t *>(data) + footprint.Offset +
                    static_cast<size_t>(row) * footprint.Footprint.RowPitch,
                static_cast<size_t>(desc.Width) * 4);
  buffer->Unmap(0, nullptr);
  return pixels;
}
VisualScriptGraph Behavior(const Model &model) {
  using N = VisualScriptNodeType;
  VisualScriptGraph graph;
  graph.Clear();
  const auto add = [&](N type, float x, float y) {
    auto &n = graph.AddNode(type);
    n.x = x;
    n.y = y;
    return n.id;
  };
  const auto connect = [&](int a, int out, int b, int in) {
    Check(graph.Connect(a, out, b, in), "Sample graph connection");
  };
  const auto play = [&](uint32_t clip, float x, float y) {
    int id = add(N::CrossFadeAnimation, x, y);
    auto *n = graph.FindNode(id);
    n->stringValue = model.GetAnimation(clip)->id;
    n->floatValue = .15f;
    n->floatValueB = 1;
    n->key = 1;
    n->boolValue = clip != 2;
    return id;
  };
  int start = add(N::EventStart, 40, 40), initial = play(0, 400, 40);
  connect(start, 0, initial, 0);
  for (int i = 0; i < 3; ++i) {
    float y = 400.f + static_cast<float>(i) * 420;
    int update = add(N::EventUpdate, 40, y),
        key = add(N::KeyPressed, 40, y + 150), branch = add(N::Branch, 400, y),
        clip = play(static_cast<uint32_t>(i), 760, y);
    graph.FindNode(key)->key = '1' + i;
    connect(update, 0, branch, 0);
    connect(key, 0, branch, 1);
    connect(branch, 0, clip, 0);
  }
  int finished = add(N::EventAnimationFinished, 40, 1700),
      idle = play(0, 400, 1700);
  graph.FindNode(finished)->stringValue = model.GetAnimation(2)->id;
  connect(finished, 0, idle, 0);
  auto &group = graph.AddCommentFrame(0, 0);
  group.title = "FBXアニメーション操作";
  group.description =
      "1:待機 / 2:歩行 / "
      "3:攻撃。攻撃終了後は待機へ戻ります。通常の編集可能なノードです。";
  group.moveMembers = true;
  for (const auto &n : graph.GetNodes())
    group.memberNodeIds.push_back(n.id);
  graph.FitCommentFrame(group.id);
  return graph;
}
int main(int argc, char **argv) {
  std::cout.setf(std::ios::unitbuf);
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  try {
    const bool install = argc > 1 && std::string(argv[1]) == "--install";
    const std::string folder =
        install ? "Resources/Samples/FBX" : "Resources/Demo";
    if (install) {
      Check(!std::filesystem::exists(folder),
            "Sample folder already exists; refusing to overwrite");
      std::filesystem::create_directories(folder);
      for (const auto *file : {"Enemy.fbx", "Motion.fbx", "Static.fbx"})
        std::filesystem::copy_file(std::filesystem::path("Tests/Fixtures/Fbx") /
                                       file,
                                   std::filesystem::path(folder) / file);
    }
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
    const auto guid = assets->ImportModel(folder + "/Enemy.fbx", &error),
               motion = assets->ImportModel(folder + "/Motion.fbx", &error),
               floorGuid = assets->ImportModel(folder + "/Static.fbx", &error);
    Check(!guid.empty() && !motion.empty() && !floorGuid.empty(), error);
    std::vector<ModelImportReport::Clip> takes;
    ModelImportSettings settings;
    Check(ModelImportService::ListTakes(folder + "/Enemy.fbx", settings, takes,
                                        error) &&
              takes.size() == 3,
          error);
    for (size_t i = 0; i < takes.size(); ++i) {
      ModelImportClip c;
      c.id = takes[i].id;
      c.name = c.sourceTake = takes[i].name;
      c.loop = i != 2;
      if (i == 1)
        c.sourceGuid = motion;
      settings.clips.push_back(std::move(c));
    }
    ModelImportService::Preview preview;
    Check(ModelImportService::PreviewEdit(*assets, guid, settings, preview,
                                          error) &&
              ModelImportService::Apply(*assets, preview, error),
          error);
    auto model = assets->LoadModel(guid, false, &error);
    Check(model != nullptr, error);
    const int white = graphics->LoadTexture("Resources/White.png");
    Check(white >= 0, "White texture");
    const auto whiteGuid = assets->ImportTexture("Resources/White.png", &error);
    auto graph = Behavior(*model);
    Check(graph.Save(folder + "/AnimationControls.vscript", error), error);
    const auto scriptGuid = assets->ImportVisualScript(
        folder + "/AnimationControls.vscript", &error);
    Check(!scriptGuid.empty(), error);
    Scene scene("FBX Animation Demo");
    scene.SetAssetManager(assets);
    scene.SetPrefabManager(engine.GetPrefabManager());
    auto &actor =
        scene.CreateGameObject("Animated Dummy - 1 Idle 2 Walk 3 Attack");
    const auto actorId = actor.GetId();
    actor.GetTransform().SetPosition({-.7f, 0, 0});
    auto *renderer = actor.AddComponent<ModelRendererComponent>(
        model, white, guid, whiteGuid);
    renderer->SetColor({1, .5f, .4f, 1});
    renderer->SetLightingEnabled(false);
    auto *script = actor.AddComponent<VisualScriptComponent>(
        engine.GetInputManager(), folder + "/AnimationControls.vscript");
    script->SetAssetManager(assets);
    script->SetScriptGuid(scriptGuid);
    Check(!script->IsGraphDirty(), script->GetLastError());
    const auto prefab = engine.GetPrefabManager()->SavePrefab(
        actor, folder + "/AnimatedDummy.prefab", error);
    Check(!prefab.empty(), error);
    auto &second = scene.CreateGameObject("Independent Walking Dummy");
    second.GetTransform().SetPosition({.7f, 0, 0});
    auto *secondRenderer = second.AddComponent<ModelRendererComponent>(
        model, white, guid, whiteGuid);
    AnimationInitialSettings initial;
    initial.clip = model->GetAnimation(1)->id;
    Check(secondRenderer->SetAnimationInitialSettings(initial, error), error);
    secondRenderer->SetColor({.4f, .7f, 1, 1});
    secondRenderer->SetLightingEnabled(false);
    auto floor = assets->LoadModel(floorGuid, false, &error);
    Check(floor != nullptr, error);
    auto &ground = scene.CreateGameObject("Ground");
    ground.GetTransform().GetLocalTransform().scale = {8, .05f, 8};
    ground.GetTransform().SetPosition({0, -.09f, 0});
    ground
        .AddComponent<ModelRendererComponent>(floor, white, floorGuid,
                                              whiteGuid)
        ->SetColor({.15f, .17f, .2f, 1});
    auto &light = scene.CreateGameObject("Sun");
    light.GetTransform().GetLocalTransform().rotate = {.8f, -.6f, 0};
    auto *lighting = light.AddComponent<LightComponent>(
        graphics->GetLightingManager(), LightComponent::LightType::Directional);
    lighting->SetIntensity(2);
    lighting->ApplyLight();
    auto *camera =
        scene.CreateGameObject("Camera").AddComponent<CameraComponent>(
            graphics->GetDebugCamera(), engine.GetInputManager(),
            graphics->GetLightingManager());
    camera->SetCameraState({0, .9f, 0}, .35f, .12f, 5, false, .6f, .1f, 100);
    auto *ui = scene.CreateGameObject("Instructions")
                   .AddComponent<UIElementComponent>();
    ui->text = "FBX animation demo\n1: Idle   2: Walk   3: Attack\nAttack "
               "returns to Idle. Both characters share one model.";
    ui->position = {30, 30, 0};
    ui->size = {1000, 110, 0};
    ui->fontSize = 24;
    SceneSerializer serializer;
    serializer.Initialize(assets, graphics, engine.GetInputManager(), white,
                          whiteGuid);
    std::string original;
    Check(serializer.SerializeToString(scene, original, error), error);
    Check(serializer.Save(scene, folder + "/AnimationDemo.json", error), error);
    const auto sceneGuid =
        assets->ImportScene(folder + "/AnimationDemo.json", &error);
    Check(!sceneGuid.empty(), error);
    if (install) {
      Write(
          folder + "/README.md",
          "# FBX Animation Demo\n\nOpen AnimationDemo.json from the asset "
          "browser. Play and press 1 / 2 / 3 for Idle / Walk / Attack. Attack "
          "returns to Idle. The second actor uses independent playback. "
          "AnimatedDummy.prefab and AnimationControls.vscript are ordinary "
          "editable assets. Enemy.fbx / Motion.fbx / Static.fbx are original "
          "procedural CC0 fixtures. They are placeholders, not production "
          "horror artwork. Import settings are in Enemy.fbx.meta. The sample "
          "is not added to the current game composition automatically.\n");
      graphics->FlushGpu();
      std::cout << "Installed " << folder << "\n";
      return 0;
    }
    const auto beforeUnsavedPreview = Read(folder + "/Enemy.fbx.meta");
    auto unsavedSettings = settings;
    unsavedSettings.scale = .9f;
    auto unsavedModel = std::shared_ptr<Model>(
        graphics->CreateModel(folder + "/Enemy.fbx", &unsavedSettings));
    Check(unsavedModel &&
              std::abs((unsavedModel->GetBoundsMax().y -
                        unsavedModel->GetBoundsMin().y) -
                       1.62f) < .001f &&
              Read(folder + "/Enemy.fbx.meta") == beforeUnsavedPreview,
          "Unsaved GPU import preview changed metadata or ignored settings");
    Scene posePreview("Independent FBX preview");
    auto &previewActor = posePreview.CreateGameObject("Preview");
    previewActor.GetTransform().SetPosition({0, -.9f, 0});
    auto *previewRenderer =
        previewActor.AddComponent<ModelRendererComponent>(unsavedModel, white);
    previewRenderer->SetColor({1, .5f, .4f, 1});
    previewRenderer->SetLightingEnabled(false);
    std::cout << "RENDER START" << std::endl;
    graphics->BeginDraw();
    previewRenderer->PlayAnimation(model->GetAnimation(2)->id, true);
    previewRenderer->SetAnimationTime(0);
    auto image = graphics->RenderMaterialPreview(posePreview, 0, .3f, .1f, 5,
                                                 {.03f, .03f, .04f, 1}, .6f, 1,
                                                 false, {}, {}, error, 256);
    Check(image != nullptr, error);
    auto before = Pixels(*graphics, image);
    std::cout << "FIRST FRAME OK" << std::endl;
    previewRenderer->SetAnimationTime(1);
    image = graphics->RenderMaterialPreview(posePreview, 0, .3f, .1f, 5,
                                            {.03f, .03f, .04f, 1}, .6f, 1,
                                            false, {}, {}, error, 256);
    Check(image != nullptr, error);
    auto after = Pixels(*graphics, image);
    size_t changed = 0;
    for (size_t i = 0; i < before.size(); i += 4)
      if (before[i] != after[i] || before[i + 1] != after[i + 1] ||
          before[i + 2] != after[i + 2])
        ++changed;
    Check(changed > 15, "FBX skinning did not change visible GPU pixels");
    std::ofstream a("fbx-before.rgba", std::ios::binary),
        b("fbx-after.rgba", std::ios::binary);
    a.write(reinterpret_cast<const char *>(before.data()),
            static_cast<std::streamsize>(before.size()));
    b.write(reinterpret_cast<const char *>(after.data()),
            static_cast<std::streamsize>(after.size()));
    a.close();
    b.close();
    // Exercise a third-party exporter fixture with a multi-bone skeleton.
    const auto binaryGuid = assets->ImportModel("Resources/Binary.fbx", &error);
    auto binary = assets->LoadModel(binaryGuid, false, &error);
    Check(binary && binary->GetBoneCount() > 1 && binary->GetAnimationCount(),
          error);
    Scene binaryPreview("Multi-bone FBX preview");
    auto &binaryActor = binaryPreview.CreateGameObject("Binary FBX");
    const auto low = binary->GetBoundsMin(), high = binary->GetBoundsMax();
    const float extent =
        (std::max)({high.x - low.x, high.y - low.y, high.z - low.z, .001f});
    auto &transform = binaryActor.GetTransform().GetLocalTransform();
    const float fit = 2 / extent;
    transform.scale = {fit, fit, fit};
    transform.translate = {-(low.x + high.x) * .5f * fit,
                           -(low.y + high.y) * .5f * fit,
                           -(low.z + high.z) * .5f * fit};
    auto *binaryRenderer =
        binaryActor.AddComponent<ModelRendererComponent>(binary, white);
    binaryRenderer->SetLightingEnabled(false);
    binaryRenderer->SetAnimationTime(0);
    auto binaryImage = graphics->RenderMaterialPreview(
        binaryPreview, 0, .3f, .1f, 5, {.03f, .03f, .04f, 1}, .6f, 1, false, {},
        {}, error, 256);
    Check(binaryImage != nullptr, error);
    const auto binaryBefore = Pixels(*graphics, binaryImage);
    binaryRenderer->SetAnimationTime(binary->GetAnimation(0)->durationSeconds *
                                     .37f);
    binaryImage = graphics->RenderMaterialPreview(binaryPreview, 0, .3f, .1f, 5,
                                                  {.03f, .03f, .04f, 1}, .6f, 1,
                                                  false, {}, {}, error, 256);
    Check(binaryImage != nullptr, error);
    const auto binaryAfter = Pixels(*graphics, binaryImage);
    std::ofstream binaryOutput("fbx-binary.rgba", std::ios::binary);
    binaryOutput.write(reinterpret_cast<const char *>(binaryAfter.data()),
                       static_cast<std::streamsize>(binaryAfter.size()));
    binaryOutput.close();
    size_t binaryChanged = 0;
    for (size_t i = 0; i < binaryBefore.size(); i += 4)
      if (binaryBefore[i] != binaryAfter[i] ||
          binaryBefore[i + 1] != binaryAfter[i + 1] ||
          binaryBefore[i + 2] != binaryAfter[i + 2])
        ++binaryChanged;
    Check(binaryChanged > 15,
          "Multi-bone FBX did not change visible GPU pixels");
    std::cout << "PASS multi-bone binary FBX GPU skinning: "
              << binary->GetBoneCount() << " bones / " << binaryChanged
              << " pixels\n";
    // Preview animation must not execute game scripts or alter authored
    // settings.
    std::string previewed;
    Check(serializer.SerializeToString(scene, previewed, error) &&
              TeamWorkspace::SharedDocument(previewed) ==
                  TeamWorkspace::SharedDocument(original),
          "Animation preview modified authored scene");
    Scene runtime;
    Check(serializer.DeserializeFromString(runtime, original, error, false),
          error);
    runtime.SetRuntimeUpdateEnabled(true);
    runtime.Update(0);
    auto *runtimeActor = runtime.FindGameObject(actorId);
    auto *runtimeRenderer =
        runtimeActor->GetComponent<ModelRendererComponent>();
    Check(runtimeRenderer->CrossFade(
              model->GetAnimation(2)->id,
              AnimationPlayOptions{.05f, 1, 0, false, true}, error),
          error);
    for (int i = 0; i < 150; ++i)
      runtime.Update(1.f / 60);
    Check(runtimeRenderer->GetCurrentAnimationName() == "Idle",
          "Visual Script completion by fixed clip ID failed");
    runtime.SetRuntimeUpdateEnabled(false);
    runtime.Clear();
    graphics->EndDraw();
    graphics->FlushGpu();
    graphics->BeginDraw();
    const auto pointer = model.get();
    const auto version = model->ImportRevision();
    const auto position = actor.GetTransform().GetWorldPosition();
    const auto color = renderer->GetColor();
    settings.scale = 1.1f;
    Check(ModelImportService::PreviewEdit(*assets, guid, settings, preview,
                                          error) &&
              ModelImportService::Apply(*assets, preview, error),
          error);
    Check(model.get() == pointer && model->ImportRevision() > version,
          "Reload replaced shared model identity");
    renderer->SynchronizeModelImport();
    Check(actor.GetTransform().GetWorldPosition().x == position.x &&
              renderer->GetColor().x == color.x,
          "Reload discarded instance settings");
    const auto metadata = Read(folder + "/Enemy.fbx.meta");
    settings.clips.erase(settings.clips.begin() + 2);
    Check(ModelImportService::PreviewEdit(*assets, guid, settings, preview,
                                          error),
          error);
    Check(!ModelImportService::Apply(*assets, preview, error) &&
              Read(folder + "/Enemy.fbx.meta") == metadata,
          "Failed GPU reload did not roll back metadata");
    Scene restored;
    Check(serializer.Load(restored, folder + "/AnimationDemo.json", error),
          error);
    Check(restored.FindGameObject(actorId)
                  ->GetComponent<ModelRendererComponent>()
                  ->GetModel() == pointer,
          "Saved scene lost model GUID binding");
    auto *copy = engine.GetPrefabManager()->Instantiate(restored, prefab,
                                                        nullptr, error);
    Check(copy && copy->GetComponent<ModelRendererComponent>()->GetModel() ==
                      pointer,
          error);
    Check(graphics->RenderSceneView(restored, 384, 384, false),
          "Animated scene and shadow render");
    graphics->EndDraw();
    graphics->FlushGpu();
    if (messages)
      for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
        SIZE_T size = 0;
        messages->GetMessage(i, nullptr, &size);
        std::vector<uint8_t> data(size);
        auto *message = reinterpret_cast<D3D12_MESSAGE *>(data.data());
        messages->GetMessage(i, message, &size);
        Check(message->Severity != D3D12_MESSAGE_SEVERITY_ERROR &&
                  message->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION,
              message->pDescription);
      }
    std::cout << "PASS visible FBX GPU skinning (" << changed
              << " pixels), isolated preview, VS completion, reimport "
                 "rollback, scene/prefab persistence and D3D12 diagnostics\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
  }
}
