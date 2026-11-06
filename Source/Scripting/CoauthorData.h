#pragma once
#include "VisualScriptParameters.h"
class AssetManager;
namespace Coauthor {
using Json = VisualScriptJson::JsonValue;
using Values = std::map<std::string, VisualScriptParameterValue>;
struct EventField {
  std::string id, name, description;
  VisualScriptValueType type = VisualScriptValueType::Float;
  bool required = false;
  VisualScriptParameterValue initial;
};
struct EventDefinition {
  std::string name, description;
  std::vector<EventField> fields;
};
struct Binding {
  std::string role = "self", componentId, kind = "variable", field,
              graph = "main", node, type = "Float", componentType;
};
struct GuideField {
  std::string id, label, description, category, unit;
  Binding target;
  bool required = false, hasRange = false;
  float minimum = 0, maximum = 100, step = .1f;
  Json recommended;
};
struct Requirement {
  std::string id, role = "self", component, description;
};
struct Guide {
  std::string name, description;
  std::vector<GuideField> fields;
  std::vector<Requirement> requirements;
  Json test = VisualScriptJson::Object(), lessons = VisualScriptJson::Array();
};
Json Parse(const std::string &text);
std::string Text(const Json &, const std::string &field,
                 const std::string &fallback = {});
bool Flag(const Json &, const std::string &field, bool fallback = false);
float Number(const Json &, const std::string &field, float fallback = 0);
Json BindingJson(const Binding &);
Binding ReadBinding(const Json &);
Json Write(const EventDefinition &);
bool Read(const Json &, EventDefinition &, std::string &);
Json Write(const Guide &);
bool Read(const Json &, Guide &, std::string &);
bool ValidateAsset(const std::string &text, const std::string &type,
                   std::string &error);
bool Load(AssetManager &, const std::string &guid, const std::string &type,
          Json &, std::string &error);
bool ValidatePayload(const EventDefinition &, const Values &, Values &resolved,
                     std::string &error);
void RefreshEventPins(VisualScriptGraph &, int, const EventDefinition &);
bool PrepareEvents(VisualScriptGraph &, AssetManager *, std::string &error);
} // namespace Coauthor
