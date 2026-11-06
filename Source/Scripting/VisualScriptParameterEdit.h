#pragma once
#include "VisualScriptComponent.h"
namespace EngineAPI {
class VisualScriptParameterEdit {
public:
    explicit VisualScriptParameterEdit(const VisualScriptComponent& component) {
        using namespace VisualScriptJson;
        patch_ = Object();
        patch_.object = {
            {"schemaVersion", Number(1)},
            {"baseRevision", String(component.ParameterRevision())},
            {"graphRevision", String(VisualScriptAuthoring::Revision(component.GetGraph()))},
            {"operations", Array()}};
    }
    VisualScriptParameterEdit& Set(const std::string& variable,
                                   const VisualScriptParameterValue& value) {
        using namespace VisualScriptJson;
        auto op = Object();
        op.object = {{"op", String("set_initial_value")},
                     {"variable", String(variable)},
                     {"value", VisualScriptParameters::ValueJson(value)}};
        patch_.object["operations"].array.push_back(op);
        return *this;
    }
    VisualScriptParameterEdit& Reset(const std::string& variable) {
        using namespace VisualScriptJson;
        auto op = Object();
        op.object = {{"op", String("reset_initial_value")}, {"variable", String(variable)}};
        patch_.object["operations"].array.push_back(op);
        return *this;
    }
    VisualScriptParameterEdit& ResetAll() {
        using namespace VisualScriptJson;
        auto op = Object();
        op.object = {{"op", String("reset_initial_values")}};
        patch_.object["operations"].array.push_back(op);
        return *this;
    }
    std::string ToJson() const {
        return VisualScriptJson::Dump(patch_, true);
    }
    bool Preview(const VisualScriptComponent& component,
                 VisualScriptComponent::ParameterPreview& preview, std::string& error) const {
        return component.PreviewParameterPatch(ToJson(), preview, error);
    }
    bool Apply(VisualScriptComponent& component, std::string& error) const {
        VisualScriptComponent::ParameterPreview preview;
        return Preview(component, preview, error) && component.ApplyParameterPatch(preview, error);
    }

private:
    VisualScriptJson::JsonValue patch_;
};
} // namespace EngineAPI
