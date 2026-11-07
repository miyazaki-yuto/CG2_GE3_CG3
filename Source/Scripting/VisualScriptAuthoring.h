#pragma once
#include "VisualScriptGraph.h"
#include "VisualScriptJson.h"
#include <map>

// Shared C++/AI tool authoring protocol; used by EngineAPI::VisualScriptEdit.
// Headless, deterministic authoring protocol. No runtime execution or ImGui dependency.
class VisualScriptAuthoring {
public:
    using Json = VisualScriptJson::JsonValue;
    enum class Field {
        Float,
        FloatB,
        Player,
        Vector,
        VectorB,
        VectorX,
        String,
        Boolean,
        Key,
        InputCode,
        LayerMask,
        MaterialBasis,
        MaterialSlot,
        MaterialImage,
        MaterialDuration,
        MaterialEasing,
        PostSetting,
        ActionBindings,
        BehaviorSetting,
        TypedEventSetting
    };
    struct Parameter {
        std::string id, displayName, description, valueType;
        Field field;
        double minimum = -3.402823466e38, maximum = 3.402823466e38;
    };
    struct Change { std::string kind, message; int nodeId = 0, linkId = 0; };
    struct Preview {
        VisualScriptGraph before, after;
        std::string baseRevision;
        std::string sourcePath, sourceFileRevision;
        std::vector<Change> changes;
        bool valid = false;
    };
    static std::vector<Parameter> GetParameters(VisualScriptNodeType type);
    static std::string GetPinName(VisualScriptNodeType type, VisualScriptGraph::PinDirection direction, int index);
    static bool ResolvePin(VisualScriptNodeType type, VisualScriptGraph::PinDirection direction, const std::string& name, int& index, std::string& error);
    static std::string GetPinName(const VisualScriptNode& node, VisualScriptGraph::PinDirection direction, int index);
    static bool ResolvePin(const VisualScriptNode& node, VisualScriptGraph::PinDirection direction, const std::string& name, int& index, std::string& error);
    static std::vector<std::string> ValidateFunctions(const VisualScriptGraph& document, bool semantic = true);
    static Json GetParameter(const VisualScriptNode& node, const Parameter& parameter);
    static bool SetParameter(VisualScriptNode& node, const std::string& name, const Json& value, std::string& error);
    static std::string ExportCatalog();
    static std::string ExportGraph(const VisualScriptGraph& graph);
    static std::string SerializeGraph(const VisualScriptGraph& graph, bool pretty = true);
    static bool DeserializeGraph(const std::string& json, VisualScriptGraph& result, std::string& error);
    static std::string Revision(const VisualScriptGraph& graph);
    static std::string TextRevision(const std::string& text);
    static std::vector<std::string> Validate(const VisualScriptGraph& graph, bool semantic = true);
    static std::vector<Change> Diff(const VisualScriptGraph& before, const VisualScriptGraph& after);
    static bool PreviewPatch(const VisualScriptGraph& graph, const std::string& json, Preview& preview, std::string& error);
    static bool Apply(VisualScriptGraph& graph, const Preview& preview, std::string& error);
    static bool ReadText(const std::string& path, std::string& text, std::string& error);
    static bool WriteText(const std::string& path, const std::string& text, std::string& error);
};
