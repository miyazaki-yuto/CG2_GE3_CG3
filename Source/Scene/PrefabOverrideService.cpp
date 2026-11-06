#include "PlayerControlsGraph.h"
#include "ModelRendererComponent.h"
#include "Material.h"
#include "PrefabOverrideService.h"
#include "SceneSerializer.h"
#include "GameObject.h"
#include "PrefabInstanceComponent.h"
#include "VisualScriptComponent.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptParameters.h"
#include <set>
#include <algorithm>
#include <functional>
#include <stdexcept>

namespace {
using S = PrefabOverrideService;
using J = S::Json;
using namespace VisualScriptJson;
const J &Need(const J &value, const std::string &name) {
    const auto *p = value.Find(name);
    if (!p)
        throw std::runtime_error("Missing prefab field: " + name);
    return *p;
}
std::string Text(const J &value) {
    if (value.type != J::Type::String)
        throw std::runtime_error("Expected prefab string.");
    return value.string;
}
J Parse(const std::string &value) {
    J j;
    std::string error;
    if (!JsonParser(value).Parse(j, error))
        throw std::runtime_error(error);
    return j;
}
std::string Id(const J &value) {
    if (value.type == J::Type::String)
        return value.string;
    if (value.type == J::Type::Null)
        return "0";
    if (value.type != J::Type::Number || value.number < 0 || value.number > 9007199254740991.0 ||
        std::floor(value.number) != value.number)
        throw std::runtime_error("Invalid prefab object reference.");
    return std::to_string(static_cast<uint64_t>(value.number));
}
J Ref(const J &value, const std::map<std::string, std::string> &ids) {
    const auto id = Id(value);
    auto ref = Object();
    ref.object["$ref"] = String(id == "0"          ? "none"
                                : ids.contains(id) ? "local:" + ids.at(id)
                                                   : "external:" + id);
    return ref;
}
uint64_t Resolve(const J &value, const std::map<std::string, uint64_t> &ids, bool templateFile) {
    const auto token = Text(Need(value, "$ref"));
    if (token == "none")
        return 0;
    if (token.starts_with("local:")) {
        const auto found = ids.find(token.substr(6));
        return found == ids.end() ? 0 : found->second;
    }
    if (token.starts_with("external:") && !templateFile)
        return std::stoull(token.substr(9));
    return 0;
}
bool Equal(const J &a, const J &b) {
    return Dump(a) == Dump(b);
}
void PrepareIds(GameObject &root) {
    std::set<std::string> objects;
    std::function<void(GameObject &)> visit = [&](GameObject &object) {
        auto id = object.GetPrefabObjectId();
        if (id.empty() || !objects.insert(id).second) {
            id = VisualScriptParameters::NewId();
            objects.insert(id);
            object.SetPrefabObjectId(id);
        }
        std::set<std::string> components;
        for (const auto &c : object.GetComponents()) {
            auto cid = c->GetPrefabComponentId();
            if (!components.insert(cid).second)
                c->SetPrefabComponentId(VisualScriptParameters::NewId());
        }
        for (auto *child : object.GetChildren())
            visit(*child);
    };
    visit(root);
}
void Diff(const J *before, const J *after, const std::vector<std::string> &parts,
          std::vector<S::Patch> &result) {
    if (before && after && Equal(*before, *after))
        return;
    const bool atomic = parts.size() >= 6 && parts[4] == "parameters";
    if (before && after && before->type == J::Type::Object && after->type == J::Type::Object &&
        !atomic) {
        std::set<std::string> keys;
        for (const auto &[k, v] : before->object) {
            (void)v;
            keys.insert(k);
        }
        for (const auto &[k, v] : after->object) {
            (void)v;
            keys.insert(k);
        }
        for (const auto &k : keys) {
            if (k == "lightingEnabled" && !before->Find(k)) {
                const auto* type = before->Find("type");
                const auto* value = after->Find(k);
                if (type && type->string == "PrimitiveRenderer" && value &&
                    value->type == J::Type::Boolean && value->boolean) continue;
            }
            auto child = parts;
            child.push_back(k);
            Diff(before->Find(k), after->Find(k), child, result);
        }
        return;
    }
    S::Patch p;
    p.path = S::Path(parts);
    p.kind = !after ? "remove" : !before ? "add" : "set";
    if (after)
        p.value = *after;
    result.push_back(std::move(p));
}
bool Placement(const J &model, const std::string &path) {
    const auto p = S::Parts(path);
    return p.size() >= 3 && p[0] == "objects" && p[1] == Text(Need(model, "root")) &&
           ((p.size() == 4 && p[2] == "transform" && (p[3] == "position" || p[3] == "rotation")) ||
            p[2] == "order");
}
std::string Property(const std::vector<std::string> &p, const J *component) {
    if (p.size() < 3)
        return "Object";
    if (p[2] == "transform" && p.size() > 3)
        return p[3] == "position"   ? "Transform.LocalPosition"
               : p[3] == "rotation" ? "Transform.LocalRotation"
                                    : "Transform.LocalScale";
    if (p[2] == "components" && p.size() > 4) {
        if (p[4] == "parameters" && p.size() > 5)
            return "VisualScript.Variable." + p[5];
        const auto type =
            component && component->Find("type") ? Text(*component->Find("type")) : "Component";
        if (type.ends_with("Renderer") && p[4] == "color")
            return "Renderer.Color";
        std::string field = p[4];
        if (!field.empty())
            field[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(field[0])));
        return type + "." + field;
    }
    return p[2] == "parent" ? "Object.Parent" : p[2] == "order" ? "Object.Order" : "Object." + p[2];
}
std::string Friendly(const std::string &name) {
    static const std::map<std::string, std::string> names = {{"name", "名前"},
                                                             {"active", "有効"},
                                                             {"tag", "タグ"},
                                                             {"layer", "レイヤー"},
                                                             {"color", "色"},
                                                             {"enabled", "有効"},
                                                             {"position", "位置"},
                                                             {"rotation", "回転"},
                                                             {"scale", "スケール"},
                                                             {"parent", "親"},
                                                             {"order", "並び順"},
                                                             {"componentOrder", "コンポーネント順"},
                                                             {"components", "コンポーネント"},
                                                             {"scriptPath", "Visual Script"},
                                                             {"graphJson", "Visual Scriptのノード"},
                                                             {"modelGuid", "モデル"},
                                                             {"shaderMaterials", "マテリアル"},
                                                             {"parameters", "公開変数"},
                                                             {"radius", "半径"},
                                                             {"size", "サイズ"},
                                                             {"mass", "質量"},
                                                             {"isTrigger", "トリガー"}};
    const auto found = names.find(name);
    return found == names.end() ? name : found->second;
}
} // namespace

std::string S::Path(const std::vector<std::string> &parts) {
    std::string path;
    for (const auto &p : parts) {
        path += '/';
        for (char c : p) {
            if (c == '~')
                path += "~0";
            else if (c == '/')
                path += "~1";
            else
                path += c;
        }
    }
    return path;
}
std::vector<std::string> S::Parts(const std::string &path) {
    std::vector<std::string> parts;
    if (path.empty() || path[0] != '/')
        return parts;
    size_t start = 1;
    while (start <= path.size()) {
        auto end = path.find('/', start);
        if (end == std::string::npos)
            end = path.size();
        std::string token;
        for (size_t i = start; i < end; ++i) {
            if (path[i] == '~' && i + 1 < end) {
                token += path[++i] == '1' ? '/' : '~';
            } else
                token += path[i];
        }
        parts.push_back(token);
        if (end == path.size())
            break;
        start = end + 1;
    }
    return parts;
}
const J *S::Find(const J &model, const std::string &path) {
    const J *current = &model;
    for (const auto &p : Parts(path)) {
        current = current->Find(p);
        if (!current)
            return nullptr;
    }
    return current;
}
std::string S::Revision(const J &model) {
    return VisualScriptAuthoring::TextRevision(Dump(model));
}
bool S::HasExternalReference(const J &value) {
    if (value.type == J::Type::Object) {
        if (const auto *ref = value.Find("$ref"))
            return ref->type == J::Type::String && ref->string.starts_with("external:");
        for (const auto &[k, v] : value.object) {
            (void)k;
            if (HasExternalReference(v))
                return true;
        }
    } else if (value.type == J::Type::Array)
        for (const auto &v : value.array)
            if (HasExternalReference(v))
                return true;
    return false;
}
void S::UpgradeMaterials(J& model) {
    auto objects = model.object.find("objects");
    if (objects == model.object.end())
        return;
    for (auto& [oid, object] : objects->second.object) {
        (void)oid;
        auto components = object.object.find("components");
        if (components == object.object.end())
            continue;
        for (auto& [cid, c] : components->second.object) {
            (void)cid;
            const auto* type = c.Find("type");
            auto entries = c.object.find("shaderMaterials");
            if (!type || type->string != "ModelRenderer" || entries == c.object.end() ||
                entries->second.type != J::Type::Array)
                continue;
            auto normalized = Object();
            for (const auto& material : entries->second.array)
                if (const auto* slot = material.Find("materialIndex"))
                    normalized.object[std::to_string(static_cast<int>(slot->number))] = material;
            entries->second = normalized;
        }
    }
}
bool S::Normalize(const std::string &sceneJson, const std::string &guid, J &model,
                  std::string &error) {
    try {
        auto prepared=sceneJson;if(!PlayerControlsGraph::MigrateSceneJson(prepared,error))return false;
        const auto raw = Parse(prepared);
        const auto &entries = Need(raw, "gameObjects");
        if (entries.type != J::Type::Array || entries.array.empty() || entries.array.size() > 10000)
            throw std::runtime_error("Invalid prefab hierarchy.");
        std::map<std::string, std::string> ids;
        std::set<std::string> sourceIds;
        for (const auto &object : entries.array) {
            const auto rawId = Id(Need(object, "id"));
            const auto stable = object.Find("prefabObjectId")
                                    ? Text(*object.Find("prefabObjectId"))
                                    : VisualScriptParameters::LegacyId(guid, rawId);
            if (stable.empty() || stable.size() > 128 || !sourceIds.insert(stable).second ||
                ids.contains(rawId))
                throw std::runtime_error("Duplicate prefab object identity.");
            ids[rawId] = stable;
        }
        auto result = Object(), objects = Object();
        std::string root;
        std::map<std::string, int> orders;
        for (const auto &object : entries.array) {
            const auto stable = ids.at(Id(Need(object, "id")));
            auto value = object;
            value.object.erase("id");
            value.object.erase("prefabObjectId");
            value.object.erase("authoringId");
            value.object.erase("components");
            const auto parent = Id(Need(object, "parentId"));
            value.object.erase("parentId");
            if (parent == "0") {
                if (!root.empty())
                    throw std::runtime_error("Prefab must have exactly one root.");
                root = stable;
                value.object["parent"] = {};
            } else {
                if (!ids.contains(parent))
                    throw std::runtime_error("Prefab parent is outside the hierarchy.");
                value.object["parent"] = String(ids.at(parent));
            }
            value.object["order"] = object.Find("siblingOrder") ? *object.Find("siblingOrder")
                                                                : Number(orders[parent]++);
            value.object.erase("siblingOrder");
            auto components = Object(), order = Array();
            std::map<std::string, int> counts;
            for (auto component : Need(object, "components").array) {
                const auto type = Text(Need(component, "type"));
                if (type == "PrefabInstance") {
                    if (parent != "0")
                        throw std::runtime_error("ネストしたPrefabの編集は未対応です。接続を解除し"
                                                 "てから編集してください。");
                    continue;
                }
                const auto ordinal = counts[type]++;
                const auto cid =
                    component.Find("prefabComponentId")
                        ? Text(*component.Find("prefabComponentId"))
                        : VisualScriptParameters::LegacyId("prefab-component-v1",
                                                           type + "#" + std::to_string(ordinal));
                if (cid.empty() || cid.size() > 128 || components.object.contains(cid))
                    throw std::runtime_error("Duplicate prefab component identity.");
                component.object.erase("prefabComponentId");
                if(type=="CharacterMotor"||type=="PlayerCameraRig"){component.object["settings"]=Parse(Text(Need(component,"settingsJson")));component.object.erase("settingsJson");for(const auto* field:type=="CharacterMotor"?std::vector<const char*>{"referenceId"}:std::vector<const char*>{"targetId","cameraId","visualId"})component.object[field]=Ref(Need(component,field),ids);}
                if (type == "PrimitiveRenderer" && !component.Find("lightingEnabled"))
                    component.object["lightingEnabled"] = Boolean(true);
                if (type == "ModelRenderer") {
                    auto materials = Object();
                    if (const auto* materialEntries = component.Find("shaderMaterials"))
                        for (auto material : materialEntries->array) {
                            const auto* index = material.Find("materialIndex");
                            if (!index)
                                continue;
                            if (auto b = material.object.find("binding");
                                b != material.object.end()) {
                                MaterialValues inherited, local;
                                std::string issue;
                                if (const auto* v = b->second.Find("inherited"))
                                    if (!MaterialValues::Read(*v, inherited, issue))
                                        throw std::runtime_error(issue);
                                if (const auto* v = b->second.Find("overrides"))
                                    if (!MaterialValues::Read(*v, local, issue))
                                        throw std::runtime_error(issue);
                                inherited.Overlay(local);
                                b->second.object.erase("inherited");
                                b->second.object.erase("overrides");
                                b->second.object["values"] = inherited.ToJson();
                            }
                            materials.object[std::to_string(static_cast<int>(index->number))] =
                                material;
                        }
                    component.object["shaderMaterials"] = materials;
                }
                if (type == "VisualScript") {
                    component.object.erase("breakpoints");
                    component.object.erase("functionBreakpoints");
                    if(const auto* scriptGuid=component.Find("scriptGuid");scriptGuid&&scriptGuid->type==J::Type::String&&!scriptGuid->string.empty())component.object["scriptPath"]=String("");
                    auto parameters = Object();
                    if (const auto *p = component.Find("parametersJson")) {
                        const auto state = Parse(Text(*p));
                        for (const auto *name : {"prefabDefaults", "overrides"})
                            if (const auto *values = state.Find(name))
                                for (auto item : values->array) {
                                    const auto id = Text(Need(item, "id"));
                                    item.object.erase("id");
                                    if (Text(Need(item, "type")) == "GameObject")
                                        item.object["value"] = Ref(Need(item, "value"), ids);
                                    parameters.object[id] = item;
                                }
                    }
                    component.object.erase("parametersJson");
                    component.object["parameters"] = parameters;
                    if (auto it = component.object.find("objectReferences");
                        it != component.object.end())
                        for (auto &ref : it->second.array)
                            ref.object["id"] = Ref(Need(ref, "id"), ids);
                }
                if (type == "NativeScript" && component.Find("propertiesJson")) {
                    auto properties = Parse(Text(*component.Find("propertiesJson")));
                    for (auto &[key, v] : properties.object) {
                        (void)key;
                        if (v.type == J::Type::Object && v.Find("object"))
                            v.object["object"] = Ref(*v.Find("object"), ids);
                    }
                    component.object.erase("propertiesJson");
                    component.object["properties"] = properties;
                }
                components.object[cid] = component;
                order.array.push_back(String(cid));
            }
            value.object["components"] = components;
            value.object["componentOrder"] = order;
            objects.object[stable] = value;
        }
        if (root.empty())
            throw std::runtime_error("Prefab root is missing.");
        result.object = {{"format", String("CG2PrefabModel")},
                         {"version", Number(1)},
                         {"root", String(root)},
                         {"objects", objects},
                         {"lighting", Need(raw, "lighting")}};
        model = std::move(result);
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
bool S::Capture(GameObject &root, SceneSerializer &serializer, J &model,
                std::vector<std::string> &explicitValues, std::string &error) {
    try {
        PrepareIds(root);
        std::string text;
        if (!serializer.SerializeHierarchyToString(*root.GetScene(), root, text, error, false))
            return false;
        const auto *instance = root.GetComponent<PrefabInstanceComponent>();
        if (!Normalize(text, instance ? instance->GetPrefabGuid() : "draft", model, error))
            return false;
        explicitValues.clear();
        std::function<void(GameObject &)> visit = [&](GameObject &object) {
            for (const auto &c : object.GetComponents())
                if (const auto *script = dynamic_cast<VisualScriptComponent *>(c.get()))
                    for (const auto &[id, value] : script->GetParameterState().overrides) {
                        (void)value;
                        explicitValues.push_back(
                            Path({"objects", object.GetPrefabObjectId(), "components",
                                  c->GetPrefabComponentId(), "parameters", id}));
                    }
            if (const auto* renderer = object.GetComponent<ModelRendererComponent>();
                renderer && renderer->GetModel())
                for (uint32_t slot = 0; slot < renderer->GetModel()->GetMaterialCount(); ++slot) {
                    auto m = renderer->GetAuthoredShaderMaterial(slot);
                    if (!m || m->AssetGuid().empty())
                        continue;
                    for (const auto* kind : {"parameters", "textures"}) {
                        const auto values = m->LocalOverrides().ToJson();
                        for (const auto& [id, v] : values.Find(kind)->object) {
                            (void)v;
                            explicitValues.push_back(
                                Path({"objects", object.GetPrefabObjectId(), "components",
                                      renderer->GetPrefabComponentId(), "shaderMaterials",
                                      std::to_string(slot), "binding", "values", kind, id}));
                        }
                    }
                }
            for (auto *child : object.GetChildren())
                visit(*child);
        };
        visit(root);
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
bool S::ToScene(const J &model, const std::map<std::string, uint64_t> &ids, std::string &sceneJson,
                std::string &error, bool templateFile) {
    try {
        const auto rootId = Text(Need(model, "root"));
        const auto &objects = Need(model, "objects");
        if (objects.type != J::Type::Object || !objects.object.contains(rootId) ||
            objects.object.size() > 10000)
            throw std::runtime_error("Invalid prefab model.");
        auto raw = Object(), entries = Array();
        std::vector<std::string> order;
        for (const auto &[id, v] : objects.object) {
            (void)v;
            order.push_back(id);
            if (!ids.contains(id) || !ids.at(id))
                throw std::runtime_error("Missing runtime object mapping.");
        }
        std::stable_sort(order.begin(), order.end(), [&](const auto &a, const auto &b) {
            if (a == rootId || b == rootId)
                return a == rootId && b != rootId;
            const auto &x = objects.object.at(a);
            const auto &y = objects.object.at(b);
            const auto px = Dump(Need(x, "parent")), py = Dump(Need(y, "parent"));
            return px != py ? px < py : Need(x, "order").number < Need(y, "order").number;
        });
        for (const auto &id : order) {
            auto object = objects.object.at(id);
            const auto parent = Need(object, "parent");
            object.object.erase("parent");
            object.object["id"] = Number(static_cast<double>(ids.at(id)));
            object.object["prefabObjectId"] = String(id);
            object.object["siblingOrder"] = Need(object, "order");
            object.object.erase("order");
            if (parent.type == J::Type::Null) {
                if (id != rootId)
                    throw std::runtime_error("Multiple prefab roots.");
                object.object["parentId"] = {};
            } else {
                const auto pid = Text(parent);
                if (!ids.contains(pid))
                    throw std::runtime_error("Prefab parent is missing.");
                object.object["parentId"] = Number(static_cast<double>(ids.at(pid)));
            }
            const auto components = Need(object, "components");
            auto sorted = Need(object, "componentOrder");
            std::set<std::string> seen;
            for (const auto &value : sorted.array)
                seen.insert(Text(value));
            for (const auto &[key, v] : components.object) {
                (void)v;
                if (!seen.contains(key))
                    sorted.array.push_back(String(key));
            }
            auto list = Array();
            for (const auto &key : sorted.array) {
                const auto cid = Text(key);
                if (!components.object.contains(cid))
                    continue;
                auto c = components.object.at(cid);
                if (const auto* type = c.Find("type"); type && type->string == "ModelRenderer") {
                    auto materialList = Array();
                    if (const auto* old = c.Find("shaderMaterials");
                        old && old->type == J::Type::Array)
                        materialList = *old;
                    if (const auto* materialEntries = c.Find("shaderMaterials"))
                        for (const auto& [slot, item] : materialEntries->object) {
                            (void)slot;
                            auto material = item;
                            if (auto b = material.object.find("binding");
                                b != material.object.end()) {
                                if (const auto* v = b->second.Find("values")) {
                                    b->second.object["overrides"] = *v;
                                    b->second.object.erase("values");
                                }
                            }
                            materialList.array.push_back(material);
                        }
                    c.object["shaderMaterials"] = materialList;
                }

                c.object["prefabComponentId"] = String(cid);
                const auto type = Text(Need(c, "type"));
                if (type == "VisualScript") {
                    auto state = Object(), values = Array();
                    for (const auto &[variable, value] : Need(c, "parameters").object) {
                        auto item = value;
                        item.object["id"] = String(variable);
                        if (Text(Need(item, "type")) == "GameObject")
                            item.object["value"] = String(
                                std::to_string(Resolve(Need(item, "value"), ids, templateFile)));
                        values.array.push_back(item);
                    }
                    state.object = {{"version", Number(1)},
                                    {"overrides", values},
                                    {"prefabDefaults", Array()},
                                    {"prefabGuid", String("")},
                                    {"bindingId", String(id)}};
                    c.object.erase("parameters");
                    c.object["parametersJson"] = String(Dump(state));
                    if (auto it = c.object.find("objectReferences"); it != c.object.end())
                        for (auto &ref : it->second.array)
                            ref.object["id"] = Number(
                                static_cast<double>(Resolve(Need(ref, "id"), ids, templateFile)));
                }
                if (type == "NativeScript" && c.Find("properties")) {
                    auto properties = *c.Find("properties");
                    for (auto &[name, value] : properties.object) {
                        (void)name;
                        if (value.type == J::Type::Object && value.Find("object"))
                            value.object["object"] = String(
                                std::to_string(Resolve(*value.Find("object"), ids, templateFile)));
                    }
                    c.object.erase("properties");
                    c.object["propertiesJson"] = String(Dump(properties));
                }
                if(type=="CharacterMotor"||type=="PlayerCameraRig"){c.object["settingsJson"]=String(Dump(Need(c,"settings")));c.object.erase("settings");for(const auto* field:type=="CharacterMotor"?std::vector<const char*>{"referenceId"}:std::vector<const char*>{"targetId","cameraId","visualId"})c.object[field]=Number(static_cast<double>(Resolve(Need(c,field),ids,templateFile)));}
                list.array.push_back(c);
            }
            object.object["components"] = list;
            object.object.erase("componentOrder");
            entries.array.push_back(object);
        }
        raw.object = {{"format", String("CG2Scene")},
                      {"version", Number(2)},
                      {"name", String("Prefab")},
                      {"gameObjects", entries},
                      {"lighting", Need(model, "lighting")}};
        sceneJson = Dump(raw);
        return SceneSerializer::ValidateJson(sceneJson, error);
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
std::vector<S::Patch> S::Track(const J &baseline, const std::vector<Patch> &previous,
                               const J &current, const std::vector<std::string> &explicitValues) {
    std::vector<Patch> diff;
    Diff(baseline.Find("objects"), current.Find("objects"), {"objects"}, diff);
    std::map<std::string, Patch> tracked;
    for (auto p : previous) {
        const auto *now = Find(current, p.path);
        const auto *old = Find(baseline, p.path);
        if (now) {
            p.value = *now;
            if (p.kind == "remove")
                p.kind = old ? "set" : "add";
            p.unapplied = false;
            p.reason.clear();
            tracked[p.path] = p;
        } else if (p.kind == "remove" || p.unapplied || old)
            tracked[p.path] = p;
    }
    for (auto p : diff) {
        p.placement = Placement(current, p.path);
        tracked[p.path] = p;
    }
    for (const auto &path : explicitValues)
        if (const auto *value = Find(current, path)) {
            Patch p;
            p.path = path;
            p.value = *value;
            p.kind = Find(baseline, path) ? "set" : "add";
            tracked[path] = p;
        }
    // Scene placement is intentionally explicit even while equal to its template.
    const auto root = Text(Need(current, "root"));
    for (const auto *field : {"position", "rotation"}) {
        const auto path = Path({"objects", root, "transform", field});
        if (const auto *value = Find(current, path)) {
            Patch p;
            p.path = path;
            p.value = *value;
            p.placement = true;
            tracked[path] = p;
        }
    }
    std::vector<Patch> result;
    for (auto &[path, p] : tracked) {
        (void)path;
        result.push_back(std::move(p));
    }
    return result;
}
bool S::Set(J &model, const Patch &patch, std::string &error) {
    auto parts = Parts(patch.path);
    if (parts.size() < 2 || parts[0] != "objects") {
        error = "Invalid prefab patch path.";
        return false;
    }
    J *parent = &model;
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        auto it = parent->object.find(parts[i]);
        if (parent->type != J::Type::Object || it == parent->object.end()) {
            error = "元データから対象が削除されています。";
            return false;
        }
        parent = &it->second;
    }
    if (parent->type != J::Type::Object) {
        error = "Property owner no longer exists.";
        return false;
    }
    if (patch.kind == "remove") {
        if (parts.size() == 2) {
            if (parts[1] == Text(Need(model, "root"))) {
                error = "Prefab root cannot be removed.";
                return false;
            }
            std::set<std::string> removed{parts[1]};
            bool more = true;
            while (more) {
                more = false;
                for (const auto &[id, v] : model.object["objects"].object)
                    if (v.Find("parent") && v.Find("parent")->type == J::Type::String &&
                        removed.contains(v.Find("parent")->string) && removed.insert(id).second)
                        more = true;
            }
            for (const auto &id : removed)
                model.object["objects"].object.erase(id);
        } else
            parent->object.erase(parts.back());
    } else {
        if (patch.kind == "set" && !parent->object.contains(parts.back())) {
            error = "元データの項目が存在しません。";
            return false;
        }
        parent->object[parts.back()] = patch.value;
    }
    error.clear();
    return true;
}
bool S::Merge(const J &baseline, std::vector<Patch> &patches, J &result, std::string &error) {
    try {
        result = baseline;
        std::stable_sort(patches.begin(), patches.end(), [](const auto &a, const auto &b) {
            if ((a.kind == "remove") != (b.kind == "remove"))
                return b.kind == "remove";
            return a.path.size() < b.path.size();
        });
        for (auto &patch : patches) {
            patch.reason.clear();
            patch.unapplied = !Set(result, patch, patch.reason);
        }
        auto &objects = result.object.at("objects").object;
        bool changed = true;
        while (changed) {
            changed = false;
            for (auto it = objects.begin(); it != objects.end();) {
                const auto *parent = it->second.Find("parent");
                if (parent && parent->type == J::Type::String &&
                    !objects.contains(parent->string)) {
                    const auto id = it->first;
                    const auto path = Path({"objects", id, "parent"});
                    auto patch = std::find_if(patches.begin(), patches.end(), [&](const auto &p) {
                        return p.path == path && !p.unapplied;
                    });
                    const auto *original = Find(baseline, path);
                    if (patch != patches.end() && original) {
                        it->second.object["parent"] = *original;
                        patch->unapplied = true;
                        patch->reason = "変更先の親が削除されています。";
                        ++it;
                    } else {
                        for (auto &p : patches)
                            if (p.path == Path({"objects", id}) ||
                                p.path.starts_with(Path({"objects", id}) + "/")) {
                                p.unapplied = true;
                                p.reason = "親オブジェクトが削除されています。";
                            }
                        it = objects.erase(it);
                    }
                    changed = true;
                } else
                    ++it;
            }
        }
        std::map<std::string, uint64_t> ids;
        uint64_t next = 1;
        for (const auto &[id, v] : objects) {
            (void)v;
            ids[id] = next++;
        }
        std::string text;
        return ToScene(result, ids, text, error);
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
std::vector<S::Change> S::Describe(const J &baseline, const std::vector<Patch> &patches) {
    std::vector<Change> changes;
    for (const auto &p : patches) {
        Change c;
        c.id = VisualScriptAuthoring::TextRevision(p.path);
        c.path = p.path;
        c.kind = p.kind;
        c.placement = p.placement;
        c.unapplied = p.unapplied;
        c.reason = p.reason;
        c.instance = p.value;
        if (const auto *value = Find(baseline, p.path))
            c.prefab = *value;
        const auto parts = Parts(p.path);
        if (parts.size() > 1)
            c.objectId = parts[1];
        if (parts.size() > 3 && parts[2] == "components")
            c.componentId = parts[3];
        const auto *object = Find(baseline, Path({"objects", c.objectId}));
        const auto *component =
            c.componentId.empty()
                ? nullptr
                : Find(baseline, Path({"objects", c.objectId, "components", c.componentId}));
        c.property = Property(parts, component);
        c.label = object && object->Find("name") ? Text(*object->Find("name")) : c.objectId;
        if (!c.componentId.empty())
            c.label +=
                " / " + (component && component->Find("type") ? Text(*component->Find("type"))
                                                              : "コンポーネント");
        if (parts.size() > 2)
            c.label += " / " + Friendly(parts.back());
        else
            c.label += " / オブジェクト";
        if (parts.size() > 5 && parts[4] == "parameters")
            c.label += "（公開変数）";
        changes.push_back(std::move(c));
    }
    return changes;
}
std::string S::Serialize(const std::vector<Patch> &patches) {
    auto j = Array();
    for (const auto &p : patches) {
        auto v = Object();
        v.object = {{"path", String(p.path)},
                    {"kind", String(p.kind)},
                    {"value", p.value},
                    {"placement", Boolean(p.placement)},
                    {"unapplied", Boolean(p.unapplied)},
                    {"reason", String(p.reason)}};
        j.array.push_back(v);
    }
    return Dump(j);
}
bool S::Deserialize(const std::string &json, std::vector<Patch> &patches, std::string &error) {
    try {
        const auto j = Parse(json.empty() ? "[]" : json);
        if (j.type != J::Type::Array || j.array.size() > 32768)
            throw std::runtime_error("Invalid prefab override array.");
        std::vector<Patch> values;
        std::set<std::string> paths;
        for (const auto &value : j.array) {
            Patch p;
            p.path = Text(Need(value, "path"));
            p.kind = Text(Need(value, "kind"));
            p.value = Need(value, "value");
            if (p.path.size() > 2048 || Parts(p.path).size() < 2 || !paths.insert(p.path).second ||
                (p.kind != "set" && p.kind != "add" && p.kind != "remove"))
                throw std::runtime_error("Invalid prefab override.");
            if (const auto *v = value.Find("placement")) {
                if (v->type != J::Type::Boolean)
                    throw std::runtime_error("Invalid placement flag.");
                p.placement = v->boolean;
            }
            if (const auto *v = value.Find("unapplied")) {
                if (v->type != J::Type::Boolean)
                    throw std::runtime_error("Invalid unapplied flag.");
                p.unapplied = v->boolean;
            }
            if (const auto *v = value.Find("reason"))
                p.reason = Text(*v);
            values.push_back(p);
        }
        patches = std::move(values);
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
