#pragma once
#include "VisualScriptComponent.h"
#include <variant>

namespace EngineAPI {
// C++ builder for the shared authoring protocol. JSON is an interchange format,
// not a second implementation of graph editing or validation.
class VisualScriptEdit {
public:
    using Json = VisualScriptAuthoring::Json;
    using Node = std::variant<int, std::string>;
    struct Pin { Node node; std::string name; };
    explicit VisualScriptEdit(const VisualScriptGraph& graph);
    explicit VisualScriptEdit(const VisualScriptComponent& component) : VisualScriptEdit(component.GetGraph()) {}
    static Json Value(bool value);
    static Json Value(float value);
    static Json Value(double value);
    static Json Value(int value);
    static Json Value(const std::string& value);
    static Json Value(const char* value) { return Value(std::string(value)); }
    static Json Value(const Vector3& value);
    static Json Null() { return {}; }
    VisualScriptEdit& AddNode(const std::string& ref, VisualScriptNodeType type);
    VisualScriptEdit& RemoveNode(Node node);
    VisualScriptEdit& Rename(Node node, const std::string& name);
    VisualScriptEdit& Position(Node node, float x, float y);
    VisualScriptEdit& Set(Node node, const std::string& parameter, Json value);
    template<class T> VisualScriptEdit& Set(Node node, const std::string& parameter, const T& value) { return Set(std::move(node), parameter, Value(value)); }
    VisualScriptEdit& Connect(Pin from, Pin to, bool replace = false);
    VisualScriptEdit& Disconnect(Pin input);
    VisualScriptEdit& RemoveLink(int id);
    VisualScriptEdit& AddVariable(const std::string& name, VisualScriptValueType type, Json value);
    VisualScriptEdit& SetVariable(const std::string& name, Json value);
    VisualScriptEdit& ConfigureVariable(const std::string& name, const Json& metadata);
    VisualScriptEdit& RenameVariable(const std::string& name, const std::string& newName);
    VisualScriptEdit& RemoveVariable(const std::string& name);
    // Frame references use the same int/string representation in a separate namespace.
    VisualScriptEdit& AddCommentFrame(const std::string& ref, const std::string& title, float x = 40, float y = 40);
    VisualScriptEdit& SetCommentFrame(Node frame, const Json& fields);
    VisualScriptEdit& SetGroupMembers(Node frame, const std::vector<Node>& nodes);
    VisualScriptEdit& RemoveCommentFrame(Node frame);
    VisualScriptEdit& InGraph(const std::string& graph = "main") { graph_=graph; return *this; }
    VisualScriptEdit& AddFunction(const std::string& ref, const std::string& name, bool pure = false, bool subgraph = false);
    VisualScriptEdit& ConfigureFunction(const std::string& function, const Json& fields);
    VisualScriptEdit& RemoveFunction(const std::string& function);
    VisualScriptEdit& Call(const std::string& ref, const std::string& function);
    VisualScriptEdit& ConfigureEvent(Node node,const std::string& asset,const Coauthor::EventDefinition&);
    VisualScriptEdit& DefineBehavior(const BehaviorDefinition& definition);
    VisualScriptEdit& CallBehavior(const std::string& ref,const std::string& definition,const std::string& asset = {});
    VisualScriptEdit& RemoveBehavior(const std::string& definition);
    VisualScriptEdit& VariableScope(Node node, bool componentVariable);
    VisualScriptEdit& ExtractFunction(const std::string& ref, const std::string& name, const std::vector<Node>& nodes, bool subgraph = false);
    static Json Port(const std::string& id, const std::string& name, VisualScriptValueType type);
    std::string ToJson() const;
    bool Preview(const VisualScriptGraph& graph, VisualScriptAuthoring::Preview& preview, std::string& error) const;
    bool Preview(VisualScriptComponent& component, VisualScriptAuthoring::Preview& preview) const;
    // Detached graphs have no editor history. For editor Undo, import ToJson()
    // in the shared editing panel and use its Preview/Apply buttons.
    bool Apply(VisualScriptGraph& graph, std::string& error) const;
    bool Apply(VisualScriptComponent& component) const;
private:
    static Json Reference(const Node& node);
    static Json Endpoint(const Pin& pin);
    VisualScriptEdit& Append(Json operation);
    Json patch_;
    std::string graph_="main";
};
}
