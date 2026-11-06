#include "CoauthorData.h"
#include "AssetManager.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <cmath>
#include <set>
using namespace VisualScriptJson;
namespace Coauthor {
namespace {
void Require(bool ok, const std::string &message) {
  if (!ok)
    throw std::runtime_error(message);
}
const Json &Need(const Json &j, const std::string &key) {
  const auto *value = j.Find(key);
  if (!value)
    throw std::runtime_error("Missing field: " + key);
  return *value;
}
void Header(const Json &j, const char *format) {
  Require(j.type == Json::Type::Object && Text(j, "format") == format &&
              Number(j, "version") == 1,
          "Unsupported authoring asset format/version.");
}
bool Type(VisualScriptValueType type) {
  return type != VisualScriptValueType::Execution &&
         static_cast<int>(type) >= 1 && static_cast<int>(type) <= 4;
}
} // namespace
Json Parse(const std::string &text) {
  Json value;
  std::string error;
  if (!JsonParser(text).Parse(value, error))
    throw std::runtime_error(error);
  return value;
}
std::string Text(const Json &j, const std::string &field,
                 const std::string &fallback) {
  const auto *v = j.Find(field);
  if (!v)
    return fallback;
  Require(v->type == Json::Type::String && v->string.size() <= 8192,
          "Expected bounded string.");
  return v->string;
}
bool Flag(const Json &j, const std::string &field, bool fallback) {
  const auto *v = j.Find(field);
  if (!v)
    return fallback;
  Require(v->type == Json::Type::Boolean, "Expected boolean.");
  return v->boolean;
}
float Number(const Json &j, const std::string &field, float fallback) {
  const auto *v = j.Find(field);
  if (!v)
    return fallback;
  Require(v->type == Json::Type::Number && std::isfinite(v->number) &&
              std::abs(v->number) <= 3.402823466e38,
          "Expected finite number.");
  return static_cast<float>(v->number);
}
Json BindingJson(const Binding &b) {
  auto j = Object();
  j.object = {
      {"role", String(b.role)},   {"componentId", String(b.componentId)},
      {"kind", String(b.kind)},   {"field", String(b.field)},
      {"graph", String(b.graph)}, {"node", String(b.node)},
      {"type", String(b.type)},   {"componentType", String(b.componentType)}};
  return j;
}
Binding ReadBinding(const Json &j) {
  Require(j.type == Json::Type::Object, "Expected binding object.");
  Binding b;
  b.role = Text(j, "role", "self");
  b.componentId = Text(j, "componentId");
  b.kind = Text(j, "kind", "variable");
  b.field = Text(j, "field");
  b.graph = Text(j, "graph", "main");
  b.node = Text(j, "node");
  b.type = Text(j, "type", "Float");
  b.componentType = Text(j, "componentType");
  Require(!b.field.empty() && (b.kind == "variable" || b.kind == "behavior" ||
                               b.kind == "component"),
          "Invalid setting target.");
  return b;
}
Json Write(const EventDefinition &definition) {
  auto j = Object(), fields = Array();
  for (const auto &f : definition.fields) {
    auto v = Object();
    v.object = {{"id", String(f.id)},
                {"name", String(f.name)},
                {"description", String(f.description)},
                {"type", String(VisualScriptGraph::GetValueTypeName(f.type))},
                {"required", Boolean(f.required)},
                {"default", VisualScriptParameters::ValueJson(f.initial)}};
    fields.array.push_back(v);
  }
  j.object = {{"format", String("CG2Event")},
              {"version", VisualScriptJson::Number(1)},
              {"name", String(definition.name)},
              {"description", String(definition.description)},
              {"fields", fields}};
  return j;
}
bool Read(const Json &j, EventDefinition &result, std::string &error) {
  try {
    Header(j, "CG2Event");
    EventDefinition d;
    d.name = Text(j, "name");
    d.description = Text(j, "description");
    Require(!d.name.empty() && d.name.size() <= 128, "Event name is required.");
    const auto &entries = Need(j, "fields");
    Require(entries.type == Json::Type::Array && entries.array.size() <= 16,
            "Maximum 16 event fields.");
    std::set<std::string> ids, names;
    for (const auto &item : entries.array) {
      EventField f;
      f.id = Text(item, "id");
      f.name = Text(item, "name");
      f.description = Text(item, "description");
      f.required = Flag(item, "required");
      Require(!f.id.empty() && f.id.size() <= 128 && ids.insert(f.id).second &&
                  !f.name.empty() && names.insert(f.name).second,
              "Duplicate/invalid event field ID/name.");
      Require(
          VisualScriptGraph::TryParseValueType(Text(item, "type"), f.type) &&
              Type(f.type),
          "Unsupported event type.");
      Require(VisualScriptParameters::ReadValue(f.type, Need(item, "default"),
                                                f.initial, error),
              error);
      Require(f.type != VisualScriptValueType::GameObject ||
                  f.initial.objectId == 0,
              "Event definitions cannot contain scene object IDs.");
      d.fields.push_back(f);
    }
    result = std::move(d);
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
Json Write(const Guide &g) {
  auto fields = Array(), requirements = Array(), j = Object();
  for (const auto &f : g.fields) {
    auto v = Object();
    v.object = {{"id", String(f.id)},
                {"label", String(f.label)},
                {"description", String(f.description)},
                {"category", String(f.category)},
                {"unit", String(f.unit)},
                {"target", BindingJson(f.target)},
                {"required", Boolean(f.required)},
                {"hasRange", Boolean(f.hasRange)},
                {"minimum", VisualScriptJson::Number(f.minimum)},
                {"maximum", VisualScriptJson::Number(f.maximum)},
                {"step", VisualScriptJson::Number(f.step)},
                {"recommended", f.recommended}};
    fields.array.push_back(v);
  }
  for (const auto &r : g.requirements) {
    auto v = Object();
    v.object = {{"id", String(r.id)},
                {"role", String(r.role)},
                {"component", String(r.component)},
                {"description", String(r.description)}};
    requirements.array.push_back(v);
  }
  j.object = {{"format", String("CG2AssetGuide")},
              {"version", VisualScriptJson::Number(1)},
              {"name", String(g.name)},
              {"description", String(g.description)},
              {"fields", fields},
              {"requirements", requirements},
              {"test", g.test},
              {"lessons", g.lessons}};
  return j;
}
bool Read(const Json &j, Guide &result, std::string &error) {
  try {
    Header(j, "CG2AssetGuide");
    Guide g;
    g.name = Text(j, "name");
    g.description = Text(j, "description");
    Require(!g.name.empty() && g.name.size() <= 128, "Guide name is required.");
    std::set<std::string> ids;
    const auto &fields = Need(j, "fields");
    Require(fields.type == Json::Type::Array && fields.array.size() <= 128,
            "Maximum 128 settings.");
    for (const auto &v : fields.array) {
      GuideField f;
      f.id = Text(v, "id");
      f.label = Text(v, "label");
      f.description = Text(v, "description");
      f.category = Text(v, "category");
      f.unit = Text(v, "unit");
      f.target = ReadBinding(Need(v, "target"));
      f.required = Flag(v, "required");
      f.hasRange = Flag(v, "hasRange");
      f.minimum = Number(v, "minimum");
      f.maximum = Number(v, "maximum", 100);
      f.step = Number(v, "step", .1f);
      Require(!f.id.empty() && f.id.size() <= 128 && ids.insert(f.id).second &&
                  !f.label.empty() && f.step > 0 && f.minimum <= f.maximum,
              "Invalid guide setting metadata.");
      if (const auto *recommended = v.Find("recommended"))
        f.recommended = *recommended;
      g.fields.push_back(f);
    }
    const auto &requirements = Need(j, "requirements");
    Require(requirements.type == Json::Type::Array &&
                requirements.array.size() <= 32,
            "Maximum 32 requirements.");
    for (const auto &v : requirements.array) {
      Requirement r;
      r.id = Text(v, "id");
      r.role = Text(v, "role", "self");
      r.component = Text(v, "component");
      r.description = Text(v, "description");
      Require(!r.id.empty() && ids.insert(r.id).second && !r.component.empty(),
              "Invalid guide requirement.");
      g.requirements.push_back(r);
    }
    if (const auto *v = j.Find("test"))
      g.test = *v;
    if (const auto *v = j.Find("lessons")) {
      Require(v->type == Json::Type::Array && v->array.size() <= 128,
              "Maximum 128 lessons.");
      g.lessons = *v;
    }
    result = std::move(g);
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
bool ValidateAsset(const std::string &text, const std::string &type,
                   std::string &error) {
  try {
    const auto j = Parse(text);
    if (type == "AssetGuide") {
      Guide g;
      return Read(j, g, error);
    }
    if (type == "Event") {
      EventDefinition d;
      return Read(j, d, error);
    }
    if (type == "TuningPreset") {
      Header(j, "CG2TuningPreset");
      const auto &values = Need(j, "values");
      Require(values.type == Json::Type::Object && values.object.size() <= 128,
              "Invalid tuning preset values.");
    } else if (type == "Starter") {
      Header(j, "CG2Starter");
      const auto &entries = Need(j, "assets");
      Require(entries.type == Json::Type::Array && entries.array.size() <= 1024,
              "Invalid starter asset list.");
      for (const auto &v : entries.array)
        Require(!Text(v, "guid").empty(), "Missing starter dependency GUID.");
    } else
      throw std::runtime_error("Unknown authoring asset type.");
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
bool Load(AssetManager &assets, const std::string &guid,
          const std::string &type, Json &j, std::string &error) {
  try {
    const auto *info = assets.FindAsset(guid);
    Require(info && AssetManager::TypeName(info->type) == type,
            "Asset is missing or has the wrong type.");
    std::string text;
    if (!VisualScriptAuthoring::ReadText(info->filePath, text, error) ||
        !ValidateAsset(text, type, error))
      return false;
    j = Parse(text);
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
bool ValidatePayload(const EventDefinition &d, const Values &supplied,
                     Values &result, std::string &error) {
  result.clear();
  for (const auto &[id, value] : supplied) {
    auto f = std::find_if(d.fields.begin(), d.fields.end(),
                          [&](const auto &f) { return f.id == id; });
    if (f == d.fields.end() || f->type != value.type) {
      error = "イベント項目が削除されたか型が変わっています: " + id;
      return false;
    }
  }
  for (const auto &f : d.fields) {
    auto v = supplied.find(f.id);
    if (v == supplied.end() && f.required) {
      error = "イベントの必須項目がありません: " + f.name;
      return false;
    }
    auto value = v == supplied.end() ? f.initial : v->second;
    VisualScriptVariable variable;
    variable.name = f.name;
    variable.type = f.type;
    if (!VisualScriptParameters::ValidateValue(variable, value, error))
      return false;
    result[f.id] = value;
  }
  error.clear();
  return true;
}
void RefreshEventPins(VisualScriptGraph &graph, int id,
                      const EventDefinition &d) {
  auto *node = graph.FindNode(id);
  if (!node)
    return;
  const bool receive = node->type == VisualScriptNodeType::EventTyped;
  const auto old = receive ? node->functionOutputs : node->functionInputs;
  const auto links = graph.GetLinks();
  for (const auto &l : links)
    if ((receive && l.sourceNodeId == id && l.sourcePinIndex > 0) ||
        (!receive && l.targetNodeId == id && l.targetPinIndex >= 2))
      graph.RemoveLink(l.id);
  std::vector<VisualScriptFunctionPort> ports;
  for (const auto &f : d.fields) {
    VisualScriptFunctionPort p;
    p.id = f.id;
    p.name = f.name;
    p.type = f.type;
    ports.push_back(p);
  }
  if (receive)
    node->functionOutputs = ports;
  else
    node->functionInputs = ports;
  node->name = (receive ? "受信: " : "送信: ") + d.name;
  for (const auto &link : links) {
    const int index =
        receive ? link.sourcePinIndex - 1 : link.targetPinIndex - 2;
    if (index < 0 || index >= static_cast<int>(old.size()) ||
        (receive ? link.sourceNodeId : link.targetNodeId) != id)
      continue;
    const auto port =
        std::find_if(ports.begin(), ports.end(), [&](const auto &p) {
          return p.id == old[index].id && p.type == old[index].type;
        });
    if (port == ports.end()) {
      node->stringValue =
          "未適用の接続: 削除・型変更された項目「" + old[index].name + "」 (" +
          old[index].id + ")。接続先ノード #" +
          std::to_string(receive ? link.targetNodeId : link.sourceNodeId) +
          " を確認してください。";
      continue;
    }
    const int next = static_cast<int>(port - ports.begin()) + (receive ? 1 : 2);
    graph.Connect(
        receive ? id : link.sourceNodeId, receive ? next : link.sourcePinIndex,
        receive ? link.targetNodeId : id, receive ? link.targetPinIndex : next);
  }
}
bool PrepareEvents(VisualScriptGraph &document, AssetManager *assets,
                   std::string &error) {
  if (!assets) {
    for (const auto &n : document.GetNodes())
      if (n.type == VisualScriptNodeType::EventTyped ||
          n.type == VisualScriptNodeType::SendTyped) {
        error = "Event assets need AssetManager.";
        return false;
      }
    return true;
  }
  const auto sync = [&](auto &&self, VisualScriptGraph &graph) -> bool {
    for (auto &node : graph.GetNodes())
      if (node.type == VisualScriptNodeType::EventTyped ||
          node.type == VisualScriptNodeType::SendTyped) {
        Json j;
        EventDefinition d;
        if (!Load(*assets, node.eventAsset, "Event", j, error) ||
            !Read(j, d, error))
          return false;
        RefreshEventPins(graph, node.id, d);
      }
    for (auto &d : graph.GetBehaviors())
      if (!self(self, d.graph))
        return false;
    for (auto &f : graph.GetFunctions())
      if (!self(self, f.graph))
        return false;
    return true;
  };
  return sync(sync, document);
}
} // namespace Coauthor
