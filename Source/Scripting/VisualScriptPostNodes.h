#pragma once
#include "VisualScriptAuthoring.h"
#include <functional>
class AssetManager;
namespace PostNodes {
bool IsNode(VisualScriptNodeType type);
bool IsGet(VisualScriptNodeType type);
bool IsLatent(VisualScriptNodeType type);
const char* Name(VisualScriptNodeType type);
const std::vector<VisualScriptPinDefinition>& Inputs(VisualScriptNodeType type);
const std::vector<VisualScriptPinDefinition>& Outputs(VisualScriptNodeType type);
std::string PinName(VisualScriptNodeType type, bool output, int index);
std::vector<VisualScriptAuthoring::Parameter> Parameters(VisualScriptNodeType type);
VisualScriptJson::JsonValue Get(const VisualScriptNode& node, const std::string& key);
bool Set(VisualScriptNode& node, const std::string& key, const VisualScriptJson::JsonValue& value,
         std::string& error);
VisualScriptJson::JsonValue Write(const VisualScriptNode& node);
bool Read(VisualScriptNode& node, const VisualScriptJson::JsonValue& json, std::string& error);
bool Draw(VisualScriptNode& node, AssetManager* assets, float width,
          const std::function<void(float)>& row, int mode = 2);
} // namespace PostNodes
