#include "ScriptProperties.h"
#include "VisualScriptJson.h"
#include <charconv>
#include <cmath>
#include <limits>

namespace EngineAPI {
namespace {
bool Finite(float v) { return std::isfinite(v); }
bool Valid(const ScriptProperties::Value& value) {
    if (const auto* v = std::get_if<float>(&value)) { return Finite(*v); }
    if (const auto* v = std::get_if<Vector3>(&value)) { return Finite(v->x) && Finite(v->y) && Finite(v->z); }
    if (const auto* v = std::get_if<std::string>(&value)) { return v->size() <= 8192; }
    return true;
}
}
bool ScriptProperties::Set(const std::string& name, Value value) {
    if (name.empty() || name.size() > 128 || !Valid(value)) { return false; }
    const auto found = values_.find(name);
    if (found != values_.end() && found->second.index() != value.index()) { return false; }
    if (found == values_.end() && values_.size() >= 256) { return false; }
    values_[name] = std::move(value);
    return true;
}
bool ScriptProperties::MergeDefaults(const ScriptProperties& defaults, std::string& error) {
    ScriptProperties copy = *this;
    for (const auto& [name, value] : defaults.Values()) {
        const auto found = copy.values_.find(name);
        if (found != copy.values_.end()) {
            if (found->second.index() != value.index()) { error = "C++ script property type mismatch: " + name; return false; }
        } else if (!copy.Set(name, value)) { error = "C++ script property limit exceeded."; return false; }
    }
    *this = std::move(copy); error.clear(); return true;
}
std::string ScriptProperties::ToJson() const {
    using namespace VisualScriptJson;
    auto root = Object();
    for (const auto& [name, value] : values_) {
        JsonValue item;
        if (const auto* flag = std::get_if<bool>(&value)) { item = Boolean(*flag); }
        else if (const auto* scalar = std::get_if<float>(&value)) { item = Number(*scalar); }
        else if (const auto* vector = std::get_if<Vector3>(&value)) { item = Array(); item.array = {Number(vector->x), Number(vector->y), Number(vector->z)}; }
        else if (const auto* text = std::get_if<std::string>(&value)) { item = String(*text); }
        else { item = Object(); item.object["object"] = String(std::to_string(std::get<ObjectReference>(value).id)); }
        root.object[name] = std::move(item);
    }
    return Dump(root);
}
bool ScriptProperties::LoadJson(const std::string& json, std::string& error) {
    using namespace VisualScriptJson;
    JsonValue root;
    if (!JsonParser(json).Parse(root, error)) { return false; }
    if (root.type != JsonValue::Type::Object) { error = "C++ properties must be an object."; return false; }
    ScriptProperties parsed;
    const auto number = [](const JsonValue& v) { return v.type == JsonValue::Type::Number && std::isfinite(v.number) && std::abs(v.number) <= (std::numeric_limits<float>::max)(); };
    for (const auto& [name, item] : root.object) {
        Value value;
        if (item.type == JsonValue::Type::Boolean) { value = item.boolean; }
        else if (number(item)) { value = static_cast<float>(item.number); }
        else if (item.type == JsonValue::Type::String) { value = item.string; }
        else if (item.type == JsonValue::Type::Array && item.array.size() == 3 && number(item.array[0]) && number(item.array[1]) && number(item.array[2])) {
            value = Vector3{static_cast<float>(item.array[0].number), static_cast<float>(item.array[1].number), static_cast<float>(item.array[2].number)};
        } else if (item.type == JsonValue::Type::Object && item.object.size() == 1 && item.Find("object") != nullptr && item.Find("object")->type == JsonValue::Type::String) {
            const auto& text = item.Find("object")->string;
            uint64_t id = 0; const auto result = std::from_chars(text.data(), text.data() + text.size(), id);
            if (text.empty() || result.ec != std::errc{} || result.ptr != text.data() + text.size()) { error = "Invalid C++ object reference: " + name; return false; }
            value = ObjectReference{id};
        } else { error = "Invalid C++ script property: " + name; return false; }
        if (!parsed.Set(name, std::move(value))) { error = "Invalid C++ script property or limit: " + name; return false; }
    }
    *this = std::move(parsed); error.clear(); return true;
}
void ScriptProperties::RemapObjectReferences(const std::unordered_map<uint64_t, uint64_t>& ids) {
    for (auto& [name, value] : values_) {
        (void)name;
        if (auto* ref = std::get_if<ObjectReference>(&value)) { const auto found = ids.find(ref->id); ref->id = found == ids.end() ? 0 : found->second; }
    }
}
}
