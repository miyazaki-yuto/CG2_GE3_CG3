#include "ShaderGraphCompiler.h"
#include <algorithm>
#include <functional>
#include <sstream>
namespace {
using E = ShaderGraphEditor;
using T = E::NodeType;
using V = E::ValueType;
std::string Text(const std::filesystem::path& p) {
    auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::string Hlsl(V t) {
    return t == V::Float     ? "float"
           : t == V::Vector2 ? "float2"
           : t == V::Vector3 ? "float3"
                             : "float4";
}
bool Parameter(T t) {
    return t == T::Color || t == T::Float || t == T::Vector2 || t == T::Vector3 || t == T::Vector4;
}
} // namespace
std::string ShaderGraphCompiler::Generate(const E& graph, Stage stage,
                                          std::vector<E::Diagnostic>& errors) {
    auto expanded = Expand(graph, errors);
    return expanded ? GenerateExpanded(*expanded, stage, errors) : std::string{};
}
std::string ShaderGraphCompiler::GenerateExpanded(const E& graph, Stage stage,
                                                  std::vector<E::Diagnostic>& errors) {
    if (!graph.ValidateStructure(errors))
        return {};
    const bool vertex = stage == Stage::Vertex, shadow = stage == Stage::ShadowPixel,
               compute = stage == Stage::Compute;
    const bool post = graph.settings_.domain == E::Domain::PostProcess;
    const bool sampleLevel = vertex || compute;
    if (shadow && (graph.settings_.blend == E::Blend::Transparent ||
                   graph.settings_.blend == E::Blend::Additive))
        return "float4 main():SV_TARGET{return 0;}";
    if (post && vertex) {
        errors.push_back({0, "画面効果グラフに頂点シェーダーはありません。"});
        return {};
    }
    if (compute && !post) {
        errors.push_back({0, "Compute出力には画面効果グラフを選んでください。"});
        return {};
    }
    const E::Node* output = nullptr;
    const E::Node* deformation = nullptr;
    int offset = 0;
    std::map<int, int> textureSlots;
    std::set<std::string> parameterNames;
    std::ostringstream constants;
    for (const auto& n : graph.nodes_) {
        if (graph.IsMainOutput(n.type))
            output = &n;
        if (n.type == T::VertexOutput)
            deformation = &n;
        if (Parameter(n.type) && !n.internalLiteral) {
            if (offset >= 256)
                errors.push_back({n.id, "公開パラメーターは256バイト（最大16項目）までです。"});
            if (!parameterNames.insert(graph.ParameterName(n)).second)
                errors.push_back({n.id, "公開名が重複しています。"});
            constants << "    float4 gParameter" << n.id << ";\n";
            offset += 16;
        }
        if (n.type == T::TextureReference) {
            if (textureSlots.size() >= 8)
                errors.push_back({n.id, "画像参照は最大8枚です。"});
            textureSlots[n.id] = static_cast<int>(textureSlots.size());
        }
        if (post && (n.type == T::VertexOutput || n.type == T::Surface))
            errors.push_back({n.id, "画面効果では表面・頂点出力を使えません。"});
    }
    if (!output)
        return {};
    if ((post && output->type != T::PostOutput) ||
        (graph.settings_.domain == E::Domain::PBR && output->type != T::Surface))
        errors.push_back({output->id, "グラフの種類と出力ノードが一致しません。"});
    std::set<int> emitted;
    std::ostringstream body, functions;
    std::set<std::string> includes;
    std::function<std::string(const E::Node&, const std::string&)> emit;
    const auto sourceType = [&](const E::Node& n, const std::string& pin) {
        for (const auto& p : graph.OutputPins(n))
            if (p.name == pin)
                return p.type;
        return V::Vector4;
    };
    std::function<std::string(const E::Node&, int)> input = [&](const E::Node& n, int i) {
        const auto pins = graph.InputPins(n);
        const auto& target = pins[static_cast<size_t>(i)];
        const auto link = graph.InputLink(n, i);
        if (const auto* source = graph.FindNode(link.nodeId)) {
            auto value = emit(*source, link.pin);
            const auto type = sourceType(*source, link.pin);
            if (type == V::Float && target.type != V::Float && target.type != V::Texture2D)
                value = "(" + value + ")" +
                        (target.type == V::Vector2   ? ".xx"
                         : target.type == V::Vector3 ? ".xxx"
                                                     : ".xxxx");
            return value;
        }
        if (target.fallback.empty()) {
            errors.push_back({n.id, "入力 " + target.label + " が未接続です。"});
            return Hlsl(target.type) + "(0)";
        }
        return target.fallback;
    };
    emit = [&](const E::Node& n, const std::string& pin) -> std::string {
        const std::string var = "node" + std::to_string(n.id);
        if (n.type == T::TextureReference)
            return "gGraphTextures[" + std::to_string(textureSlots[n.id]) + "]";
        if (n.type == T::Reroute && n.resultType == V::Texture2D)
            return input(n, 0);
        const auto suffix = n.type == T::Split ? pin == "X"    ? ".x"
                                                 : pin == "Y"  ? ".y"
                                                 : pin == "Z"  ? ".z"
                                                 : pin == "W"  ? ".w"
                                                 : pin == "XY" ? ".xy"
                                                               : ".xyz"
                                               : "";
        if (emitted.contains(n.id))
            return var + suffix;
        std::vector<std::string> a;
        for (size_t i = 0; i < graph.InputPins(n).size(); ++i)
            a.push_back(input(n, static_cast<int>(i)));
        std::string expression;
        V type = V::Vector4;
        auto pins = graph.OutputPins(n);
        if (!pins.empty())
            type = pins[0].type;
        switch (n.type) {
        case T::CustomHLSL: {
            std::string function = "GraphCustom" + std::to_string(n.id);
            functions << "#line 1 \"ShaderGraphNode_" << (n.originId ? n.originId : n.id) << "\"\n"
                      << Hlsl(n.resultType) << " " << function << "(";
            for (size_t i = 0; i < n.functionInputs.size(); ++i) {
                if (i)
                    functions << ",";
                const auto& p = n.functionInputs[i];
                functions << (p.type == V::Texture2D ? "Texture2D<float4>" : Hlsl(p.type)) << " "
                          << p.name;
            }
            functions << "){\n" << n.hlslCode << "\n}\n";
            if (!n.includePath.empty())
                includes.insert(n.includePath);
            expression = function + "(";
            for (size_t i = 0; i < a.size(); ++i) {
                if (i)
                    expression += ",";
                expression += a[i];
            }
            expression += ")";
            break;
        }
        case T::CameraPosition:
            expression = "gGraphCamera.xyz";
            break;
        case T::ViewDirection:
            expression = "GraphSafeNormal(gGraphCamera.xyz-input.worldPosition)";
            break;
        case T::Fresnel:
            expression = "pow(saturate(1-dot(GraphSafeNormal(" + a[0] + "),GraphSafeNormal(" +
                         a[1] + "))),max(" + a[2] + ",1e-4))";
            break;
        case T::TextureSampleLevel:
            expression = a[0] + ".SampleLevel(gSampler," + a[1] + ",max(" + a[2] + ",0))";
            break;
        case T::Abs:
            expression = "abs(" + a[0] + ")";
            break;
        case T::Floor:
            expression = "floor(" + a[0] + ")";
            break;
        case T::Step:
            expression = "step(" + a[0] + "," + a[1] + ")";
            break;
        case T::Min:
            expression = "min(" + a[0] + "," + a[1] + ")";
            break;
        case T::Max:
            expression = "max(" + a[0] + "," + a[1] + ")";
            break;
        case T::Clamp:
            expression =
                "clamp(" + a[0] + ",min(" + a[1] + "," + a[2] + "),max(" + a[1] + "," + a[2] + "))";
            break;
        case T::Reflect:
            expression = "reflect(GraphSafeNormal(" + a[0] + "),GraphSafeNormal(" + a[1] + "))";
            break;
        case T::Triplanar:
            expression = "GraphTriplanar(" + a[0] + ",gSampler," + a[1] + "," + a[2] + "," + a[3] +
                         "," + a[4] + ")";
            break;

        case T::Color:
            expression = "gParameter" + std::to_string(n.id);
            break;
        case T::Float:
            expression = "gParameter" + std::to_string(n.id) + (n.legacy ? ".xxxx" : ".x");
            break;
        case T::Vector2:
            expression = "gParameter" + std::to_string(n.id) + ".xy";
            break;
        case T::Vector3:
            expression = "gParameter" + std::to_string(n.id) + ".xyz";
            break;
        case T::Vector4:
            expression = "gParameter" + std::to_string(n.id);
            break;
        case T::Time:
            expression = "gGraphTime";
            break;
        case T::UV:
            expression = n.legacy ? "float4(transformedUV.xy,0,1)" : "transformedUV.xy";
            break;
        case T::ScreenUV:
            if (vertex || shadow)
                errors.push_back({n.id, "画面UVはピクセル・画面効果で使用してください。"});
            expression = "graphScreenUV";
            break;
        case T::Normal:
            expression = "GraphSafeNormal(input.normal)";
            if (n.legacy)
                expression = "float4(" + expression + ",1)";
            break;
        case T::WorldPosition:
            expression = n.legacy ? "float4(input.worldPosition,1)" : "input.worldPosition";
            break;
        case T::ObjectPosition:
            expression = "graphObjectPosition";
            break;
        case T::Texture:
            expression = "gTexture." +
                         std::string(sampleLevel ? "SampleLevel(gSampler,(" : "Sample(gSampler,(") +
                         a[0] + ").xy" + (post ? "*gGraphView.xy/gGraphView.zw" : "") +
                         (sampleLevel ? ",0)" : ")") + " * gMaterialColor";
            break;
        case T::TextureSample:
            expression = a[0] + (sampleLevel ? ".SampleLevel(gSampler," : ".Sample(gSampler,") +
                         a[1] + (sampleLevel ? ",0)" : ")");
            break;
        case T::UVTransform:
            expression = "GraphUV(" + a[0] + "," + a[1] + "," + a[2] + "," + a[3] + ")";
            break;
        case T::Noise:
            expression = "GraphNoise(" + a[0] + ")";
            break;
        case T::Add:
            expression = a[0] + " + " + a[1];
            break;
        case T::Subtract:
            expression = a[0] + " - " + a[1];
            break;
        case T::Multiply:
            expression = a[0] + " * " + a[1];
            break;
        case T::Divide:
            expression = a[0] + " / ((step(0," + a[1] + ")*2-1)*max(abs(" + a[1] + "),1e-6))";
            break;
        case T::Power:
            expression = "pow(max(" + a[0] + ",1e-6)," + a[1] + ")";
            break;
        case T::Lerp:
            expression =
                "lerp(" + a[0] + "," + a[1] + ",saturate(" + a[2] + (n.legacy ? ".x" : "") + "))";
            break;
        case T::Smoothstep:
            expression = "smoothstep(" + a[0] + "," + a[0] + "+max(" + a[1] + "-" + a[0] +
                         ",1e-6)," + a[2] + ")";
            break;
        case T::Saturate:
            expression = "saturate(" + a[0] + ")";
            break;
        case T::OneMinus:
            expression = "1-" + a[0];
            break;
        case T::Sine:
            expression = "sin(" + a[0] + ")";
            break;
        case T::Cosine:
            expression = "cos(" + a[0] + ")";
            break;
        case T::Fraction:
            expression = "frac(" + a[0] + ")";
            break;
        case T::Normalize:
            expression = "GraphSafeNormal(" + a[0] + ")";
            break;
        case T::Dot:
            expression = "dot(" + a[0] + "," + a[1] + ")";
            break;
        case T::Cross:
            expression = "cross(" + a[0] + "," + a[1] + ")";
            break;
        case T::Combine:
            expression = "float4(" + a[0] + "," + a[1] + "," + a[2] + "," + a[3] + ")";
            break;
        case T::Split: {
            auto source = graph.InputLink(n, 0);
            const auto* value = graph.FindNode(source.nodeId);
            auto sourceShape = value ? sourceType(*value, source.pin) : V::Vector4;
            expression = sourceShape == V::Vector2   ? "float4(" + a[0] + ",0,1)"
                         : sourceShape == V::Vector3 ? "float4(" + a[0] + ",1)"
                         : sourceShape == V::Float   ? "(" + a[0] + ").xxxx"
                                                     : a[0];
            type = V::Vector4;
            break;
        }
        case T::NormalUnpack:
            expression = "GraphSafeNormal((" + a[0] + ").xyz*2-1)";
            break;
        case T::NormalToWorld:
            expression = "GraphSafeNormal(mul(" + a[0] + ",GraphTBN(input.normal,input.tangent)))";
            break;
        case T::NormalToTangent:
            expression = "GraphSafeNormal(mul(" + a[0] +
                         ",transpose(GraphTBN(input.normal,input.tangent))))";
            break;
        case T::Reroute:
            expression = a[0];
            break;
        case T::ScreenResolution:
            expression = "gGraphFrameSize.xy";
            break;
        case T::TexelSize:
            expression = "(1.0/max(gGraphFrameSize.xy,float2(1,1)))";
            break;
        case T::LinearSceneDepth:
        case T::OriginalSceneColor:
            if (!post || vertex || shadow)
                errors.push_back({n.originId ? n.originId : n.id,
                                  "この画面情報は画面効果グラフでのみ使用できます。"});
            expression =
                std::string(n.type == T::OriginalSceneColor ? "gGraphOriginal" : "gGraphDepth") +
                ".SampleLevel(gSampler,GraphSceneUV(" + a[0] + ",gGraphView),0)";
            if (n.type == T::LinearSceneDepth)
                expression = "GraphLinearDepth(" + expression + ")";
            break;
        case T::SceneColor:
        case T::SceneDepth:
            if (vertex || shadow ||
                (!post && graph.settings_.blend != E::Blend::Transparent &&
                 graph.settings_.blend != E::Blend::Additive))
                errors.push_back(
                    {n.originId ? n.originId : n.id,
                     "画面カラー・深度は画面効果、または透明・加算材質のピクセル側で使用してください。"});
            expression =
                std::string(n.type == T::SceneColor ? (post ? "gTexture" : "gGraphSceneColor")
                                                    : (post ? "gGraphDepth" : "gGraphSceneDepth")) +
                ".SampleLevel(gSampler,GraphSceneUV(" + a[0] + "," +
                (post ? "gGraphView" : "gGraphFrameSize") + "),0)";
            break;
        default:
            errors.push_back({n.id, "このノードから値を取得できません。"});
            expression = "float4(1,0,1,1)";
            break;
        }
        if (post &&
            (n.type == T::ViewDirection || n.type == T::Fresnel || n.type == T::Triplanar ||
             n.type == T::Normal || n.type == T::WorldPosition || n.type == T::NormalToWorld ||
             n.type == T::NormalToTangent || n.type == T::ObjectPosition))
            errors.push_back({n.id, "画面効果にはモデル座標・法線がありません。"});
        if (n.internalLiteral && Parameter(n.type)) {
            expression = Hlsl(type) + "(";
            const int count = type == V::Float     ? 1
                              : type == V::Vector2 ? 2
                              : type == V::Vector3 ? 3
                                                   : 4;
            for (int i = 0; i < count; ++i) {
                if (i)
                    expression += ",";
                expression += std::to_string(n.value[i]);
            }
            expression += ")";
        }
        emitted.insert(n.id);
        body << "#line 1 \"ShaderGraphNode_" << (n.originId ? n.originId : n.id) << "\"\n    "
             << Hlsl(type) << " " << var << " = " << expression << ";\n";
        return var + suffix;
    };
    // Emit dependencies in postorder. Keep the large expression-building frame out
    // of recursive calls so long/shared graphs do not exhaust the Windows stack.
    std::vector<std::pair<int, bool>> pending;
    const auto addInput = [&](const E::Node& n, int index) {
        const auto link = graph.InputLink(n, index);
        if (link.nodeId)
            pending.push_back({link.nodeId, false});
    };
    if (vertex && deformation)
        for (int i = 0; i < E::InputCount(*deformation); ++i)
            addInput(*deformation, i);
    if (!vertex) {
        if (shadow) {
            addInput(*output, 0);
            addInput(*output, output->type == T::Surface ? 6 : 1);
            addInput(*output, output->type == T::Surface ? 7 : 2);
        } else
            for (int i = 0; i < E::InputCount(*output); ++i)
                addInput(*output, i);
    }
    std::set<int> ready;
    while (!pending.empty()) {
        const auto [id, exit] = pending.back();
        pending.pop_back();
        if (ready.contains(id))
            continue;
        const auto* n = graph.FindNode(id);
        if (!n)
            continue;
        if (exit) {
            auto pins = graph.OutputPins(*n);
            if (!pins.empty())
                emit(*n, pins[0].name);
            ready.insert(id);
        } else {
            pending.push_back({id, true});
            for (int i = 0; i < E::InputCount(*n); ++i)
                addInput(*n, i);
        }
    }
    std::string result;
    if (vertex) {
        std::string displacement = "float3(0,0,0)", normal = "graphObjectNormal";
        if (deformation) {
            displacement = input(*deformation, 0);
            normal = input(*deformation, 1);
        }
        result = body.str() + "    skinnedPosition.xyz += " + displacement +
                 ";\n    graphObjectNormal = GraphSafeNormal(" + normal + ");\n";
    } else {
        const auto color = input(*output, 0);
        std::string alpha = "-1", cutoff = "gGraphCutoff";
        if (output->type == T::Surface) {
            alpha = input(*output, 6);
            cutoff = input(*output, 7);
        } else {
            alpha = input(*output, 1);
            cutoff = input(*output, 2);
        }
        std::string tail =
            "    float4 graphColor = " + color + ";\n    float graphAlpha = " + alpha +
            ";\n    graphColor.a = " +
            std::string(graph.InputLink(*output, output->type == T::Surface ? 6 : 1).nodeId
                            ? "saturate(graphAlpha)"
                            : "graphColor.a") +
            ";\n";
        if (graph.settings_.blend == E::Blend::AlphaClip)
            tail += "    clip(graphColor.a - " + cutoff + ");\n";
        if (shadow)
            tail += "    return float4(0,0,0,0);\n";
        else if (output->type == T::Surface) {
            const auto metal = input(*output, 1), rough = input(*output, 2),
                       normal = input(*output, 3), emission = input(*output, 4),
                       ao = input(*output, 5), world = input(*output, 8);
            const auto useWorld = graph.InputLink(*output, 8).nodeId != 0;
            if (useWorld && graph.InputLink(*output, 3).nodeId)
                errors.push_back(
                    {output->id, "法線は接線空間かワールド空間のどちらか一方を指定してください。"});
            tail +=
                "    float3 graphNormal = GraphSafeNormal(" +
                (useWorld ? world : "mul(" + normal + ",GraphTBN(input.normal,input.tangent))") +
                ");\n    float4 graphLit = EvaluateSurface(input,graphColor,graphNormal," + metal +
                "," + rough + ",gEnableLighting!=0,kLightingModePBR,saturate(" + ao +
                "));\n    return float4(graphLit.rgb+" + emission + ",graphColor.a);\n";
        } else
            tail += "    return graphColor;\n";
        result = body.str() + tail;
    }
    if (!errors.empty())
        return {};
    const auto root = std::filesystem::absolute("Shaders");
    std::string header = "#include \"" +
                         Text(root / (graph.settings_.domain == E::Domain::PBR && !shadow && !vertex
                                          ? "ShaderSurface.hlsli"
                                          : "Object3d.hlsli")) +
                         "\"\n#include \"" + Text(root / "ShaderGraphCommon.hlsli") + "\"\n";
    if (!(graph.settings_.domain == E::Domain::PBR && !shadow && !vertex))
        header += "Texture2D<float4> gTexture:register(t0);\nSamplerState gSampler:register(s0);\n";
    if (!post)
        header +=
            "Texture2D<float4> gGraphSceneColor:register(t15);Texture2D<float> gGraphSceneDepth:register(t16);\n";
    if (post)
        header += "cbuffer GraphViewport:register(b6){float4 gGraphView;}\n";
    if (post)
        header +=
            "Texture2D<float> gGraphDepth:register(t1);Texture2D<float4> gGraphOriginal:register(t2);cbuffer GraphDepthParameters:register(b8){float4 gGraphDepthParameters;}\nfloat GraphLinearDepth(float z){float n=gGraphDepthParameters.x,f=gGraphDepthParameters.y;return gGraphDepthParameters.z>.5?lerp(n,f,z):n*f/max(f-z*(f-n),1e-6); }\n";
    header += "cbuffer CustomMaterialParameters:register(b3){\n" + constants.str() +
              "}\nstatic const float gGraphCutoff = " + std::to_string(graph.settings_.cutoff) +
              ";\n";
    for (const auto& include : includes) {
        const auto* first = reinterpret_cast<const char8_t*>(include.data());
        header += "#include \"" +
                  Text(std::filesystem::absolute(
                      std::filesystem::path(std::u8string(first, first + include.size())))) +
                  "\"\n";
    }
    header += functions.str();
    if (vertex) {
        header +=
            "struct TransformationMatrix { float4x4 WVP; float4x4 World; float4x4 WorldInverseTranspose; };\ncbuffer Transform:register(b1){TransformationMatrix graphTransform;}\n";
        return header +
               "VertexShaderOutput main(VertexShaderInput vertex){\n    float4 skinnedPosition=SkinPosition(vertex.position,vertex.boneIndices,vertex.boneWeights);\n    float3 graphObjectPosition=skinnedPosition.xyz;\n    float3 graphObjectNormal=SkinDirection(vertex.normal,vertex.boneIndices,vertex.boneWeights);\n    float3 graphTangent=SkinDirection(vertex.tangent.xyz,vertex.boneIndices,vertex.boneWeights);\n    VertexShaderOutput input=(VertexShaderOutput)0; input.texcoord=vertex.texcoord; input.worldPosition=mul(skinnedPosition,graphTransform.World).xyz; input.normal=GraphSafeNormal(mul(graphObjectNormal,(float3x3)graphTransform.WorldInverseTranspose)); input.tangent=float4(GraphSafeNormal(mul(graphTangent,(float3x3)graphTransform.World)),vertex.tangent.w);\n    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);\n" +
               result +
               "    VertexShaderOutput output=input;output.position=mul(skinnedPosition,graphTransform.WVP);output.worldPosition=mul(skinnedPosition,graphTransform.World).xyz;output.objectPosition=skinnedPosition.xyz;output.normal=GraphSafeNormal(mul(graphObjectNormal,(float3x3)graphTransform.WorldInverseTranspose));return output;\n}\n";
    }
    auto function =
        "float4 GraphEvaluate(VertexShaderOutput input){\n    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;\n    float2 graphScreenUV=" +
        std::string(post ? "input.texcoord" : "input.position.xy/max(gGraphFrameSize.xy,1)") +
        ";\n    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);\n" + result +
        "}\n";
    if (compute)
        return header + function +
               "RWTexture2D<float4> gGraphOutput:register(u0);\n[numthreads(8,8,1)] void main(uint3 tid:SV_DispatchThreadID){uint width,height;gGraphOutput.GetDimensions(width,height);if(tid.x>=gGraphView.x||tid.y>=gGraphView.y)return;VertexShaderOutput input=(VertexShaderOutput)0;input.texcoord=(float2(tid.xy)+.5)/gGraphView.xy;gGraphOutput[tid.xy]=GraphEvaluate(input);}\n";
    return header + function +
           "float4 main(VertexShaderOutput input):SV_TARGET0{return GraphEvaluate(input);}\n";
}
std::string E::GenerateVertexShader(std::string& error) const {
    std::vector<Diagnostic> errors;
    auto s = ShaderGraphCompiler::Generate(*this, ShaderGraphCompiler::Stage::Vertex, errors);
    error = errors.empty() ? "" : errors.front().message;
    return s;
}
std::string E::GenerateShadowShader(std::string& error) const {
    std::vector<Diagnostic> errors;
    auto s = ShaderGraphCompiler::Generate(*this, ShaderGraphCompiler::Stage::ShadowPixel, errors);
    error = errors.empty() ? "" : errors.front().message;
    return s;
}
std::string E::GenerateComputeShader(std::string& error) const {
    std::vector<Diagnostic> errors;
    auto s = ShaderGraphCompiler::Generate(*this, ShaderGraphCompiler::Stage::Compute, errors);
    error = errors.empty() ? "" : errors.front().message;
    return s;
}
