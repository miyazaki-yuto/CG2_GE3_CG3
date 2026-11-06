#include "AssetFileOperations.h"
#include "AssetManager.h"
#include "CameraComponent.h"
#include "CharacterMotorComponent.h"
#include "ColliderComponent.h"
#include "EditorHistory.h"
#include "GameplayTemplates.h"
#include "Graphics.h"
#include "InputManager.h"
#include "NodeControlTemplates.h"
#include "PlayerCameraRig.h"
#include "PlayerControlsGraph.h"
#include "PrefabManager.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "TeamWorkspace.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptComponent.h"
#include <cmath>
#include <crtdbg.h>
#include <filesystem>
#include <iostream>
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
void Check(bool b, const std::string &e) {
  if (!b)
    throw std::runtime_error(e);
}
void CheckScript(VisualScriptComponent *s) {
  Check(s->GetLastError().empty(), s->GetLastError());
  if (!s->GetRuntimeErrors().empty())
    throw std::runtime_error(s->GetRuntimeErrors().front().message);
}
void Frame(Scene &scene, InputManager &input, InputManager::FrameState &frame,
           float dt = 1.f / 60) {
  input.RestoreFrameState(frame);
  for (const auto &[name, bindings] : input.GetActionBindings())
    frame.actions[name] = input.EvaluateBindings(bindings);
  input.RestoreFrameState(frame);
  scene.Update(dt);
  frame.previousKeyboard = frame.keyboard;
  frame.previousMouse = frame.mouse;
  frame.previousGamepad = frame.gamepad;
  for (const auto &o : scene.GetGameObjects())
    if (auto *s = o->GetComponent<VisualScriptComponent>())
      CheckScript(s);
}
void CountEvent(VisualScriptGraph &graph, const std::string &name,
                const std::string &variable, bool legacy = false) {
  auto &v = graph.AddVariable(T::Float);
  v.name = variable;
  int event = 0;
  if (legacy) {
    auto &node = graph.AddNode(N::EventCustom);
    node.stringValue = name;
    event = node.id;
  } else
    for (const auto &n : graph.GetNodes())
      if (n.type == N::EventTyped && n.name == name) {
        event = n.id;
        break;
      }
  Check(event != 0, "Counter event entry missing");
  const int get = graph.AddNode(N::GetFloatVariable).id,
            one = graph.AddNode(N::FloatValue).id,
            add = graph.AddNode(N::AddFloat).id,
            set = graph.AddNode(N::SetFloatVariable).id;
  graph.FindNode(get)->stringValue = variable;
  graph.FindNode(one)->floatValue = 1;
  graph.FindNode(set)->stringValue = variable;
  Check(graph.Connect(event, 0, set, 0) && graph.Connect(get, 0, add, 0) &&
            graph.Connect(one, 0, add, 1) && graph.Connect(add, 0, set, 1),
        "Counter connection");
}
void Configure(VisualScriptGraph &graph, const std::string &name, float value) {
  auto *v = graph.FindVariable(name);
  Check(v != nullptr, "Setting missing: " + name);
  if (v->type == T::Boolean)
    v->boolValue = value != 0;
  else
    v->floatValue = value;
}
GameObject &GraphPlayer(Scene &scene, AssetManager &assets, InputManager &input,
                        const std::string &name, float x) {
  auto &owner = scene.CreateGameObject(name);
  owner.GetTransform().SetPosition({x, 0, 0});
  auto *motor = owner.AddComponent<CharacterMotorComponent>();
  motor->graphDriven = true;
  motor->settings.plane = 0;
  motor->settings.horizontalOnly = true;
  auto *body = owner.AddComponent<RigidbodyComponent>();
  body->SetUseGravity(false);
  body->SetFriction(0);
  auto *collider = owner.AddComponent<ColliderComponent>(
      nullptr, -1, ColliderComponent::ColliderType::Capsule);
  collider->SetRadius(.35f);
  collider->SetHeight(1.8f);
  collider->SetCenterOffset({0, .9f, 0});
  auto *script = owner.AddComponent<VisualScriptComponent>(&input);
  script->SetAssetManager(&assets);
  std::string error;
  Check(NodeControlTemplates::Load(assets, 1, script->GetGraph(), error),
        error);
  Configure(script->GetGraph(), "HasCamera", 0);
  return owner;
}
void Floor(Scene &scene) {
  auto &floor = scene.CreateGameObject("Floor");
  floor.GetTransform().SetPosition({0, -.5f, 0});
  floor
      .AddComponent<ColliderComponent>(nullptr, -1,
                                       ColliderComponent::ColliderType::Aabb)
      ->SetHalfExtents({100, .5f, 10});
}
void IndependenceAndPhysics(AssetManager &assets) {
  InputManager input;
  Scene scene;
  scene.SetAssetManager(&assets);
  Floor(scene);
  auto &a = GraphPlayer(scene, assets, input, "Slow", -8);
  auto &b = GraphPlayer(scene, assets, input, "Fast", 2);
  auto *sa = a.GetComponent<VisualScriptComponent>();
  auto *sb = b.GetComponent<VisualScriptComponent>();
  Configure(sa->GetGraph(), "Motor.speed", 1);
  Configure(sb->GetGraph(), "Motor.speed", 3);
  for (auto &f : sa->GetGraph().GetFunctions())
    for (auto &n : f.graph.GetNodes())
      if (n.type == N::ActionTriggered && n.stringValue == "Jump")
        n.actionBindings =
            std::vector<InputActionBinding>{{InputActionSource::Key, 'F', 1}};
  for (auto &f : sb->GetGraph().GetFunctions())
    for (auto &n : f.graph.GetNodes())
      if (n.type == N::ActionTriggered && n.stringValue == "Jump")
        n.actionBindings =
            std::vector<InputActionBinding>{{InputActionSource::Key, 'G', 1}};
  CountEvent(sa->GetGraph(), "着地したとき", "LandCount");
  CountEvent(sb->GetGraph(), "着地したとき", "LandCount");
  CountEvent(sa->GetGraph(), "Character.Landed", "NativeLandCount", true);
  scene.SetRuntimeUpdateEnabled(true);
  InputManager::FrameState frame;
  for (int i = 0; i < 30; ++i)
    Frame(scene, input, frame);
  Check(sa->GetRuntimeVariables().at("LandCount").number == 0,
        "Spawn emitted landing event");
  frame.keyboard[DIK_D] = 0x80;
  for (int i = 0; i < 60; ++i)
    Frame(scene, input, frame);
  const float slow = a.GetTransform().GetWorldPosition().x + 8,
              fast = b.GetTransform().GetWorldPosition().x - 2;
  Check(slow > .8f && fast > slow * 2.5f,
        "Instances shared settings or graph variables were not used");
  frame.keyboard = {};
  for (int i = 0; i < 30; ++i)
    Frame(scene, input, frame);
  frame.keyboard[DIK_F] = 0x80;
  Frame(scene, input, frame);
  Check(a.GetComponent<RigidbodyComponent>()->GetVelocity().y > 0 &&
            b.GetComponent<RigidbodyComponent>()->IsGrounded(),
        "Independent jump state or inline bindings mixed");
  frame.keyboard = {};
  for (int i = 0; i < 120; ++i)
    Frame(scene, input, frame);
  Check(sa->GetRuntimeVariables().at("LandCount").number == 1 &&
            sb->GetRuntimeVariables().at("LandCount").number == 0 &&
            sa->GetRuntimeVariables().at("NativeLandCount").number == 0,
        "Landing was duplicated, shared, or emitted by native controller");
  auto *body = a.GetComponent<RigidbodyComponent>();
  body->AddImpulse({4, 0, 0});
  Frame(scene, input, frame);
  const float impulseSpeed = body->GetVelocity().x;
  Check(impulseSpeed > 3 &&
            std::abs(b.GetComponent<RigidbodyComponent>()->GetVelocity().x) <
                .01f,
        "Graph impulse disappeared or affected another body");
  body->AddForce({60, 0, 0});
  Frame(scene, input, frame);
  const float expected = impulseSpeed * std::exp(-5.f / 60) + 1.f;
  Check(std::abs(body->GetVelocity().x - expected) < .04f,
        "Graph force was lost or integrated twice");
  body->SetAcceleration({0, 2, 0});
  body->AddImpulse({0, 3, 0});
  Frame(scene, input, frame);
  Check(std::abs(body->GetVelocity().y - (3 + (2 - 9.80665f) / 60)) < .03f,
        "Vertical force/gravity was integrated twice");
  body->SetAcceleration({});
  for (float dt : {.1f, 1.f / 30, 1.f / 60, 1.f / 144}) {
    InputManager controls;
    Scene world;
    world.SetAssetManager(&assets);
    Floor(world);
    auto &player = GraphPlayer(world, assets, controls, "Dash", 0);
    auto *s = player.GetComponent<VisualScriptComponent>();
    Configure(s->GetGraph(), "Motor.dashSpeed", 80);
    auto &wall = world.CreateGameObject("Thin wall");
    wall.GetTransform().SetPosition({1, 2, 0});
    wall.AddComponent<ColliderComponent>(nullptr, -1,
                                         ColliderComponent::ColliderType::Aabb)
        ->SetHalfExtents({.005f, 2, 2});
    CountEvent(s->GetGraph(), "ダッシュを終了したとき", "DashEnds");
    world.SetRuntimeUpdateEnabled(true);
    InputManager::FrameState f;
    for (int i = 0; i < 30; ++i)
      Frame(world, controls, f, dt);
    f.keyboard[DIK_Q] = 0x80;
    Frame(world, controls, f, dt);
    f.keyboard = {};
    for (int i = 0; i < 60; ++i)
      Frame(world, controls, f, dt);
    Check(player.GetTransform().GetWorldPosition().x < .66f,
          "Low-FPS dash passed through thin wall");
    Check(s->GetRuntimeVariables().at("DashEnds").number == 1,
          "Dash end event was lost or repeated");
  }
  std::cout
      << "PASS independent public settings/inputs/state, no "
         "spawn/native/repeated landing, and 10/30/60/144 FPS thin-wall dash\n";
}
int main(int argc, char **argv) {
  std::cout.setf(std::ios::unitbuf);
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  try {
    Check(argc > 1, "Pass isolated resource root");
    const std::string root = argv[1];
    Graphics graphics;
    AssetManager assets;
    Check(assets.Initialize(&graphics, root), assets.GetLastError());
    std::string error;
    for (int kind = 0; kind < 4; ++kind) {
      VisualScriptGraph g;
      Check(NodeControlTemplates::Load(assets, kind, g, error), error);
      const auto issues = VisualScriptAuthoring::Validate(g, true);
      if (!issues.empty())
        throw std::runtime_error(issues.front());
      std::cout << "PASS master " << kind << " / " << g.GetFunctions().size()
                << " editable internal graphs\n";
    }
    for (int kind = 0; kind < 4; ++kind) {
      GameplayTemplates::Options options;
      options.kind = static_cast<PlayerControls::Kind>(kind);
      GameplayTemplates::ApplyKindDefaults(options);
      options.name = "Player" + std::to_string(kind);
      options.camera.lockPointer = false;
      AssetFileOperations::Plan plan;
      Check(GameplayTemplates::PreviewTestScene(assets, root, options, plan,
                                                error),
            error);
      Check(AssetFileOperations::Apply(plan, assets, error), error);
      InputManager input;
      Scene scene;
      scene.SetAssetManager(&assets);
      SceneSerializer serializer;
      serializer.Initialize(&assets, &graphics, &input, -1, {});
      Check(serializer.Load(scene, root + "/" + options.name + "_Test.json",
                            error),
            error);
      scene.SetRuntimeUpdateEnabled(true);
      auto *player = scene.FindGameObject(options.name);
      Check(player != nullptr, "Template player missing");
      auto *motor = player->GetComponent<CharacterMotorComponent>();
      auto *body = player->GetComponent<RigidbodyComponent>();
      auto *script = player->GetComponent<VisualScriptComponent>();
      Check(motor && motor->graphDriven && !body->UsesGravity(),
            "Native movement or duplicate gravity remains");
      InputManager::FrameState frame;
      for (int i = 0; i < 30; ++i)
        Frame(scene, input, frame);
      CheckScript(script);
      if (kind)
        Check(body->IsGrounded(), "Capsule did not settle on floor");
      const auto start = player->GetTransform().GetWorldPosition();
      frame.keyboard[kind == 1 ? DIK_D : DIK_W] = 0x80;
      for (int i = 0; i < 60; ++i)
        Frame(scene, input, frame);
      const auto moved = player->GetTransform().GetWorldPosition();
      Check((moved - start).Length() > 1, "Graph movement did not move player");
      // Configuration is read from graph variables, and does not mutate other
      // instances.
      frame.keyboard = {};
      frame.keyboard[kind == 1 ? DIK_A : DIK_S] = 0x80;
      frame.keyboard[DIK_LSHIFT] = 0x80;
      for (int i = 0; i < 20; ++i)
        Frame(scene, input, frame);
      Check(motor->GetState().sprinting,
            "Sprint graph did not publish actual movement");
      frame.keyboard = {};
      for (int i = 0; i < 30; ++i)
        Frame(scene, input, frame);
      if (kind) {
        frame.keyboard[DIK_SPACE] = 0x80;
        Frame(scene, input, frame);
        Check(body->GetVelocity().y > 0,
              "Jump graph did not set upward velocity");
        frame.keyboard = {};
        for (int i = 0; i < 120; ++i)
          Frame(scene, input, frame);
        Check(body->IsGrounded(), "Jump did not land");
      }
      frame.keyboard[DIK_Q] = 0x80;
      Frame(scene, input, frame);
      Check(motor->GetState().dashing, "Dash did not start");
      frame.keyboard = {};
      for (int i = 0; i < 60; ++i)
        Frame(scene, input, frame);
      Check(!motor->GetState().dashing, "Dash did not end");
      scene.SetRuntimeUpdateEnabled(false);
      std::string saved;
      Check(serializer.SerializeToString(scene, saved, error), error);
      Scene restored;
      Check(serializer.DeserializeFromString(restored, saved, error, false),
            error);
      Check(restored.FindGameObject(player->GetId())
                ->GetComponent<CharacterMotorComponent>()
                ->graphDriven,
            "Graph mode did not persist");
      std::cout << "PASS template " << kind
                << " creation, event assets, "
                   "input/move/sprint/jump/dash/collision and serialization\n";
    }
    IndependenceAndPhysics(assets);
    // The real legacy layout, with user-added effects and receivers, is
    // migrated conservatively.
    for (int kind = 0; kind < 4; ++kind) {
      Scene scene;
      scene.SetAssetManager(&assets);
      auto &owner = scene.CreateGameObject("Legacy");
      auto *motor = owner.AddComponent<CharacterMotorComponent>();
      motor->settings.plane = kind < 2 ? 0 : 1;
      motor->settings.horizontalOnly = kind == 1;
      motor->settings.jumpEnabled = kind != 0;
      auto *script = owner.AddComponent<VisualScriptComponent>();
      script->SetAssetManager(&assets);
      script->GetGraph() =
          PlayerControlsGraph::Build(static_cast<PlayerControls::Kind>(kind),
                                     motor->settings, true, {}, false);
      auto *rig = owner.AddComponent<PlayerCameraRig>();
      rig->settings.mode = kind;
      owner.AddComponent<RigidbodyComponent>();
      auto &extra = script->GetGraph().AddNode(N::EventCustom);
      extra.stringValue = "UserEvent";
      const auto customId = extra.authoringId;
      const auto before = script->GetGraph().ToJson();
      ControlMigrationPlan migration;
      Check(NodeControlTemplates::Preview(owner, assets, migration, error),
            error);
      Check(script->GetGraph().ToJson() == before,
            "Migration preview modified graph");
      const auto originalId = owner.GetId();
      SceneSerializer serializer;
      serializer.Initialize(&assets, &graphics, nullptr, -1, {});
      EditorHistory history;
      history.Initialize(&serializer);
      std::string snapshot;
      Check(history.Capture(scene, snapshot, error), error);
      Check(NodeControlTemplates::Commit(owner, migration, error), error);
      Check(history.Commit(scene, "Convert", snapshot, originalId, originalId,
                           error),
            error);
      bool found = false;
      for (const auto &n : script->GetGraph().GetNodes())
        found = found || n.authoringId == customId;
      Check(found && motor->graphDriven, "Migration lost user event");
      uint64_t selected = originalId;
      Check(history.Undo(scene, selected, error) &&
                !scene.FindGameObject(originalId)
                     ->GetComponent<CharacterMotorComponent>()
                     ->graphDriven &&
                !history.CanUndo(),
            error);
      Check(history.Redo(scene, selected, error) &&
                scene.FindGameObject(originalId)
                    ->GetComponent<CharacterMotorComponent>()
                    ->graphDriven,
            error);
    }
    std::cout << "PASS four-layout migration, retained user nodes and one "
                 "scene Undo/Redo\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << "\n";
    return 1;
  }
}
