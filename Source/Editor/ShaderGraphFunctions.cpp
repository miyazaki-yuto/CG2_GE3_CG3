#include "ShaderGraphFunctions.h"
#include "ShaderGraphCompiler.h"
#include "TeamWorkspace.h"
#include "AssetManager.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <regex>
#include <sstream>

namespace {
using E = ShaderGraphEditor;
using T = E::NodeType;
using V = E::ValueType;
using S = E::Space;
using J = VisualScriptJson::JsonValue;
std::string Text(const std::filesystem::path& p) {
    auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::filesystem::path Path(const std::string& s) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
J Object() {
    J v;
    v.type = J::Type::Object;
    return v;
}
J Array() {
    J v;
    v.type = J::Type::Array;
    return v;
}
J Number(double d) {
    J v;
    v.type = J::Type::Number;
    v.number = d;
    return v;
}
J String(const std::string& s) {
    J v;
    v.type = J::Type::String;
    v.string = s;
    return v;
}
bool Extended(T t) {
    return t == T::Reroute || t == T::CustomHLSL || t == T::Subgraph || t == T::FunctionInput ||
           t == T::FunctionOutput;
}
bool Parameter(T t) {
    return t == T::Float || t == T::Color || t == T::Vector2 || t == T::Vector3 || t == T::Vector4;
}
bool Identifier(const std::string& s) {
    return std::regex_match(s, std::regex("[A-Za-z_][A-Za-z0-9_]{0,63}"));
}
std::vector<E::FunctionPin> Interface(const E& function) {
    std::vector<E::FunctionPin> pins;
    for (const auto& n : function.GetNodes())
        if (n.type == T::FunctionInput)
            pins.push_back({"arg_" + n.propertyId, n.name, n.resultType, n.resultSpace, n.value});
    return pins;
}
const E::Node* Result(const E& function) {
    for (const auto& n : function.GetNodes())
        if (n.type == T::FunctionOutput)
            return &n;
    return nullptr;
}
std::vector<E::FunctionPin> Results(const E& function) {
    std::vector<E::FunctionPin> pins;
    for (const auto& n : function.GetNodes())
        if (n.type == T::FunctionOutput)
            pins.push_back({"out_" + n.propertyId, n.name, n.resultType, n.resultSpace});
    return pins;
}
bool SameInterface(const E::Node& call, const E& function) {
    const auto pins = Interface(function), outputs = Results(function);
    if (outputs.empty() || pins.size() != call.functionInputs.size())
        return false;
    for (const auto& p : pins) {
        auto i = std::find_if(call.functionInputs.begin(), call.functionInputs.end(),
                              [&](const auto& q) { return q.name == p.name; });
        if (i == call.functionInputs.end() || i->type != p.type || i->space != p.space)
            return false;
    }
    if (call.functionOutputs.empty())
        return outputs.size() == 1 && call.resultType == outputs[0].type &&
               call.resultSpace == outputs[0].space;
    if (outputs.size() != call.functionOutputs.size())
        return false;
    for (const auto& p : outputs) {
        auto i = std::find_if(call.functionOutputs.begin(), call.functionOutputs.end(),
                              [&](const auto& q) { return q.name == p.name; });
        if (i == call.functionOutputs.end() || i->type != p.type || i->space != p.space)
            return false;
    }
    return true;
}
T LiteralType(V type) {
    return type == V::Float     ? T::Float
           : type == V::Vector2 ? T::Vector2
           : type == V::Vector3 ? T::Vector3
                                : T::Vector4;
}
} // namespace

bool ShaderGraphCompiler::ValidateFunctionNode(const E::Node& n, std::string& error) {
    if (!Extended(n.type))
        return true;
    auto fail = [&](const std::string& s) {
        error = s;
        return false;
    };
    if (static_cast<int>(n.resultType) < 0 || static_cast<int>(n.resultType) > 4 ||
        static_cast<int>(n.resultSpace) < 0 || static_cast<int>(n.resultSpace) > 3 ||
        (n.type != T::Reroute && n.type != T::FunctionInput && n.resultType == V::Texture2D))
        return fail("関数の戻り値の型・空間が不正です。");
    if (n.functionOutputs.size() > 8 || n.functionInputs.size() > 8 || n.hlslCode.size() > 32768 ||
        n.includePath.size() > 1024 || n.subgraphPath.size() > 1024 ||
        n.includePath.find_first_of("\"\r\n") != std::string::npos ||
        n.subgraphPath.find_first_of("\"\r\n") != std::string::npos)
        return fail("関数入力は最大8個、HLSLは32768バイトまでです。パスも確認してください。");
    std::set<std::string> outputNames;
    for (const auto& p : n.functionOutputs)
        if (p.name.empty() || p.name.size() > 160 || p.label.size() > 255 ||
            !outputNames.insert(p.name).second || static_cast<int>(p.type) < 0 ||
            static_cast<int>(p.type) > 3 || static_cast<int>(p.space) < 0 ||
            static_cast<int>(p.space) > 3)
            return fail("関数出力の名前・型が不正または重複しています。");
    std::set<std::string> names;
    for (const auto& p : n.functionInputs) {
        if (p.name.empty() || p.name.size() > 160 || p.label.size() > 255 ||
            !names.insert(p.name).second || (n.type == T::CustomHLSL && !Identifier(p.name)) ||
            static_cast<int>(p.type) < 0 || static_cast<int>(p.type) > 4 ||
            static_cast<int>(p.space) < 0 || static_cast<int>(p.space) > 3 ||
            !std::all_of(p.value.begin(), p.value.end(), [](float f) { return std::isfinite(f); }))
            return fail("関数入力の名前・型・既定値が不正または重複しています。");
    }
    return true;
}
namespace ShaderGraphFunctions {
void SerializeNode(const E::Node& n, J& j) {
    if (!Extended(n.type))
        return;
    auto data = Object();
    data.object["resultType"] = Number(static_cast<int>(n.resultType));
    data.object["resultSpace"] = Number(static_cast<int>(n.resultSpace));
    data.object["code"] = String(n.hlslCode);
    data.object["include"] = String(n.includePath);
    data.object["subgraph"] = String(n.subgraphPath);
    auto pins = Array();
    for (const auto& p : n.functionInputs) {
        auto a = Object();
        a.object["name"] = String(p.name);
        a.object["label"] = String(p.label);
        a.object["type"] = Number(static_cast<int>(p.type));
        a.object["space"] = Number(static_cast<int>(p.space));
        auto v = Array();
        for (float f : p.value)
            v.array.push_back(Number(f));
        a.object["default"] = v;
        pins.array.push_back(a);
    }
    data.object["inputs"] = pins;
    auto outs = Array();
    for (const auto& p : n.functionOutputs) {
        auto a = Object();
        a.object = {{"name", String(p.name)},
                    {"label", String(p.label)},
                    {"type", Number(static_cast<int>(p.type))},
                    {"space", Number(static_cast<int>(p.space))}};
        outs.array.push_back(a);
    }
    data.object["outputs"] = outs;
    j.object["function"] = data;
}
bool LoadNode(E::Node& n, const J& j, std::string& error) {
    if (!Extended(n.type))
        return true;
    auto fail = [&]() {
        error = "関数ノードの保存形式が不正です。";
        return false;
    };
    const auto* d = j.Find("function");
    if (!d || d->type != J::Type::Object)
        return fail();
    auto integer = [&](const J& object, const char* key, int max, int& value) {
        const auto* p = object.Find(key);
        if (!p || p->type != J::Type::Number || p->number < 0 || p->number > max ||
            std::floor(p->number) != p->number)
            return false;
        value = static_cast<int>(p->number);
        return true;
    };
    auto string = [&](const char* key, std::string& value) {
        const auto* p = d->Find(key);
        if (!p || p->type != J::Type::String)
            return false;
        value = p->string;
        return true;
    };
    int type = 0, space = 0;
    if (!integer(*d, "resultType", 4, type) || !integer(*d, "resultSpace", 3, space) ||
        !string("code", n.hlslCode) || !string("include", n.includePath) ||
        !string("subgraph", n.subgraphPath))
        return fail();
    n.resultType = static_cast<V>(type);
    n.resultSpace = static_cast<S>(space);
    const auto* inputs = d->Find("inputs");
    if (!inputs || inputs->type != J::Type::Array || inputs->array.size() > 8)
        return fail();
    for (const auto& a : inputs->array) {
        E::FunctionPin p;
        const auto* name = a.Find("name");
        const auto* label = a.Find("label");
        const auto* value = a.Find("default");
        if (!name || name->type != J::Type::String || !label || label->type != J::Type::String ||
            !value || value->type != J::Type::Array || value->array.size() != 4 ||
            !integer(a, "type", 4, type) || !integer(a, "space", 3, space))
            return fail();
        p.name = name->string;
        p.label = label->string;
        p.type = static_cast<V>(type);
        p.space = static_cast<S>(space);
        for (int i = 0; i < 4; ++i) {
            if (value->array[i].type != J::Type::Number)
                return fail();
            p.value[i] = static_cast<float>(value->array[i].number);
        }
        n.functionInputs.push_back(p);
    }
    if (const auto* outputs = d->Find("outputs")) {
        if (outputs->type != J::Type::Array || outputs->array.size() > 8)
            return fail();
        for (const auto& a : outputs->array) {
            E::FunctionPin p;
            const auto* name = a.Find("name");
            const auto* label = a.Find("label");
            if (!name || name->type != J::Type::String || !label ||
                label->type != J::Type::String || !integer(a, "type", 3, type) ||
                !integer(a, "space", 3, space))
                return fail();
            p.name = name->string;
            p.label = label->string;
            p.type = static_cast<V>(type);
            p.space = static_cast<S>(space);
            n.functionOutputs.push_back(p);
        }
    }
    return ShaderGraphCompiler::ValidateFunctionNode(n, error);
}
} // namespace ShaderGraphFunctions

void E::ResetFunctionGraph() {
    ResetGraph();
    nodes_.clear();
    comments_.clear();
    selectedComments_.clear();
    settings_.domain = Domain::Function;
    settings_.blend = Blend::Opaque;
    nextNodeId_ = 1;
    SetGraphName("NewFunction");
    Node in;
    in.id = nextNodeId_++;
    in.type = T::FunctionInput;
    in.name = "Value";
    in.propertyId = TeamWorkspace::NewIdentity();
    in.x = 32;
    in.y = 80;
    Node out;
    out.id = nextNodeId_++;
    out.type = T::FunctionOutput;
    out.name = "Result";
    out.propertyId = TeamWorkspace::NewIdentity();
    out.x = 400;
    out.y = 80;
    out.connections["Value"] = {in.id, "Value"};
    nodes_ = {in, out};
    undo_.clear();
    redo_.clear();
    saved_.clear();
    status_ = "型付きの関数入力と関数出力を持つサブグラフを作成しました。";
}
bool E::ConfigureCustomHLSL(int id, const std::vector<FunctionPin>& inputs, V output,
                            const std::string& body, const std::string& include, std::string& error,
                            S space) {
    const auto* old = FindNode(id);
    if (!old || old->type != T::CustomHLSL) {
        error = "自作HLSLノードを選択してください。";
        return false;
    }
    auto next = *old;
    next.functionInputs = inputs;
    next.resultType = output;
    next.resultSpace = space;
    next.hlslCode = body;
    next.includePath = include;
    if (!ShaderGraphCompiler::ValidateFunctionNode(next, error))
        return false;
    const auto before = Capture();
    for (auto& n : nodes_)
        if (n.id == id)
            n = next;
    Record(before);
    error.clear();
    return true;
}
bool E::ConfigureFunctionPort(int id, V type, S space, std::string& error) {
    const auto* old = FindNode(id);
    if (!old || (old->type != T::FunctionInput && old->type != T::FunctionOutput)) {
        error = "関数の入力か出力を選択してください。";
        return false;
    }
    auto next = *old;
    next.resultType = type;
    next.resultSpace = space;
    if (!ShaderGraphCompiler::ValidateFunctionNode(next, error))
        return false;
    const auto before = Capture();
    for (auto& n : nodes_)
        if (n.id == id)
            n = next;
    Record(before);
    error.clear();
    return true;
}
bool E::SetSubgraph(int id, const std::filesystem::path& path, std::string& error) {
    const auto* old = FindNode(id);
    if (!old || old->type != T::Subgraph) {
        error = "サブグラフ呼び出しを選択してください。";
        return false;
    }
    E function;
    if (!function.LoadGraph(path)) {
        error = function.Status();
        return false;
    }
    const auto* out = Result(function);
    auto pins = Interface(function);
    if (function.settings_.domain != Domain::Function || !out || pins.size() > 8) {
        error = "最大8入力の関数グラフを指定してください。";
        return false;
    }
    for (const auto& [name, link] : old->connections)
        if (link.nodeId &&
            std::none_of(pins.begin(), pins.end(), [&](const auto& p) { return p.name == name; })) {
            error = "接続中の入力が削除されています。該当する線を解除してから更新してください。";
            return false;
        }
    auto next = *old;
    const auto outputs = Results(function);
    if (outputs.empty() || outputs.size() > 8) {
        error = "関数出力は1〜8個にしてください。";
        return false;
    }
    for (const auto& target : nodes_)
        for (const auto& [key, link] : target.connections) {
            (void)key;
            if (link.nodeId == id && link.pin != "Value" &&
                std::none_of(outputs.begin(), outputs.end(),
                             [&](const auto& p) { return p.name == link.pin; })) {
                error =
                    "接続中の出力が削除されています。対応する線を解除してから更新してください。";
                return false;
            }
        }
    next.functionInputs = pins;
    next.functionOutputs = outputs;
    next.resultType = out->resultType;
    next.resultSpace = out->resultSpace;
    std::error_code ec;
    auto relative = std::filesystem::relative(std::filesystem::absolute(path),
                                              std::filesystem::current_path(), ec);
    next.subgraphPath = Text(ec ? path : relative);
    if (!ShaderGraphCompiler::ValidateFunctionNode(next, error))
        return false;
    const auto before = Capture();
    for (auto& n : nodes_)
        if (n.id == id)
            n = next;
    for (auto& target : nodes_)
        for (auto& [key, link] : target.connections) {
            (void)key;
            if (link.nodeId == id && link.pin == "Value")
                link.pin = outputs.front().name;
        }
    Record(before);
    error.clear();
    return true;
}

std::unique_ptr<E> ShaderGraphCompiler::Expand(const E& graph, std::vector<E::Diagnostic>& errors) {
    if (!graph.ValidateStructure(errors))
        return {};
    auto result = std::make_unique<E>();
    result->Restore(graph.Capture());
    result->comments_.clear();
    result->selectedComments_.clear();
    result->path_ = graph.path_;
    int next = 0;
    for (const auto& n : result->nodes_)
        next = (std::max)(next, n.id);
    ++next;
    std::set<std::filesystem::path> active;
    if (!graph.path_.empty())
        active.insert(std::filesystem::absolute(graph.path_).lexically_normal());
    int calls = 0;
    std::function<bool(std::vector<E::Node>&, int)> expand = [&](std::vector<E::Node>& nodes,
                                                                 int depth) {
        if (depth > 16) {
            errors.push_back({0, "サブグラフの入れ子は16段までです。"});
            return false;
        }
        for (size_t index = 0; index < nodes.size(); ++index) {
            if (nodes[index].type != T::Subgraph)
                continue;
            const auto call = nodes[index];
            const int origin = call.originId ? call.originId : call.id;
            if (++calls > 64) {
                errors.push_back({origin, "サブグラフの呼び出し展開数が64を超えました。"});
                return false;
            }
            auto path = std::filesystem::absolute(Path(call.subgraphPath)).lexically_normal();
            if (call.subgraphPath.empty() || active.contains(path)) {
                errors.push_back(
                    {origin, "サブグラフが未指定、またはファイルの循環参照があります。"});
                return false;
            }
            E function;
            if (!function.LoadGraph(path) || function.settings_.domain != E::Domain::Function) {
                errors.push_back({origin, "サブグラフを読み込めません: " + Text(path) + " / " +
                                              function.Status()});
                return false;
            }
            if (!SameInterface(call, function)) {
                errors.push_back(
                    {origin,
                     "サブグラフの入力・戻り値が変更されています。「入出力を更新」で確認してください: " +
                         Text(path)});
                return false;
            }
            const auto outputs = Results(function);
            std::map<int, E::Link> mapping;
            std::vector<E::Node> appended;
            for (const auto& n : function.nodes_) {
                if (n.type == T::FunctionOutput)
                    continue;
                if (n.type == T::TextureReference || n.type == T::Texture ||
                    n.type == T::VertexOutput) {
                    errors.push_back(
                        {origin,
                         "関数内の画像は関数入力から渡してください。頂点出力も呼び出し元へ置きます。"});
                    return false;
                }
                if (n.type == T::FunctionInput) {
                    const auto key = "arg_" + n.propertyId;
                    auto link = call.connections.find(key);
                    if (link != call.connections.end() && link->second.nodeId) {
                        mapping[n.id] = link->second;
                        continue;
                    }
                    if (n.resultType == V::Texture2D) {
                        errors.push_back({origin, "サブグラフの画像入力が未接続です: " + n.name});
                        return false;
                    }
                    E::Node constant = n;
                    constant.id = next++;
                    constant.type = LiteralType(n.resultType);
                    constant.internalLiteral = true;
                    constant.originId = origin;
                    constant.propertyId = "call_" + std::to_string(call.id) + "_" + n.propertyId;
                    mapping[n.id] = {constant.id, "Value"};
                    appended.push_back(constant);
                } else {
                    mapping[n.id] = {next++, "Value"};
                }
            }
            for (auto n : function.nodes_)
                if (n.type != T::FunctionInput && n.type != T::FunctionOutput) {
                    const int old = n.id;
                    n.id = mapping[old].nodeId;
                    n.originId = origin;
                    n.propertyId = "call_" + std::to_string(call.id) + "_" + n.propertyId;
                    n.internalLiteral = Parameter(n.type);
                    n.legacy = false;
                    auto pins = function.InputPins(*function.FindNode(old));
                    n.connections.clear();
                    n.inputA = n.inputB = n.inputC = 0;
                    for (size_t p = 0; p < pins.size(); ++p) {
                        auto l = function.InputLink(*function.FindNode(old), static_cast<int>(p));
                        if (l.nodeId) {
                            auto m = mapping.at(l.nodeId);
                            if (m.pin == "Value")
                                m.pin = l.pin;
                            n.connections[pins[p].name] = m;
                        }
                    }
                    appended.push_back(n);
                }
            std::map<std::string, int> proxies;
            for (const auto& port : outputs) {
                const auto output = std::find_if(
                    function.nodes_.begin(), function.nodes_.end(), [&](const auto& n) {
                        return n.type == T::FunctionOutput && "out_" + n.propertyId == port.name;
                    });
                auto outputLink = function.InputLink(*output, 0);
                E::Node proxy = call;
                proxy.id = next++;
                proxy.originId = origin;
                proxy.type = T::CustomHLSL;
                proxy.includePath.clear();
                proxy.subgraphPath.clear();
                proxy.functionOutputs.clear();
                proxy.resultType = port.type;
                proxy.resultSpace = port.space;
                proxy.functionInputs = {{"Value", port.label, port.type, port.space}};
                proxy.hlslCode = "return Value;";
                proxy.connections.clear();
                proxy.inputA = proxy.inputB = proxy.inputC = 0;
                proxy.propertyId = "call_output_" + std::to_string(proxy.id);
                if (outputLink.nodeId) {
                    auto mapped = mapping.at(outputLink.nodeId);
                    if (mapped.pin == "Value")
                        mapped.pin = outputLink.pin;
                    proxy.connections["Value"] = mapped;
                }
                proxies[port.name] = proxy.id;
                appended.push_back(proxy);
            }
            active.insert(path);
            if (!expand(appended, depth + 1))
                return false;
            active.erase(path);
            const int primary = proxies.at(outputs.front().name);
            for (auto& target : nodes)
                for (auto& [key, link] : target.connections) {
                    (void)key;
                    if (link.nodeId == call.id) {
                        const auto pin = link.pin == "Value" ? outputs.front().name : link.pin;
                        auto proxy = proxies.find(pin);
                        if (proxy == proxies.end()) {
                            errors.push_back({origin, "サブグラフの出力ピンが見つかりません。"});
                            return false;
                        }
                        link = {proxy->second, "Value"};
                    }
                }
            auto first = std::find_if(appended.begin(), appended.end(),
                                      [&](const auto& n) { return n.id == primary; });
            nodes[index] = *first;
            appended.erase(first);
            nodes.insert(nodes.end(), appended.begin(), appended.end());
            if (nodes.size() > 512) {
                errors.push_back({origin, "サブグラフ展開後のノード数が512を超えました。"});
                return false;
            }
        }
        return true;
    };
    if (result->settings_.domain == E::Domain::Function) {
        auto* out = const_cast<E::Node*>(Result(*result));
        if (!out)
            return {};
        auto output = *out;
        const auto returnType = output.resultType;
        auto link = result->InputLink(output, 0);
        E::Node cast;
        cast.id = next++;
        cast.type = T::CustomHLSL;
        cast.propertyId = "function-preview-cast";
        cast.name = "Result";
        cast.functionInputs = {{"Value", "値", returnType, output.resultSpace}};
        cast.connections["Value"] = link;
        cast.hlslCode = returnType == V::Float     ? "return float4(Value,Value,Value,1);"
                        : returnType == V::Vector2 ? "return float4(Value,0,1);"
                        : returnType == V::Vector3 ? "return float4(Value,1);"
                                                   : "return Value;";
        for (auto& n : result->nodes_) {
            if (n.type == T::FunctionOutput) {
                n.type = T::Output;
                n.connections.clear();
                n.inputA = n.inputB = n.inputC = 0;
                n.connections["Color"] = {cast.id, "Value"};
            } else if (n.type == T::FunctionInput) {
                n.type =
                    n.resultType == V::Texture2D ? T::TextureReference : LiteralType(n.resultType);
                n.internalLiteral = true;
            } else if (Parameter(n.type)) {
                n.internalLiteral = true;
                n.legacy = false;
            } else if (n.type == T::Texture || n.type == T::TextureReference ||
                       n.type == T::VertexOutput) {
                errors.push_back({n.id, "関数内の画像は関数入力から渡してください。"});
                return {};
            }
        }
        std::erase_if(result->nodes_,
                      [&](const auto& n) { return n.type == T::Output && n.id != output.id; });
        result->nodes_.push_back(cast);
        result->settings_.domain = E::Domain::Unlit;
    }
    if (!expand(result->nodes_, 0))
        return {};
    result->nextNodeId_ = next;
    return result;
}

std::string E::ExternalRevision() const {
    std::ostringstream revision;
    std::set<std::filesystem::path> seen;
    int remaining = 128;
    std::function<void(const E&, int)> visit;
    std::function<void(const std::filesystem::path&, int)> file = [&](const auto& path, int depth) {
        if (depth > 16 || --remaining < 0)
            return;
        auto full = std::filesystem::absolute(path).lexically_normal();
        if (!seen.insert(full).second)
            return;
        std::error_code ec;
        auto stamp = std::filesystem::last_write_time(full, ec);
        revision << Text(full) << ':' << (ec ? 0 : stamp.time_since_epoch().count()) << ';';
        std::string text, error;
        if (!VisualScriptAuthoring::ReadText(Text(full), text, error))
            return;
        if (Text(full).ends_with(".json")) {
            E function;
            if (function.LoadGraph(full))
                visit(function, depth + 1);
        } else {
            const std::regex includes("#\\s*include\\s*\"([^\"]+)\"");
            for (std::sregex_iterator i(text.begin(), text.end(), includes), end; i != end; ++i)
                file(full.parent_path() / Path((*i)[1].str()), depth + 1);
        }
    };
    visit = [&](const E& g, int depth) {
        for (const auto& n : g.nodes_) {
            if (n.type == T::Subgraph && !n.subgraphPath.empty())
                file(Path(n.subgraphPath), depth);
            if (n.type == T::CustomHLSL && !n.includePath.empty())
                file(Path(n.includePath), depth);
        }
    };
    visit(*this, 0);
    return revision.str();
}
bool E::ExtractSelection(const std::filesystem::path& path, std::string& error) {
    if (selection_.empty()) {
        error = "共通化するノードを選択してください。";
        return false;
    }
    if (!Text(path).ends_with(".shadersubgraph.json")) {
        error = ".shadersubgraph.jsonへ保存してください。";
        return false;
    }
    std::error_code ec;
    if (std::filesystem::exists(path, ec) || ec) {
        error = "新しいサブグラフの保存先を指定してください。";
        return false;
    }
    E function;
    function.Initialize(graphics_);
    function.SetAssets(assets_);
    function.ResetFunctionGraph();
    function.nodes_.clear();
    function.nextNodeId_ = 1;
    const auto stem = Text(path.filename());
    auto name = stem.substr(0, stem.size() - std::string(".shadersubgraph.json").size());
    if (!function.SetGraphName(name)) {
        error = "英数字とアンダースコアのファイル名を指定してください。";
        return false;
    }
    float left = 1000000, top = 1000000, right = -1000000;
    std::map<int, int> ids;
    for (const auto& n : nodes_)
        if (selection_.contains(n.id)) {
            if (IsMainOutput(n.type) || n.type == T::VertexOutput || n.type == T::FunctionInput ||
                n.type == T::Texture || n.type == T::TextureReference) {
                error = "出力・関数入力・画像参照は選択から外し、呼び出し元へ残してください。";
                return false;
            }
            ids[n.id] = function.nextNodeId_++;
            left = (std::min)(left, n.x);
            top = (std::min)(top, n.y);
            right = (std::max)(right, n.x + 224);
        }
    if (ids.empty()) {
        error = "選択ノードがありません。";
        return false;
    }
    struct Boundary {
        Link link;
        Pin pin;
        int id;
    };
    std::map<std::pair<int, std::string>, Boundary> inputs, outputs;
    for (const auto& n : nodes_)
        for (size_t i = 0; i < InputPins(n).size(); ++i) {
            const auto l = InputLink(n, static_cast<int>(i));
            if (!l.nodeId)
                continue;
            const bool src = ids.contains(l.nodeId), dst = ids.contains(n.id);
            if (src == dst)
                continue;
            const auto* source = FindNode(l.nodeId);
            const auto ports = OutputPins(*source);
            auto p = std::find_if(ports.begin(), ports.end(),
                                  [&](const auto& v) { return v.name == l.pin; });
            if (p == ports.end()) {
                error = "接続元の型が不明です。";
                return false;
            }
            (src ? outputs : inputs).try_emplace({l.nodeId, l.pin}, Boundary{l, *p, 0});
        }
    if (inputs.size() > 8 || outputs.empty() || outputs.size() > 8) {
        error = "選択範囲の外部入力と出力は、それぞれ最大8個（出力は1個以上）です。";
        return false;
    }
    for (auto& [key, b] : inputs) {
        (void)key;
        Node p;
        p.id = function.nextNodeId_++;
        p.type = T::FunctionInput;
        p.propertyId = TeamWorkspace::NewIdentity();
        p.name = FindNode(b.link.nodeId)->name + "_" + b.link.pin;
        p.resultType = b.pin.type;
        p.resultSpace = b.pin.space;
        p.x = 0;
        p.y = 80.f + static_cast<float>(function.nodes_.size()) * 192;
        b.id = p.id;
        function.nodes_.push_back(p);
    }
    for (const auto& n : nodes_)
        if (ids.contains(n.id)) {
            auto copy = n;
            copy.id = ids.at(n.id);
            copy.x = n.x - left + 280;
            copy.y = n.y - top + 80;
            copy.connections.clear();
            copy.inputA = copy.inputB = copy.inputC = 0;
            for (size_t i = 0; i < InputPins(n).size(); ++i) {
                auto l = InputLink(n, static_cast<int>(i));
                if (l.nodeId) {
                    if (ids.contains(l.nodeId))
                        l.nodeId = ids.at(l.nodeId);
                    else
                        l = {inputs.at({l.nodeId, l.pin}).id, "Value"};
                    copy.connections[InputPins(n)[i].name] = l;
                }
            }
            function.nodes_.push_back(copy);
        }
    for (auto& [key, b] : outputs) {
        (void)key;
        Node p;
        p.id = function.nextNodeId_++;
        p.type = T::FunctionOutput;
        p.propertyId = TeamWorkspace::NewIdentity();
        p.name = FindNode(b.link.nodeId)->name + "_" + b.link.pin;
        p.resultType = b.pin.type;
        p.resultSpace = b.pin.space;
        if (p.resultType == V::Texture2D) {
            error = "画像そのものを返せません。画像を読むノードの出力を選んでください。";
            return false;
        }
        p.x = right - left + 400;
        p.y = 80;
        p.connections["Value"] = {ids.at(b.link.nodeId), b.link.pin};
        b.id = p.id;
        function.nodes_.push_back(p);
    }
    {
        int row = 0;
        for (auto& n : function.nodes_)
            if (n.type == T::FunctionOutput)
                n.y = 80.f + row++ * 192.f;
    }
    std::vector<Diagnostic> issues;
    if (!function.ValidateStructure(issues)) {
        error = issues.front().message;
        return false;
    }
    const auto before = Capture();
    E draft;
    draft.Restore(before);
    Node call;
    call.id = draft.nextNodeId_++;
    call.type = T::Subgraph;
    call.name = name;
    call.propertyId = TeamWorkspace::NewIdentity();
    call.x = left;
    call.y = top;
    call.functionInputs = Interface(function);
    call.functionOutputs = Results(function);
    call.resultType = call.functionOutputs.front().type;
    call.resultSpace = call.functionOutputs.front().space;
    auto relative = std::filesystem::relative(std::filesystem::absolute(path),
                                              std::filesystem::current_path(), ec);
    call.subgraphPath = Text(ec ? path : relative);
    for (const auto& [key, b] : inputs) {
        (void)key;
        const auto* port = function.FindNode(b.id);
        call.connections["arg_" + port->propertyId] = b.link;
    }
    std::erase_if(draft.nodes_, [&](const auto& n) { return ids.contains(n.id); });
    for (auto& n : draft.nodes_) {
        const auto pins = draft.InputPins(n);
        for (size_t i = 0; i < pins.size(); ++i) {
            auto l = draft.InputLink(n, static_cast<int>(i));
            if (ids.contains(l.nodeId)) {
                const auto& b = outputs.at({l.nodeId, l.pin});
                n.connections[pins[i].name] = {call.id,
                                               "out_" + function.FindNode(b.id)->propertyId};
                if (i < 3)
                    (i == 0 ? n.inputA : i == 1 ? n.inputB : n.inputC) = call.id;
            }
        }
    }
    for (auto& f : draft.comments_)
        for (const auto& [oldId, newId] : ids) {
            (void)newId;
            f.members.erase(oldId);
        }
    draft.nodes_.push_back(call);
    draft.selection_ = {call.id};
    issues.clear();
    if (!draft.ValidateStructure(issues)) {
        error = issues.front().message;
        return false;
    }
    if (assets_ && !assets_->IsAssetPathAllowed(Text(path))) {
        error = "Resources内へ保存してください。";
        return false;
    }
    if (!function.SaveGraph(path)) {
        error = function.Status();
        return false;
    }
    if (assets_ && assets_->Import(Text(path), AssetType::ShaderGraph, &error).empty())
        return false;
    Restore(draft.Capture());
    Record(before);
    error.clear();
    return true;
}
