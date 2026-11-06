#pragma once
#include "VisualScriptGraph.h"
#include <functional>
class VisualScriptComponent;
namespace CoauthorNodeUI {
bool Draw(VisualScriptComponent &, VisualScriptGraph &, VisualScriptNode &,
          float, const std::function<void(float)> &, std::string &assetRequest,
          std::string &error);
}
