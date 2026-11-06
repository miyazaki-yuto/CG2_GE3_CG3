#pragma once
#include "VisualScriptGraph.h"
class AssetManager;
namespace Behaviors {
using Json = VisualScriptJson::JsonValue;
VisualScriptValueType PinType(const BehaviorParameter &p);
bool HasPin(const BehaviorParameter &p);
bool ValidateValue(const BehaviorParameter &p, const Json &value, std::string &error);
Json DefinitionSchema();
Json Write(const BehaviorDefinition &definition);
bool Read(const Json &value, BehaviorDefinition &definition, std::string &error);
std::vector<std::string> Validate(const VisualScriptGraph &document);
bool Resolve(const VisualScriptGraph &document, const VisualScriptNode &call, AssetManager *assets,
             BehaviorDefinition &definition, std::string &error);
bool SetOverride(VisualScriptGraph &graph, int call, const std::string &field, const Json &value,
                 std::string &error);
bool CopyLocal(VisualScriptGraph &document, int call, AssetManager *assets, std::string &error,
               const std::string &graphId = "main");
bool AddPreset(VisualScriptGraph &document, int preset, int &call, std::string &error);
void Synchronize(BehaviorDefinition &definition);
void RefreshCall(VisualScriptGraph &graph, int node, const BehaviorDefinition &definition);
bool PrepareRuntime(VisualScriptGraph &document, AssetManager *assets, std::string &error);
} // namespace Behaviors
