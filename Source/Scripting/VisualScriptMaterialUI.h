#pragma once
#include "VisualScriptGraph.h"
#include <functional>
class AssetManager;
class ModelRendererComponent;
bool DrawMaterialNode(VisualScriptNode& node, AssetManager* assets, ModelRendererComponent* owner,
                      float width, const std::function<void(float)>& row,
                      VisualScriptGraph* graph = nullptr, int mode = 2,
                      std::string* hint = nullptr);
