#include "BehaviorModel.h"
#include "AssetManager.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptParameters.h"
#include <algorithm>
#include <cmath>
#include <set>
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using K = BehaviorParameter::Kind;
using J = VisualScriptJson::JsonValue;
using namespace VisualScriptJson;
namespace {
const J &Need(const J &j, const char *key) {
    const auto *v = j.Find(key);
    if (!v)
        throw std::runtime_error(std::string("Missing behavior field: ") + key);
    return *v;
}
std::string Text(const J &j) {
    if (j.type != J::Type::String || j.string.size() > 8192)
        throw std::runtime_error("Invalid behavior text.");
    return j.string;
}
double Num(const J &j) {
    if (j.type != J::Type::Number || !std::isfinite(j.number))
        throw std::runtime_error("Expected finite behavior number.");
    return j.number;
}
void Keys(const J &j, std::initializer_list<const char *> keys) {
    if (j.type != J::Type::Object)
        throw std::runtime_error("Expected behavior object.");
    for (const auto &[k, v] : j.object) {
        (void)v;
        if (std::none_of(keys.begin(), keys.end(), [&](auto key) { return k == key; }))
            throw std::runtime_error("Unknown behavior field: " + k);
    }
}
J Parameter(const BehaviorParameter &p) {
    auto j = Object();
    auto links = Array();
    for (const auto &b : p.bindings) {
        auto l = Object();
        l.object = {{"node", Number(b.node)}, {"field", String(b.field)}};
        links.array.push_back(l);
    }
    j.object = {{"id", String(p.id)},
                {"name", String(p.name)},
                {"description", String(p.description)},
                {"category", String(p.category)},
                {"unit", String(p.unit)},
                {"visibleWhen", String(p.visibleWhen)},
                {"visibleValue", Boolean(p.visibleValue)},
                {"kind", Number(static_cast<int>(p.kind))},
                {"default", p.defaultValue},
                {"minimum", Number(p.minimum)},
                {"maximum", Number(p.maximum)},
                {"step", Number(p.step)},
                {"hasRange", Boolean(p.hasRange)},
                {"role", String(p.role)},
                {"bindings", links}};
    return j;
}
} // namespace
namespace Behaviors {
T PinType(const BehaviorParameter &p) {
    return p.kind == K::Boolean                         ? T::Boolean
           : p.kind == K::GameObject                    ? T::GameObject
           : p.kind == K::Vector3 || p.kind == K::Color ? T::Vector3
                                                        : T::Float;
}
bool HasPin(const BehaviorParameter &p) { return p.kind != K::Asset; }
bool ValidateValue(const BehaviorParameter &p, const J &v, std::string &error) {
    bool ok = false;
    switch (p.kind) {
    case K::Float:
        ok = v.type == J::Type::Number && std::isfinite(v.number) &&
             std::abs(v.number) <= 3.402823466e38 &&
             (!p.hasRange || (v.number >= p.minimum && v.number <= p.maximum));
        break;
    case K::Boolean:
        ok = v.type == J::Type::Boolean;
        break;
    case K::Vector3:
    case K::Color:
        ok = v.type == J::Type::Array && v.array.size() == 3;
        if (ok)
            for (const auto &x : v.array)
                ok = ok && x.type == J::Type::Number && std::isfinite(x.number) &&
                     std::abs(x.number) <= 3.402823466e38;
        break;
    case K::GameObject:
        ok = v.type == J::Type::Number && std::isfinite(v.number) && v.number >= 0 &&
             v.number <= 9007199254740991.0 && std::floor(v.number) == v.number;
        break;
    case K::Asset:
        ok = v.type == J::Type::String && v.string.size() <= 8192;
        break;
    }
    if (!ok)
        error = "設定「" + p.name + "」の型または範囲が違います。";
    else
        error.clear();
    return ok;
}
J DefinitionSchema() {
    J schema;
    std::string ignored;
    JsonParser(
        R"schema({"type":"object","additionalProperties":false,"required":["id","name","description","category","whileCondition","defaultCondition","parameters","graph"],"properties":{"id":{"type":"string","minLength":1,"maxLength":128},"name":{"type":"string","minLength":1,"maxLength":128},"description":{"type":"string","maxLength":8192},"category":{"type":"string","maxLength":8192},"whileCondition":{"type":"boolean"},"defaultCondition":{"type":"integer","minimum":0,"maximum":4},"graph":{"type":"object"},"parameters":{"type":"array","maxItems":16,"items":{"type":"object","additionalProperties":false,"required":["id","name","description","category","unit","visibleWhen","visibleValue","kind","default","minimum","maximum","step","hasRange","role","bindings"],"properties":{"id":{"type":"string","minLength":1,"maxLength":128},"name":{"type":"string","minLength":1,"maxLength":128},"description":{"type":"string"},"category":{"type":"string"},"unit":{"type":"string"},"visibleWhen":{"type":"string"},"visibleValue":{"type":"boolean"},"kind":{"type":"integer","minimum":0,"maximum":5},"default":{"oneOf":[{"type":"number"},{"type":"boolean"},{"type":"string"},{"type":"array","minItems":3,"maxItems":3,"items":{"type":"number"}}]},"minimum":{"type":"number"},"maximum":{"type":"number"},"step":{"type":"number","exclusiveMinimum":0},"hasRange":{"type":"boolean"},"role":{"type":"string"},"bindings":{"type":"array","maxItems":64,"items":{"type":"object","additionalProperties":false,"required":["node","field"],"properties":{"node":{"type":"integer","minimum":1},"field":{"type":"string"}}}}}}}}})schema")
        .Parse(schema, ignored);
    return schema;
}
J Write(const BehaviorDefinition &d) {
    auto j = Object(), parameters = Array(), body = J{};
    for (const auto &p : d.parameters)
        parameters.array.push_back(Parameter(p));
    std::string error;
    if (!JsonParser(d.graph.ToJson()).Parse(body, error))
        throw std::runtime_error(error);
    j.object = {{"id", String(d.id)},
                {"name", String(d.name)},
                {"description", String(d.description)},
                {"category", String(d.category)},
                {"whileCondition", Boolean(d.whileCondition)},
                {"defaultCondition", Number(d.defaultCondition)},
                {"parameters", parameters},
                {"graph", body}};
    return j;
}
bool Read(const J &j, BehaviorDefinition &d, std::string &error) {
    try {
        Keys(j, {"id", "name", "description", "category", "whileCondition", "defaultCondition",
                 "parameters", "graph"});
        BehaviorDefinition n;
        n.id = Text(Need(j, "id"));
        n.name = Text(Need(j, "name"));
        n.description = Text(Need(j, "description"));
        n.category = Text(Need(j, "category"));
        const auto &mode = Need(j, "whileCondition");
        if (mode.type != J::Type::Boolean)
            throw std::runtime_error("Invalid behavior mode.");
        n.whileCondition = mode.boolean;
        const auto cond = Num(Need(j, "defaultCondition"));
        if (cond < 0 || cond > 4 || std::floor(cond) != cond)
            throw std::runtime_error("Invalid default condition.");
        n.defaultCondition = static_cast<int>(cond);
        const auto &params = Need(j, "parameters");
        if (params.type != J::Type::Array || params.array.size() > 16)
            throw std::runtime_error("Behavior supports up to 16 public fields.");
        for (const auto &v : params.array) {
            Keys(v,
                 {"id", "name", "description", "category", "unit", "visibleWhen", "visibleValue",
                  "kind", "default", "minimum", "maximum", "step", "hasRange", "role", "bindings"});
            BehaviorParameter p;
            p.id = Text(Need(v, "id"));
            p.name = Text(Need(v, "name"));
            p.description = Text(Need(v, "description"));
            p.category = Text(Need(v, "category"));
            p.unit = Text(Need(v, "unit"));
            p.visibleWhen = Text(Need(v, "visibleWhen"));
            p.role = Text(Need(v, "role"));
            const auto kind = Num(Need(v, "kind"));
            if (kind < 0 || kind > 5 || std::floor(kind) != kind)
                throw std::runtime_error("Invalid behavior field kind.");
            p.kind = static_cast<K>(static_cast<int>(kind));
            p.defaultValue = Need(v, "default");
            p.minimum = static_cast<float>(Num(Need(v, "minimum")));
            p.maximum = static_cast<float>(Num(Need(v, "maximum")));
            p.step = static_cast<float>(Num(Need(v, "step")));
            for (auto pair :
                 {std::pair{"visibleValue", &p.visibleValue}, std::pair{"hasRange", &p.hasRange}}) {
                const auto &value = Need(v, pair.first);
                if (value.type != J::Type::Boolean)
                    throw std::runtime_error("Expected behavior flag.");
                *pair.second = value.boolean;
            }
            const auto &bindings = Need(v, "bindings");
            if (bindings.type != J::Type::Array || bindings.array.size() > 64)
                throw std::runtime_error("Too many field bindings.");
            for (const auto &b : bindings.array) {
                Keys(b, {"node", "field"});
                double id = Num(Need(b, "node"));
                if (id < 1 || id > 2147483646 || std::floor(id) != id)
                    throw std::runtime_error("Invalid field binding node.");
                p.bindings.push_back({static_cast<int>(id), Text(Need(b, "field"))});
            }
            if (!ValidateValue(p, p.defaultValue, error))
                throw std::runtime_error(error);
            n.parameters.push_back(p);
        }
        if (!n.graph.LoadFromJson(Dump(Need(j, "graph")), error))
            return false;
        if (n.graph.GetGraphId() != n.id || !n.graph.GetBehaviors().empty())
            throw std::runtime_error("Behavior body identity/library is invalid.");
        if (n.id.empty() || n.id.size() > 128 || n.name.empty() || n.name.size() > 128)
            throw std::runtime_error("Invalid behavior identity.");
        std::set<std::string> ids, names;
        for (const auto &p : n.parameters) {
            if (p.id.empty() || p.id.size() > 128 || p.name.empty() || p.name.size() > 128 ||
                !ids.insert(p.id).second || !names.insert(p.name).second ||
                !std::isfinite(p.step) || p.step <= 0 || !std::isfinite(p.minimum) ||
                !std::isfinite(p.maximum) || p.minimum > p.maximum)
                throw std::runtime_error("Invalid public behavior field.");
        }
        int begin = 0, update = 0, end = 0, cancel = 0;
        for (const auto &node : n.graph.GetNodes()) {
            begin += node.type == N::EventBehaviorBegin;
            update += node.type == N::EventBehaviorUpdate;
            end += node.type == N::EventBehaviorEnd;
            cancel += node.type == N::EventBehaviorCancel;
        }
        if (begin != 1 || update != 1 || end != 1 || cancel != 1)
            throw std::runtime_error("Behavior needs exactly one of each lifecycle entry.");
        d = std::move(n);
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
void Synchronize(BehaviorDefinition &d) {
    for (const auto &p : d.parameters)
        for (const auto &b : p.bindings)
            if (auto *node = d.graph.FindNode(b.node)) {
                std::string ignored;
                VisualScriptAuthoring::SetParameter(*node, b.field, p.defaultValue, ignored);
            }
    for (const auto &p : d.parameters)
        if (HasPin(p)) {
            auto *v = d.graph.FindVariableById(p.id);
            if (!v) {
                d.graph.AddVariable(PinType(p));
                v = &d.graph.GetVariables().back();
                v->id = p.id;
            }
            if (v->name != p.name) {
                std::string ignored;
                d.graph.RenameVariable(v->name, p.name, ignored);
            }
            const auto oldType = v->type;
            if (oldType != PinType(p))
                for (auto &n : d.graph.GetNodes())
                    if (n.stringValue == p.name) {
                        const bool get =
                            n.type == N::GetBooleanVariable || n.type == N::GetFloatVariable ||
                            n.type == N::GetVector3Variable || n.type == N::GetGameObjectVariable;
                        const bool set =
                            n.type == N::SetBooleanVariable || n.type == N::SetFloatVariable ||
                            n.type == N::SetVector3Variable || n.type == N::SetGameObjectVariable;
                        if (get)
                            n.type = PinType(p) == T::Boolean   ? N::GetBooleanVariable
                                     : PinType(p) == T::Float   ? N::GetFloatVariable
                                     : PinType(p) == T::Vector3 ? N::GetVector3Variable
                                                                : N::GetGameObjectVariable;
                        if (set)
                            n.type = PinType(p) == T::Boolean   ? N::SetBooleanVariable
                                     : PinType(p) == T::Float   ? N::SetFloatVariable
                                     : PinType(p) == T::Vector3 ? N::SetVector3Variable
                                                                : N::SetGameObjectVariable;
                    }
            v->type = PinType(p);
            v->metadata.displayName = p.name;
            v->metadata.description = p.description;
            v->metadata.exposed = false;
            if (p.kind == K::Float)
                v->floatValue = static_cast<float>(p.defaultValue.number);
            if (p.kind == K::Boolean)
                v->boolValue = p.defaultValue.boolean;
            if (p.kind == K::Vector3 || p.kind == K::Color)
                v->vectorValue = {static_cast<float>(p.defaultValue.array[0].number),
                                  static_cast<float>(p.defaultValue.array[1].number),
                                  static_cast<float>(p.defaultValue.array[2].number)};
        }
    const auto links = d.graph.GetLinks();
    for (const auto &l : links)
        if (!d.graph.CanConnect(l.sourceNodeId, l.sourcePinIndex, l.targetNodeId, l.targetPinIndex))
            d.graph.RemoveLink(l.id);
}
std::vector<std::string> Validate(const VisualScriptGraph &document) {
    std::vector<std::string> errors;
    std::set<std::string> ids;
    if (document.GetBehaviors().size() > 128)
        errors.push_back("目的別処理は128個までです。");
    for (const auto &d : document.GetBehaviors()) {
        const auto report = [&](const std::string &message) {
            errors.push_back("目的別処理「" + d.name + "」: " + message);
        };
        if (d.id.empty() || d.id.size() > 128 || d.name.empty() || d.name.size() > 128 ||
            !ids.insert(d.id).second || document.FindFunction(d.id))
            report("ID・名前が空または重複しています。");
        if (d.graph.GetGraphId() != d.id || !d.graph.GetBehaviors().empty())
            report("内部グラフのIDまたはライブラリが不正です。");
        std::set<std::string> fields, names;
        for (const auto &p : d.parameters) {
            std::string issue;
            if (p.id.empty() || p.id.size() > 128 || p.name.empty() ||
                !fields.insert(p.id).second || !names.insert(p.name).second)
                report("公開項目のID・名前が不正です。");
            if (!std::isfinite(p.step) || p.step <= 0 || !std::isfinite(p.minimum) ||
                !std::isfinite(p.maximum) || p.minimum > p.maximum)
                report("公開項目の範囲・刻みが不正です。");
            if (!ValidateValue(p, p.defaultValue, issue))
                report(issue);
            if (p.kind == K::GameObject && p.defaultValue.number != 0)
                report("共有するオブジェクトの初期値は自動参照（0）を使用してください。個別の対象は"
                       "呼び出し側へ設定します。");
            if (!p.visibleWhen.empty() &&
                std::none_of(d.parameters.begin(), d.parameters.end(), [&](const auto &x) {
                    return x.id == p.visibleWhen && x.kind == K::Boolean;
                }))
                report("表示条件のBoolean項目がありません。");
            for (const auto &b : p.bindings) {
                const auto *n = d.graph.FindNode(b.node);
                if (!n) {
                    report("設定先ノードがありません。");
                    continue;
                }
                auto copy = *n;
                if (!VisualScriptAuthoring::SetParameter(copy, b.field, p.defaultValue, issue))
                    report(issue);
            }
        }
        for (const auto &issue : VisualScriptAuthoring::Validate(d.graph))
            report(issue);
        int begin = 0, end = 0, update = 0, cancel = 0;
        for (const auto &n : d.graph.GetNodes()) {
            begin += n.type == N::EventBehaviorBegin;
            end += n.type == N::EventBehaviorEnd;
            update += n.type == N::EventBehaviorUpdate;
            cancel += n.type == N::EventBehaviorCancel;
            if (n.type == N::EventStart || n.type == N::EventUpdate)
                report("内部では開始時・更新中の専用入口を使用してください。");
        }
        if (begin != 1 || end != 1 || update != 1 || cancel != 1)
            report("開始・更新・終了・中断の入口を各1個置いてください。");
    }
    for (const auto &n : document.GetNodes())
        if (n.type == N::RunBehavior) {
            if (n.behaviorCondition < 0 || n.behaviorCondition > 4 || n.behaviorRepeat < 0 ||
                n.behaviorRepeat > 2)
                errors.push_back("目的別ノードの実行設定が不正です。");
            if (document.GetGraphId() == "main" && n.behaviorAsset.empty() &&
                !document.FindBehavior(n.behaviorId))
                errors.push_back("目的別ノードの定義がありません: #" + std::to_string(n.id));
            if (n.behaviorOverrides.size() > 64)
                errors.push_back("目的別ノードの未適用設定が多すぎます。");
            // Removed/type-changed overrides remain persisted; the runner uses a valid default.
        }
    if (document.GetGraphId() == "main") {
        std::map<std::string, int> marks;
        const auto visit = [&](auto &&self, const std::string &id) -> void {
            if (marks[id] == 2)
                return;
            if (marks[id] == 1) {
                errors.push_back("目的別処理の循環呼び出しがあります: " + id);
                return;
            }
            marks[id] = 1;
            if (const auto *d = document.FindBehavior(id))
                for (const auto &n : d->graph.GetNodes())
                    if (n.type == N::RunBehavior && n.behaviorAsset.empty()) {
                        if (!document.FindBehavior(n.behaviorId))
                            errors.push_back("内部で呼び出す目的別処理がありません: " +
                                             n.behaviorId);
                        else
                            self(self, n.behaviorId);
                    }
            marks[id] = 2;
        };
        for (const auto &d : document.GetBehaviors())
            visit(visit, d.id);
    }
    return errors;
}
bool Resolve(const VisualScriptGraph &document, const VisualScriptNode &call, AssetManager *assets,
             BehaviorDefinition &out, std::string &error) {
    if (!call.behaviorAsset.empty()) {
        const auto qualified = call.behaviorAsset + ":" + call.behaviorId;
        if (const auto *cached = document.FindBehavior(qualified)) {
            out = *cached;
            return true;
        }
        if (!assets) {
            error = "共有する目的別処理のAssetManagerがありません。";
            return false;
        }
        const auto path = assets->GetAssetPath(call.behaviorAsset);
        VisualScriptGraph library;
        if (path.empty() || !library.Load(path, error)) {
            if (error.empty())
                error = "共有する目的別処理が見つかりません。";
            return false;
        }
        if (const auto *d = library.FindBehavior(call.behaviorId)) {
            out = *d;
            out.id = qualified;
            out.sourceAsset = call.behaviorAsset;
            const auto qualify = [&](VisualScriptGraph &graph) {
                for (auto &node : graph.GetNodes()) {
                    if (node.type == N::RunBehavior && node.behaviorAsset.empty() &&
                        library.FindBehavior(node.behaviorId))
                        node.behaviorAsset = call.behaviorAsset;
                    if (node.type == N::CallFunction && library.FindFunction(node.functionId))
                        node.functionId = call.behaviorAsset + ":" + node.functionId;
                }
            };
            qualify(out.graph);
            out.sourceFunctions = library.GetFunctions();
            for (auto &function : out.sourceFunctions) {
                qualify(function.graph);
                function.id = call.behaviorAsset + ":" + function.id;
                J body;
                if (!JsonParser(function.graph.ToJson()).Parse(body, error))
                    return false;
                body.object["graphId"] = String(function.id);
                if (!function.graph.LoadFromJson(Dump(body), error))
                    return false;
            }
            J body;
            if (!JsonParser(out.graph.ToJson()).Parse(body, error))
                return false;
            body.object["graphId"] = String(qualified);
            return out.graph.LoadFromJson(Dump(body), error);
        }
    } else if (const auto *d = document.FindBehavior(call.behaviorId)) {
        out = *d;
        return true;
    }
    error = "目的別処理の定義がありません。";
    return false;
}
void RefreshCall(VisualScriptGraph &graph, int id, const BehaviorDefinition &definition) {
    auto *node = graph.FindNode(id);
    if (!node)
        return;
    const auto previous = node->functionInputs;
    std::vector<VisualScriptLink> links;
    for (const auto &link : graph.GetLinks())
        if (link.targetNodeId == id && link.targetPinIndex >= 2)
            links.push_back(link);
    for (const auto &link : links)
        graph.DisconnectInput(id, link.targetPinIndex);
    node->functionInputs.clear();
    for (const auto &p : definition.parameters)
        if (HasPin(p)) {
            VisualScriptFunctionPort port;
            port.id = p.id;
            port.name = p.name;
            port.type = PinType(p);
            node->functionInputs.push_back(port);
        }
    for (const auto &link : links) {
        const int index = link.targetPinIndex - 2;
        if (index < 0 || index >= static_cast<int>(previous.size()))
            continue;
        auto next = std::find_if(
            node->functionInputs.begin(), node->functionInputs.end(), [&](const auto &p) {
                return p.id == previous[index].id && p.type == previous[index].type;
            });
        if (next != node->functionInputs.end())
            graph.Connect(link.sourceNodeId, link.sourcePinIndex, id,
                          2 + static_cast<int>(next - node->functionInputs.begin()));
    }
}
bool PrepareRuntime(VisualScriptGraph &document, AssetManager *assets, std::string &error) {
    std::vector<VisualScriptNode> calls;
    std::set<std::string> seen;
    const auto collect = [&](const VisualScriptGraph &g) {
        for (const auto &n : g.GetNodes())
            if (n.type == N::RunBehavior && !n.behaviorAsset.empty())
                calls.push_back(n);
    };
    collect(document);
    for (const auto &d : document.GetBehaviors())
        collect(d.graph);
    for (const auto &f : document.GetFunctions())
        collect(f.graph);
    for (size_t i = 0; i < calls.size(); ++i) {
        const auto key = calls[i].behaviorAsset + ":" + calls[i].behaviorId;
        if (!seen.insert(key).second)
            continue;
        if (seen.size() > 128) {
            error = "共有する目的別処理の依存数が128を超えています。";
            return false;
        }
        BehaviorDefinition definition;
        if (!Resolve(document, calls[i], assets, definition, error))
            return false;
        Synchronize(definition);
        collect(definition.graph);
        for (const auto &function : definition.sourceFunctions) {
            collect(function.graph);
            if (!document.FindFunction(function.id))
                document.GetFunctions().push_back(function);
        }
        if (!document.FindBehavior(definition.id))
            document.GetBehaviors().push_back(std::move(definition));
    }
    const auto refresh = [&](VisualScriptGraph &g) {
        std::vector<int> ids;
        for (const auto &n : g.GetNodes())
            if (n.type == N::RunBehavior && !n.behaviorAsset.empty())
                ids.push_back(n.id);
        for (int id : ids) {
            auto *n = g.FindNode(id);
            if (const auto *d = document.FindBehavior(n->behaviorAsset + ":" + n->behaviorId))
                RefreshCall(g, id, *d);
        }
    };
    refresh(document);
    for (auto &d : document.GetBehaviors())
        refresh(d.graph);
    for (auto &f : document.GetFunctions())
        refresh(f.graph);
    // Cache bodies for stable debugger navigation; authored call IDs and GUIDs remain unchanged.
    error.clear();
    return true;
}
bool SetOverride(VisualScriptGraph &graph, int call, const std::string &field, const J &value,
                 std::string &error) {
    auto *n = graph.FindNode(call);
    const auto *d = n ? graph.FindBehavior(n->behaviorId) : nullptr;
    if (!n || n->type != N::RunBehavior || !d) {
        error = "目的別ノードを選択してください。";
        return false;
    }
    auto p = std::find_if(d->parameters.begin(), d->parameters.end(),
                          [&](const auto &p) { return p.id == field || p.name == field; });
    if (p == d->parameters.end()) {
        error = "公開項目がありません。";
        return false;
    }
    if (!ValidateValue(*p, value, error))
        return false;
    n->behaviorOverrides[p->id] = value;
    return true;
}
bool CopyLocal(VisualScriptGraph &document, int call, AssetManager *assets, std::string &error,
               const std::string &graphId) {
    auto candidate = document;
    auto *graph = candidate.FindGraph(graphId);
    auto *node = graph ? graph->FindNode(call) : nullptr;
    if (!node || node->type != N::RunBehavior) {
        error = "目的別ノードがありません。";
        return false;
    }
    BehaviorDefinition copy;
    if (!Resolve(candidate, *node, assets, copy, error))
        return false;
    auto &definition = candidate.AddBehavior(copy.name + "（個別）", copy.whileCondition);
    const auto id = definition.id;
    definition = copy;
    definition.id = id;
    definition.sourceAsset.clear();
    J json;
    if (!JsonParser(definition.graph.ToJson()).Parse(json, error))
        return false;
    json.object["graphId"] = String(id);
    if (!definition.graph.LoadFromJson(Dump(json), error))
        return false;
    const auto functions = definition.sourceFunctions;
    definition.sourceFunctions.clear();
    for (const auto &function : functions)
        if (!candidate.FindFunction(function.id))
            candidate.GetFunctions().push_back(function);
    // Adding the definition can reallocate the library, so reacquire the calling graph and node.
    graph = candidate.FindGraph(graphId);
    node = graph ? graph->FindNode(call) : nullptr;
    if (!node) {
        error = "呼び出し元が見つかりません。";
        return false;
    }
    node->behaviorId = id;
    node->behaviorAsset.clear();
    node->name = copy.name + "（個別）";
    candidate.RefreshBehaviorSignatures();
    document = std::move(candidate);
    error.clear();
    return true;
}
} // namespace Behaviors
BehaviorDefinition *VisualScriptGraph::FindBehavior(const std::string &id) { Touch();
    for (auto &d : behaviors_)
        if (d.id == id)
            return &d;
    return nullptr;
}
const BehaviorDefinition *VisualScriptGraph::FindBehavior(const std::string &id) const {
    for (const auto &d : behaviors_)
        if (d.id == id)
            return &d;
    return nullptr;
}
BehaviorDefinition &VisualScriptGraph::AddBehavior(const std::string &name, bool whileCondition) { Touch();
    BehaviorDefinition d;
    d.id = "behavior-" + VisualScriptParameters::NewId();
    d.name = name;
    d.whileCondition = whileCondition;
    d.graph.graphId_ = d.id;
    for (auto type : {N::EventBehaviorBegin, N::EventBehaviorUpdate, N::EventBehaviorEnd,
                      N::EventBehaviorCancel})
        d.graph.AddNode(type, 40, 100 + 420.f * static_cast<float>(d.graph.GetNodes().size()));
    behaviors_.push_back(std::move(d));
    return behaviors_.back();
}
VisualScriptNode &VisualScriptGraph::AddBehaviorCall(const BehaviorDefinition &d, float x,
                                                     float y) { Touch();
    const auto id = d.id;
    auto &n = AddNode(N::RunBehavior, x, y);
    n.behaviorId = id;
    n.name = d.name;
    n.boolValue = true;
    n.behaviorCondition = d.defaultCondition;
    for (const auto &p : d.parameters)
        if (Behaviors::HasPin(p)) {
            VisualScriptFunctionPort port;
            port.id = p.id;
            port.name = p.name;
            port.type = Behaviors::PinType(p);
            n.functionInputs.push_back(port);
        }
    return n;
}
bool VisualScriptGraph::RemoveBehavior(const std::string &id, std::string &error) { Touch();
    const auto used = [&](const VisualScriptGraph &graph) {
        return std::any_of(graph.GetNodes().begin(), graph.GetNodes().end(), [&](const auto &n) {
            return n.type == N::RunBehavior && n.behaviorAsset.empty() && n.behaviorId == id;
        });
    };
    bool found = used(*this);
    for (const auto &d : behaviors_)
        if (d.id != id)
            found = found || used(d.graph);
    for (const auto &f : functions_)
        found = found || used(f.graph);
    if (found) {
        error = "使用中の目的別処理は削除できません。";
        return false;
    }
    std::erase_if(behaviors_, [&](const auto &d) { return d.id == id; });
    error.clear();
    return true;
}
void VisualScriptGraph::RefreshBehaviorSignatures() { Touch();
    const auto refresh = [&](VisualScriptGraph &graph) {
        for (auto &n : graph.nodes_)
            if (n.type == N::RunBehavior && n.behaviorAsset.empty())
                if (const auto *d = FindBehavior(n.behaviorId)) {
                    const auto old = n.functionInputs;
                    std::vector<VisualScriptFunctionPort> ports;
                    for (const auto &p : d->parameters)
                        if (Behaviors::HasPin(p)) {
                            VisualScriptFunctionPort port;
                            port.id = p.id;
                            port.name = p.name;
                            port.type = Behaviors::PinType(p);
                            ports.push_back(port);
                        }
                    std::erase_if(graph.links_, [&](auto &l) {
                        if (l.targetNodeId != n.id || l.targetPinIndex < 2)
                            return false;
                        const int i = l.targetPinIndex - 2;
                        if (i >= static_cast<int>(old.size()))
                            return true;
                        auto to = std::find_if(ports.begin(), ports.end(), [&](const auto &p) {
                            return p.id == old[i].id && p.type == old[i].type;
                        });
                        if (to == ports.end())
                            return true;
                        l.targetPinIndex = 2 + static_cast<int>(to - ports.begin());
                        return false;
                    });
                    n.functionInputs = std::move(ports);
                }
    };
    refresh(*this);
    for (auto &d : behaviors_)
        refresh(d.graph);
    for (auto &f : functions_)
        refresh(f.graph);
}
