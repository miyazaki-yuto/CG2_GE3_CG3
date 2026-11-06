#include "BehaviorModel.h"
#include "VisualScriptEdit.h"

namespace EngineAPI {
using namespace VisualScriptJson;
VisualScriptEdit::VisualScriptEdit(const VisualScriptGraph& graph) {
    patch_ = Object(); patch_.object = {{"schemaVersion", Number(1)}, {"baseRevision", String(VisualScriptAuthoring::Revision(graph))}, {"operations", Array()}};
}
VisualScriptEdit::Json VisualScriptEdit::Value(bool value) { return Boolean(value); }
VisualScriptEdit::Json VisualScriptEdit::Value(float value) { return Number(value); }
VisualScriptEdit::Json VisualScriptEdit::Value(double value) { return Number(value); }
VisualScriptEdit::Json VisualScriptEdit::Value(int value) { return Number(value); }
VisualScriptEdit::Json VisualScriptEdit::Value(const std::string& value) { return String(value); }
VisualScriptEdit::Json VisualScriptEdit::Value(const Vector3& value) { auto array = Array(); array.array = {Number(value.x), Number(value.y), Number(value.z)}; return array; }
VisualScriptEdit::Json VisualScriptEdit::Reference(const Node& node) { if (const auto* id = std::get_if<int>(&node)) { return Number(*id); } return String(std::get<std::string>(node)); }
VisualScriptEdit::Json VisualScriptEdit::Endpoint(const Pin& pin) { auto result = Object(); result.object = {{"node", Reference(pin.node)}, {"pin", String(pin.name)}}; return result; }
VisualScriptEdit& VisualScriptEdit::Append(Json operation) { if(graph_!="main")operation.object["graph"]=String(graph_);patch_.object.at("operations").array.push_back(std::move(operation)); return *this; }
VisualScriptEdit& VisualScriptEdit::AddNode(const std::string& ref, VisualScriptNodeType type) {
    auto op = Object(); op.object = {{"op", String("add_node")}, {"ref", String(ref)}, {"type", String(VisualScriptGraph::GetNodeTypeName(type))}}; return Append(std::move(op));
}
VisualScriptEdit& VisualScriptEdit::RemoveNode(Node node) { auto op = Object(); op.object = {{"op", String("remove_node")}, {"node", Reference(node)}}; return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::Rename(Node node, const std::string& name) { auto op = Object(); op.object = {{"op", String("set_node")}, {"node", Reference(node)}, {"name", String(name)}}; return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::Position(Node node, float x, float y) { auto position = Array(); position.array = {Number(x), Number(y)}; auto op = Object(); op.object = {{"op", String("set_node")}, {"node", Reference(node)}, {"position", std::move(position)}}; return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::Set(Node node, const std::string& parameter, Json value) { auto op = Object(); op.object = {{"op", String("set_parameter")}, {"node", Reference(node)}, {"parameter", String(parameter)}, {"value", std::move(value)}}; return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::Connect(Pin from, Pin to, bool replace) { auto op = Object(); op.object = {{"op", String("connect")}, {"from", Endpoint(from)}, {"to", Endpoint(to)}, {"replace", Boolean(replace)}}; return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::Disconnect(Pin input) { auto op = Object(); op.object = {{"op", String("disconnect")}, {"to", Endpoint(input)}}; return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::RemoveLink(int id) { auto op = Object(); op.object = {{"op", String("remove_link")}, {"link", Number(id)}}; return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::AddVariable(const std::string& name, VisualScriptValueType type, Json value) { auto op = Object(); op.object = {{"op", String("add_variable")}, {"name", String(name)}, {"type", String(VisualScriptGraph::GetValueTypeName(type))}, {"value", std::move(value)}}; return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::SetVariable(const std::string& name, Json value) { auto op = Object(); op.object = {{"op", String("set_variable")}, {"name", String(name)}, {"value", std::move(value)}}; return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::RemoveVariable(const std::string& name) { auto op = Object(); op.object = {{"op", String("remove_variable")}, {"name", String(name)}}; return Append(std::move(op)); }
std::string VisualScriptEdit::ToJson() const { return Dump(patch_); }
bool VisualScriptEdit::Preview(const VisualScriptGraph& graph, VisualScriptAuthoring::Preview& preview, std::string& error) const { return VisualScriptAuthoring::PreviewPatch(graph, ToJson(), preview, error); }
bool VisualScriptEdit::Preview(VisualScriptComponent& component, VisualScriptAuthoring::Preview& preview) const { return component.PreviewAuthoringPatch(ToJson(), preview); }
bool VisualScriptEdit::Apply(VisualScriptGraph& graph, std::string& error) const { VisualScriptAuthoring::Preview preview; return Preview(graph, preview, error) && VisualScriptAuthoring::Apply(graph, preview, error); }
bool VisualScriptEdit::Apply(VisualScriptComponent& component) const { VisualScriptAuthoring::Preview preview; return Preview(component, preview) && component.ApplyAuthoringPatch(preview); }
}

namespace EngineAPI {
VisualScriptEdit& VisualScriptEdit::ConfigureVariable(const std::string& name,const Json& metadata) { using namespace VisualScriptJson;auto op=Object();op.object={{"op",String("set_variable_definition")},{"name",String(name)},{"metadata",metadata}};return Append(std::move(op)); }
VisualScriptEdit& VisualScriptEdit::RenameVariable(const std::string& name,const std::string& newName) { using namespace VisualScriptJson;auto op=Object();op.object={{"op",String("set_variable_definition")},{"name",String(name)},{"rename",String(newName)}};return Append(std::move(op)); }
}

namespace EngineAPI {
VisualScriptEdit& VisualScriptEdit::AddCommentFrame(const std::string& ref, const std::string& title, float x, float y) {
    using namespace VisualScriptJson;auto op=Object();op.object={{"op",String("add_comment_frame")},{"ref",String(ref)},{"title",String(title)},{"x",Number(x)},{"y",Number(y)}};return Append(std::move(op));
}
VisualScriptEdit& VisualScriptEdit::SetCommentFrame(Node frame, const Json& fields) {
    using namespace VisualScriptJson;auto op=fields;op.object["op"]=String("set_comment_frame");op.object["frame"]=Reference(frame);return Append(std::move(op));
}
VisualScriptEdit& VisualScriptEdit::SetGroupMembers(Node frame, const std::vector<Node>& nodes) {
    using namespace VisualScriptJson;auto members=Array();for(const auto& node:nodes)members.array.push_back(Reference(node));auto op=Object();op.object={{"op",String("set_group_members")},{"frame",Reference(frame)},{"nodes",members}};return Append(std::move(op));
}
VisualScriptEdit& VisualScriptEdit::RemoveCommentFrame(Node frame) {
    using namespace VisualScriptJson;auto op=Object();op.object={{"op",String("remove_comment_frame")},{"frame",Reference(frame)}};return Append(std::move(op));
}
}

namespace EngineAPI {
VisualScriptEdit& VisualScriptEdit::AddFunction(const std::string& ref,const std::string& name,bool pure,bool subgraph) {
    using namespace VisualScriptJson;auto op=Object();op.object={{"op",String("add_function")},{"ref",String(ref)},{"name",String(name)},{"pure",Boolean(pure)},{"subgraph",Boolean(subgraph)}};return Append(op);
}
VisualScriptEdit& VisualScriptEdit::ConfigureFunction(const std::string& function,const Json& fields) {
    using namespace VisualScriptJson;auto op=fields;op.object["op"]=String("set_function");op.object["function"]=String(function);return Append(op);
}
VisualScriptEdit& VisualScriptEdit::RemoveFunction(const std::string& function) {
    using namespace VisualScriptJson;auto op=Object();op.object={{"op",String("remove_function")},{"function",String(function)}};return Append(op);
}
VisualScriptEdit& VisualScriptEdit::Call(const std::string& ref,const std::string& function) {
    using namespace VisualScriptJson;auto op=Object();op.object={{"op",String("call_function")},{"ref",String(ref)},{"function",String(function)}};return Append(op);
}
VisualScriptEdit& VisualScriptEdit::VariableScope(Node node,bool componentVariable) {
    using namespace VisualScriptJson;auto op=Object();op.object={{"op",String("set_node")},{"node",Reference(node)},{"graphVariable",Boolean(componentVariable)}};return Append(op);
}
VisualScriptEdit& VisualScriptEdit::ExtractFunction(const std::string& ref,const std::string& name,const std::vector<Node>& nodes,bool subgraph) {
    using namespace VisualScriptJson;auto selected=Array();for(const auto& node:nodes)selected.array.push_back(Reference(node));auto op=Object();op.object={{"op",String("extract_function")},{"ref",String(ref)},{"name",String(name)},{"nodes",selected},{"subgraph",Boolean(subgraph)}};return Append(op);
}
VisualScriptEdit::Json VisualScriptEdit::Port(const std::string& id,const std::string& name,VisualScriptValueType type) {
    using namespace VisualScriptJson;auto p=Object();p.object={{"id",String(id)},{"name",String(name)},{"type",String(VisualScriptGraph::GetValueTypeName(type))}};return p;
}
}

EngineAPI::VisualScriptEdit& EngineAPI::VisualScriptEdit::DefineBehavior(const BehaviorDefinition& definition){Json op=VisualScriptJson::Object();op.object={{"op",Value("set_behavior_definition")},{"definition",Behaviors::Write(definition)}};return Append(op);}
EngineAPI::VisualScriptEdit& EngineAPI::VisualScriptEdit::CallBehavior(const std::string& ref,const std::string& definition,const std::string& asset){Json op=VisualScriptJson::Object();op.object={{"op",Value("call_behavior")},{"ref",Value(ref)},{"definition",Value(definition)},{"asset",Value(asset)}};return Append(op);}
EngineAPI::VisualScriptEdit& EngineAPI::VisualScriptEdit::RemoveBehavior(const std::string& definition){Json op=VisualScriptJson::Object();op.object={{"op",Value("remove_behavior")},{"definition",Value(definition)}};return Append(op);}

EngineAPI::VisualScriptEdit& EngineAPI::VisualScriptEdit::ConfigureEvent(Node node,const std::string& asset,const Coauthor::EventDefinition& definition){auto op=VisualScriptJson::Object();op.object={{"op",Value("configure_event")},{"node",Reference(node)},{"asset",Value(asset)},{"definition",Coauthor::Write(definition)}};return Append(op);}
