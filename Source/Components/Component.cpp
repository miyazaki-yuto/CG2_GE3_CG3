#include "Component.h"
#include "VisualScriptParameters.h"
const std::string &Component::GetPrefabComponentId() const {
    if (prefabComponentId_.empty())
        prefabComponentId_ = VisualScriptParameters::NewId();
    return prefabComponentId_;
}
