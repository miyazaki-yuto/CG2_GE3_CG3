#include "ShaderGraphCompiler.h"
#include <algorithm>
using E = ShaderGraphEditor;
using T = E::NodeType;
using V = E::ValueType;
using P = E::PreviewChannel;
std::unique_ptr<E> ShaderGraphCompiler::Visualize(const E& source, P channel, int nodeId,
                                                  const std::string& pin,
                                                  std::vector<E::Diagnostic>& errors) {
    auto graph = std::make_unique<E>();
    graph->Restore(source.Capture());
    if (channel == P::Final)
        return graph;
    if (source.settings_.domain == E::Domain::Function) {
        errors.push_back({0, "材質の呼び出し元からプレビューしてください。"});
        return {};
    }
    if (source.settings_.domain == E::Domain::PostProcess &&
        (channel == P::Normal || channel == P::Roughness || channel == P::Metallic)) {
        errors.push_back({0, "法線・粗さ・金属度はモデル材質で確認してください。"});
        return {};
    }
    // Rewire a private copy before expansion, so selected subgraph outputs keep their IDs.
    auto main = std::find_if(graph->nodes_.begin(), graph->nodes_.end(),
                             [&](const auto& n) { return graph->IsMainOutput(n.type); });
    if (main == graph->nodes_.end()) {
        errors.push_back({0, "出力ノードがありません。"});
        return {};
    }
    const int outputId = main->id;
    const bool pbr = main->type == T::Surface;
    const auto link = [&](const char* name) {
        auto inputs = graph->InputPins(*main);
        for (size_t i = 0; i < inputs.size(); ++i)
            if (inputs[i].name == name)
                return graph->InputLink(*main, static_cast<int>(i));
        return E::Link{};
    };
    E::Link value;
    std::string fallback = "float4(1,1,1,1)";
    bool normal = false;
    switch (channel) {
    case P::BaseColor:
        value = link(pbr ? "BaseColor" : "Color");
        fallback = "gMaterialColor";
        break;
    case P::Roughness:
        value = pbr ? link("Roughness") : E::Link{};
        fallback = "gMaterialRoughness";
        break;
    case P::Metallic:
        value = pbr ? link("Metallic") : E::Link{};
        fallback = "gMaterialMetallic";
        break;
    case P::Alpha:
        value = link("Alpha");
        fallback = "gMaterialColor.a";
        if (!value.nodeId) {
            value = link(pbr ? "BaseColor" : "Color");
        }
        break;
    case P::Normal:
        value = pbr ? link("WorldNormal") : E::Link{};
        normal = true;
        if (!value.nodeId && pbr) {
            value = link("Normal");
            if (value.nodeId) {
                E::Node convert;
                convert.id = graph->nextNodeId_++;
                convert.type = T::NormalToWorld;
                convert.name = "Preview normal space";
                convert.connections["A"] = value;
                graph->nodes_.push_back(convert);
                value = {convert.id, "Value"};
            }
        }
        if (!value.nodeId) {
            E::Node n;
            n.id = graph->nextNodeId_++;
            n.type = T::Normal;
            n.name = "Preview normal";
            graph->nodes_.push_back(n);
            value = {n.id, "Value"};
        }
        break;
    case P::Node:
        value = {nodeId, pin};
        if (!graph->FindNode(nodeId)) {
            errors.push_back({nodeId, "プレビューするノードを選んでください。"});
            return {};
        }
        break;
    default:
        break;
    }
    V type = normal ? V::Vector3
             : (channel == P::Roughness || channel == P::Metallic || channel == P::Alpha)
                 ? V::Float
                 : V::Vector4;
    if (value.nodeId) {
        const auto pins = graph->OutputPins(*graph->FindNode(value.nodeId));
        if (graph->FindNode(value.nodeId)->type == T::Subgraph && value.pin == "Value" &&
            !pins.empty())
            value.pin = pins.front().name;
        auto p = std::find_if(pins.begin(), pins.end(),
                              [&](const auto& p) { return p.name == value.pin; });
        if (p == pins.end()) {
            errors.push_back({nodeId, "出力ピンがありません。"});
            return {};
        }
        type = p->type;
        if (type == V::Texture2D) {
            E::Node sample;
            sample.id = graph->nextNodeId_++;
            sample.type = T::TextureSample;
            sample.name = "Preview sample";
            sample.connections["Texture"] = value;
            graph->nodes_.push_back(sample);
            value = {sample.id, "Value"};
            type = V::Vector4;
        }
    }
    E::Node convert;
    convert.id = graph->nextNodeId_++;
    convert.type = T::CustomHLSL;
    convert.name = "Preview channel";
    convert.resultType = V::Vector4;
    std::string expression = fallback;
    if (value.nodeId) {
        convert.functionInputs = {{"Value", "Value", type}};
        convert.connections["Value"] = value;
        expression = "Value";
    }
    if (normal && type == V::Vector4)
        expression = "(" + expression + ").xyz";
    if (normal)
        convert.hlslCode = "return float4((" + expression + ")*0.5+0.5,1);";
    else if (channel == P::Alpha) {
        if (type == V::Vector4)
            expression = "(" + expression + ").a";
        else if (type != V::Float)
            expression = "(" + expression + ").x";
        convert.hlslCode = "return float4((" + expression + ").xxx,1);";
    } else if (type == V::Float)
        convert.hlslCode = "return float4((" + expression + ").xxx,1);";
    else if (type == V::Vector2)
        convert.hlslCode = "return float4(" + expression + ",0,1);";
    else if (type == V::Vector3)
        convert.hlslCode = "return float4(" + expression + ",1);";
    else
        convert.hlslCode = "return float4((" + expression + ").rgb,1);";
    graph->nodes_.push_back(convert);
    auto* output = const_cast<E::Node*>(graph->FindNode(outputId));
    output->type = source.settings_.domain == E::Domain::PostProcess ? T::PostOutput : T::Output;
    output->inputA = output->inputB = output->inputC = 0;
    output->connections = {{"Color", {convert.id, "Value"}}};
    // Diagnostic channels are opaque; scene-reading materials keep their required phase.
    if (graph->settings_.domain != E::Domain::PostProcess)
        graph->settings_.domain = E::Domain::Unlit;
    if (graph->settings_.blend != E::Blend::Transparent &&
        graph->settings_.blend != E::Blend::Additive)
        graph->settings_.blend = E::Blend::Opaque;
    // Keep property declarations (including visibility controllers), but remove unreachable
    // expressions. This also avoids compiling unrelated broken HLSL during output inspection.
    std::set<int> reachable;
    std::vector<int> pending{outputId};
    for (const auto& n : graph->nodes_)
        if (n.type == T::VertexOutput)
            pending.push_back(n.id);
    while (!pending.empty()) {
        const int id = pending.back();
        pending.pop_back();
        if (!reachable.insert(id).second)
            continue;
        const auto* n = graph->FindNode(id);
        if (!n)
            continue;
        for (size_t i = 0; i < graph->InputPins(*n).size(); ++i) {
            auto l = graph->InputLink(*n, static_cast<int>(i));
            if (l.nodeId)
                pending.push_back(l.nodeId);
        }
    }
    std::erase_if(graph->nodes_, [&](const auto& n) {
        return !reachable.contains(n.id) && !E::IsParameter(n.type);
    });
    return graph;
}
