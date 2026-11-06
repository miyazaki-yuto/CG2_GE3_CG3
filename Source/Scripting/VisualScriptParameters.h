#pragma once
#include "VisualScriptGraph.h"
#include "VisualScriptJson.h"
#include <map>
#include <string>
#include <unordered_map>

// Authored values never store a live pointer or a runtime variable snapshot.
struct VisualScriptParameterValue {
    VisualScriptValueType type = VisualScriptValueType::Float;
    bool boolean = false;
    float number = 0;
    Vector3 vector{};
    uint64_t objectId = 0;
    static VisualScriptParameterValue Float(float value);
    static VisualScriptParameterValue Boolean(bool value);
    static VisualScriptParameterValue Vector(const Vector3& value);
    static VisualScriptParameterValue Object(uint64_t id);
};
using VisualScriptParameterMap = std::map<std::string, VisualScriptParameterValue>;

struct VisualScriptParameterState {
    VisualScriptParameterMap overrides, prefabDefaults;
    std::string prefabGuid, bindingId;
};

namespace VisualScriptParameters {
std::string NewId();
std::string LegacyId(const std::string& seed, const std::string& name);
std::string VariableId(const VisualScriptVariable& variable);
VisualScriptParameterValue DefaultValue(const VisualScriptVariable& variable);
bool ValidateDefinition(const VisualScriptVariable& variable, std::string& error);
bool ValidateValue(const VisualScriptVariable& variable, const VisualScriptParameterValue& value,
                   std::string& error);
VisualScriptJson::JsonValue Metadata(const VisualScriptVariable& variable);
VisualScriptJson::JsonValue PatchSchema();
bool ReadMetadata(VisualScriptVariable& variable, const VisualScriptJson::JsonValue& json,
                  std::string& error);
VisualScriptJson::JsonValue ValueJson(const VisualScriptParameterValue& value);
bool ReadValue(VisualScriptValueType type, const VisualScriptJson::JsonValue& json,
               VisualScriptParameterValue& value, std::string& error);
std::string Serialize(const VisualScriptParameterState& state);
bool Deserialize(const std::string& text, VisualScriptParameterState& state, std::string& error);
void Remap(VisualScriptParameterMap& values, const std::unordered_map<uint64_t, uint64_t>& ids);
} // namespace VisualScriptParameters
