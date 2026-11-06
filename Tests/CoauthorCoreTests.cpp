#include "AssetFileOperations.h"
#include "AssetGuideComponent.h"
#include "AssetManager.h"
#include "BehaviorModel.h"
#include "CharacterMotorComponent.h"
#include "CoauthorData.h"
#include "EditorHistory.h"
#include "GameObject.h"
#include "Graphics.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "SettingBindingService.h"
#include "VisualScriptComponent.h"
#include "VisualScriptEdit.h"
#include <crtdbg.h>
#include <filesystem>
#include <iostream>
using namespace VisualScriptJson;
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
void Check(bool ok, const std::string &text) {
  if (!ok)
    throw std::runtime_error(text);
}
void Link(VisualScriptGraph &g, int a, int ap, int b, int bp) {
  std::string error;
  Check(g.Connect(a, ap, b, bp, &error), error);
}
int main() {
  std::cout.setf(std::ios::unitbuf);
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  try {
    Graphics graphics;
    AssetManager assets;
    Check(assets.Initialize(&graphics, "Resources"), "Assets");
    std::string error;
    Coauthor::EventDefinition damage;
    damage.name = "ダメージ";
    Coauthor::EventField amount;
    amount.id = "amount";
    amount.name = "ダメージ量";
    amount.type = T::Float;
    amount.initial = VisualScriptParameterValue::Float(0);
    amount.required = true;
    damage.fields.push_back(amount);
    Coauthor::EventField actor;
    actor.id = "actor";
    actor.name = "相手";
    actor.type = T::GameObject;
    actor.initial = VisualScriptParameterValue::Object(0);
    damage.fields.push_back(actor);
    const auto guid = VisualScriptParameters::NewId();
    AssetFileOperations::Plan files;
    Check(AssetFileOperations::PlanCreate(
              assets,
              {{"Resources/Damage.event.json", Dump(Coauthor::Write(damage))}},
              files, error, {{"Resources/Damage.event.json", guid}}),
          error);
    Check(!std::filesystem::exists("Resources/Damage.event.json"),
          "Preview wrote asset");
    Check(AssetFileOperations::Apply(files, assets, error), error);
    std::cout << "PASS assets\n";
    Check(assets.FindAsset(guid) &&
              assets.FindAsset(guid)->type == AssetType::Event,
          "Typed asset registration/meta");
    Scene scene;
    scene.SetAssetManager(&assets);
    auto &enemy = scene.CreateGameObject("Enemy");
    auto &sender = scene.CreateGameObject("Player");
    auto *script = enemy.AddComponent<VisualScriptComponent>();
    auto &graph = script->GetGraph();
    graph.Clear();
    auto &hp = graph.AddVariable(T::Float);
    hp.name = "HP";
    hp.floatValue = 100;
    hp.metadata.exposed = true;
    const auto hpId = hp.id;
    const int received = graph.AddNode(N::EventTyped).id,
              delay = graph.AddNode(N::Delay).id,
              set = graph.AddNode(N::SetFloatVariable).id,
              get = graph.AddNode(N::GetFloatVariable).id,
              sub = graph.AddNode(N::SubtractFloat).id;
    graph.FindNode(received)->eventAsset = guid;
    Coauthor::RefreshEventPins(graph, received, damage);
    graph.FindNode(delay)->floatValue = .02f;
    graph.FindNode(set)->stringValue = graph.FindNode(get)->stringValue = "HP";
    Link(graph, received, 0, delay, 0);
    Link(graph, delay, 0, set, 0);
    Link(graph, get, 0, sub, 0);
    Link(graph, received, 1, sub, 1);
    Link(graph, sub, 0, set, 1);
    std::cout << "PASS graph construction\n";
    VisualScriptGraph reloaded;
    Check(reloaded.LoadFromJson(graph.ToJson(), error) &&
              reloaded.ToJson() == graph.ToJson(),
          error);
    auto renamed = damage;
    renamed.fields[0].name = "与える量";
    std::reverse(renamed.fields.begin(), renamed.fields.end());
    Coauthor::RefreshEventPins(reloaded, received, renamed);
    Check(reloaded.FindInputLink(sub, 1) &&
              reloaded.FindInputLink(sub, 1)->sourcePinIndex == 2,
          "Event rename/reorder lost fixed-ID wiring");
    std::cout << "PASS signatures\n";
    scene.SetRuntimeUpdateEnabled(true);
    for (int i = 1; i <= 3; ++i)
      Check(scene.QueueTypedEvent(enemy.GetId(), sender.GetId(), guid,
                                  {{"amount", VisualScriptParameterValue::Float(
                                                  static_cast<float>(i))}},
                                  error) != 0,
            error);
    std::cout << "PASS queue\n";
    scene.Update(0);
    std::cout << "PASS first update\n";
    Check(script->PendingWaits() == 3,
          "Concurrent deliveries replaced a Delay context");
    scene.Update(.03f);
    std::cout << "PASS delayed update\n";
    Check(script->GetRuntimeVariables().at("HP").number == 94,
          "Delayed event payloads were mixed or overwritten");
    Check(
        !scene.QueueTypedEvent(enemy.GetId(), sender.GetId(), guid, {}, error),
        "Missing required field accepted");
    Check(!scene.QueueTypedEvent(
              enemy.GetId(), sender.GetId(), guid,
              {{"amount", VisualScriptParameterValue::Boolean(true)}}, error),
          "Wrong payload type accepted");
    auto &lost = scene.CreateGameObject("No receiver");
    Check(!scene.QueueTypedEvent(
              lost.GetId(), 0, guid,
              {{"amount", VisualScriptParameterValue::Float(1)}}, error),
          "No receiver accepted");
    size_t callbacks = 0;
    auto subscription = scene.SubscribeTyped(
        lost.GetId(), guid, [&](const auto &, uint64_t) { ++callbacks; },
        error);
    Check(subscription != nullptr, error);
    Check(scene.QueueTypedEvent(
              lost.GetId(), 0, guid,
              {{"amount", VisualScriptParameterValue::Float(1)}}, error) != 0,
          error);
    const auto lostId = lost.GetId();
    scene.DestroyGameObjectImmediate(lost);
    scene.Update(0);
    bool missing = false;
    for (const auto &d : scene.TypedDeliveries())
      missing = missing || (d.target == lostId && d.state == "MissingTarget");
    Check(missing && callbacks == 0, "Deleted receiver callback ran");
    Scene chain;
    chain.SetAssetManager(&assets);
    chain.SetRuntimeUpdateEnabled(true);
    auto &loop = chain.CreateGameObject("Loop");
    size_t depth = 0;
    auto loopToken = chain.SubscribeTyped(
        loop.GetId(), guid,
        [&](const auto &fields, uint64_t) {
          ++depth;
          std::string ignored;
          chain.QueueTypedEvent(loop.GetId(), 0, guid, fields, ignored);
        },
        error);
    Check(loopToken != nullptr, error);
    Check(chain.QueueTypedEvent(
              loop.GetId(), 0, guid,
              {{"amount", VisualScriptParameterValue::Float(1)}}, error) != 0,
          error);
    chain.Update(0);
    Check(depth == 32, "Typed event chain was not bounded");
    Scene asyncChain;
    asyncChain.SetAssetManager(&assets);
    auto &asyncOwner = asyncChain.CreateGameObject("Async chain");
    auto *asyncScript = asyncOwner.AddComponent<VisualScriptComponent>();
    auto &asyncGraph = asyncScript->GetGraph();
    asyncGraph.Clear();
    const int asyncReceive = asyncGraph.AddNode(N::EventTyped).id,
              asyncWait = asyncGraph.AddNode(N::Delay).id,
              asyncSend = asyncGraph.AddNode(N::SendTyped).id;
    asyncGraph.FindNode(asyncReceive)->eventAsset = guid;
    asyncGraph.FindNode(asyncSend)->eventAsset = guid;
    Coauthor::RefreshEventPins(asyncGraph, asyncReceive, damage);
    Coauthor::RefreshEventPins(asyncGraph, asyncSend, damage);
    asyncGraph.FindNode(asyncWait)->floatValue = .01f;
    asyncGraph.FindNode(asyncSend)->eventValues["amount"] = Number(1);
    Link(asyncGraph, asyncReceive, 0, asyncWait, 0);
    Link(asyncGraph, asyncWait, 0, asyncSend, 0);
    asyncChain.SetRuntimeUpdateEnabled(true);
    Check(asyncChain.QueueTypedEvent(
              asyncOwner.GetId(), 0, guid,
              {{"amount", VisualScriptParameterValue::Float(1)}}, error) != 0,
          error);
    for (int i = 0; i < 40; ++i)
      asyncChain.Update(.02f);
    size_t delivered = 0;
    bool limited = false;
    for (const auto &d : asyncChain.TypedDeliveries()) {
      delivered += d.state == "Delivered";
      limited = limited || d.state == "Limit";
    }
    Check(delivered == 32 && limited && asyncScript->PendingWaits() == 0,
          "Async event chain lost inherited depth");
    // Values used by the actual comparison are captured, never re-evaluated for
    // explanations.
    VisualScriptGraph reasons;
    reasons.Clear();
    const int start = reasons.AddNode(N::EventStart).id,
              random = reasons.AddNode(N::RandomFloat).id,
              compare = reasons.AddNode(N::GreaterFloat).id,
              explain = reasons.AddNode(N::ExplainCondition).id;
    reasons.FindNode(random)->floatValue = 0;
    reasons.FindNode(random)->floatValueB = 1;
    reasons.FindNode(compare)->floatValueB = .5f;
    reasons.FindNode(explain)->stringValue = "スタミナを確認";
    Link(reasons, start, 0, explain, 0);
    Link(reasons, random, 0, compare, 0);
    Link(reasons, compare, 0, explain, 1);
    VisualScriptRuntime runtime;
    runtime.ResetVariables(reasons);
    Check(
        runtime.ExecuteEvent(reasons, N::EventStart, enemy, nullptr, 0, error),
        error);
    Check(runtime.GetExplanations().size() == 1, "Reason not recorded");
    const auto reason = runtime.GetExplanations().begin()->second;
    Check(reason.operands.size() == 1 &&
              reason.result == (reason.operands[0].left > .5f),
          "Reason does not match actual condition");
    const auto *value = runtime.FindPinSnapshot(
        random, VisualScriptRuntime::PinDirection::Output, 0);
    Check(value && value->value.number == reason.operands[0].left,
          "Reason evaluated random again");
    const auto count = runtime.GetExecutionTrace().size();
    (void)runtime.GetExplanations();
    Check(count == runtime.GetExecutionTrace().size(),
          "Reading reasons executed graph");
    scene.SetRuntimeUpdateEnabled(false);
    auto *guide = enemy.AddComponent<AssetGuideComponent>();
    auto &child = scene.CreateGameObject("Body");
    child.SetPrefabObjectId("body-fixed");
    child.SetParent(&enemy, false);
    child.AddComponent<CharacterMotorComponent>()->settings.speed = 3;
    guide->roles["body"] = "body-fixed";
    auto &other = scene.CreateGameObject("Other");
    auto *otherGuide = other.AddComponent<AssetGuideComponent>();
    auto &otherChild = scene.CreateGameObject("Body");
    otherChild.SetPrefabObjectId("body-fixed");
    otherChild.SetParent(&other, false);
    otherChild.AddComponent<CharacterMotorComponent>()->settings.speed = 9;
    otherGuide->roles["body"] = "body-fixed";
    Coauthor::GuideField speed;
    speed.id = "speed";
    speed.label = "移動速度";
    speed.target.kind = "component";
    speed.target.role = "body";
    speed.target.componentType = "CharacterMotor";
    speed.target.field = "speed";
    speed.target.type = "Float";
    speed.hasRange = true;
    speed.minimum = 0;
    speed.maximum = 30;
    SettingBindingService::Value current;
    Check(SettingBindingService::Get(enemy, speed.target, current, error) &&
              current.data.number == 3,
          error);
    SettingBindingService::Plan settings;
    Check(SettingBindingService::Preview(enemy, {{speed, Number(5)}}, settings,
                                         error) &&
              SettingBindingService::Apply(enemy, settings, error),
          error);
    Check(child.GetComponent<CharacterMotorComponent>()->settings.speed == 5 &&
              otherChild.GetComponent<CharacterMotorComponent>()
                      ->settings.speed == 9,
          "Guide edited another prefab instance");
    Check(!SettingBindingService::Apply(enemy, settings, error),
          "Stale settings preview accepted");
    Check(!SettingBindingService::Preview(enemy, {{speed, Number(100)}},
                                          settings, error),
          "Guide range ignored");
    Coauthor::Guide g;
    g.name = "敵の設定";
    g.fields = {speed};
    g.lessons = Array();
    const auto guideGuid = VisualScriptParameters::NewId();
    Check(AssetFileOperations::PlanCreate(
              assets,
              {{"Resources/Enemy.assetguide.json", Dump(Coauthor::Write(g))}},
              files, error, {{"Resources/Enemy.assetguide.json", guideGuid}}) &&
              AssetFileOperations::Apply(files, assets, error),
          error);
    guide->guideGuid = guideGuid;
    SceneSerializer serializer;
    serializer.Initialize(&assets, nullptr, nullptr, -1, {});
    std::string snapshot;
    Check(serializer.SerializeToString(scene, snapshot, error), error);
    Scene copy;
    copy.SetAssetManager(&assets);
    Check(serializer.DeserializeFromString(copy, snapshot, error, false),
          error);
    Check(copy.FindGameObject(enemy.GetId()) &&
              copy.FindGameObject(enemy.GetId())
                  ->GetComponent<AssetGuideComponent>() &&
              copy.FindGameObject(enemy.GetId())
                      ->GetComponent<AssetGuideComponent>()
                      ->guideGuid == guideGuid,
          "Guide binding did not persist");
    auto &bare = scene.CreateGameObject("Bare");
    const auto components = bare.GetComponents().size();
    Check(!SettingBindingService::AddRequirements(
              bare,
              {{"motor", "self", "CharacterMotor", ""},
               {"bad", "self", "Unsupported", ""}},
              error) &&
              bare.GetComponents().size() == components,
          "Requirement validation partially mutated scene");
    Check(SettingBindingService::AddRequirements(
              bare, {{"motor", "self", "CharacterMotor", ""}}, error),
          error);

    auto &colors = scene.CreateGameObject("Colors");
    auto *colorScript = colors.AddComponent<VisualScriptComponent>();
    colorScript->SetAssetManager(&assets);
    colorScript->GetGraph().Clear();
    int colorCall = 0;
    Check(Behaviors::AddPreset(colorScript->GetGraph(), 1, colorCall, error),
          error);
    Coauthor::Guide colorGuide;
    std::map<std::string, std::string> colorRoles;
    Check(
        SettingBindingService::Describe(colors, colorGuide, colorRoles, error),
        error);
    bool colorFound = false;
    for (const auto &f : colorGuide.fields)
      if (f.target.type == "Color") {
        auto rgba = Array();
        rgba.array = {Number(.1), Number(.2), Number(.3)};
        SettingBindingService::Plan colorPlan;
        Check(SettingBindingService::Preview(colors, {{f, rgba}}, colorPlan,
                                             error) &&
                  SettingBindingService::Apply(colors, colorPlan, error),
              error);
        SettingBindingService::Value applied;
        Check(SettingBindingService::Get(colors, f.target, applied, error) &&
                  applied.data.array.size() == 3 &&
                  applied.data.array[2].number == .3,
              "Purpose color settings were not RGB");
        colorFound = true;
      }
    Check(colorFound, "Purpose colors were not exposed in guides");
    VisualScriptGraph api;
    api.Clear();
    EngineAPI::VisualScriptEdit edit(api);
    edit.AddNode("receive", N::EventTyped)
        .ConfigureEvent("receive", guid, damage);
    VisualScriptAuthoring::Preview patch;
    Check(edit.Preview(api, patch, error) &&
              VisualScriptAuthoring::Apply(api, patch, error),
          error);
    Check(api.GetNodes().front().functionOutputs.size() == 2,
          "Common event authoring API failed");
    const auto originalEnemyId = enemy.GetId();
    SettingBindingService::Plan outdated;
    Check(SettingBindingService::Preview(enemy, {{speed, Number(6)}}, outdated,
                                         error),
          error);
    std::string replaced;
    Check(serializer.SerializeToString(scene, replaced, error) &&
              serializer.DeserializeFromString(scene, replaced, error, false),
          error);
    Check(!SettingBindingService::Apply(*scene.FindGameObject(originalEnemyId),
                                        outdated, error),
          "A settings preview crossed a scene/Undo generation");
    std::cout << "PASS: typed schemas/GUID assets, named event API, fixed-ID "
                 "reorder, concurrent delayed payloads, missing/type/deleted "
                 "receiver handling, bounded chains, actual-value "
                 "explanations, scoped settings/atomic rejection, requirements "
                 "and guide persistence\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
  }
}
