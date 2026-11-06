#include "VisualScriptMaterialNodes.h"
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using P = VisualScriptPinDefinition;
bool MaterialNodes::IsNode(N t) {
    return t == N::SetMaterialFloat ||
           (t >= N::AssignMaterialAsset && t <= N::PreloadMaterialTextures);
}
bool MaterialNodes::IsGet(N t) {
    return t == N::GetMaterialFloat || t == N::GetMaterialColor || t == N::GetMaterialVector2 ||
           t == N::GetMaterialVector3 || t == N::GetMaterialVector4 || t == N::GetMaterialBoolean ||
           t == N::GetMaterialInteger;
}
bool MaterialNodes::IsTween(N t) {
    return t == N::TweenMaterialFloat || t == N::TweenMaterialColor;
}
ShaderParameterType MaterialNodes::ValueType(N t) {
    using S = ShaderParameterType;
    if (t == N::SetMaterialColor || t == N::GetMaterialColor || t == N::TweenMaterialColor ||
        t == N::SetMaterialVector4 || t == N::GetMaterialVector4)
        return S::Float4;
    if (t == N::SetMaterialVector2 || t == N::GetMaterialVector2)
        return S::Float2;
    if (t == N::SetMaterialVector3 || t == N::GetMaterialVector3)
        return S::Float3;
    if (t == N::SetMaterialBoolean || t == N::GetMaterialBoolean)
        return S::Bool;
    if (t == N::SetMaterialInteger || t == N::GetMaterialInteger)
        return S::Int;
    return S::Float;
}
const std::vector<P>& MaterialNodes::Inputs(N t) {
    static const std::vector<P> target{{"対象", T::GameObject}},
        action{{"実行", T::Execution}, {"対象", T::GameObject}},
        scalar{{"実行", T::Execution}, {"対象", T::GameObject}, {"値", T::Float}},
        boolean{{"実行", T::Execution}, {"対象", T::GameObject}, {"値", T::Boolean}},
        vector{{"実行", T::Execution}, {"対象", T::GameObject}, {"XYZ", T::Vector3}},
        xy{{"実行", T::Execution}, {"対象", T::GameObject}, {"X", T::Float}, {"Y", T::Float}},
        rgba{{"実行", T::Execution},
             {"対象", T::GameObject},
             {"RGB / XYZ", T::Vector3},
             {"Alpha / W", T::Float}},
        tween{{"実行", T::Execution},
              {"対象", T::GameObject},
              {"開始値", T::Float},
              {"終了値", T::Float},
              {"時間", T::Float}},
        tweenColor{{"実行", T::Execution},  {"対象", T::GameObject}, {"開始RGB", T::Vector3},
                   {"開始Alpha", T::Float}, {"終了RGB", T::Vector3}, {"終了Alpha", T::Float},
                   {"時間", T::Float}};
    if (IsGet(t))
        return target;
    if (t == N::TweenMaterialFloat)
        return tween;
    if (t == N::TweenMaterialColor)
        return tweenColor;
    if (t == N::SetMaterialVector2)
        return xy;
    if (t == N::SetMaterialVector3)
        return vector;
    if (t == N::SetMaterialColor) {
        static const std::vector<P> color{{"実行", T::Execution},
                                          {"対象", T::GameObject},
                                          {"色（RGB）", T::Vector3},
                                          {"透明度（A）", T::Float}};
        return color;
    }
    if (t == N::SetMaterialVector4)
        return rgba;
    if (t == N::SetMaterialBoolean)
        return boolean;
    if (t == N::SetMaterialFloat || t == N::SetMaterialInteger)
        return scalar;
    return action;
}
const std::vector<P>& MaterialNodes::Outputs(N t) {
    static const std::vector<P> action{{"次", T::Execution}},
        tween{{"開始", T::Execution}, {"完了", T::Execution}}, scalar{{"値", T::Float}},
        boolean{{"値", T::Boolean}}, xy{{"X", T::Float}, {"Y", T::Float}},
        vector{{"XYZ", T::Vector3}}, rgba{{"RGB / XYZ", T::Vector3}, {"Alpha / W", T::Float}};
    if (t == N::GetMaterialColor) {
        static const std::vector<P> color{{"色（RGB）", T::Vector3}, {"透明度（A）", T::Float}};
        return color;
    }
    if (IsTween(t))
        return tween;
    if (!IsGet(t))
        return action;
    const auto type = ValueType(t);
    if (type == ShaderParameterType::Bool)
        return boolean;
    if (type == ShaderParameterType::Float2)
        return xy;
    if (type == ShaderParameterType::Float3)
        return vector;
    if (type == ShaderParameterType::Float4)
        return rgba;
    return scalar;
}

bool MaterialNodes::IsSetter(N t) {
    return t == N::SetMaterialFloat || t == N::SetMaterialColor || t == N::SetMaterialVector2 ||
           t == N::SetMaterialVector3 || t == N::SetMaterialVector4 || t == N::SetMaterialBoolean ||
           t == N::SetMaterialInteger;
}
const char* MaterialNodes::FriendlyName(N t) {
    if (IsSetter(t))
        return "見た目の項目を変更";
    switch (t) {
    case N::AssignMaterialAsset:
        return "材質アセットを切り替える";
    case N::GetMaterialFloat:
        return "材質の数値を取得";
    case N::GetMaterialColor:
        return "材質の色を取得";
    case N::TweenMaterialFloat:
        return "材質の数値を徐々に変える";
    case N::TweenMaterialColor:
        return "材質の色を徐々に変える";
    case N::ResetMaterialParameter:
        return "材質の実行時変更を解除";
    default:
        return VisualScriptGraph::GetNodeDisplayName(t);
    }
}
bool MaterialNodes::SelectParameter(VisualScriptGraph& graph, int id,
                                    const ShaderParameterDefinition& field, std::string& error) {
    auto* n = graph.FindNode(id);
    if (!n || !IsSetter(n->type)) {
        error = "項目選択で変更できるのは材質の設定ノードです。";
        return false;
    }
    using S = ShaderParameterType;
    const N next = field.type == S::Bool     ? N::SetMaterialBoolean
                   : field.type == S::Int    ? N::SetMaterialInteger
                   : field.type == S::Float2 ? N::SetMaterialVector2
                   : field.type == S::Float3 ? N::SetMaterialVector3
                   : field.type == S::Float4
                       ? (field.color ? N::SetMaterialColor : N::SetMaterialVector4)
                       : N::SetMaterialFloat;
    const auto old = *n;
    // A field switch must not reinterpret a connected value (RGB, W, XY use different contracts).
    if (next != n->type)
        for (const auto& l : graph.GetLinks())
            if (l.targetNodeId == id && l.targetPinIndex >= 2) {
                error =
                    "接続中の値と項目の型が変わります。値の接続を外してから項目を選んでください。";
                return false;
            }
    n->type = next;
    n->name = VisualScriptGraph::GetNodeDisplayName(next);
    n->stringValue = field.id.empty() ? field.name : field.id;
    if (old.stringValue != n->stringValue || old.type != next) {
        const auto& v = field.defaultValue;
        n->vectorValue = {v.floats[0], v.floats[1], v.floats[2]};
        n->floatValue = field.type == S::Float4 ? v.floats[3]
                        : field.type == S::Int  ? static_cast<float>(v.integer)
                                                : v.floats[0];
        n->boolValue = v.integer != 0;
    }
    error.clear();
    return true;
}

bool MaterialNodes::ConnectBrightness(VisualScriptGraph& graph, int source, int output, int target,
                                      int input, std::string& error) {
    const auto* from = graph.FindNode(source);
    const auto* to = graph.FindNode(target);
    if (!from || !to || from->type != N::GetMaterialColor || output != 0) {
        error = "色の出力が変更されています。接続をやり直してください。";
        return false;
    }
    const auto pins = VisualScriptGraph::GetInputPins(*to);
    if (input < 0 || input >= static_cast<int>(pins.size()) || pins[input].type != T::Float) {
        error = "接続先には数値の入力を選んでください。";
        return false;
    }
    auto edited = graph;
    const int bridge =
        edited.AddNode(N::ColorBrightness, (from->x + to->x) * .5f, (from->y + to->y) * .5f + 64)
            .id;
    if (!edited.Connect(source, output, bridge, 0, &error) ||
        !edited.Connect(bridge, 0, target, input, &error))
        return false;
    graph = std::move(edited);
    error.clear();
    return true;
}
