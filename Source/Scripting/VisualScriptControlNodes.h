#pragma once
#include "VisualScriptGraph.h"
namespace ControlNodes {
bool IsNode(VisualScriptNodeType type);
const char *Name(VisualScriptNodeType type);
const std::vector<VisualScriptPinDefinition> &Inputs(VisualScriptNodeType type);
const std::vector<VisualScriptPinDefinition> &
Outputs(VisualScriptNodeType type);
} // namespace ControlNodes
