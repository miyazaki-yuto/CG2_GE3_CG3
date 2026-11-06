#include "NodeControlTemplates.h"
#include "AssetCatalog.h"
#include "AssetManager.h"
#include "CharacterMotorComponent.h"
#include "CoauthorData.h"
#include "GameObject.h"
#include "PlayerCameraRig.h"
#include "PlayerControlsGraph.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptComponent.h"
#include "VisualScriptParameters.h"
#include <algorithm>
#include <filesystem>
#include <set>
#include <tuple>
namespace NodeControlTemplates {
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
static const char *kinds[] = {"TopDown2D", "Platformer2D", "Movement3D",
                              "FirstPerson3D"};
std::filesystem::path Resources(AssetManager &assets) {
  auto root = AssetPaths::From(assets.GetAssetRootDirectory());
  if (std::filesystem::exists(root / "Templates/Controls"))
    return root;
  return "Resources";
}
static std::string Revision(GameObject &o) {
  auto *s = o.GetComponent<VisualScriptComponent>();
  auto *m = o.GetComponent<CharacterMotorComponent>();
  auto *r = o.GetComponent<PlayerCameraRig>();
  return VisualScriptAuthoring::TextRevision(
      (s ? s->GetGraph().ToJson() : "") + (m ? m->settings.ToJson() : "") +
      (r ? r->settings.ToJson() : "") +
      (r ? std::to_string(r->cameraId) + ":" + std::to_string(r->targetId) +
               ":" + std::to_string(r->visualId)
         : "") +
      (m ? std::to_string(m->referenceId) + ":" + std::to_string(m->graphDriven)
         : ""));
}
bool Load(AssetManager &assets, int kind, VisualScriptGraph &graph,
          std::string &error) {
  if (kind < 0 || kind > 3) {
    error = "操作テンプレートの種類が不正です。";
    return false;
  }
  const auto path = Resources(assets) / "Templates/Controls" / kinds[kind] /
                    "PlayerControls.vscript";
  return graph.Load(AssetPaths::Text(path), error);
}
std::set<std::string> PublishedFields(AssetManager &assets, int kind) {
  if (kind < 0 || kind > 3)
    return {};
  const auto path = Resources(assets) / "Templates/Controls" / kinds[kind] /
                    "PlayerControls.vscript";
  std::error_code ec;
  const auto stamp = std::filesystem::last_write_time(path, ec);
  if (ec)
    return {};
  struct Cached {
    std::filesystem::file_time_type stamp;
    std::set<std::string> fields;
  };
  static std::map<std::string, Cached> cache;
  auto &value = cache[AssetPaths::Text(path)];
  if (value.stamp != stamp) {
    VisualScriptGraph graph;
    std::string error;
    if (!Load(assets, kind, graph, error))
      return {};
    value.fields.clear();
    for (const auto &v : graph.GetVariables())
      if (v.metadata.exposed)
        value.fields.insert(v.name);
    value.stamp = stamp;
  }
  return value.fields;
}
void Settings(VisualScriptGraph &graph, const CharacterMotorSettings &motor,
              const PlayerCameraSettings &camera, bool hasCamera) {
  for (auto &v : graph.GetVariables()) {
    for (const auto &f : CharacterMotorSettings::Floats())
      if (v.name == std::string("Motor.") + f.id) {
        v.floatValue = motor.*f.member;
        v.metadata = {v.metadata.exposed, f.label, f.description,
                      f.category,         true,    f.minimum,
                      f.maximum,          f.step};
      }
    for (const auto &f : CharacterMotorSettings::Bools())
      if (v.name == std::string("Motor.") + f.id)
        v.boolValue = motor.*f.member;
    for (const auto &f : PlayerCameraSettings::Floats())
      if (v.name == std::string("Camera.") + f.id) {
        v.floatValue = camera.*f.member;
        v.metadata = {v.metadata.exposed, f.label, f.description,
                      f.category,         true,    f.minimum,
                      f.maximum,          f.step};
      }
    for (const auto &f : PlayerCameraSettings::Bools())
      if (v.name == std::string("Camera.") + f.id)
        v.boolValue = camera.*f.member;
    if (v.name == "Motor.extraJumps")
      v.floatValue = static_cast<float>(motor.extraJumps);
    if (v.name == "HasCamera")
      v.boolValue = hasCamera;
  }
}
bool CopyEvents(AssetManager &assets, const std::string &folder,
                VisualScriptGraph &graph,
                std::vector<std::pair<std::string, std::string>> &files,
                std::map<std::string, std::string> &guids, std::string &error) {
  std::map<std::string, std::string> remap;
  const auto visit = [&](VisualScriptGraph &body) {
    for (auto &node : body.GetNodes())
      if (node.type == N::EventTyped || node.type == N::SendTyped) {
        if (!remap.contains(node.eventAsset)) {
          std::filesystem::path source;
          for (const auto &e : std::filesystem::directory_iterator(
                   Resources(assets) / "Templates/Controls/Events")) {
            if (e.path().extension() != L".json")
              continue;
            std::string text, issue;
            if (!VisualScriptAuthoring::ReadText(
                    AssetPaths::Text(e.path()) + ".meta", text, issue))
              continue;
            VisualScriptJson::JsonValue meta;
            if (VisualScriptJson::JsonParser(text).Parse(meta, issue)) {
              const auto *id = meta.Find("guid");
              if (id && id->string == node.eventAsset) {
                source = e.path();
                break;
              }
            }
          }
          if (source.empty()) {
            error = "操作テンプレートの共通イベントが見つかりません: " +
                    node.eventAsset;
            return false;
          }
          std::string text;
          if (!VisualScriptAuthoring::ReadText(AssetPaths::Text(source), text,
                                               error))
            return false;
          const auto path =
              AssetPaths::Text(AssetPaths::From(folder) / source.filename());
          const auto id = VisualScriptParameters::NewId();
          remap[node.eventAsset] = id;
          files.emplace_back(path, text);
          guids[path] = id;
        }
        node.eventAsset = remap.at(node.eventAsset);
      }
    return true;
  };
  if (!visit(graph))
    return false;
  for (auto &f : graph.GetFunctions())
    if (!visit(f.graph))
      return false;
  return true;
}
std::string Guide(const VisualScriptGraph &graph) {
  Coauthor::Guide guide;
  guide.name = "操作テンプレートの設定と学習";
  guide.description =
      "公開設定を調整し、Visual "
      "Scriptの処理ノードをダブルクリックして内部を学べます。入力・計算・イベン"
      "ト発生は通常のノードで構成されています。";
  for (const auto &v : graph.GetVariables())
    if (v.metadata.exposed) {
      Coauthor::GuideField field;
      field.id = v.id;
      field.label = v.metadata.displayName;
      field.description = v.metadata.description;
      field.category = v.metadata.category;
      field.target.kind = "variable";
      field.target.field = v.id;
      field.target.type = VisualScriptGraph::GetValueTypeName(v.type);
      field.hasRange = v.metadata.hasRange;
      field.minimum = v.metadata.minimum;
      field.maximum = v.metadata.maximum;
      field.step = v.metadata.step;
      guide.fields.push_back(field);
    }
  return VisualScriptJson::Dump(Coauthor::Write(guide), true);
}
bool Preview(GameObject &owner, AssetManager &assets,
             ControlMigrationPlan &plan, std::string &error) {
  plan = {};
  auto *motor = owner.GetComponent<CharacterMotorComponent>();
  auto *script = owner.GetComponent<VisualScriptComponent>();
  auto *rig = owner.GetComponent<PlayerCameraRig>();
  if (!motor || !script) {
    error = "共通移動とVisual Scriptが必要です。";
    return false;
  }
  if (motor->graphDriven) {
    error = "すでにノード実装です。内部の処理を開いて編集できます。";
    return false;
  }
  const auto &old = script->GetGraph();
  const int kind = rig                              ? rig->settings.mode
                   : motor->settings.plane == 1     ? 2
                   : motor->settings.horizontalOnly ? 1
                                                    : 0;
  const auto baseline =
      PlayerControlsGraph::Build(static_cast<PlayerControls::Kind>(kind),
                                 motor->settings, rig != nullptr, {}, false);
  std::set<int> removed;
  for (const auto &expected : baseline.GetNodes()) {
    if (std::string(VisualScriptGraph::CharacterEventName(expected.type))
            .size())
      continue;
    const auto *previous = old.FindNode(expected.id);
    if (!previous || previous->type != expected.type) {
      error = "標準の操作部分が改造されています。元の編集を保持し、自動変換は行"
              "いません。";
      return false;
    }
    const bool action = VisualScriptGraph::IsActionInput(expected.type);
    if (previous->boolValue != expected.boolValue ||
        previous->floatValue != expected.floatValue ||
        previous->floatValueB != expected.floatValueB ||
        previous->vectorValue.x != expected.vectorValue.x ||
        previous->vectorValue.y != expected.vectorValue.y ||
        previous->vectorValue.z != expected.vectorValue.z ||
        (!action && previous->stringValue != expected.stringValue)) {
      error = "操作ノードの既定値が改造されています。変更を消さないため自動変換"
              "を停止しました: " +
              previous->name;
      return false;
    }
    removed.insert(expected.id);
  }
  using Connection = std::tuple<int, int, int, int>;
  std::set<Connection> wanted, actual;
  for (const auto &l : baseline.GetLinks())
    if (removed.contains(l.sourceNodeId) && removed.contains(l.targetNodeId))
      wanted.emplace(l.sourceNodeId, l.sourcePinIndex, l.targetNodeId,
                     l.targetPinIndex);
  for (const auto &l : old.GetLinks()) {
    if (removed.contains(l.sourceNodeId) != removed.contains(l.targetNodeId)) {
      error = "操作部分へ独自の接続があります。元を保持し、新テンプレートへ手動"
              "で接続を移してください。";
      return false;
    }
    if (removed.contains(l.sourceNodeId))
      actual.emplace(l.sourceNodeId, l.sourcePinIndex, l.targetNodeId,
                     l.targetPinIndex);
  }
  if (wanted != actual) {
    error = "操作ノードの接続が改造されています。変更を保持するため自動変換を停"
            "止しました。";
    return false;
  }
  VisualScriptGraph graph;
  if (!Load(assets, kind, graph, error))
    return false;
  Settings(graph, motor->settings, rig ? rig->settings : PlayerCameraSettings{},
           rig != nullptr);
  for (auto &f : graph.GetFunctions())
    for (auto &n : f.graph.GetNodes())
      for (const auto &expected : baseline.GetNodes())
        if (VisualScriptGraph::IsActionInput(expected.type) &&
            n.type == expected.type && n.stringValue == expected.stringValue) {
          const auto *previous = old.FindNode(expected.id);
          n.stringValue = previous->stringValue;
          n.actionBindings = previous->actionBindings;
        }
  for (const auto &n : old.GetNodes())
    if (!removed.contains(n.id) &&
        (n.type == N::SetCharacterMove || n.type == N::RequestCharacterJump ||
         n.type == N::RequestCharacterDash ||
         n.type == N::SetCharacterJumpHeld || n.type == N::UpdatePlayerCamera ||
         n.type == N::SetCharacterFloat || n.type == N::SetCharacterBoolean ||
         n.type == N::SetPlayerCameraFloat ||
         n.type == N::SetPlayerCameraBoolean)) {
      error =
          "追加した処理に旧コントローラーへの要求・設定ノードがあります。元を保"
          "持しました。内部グラフへの接続と公開変数へ置き換えてください。";
      return false;
    }
  for (const auto &v : old.GetVariables()) {
    if (graph.FindVariable(v.name)) {
      error = "変数名が重複します。元の編集を保持しました: " + v.name;
      return false;
    }
    graph.GetVariables().push_back(v);
  }
  for (const auto &f : old.GetFunctions()) {
    if (graph.FindFunction(f.id)) {
      error = "内部処理IDが重複します。";
      return false;
    }
    graph.GetFunctions().push_back(f);
  }
  graph.GetBehaviors() = old.GetBehaviors();
  std::map<int, int> ids;
  for (const auto &n : old.GetNodes())
    if (!removed.contains(n.id)) {
      auto &added = graph.AddNode(n.type);
      const int id = added.id;
      added = n;
      added.id = id;
      added.x += 4000;
      ids[n.id] = id;
    }
  for (const auto &l : old.GetLinks())
    if (ids.contains(l.sourceNodeId) && ids.contains(l.targetNodeId))
      if (!graph.Connect(ids[l.sourceNodeId], l.sourcePinIndex,
                         ids[l.targetNodeId], l.targetPinIndex, &error))
        return false;
  for (const auto &frame : old.GetCommentFrames()) {
    std::vector<int> members;
    for (int n : frame.memberNodeIds)
      if (ids.contains(n))
        members.push_back(ids[n]);
    if (members.empty())
      continue;
    auto &added = graph.AddCommentFrame(frame.x + 4000, frame.y);
    const int id = added.id;
    added = frame;
    added.id = id;
    added.x += 4000;
    added.memberNodeIds = std::move(members);
  }
  // Legacy entry nodes receive an explicit graph forwarding connection.
  std::set<std::string> forwarded;
  for (const auto &previous : old.GetNodes()) {
    const std::string event =
        VisualScriptGraph::CharacterEventName(previous.type);
    if (event.empty() || !forwarded.insert(event).second)
      continue;
    const std::string label =
        VisualScriptGraph::GetNodeDisplayName(previous.type);
    int entry = 0;
    for (const auto &n : graph.GetNodes())
      if (n.type == N::EventTyped && n.name == label) {
        entry = n.id;
        break;
      }
    if (entry) {
      auto &send = graph.AddNode(N::SendCustomEvent);
      const int id = send.id;
      send.name = "従来のイベントへ通知";
      send.stringValue = event;
      send.x = 4400;
      send.y = 100 + static_cast<float>(id) * 20;
      if (!graph.Connect(entry, 0, id, 0, &error) ||
          !graph.Connect(entry, 1, id, 2, &error))
        return false;
    }
  }
  const auto issues = VisualScriptAuthoring::Validate(graph, true);
  if (!issues.empty()) {
    error = issues.front();
    return false;
  }
  plan.valid = true;
  plan.owner = owner.GetId();
  plan.revision = Revision(owner);
  plan.graph = std::move(graph);
  plan.changes = {
      "移動・ジャンプ・ダッシュ・視点・イベントを編集可能な内部グラフへ移します"
      "。",
      "公開設定へ現在の速度・ジャンプ・カメラ設定を引き継ぎます。",
      "追加した演出・イベント接続・関数・目的別処理を保持します。",
      "この配置のグラフを分離します。共有元のファイルは変更しません。",
      "C++"
      "の操作更新・イベント発生とRigidbodyの重力を止め、物理移動だけを共用しま"
      "す。"};
  error.clear();
  return true;
}
bool Commit(GameObject &owner, ControlMigrationPlan &plan, std::string &error) {
  if (!plan.valid || plan.owner != owner.GetId() ||
      Revision(owner) != plan.revision ||
      owner.GetScene()->IsRuntimeUpdateEnabled() ||
      owner.GetScene()->HasPendingDebugFrame()) {
    error = "変換確認後に編集状態が変わりました。再確認してください。";
    return false;
  }
  auto *motor = owner.GetComponent<CharacterMotorComponent>();
  auto *script = owner.GetComponent<VisualScriptComponent>();
  if (!motor || !script) {
    error = "変換先がありません。";
    return false;
  }
  script->SetScriptPath({});
  script->GetGraph() = plan.graph;
  motor->graphDriven = true;
  if (auto *body = owner.GetComponent<RigidbodyComponent>())
    body->SetUseGravity(false);
  if (auto *rig = owner.GetComponent<PlayerCameraRig>()) {
    rig->OnDisable();
    rig->settings.automaticUpdate = false;
  }
  plan.valid = false;
  error.clear();
  return true;
}
} // namespace NodeControlTemplates
