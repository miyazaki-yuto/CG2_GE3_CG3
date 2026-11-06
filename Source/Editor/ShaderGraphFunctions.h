#pragma once
#include "ShaderGraphEditor.h"
#include "VisualScriptJson.h"
namespace ShaderGraphFunctions {
void SerializeNode(const ShaderGraphEditor::Node& node, VisualScriptJson::JsonValue& json);
bool LoadNode(ShaderGraphEditor::Node& node, const VisualScriptJson::JsonValue& json,
              std::string& error);
} // namespace ShaderGraphFunctions
