#include "AssetCustomizationService.h"
#include "AssetGuideComponent.h"
#include "AssetCatalog.h"
#include "AssetManager.h"
#include "BehaviorModel.h"
#include "GameObject.h"
#include "PrefabInstanceComponent.h"
#include "PrefabManager.h"
#include "PrefabOverrideService.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "VisualScriptParameters.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
using namespace VisualScriptJson;
using J = JsonValue;
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
namespace {
void Require(bool ok, const std::string &error) {
    if (!ok)
        throw std::runtime_error(error);
}
J Parse(const std::string &text) {
    J value;
    std::string error;
    Require(JsonParser(text).Parse(value, error), error);
    return value;
}
void Walk(GameObject &root, const std::function<void(GameObject &)> &visit) {
    visit(root);
    for (auto *child : root.GetChildren())
        Walk(*child, visit);
}
bool Editable(GameObject *owner, std::string &error) {
    if (!owner || !owner->GetScene() || owner->GetScene()->IsRuntimeUpdateEnabled() ||
        owner->GetScene()->HasPendingDebugFrame()) {
        error = "再生・デバッグ停止中は改造と保存を行えません。";
        return false;
    }
    return true;
}
std::string Stamp(GameObject &root, SceneSerializer &serializer) {
    std::string text, error;
    Require(serializer.SerializeHierarchyToString(*root.GetScene(), root, text, error), error);
    Walk(root, [&](GameObject &object) {
        if (auto *script = object.GetComponent<VisualScriptComponent>())
            text += script->GetGraph().ToJson() + script->ParameterRevision() +
                    script->CustomizationJson();
    });
    return VisualScriptAuthoring::TextRevision(text);
}
std::string UniqueName(const VisualScriptGraph &graph, std::string name) {
    const auto base = name;
    int index = 2;
    while (graph.FindVariable(name))
        name = base + " " + std::to_string(index++);
    return name;
}
struct Capture {
    int node, pin;
    std::string field, name;
    uint64_t object;
    bool camera = false;
};
std::vector<Capture> Captures(const VisualScriptGraph &graph) {
    std::vector<Capture> result;
    for (const auto &node : graph.GetNodes()) {
        if (node.type == N::RunBehavior)
            for (size_t i = 0; i < node.functionInputs.size(); ++i) {
                const auto &port = node.functionInputs[i];
                if (port.type == T::GameObject)
                    if (auto value = node.behaviorOverrides.find(port.id);
                        value != node.behaviorOverrides.end() &&
                        value->second.type == J::Type::Number && value->second.number > 0 &&
                        !graph.FindInputLink(node.id, static_cast<int>(i) + 2))
                        result.push_back({node.id, static_cast<int>(i) + 2, port.id,
                                          node.name + " / " + port.name,
                                          static_cast<uint64_t>(value->second.number)});
            }
        if (node.effectOptions.camera && !graph.FindInputLink(node.id, 1)) {
            const auto pins = VisualScriptGraph::GetInputPins(node);
            if (pins.size() > 1 && pins[1].type == T::GameObject)
                result.push_back({node.id, 1, "camera", node.name + " / カメラ",
                                  node.effectOptions.camera, true});
        }
    }
    return result;
}
void ConnectCapture(VisualScriptGraph &graph, const Capture &capture, const std::string &name,
                    bool self) {
    auto *target = graph.FindNode(capture.node);
    const float x = target->x - 300, y = target->y;
    if (capture.camera)
        target->effectOptions.camera = 0;
    else
        target->behaviorOverrides.erase(capture.field);
    const int id = graph.AddNode(self ? N::Self : N::GetGameObjectVariable, x, y).id;
    if (!self)
        graph.FindNode(id)->stringValue = name;
    std::string error;
    Require(graph.Connect(id, 0, capture.node, capture.pin, &error), error);
}
void Portable(VisualScriptComponent::AuthoringState &state, uint64_t owner) {
    auto &document = state.graph;
    // Lift scene-specific references through local behavior inputs until they reach the component.
    for (int pass = 0; pass < 128; ++pass) {
        bool changed = false;
        std::vector<std::string> definitions;
        for (const auto &d : document.GetBehaviors())
            definitions.push_back(d.id);
        for (const auto &id : definitions) {
            auto *definition = document.FindBehavior(id);
            const auto captures = Captures(definition->graph);
            for (const auto &capture : captures) {
                const auto *node = definition->graph.FindNode(capture.node);
                const std::string field =
                    VisualScriptParameters::LegacyId(id, node->authoringId + ":" + capture.field);
                BehaviorParameter parameter;
                parameter.id = field;
                parameter.name = UniqueName(definition->graph, "参照: " + capture.name);
                parameter.kind = BehaviorParameter::Kind::GameObject;
                parameter.defaultValue = Number(0);
                parameter.description = "配置先で指定する対象";
                definition->parameters.push_back(parameter);
                Require(definition->parameters.size() <= 16,
                        "内部参照の公開項目が16個を超えます。処理を分けてください。");
                Behaviors::Synchronize(*definition);
                ConnectCapture(definition->graph, capture, parameter.name, false);
                const auto propagate = [&](VisualScriptGraph &graph) {
                    for (auto &call : graph.GetNodes())
                        if (call.type == N::RunBehavior && call.behaviorAsset.empty() &&
                            call.behaviorId == id)
                            call.behaviorOverrides[field] =
                                Number(static_cast<double>(capture.object));
                };
                propagate(document);
                for (auto &d : document.GetBehaviors())
                    propagate(d.graph);
                document.RefreshBehaviorSignatures();
                changed = true;
            }
        }
        if (!changed)
            break;
        Require(pass < 127, "オブジェクト参照の依存関係を解決できません。");
    }
    for (const auto &[name, id] : state.objectReferences)
        if (id) {
            auto *variable = document.FindVariable(name);
            if (!variable) {
                document.AddVariable(T::GameObject);
                variable = &document.GetVariables().back();
                variable->name = name;
            }
            if (variable->type == T::GameObject) {
                variable->metadata.exposed = true;
                variable->metadata.category = "配置時の参照";
                state.parameters.overrides[variable->id] = VisualScriptParameterValue::Object(id);
            }
        }
    for (const auto &capture : Captures(document)) {
        if (capture.object == owner) {
            ConnectCapture(document, capture, {}, true);
            continue;
        }
        const auto name = UniqueName(document, "参照: " + capture.name);
        auto &variable = document.AddVariable(T::GameObject);
        variable.name = name;
        variable.metadata.exposed = true;
        variable.metadata.displayName = name;
        variable.metadata.description = "配置先の対象を指定します。";
        variable.metadata.category = "配置時の参照";
        state.parameters.overrides[variable.id] =
            VisualScriptParameterValue::Object(capture.object);
        state.objectReferences[name] = capture.object;
        ConnectCapture(document, capture, name, false);
    }
}
void ValidateAssets(const J &value, AssetManager &assets, const std::set<std::string> &pending) {
    if (value.type == J::Type::Array) {
        for (const auto &child : value.array)
            ValidateAssets(child, assets, pending);
        return;
    }
    if (value.type != J::Type::Object)
        return;
    for (const auto &[key, child] : value.object) {
        if ((key == "modelGuid" || key == "textureGuid" || key == "fontGuid" ||
             key == "fallbackTextureGuid" || key == "scriptGuid") &&
            child.type == J::Type::String && !child.string.empty())
            Require(pending.contains(child.string) || assets.FindAsset(child.string),
                    "素材の参照先がありません: " + key + " / " + child.string);
        ValidateAssets(child, assets, pending);
    }
}
} // namespace
bool AssetCustomizationService::Begin(VisualScriptComponent &script, std::string &error) {
    try {
        Require(Editable(script.GetOwner(), error), error);
        if (!script.CustomizationJson().empty())
            return true;
        auto state = script.CaptureAuthoringState();
        const auto issues = VisualScriptAuthoring::Validate(state.graph);
        Require(issues.empty(), issues.empty() ? "" : issues.front());
        std::string prefab;
        for (auto *object = script.GetOwner(); object; object = object->GetParent())
            if (auto *instance = object->GetComponent<PrefabInstanceComponent>()) {
                prefab = instance->GetPrefabGuid();
                break;
            }
        auto origin = Object();
        origin.object = {{"version", Number(1)},
                         {"guid", String(state.guid)},
                         {"path", String(state.path)},
                         {"prefab", String(prefab)},
                         {"graph", String(state.graph.ToJson())}};
        state.customizationJson = Dump(origin);
        state.path.clear();
        state.guid.clear();
        state.baselineKnown = state.baselineExists = false;
        state.baselineFileText.clear();
        Require(script.RestoreAuthoringState(state), script.GetLastError());
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
std::string AssetCustomizationService::Origin(const VisualScriptComponent &script) {
    try {
        const auto data = Parse(script.CustomizationJson());
        if (const auto *guid = data.Find("guid"); guid && script.GetAssetManager()) {
            const auto source = script.GetAssetManager()->GetAssetPath(guid->string);
            if (!source.empty())
                return source;
        }
        const auto *path = data.Find("path");
        if (path && !path->string.empty())
            return path->string;
        if (const auto *prefab = data.Find("prefab"); prefab && script.GetAssetManager()) {
            const auto source = script.GetAssetManager()->GetAssetPath(prefab->string);
            if (!source.empty())
                return source;
        }
        return "配置時の埋め込みスクリプト";
    } catch (...) {
        return {};
    }
}
std::vector<VisualScriptAuthoring::Change>
AssetCustomizationService::Differences(const VisualScriptComponent &script) {
    try {
        VisualScriptGraph before;
        std::string error;
        Require(
            before.LoadFromJson(Parse(script.CustomizationJson()).object.at("graph").string, error),
            error);
        return VisualScriptAuthoring::Diff(before, script.GetGraph());
    } catch (...) {
        return {};
    }
}
bool AssetCustomizationService::Reset(VisualScriptComponent &script, std::string &error) {
    try {
        Require(Editable(script.GetOwner(), error), error);
        VisualScriptGraph graph;
        Require(
            graph.LoadFromJson(Parse(script.CustomizationJson()).object.at("graph").string, error),
            error);
        script.GetGraph() = std::move(graph);
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
bool AssetCustomizationService::Preview(GameObject &root, AssetManager &assets,
                                        SceneSerializer &serializer, const Options &options,
                                        Plan &plan, std::string &error) {
    plan = {};
    try {
        Require(Editable(&root, error), error);
        Require(!options.name.empty() && options.name.size() <= 80 &&
                    options.name.find_first_of("<>:\"/\\|?*") == std::string::npos &&
                    options.name.back() != '.' && options.name.back() != ' ',
                "名前に使用できない文字があります。");
        Require(AssetPaths::Inside(assets.GetAssetRootDirectory(), options.folder),
                "保存先はResources内にしてください。");
        if (options.hierarchy && options.switchInstance)
            for (auto *parent = root.GetParent(); parent; parent = parent->GetParent())
                Require(!parent->GetComponent<PrefabInstanceComponent>(),
                        "上位Prefabの内側では、上位のルートを選ぶか、保存後の切り替えを外してくださ"
                        "い。");
        plan.root = root.GetId();
        plan.options = options;
        plan.revision = Stamp(root, serializer);
        std::string hierarchy;
        Require(serializer.SerializeHierarchyToString(*root.GetScene(), root, hierarchy, error),
                error);
        auto json = Parse(hierarchy);
        std::set<uint64_t> ids;
        Walk(root, [&](GameObject &o) { ids.insert(o.GetId()); });
        const auto destination =
            AssetPaths::From(options.folder) /
            (options.hierarchy ? AssetPaths::From(options.name) : std::filesystem::path{});
        std::vector<std::pair<std::string, std::string>> files;
        std::map<std::string, std::string> guids;
        for (auto &object : json.object.at("gameObjects").array) {
            const auto objectId = static_cast<uint64_t>(object.object.at("id").number);
            auto *original = root.GetScene()->FindGameObject(objectId);
            object.object["prefabObjectId"] =
                String(plan.objectIds[objectId] = root.GetComponent<AssetGuideComponent>() && !original->GetPrefabObjectId().empty() ? original->GetPrefabObjectId() : VisualScriptParameters::NewId());
            auto &components = object.object.at("components").array;
            std::erase_if(components, [](const J &c) {
                return c.object.at("type").string == "PrefabInstance";
            });
            for (auto &component : components) {
                const auto type = component.object.at("type").string;
                const auto* oldComponent=component.Find("prefabComponentId");
                Require(oldComponent&&oldComponent->type==J::Type::String&&!oldComponent->string.empty(),"コンポーネントの固定IDがありません。");
                const auto componentIdentity=oldComponent->string;
                component.object["prefabComponentId"] = String(plan.componentIds[{objectId,componentIdentity}] = root.GetComponent<AssetGuideComponent>()?componentIdentity:VisualScriptParameters::NewId());
                if (type != "VisualScript" ||
                    (!options.hierarchy &&
                     objectId != (options.scriptObject ? options.scriptObject : root.GetId())))
                    continue;
                auto *script = original->GetComponent<VisualScriptComponent>();
                auto state = script->CaptureAuthoringState();
                const auto issues = VisualScriptAuthoring::Validate(state.graph);
                Require(issues.empty(), issues.empty() ? "" : issues.front());
                if (!state.path.empty())
                    plan.sources[state.path] = AssetFileOperations::FileRevision(state.path);
                std::set<std::string> visitedAssets;
                std::function<void(const VisualScriptGraph &)> dependencies =
                    [&](const VisualScriptGraph &graph) {
                        for (const auto &node : graph.GetNodes())
                            if (!node.behaviorAsset.empty() &&
                                visitedAssets.insert(node.behaviorAsset + ":" + node.behaviorId)
                                    .second) {
                                Require(visitedAssets.size() <= 128,
                                        "処理アセットの依存数が上限です。");
                                BehaviorDefinition d;
                                Require(Behaviors::Resolve(state.graph, node, &assets, d, error),
                                        error);
                                const auto path = assets.GetAssetPath(node.behaviorAsset);
                                plan.sources[path] = AssetFileOperations::FileRevision(path);
                                dependencies(d.graph);
                            }
                        for (const auto &d : graph.GetBehaviors())
                            dependencies(d.graph);
                        for (const auto &f : graph.GetFunctions())
                            dependencies(f.graph);
                    };
                dependencies(state.graph);
                Portable(state, objectId);
                const auto portableIssues = VisualScriptAuthoring::Validate(state.graph);
                Require(portableIssues.empty(),
                        portableIssues.empty() ? "" : portableIssues.front());
                const auto path = AssetPaths::Text(
                    destination /
                    AssetPaths::From(
                        options.hierarchy
                            ? (objectId == root.GetId()
                                   ? options.name + ".vscript"
                                   : "Behavior_" + std::to_string(objectId) + ".vscript")
                            : options.name + ".vscript"));
                const auto guid = VisualScriptParameters::NewId();
                guids[path] = guid;
                files.push_back({path, state.graph.ToJson()});
                plan.scripts.push_back({objectId, path, guid, state});
                auto exported = state.parameters;
                for (const auto &[key, value] : exported.overrides)
                    exported.prefabDefaults[key] = value;
                exported.overrides = exported.prefabDefaults;
                exported.prefabDefaults.clear();
                exported.prefabGuid.clear();
                exported.bindingId.clear();
                for (auto &[key, value] : exported.overrides)
                    if (value.type == T::GameObject && value.objectId &&
                        !ids.contains(value.objectId)) {
                        plan.warnings.push_back(original->GetName() +
                                                ": 配置先で参照を指定してください（" + key +
                                                "）。");
                        value.objectId = 0;
                    }
                auto refs = Array();
                for (const auto &[name, id] : state.objectReferences) {
                    if (!id || !ids.contains(id)) {
                        if (id)
                            plan.warnings.push_back(original->GetName() + " / " + name +
                                                    ": 配置後に対象を指定してください。");
                        continue;
                    }
                    auto ref = Object();
                    ref.object = {{"name", String(name)},
                                  {"id", Number(static_cast<double>(ids.contains(id) ? id : 0))}};
                    refs.array.push_back(ref);
                    if (id && !ids.contains(id))
                        plan.warnings.push_back(original->GetName() + " / " + name +
                                                ": 配置後に対象を指定してください。");
                }
                component.object.erase("graphJson");
                component.object["customizationJson"] = String("");
                component.object["scriptGuid"] = String(guid);
                component.object["scriptPath"] = String(path);
                component.object["parametersJson"] =
                    String(VisualScriptParameters::Serialize(exported));
                component.object["objectReferences"] = refs;
            }
        }
        Require(!plan.scripts.empty(),
                "保存するVisual Scriptを持つオブジェクトを選択してください。");
        if (options.hierarchy) {
            plan.prefabGuid = VisualScriptParameters::NewId();
            J model;
            Require(PrefabOverrideService::Normalize(Dump(json), plan.prefabGuid, model, error),
                    error);
            std::map<std::string, uint64_t> map;
            for (const auto &[id, stable] : plan.objectIds)
                map[stable] = id;
            std::function<void(const J &, const std::string &)> external =
                [&](const J &value, const std::string &path) {
                    if (value.type == J::Type::Object) {
                        if (const auto *ref = value.Find("$ref");
                            ref && ref->string.starts_with("external:"))
                            plan.warnings.push_back("配置先の参照を指定してください: " + path);
                        for (const auto &[name, child] : value.object)
                            external(child, path + " / " + name);
                    } else if (value.type == J::Type::Array)
                        for (const auto &child : value.array)
                            external(child, path);
                };
            external(model, options.name);
            Require(PrefabOverrideService::ToScene(model, map, hierarchy, error, true), error);
            const auto path =
                AssetPaths::Text(destination / AssetPaths::From(options.name + ".prefab"));
            guids[path] = plan.prefabGuid;
            files.push_back({path, hierarchy});
        }
        std::set<std::string> pending;
        for (const auto &[path, guid] : guids) {
            (void)path;
            pending.insert(guid);
        }
        if (options.hierarchy)
            ValidateAssets(Parse(hierarchy), assets, pending);
        Require(AssetFileOperations::PlanCreate(assets, files, plan.files, error, guids), error);
        plan.files.label = "改造版をアセットとして保存";
        plan.valid = true;
        error.clear();
        return true;
    } catch (const std::exception &e) {
        plan = {};
        error = e.what();
        return false;
    }
}
bool AssetCustomizationService::Commit(GameObject &root, AssetManager &assets,
                                       SceneSerializer &serializer, PrefabManager *prefabs,
                                       Plan &plan, std::string &error) {
    try {
        Require(Editable(&root, error), error);
        Require(plan.valid && plan.root == root.GetId() && Stamp(root, serializer) == plan.revision,
                "プレビュー後に編集内容が変わりました。もう一度確認してください。");
        if (plan.options.hierarchy && plan.options.switchInstance)
            Require(prefabs != nullptr, "PrefabManagerがありません。");
        for (const auto &[path, revision] : plan.sources)
            Require(AssetFileOperations::FileRevision(path) == revision,
                    "プレビュー後に共有元が変更されました: " + path);
        for (const auto &change : plan.scripts) {
            auto *object = root.GetScene()->FindGameObject(change.object);
            Require(object && object->GetComponent<VisualScriptComponent>(),
                    "切り替え対象のスクリプトが見つかりません。");
            VisualScriptComponent checked;
            auto state = change.state;
            state.path.clear();
            state.guid.clear();
            Require(checked.RestoreAuthoringState(state), checked.GetLastError());
        }
        Require(AssetFileOperations::Apply(plan.files, assets, error), error);
        if (plan.options.switchInstance) {
            std::vector<std::pair<VisualScriptComponent *, VisualScriptComponent::AuthoringState>>
                originals;
            for (const auto &script : plan.scripts) {
                auto *object = root.GetScene()->FindGameObject(script.object);
                auto *component = object ? object->GetComponent<VisualScriptComponent>() : nullptr;
                if (!component) {
                    error = "保存先へ切り替える対象がありません。";
                    std::string ignored;
                    AssetFileOperations::Undo(plan.files, assets, ignored);
                    return false;
                }
                originals.push_back({component, component->CaptureAuthoringState()});
                auto state = script.state;
                state.path = script.path;
                state.guid = script.guid;
                state.customizationJson.clear();
                state.savedGraphJson = state.graph.ToJson();
                state.baselineFileText = state.savedGraphJson;
                state.baselineKnown = state.baselineExists = true;
                if (!component->RestoreAuthoringState(state)) {
                    error = component->GetLastError();
                    for (auto &[c, before] : originals)
                        c->RestoreAuthoringState(before);
                    std::string ignored;
                    AssetFileOperations::Undo(plan.files, assets, ignored);
                    return false;
                }
            }
            if (plan.options.hierarchy) {
                Walk(root, [&](GameObject &object) {
                    object.SetPrefabObjectId(plan.objectIds.at(object.GetId()));
                    // The serializer's component order is preserved; bind by the serialized type
                    // below.
                });
                std::string raw;
                Require(serializer.SerializeHierarchyToString(*root.GetScene(), root, raw, error),
                        error);
                const auto hierarchy = Parse(raw);
                for (const auto &o : hierarchy.object.at("gameObjects").array) {
                    auto *object = root.GetScene()->FindGameObject(
                        static_cast<uint64_t>(o.object.at("id").number));
                    for (const auto &c : o.object.at("components").array) {
                        const auto old = c.Find("prefabComponentId");
                        const auto found =
                            plan.componentIds.find({object->GetId(), old?old->string:std::string{}});
                        if (!old || found == plan.componentIds.end())
                            continue;
                        for (const auto &component : object->GetComponents())
                            if (component->GetPrefabComponentId() == old->string)
                                component->SetPrefabComponentId(found->second);
                    }
                }
                Walk(root, [&](GameObject &object) {
                    if (&object != &root)
                        if (auto *nested = object.GetComponent<PrefabInstanceComponent>())
                            object.RemoveComponent(nested);
                });
                prefabs->AttachSavedPrefab(root, plan.prefabGuid);
                Walk(root, [&](GameObject &object) {
                    if (auto *script = object.GetComponent<VisualScriptComponent>())
                        script->PromotePrefabParameters(plan.prefabGuid,
                                                        object.GetPrefabObjectId());
                });
            }
        }
        plan.valid = false;
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
bool AssetCustomizationService::Publish(VisualScriptGraph &document, const std::string &graphId,
                                        int nodeId, const std::string &field,
                                        const std::string &displayName, std::string &error,
                                        const VisualScriptVariableMetadata &metadata) {
    try {
        auto candidate = document;
        auto *graph = candidate.FindGraph(graphId);
        auto *node = graph ? graph->FindNode(nodeId) : nullptr;
        Require(node != nullptr, "対象ノードがありません。");
        const auto parameters = VisualScriptAuthoring::GetParameters(node->type);
        const auto parameter =
            std::find_if(parameters.begin(), parameters.end(),
                         [&](const auto &p) { return p.id == field && p.valueType == "float"; });
        Require(parameter != parameters.end(), "数値の設定項目を選択してください。");
        const auto value = VisualScriptAuthoring::GetParameter(*node, *parameter);
        Require(value.type == J::Type::Number, "数値の設定項目ではありません。");
        if (auto *definition = candidate.FindBehavior(graphId)) {
            Require(definition->parameters.size() < 16, "公開設定は16個までです。");
            BehaviorParameter p;
            p.id = VisualScriptParameters::NewId();
            p.name = displayName.empty() ? parameter->displayName : displayName;
            p.description = metadata.description;
            p.category = metadata.category;
            p.minimum = metadata.minimum;
            p.maximum = metadata.maximum;
            p.step = metadata.step;
            p.hasRange = metadata.hasRange;
            p.kind = BehaviorParameter::Kind::Float;
            p.defaultValue = value;
            p.bindings = {{nodeId, field}};
            definition->parameters.push_back(p);
            Behaviors::Synchronize(*definition);
            candidate.RefreshBehaviorSignatures();
        } else {
            const auto pins = VisualScriptGraph::GetInputPins(*node);
            int pin = -1;
            for (size_t i = 0; i < pins.size(); ++i)
                if (pins[i].type == T::Float &&
                    (pins[i].name == parameter->displayName || pins[i].name == field)) {
                    pin = static_cast<int>(i);
                    break;
                }
            Require(pin >= 0 && !graph->FindInputLink(nodeId, pin),
                    "この項目は直接入力ピンへ対応していません。目的別処理の公開設定を使用してくださ"
                    "い。");
            auto &variable = graph->AddVariable(T::Float);
            variable.name =
                UniqueName(*graph, displayName.empty() ? parameter->displayName : displayName);
            variable.floatValue = static_cast<float>(value.number);
            variable.metadata = metadata;
            variable.metadata.exposed = true;
            variable.metadata.displayName = variable.name;
            const auto name = variable.name;
            const int get = graph->AddNode(N::GetFloatVariable, node->x - 300, node->y).id;
            graph->FindNode(get)->stringValue = name;
            Require(graph->Connect(get, 0, nodeId, pin, &error), error);
        }
        const auto issues = VisualScriptAuthoring::Validate(candidate);
        Require(issues.empty(), issues.empty() ? "" : issues.front());
        document = std::move(candidate);
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
