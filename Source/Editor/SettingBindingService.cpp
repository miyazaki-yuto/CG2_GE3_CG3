#include "SettingBindingService.h"
#include "AssetCustomizationService.h"
#include "AssetGuideComponent.h"
#include "AssetManager.h"
#include "BehaviorModel.h"
#include "CharacterMotorComponent.h"
#include "ColliderComponent.h"
#include "GameObject.h"
#include "Graphics.h"
#include "ModelRendererComponent.h"
#include "PlayerCameraRig.h"
#include "PrefabInstanceComponent.h"
#include "PrefabOverrideService.h"
#include "PrimitiveRendererComponent.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "SpriteRendererComponent.h"
#include "UIElementComponent.h"
#include "VisualScriptComponent.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <set>
using namespace VisualScriptJson;
using J = JsonValue;
using B = Coauthor::Binding;
using T = VisualScriptValueType;
namespace {
void Need(bool ok, const std::string &error) {
  if (!ok)
    throw std::runtime_error(error);
}
bool Editing(GameObject &root, std::string &error) {
  if (!root.GetScene() || root.GetScene()->IsRuntimeUpdateEnabled() ||
      root.GetScene()->HasPendingDebugFrame()) {
    error = "再生・デバッグ停止中の編集はできません。";
    return false;
  }
  return true;
}
VisualScriptComponent *Script(GameObject &object, const B &b) {
  auto *script = object.GetComponent<VisualScriptComponent>();
  return script && (b.componentId.empty() ||
                    script->GetPrefabComponentId() == b.componentId)
             ? script
             : nullptr;
}
VisualScriptNode *Node(VisualScriptComponent &script, const B &b) {
  auto *graph = script.GetGraph().FindGraph(b.graph);
  if (!graph)
    return nullptr;
  for (auto &n : graph->GetNodes())
    if (n.authoringId == b.node)
      return &n;
  return nullptr;
}
template <class ComponentType>
ComponentType *ComponentOf(GameObject &o, const B &b) {
  auto *c = o.GetComponent<ComponentType>();
  return c && (b.componentId.empty() ||
               c->GetPrefabComponentId() == b.componentId)
             ? c
             : nullptr;
}
J ComponentValue(GameObject &object, const B &b, std::string &error) {
  if (b.componentType == "CharacterMotor") {
    auto *c = ComponentOf<CharacterMotorComponent>(object, b);
    Need(c != nullptr, "移動コンポーネントの参照先がありません。");
    const auto j = Coauthor::Parse(c->settings.ToJson());
    const auto *v = j.Find(b.field);
    Need(v != nullptr, "移動設定の項目がありません。");
    return *v;
  }
  if (b.componentType == "PlayerCameraRig") {
    auto *c = ComponentOf<PlayerCameraRig>(object, b);
    Need(c != nullptr, "カメラリグの参照先がありません。");
    const auto j = Coauthor::Parse(c->settings.ToJson());
    const auto *v = j.Find(b.field);
    Need(v != nullptr, "カメラ設定の項目がありません。");
    return *v;
  }
  if (b.componentType == "Collider") {
    auto *c = ComponentOf<ColliderComponent>(object, b);
    Need(c != nullptr, "Colliderがありません。");
    if (b.field == "radius")
      return VisualScriptJson::Number(c->GetRadius());
    if (b.field == "height")
      return VisualScriptJson::Number(c->GetHeight());
  }
  error = "対応するコンポーネント設定がありません: " + b.componentType + " / " +
          b.field;
  throw std::runtime_error(error);
}

std::optional<J> ComponentInherited(GameObject &object, const B &b,
                                    bool &prefab) {
  prefab = false;
  Component *selected = nullptr;
  if (b.componentType == "CharacterMotor")
    selected = ComponentOf<CharacterMotorComponent>(object, b);
  else if (b.componentType == "PlayerCameraRig")
    selected = ComponentOf<PlayerCameraRig>(object, b);
  else if (b.componentType == "Collider")
    selected = ComponentOf<ColliderComponent>(object, b);
  if (!selected)
    return {};
  for (auto *owner = &object; owner; owner = owner->GetParent())
    if (auto *instance = owner->GetComponent<PrefabInstanceComponent>()) {
      if (instance->GetBaselineJson().empty())
        return {};
      auto baseline = Coauthor::Parse(instance->GetBaselineJson());
      const auto *component = PrefabOverrideService::Find(
          baseline, PrefabOverrideService::Path(
                        {"objects", object.GetPrefabObjectId(), "components",
                         selected->GetPrefabComponentId()}));
      if (!component)
        return {};
      J fields = *component;
      if (b.componentType != "Collider") {
        if(const auto* settings=component->Find("settings");settings&&settings->type==J::Type::Object)fields=*settings;
        else {const auto *json = component->Find("settingsJson");if (!json || json->type != J::Type::String)return {};fields = Coauthor::Parse(json->string);}
      }
      const auto *value = fields.Find(b.field);
      if (!value)
        return {};
      prefab = true;
      return *value;
    }
  J defaults;
  if (b.componentType == "CharacterMotor")
    defaults = Coauthor::Parse(CharacterMotorSettings{}.ToJson());
  else if (b.componentType == "PlayerCameraRig")
    defaults = Coauthor::Parse(PlayerCameraSettings{}.ToJson());
  else {
    ColliderComponent defaultsCollider(
        nullptr, -1,
        static_cast<ColliderComponent *>(selected)->GetColliderType());
    if (b.field == "radius")
      return VisualScriptJson::Number(defaultsCollider.GetRadius());
    if (b.field == "height")
      return VisualScriptJson::Number(defaultsCollider.GetHeight());
    return {};
  }
  if (const auto *value = defaults.Find(b.field))
    return *value;
  return {};
}
bool Set(GameObject &root, const B &b, const J &value, std::string &error,
         bool validateOnly = false) {
  try {
    auto *object = SettingBindingService::ResolveRole(root, b.role, error);
    Need(object != nullptr, error);
    T type = T::Float;
    if (b.type == "Asset") {
      Need(value.type == J::Type::String, "素材のGUIDを指定してください。");
      if (!value.string.empty())
        Need(root.GetScene()->GetAssetManager() &&
                 root.GetScene()->GetAssetManager()->FindAsset(value.string),
             "指定した素材が見つかりません。");
    } else if (b.type == "Color") {
      Need(value.type == J::Type::Array && value.array.size() == 3,
           "カラーにはRGBの3成分が必要です。");
      for (const auto &channel : value.array)
        Need(channel.type == J::Type::Number && std::isfinite(channel.number),
             "カラーの成分は有限値にしてください。");
    } else {
      Need(VisualScriptGraph::TryParseValueType(b.type, type) &&
               type != T::Execution,
           "設定の型が不正です。");
      VisualScriptParameterValue v;
      Need(VisualScriptParameters::ReadValue(type, value, v, error), error);
      if (type == T::GameObject && v.objectId)
        Need(root.GetScene()->FindGameObject(v.objectId) != nullptr,
             "指定した対象が見つかりません。");
    }
    if (b.kind == "variable") {
      auto *script = Script(*object, b);
      Need(script != nullptr, "スクリプトがありません。");
      auto *v = script->GetGraph().FindVariableById(b.field);
      Need(v && v->metadata.exposed && v->type == type,
           "公開変数が削除されたか型が変わっています。");
      VisualScriptParameterValue supplied;
      Need(VisualScriptParameters::ReadValue(type, value, supplied, error) &&
               VisualScriptParameters::ValidateValue(*v, supplied, error),
           error);
      if (!validateOnly)
        Need(script->SetInitialValue(v->id, supplied, error), error);
    } else if (b.kind == "behavior") {
      auto *script = Script(*object, b);
      Need(script != nullptr, "スクリプトがありません。");
      auto *node = Node(*script, b);
      Need(node && node->type == VisualScriptNodeType::RunBehavior,
           "目的別ノードがありません。");
      BehaviorDefinition d;
      Need(Behaviors::Resolve(script->GetGraph(), *node,
                              script->GetAssetManager(), d, error),
           error);
      const auto p =
          std::find_if(d.parameters.begin(), d.parameters.end(),
                       [&](const auto &p) { return p.id == b.field; });
      Need(p != d.parameters.end(), "公開設定が削除されています。");
      const std::string actual =
          p->kind == BehaviorParameter::Kind::Asset ? "Asset"
          : p->kind == BehaviorParameter::Kind::Color
              ? "Color"
              : VisualScriptGraph::GetValueTypeName(Behaviors::PinType(*p));
      Need(actual == b.type, "公開設定の型が変更されています。");
      auto stored = value;
      if (type == T::GameObject) {
        VisualScriptParameterValue reference;
        Need(VisualScriptParameters::ReadValue(type, value, reference, error),
             error);
        stored =
            VisualScriptJson::Number(static_cast<double>(reference.objectId));
      }
      Need(Behaviors::ValidateValue(*p, stored, error), error);
      if (!validateOnly) {
        Need(AssetCustomizationService::Begin(*script, error), error);
        node = Node(*script, b);
        node->behaviorOverrides[b.field] = stored;
      }
    } else if (b.kind == "component") {
      (void)ComponentValue(*object, b, error);
      if (b.componentType == "CharacterMotor") {
        auto *c = ComponentOf<CharacterMotorComponent>(*object, b);
        auto json = Coauthor::Parse(c->settings.ToJson());
        json.object[b.field] = value;
        CharacterMotorSettings checked;
        Need(CharacterMotorSettings::FromJson(Dump(json), checked, error),
             error);
        if (!validateOnly)
          c->settings = checked;
      } else if (b.componentType == "PlayerCameraRig") {
        auto *c = ComponentOf<PlayerCameraRig>(*object, b);
        auto json = Coauthor::Parse(c->settings.ToJson());
        json.object[b.field] = value;
        PlayerCameraSettings checked;
        Need(PlayerCameraSettings::FromJson(Dump(json), checked, error), error);
        if (!validateOnly)
          c->settings = checked;
      } else {
        Need(value.type == J::Type::Number && std::isfinite(value.number) &&
                 value.number > 0 && value.number <= 10000,
             "Colliderの値が範囲外です。");
        if (!validateOnly) {
          auto *c = ComponentOf<ColliderComponent>(*object, b);
          if (b.field == "radius")
            c->SetRadius(static_cast<float>(value.number));
          else
            c->SetHeight(static_cast<float>(value.number));
        }
      }
    } else
      throw std::runtime_error("設定先の種類が不正です。");
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
} // namespace
GameObject *SettingBindingService::ResolveRole(GameObject &root,
                                               const std::string &role,
                                               std::string &error) {
  if (role.empty() || role == "self")
    return &root;
  auto *guide = root.GetComponent<AssetGuideComponent>();
  if (!guide || !guide->roles.contains(role)) {
    error = "役割が未設定です: " + role;
    return nullptr;
  }
  GameObject *result = nullptr;
  int matches = 0;
  std::function<void(GameObject &)> visit = [&](GameObject &o) {
    if (o.GetPrefabObjectId() == guide->roles.at(role)) {
      result = &o;
      ++matches;
    }
    for (auto *c : o.GetChildren())
      visit(*c);
  };
  visit(root);
  if (matches != 1) {
    error = "役割の参照先が存在しないか重複しています: " + role;
    return nullptr;
  }
  error.clear();
  return result;
}
bool SettingBindingService::Get(GameObject &root, const B &b, Value &result,
                                std::string &error) {
  result = {};
  try {
    auto *object = ResolveRole(root, b.role, error);
    Need(object != nullptr, error);
    result.type = b.type;
    if (b.kind == "variable") {
      auto *script = Script(*object, b);
      Need(script != nullptr, "スクリプトがありません。");
      auto *variable = script->GetGraph().FindVariableById(b.field);
      Need(variable && variable->metadata.exposed &&
               b.type == VisualScriptGraph::GetValueTypeName(variable->type),
           "公開変数が削除されたか型が変わっています。");
      const auto values = script->ResolveInitialValues();
      Need(values.contains(variable->name), "有効な値がありません。");
      result.data =
          VisualScriptParameters::ValueJson(values.at(variable->name));
      const auto state = script->GetParameterState();
      result.overridden = state.overrides.contains(b.field);
      result.source = result.overridden ? "この個体の設定"
                      : state.prefabDefaults.contains(b.field)
                          ? "Prefabを継承"
                          : "グラフの初期値";
    } else if (b.kind == "behavior") {
      auto *script = Script(*object, b);
      Need(script != nullptr, "スクリプトがありません。");
      auto *node = Node(*script, b);
      Need(node != nullptr, "目的別ノードがありません。");
      BehaviorDefinition d;
      Need(Behaviors::Resolve(script->GetGraph(), *node,
                              script->GetAssetManager(), d, error),
           error);
      const auto p =
          std::find_if(d.parameters.begin(), d.parameters.end(),
                       [&](const auto &p) { return p.id == b.field; });
      Need(p != d.parameters.end(), "公開項目が削除されています。");
      const std::string type =
          p->kind == BehaviorParameter::Kind::Asset ? "Asset"
          : p->kind == BehaviorParameter::Kind::Color
              ? "Color"
              : VisualScriptGraph::GetValueTypeName(Behaviors::PinType(*p));
      Need(type == b.type, "公開項目の型が変更されています。");
      const auto value = node->behaviorOverrides.find(b.field);
      result.overridden = value != node->behaviorOverrides.end();
      result.data = result.overridden ? value->second : p->defaultValue;
      Need(Behaviors::ValidateValue(*p, result.data, error), error);
      if (p->kind == BehaviorParameter::Kind::GameObject)
        result.data = VisualScriptParameters::ValueJson(
            VisualScriptParameterValue::Object(
                static_cast<uint64_t>(result.data.number)));
      result.source = result.overridden ? "呼び出しの個別設定" : "処理の初期値";
    } else {
      result.data = ComponentValue(*object, b, error);
      result.source = "コンポーネントの保存設定";
      bool inheritedPrefab = false;
      if (auto inherited = ComponentInherited(*object, b, inheritedPrefab)) {
        result.overridden = Dump(result.data) != Dump(*inherited);
        result.source = result.overridden ? "この個体のコンポーネント設定"
                        : inheritedPrefab ? "Prefabを継承"
                                          : "コンポーネントの既定値";
      }
      T type;
      Need(VisualScriptGraph::TryParseValueType(b.type, type),
           "設定の型が不正です。");
      VisualScriptParameterValue checked;
      Need(VisualScriptParameters::ReadValue(type, result.data, checked, error),
           error);
    }
    error.clear();
    return true;
  } catch (const std::exception &e) {
    result.error = error = e.what();
    return false;
  }
}
bool SettingBindingService::Preview(
    GameObject &root,
    const std::vector<std::pair<Coauthor::GuideField, J>> &values, Plan &plan,
    std::string &error) {
  plan = {};
  if (!Editing(root, error))
    return false;
  if (values.empty() || values.size() > 128) {
    error = "変更する項目を選択してください。";
    return false;
  }
  std::set<std::string> seen;
  for (const auto &[field, value] : values) {
    Value before;
    if (!seen.insert(Dump(Coauthor::BindingJson(field.target))).second) {
      error = "同じ設定先が重複しています。";
      return false;
    }
    if (!Get(root, field.target, before, error) ||
        !Set(root, field.target, value, error, true))
      return false;
    if (field.hasRange && value.type == J::Type::Number &&
        (value.number < field.minimum || value.number > field.maximum)) {
      error = "ガイドの設定範囲を超えています。";
      return false;
    }
    plan.changes.push_back(
        {field.id, field.label, field.target, before.data, value});
  }
  plan.root = root.GetId();
  plan.scene = root.GetScene();
  plan.generation = root.GetScene()->GetEditGeneration();
  plan.identity = root.GetAuthoringId();
  plan.valid = true;
  error.clear();
  return true;
}
bool SettingBindingService::Apply(GameObject &root, const Plan &plan,
                                  std::string &error) {
  if (!Editing(root, error))
    return false;
  if (!plan.valid || plan.root != root.GetId() ||
      plan.scene != root.GetScene() ||
      plan.generation != root.GetScene()->GetEditGeneration() ||
      plan.identity != root.GetAuthoringId()) {
    error = "設定のプレビューがありません。";
    return false;
  }
  for (const auto &c : plan.changes) {
    Value value;
    if (!Get(root, c.target, value, error) ||
        Dump(value.data) != Dump(c.before)) {
      error = "確認後に設定が変更されています。再確認してください。";
      return false;
    }
  }
  std::map<VisualScriptComponent *, VisualScriptComponent::AuthoringState>
      scripts;
  for (const auto &c : plan.changes) {
    auto *object = ResolveRole(root, c.target.role, error);
    if (object)
      if (auto *script = object->GetComponent<VisualScriptComponent>())
        scripts.try_emplace(script, script->CaptureAuthoringState());
  }
  size_t applied = 0;
  for (const auto &c : plan.changes) {
    if (!Set(root, c.target, c.after, error)) {
      std::string ignored;
      while (applied) {
        --applied;
        Set(root, plan.changes[applied].target, plan.changes[applied].before,
            ignored);
      }
      for (auto &[script, state] : scripts)
        script->RestoreAuthoringState(state);
      return false;
    }
    ++applied;
  }
  error.clear();
  return true;
}
bool SettingBindingService::Reset(GameObject &root, const B &b,
                                  std::string &error) {
  if (!Editing(root, error))
    return false;
  auto *object = ResolveRole(root, b.role, error);
  if (!object)
    return false;
  if (b.kind == "variable") {
    auto *script = Script(*object, b);
    return script && script->ResetInitialValue(b.field, error);
  }
  if (b.kind == "behavior") {
    auto *script = Script(*object, b);
    if (!script || !AssetCustomizationService::Begin(*script, error))
      return false;
    if (auto *node = Node(*script, b)) {
      node->behaviorOverrides.erase(b.field);
      error.clear();
      return true;
    }
  }
  if (b.kind == "component") {
    bool prefab = false;
    try {
      if (auto inherited = ComponentInherited(*object, b, prefab))
        return Set(root, b, *inherited, error);
    } catch (const std::exception &e) {
      error = e.what();
      return false;
    }
  }
  error = "この設定はInspectorの既定値またはおすすめ値を使用してください。";
  return false;
}
bool SettingBindingService::HasRequirement(GameObject &root,
                                           const Coauthor::Requirement &r,
                                           std::string &error) {
  auto *object = ResolveRole(root, r.role, error);
  if (!object)
    return false;
  const bool found =
      r.component == "Visual"
          ? (object->GetComponent<ModelRendererComponent>() ||
             object->GetComponent<SpriteRendererComponent>() ||
             object->GetComponent<PrimitiveRendererComponent>())
      : r.component == "Collider"
          ? object->GetComponent<ColliderComponent>() != nullptr
      : r.component == "Rigidbody"
          ? object->GetComponent<RigidbodyComponent>() != nullptr
      : r.component == "CharacterMotor"
          ? (object->GetComponent<CharacterMotorComponent>() &&
             object->GetComponent<RigidbodyComponent>() &&
             object->GetComponent<ColliderComponent>())
      : r.component == "PlayerCameraRig"
          ? object->GetComponent<PlayerCameraRig>() != nullptr
      : r.component == "VisualScript"
          ? object->GetComponent<VisualScriptComponent>() != nullptr
          : false;
  if (!found)
    error = "不足: " + r.component;
  else
    error.clear();
  return found;
}
bool SettingBindingService::AddRequirements(
    GameObject &root, const std::vector<Coauthor::Requirement> &requirements,
    std::string &error) {
  if (!Editing(root, error))
    return false;
  for (const auto &r : requirements) {
    if (!ResolveRole(root, r.role, error))
      return false;
    if (r.component != "Visual" && r.component != "Collider" &&
        r.component != "Rigidbody" && r.component != "CharacterMotor" &&
        r.component != "PlayerCameraRig" && r.component != "VisualScript") {
      error = "追加に対応しないコンポーネントです: " + r.component;
      return false;
    }
  }
  std::vector<std::pair<GameObject *, Component *>> added;
  try {
    for (const auto &r : requirements) {
      auto *o = ResolveRole(root, r.role, error);
      std::string ignored;
      if (HasRequirement(root, r, ignored) && r.component != "CharacterMotor")
        continue;
      const auto collider = [&] {
        if (!o->GetComponent<ColliderComponent>())
          added.push_back(
              {o, o->AddComponent<ColliderComponent>(
                      nullptr, -1, ColliderComponent::ColliderType::Capsule)});
      };
      const auto body = [&] {
        if (!o->GetComponent<RigidbodyComponent>())
          added.push_back({o, o->AddComponent<RigidbodyComponent>()});
      };
      if (r.component == "Collider")
        collider();
      else if (r.component == "Rigidbody")
        body();
      else if (r.component == "CharacterMotor") {
        collider();
        body();
        if (!o->GetComponent<CharacterMotorComponent>())
          added.push_back({o, o->AddComponent<CharacterMotorComponent>()});
      } else if (r.component == "PlayerCameraRig")
        added.push_back({o, o->AddComponent<PlayerCameraRig>()});
      else if (r.component == "VisualScript") {
        auto *s = o->AddComponent<VisualScriptComponent>();
        s->GetGraph().Clear();
        added.push_back({o, s});
      } else {
        auto *assets = root.GetScene()->GetAssetManager();
        auto *graphics = assets ? assets->GetGraphics() : nullptr;
        added.push_back(
            {o, o->AddComponent<PrimitiveRendererComponent>(
                    graphics ? graphics->GetPrimitiveDrawer() : nullptr,
                    PrimitiveRendererComponent::PrimitiveType::Sphere, -1)});
      }
    }
    error.clear();
    return true;
  } catch (const std::exception &e) {
    for (auto i = added.rbegin(); i != added.rend(); ++i)
      i->first->RemoveComponent(i->second);
    error = e.what();
    return false;
  }
}

bool SettingBindingService::Describe(GameObject &root, Coauthor::Guide &guide,
                                     std::map<std::string, std::string> &roles,
                                     std::string &error) {
  guide = {};
  guide.name = root.GetName() + " の設定";
  guide.description = "上から必要な設定を埋めて、独立テストで確認してください。"
                      "共有元は変更しません。";
  roles.clear();
  std::function<void(GameObject &)> visit = [&](GameObject &o) {
    std::string role = "self";
    if (&o != &root) {
      if (o.GetPrefabObjectId().empty())
        o.SetPrefabObjectId(VisualScriptParameters::NewId());
      role = o.GetPrefabObjectId();
      roles[role] = role;
    }
    const auto add = [&](Coauthor::GuideField f, Component &component) {
      f.id = VisualScriptParameters::NewId();
      f.target.role = role;
      f.target.componentId = component.GetPrefabComponentId();
      guide.fields.push_back(f);
    };
    if (auto *script = o.GetComponent<VisualScriptComponent>()) {
      for (const auto &v : script->GetGraph().GetVariables())
        if (v.metadata.exposed) {
          Coauthor::GuideField f;
          f.label =
              v.metadata.displayName.empty() ? v.name : v.metadata.displayName;
          f.description = v.metadata.description;
          f.category = v.metadata.category;
          f.hasRange = v.metadata.hasRange;
          f.minimum = v.metadata.minimum;
          f.maximum = v.metadata.maximum;
          f.step = v.metadata.step;
          f.required = v.type == T::GameObject;
          f.target.kind = "variable";
          f.target.field = v.id;
          f.target.type = VisualScriptGraph::GetValueTypeName(v.type);
          add(f, *script);
        }
      for (const auto &n : script->GetGraph().GetNodes())
        if (n.type == VisualScriptNodeType::RunBehavior) {
          BehaviorDefinition d;
          std::string ignored;
          if (Behaviors::Resolve(script->GetGraph(), n,
                                 script->GetAssetManager(), d, ignored))
            for (const auto &p : d.parameters) {
              Coauthor::GuideField f;
              f.label = p.name;
              f.category = n.name;
              f.description = p.description;
              f.target.kind = "behavior";
              f.target.node = n.authoringId;
              f.target.field = p.id;
              f.target.type = p.kind == BehaviorParameter::Kind::Asset ? "Asset"
                              : p.kind == BehaviorParameter::Kind::Color
                                  ? "Color"
                                  : VisualScriptGraph::GetValueTypeName(
                                        Behaviors::PinType(p));
              add(f, *script);
            }
        }
    }
    if (auto *motor = o.GetComponent<CharacterMotorComponent>())
      for (const auto &m : CharacterMotorSettings::Floats()) {
        Coauthor::GuideField f;
        f.label = m.label;
        f.description = m.description;
        f.category = m.category;
        f.hasRange = true;
        f.minimum = m.minimum;
        f.maximum = m.maximum;
        f.step = m.step;
        f.target.kind = "component";
        f.target.componentType = "CharacterMotor";
        f.target.field = m.id;
        f.target.type = "Float";
        add(f, *motor);
      }
    if (auto *rig = o.GetComponent<PlayerCameraRig>())
      for (const auto &m : PlayerCameraSettings::Floats()) {
        Coauthor::GuideField f;
        f.label = m.label;
        f.description = m.description;
        f.category = m.category;
        f.hasRange = true;
        f.minimum = m.minimum;
        f.maximum = m.maximum;
        f.step = m.step;
        f.target.kind = "component";
        f.target.componentType = "PlayerCameraRig";
        f.target.field = m.id;
        f.target.type = "Float";
        add(f, *rig);
      }
    for (auto *child : o.GetChildren())
      visit(*child);
  };
  visit(root);
  if (guide.fields.size() > 128) {
    error = "公開設定が128件を超えています。ガイドを分けてください。";
    return false;
  }
  error.clear();
  return true;
}
