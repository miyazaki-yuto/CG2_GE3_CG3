#include "BehaviorResources.h"
#include "VisualScriptRuntime.h"
#include "VisualScriptMaterialNodes.h"
#include "MaterialAPI.h"
#include "GameObject.h"
#include "Scene.h"
#include "ModelRendererComponent.h"
#include <cmath>
#include <limits>
namespace {
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using S = ShaderParameterType;
VisualScriptRuntime::Value Float(float n) {
    VisualScriptRuntime::Value v;
    v.type = T::Float;
    v.number = n;
    return v;
}
VisualScriptRuntime::Value Vector(Vector3 n) {
    VisualScriptRuntime::Value v;
    v.type = T::Vector3;
    v.vector = n;
    return v;
}
VisualScriptRuntime::Value Bool(bool n) {
    VisualScriptRuntime::Value v;
    v.type = T::Boolean;
    v.boolean = n;
    return v;
}
VisualScriptRuntime::Value Self(GameObject& o) {
    VisualScriptRuntime::Value v;
    v.type = T::GameObject;
    v.gameObject = &o;
    v.objectId = o.GetId();
    return v;
}
} // namespace
bool VisualScriptRuntime::EvaluateMaterial(const VisualScriptGraph& graph,
                                           const VisualScriptNode& n, int output, GameObject& owner,
                                           InputManager* input, float delta, int& budget, int depth,
                                           Value& result, std::string& error) {
    Value target;
    if (!ReadInput(graph, n, 0, Self(owner), owner, input, delta, budget, depth + 1, target, error))
        return false;
    uint32_t slot = 0;
    ShaderParameterValue value;
    if (!target.gameObject) {
        error = "材質の対象がありません。";
        return false;
    }
    if (!EngineAPI::Materials::ResolveSlot(*target.gameObject, n.inputCode, n.materialSlotName,
                                           slot, error) ||
        !EngineAPI::Materials::Get(*target.gameObject, slot, n.stringValue, value, error))
        return false;
    if (value.type != MaterialNodes::ValueType(n.type)) {
        error = "材質の型がノードの型と違います。";
        return false;
    }
    const auto& f = value.floats;
    if (value.type == S::Bool)
        result = Bool(value.integer != 0);
    else if (value.type == S::Int) {
        const float number = static_cast<float>(value.integer);
        if (static_cast<double>(number) != value.integer) {
            error = "この整数はFloatピンで正確に扱えません。C++の型付きAPIを使用してください。";
            return false;
        }
        result = Float(number);
    } else if (value.type == S::Float2)
        result = Float(f[output]);
    else if (value.type == S::Float3 || (value.type == S::Float4 && output == 0))
        result = Vector({f[0], f[1], f[2]});
    else
        result = Float(f[value.type == S::Float4 ? 3 : 0]);
    return true;
}
bool VisualScriptRuntime::ExecuteMaterial(const VisualScriptGraph& graph, const VisualScriptNode& n,
                                          GameObject& owner, InputManager* input, float delta,
                                          int& budget, std::string& error) {
    Value target;
    if (!ReadInput(graph, n, 1, Self(owner), owner, input, delta, budget, 0, target, error))
        return false;
    if (!target.gameObject) {
        error = "材質の対象がありません。";
        return false;
    }
    auto& object = *target.gameObject;
    uint32_t slot = 0;
    if (n.type == N::PreloadMaterialTextures) {
        if (!EngineAPI::Materials::Preload(object, n.stringValue, error))
            return false;
        return ExecuteOutput(graph, n.id, 0, owner, input, delta, budget, error);
    }
    if (!EngineAPI::Materials::ResolveSlot(object, n.inputCode, n.materialSlotName, slot, error))
        return false;
    if (n.type == N::AssignMaterialAsset) {
        auto* renderer=object.GetComponent<ModelRendererComponent>();const auto before=renderer?renderer->GetShaderMaterial(slot):nullptr;const bool inherited=renderer&&before==renderer->GetAuthoredShaderMaterial(slot);
        if (!EngineAPI::Materials::Assign(object, slot, n.stringValue, error))
            return false;
        if(behaviorInstanceId_&&renderer)ownedCleanup_["slot."+std::to_string(object.GetId())+"."+std::to_string(slot)]=BehaviorResources::MaterialSlot(object,behaviorInstanceId_,slot,before,inherited,renderer->GetShaderMaterial(slot));
    } else if (n.type == N::ResetMaterialParameter) {
        if (!EngineAPI::Materials::Reset(object, slot, n.stringValue, error))
            return false;
    } else if (n.type == N::SetMaterialTexture) {
        if(behaviorInstanceId_)ownedCleanup_["image."+std::to_string(object.GetId())+"."+std::to_string(slot)+"."+n.stringValue]=BehaviorResources::Image(object,behaviorInstanceId_,slot,n.stringValue,n.materialImage,n.boolValue);
        if (!EngineAPI::Materials::SetImage(object, slot, n.stringValue, n.materialImage,
                                            n.boolValue, error))
            return false;
    } else {
        ShaderParameterValue from, to;
        from.type = to.type = MaterialNodes::ValueType(n.type);
        auto read = [&](int pin, const Value& fallback, Value& result) {
            return ReadInput(graph, n, pin, fallback, owner, input, delta, budget, 0, result,
                             error);
        };
        Value a, b, c, d, seconds;
        if (MaterialNodes::IsTween(n.type)) {
            if (!functionStack_.empty()) {
                error = "時間による材質変更は関数内から開始できません。";
                return false;
            }
            if (from.type == S::Float) {
                if (!read(2, Float(n.floatValue), a) || !read(3, Float(n.floatValueB), b) ||
                    !read(4, Float(n.materialDuration), seconds))
                    return false;
                from.floats[0] = a.number;
                to.floats[0] = b.number;
            } else {
                if (!read(2, Vector(n.vectorValue), a) || !read(3, Float(n.floatValue), b) ||
                    !read(4, Vector(n.vectorValueB), c) || !read(5, Float(n.floatValueB), d) ||
                    !read(6, Float(n.materialDuration), seconds))
                    return false;
                from.floats = {a.vector.x, a.vector.y, a.vector.z, b.number};
                to.floats = {c.vector.x, c.vector.y, c.vector.z, d.number};
            }
            if (n.boolValue) {
                if (!EngineAPI::Materials::Get(object, slot, n.stringValue, from, error))
                    return false;
                if (from.type != to.type) {
                    error = "補間する材質の型が違います。";
                    return false;
                }
            }
            if(behaviorInstanceId_)ownedCleanup_["material."+std::to_string(object.GetId())+"."+std::to_string(slot)+"."+n.stringValue]=BehaviorResources::Material(object,behaviorInstanceId_,slot,n.stringValue,to);
            const auto request = EngineAPI::Materials::Tween(
                object, slot, n.stringValue, from, to, seconds.number, n.materialEasing, error);
            if (!request)
                return false;
            if(behaviorInstanceId_)BehaviorResources::AttachTween(object,behaviorInstanceId_,slot,n.stringValue,request);
            Timer timer;
            timer.materialNode = n.id;
            timer.materialObject = object.GetId();
            timer.materialRequest = request;
            timer.materialSlot = slot;
            timer.stateEpoch = stateScopeEpoch_;
            timer.otherId = eventGameObject_ ? eventGameObject_->GetId() : 0;
            timer.eventValue = eventValue_;timer.typedAsset=typedEventAsset_;timer.typedValues=typedEventValues_;timer.typedDepth=typedEventDepth_;
            timer.completedCalls = completedCalls_;
            timer.spawnedObjects = spawnedObjects_;
            timer.originEventKnown = errorContext_.eventKnown;
            timer.originEventType = errorContext_.eventType;
            timer.originEventName = errorContext_.eventName;
            timer.traceOriginInvocationId = activeTraceInvocationId_;
            timer.name = n.name;
            timers_[-nextMaterialWait_++] = std::move(timer);
        } else {
            if (from.type == S::Float || from.type == S::Int) {
                if (!read(2, Float(n.floatValue), a))
                    return false;
                from.floats[0] = a.number;
                if (from.type == S::Int) {
                    const double number = a.number;
                    if (!std::isfinite(number) || std::floor(number) != number ||
                        number < (std::numeric_limits<int32_t>::min)() ||
                        number > (std::numeric_limits<int32_t>::max)()) {
                        error = "Integer値の範囲・小数を確認してください。";
                        return false;
                    }
                    from.integer = static_cast<int32_t>(number);
                }
            } else if (from.type == S::Bool) {
                if (!read(2, Bool(n.boolValue), a))
                    return false;
                from.integer = a.boolean ? 1 : 0;
            } else if (from.type == S::Float2) {
                if (!read(2, Float(n.vectorValue.x), a) || !read(3, Float(n.vectorValue.y), b))
                    return false;
                from.floats = {a.number, b.number, 0, 0};
            } else {
                if (!read(2, Vector(n.vectorValue), a))
                    return false;
                from.floats = {a.vector.x, a.vector.y, a.vector.z, 0};
                if (from.type == S::Float4) {
                    if (!read(3, Float(n.floatValue), b))
                        return false;
                    from.floats[3] = b.number;
                }
            }
            if(behaviorInstanceId_)ownedCleanup_["material."+std::to_string(object.GetId())+"."+std::to_string(slot)+"."+n.stringValue]=BehaviorResources::Material(object,behaviorInstanceId_,slot,n.stringValue,from);
            if (!EngineAPI::Materials::Set(object, slot, n.stringValue, from, error))
                return false;
        }
    }
    return ExecuteOutput(graph, n.id, 0, owner, input, delta, budget, error);
}
