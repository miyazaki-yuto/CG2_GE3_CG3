#include "VisualScriptParameters.h"
#include <Windows.h>
#include <objbase.h>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string_view>
#include <stdexcept>
#pragma comment(lib, "ole32.lib")

VisualScriptParameterValue VisualScriptParameterValue::Float(float value) {
    VisualScriptParameterValue v;
    v.number = value;
    return v;
}
VisualScriptParameterValue VisualScriptParameterValue::Boolean(bool value) {
    VisualScriptParameterValue v;
    v.type = VisualScriptValueType::Boolean;
    v.boolean = value;
    return v;
}
VisualScriptParameterValue VisualScriptParameterValue::Vector(const Vector3& value) {
    VisualScriptParameterValue v;
    v.type = VisualScriptValueType::Vector3;
    v.vector = value;
    return v;
}
VisualScriptParameterValue VisualScriptParameterValue::Object(uint64_t id) {
    VisualScriptParameterValue v;
    v.type = VisualScriptValueType::GameObject;
    v.objectId = id;
    return v;
}

namespace VisualScriptParameters {
using namespace VisualScriptJson;
using T = VisualScriptValueType;
using J = JsonValue;
namespace {
bool Finite(float n) {
    return std::isfinite(n);
}
float NumberOf(const J& j) {
    if (j.type != J::Type::Number || !std::isfinite(j.number) ||
        std::abs(j.number) > (std::numeric_limits<float>::max)())
        throw std::runtime_error("有限なfloatが必要です。");
    return static_cast<float>(j.number);
}
void Keys(const J& j, std::initializer_list<const char*> keys) {
    if (j.type != J::Type::Object)
        throw std::runtime_error("JSON objectが必要です。");
    for (const auto& [k, v] : j.object) {
        (void)v;
        bool found = false;
        for (const char* name : keys)
            found = found || k == name;
        if (!found)
            throw std::runtime_error("Unknown parameter field: " + k);
    }
}
const J& Need(const J& j, const char* key) {
    const auto* field = j.Find(key);
    if (!field)
        throw std::runtime_error(std::string("Missing parameter field: ") + key);
    return *field;
}
std::string Text(const J& j, size_t max = 128) {
    if (j.type != J::Type::String || j.string.size() > max)
        throw std::runtime_error("設定文字列が不正です。");
    return j.string;
}
J MapJson(const VisualScriptParameterMap& values) {
    J result = Array();
    for (const auto& [id, value] : values) {
        J item = Object();
        item.object = {{"id", String(id)},
                       {"type", String(VisualScriptGraph::GetValueTypeName(value.type))},
                       {"value", ValueJson(value)}};
        result.array.push_back(item);
    }
    return result;
}
VisualScriptParameterMap ReadMap(const J& json) {
    if (json.type != J::Type::Array || json.array.size() > 1024)
        throw std::runtime_error("個別設定は1024件までです。");
    VisualScriptParameterMap values;
    for (const auto& item : json.array) {
        Keys(item, {"id", "type", "value"});
        const auto id = Text(Need(item, "id"), 8192);
        T type = T::Float;
        VisualScriptParameterValue value;
        std::string error;
        if (id.empty() || values.contains(id) ||
            !VisualScriptGraph::TryParseValueType(Text(Need(item, "type")), type) ||
            type == T::Execution || !ReadValue(type, Need(item, "value"), value, error))
            throw std::runtime_error(error.empty() ? "Invalid or duplicate parameter." : error);
        values[id] = value;
    }
    return values;
}
} // namespace
std::string NewId() {
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid)))
        throw std::runtime_error("Cannot create variable ID.");
    wchar_t buffer[40]{};
    StringFromGUID2(guid, buffer, 40);
    std::string id;
    for (int i = 1; i < 37; ++i)
        id.push_back(static_cast<char>(buffer[i]));
    return id;
}
std::string LegacyId(const std::string& seed, const std::string& name) {
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char ch : seed + ":" + name) {
        hash ^= ch;
        hash *= 1099511628211ull;
    }
    std::ostringstream text;
    text << "legacy-" << std::hex << std::setw(16) << std::setfill('0') << hash;
    return text.str();
}
std::string VariableId(const VisualScriptVariable& v) {
    return v.id.empty() ? LegacyId("native-variable", v.name) : v.id;
}
VisualScriptParameterValue DefaultValue(const VisualScriptVariable& v) {
    switch (v.type) {
    case T::Boolean:
        return VisualScriptParameterValue::Boolean(v.boolValue);
    case T::Vector3:
        return VisualScriptParameterValue::Vector(v.vectorValue);
    case T::GameObject:
        return VisualScriptParameterValue::Object(0);
    default:
        return VisualScriptParameterValue::Float(v.floatValue);
    }
}
bool ValidateValue(const VisualScriptVariable& variable, const VisualScriptParameterValue& value,
                   std::string& error) {
    if (variable.type != value.type) {
        error = "変数の型が変更されています。";
        return false;
    }
    if ((value.type == T::Float && !Finite(value.number)) ||
        (value.type == T::Vector3 &&
         (!Finite(value.vector.x) || !Finite(value.vector.y) || !Finite(value.vector.z)))) {
        error = "値は有限な数値にしてください。";
        return false;
    }
    if (value.type == T::Float && variable.metadata.hasRange &&
        (value.number < variable.metadata.minimum || value.number > variable.metadata.maximum)) {
        error = "公開変数の最小値・最大値の範囲外です。";
        return false;
    }
    error.clear();
    return true;
}
bool ValidateDefinition(const VisualScriptVariable& v, std::string& error) {
    const auto& m = v.metadata;
    if (v.id.size() > 128 || v.name.empty() || v.name.size() > 128 || m.displayName.size() > 128 ||
        m.description.size() > 2048 || m.category.size() > 128 || !Finite(m.step) || m.step <= 0 ||
        !Finite(m.minimum) || !Finite(m.maximum) ||
        (m.hasRange && (v.type != T::Float || m.minimum > m.maximum))) {
        error = "変数の公開情報・範囲・編集刻みが不正です。";
        return false;
    }
    return ValidateValue(v, DefaultValue(v), error);
}
J Metadata(const VisualScriptVariable& v) {
    const auto& m = v.metadata;
    J j = Object();
    j.object = {{"exposed", Boolean(m.exposed)},        {"displayName", String(m.displayName)},
                {"description", String(m.description)}, {"category", String(m.category)},
                {"hasRange", Boolean(m.hasRange)},      {"minimum", Number(m.minimum)},
                {"maximum", Number(m.maximum)},         {"step", Number(m.step)}};
    return j;
}
bool ReadMetadata(VisualScriptVariable& variable, const J& j, std::string& error) {
    try {
        Keys(j, {"exposed", "displayName", "description", "category", "hasRange", "minimum",
                 "maximum", "step"});
        auto copy = variable;
        auto& m = copy.metadata;
        for (const auto* key : {"exposed", "hasRange"})
            if (const auto* field = j.Find(key)) {
                if (field->type != J::Type::Boolean)
                    throw std::runtime_error("公開設定にはboolが必要です。");
                if (std::string_view(key) == "exposed")
                    m.exposed = field->boolean;
                else
                    m.hasRange = field->boolean;
            }
        if (const auto* field = j.Find("displayName"))
            m.displayName = Text(*field);
        if (const auto* field = j.Find("description"))
            m.description = Text(*field, 2048);
        if (const auto* field = j.Find("category"))
            m.category = Text(*field);
        if (const auto* field = j.Find("minimum"))
            m.minimum = NumberOf(*field);
        if (const auto* field = j.Find("maximum"))
            m.maximum = NumberOf(*field);
        if (const auto* field = j.Find("step"))
            m.step = NumberOf(*field);
        auto structural = copy;
        if (structural.type == T::Float && structural.metadata.hasRange)
            structural.floatValue = structural.metadata.minimum;
        if (!ValidateDefinition(structural, error))
            return false;
        variable = std::move(copy);
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
J ValueJson(const VisualScriptParameterValue& v) {
    switch (v.type) {
    case T::Boolean:
        return Boolean(v.boolean);
    case T::Vector3: {
        J j = Array();
        j.array = {Number(v.vector.x), Number(v.vector.y), Number(v.vector.z)};
        return j;
    }
    case T::GameObject:
        return v.objectId == 0 ? J{} : String(std::to_string(v.objectId));
    default:
        return Number(v.number);
    }
}
bool ReadValue(T type, const J& j, VisualScriptParameterValue& value, std::string& error) {
    try {
        VisualScriptParameterValue v;
        v.type = type;
        if (type == T::Boolean) {
            if (j.type != J::Type::Boolean)
                throw std::runtime_error("boolが必要です。");
            v.boolean = j.boolean;
        } else if (type == T::Float)
            v.number = NumberOf(j);
        else if (type == T::Vector3) {
            if (j.type != J::Type::Array || j.array.size() != 3)
                throw std::runtime_error("[X,Y,Z]が必要です。");
            v.vector = {NumberOf(j.array[0]), NumberOf(j.array[1]), NumberOf(j.array[2])};
        } else if (type == T::GameObject) {
            if (j.type == J::Type::Null)
                v.objectId = 0;
            else {
                const auto id = Text(j, 20);
                if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
                    throw std::runtime_error(
                        "GameObject IDには10進文字列かnullを指定してください。");
                v.objectId = std::stoull(id);
            }
        } else
            throw std::runtime_error("Unsupported variable type.");
        value = v;
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
std::string Serialize(const VisualScriptParameterState& state) {
    J j = Object();
    j.object = {{"version", Number(1)},
                {"overrides", MapJson(state.overrides)},
                {"prefabDefaults", MapJson(state.prefabDefaults)},
                {"prefabGuid", String(state.prefabGuid)},
                {"bindingId", String(state.bindingId)}};
    return Dump(j);
}
bool Deserialize(const std::string& text, VisualScriptParameterState& state, std::string& error) {
    try {
        J j;
        if (!JsonParser(text).Parse(j, error))
            return false;
        Keys(j, {"version", "overrides", "prefabDefaults", "prefabGuid", "bindingId"});
        if (NumberOf(Need(j, "version")) != 1)
            throw std::runtime_error("Unknown parameter state version.");
        VisualScriptParameterState copy;
        copy.overrides = ReadMap(Need(j, "overrides"));
        copy.prefabDefaults = ReadMap(Need(j, "prefabDefaults"));
        copy.prefabGuid = Text(Need(j, "prefabGuid"));
        copy.bindingId = Text(Need(j, "bindingId"));
        state = std::move(copy);
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}
void Remap(VisualScriptParameterMap& values, const std::unordered_map<uint64_t, uint64_t>& ids) {
    for (auto& [name, value] : values) {
        (void)name;
        if (value.type != T::GameObject)
            continue;
        const auto it = ids.find(value.objectId);
        value.objectId = it != ids.end() ? it->second : 0;
    }
}
J PatchSchema() {
    J schema;
    std::string error;
    JsonParser(
        R"schema({"$schema":"https://json-schema.org/draft/2020-12/schema","title":"VisualScriptInitialParameterPatch","type":"object","additionalProperties":false,"required":["schemaVersion","baseRevision","graphRevision","operations"],"properties":{"schemaVersion":{"const":1},"baseRevision":{"type":"string","pattern":"^fnv1a64:[0-9a-f]{16}$"},"graphRevision":{"type":"string","pattern":"^fnv1a64:[0-9a-f]{16}$"},"operations":{"type":"array","maxItems":1024,"items":{"oneOf":[{"type":"object","additionalProperties":false,"required":["op","variable","value"],"properties":{"op":{"const":"set_initial_value"},"variable":{"type":"string","minLength":1,"maxLength":128},"value":{"oneOf":[{"type":"boolean"},{"type":"number"},{"type":"array","minItems":3,"maxItems":3,"items":{"type":"number"}},{"type":"string","pattern":"^[0-9]{1,20}$"},{"type":"null"}]}}},{"type":"object","additionalProperties":false,"required":["op","variable"],"properties":{"op":{"const":"reset_initial_value"},"variable":{"type":"string","minLength":1,"maxLength":128}}},{"type":"object","additionalProperties":false,"required":["op"],"properties":{"op":{"const":"reset_initial_values"}}}]}}}})schema")
        .Parse(schema, error);
    return schema;
}

} // namespace VisualScriptParameters
