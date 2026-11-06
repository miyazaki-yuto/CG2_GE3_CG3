#include "ShaderGraphEditor.h"
#include "TeamWorkspace.h"
#include <algorithm>
#include <cmath>
#include <functional>
namespace {
using E = ShaderGraphEditor;
using T = E::NodeType;
using V = E::ValueType;
using S = E::Space;
bool Math(T t) {
    return t == T::Add || t == T::Subtract || t == T::Multiply || t == T::Divide || t == T::Power ||
           t == T::Lerp || t == T::Smoothstep;
}
} // namespace
bool ShaderGraphEditor::IsMainOutput(NodeType type) const {
    return type == T::Output || type == T::Surface || type == T::PostOutput ||
           type == T::FunctionOutput;
}
std::vector<ShaderGraphEditor::Pin> ShaderGraphEditor::OutputPins(const Node& node) const {
    if (node.type == T::Subgraph && !node.functionOutputs.empty()) {
        std::vector<Pin> pins;
        for (const auto& p : node.functionOutputs)
            pins.push_back({p.name, p.label, p.type, p.space});
        return pins;
    }
    std::set<int> visited;
    std::map<int, Pin> memo;
    std::function<Pin(const Node&)> infer = [&](const Node& n) -> Pin {
        if (auto it = memo.find(n.id); it != memo.end())
            return it->second;
        Pin p{"Value", "値", V::Vector4};
        if (!visited.insert(n.id).second)
            return p;
        if (n.legacy) {
            memo[n.id] = p;
            visited.erase(n.id);
            return p;
        }
        switch (n.type) {
        case T::Reroute:
        case T::CustomHLSL:
        case T::Subgraph:
        case T::FunctionInput:
            p.type = n.resultType;
            p.space = n.resultSpace;
            break;
        case T::Fresnel:
            p.type = V::Float;
            break;
        case T::CameraPosition:
            p.type = V::Vector3;
            p.space = S::World;
            break;
        case T::ViewDirection:
        case T::Reflect:
            p.type = V::Vector3;
            p.space = S::World;
            break;

        case T::Float:
        case T::Time:
        case T::Noise:
        case T::Dot:
        case T::LinearSceneDepth:
        case T::SceneDepth:
            p.type = V::Float;
            break;
        case T::Vector2:
        case T::UV:
        case T::UVTransform:
        case T::ScreenResolution:
        case T::TexelSize:
        case T::ScreenUV:
            p.type = V::Vector2;
            break;
        case T::Vector3:
        case T::Cross:
        case T::Normalize:
        case T::NormalUnpack:
        case T::NormalToWorld:
        case T::NormalToTangent:
        case T::ObjectPosition:
        case T::Normal:
        case T::WorldPosition:
            p.type = V::Vector3;
            break;
        case T::TextureReference:
            p.type = V::Texture2D;
            break;
        default:
            break;
        }
        if (n.type == T::Abs || n.type == T::Floor || n.type == T::Step || n.type == T::Min ||
            n.type == T::Max || n.type == T::Clamp || Math(n.type) || n.type == T::Saturate ||
            n.type == T::OneMinus || n.type == T::Sine || n.type == T::Cosine ||
            n.type == T::Fraction) {
            p.type = V::Float;
            for (int i = 0; i < (n.type == T::Abs || n.type == T::Floor ? 1
                                 : n.type == T::Clamp                   ? 3
                                 : n.type == T::Step || n.type == T::Min || n.type == T::Max
                                     ? 2
                                     : Info(n.type).inputs);
                 ++i) {
                auto link = InputLink(n, i);
                if (const auto* source = FindNode(link.nodeId)) {
                    auto q = infer(*source);
                    if (source->type == T::Subgraph)
                        for (const auto& port : source->functionOutputs)
                            if (port.name == link.pin) {
                                q.type = port.type;
                                q.space = port.space;
                            }
                    if (source->type == T::Split) {
                        q.type = link.pin == "XY"    ? V::Vector2
                                 : link.pin == "RGB" ? V::Vector3
                                                     : V::Float;
                    }
                    if (static_cast<int>(q.type) > static_cast<int>(p.type) &&
                        q.type != V::Texture2D)
                        p.type = q.type;
                    if (q.space != S::Generic)
                        p.space = q.space;
                }
            }
        }
        if (n.type == T::Normal || n.type == T::WorldPosition || n.type == T::NormalToWorld)
            p.space = S::World;
        if (n.type == T::ObjectPosition)
            p.space = S::Object;
        if (n.type == T::NormalUnpack || n.type == T::NormalToTangent)
            p.space = S::Tangent;
        visited.erase(n.id);
        memo[n.id] = p;
        return p;
    };
    if (IsMainOutput(node.type) || node.type == T::VertexOutput)
        return {};
    if (node.type == T::Split)
        return {{"X", "X / R", V::Float},      {"Y", "Y / G", V::Float},
                {"Z", "Z / B", V::Float},      {"W", "W / A", V::Float},
                {"XY", "XY / RG", V::Vector2}, {"RGB", "XYZ / RGB", V::Vector3}};
    return {infer(node)};
}
int ShaderGraphEditor::InputCount(const Node& node) {
    return node.type == T::CustomHLSL || node.type == T::Subgraph
               ? static_cast<int>(node.functionInputs.size())
               : Info(node.type).inputs;
}
ShaderGraphEditor::Link ShaderGraphEditor::InputLink(const Node& node, int index) const {
    // Stable names are stored; the first three integers remain as compatibility
    // accessors for older C++ authoring clients.
    const auto names = [&]() -> std::vector<std::string> {
        switch (node.type) {
        case T::Texture:
            return {"UV"};
        case T::TextureSample:
            return {"Texture", "UV"};
        case T::Output:
        case T::PostOutput:
            return {"Color", "Alpha", "Cutoff"};
        case T::Surface:
            return {"BaseColor", "Metallic", "Roughness", "Normal",     "Emission",
                    "Occlusion", "Alpha",    "Cutoff",    "WorldNormal"};
        case T::VertexOutput:
            return {"Offset", "Normal"};
        case T::UVTransform:
            return {"UV", "Offset", "Scale", "Rotation"};
        case T::Combine:
            return {"X", "Y", "Z", "W"};
        case T::Smoothstep:
            return {"Min", "Max", "Value"};
        case T::Lerp:
            return {"A", "B", "T"};
        default:
            return {"A", "B", "C"};
        }
    }();
    std::vector<std::string> dynamic;
    if (node.type == T::CustomHLSL || node.type == T::Subgraph) {
        for (const auto& p : node.functionInputs)
            dynamic.push_back(p.name);
    } else if (node.type == T::FunctionOutput || node.type == T::Reroute)
        dynamic = {"Value"};
    else if (node.type == T::TextureSampleLevel)
        dynamic = {"Texture", "UV", "Level"};
    else if (node.type == T::Fresnel)
        dynamic = {"Normal", "View", "Power"};
    else if (node.type == T::Triplanar)
        dynamic = {"Texture", "Position", "Normal", "Scale", "Sharpness"};
    else if (node.type == T::Reflect)
        dynamic = {"Direction", "Normal"};
    else if (node.type == T::Clamp)
        dynamic = {"Value", "Min", "Max"};
    else if (node.type == T::Abs || node.type == T::Floor)
        dynamic = {"A"};
    else if (node.type == T::Min || node.type == T::Max || node.type == T::Step)
        dynamic = {"A", "B"};
    if (!dynamic.empty() || node.type == T::CustomHLSL || node.type == T::Subgraph) {
        if (index < 0 || index >= static_cast<int>(dynamic.size()))
            return {};
        if (auto i = node.connections.find(dynamic[index]); i != node.connections.end())
            return i->second;
        return {};
    }

    if (index < 0 || index >= static_cast<int>(names.size()))
        return {};
    if (auto it = node.connections.find(names[static_cast<size_t>(index)]);
        it != node.connections.end())
        return it->second;
    return {index == 0   ? node.inputA
            : index == 1 ? node.inputB
            : index == 2 ? node.inputC
                         : 0,
            "Value"};
}
std::vector<ShaderGraphEditor::Pin> ShaderGraphEditor::InputPins(const Node& n) const {
    const auto outputs = OutputPins(n);
    const auto numeric = outputs.empty() ? V::Vector4 : outputs[0].type;
    switch (n.type) {
    case T::Reroute:
        return {
            {"Value", "値", n.resultType, n.resultSpace, n.resultType == V::Texture2D ? "" : "0"}};
    case T::CustomHLSL:
    case T::Subgraph: {
        std::vector<Pin> pins;
        for (const auto& p : n.functionInputs) {
            const char* type = p.type == V::Float     ? "float"
                               : p.type == V::Vector2 ? "float2"
                               : p.type == V::Vector3 ? "float3"
                                                      : "float4";
            std::string value = std::string(type) + "(";
            const int count = p.type == V::Float     ? 1
                              : p.type == V::Vector2 ? 2
                              : p.type == V::Vector3 ? 3
                                                     : 4;
            for (int i = 0; i < count; ++i) {
                if (i)
                    value += ",";
                value += std::to_string(p.value[i]);
            }
            value += ")";
            pins.push_back({p.name, p.label.empty() ? p.name : p.label, p.type, p.space,
                            p.type == V::Texture2D ? "" : value});
        }
        return pins;
    }
    case T::FunctionOutput:
        return {{"Value", "戻り値", n.resultType, n.resultSpace, "0"}};
    case T::FunctionInput:
    case T::CameraPosition:
    case T::ViewDirection:
        return {};
    case T::TextureSampleLevel:
        return {{"Texture", "画像", V::Texture2D},
                {"UV", "UV", V::Vector2, S::Generic, "transformedUV.xy"},
                {"Level", "Mip段階", V::Float, S::Generic, "0"}};
    case T::Fresnel:
        return {{"Normal", "ワールド法線", V::Vector3, S::World, "GraphSafeNormal(input.normal)"},
                {"View", "視線方向", V::Vector3, S::World,
                 "GraphSafeNormal(gGraphCamera.xyz-input.worldPosition)"},
                {"Power", "指数", V::Float, S::Generic, "5"}};
    case T::Reflect:
        return {{"Direction", "入射方向", V::Vector3, S::World},
                {"Normal", "法線", V::Vector3, S::World, "GraphSafeNormal(input.normal)"}};
    case T::Triplanar:
        return {{"Texture", "画像", V::Texture2D},
                {"Position", "ワールド座標", V::Vector3, S::World, "input.worldPosition"},
                {"Normal", "ワールド法線", V::Vector3, S::World, "GraphSafeNormal(input.normal)"},
                {"Scale", "模様の倍率", V::Float, S::Generic, "1"},
                {"Sharpness", "境界の鋭さ", V::Float, S::Generic, "4"}};
    case T::Abs:
    case T::Floor:
        return {{"A", "値", numeric}};
    case T::Step:
    case T::Min:
    case T::Max:
        return {{"A", "A", numeric}, {"B", "B", numeric}};
    case T::Clamp:
        return {{"Value", "値", numeric}, {"Min", "最小", numeric}, {"Max", "最大", numeric}};
    case T::Texture:
        return {{"UV", "UV（省略可能）", n.legacy ? V::Vector4 : V::Vector2, S::Generic,
                 n.legacy ? "float4(transformedUV.xy,0,1)" : "transformedUV.xy"}};
    case T::TextureSample:
        return {{"Texture", "画像", V::Texture2D},
                {"UV", "UV", V::Vector2, S::Generic, "transformedUV.xy"}};
    case T::Output:
    case T::PostOutput:
        return {{"Color", "RGBA", V::Vector4},
                {"Alpha", "透明度", V::Float, S::Generic, "-1"},
                {"Cutoff", "切り抜き閾値", V::Float, S::Generic, "gGraphCutoff"}};
    case T::Surface:
        return {{"BaseColor", "ベースカラー", V::Vector4, S::Generic, "gMaterialColor"},
                {"Metallic", "金属度", V::Float, S::Generic, "gMaterialMetallic"},
                {"Roughness", "粗さ", V::Float, S::Generic, "gMaterialRoughness"},
                {"Normal", "法線（接線空間）", V::Vector3, S::Tangent, "float3(0,0,1)"},
                {"Emission", "発光", V::Vector3, S::Generic, "float3(0,0,0)"},
                {"Occlusion", "遮蔽", V::Float, S::Generic, "1"},
                {"Alpha", "透明度", V::Float, S::Generic, "-1"},
                {"Cutoff", "切り抜き閾値", V::Float, S::Generic, "gGraphCutoff"},
                {"WorldNormal", "法線（ワールド）", V::Vector3, S::World, "input.normal"}};
    case T::VertexOutput:
        return {{"Offset", "頂点オフセット（ローカル）", V::Vector3, S::Object, "float3(0,0,0)"},
                {"Normal", "変形後の法線（ローカル）", V::Vector3, S::Object, "graphObjectNormal"}};
    case T::UVTransform:
        return {{"UV", "UV", V::Vector2, S::Generic, "transformedUV.xy"},
                {"Offset", "移動量", V::Vector2, S::Generic, "float2(0,0)"},
                {"Scale", "拡縮", V::Vector2, S::Generic, "float2(1,1)"},
                {"Rotation", "回転（rad）", V::Float, S::Generic, "0"}};
    case T::TextureReference:
    case T::Color:
    case T::Float:
    case T::Vector2:
    case T::Vector3:
    case T::Vector4:
    case T::Time:
    case T::UV:
    case T::Normal:
    case T::WorldPosition:
    case T::ObjectPosition:
    case T::ScreenUV:
        return {};
    case T::Combine:
        return {{"X", "X", V::Float, S::Generic, "0"},
                {"Y", "Y", V::Float, S::Generic, "0"},
                {"Z", "Z", V::Float, S::Generic, "0"},
                {"W", "W", V::Float, S::Generic, "1"}};
    case T::Noise:
        return {{"A", "座標", V::Vector2, S::Generic, "transformedUV.xy"}};
    case T::OriginalSceneColor:
    case T::LinearSceneDepth:
    case T::SceneColor:
    case T::SceneDepth:
        return {{"A", "画面UV", V::Vector2, S::Generic, "graphScreenUV"}};
    case T::NormalUnpack:
        return {{"A", "法線画像", V::Vector4}};
    case T::NormalToWorld:
        return {{"A", "接線空間の法線", V::Vector3, S::Tangent}};
    case T::NormalToTangent:
        return {{"A", "ワールド空間の法線", V::Vector3, S::World}};
    case T::Cross:
    case T::Dot:
        return {{"A", "A", V::Vector3}, {"B", "B", V::Vector3}};
    case T::Normalize:
        return {{"A", "ベクトル", V::Vector3}};
    case T::Split: {
        auto type = V::Vector4;
        auto link = InputLink(n, 0);
        if (const auto* src = FindNode(link.nodeId)) {
            auto pins = OutputPins(*src);
            for (const auto& p : pins)
                if (p.name == link.pin)
                    type = p.type;
        }
        return {{"A", "値", type}};
    }
    case T::Smoothstep:
        return {{"Min", "最小", numeric}, {"Max", "最大", numeric}, {"Value", "値", numeric}};
    default: {
        std::vector<Pin> pins;
        for (int i = 0; i < Info(n.type).inputs; ++i)
            pins.push_back({i == 0   ? "A"
                            : i == 1 ? "B"
                                     : "T",
                            i == 0   ? "A"
                            : i == 1 ? "B"
                                     : "T",
                            n.type == T::Lerp && i == 2 && !n.legacy ? V::Float : numeric});
        return pins;
    }
    }
}
bool ShaderGraphEditor::CanConnect(int source, const std::string& sourcePin, int target,
                                   const std::string& name, std::string& error) const {
    const auto* a = FindNode(source);
    const auto* b = FindNode(target);
    if (!b) {
        error = "接続先がありません。";
        return false;
    }
    auto pins = InputPins(*b);
    auto to = std::find_if(pins.begin(), pins.end(), [&](const auto& p) { return p.name == name; });
    if (to == pins.end()) {
        error = "接続先の入力がありません。";
        return false;
    }
    if (!source) {
        error.clear();
        return true;
    }
    if (!a) {
        error = "接続元がありません。";
        return false;
    }
    std::set<int> visited;
    if (DependsOn(source, target, visited)) {
        error = "循環参照になるため接続できません。";
        return false;
    }
    auto outputs = OutputPins(*a);
    const auto outputName = (a->type == T::Subgraph && sourcePin == "Value" && !outputs.empty())
                                ? outputs.front().name
                                : sourcePin;
    auto from = std::find_if(outputs.begin(), outputs.end(),
                             [&](const auto& p) { return p.name == outputName; });
    if (from == outputs.end()) {
        error = "接続元のピンがありません。";
        return false;
    }
    if (b->type == T::Reroute && (b->resultType != from->type || b->resultSpace != from->space)) {
        ShaderGraphEditor probe;
        probe.Restore(Capture());
        auto* relay = const_cast<Node*>(probe.FindNode(target));
        relay->resultType = from->type;
        relay->resultSpace = from->space;
        for (const auto& n : probe.nodes_)
            for (size_t i = 0; i < probe.InputPins(n).size(); ++i) {
                const auto l = probe.InputLink(n, static_cast<int>(i));
                if (l.nodeId == target &&
                    !probe.CanConnect(target, "Value", n.id, probe.InputPins(n)[i].name, error))
                    return false;
            }
        error.clear();
        return true;
    }
    bool match = from->type == to->type || (from->type == V::Float && to->type != V::Texture2D);
    if (!b->legacy && !(b->type == T::Lerp && name == "T") &&
        (b->type == T::Abs || b->type == T::Floor || b->type == T::Step || b->type == T::Min ||
         b->type == T::Max || b->type == T::Clamp || Math(b->type) || b->type == T::Saturate ||
         b->type == T::OneMinus || b->type == T::Sine || b->type == T::Cosine ||
         b->type == T::Fraction || b->type == T::Split)) {
        match = from->type != V::Texture2D;
        for (size_t i = 0; i < pins.size(); ++i)
            if (pins[i].name != name) {
                auto other = InputLink(*b, static_cast<int>(i));
                if (auto* n = FindNode(other.nodeId)) {
                    for (const auto& p : OutputPins(*n))
                        if (p.name == other.pin && p.type != V::Float && from->type != V::Float &&
                            p.type != from->type && !(b->type == T::Lerp && pins[i].name == "T"))
                            match = false;
                }
            }
    }
    if ((Math(b->type) || b->type == T::Dot || b->type == T::Cross) && from->space != S::Generic) {
        for (size_t i = 0; i < pins.size(); ++i)
            if (pins[i].name != name) {
                const auto other = InputLink(*b, static_cast<int>(i));
                if (const auto* n = FindNode(other.nodeId))
                    for (const auto& p : OutputPins(*n))
                        if (p.name == other.pin && p.space != S::Generic &&
                            p.space != from->space) {
                            error =
                                "異なる座標空間のベクトルを混ぜられません。空間変換ノードを使用してください。";
                            return false;
                        }
            }
    }
    if (!match) {
        error = from->type == V::Texture2D
                    ? "画像はTexture Sampleで読み取ってから接続してください。"
                    : "ピンの型が一致しません。成分分離・結合ノードで変換してください。";
        return false;
    }
    if (from->space != S::Generic && to->space != S::Generic && from->space != to->space) {
        error = "座標空間が一致しません。法線の空間変換ノードを使ってください。";
        return false;
    }
    error.clear();
    return true;
}
bool ShaderGraphEditor::Connect(int source, const std::string& sourcePin, int target,
                                const std::string& name, std::string& error) {
    if (!CanConnect(source, sourcePin, target, name, error))
        return false;
    const auto before = Capture();
    const auto* src = FindNode(source);
    if (src) {
        const auto ports = OutputPins(*src);
        auto port = std::find_if(ports.begin(), ports.end(), [&](const auto& p) {
            return p.name == sourcePin || (src->type == T::Subgraph && sourcePin == "Value" &&
                                           p.name == ports.front().name);
        });
        if (port != ports.end())
            for (auto& n : nodes_)
                if (n.id == target && n.type == T::Reroute) {
                    n.resultType = port->type;
                    n.resultSpace = port->space;
                }
    }
    for (auto& n : nodes_)
        if (n.id == target) {
            const auto pins = InputPins(n);
            auto actualPin = sourcePin;
            if (const auto* connectedSource = FindNode(source);
                connectedSource && connectedSource->type == T::Subgraph && actualPin == "Value") {
                const auto ports = OutputPins(*connectedSource);
                if (!ports.empty())
                    actualPin = ports.front().name;
            }
            n.connections[name] = {source, actualPin};
            for (size_t i = 0; i < pins.size() && i < 3; ++i)
                if (pins[i].name == name)
                    (i == 0 ? n.inputA : i == 1 ? n.inputB : n.inputC) = source;
        }
    for (size_t pass = 0; pass < nodes_.size(); ++pass) {
        bool changed = false;
        for (auto& n : nodes_)
            if (n.type == T::Reroute) {
                const auto l = InputLink(n, 0);
                if (const auto* sourceNode = FindNode(l.nodeId))
                    for (const auto& p : OutputPins(*sourceNode))
                        if (p.name == l.pin &&
                            (n.resultType != p.type || n.resultSpace != p.space)) {
                            n.resultType = p.type;
                            n.resultSpace = p.space;
                            changed = true;
                        }
            }
        if (!changed)
            break;
    }
    Record(before);
    return true;
}
bool ShaderGraphEditor::SetTexture(int id, const std::string& guid, bool srgb) {
    const auto before = Capture();
    for (auto& n : nodes_)
        if (n.id == id && n.type == T::TextureReference) {
            n.textureGuid = guid;
            n.srgb = srgb;
            Record(before);
            return true;
        }
    return false;
}
bool ShaderGraphEditor::SetSettings(const Settings& settings) {
    if (settings.postScope < 0 || settings.postScope > 2 || !std::isfinite(settings.cutoff) ||
        settings.cutoff < 0 || settings.cutoff > 1 || static_cast<int>(settings.domain) < 0 ||
        static_cast<int>(settings.domain) > 3 || static_cast<int>(settings.blend) < 0 ||
        static_cast<int>(settings.blend) > 3)
        return false;
    if (settings.domain != Domain::Function &&
        std::count_if(nodes_.begin(), nodes_.end(),
                      [](const auto& n) { return n.type == T::FunctionOutput; }) > 1) {
        status_ = "種類を変更する前に、余分な関数出力を削除してください。";
        return false;
    }
    const auto before = Capture();
    settings_ = settings;
    for (auto& n : nodes_)
        if (IsMainOutput(n.type)) {
            const auto next = settings.domain == Domain::Function      ? T::FunctionOutput
                              : settings.domain == Domain::PBR         ? T::Surface
                              : settings.domain == Domain::PostProcess ? T::PostOutput
                                                                       : T::Output;
            if (n.type != next) {
                auto color = InputLink(n, 0);
                n.type = next;
                n.connections.clear();
                n.inputA = color.nodeId;
                n.inputB = n.inputC = 0;
                n.connections[settings.domain == Domain::Function ? "Value"
                              : settings.domain == Domain::PBR    ? "BaseColor"
                                                                  : "Color"] = color;
                n.legacy = false;
            }
        }
    Record(before);
    return true;
}

float ShaderGraphEditor::NodeHeight(const Node& node) const {
    return (std::max)(164.f, 84.f + static_cast<float>((std::max)(InputPins(node).size(),
                                                                  OutputPins(node).size())) *
                                        28.f);
}
