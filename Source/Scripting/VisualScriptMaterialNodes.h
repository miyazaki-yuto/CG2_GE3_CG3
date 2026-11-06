#pragma once
#include "VisualScriptGraph.h"
#include "ShaderManager.h"
namespace MaterialNodes {
bool IsNode(VisualScriptNodeType type);
bool IsSetter(VisualScriptNodeType type);
// Changes the selected field atomically; incompatible existing value wires are retained.
bool SelectParameter(VisualScriptGraph& graph, int node, const ShaderParameterDefinition& field,
                     std::string& error);
bool ConnectBrightness(VisualScriptGraph& graph, int source, int output, int target, int input,
                       std::string& error);
const char* FriendlyName(VisualScriptNodeType type);
bool IsGet(VisualScriptNodeType type);
bool IsTween(VisualScriptNodeType type);
ShaderParameterType ValueType(VisualScriptNodeType type);
const std::vector<VisualScriptPinDefinition>& Inputs(VisualScriptNodeType type);
const std::vector<VisualScriptPinDefinition>& Outputs(VisualScriptNodeType type);
} // namespace MaterialNodes
