#include "VisualScriptComponent.h"
#include "GameObject.h"
#include "Scene.h"
#include <set>
#include <stdexcept>

namespace {
using namespace VisualScriptJson;
using J = JsonValue;
using T = VisualScriptValueType;
const VisualScriptVariable* Variable(const VisualScriptGraph& graph, const std::string& key) {
    const auto* value = graph.FindVariableById(key);
    return value != nullptr ? value : graph.FindVariable(key);
}
bool Applied(const VisualScriptVariable& variable, const VisualScriptParameterValue& value,
             const Scene* scene, std::string& error) {
    if (!variable.metadata.exposed) {
        error = "公開されていません。";
        return false;
    }
    if (!VisualScriptParameters::ValidateValue(variable, value, error))
        return false;
    if (value.type == T::GameObject && value.objectId != 0 &&
        (scene == nullptr || scene->FindGameObject(value.objectId) == nullptr)) {
        error = "参照するGameObjectがありません。";
        return false;
    }
    return true;
}
std::string Text(const J& value) {
    if (value.type != J::Type::String)
        throw std::runtime_error("Expected string.");
    return value.string;
}
const J& Need(const J& j, const char* key) {
    const auto* p = j.Find(key);
    if (!p)
        throw std::runtime_error(std::string("Missing field: ") + key);
    return *p;
}
void Keys(const J& j, std::initializer_list<const char*> keys) {
    if (j.type != J::Type::Object)
        throw std::runtime_error("Expected object.");
    for (const auto& [k, v] : j.object) {
        (void)v;
        bool found = false;
        for (const auto* name : keys)
            found = found || k == name;
        if (!found)
            throw std::runtime_error("Unknown field: " + k);
    }
}
} // namespace
VisualScriptParameterState VisualScriptComponent::GetParameterState() const {
    auto state = parameterState_;
    // Legacy references remain a compatibility view. Values equal to a prefab base
    // are inherited; an explicit modern override (including null) is kept separately.
    for (const auto& [name, id] : objectReferences_)
        if (const auto* variable = graph_.FindVariable(name);
            variable && variable->type == T::GameObject) {
            state.overrides.erase("legacy-name:" + name);
            const auto key = VisualScriptParameters::VariableId(*variable);
            const auto base = state.prefabDefaults.find(key);
            if (base == state.prefabDefaults.end() || base->second.type != T::GameObject ||
                base->second.objectId != id)
                state.overrides[key] = VisualScriptParameterValue::Object(id);
        } else if (!graph_.FindVariable(name)) {
            const auto key = "legacy-name:" + name;
            const auto base = state.prefabDefaults.find(key);
            if (base == state.prefabDefaults.end() || base->second.type != T::GameObject ||
                base->second.objectId != id)
                state.overrides[key] = VisualScriptParameterValue::Object(id);
        }
    return state;
}
bool VisualScriptComponent::RestoreParameterState(const VisualScriptParameterState& state,
                                                  std::string& error) {
    try {
        VisualScriptParameterState checked;
        if (!VisualScriptParameters::Deserialize(VisualScriptParameters::Serialize(state), checked,
                                                 error))
            return false;
        parameterState_ = std::move(checked);
        objectReferences_.clear();
        for (const auto& [id, value] : parameterState_.prefabDefaults)
            if (id.starts_with("legacy-name:") && value.type == T::GameObject)
                objectReferences_[id.substr(12)] = value.objectId;
        for (const auto& [id, value] : parameterState_.overrides)
            if (id.starts_with("legacy-name:") && value.type == T::GameObject)
                objectReferences_[id.substr(12)] = value.objectId;
        for (const auto& variable : graph_.GetVariables())
            if (variable.type == T::GameObject) {
                const auto id = VisualScriptParameters::VariableId(variable);
                const auto local = parameterState_.overrides.find(id),
                           base = parameterState_.prefabDefaults.find(id);
                const auto* value = local != parameterState_.overrides.end()       ? &local->second
                                    : base != parameterState_.prefabDefaults.end() ? &base->second
                                                                                   : nullptr;
                if (value && value->type == T::GameObject)
                    objectReferences_[variable.name] = value->objectId;
            }
        error.clear();
        return true;
    } catch (const std::exception& failure) {
        error = failure.what();
        return false;
    }
}
void VisualScriptComponent::MigrateLegacyParameters() {
    parameterState_ = GetParameterState();
}
VisualScriptParameterMap VisualScriptComponent::ResolveInitialValues(
    std::vector<std::string>* warnings) const {
    VisualScriptParameterMap values;
    for (const auto& v : graph_.GetVariables())
        values[v.name] = VisualScriptParameters::DefaultValue(v);
    const auto state = GetParameterState();
    const auto* scene = GetOwner() != nullptr ? GetOwner()->GetScene() : nullptr;
    const auto apply = [&](const VisualScriptParameterMap& overrides, const char* source) {
        for (const auto& [id, value] : overrides) {
            const auto* v = graph_.FindVariableById(id);
            std::string error;
            if (v != nullptr && Applied(*v, value, scene, error))
                values[v->name] = value;
            else if (warnings)
                warnings->push_back(std::string(source) + " / " + (v != nullptr ? v->name : id) +
                                    ": 未適用（" +
                                    (v != nullptr ? error : "変数が削除されています。") + "）");
        }
    };
    apply(state.prefabDefaults, "Prefab");
    apply(state.overrides, "個別設定");
    return values;
}
bool VisualScriptComponent::CanEditInitialValues(std::string& error) const {
    const auto* scene = GetOwner() != nullptr ? GetOwner()->GetScene() : nullptr;
    if (scene && (scene->IsRuntimeUpdateEnabled() || scene->HasPendingDebugFrame())) {
        error = "再生・ノード停止中は初期設定を変更できません。";
        return false;
    }
    error.clear();
    return true;
}
bool VisualScriptComponent::SetInitialValue(const std::string& key,
                                            const VisualScriptParameterValue& value,
                                            std::string& error) {
    if (!CanEditInitialValues(error))
        return false;
    const auto* v = Variable(graph_, key);
    if (!v) {
        error = "変数がありません: " + key;
        return false;
    }
    const auto* scene = GetOwner() ? GetOwner()->GetScene() : nullptr;
    if (!Applied(*v, value, scene, error))
        return false;
    MigrateLegacyParameters();
    parameterState_.overrides[VisualScriptParameters::VariableId(*v)] = value;
    if (v->type == T::GameObject)
        objectReferences_[v->name] = value.objectId;
    error.clear();
    return true;
}
bool VisualScriptComponent::ResetInitialValue(const std::string& key, std::string& error) {
    if (!CanEditInitialValues(error))
        return false;
    MigrateLegacyParameters();
    const auto* v = Variable(graph_, key);
    const auto id = v ? VisualScriptParameters::VariableId(*v) : key;
    if (!parameterState_.overrides.contains(id)) {
        error = "個別設定がありません。";
        return false;
    }
    auto state = parameterState_;
    state.overrides.erase(id);
    return RestoreParameterState(state, error);
}
bool VisualScriptComponent::ResetInitialValues(std::string& error) {
    if (!CanEditInitialValues(error))
        return false;
    auto state = GetParameterState();
    state.overrides.clear();
    return RestoreParameterState(state, error);
}
void VisualScriptComponent::PromotePrefabParameters(const std::string& guid,
                                                    const std::string& fallbackBinding) {
    auto state = GetParameterState();
    for (const auto& [id, value] : state.overrides)
        state.prefabDefaults[id] = value;
    state.overrides.clear();
    state.prefabGuid = guid;
    if (state.bindingId.empty())
        state.bindingId = fallbackBinding;
    std::string ignored;
    RestoreParameterState(state, ignored);
}
std::string VisualScriptComponent::ParameterRevision() const {
    return VisualScriptAuthoring::TextRevision(
        scriptPath_ + "\n" + VisualScriptParameters::Serialize(GetParameterState()));
}
std::string VisualScriptComponent::ExportParameterContext() const {
    J root = Object(), state;
    std::string error;
    JsonParser(VisualScriptParameters::Serialize(GetParameterState())).Parse(state, error);
    root.object = {{"schemaVersion", Number(1)},
                   {"baseRevision", String(ParameterRevision())},
                   {"graphRevision", String(VisualScriptAuthoring::Revision(graph_))},
                   {"scriptPath", String(scriptPath_)},
                   {"state", state},
                   {"variables", Array()},
                   {"operations", Array()}};
    root.object["patchSchema"] = VisualScriptParameters::PatchSchema();
    const auto effective = ResolveInitialValues();
    for (const auto& v : graph_.GetVariables()) {
        J item = Object();
        item.object = {{"id", String(VisualScriptParameters::VariableId(v))},
                       {"name", String(v.name)},
                       {"type", String(VisualScriptGraph::GetValueTypeName(v.type))},
                       {"metadata", VisualScriptParameters::Metadata(v)},
                       {"effectiveValue", VisualScriptParameters::ValueJson(effective.at(v.name))}};
        root.object["variables"].array.push_back(item);
    }
    for (const auto* op : {"set_initial_value", "reset_initial_value", "reset_initial_values"})
        root.object["operations"].array.push_back(String(op));
    return Dump(root, true);
}
bool VisualScriptComponent::PreviewParameterPatch(const std::string& text,
                                                  ParameterPreview& preview,
                                                  std::string& error) const {
    preview = {};
    if (!CanEditInitialValues(error))
        return false;
    try {
        J root;
        if (!JsonParser(text).Parse(root, error))
            return false;
        Keys(root, {"schemaVersion", "baseRevision", "graphRevision", "operations"});
        if (Need(root, "schemaVersion").type != J::Type::Number ||
            Need(root, "schemaVersion").number != 1)
            throw std::runtime_error("Unsupported schemaVersion.");
        if (Text(Need(root, "baseRevision")) != ParameterRevision() ||
            Text(Need(root, "graphRevision")) != VisualScriptAuthoring::Revision(graph_))
            throw std::runtime_error(
                "個別設定またはグラフの版が変わっています。再度書き出してください。");
        const auto file = CheckGraphFile();
        if (file.status == GraphFileStatus::ReadError)
            throw std::runtime_error(file.message);
        const auto& operations = Need(root, "operations");
        if (operations.type != J::Type::Array || operations.array.size() > 1024)
            throw std::runtime_error("Expected up to 1024 operations.");
        ParameterPreview ready;
        ready.before = GetParameterState();
        ready.after = ready.before;
        ready.baseRevision = ParameterRevision();
        ready.graphRevision = VisualScriptAuthoring::Revision(graph_);
        ready.path = scriptPath_;
        ready.fileRevision = file.revision;
        for (const auto& op : operations.array) {
            const auto action = Text(Need(op, "op"));
            if (action == "reset_initial_values") {
                Keys(op, {"op"});
                ready.after.overrides.clear();
                ready.changes.push_back("全ての個別設定をリセット");
                continue;
            }
            if (action != "set_initial_value" && action != "reset_initial_value")
                throw std::runtime_error("Unknown parameter operation: " + action);
            Keys(op, action == "set_initial_value"
                         ? std::initializer_list<const char*>{"op", "variable", "value"}
                         : std::initializer_list<const char*>{"op", "variable"});
            const auto name = Text(Need(op, "variable"));
            const auto* variable = Variable(graph_, name);
            const auto id = variable ? VisualScriptParameters::VariableId(*variable) : name;
            if (action == "reset_initial_value") {
                if (!ready.after.overrides.erase(id))
                    throw std::runtime_error("個別設定がありません: " + name);
                ready.changes.push_back("リセット: " + name);
                continue;
            }
            if (!variable)
                throw std::runtime_error("変数がありません: " + name);
            VisualScriptParameterValue value;
            if (!VisualScriptParameters::ReadValue(variable->type, Need(op, "value"), value,
                                                   error) ||
                !Applied(*variable, value, GetOwner() ? GetOwner()->GetScene() : nullptr, error))
                throw std::runtime_error(error);
            ready.after.overrides[id] = value;
            ready.changes.push_back("変更: " + variable->name + " → " +
                                    Dump(VisualScriptParameters::ValueJson(value)));
        }
        ready.valid = true;
        preview = std::move(ready);
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
bool VisualScriptComponent::ApplyParameterPatch(const ParameterPreview& preview,
                                                std::string& error) {
    if (!CanEditInitialValues(error))
        return false;
    const auto file = CheckGraphFile();
    if (!preview.valid || preview.path != scriptPath_ ||
        preview.baseRevision != ParameterRevision() ||
        preview.graphRevision != VisualScriptAuthoring::Revision(graph_) ||
        file.status == GraphFileStatus::ReadError || preview.fileRevision != file.revision ||
        VisualScriptParameters::Serialize(preview.before) !=
            VisualScriptParameters::Serialize(GetParameterState())) {
        error = "プレビュー後に設定・グラフ・外部ファイルが変わりました。再度検証してください。";
        return false;
    }
    // Revalidate caller-owned previews; inherited/unknown retained data stays untouched.
    for (const auto& [id, value] : preview.after.overrides) {
        const auto old = preview.before.overrides.find(id);
        if (old != preview.before.overrides.end() &&
            VisualScriptJson::Dump(VisualScriptParameters::ValueJson(old->second)) ==
                VisualScriptJson::Dump(VisualScriptParameters::ValueJson(value)) &&
            old->second.type == value.type)
            continue;
        const auto* v = graph_.FindVariableById(id);
        if (!v || !Applied(*v, value, GetOwner() ? GetOwner()->GetScene() : nullptr, error)) {
            if (!v)
                error = "Unknown variable ID.";
            return false;
        }
    }
    if (VisualScriptParameters::Serialize({{},
                                           preview.before.prefabDefaults,
                                           preview.before.prefabGuid,
                                           preview.before.bindingId}) !=
        VisualScriptParameters::Serialize({{},
                                           preview.after.prefabDefaults,
                                           preview.after.prefabGuid,
                                           preview.after.bindingId})) {
        error = "個別設定APIでPrefabの継承元は変更できません。";
        return false;
    }
    return RestoreParameterState(preview.after, error);
}
