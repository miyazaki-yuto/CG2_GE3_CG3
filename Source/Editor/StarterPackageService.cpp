#include "StarterPackageService.h"
#include "AssetCatalog.h"
#include "AssetCustomizationService.h"
#include "AssetGuideComponent.h"
#include "AssetManager.h"
#include "CharacterMotorComponent.h"
#include "CoauthorAssetService.h"
#include "GameplayTemplates.h"
#include "PrefabInstanceComponent.h"
#include "PrimitiveRendererComponent.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "SettingBindingService.h"
#include "TransformComponent.h"
#include "UIElementComponent.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptComponent.h"
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
using namespace VisualScriptJson;
namespace {
using J = JsonValue;
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
void Require(bool ok, const std::string &text) {
  if (!ok)
    throw std::runtime_error(text);
}
std::string Path(const std::string &folder, const std::string &file) {
  return AssetPaths::Text(AssetPaths::From(folder) / AssetPaths::From(file));
}
bool Copyable(AssetType t) {
  return t == AssetType::Scene || t == AssetType::Prefab ||
         t == AssetType::VisualScript || t == AssetType::AssetGuide ||
         t == AssetType::Event || t == AssetType::TuningPreset ||
         t == AssetType::Starter;
}
void References(const J &j, AssetManager &assets, std::set<std::string> &refs) {
  if (j.type == J::Type::String) {
    auto id =
        assets.FindAsset(j.string) ? j.string : assets.FindGuidByPath(j.string);
    if (!id.empty())
      refs.insert(id);
    else if (!j.string.empty() && j.string[0] == '{')
      try {
        References(Coauthor::Parse(j.string), assets, refs);
      } catch (...) {
      };
  } else if (j.type == J::Type::Object)
    for (const auto &[name, v] : j.object) {
      if (name != "customizationJson" && name != "authoringId")
        References(v, assets, refs);
    }
  else if (j.type == J::Type::Array)
    for (const auto &v : j.array)
      References(v, assets, refs);
}
void Rewrite(J &j, const std::map<std::string, std::string> &replacements) {
  if (j.type == J::Type::String) {
    if (auto found = replacements.find(j.string); found != replacements.end())
      j.string = found->second;
    else if (!j.string.empty() && j.string.front() == '{')
      try {
        auto nested = Coauthor::Parse(j.string);
        Rewrite(nested, replacements);
        j.string = Dump(nested);
      } catch (...) {
      };
  } else if (j.type == J::Type::Object) {
    std::map<std::string, J> next;
    for (auto &[key, v] : j.object) {
      Rewrite(v, replacements);
      auto found = replacements.find(key);
      next[found == replacements.end() ? key : found->second] = std::move(v);
    }
    j.object = std::move(next);
  } else if (j.type == J::Type::Array)
    for (auto &v : j.array)
      Rewrite(v, replacements);
}
Coauthor::EventDefinition Damage() {
  Coauthor::EventDefinition d;
  d.name = "ダメージ";
  d.description = "敵・武器・UIで共有するダメージ通知です。";
  for (auto [id, name, type, required] :
       {std::tuple{"amount", "ダメージ量", T::Float, true},
        {"actor", "攻撃した相手", T::GameObject, false},
        {"point", "命中位置", T::Vector3, false},
        {"critical", "会心", T::Boolean, false}}) {
    Coauthor::EventField f;
    f.id = id;
    f.name = name;
    f.type = type;
    f.required = required;
    f.initial.type = type;
    d.fields.push_back(f);
  }
  return d;
}
struct Graph {
  VisualScriptGraph g;
  Graph() { g.Clear(); }
  int Add(N type, const std::string &label = {}) {
    const int id =
        g.AddNode(type, static_cast<float>((g.GetNodes().size() % 5) * 360),
                  static_cast<float>((g.GetNodes().size() / 5) * 420))
            .id;
    if (!label.empty())
      g.FindNode(id)->name = label;
    return id;
  }
  VisualScriptNode &At(int id) { return *g.FindNode(id); }
  void Link(int a, int ap, int b, int bp) {
    std::string error;
    Require(g.Connect(a, ap, b, bp, &error), error);
  }
  int Get(const std::string &name, T type = T::Float) {
    int n = Add(type == T::GameObject ? N::GetGameObjectVariable
                                      : N::GetFloatVariable);
    At(n).stringValue = name;
    return n;
  }
  int Set(const std::string &name) {
    int n = Add(N::SetFloatVariable);
    At(n).stringValue = name;
    return n;
  }
  void Variable(const std::string &name, T type, float value,
                const std::string &label = {}, uint64_t object = 0) {
    if (auto *existing = g.FindVariable(name)) {
      Require(existing->type == type, "既存変数の型が違います。");
      existing->floatValue = value;
      if (!label.empty()) {
        existing->metadata.exposed = true;
        existing->metadata.displayName = label;
      }
      return;
    }
    auto &v = g.AddVariable(type);
    v.name = name;
    v.floatValue = value;
    v.id = VisualScriptParameters::NewId();
    v.metadata.exposed = !label.empty();
    v.metadata.displayName = label;
    v.metadata.description = label;
    v.metadata.hasRange = type == T::Float && v.metadata.exposed;
    v.metadata.minimum = 0;
    v.metadata.maximum = 100;
    if (type == T::GameObject &&
        object) { /* Defaults never capture scene IDs. */
    }
  }
};
VisualScriptGraph EnemyGraph(const std::string &damage) {
  Graph b;
  b.Variable("Speed", T::Float, 2, "移動速度");
  b.Variable("MaxHP", T::Float, 20, "最大HP");
  b.Variable("HP", T::Float, 20);
  b.Variable("Target", T::GameObject, 0, "追いかける相手");
  int start = b.Add(N::EventStart), init = b.Set("HP"), max = b.Get("MaxHP");
  b.Link(start, 0, init, 0);
  b.Link(max, 0, init, 1);
  int update = b.Add(N::EventUpdate),
      explain = b.Add(N::ExplainCondition, "追従対象の確認"),
      target = b.Get("Target", T::GameObject), tag = b.Add(N::CompareTag);
  b.At(tag).stringValue = "Player";
  b.At(explain).stringValue = "追従相手が有効で、Playerタグが付いています";
  b.Link(update, 0, explain, 0);
  b.Link(target, 0, tag, 0);
  b.Link(tag, 0, explain, 1);
  int speed = b.Add(N::SetCharacterFloat), speedValue = b.Get("Speed"),
      move = b.Add(N::SetCharacterMove), position = b.Add(N::GetPosition),
      selfPosition = b.Add(N::GetPosition), sub = b.Add(N::SubtractVector3),
      normalize = b.Add(N::NormalizeVector3);
  b.At(speed).stringValue = "speed";
  b.Link(explain, 0, speed, 0);
  b.Link(speedValue, 0, speed, 2);
  b.Link(speed, 0, move, 0);
  b.Link(target, 0, position, 0);
  b.Link(position, 0, sub, 0);
  b.Link(selfPosition, 0, sub, 1);
  b.Link(sub, 0, normalize, 0);
  b.Link(normalize, 0, move, 2);
  // Incomplete setup stops deliberately; the explanation tells the user why.
  int stop = b.Add(N::SetCharacterMove, "設定待ち・移動を停止");
  b.Link(explain, 1, stop, 0);
  int received = b.Add(N::EventTyped), setHP = b.Set("HP"), hp = b.Get("HP"),
      subtract = b.Add(N::SubtractFloat),
      alive = b.Add(N::ExplainCondition, "HPが残っています"),
      compare = b.Add(N::GreaterFloat),
      deleteNode = b.Add(N::DestroyGameObject),
      flash = b.Add(N::SetRendererColor), wait = b.Add(N::Delay),
      restore = b.Add(N::SetRendererColor);
  b.At(received).eventAsset = damage;
  Coauthor::RefreshEventPins(b.g, received, Damage());
  b.At(alive).stringValue = "ダメージを受けた後もHPが0より大きい";
  b.At(flash).vectorValue = {1, .1f, .1f};
  b.At(wait).floatValue = .12f;
  b.At(restore).vectorValue = {.9f, .25f, .15f};
  b.Link(received, 0, setHP, 0);
  b.Link(hp, 0, subtract, 0);
  b.Link(received, 1, subtract, 1);
  b.Link(subtract, 0, setHP, 1);
  b.Link(setHP, 0, alive, 0);
  b.Link(hp, 0, compare, 0);
  b.Link(compare, 0, alive, 1);
  b.Link(alive, 0, flash, 0);
  b.Link(flash, 0, wait, 0);
  b.Link(wait, 0, restore, 0);
  b.Link(alive, 1, deleteNode, 0);
  return b.g;
}
void AddBody(GameObject &o) {
  o.SetTag("Enemy");
  o.AddComponent<PrimitiveRendererComponent>(
       nullptr, PrimitiveRendererComponent::PrimitiveType::Sphere, -1)
      ->SetColor({.9f, .25f, .15f, 1});
  auto *c = o.AddComponent<ColliderComponent>(
      nullptr, -1, ColliderComponent::ColliderType::Capsule);
  c->SetCenterOffset({0, .9f, 0});
  auto *body = o.AddComponent<RigidbodyComponent>();
  body->SetFriction(0);
  auto *motor = o.AddComponent<CharacterMotorComponent>();
  motor->settings.speed = 2;
}
void Button(Scene &scene, const std::string &name, const std::string &label,
            const std::string &go, float y) {
  auto &o = scene.CreateGameObject(name);
  auto *ui = o.AddComponent<UIElementComponent>();
  ui->kind = UIElementComponent::Kind::Button;
  ui->text = label;
  ui->clickEvent = "Click";
  ui->position = {480, y, 0};
  ui->size = {320, 64, 0};
  Graph b;
  auto event = b.Add(N::EventButtonClick);
  b.At(event).stringValue = "Click";
  auto load = b.Add(N::GoToScene);
  b.At(load).stringValue = go;
  b.Link(event, 0, load, 0);
  o.AddComponent<VisualScriptComponent>()->GetGraph() = b.g;
}
void Label(Scene &scene, const std::string &text) {
  auto *ui = scene.CreateGameObject("説明").AddComponent<UIElementComponent>();
  ui->text = text;
  ui->position = {40, 50, 0};
  ui->size = {1160, 160, 0};
  ui->fontSize = 28;
}
struct Bundle {
  std::vector<std::pair<std::string, std::string>> files;
  std::map<std::string, std::string> guids;
  std::string Add(const std::string &folder, const std::string &name,
                  const std::string &text, const std::string &wanted = {}) {
    auto path = Path(folder, name);
    auto guid = wanted.empty() ? VisualScriptParameters::NewId() : wanted;
    files.push_back({path, text});
    guids[path] = guid;
    return guid;
  }
};
void SceneFile(Bundle &bundle, const std::string &folder,
               const std::string &name, Scene &scene, const std::string &guid) {
  SceneSerializer serializer;
  std::string text, error;
  for (const auto &object : scene.GetGameObjects())
    if (auto *script = object->GetComponent<VisualScriptComponent>()) {
      VisualScriptGraph check;
      Require(check.LoadFromJson(script->GetGraph().ToJson(), error),
              object->GetName() + ": " + error);
    }
  Require(serializer.SerializeToString(scene, text, error), error);
  bundle.Add(folder, name, text, guid);
}
} // namespace
bool StarterPackageService::Builtin(AssetManager &assets, int kind,
                                    const std::string &folder, Plan &result,
                                    std::string &error) {
  result = {};
  try {
    Require(kind >= 0 && kind <= 1, "スターターの種類が不正です。");
    Bundle bundle;
    const auto damage = bundle.Add(folder, "Damage.event.json",
                                   Dump(Coauthor::Write(Damage())));
    const auto enemyScript =
        bundle.Add(folder, "Enemy.vscript", EnemyGraph(damage).ToJson());
    Scene prefabScene;
    prefabScene.SetAssetManager(&assets);
    auto &enemy = prefabScene.CreateGameObject("Guided Enemy");
    AddBody(enemy);
    enemy.SetPrefabObjectId(VisualScriptParameters::NewId());
    auto *script = enemy.AddComponent<VisualScriptComponent>();
    script->GetGraph() = EnemyGraph(damage);
    script->SetAssetManager(&assets);
    // Reuse the exact graph's public IDs in the guide and the exported shared
    // script.
    bundle.files.back().second = script->GetGraph().ToJson();
    Coauthor::Guide guide;
    std::map<std::string, std::string> roles;
    Require(SettingBindingService::Describe(enemy, guide, roles, error), error);
    guide.requirements = {
        {"visual", "self", "Visual", "見た目"},
        {"motor", "self", "CharacterMotor", "移動と地面の当たり判定"}};
    guide.name = "敵の設定ガイド";
    guide.test = Object();
    guide.test.object["damageEvent"] = String(damage);
    for (const auto &n : script->GetGraph().GetNodes())
      if (n.type == N::ExplainCondition) {
        auto lesson = Object();
        lesson.object = {{"name", String("条件のノードを開く: " + n.name)},
                         {"description", String(n.stringValue)},
                         {"node", String(n.authoringId)},
                         {"graph", String("main")}};
        guide.lessons.array.push_back(lesson);
      }
    const auto guideGuid = bundle.Add(folder, "Enemy.assetguide.json",
                                      Dump(Coauthor::Write(guide)));
    auto *gc = enemy.AddComponent<AssetGuideComponent>();
    gc->guideGuid = guideGuid;
    gc->roles = roles;
    script->SetScriptPath(
        TeamWorkspace::PortablePath(Path(folder, "Enemy.vscript")));
    script->SetScriptGuid(enemyScript);
    SceneSerializer serializer;
    std::string text;
    Require(
        serializer.SerializeHierarchyToString(prefabScene, enemy, text, error),
        error);
    const auto enemyPrefab = bundle.Add(folder, "Enemy.prefab", text);
    const auto titleGuid = VisualScriptParameters::NewId(),
               stageGuid = VisualScriptParameters::NewId(),
               resultGuid = VisualScriptParameters::NewId();
    Scene title("Title"), finish("Result");
    Label(title,
          kind == 0 ? "2Dアクション — WASD / Space でゴールへ"
                    : "3Dアクション — WASD / マウス / Space、クリックで攻撃");
    Button(title, "Start", "ゲーム開始", stageGuid, 300);
    Label(finish, "結果画面 — もう一度遊んで設定を調整しましょう");
    Button(finish, "Retry", "リトライ", stageGuid, 300);
    Button(finish, "Title", "タイトルへ", titleGuid, 390);
    SceneFile(bundle, folder, "Title.json", title, titleGuid);
    SceneFile(bundle, folder, "Result.json", finish, resultGuid);
    {
      GameplayTemplates::Options options;
      options.kind = static_cast<PlayerControls::Kind>(kind == 0 ? 1 : 2);
      GameplayTemplates::ApplyKindDefaults(options);
      options.name = "Stage";
      AssetFileOperations::Plan templatePlan;
      Require(GameplayTemplates::PreviewTestScene(assets, folder, options,
                                                  templatePlan, error),
              error);
      const auto sceneFile=std::find_if(templatePlan.files.begin(),templatePlan.files.end(),[&](const auto& file){return file.destination==templatePlan.rootDestination;});
      Require(sceneFile!=templatePlan.files.end(),"操作テンプレートのシーンがありません。");
      std::map<std::string,std::pair<std::string,std::string>> plannedScripts;
      for(const auto& file:templatePlan.files){
        const auto path=AssetPaths::From(file.destination);
        if(path.extension()==L".meta"){
          auto asset=path;asset.replace_extension();
          if(AssetPaths::Text(asset)!=templatePlan.rootDestination){const auto meta=Coauthor::Parse(file.inlineData);bundle.guids[AssetPaths::Text(asset)]=Coauthor::Text(meta,"guid");}
        }else if(file.destination!=templatePlan.rootDestination)bundle.files.emplace_back(file.destination,file.inlineData);
      }
      for(const auto& [path,scriptText]:bundle.files)if(AssetPaths::From(path).extension()==L".vscript"&&bundle.guids.contains(path))plannedScripts[bundle.guids.at(path)]={path,scriptText};
      auto sceneJson=Coauthor::Parse(sceneFile->inlineData);
      std::string controllerPath,controllerGuid;
      for(auto& object:sceneJson.object["gameObjects"].array)for(auto& c:object.object["components"].array)if(Coauthor::Text(c,"type")=="VisualScript"){
        const auto id=Coauthor::Text(c,"scriptGuid");if(const auto found=plannedScripts.find(id);found!=plannedScripts.end()){
          controllerPath=found->second.first;controllerGuid=id;c.object["graphJson"]=String(found->second.second);c.object["scriptPath"]=String("");c.object["scriptGuid"]=String("");
        }
      }
      auto source=Dump(sceneJson);

      Scene stage;
      stage.SetAssetManager(&assets);
      Require(serializer.DeserializeFromString(stage, source, error, false),
              error);
      auto *player = stage.FindGameObject("Stage");
      Require(player != nullptr, "プレイヤーがありません。");
      player->SetName("Player");
      // Public enemy settings are independent from player controls.
      Scene prepared;
      Require(serializer.DeserializeFromString(prepared, text, error, false),
              error);
      auto *placedPointer =
          stage.AppendHierarchy(std::move(prepared), enemy.GetId());
      Require(placedPointer != nullptr, "敵Prefabを配置できません。");
      auto &placed = *placedPointer;
      placed.SetName("Enemy");
      placed.GetTransform().SetPosition({5, 0, kind == 0 ? 0.f : 3.f});
      placed.AddComponent<PrefabInstanceComponent>(enemyPrefab, false);
      auto *behavior = placed.GetComponent<VisualScriptComponent>();
      behavior->SetAssetManager(&assets);
      auto *target = behavior->GetGraph().FindVariable("Target");
      Require(target != nullptr, "対象の公開変数がありません。");
      Require(behavior->SetInitialValue(
                  target->id,
                  VisualScriptParameterValue::Object(player->GetId()), error),
              error);
      auto &graph = player->GetComponent<VisualScriptComponent>()->GetGraph();
      Graph attack;
      attack.g = graph;
      int update = attack.Add(N::EventUpdate),
          pressed = attack.Add(N::MouseTriggered),
          branch = attack.Add(N::Branch), find = attack.Add(N::FindGameObject),
          send = attack.Add(N::SendTyped);
      attack.At(find).stringValue = "Enemy";
      attack.At(send).eventAsset = damage;
      Coauthor::RefreshEventPins(attack.g, send, Damage());
      attack.At(send).eventValues["amount"] = Number(10);
      attack.Link(update, 0, branch, 0);
      attack.Link(pressed, 0, branch, 1);
      attack.Link(branch, 0, send, 0);
      attack.Link(find, 0, send, 1);
      graph = attack.g;
      auto &goal = stage.CreateGameObject("Goal");
      goal.GetTransform().SetPosition({9, 1, 0});
      auto *collision = goal.AddComponent<ColliderComponent>(
          nullptr, -1, ColliderComponent::ColliderType::Aabb);
      collision->SetTrigger(true);
      collision->SetHalfExtents({.7f, 1, 1});
      goal.AddComponent<PrimitiveRendererComponent>(
              nullptr, PrimitiveRendererComponent::PrimitiveType::Sphere, -1)
          ->SetColor({.2f, 1, .3f, 1});
      Graph goalGraph;
      int enter = goalGraph.Add(N::EventCollisionEnter),
          tag = goalGraph.Add(N::CompareTag),
          check = goalGraph.Add(N::ExplainCondition),
          next = goalGraph.Add(N::GoToScene);
      goalGraph.At(tag).stringValue = "Player";
      goalGraph.At(check).stringValue = "ゴールに触れた相手はPlayerです";
      goalGraph.At(next).stringValue = resultGuid;
      goalGraph.Link(enter, 1, tag, 0);
      goalGraph.Link(enter, 0, check, 0);
      goalGraph.Link(tag, 0, check, 1);
      goalGraph.Link(check, 0, next, 0);
      goal.AddComponent<VisualScriptComponent>()->GetGraph() = goalGraph.g;
      if (kind == 0) {
        for (int i = 0; i < 3; ++i) {
          auto &platform =
              stage.CreateGameObject("Platform " + std::to_string(i + 1));
          platform.GetTransform().SetPosition(
              {3.f + i * 2.5f, .7f + i * .65f, 0});
          auto *c = platform.AddComponent<ColliderComponent>(
              nullptr, -1, ColliderComponent::ColliderType::Aabb);
          c->SetHalfExtents({.9f, .2f, .8f});
          auto *visual = platform.AddComponent<PrimitiveRendererComponent>(
              nullptr, PrimitiveRendererComponent::PrimitiveType::Sphere, -1);
          visual->SetColor({.25f, .6f, .9f, 1});
          platform.GetTransform().SetScale({1.8f, .4f, 1});
        }
        goal.GetTransform().SetPosition({9, 2.7f, 0});
      }
      if (kind == 1) {
        auto *playerScript = player->GetComponent<VisualScriptComponent>();
        Graph health;
        health.g = playerScript->GetGraph();
        health.Variable("MaxHP", T::Float, 30, "最大HP");
        health.Variable("HP", T::Float, 30);
        int start = health.Add(N::EventStart), init = health.Set("HP"),
            maximum = health.Get("MaxHP");
        health.Link(start, 0, init, 0);
        health.Link(maximum, 0, init, 1);
        int receive = health.Add(N::EventTyped);
        health.At(receive).eventAsset = damage;
        Coauthor::RefreshEventPins(health.g, receive, Damage());
        int hp = health.Get("HP"), subtract = health.Add(N::SubtractFloat),
            set = health.Set("HP"), alive = health.Add(N::ExplainCondition),
            comparison = health.Add(N::GreaterFloat),
            gameover = health.Add(N::GoToScene);
        health.At(alive).stringValue = "プレイヤーのHPが0より大きい";
        health.At(gameover).stringValue = resultGuid;
        health.Link(receive, 0, set, 0);
        health.Link(receive, 1, subtract, 1);
        health.Link(hp, 0, subtract, 0);
        health.Link(subtract, 0, set, 1);
        health.Link(set, 0, alive, 0);
        health.Link(hp, 0, comparison, 0);
        health.Link(comparison, 0, alive, 1);
        health.Link(alive, 1, gameover, 0);
        auto &hud = stage.CreateGameObject("Player HP");
        auto *gauge = hud.AddComponent<UIElementComponent>();
        gauge->kind = UIElementComponent::Kind::Gauge;
        gauge->position = {30, 160, 0};
        gauge->size = {300, 32, 0};
        gauge->maximum = 30;
        gauge->value = 30;
        int healthUpdate = health.Add(N::EventUpdate),
            ui = health.Add(N::FindGameObject),
            refresh = health.Add(N::SetUIGauge);
        health.At(ui).stringValue = "Player HP";
        health.Link(healthUpdate, 0, refresh, 0);
        health.Link(ui, 0, refresh, 1);
        health.Link(hp, 0, refresh, 2);
        health.Link(maximum, 0, refresh, 3);
        playerScript->GetGraph() = health.g;
        Require(AssetCustomizationService::Begin(*behavior, error), error);
        Graph touch;
        touch.g = behavior->GetGraph();
        int contact = touch.Add(N::EventCollisionStay),
            cooldown = touch.Add(N::Cooldown),
            contactTag = touch.Add(N::CompareTag),
            condition = touch.Add(N::ExplainCondition),
            contactSend = touch.Add(N::SendTyped);
        touch.At(cooldown).floatValue = 1;
        touch.At(contactTag).stringValue = "Player";
        touch.At(condition).stringValue = "接触した相手がPlayerです";
        touch.At(contactSend).eventAsset = damage;
        Coauthor::RefreshEventPins(touch.g, contactSend, Damage());
        touch.At(contactSend).eventValues["amount"] = Number(10);
        touch.Link(contact, 0, condition, 0);
        touch.Link(contact, 1, contactTag, 0);
        touch.Link(contactTag, 0, condition, 1);
        touch.Link(condition, 0, cooldown, 0);
        touch.Link(cooldown, 0, contactSend, 0);
        touch.Link(contact, 1, contactSend, 1);
        behavior->GetGraph() = touch.g;
      }
      Button(stage, "Retry", "最初から", stageGuid, 600);
      Button(stage, "Result", "結果画面へ", resultGuid, 520);
      // Publish the final editable player graph, including the starter's attack nodes.
      if(!controllerPath.empty()){
        auto* controller=player->GetComponent<VisualScriptComponent>();auto state=controller->CaptureAuthoringState();state.path=controllerPath;state.guid=controllerGuid;state.savedGraphJson=state.graph.ToJson();state.lastError.clear();Require(controller->RestoreAuthoringState(state),"操作グラフを保存できません。");
        for(auto& file:bundle.files)if(file.first==controllerPath)file.second=state.graph.ToJson();
      }
      SceneFile(bundle, folder, "Stage.json", stage, stageGuid);
      // The same enemy graph also drives the standalone sample; no hidden
      // native game behavior.
    }
    result.project.sceneOrder = {titleGuid, stageGuid, resultGuid};
    result.project.startupSceneGuid = titleGuid;
    auto manifest = Object(), entries = Array(), project = Object(),
         order = Array();
    for (const auto &guid : result.project.sceneOrder)
      order.array.push_back(String(guid));
    project.object = {{"format", String("CG2GameProject")},
                      {"version", Number(1)},
                      {"sceneOrder", order},
                      {"startupSceneGuid", String(titleGuid)}};
    for (const auto &[path, guid] : bundle.guids) {
      auto item = Object();
      item.object = {{"guid", String(guid)},
                     {"path", String(AssetPaths::Text(
                                  AssetPaths::From(path).lexically_relative(
                                      AssetPaths::From(folder))))}};
      entries.array.push_back(item);
    }
    auto auxiliary = Array();
    for (const auto &[path, data] : bundle.files)
      if (AssetPaths::From(path).extension() == ".wav") {
        (void)data;
        auxiliary.array.push_back(
            String(AssetPaths::Text(AssetPaths::From(path).lexically_relative(
                AssetPaths::From(folder)))));
      }
    manifest.object = {
        {"format", String("CG2Starter")},
        {"version", Number(1)},
        {"engineFormat", Number(13)},
        {"name", String(kind == 0 ? "2Dアクション" : "3Dアクション")},
        {"description", String("タイトル→ステージ→結果。Enemy."
                               "prefabの設定ガイドで対象・速度・HPを調整し、独"
                               "立テストからダメージを送れます。")},
        {"project", project},
        {"assets", entries},
        {"auxiliary", auxiliary},
        {"guideGuid", String(guideGuid)}};
    result.manifest = bundle.Add(folder, "Game.starter.json", Dump(manifest));
    Require(AssetFileOperations::PlanCreate(assets, bundle.files, result.files,
                                            error, bundle.guids),
            error);
    result.files.label = "編集可能なゲームスターターを作成";
    error.clear();
    return true;
  } catch (const std::exception &e) {
    result = {};
    error = e.what();
    return false;
  }
}
bool StarterPackageService::Apply(AssetManager &assets, Plan &plan,
                                  std::string &error) {
  for (const auto &[path, revision] : plan.sources)
    if (AssetFileOperations::FileRevision(path) != revision) {
      error =
          "確認後にスターターの元データが変わりました。再確認してください。";
      return false;
    }
  return AssetFileOperations::Apply(plan.files, assets, error);
}
bool StarterPackageService::Clone(AssetManager &assets, const std::string &guid,
                                  const std::string &folder, Plan &plan,
                                  std::string &error) {
  plan = {};
  try {
    J manifest;
    Require(Coauthor::Load(assets, guid, "Starter", manifest, error), error);
    const auto *source = assets.FindAsset(guid);
    const auto sourceFolder = AssetPaths::From(source->filePath).parent_path();
    std::map<std::string, std::string> replacements;
    Bundle bundle;
    std::vector<std::pair<std::string, std::string>> staged;
    for (const auto &entry : manifest.object.at("assets").array) {
      auto old = Coauthor::Text(entry, "guid");
      const auto *record = assets.FindAsset(old);
      Require(record != nullptr,
              "スターターの依存素材が不足しています: " + old);
      if (Coauthor::Flag(entry, "shared") || !Copyable(record->type)) {
        plan.shared.push_back(record->filePath);
        continue;
      }
      const auto relative = Coauthor::Text(
          entry, "path",
          AssetPaths::Text(AssetPaths::From(record->filePath).filename()));
      const auto path = Path(folder, relative);
      Require(AssetPaths::Inside(folder, path),
              "出力先の相対パスが範囲外です。");
      const auto id = VisualScriptParameters::NewId();
      replacements[old] = id;
      replacements[record->filePath] = TeamWorkspace::PortablePath(path);
      replacements[TeamWorkspace::PortablePath(record->filePath)] =
          TeamWorkspace::PortablePath(path);
      std::string data;
      Require(VisualScriptAuthoring::ReadText(record->filePath, data, error),
              error);
      staged.push_back({path, data});
      bundle.guids[path] = id;
      plan.sources[record->filePath] =
          AssetFileOperations::FileRevision(record->filePath);
    }
    if (auto *auxiliary = manifest.Find("auxiliary"))
      for (const auto &entry : auxiliary->array) {
        Require(entry.type == J::Type::String,
                "補助ファイルのパスが不正です。");
        const auto from = AssetPaths::Text(sourceFolder /
                                           AssetPaths::From(entry.string)),
                   to = Path(folder, entry.string);
        Require(AssetPaths::Inside(AssetPaths::Text(sourceFolder), from) &&
                    AssetPaths::Inside(folder, to),
                "補助ファイルが範囲外です。");
        std::string data;
        Require(VisualScriptAuthoring::ReadText(from, data, error), error);
        replacements[from] = TeamWorkspace::PortablePath(to);
        replacements[TeamWorkspace::PortablePath(from)] =
            TeamWorkspace::PortablePath(to);
        bundle.files.push_back({to, data});
        plan.sources[from] = AssetFileOperations::FileRevision(from);
      }
    for (auto &[path, data] : staged) {
      auto json = Coauthor::Parse(data);
      Rewrite(json, replacements);
      bundle.files.push_back({path, Dump(json)});
    }
    Rewrite(manifest, replacements);
    GameProject project;
    Require(project.LoadJson(Dump(manifest.object.at("project")), error),
            error);
    plan.project = project.GetState();
    plan.manifest = bundle.Add(folder, "Game.starter.json", Dump(manifest));
    Require(AssetFileOperations::PlanCreate(assets, bundle.files, plan.files,
                                            error, bundle.guids),
            error);
    error.clear();
    return true;
  } catch (const std::exception &e) {
    plan = {};
    error = e.what();
    return false;
  }
}
bool StarterPackageService::Capture(AssetManager &assets,
                                    const GameProject &project,
                                    const std::string &path, std::string &guid,
                                    std::string &error) {
  try {
    Require(project.ValidateAssets(assets, error), error);
    std::set<std::string> gathered;
    std::function<void(const std::string &)> collect = [&](const auto &id) {
      if (!gathered.insert(id).second)
        return;
      const auto *a = assets.FindAsset(id);
      Require(a != nullptr, "依存アセットがありません: " + id);
      if (Copyable(a->type)) {
        std::string data;
        Require(VisualScriptAuthoring::ReadText(a->filePath, data, error),
                error);
        std::set<std::string> refs;
        References(Coauthor::Parse(data), assets, refs);
        for (const auto &dependency : refs)
          collect(dependency);
      }
    };
    for (const auto &id : project.GetState().sceneOrder)
      collect(id);
    auto manifest = Object(), entries = Array();
    for (const auto &id : gathered) {
      const auto *a = assets.FindAsset(id);
      auto item = Object();
      item.object = {
          {"guid", String(id)},
          {"path",
           String(id + "/" +
                  AssetPaths::Text(AssetPaths::From(a->filePath).filename()))},
          {"shared", Boolean(!Copyable(a->type))}};
      entries.array.push_back(item);
    }
    manifest.object = {{"format", String("CG2Starter")},
                       {"version", Number(1)},
                       {"name", String("チームのスターター")},
                       {"project", Coauthor::Parse(project.ToJson())},
                       {"assets", entries}};
    return CoauthorAssetService::Create(assets, path, Dump(manifest), guid,
                                        error);
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
