#include "BehaviorModel.h"
#include "GameObject.h"
#include "Scene.h"
#include "Source/Rendering/PostEffectPlayer.h"
#include "VisualScriptRuntime.h"
#include <algorithm>
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using K = BehaviorParameter::Kind;
using J = Behaviors::Json;
using namespace VisualScriptJson;
bool VisualScriptRuntime::ExecuteBehavior(const VisualScriptGraph &graph,
                                          const VisualScriptNode &node, GameObject &owner,
                                          InputManager *input, float dt, int &budget,
                                          std::string &error) {
    if (!functionStack_.empty()) {
        error = "目的別処理はイベントグラフか目的別処理の内部に配置してください。関数は計算・短い処理に使用します。";
        return false;
    }
    if (!behaviors_)
        behaviors_ = std::make_unique<BehaviorRunner>(*this);
    const auto *definition =
        behaviors_->Definition(document_ ? *document_ : graph, node, owner, error);
    if (!definition)
        return false;
    Value condition;
    condition.type = T::Boolean;
    condition.boolean = node.boolValue;
    if (!ReadInput(graph, node, 1, condition, owner, input, dt, budget, 0, condition, error))
        return false;
    auto call = node;
    if (graph.FindInputLink(node.id, 1))
        call.behaviorCondition = 0;
    std::map<std::string, J> values = node.behaviorOverrides;
    for (const auto &p : definition->parameters) {
        auto port = std::find_if(node.functionInputs.begin(), node.functionInputs.end(),
                                 [&](const auto &port) {
                                     return port.id == p.id && port.type == Behaviors::PinType(p);
                                 });
        if (!Behaviors::HasPin(p) || port == node.functionInputs.end())
            continue;
        const int pin = 2 + static_cast<int>(port - node.functionInputs.begin());
        if (!graph.FindInputLink(node.id, pin))
            continue;
        Value fallback, supplied;
        fallback.type = Behaviors::PinType(p);
        if (!ReadInput(graph, node, pin, fallback, owner, input, dt, budget, 0, supplied, error))
            return false;
        J value;
        if (p.kind == K::Float)
            value = Number(supplied.number);
        else if (p.kind == K::Boolean)
            value = Boolean(supplied.boolean);
        else if (p.kind == K::GameObject)
            value = Number(static_cast<double>(supplied.objectId));
        else {
            value = Array();
            value.array = {Number(supplied.vector.x), Number(supplied.vector.y),
                           Number(supplied.vector.z)};
        }
        // Authored stale overrides can fall back, but a wired incompatible value is an error.
        if (!Behaviors::ValidateValue(p, value, error))
            return false;
        values[p.id] = value;
    }
    if (!behaviors_->Observe(document_ ? *document_ : graph, call, owner, condition.boolean, values,
                             error))
        return false;
    return ExecuteOutput(graph, node.id, 0, owner, input, dt, budget, error);
}
bool VisualScriptRuntime::UpdateBehaviors(const VisualScriptGraph &graph, GameObject &owner,
                                          InputManager *input, float dt, std::string &error) {
    return !behaviors_ || behaviors_->Tick(graph, owner, input, dt, error);
}
void VisualScriptRuntime::StopBehaviors(bool runCancel) {
    if (behaviors_) {
        behaviors_->CancelAll(runCancel);
        behaviors_.reset();
    }
}
const std::map<int, BehaviorStatus> &VisualScriptRuntime::GetBehaviorStatus() const {
    static const std::map<int, BehaviorStatus> empty;
    return behaviors_ ? behaviors_->Status() : empty;
}
void VisualScriptRuntime::CleanupOwnedResources(float seconds) {
    for (auto &e : ownedEffects_)
        if (e.scene) {
            std::string ignored;
            e.scene->PostEffects().Release(e.request, seconds < 0 ? e.release : seconds, ignored);
        }
    ownedEffects_.clear();
    for (auto it = ownedCleanup_.rbegin(); it != ownedCleanup_.rend(); ++it)
        if (!it->first.starts_with("slot."))
            it->second();
    for (auto it = ownedCleanup_.rbegin(); it != ownedCleanup_.rend(); ++it)
        if (it->first.starts_with("slot."))
            it->second();
    ownedCleanup_.clear();
}
void VisualScriptRuntime::ImportBehaviorDiagnostics(const VisualScriptRuntime &child, int node,
                                                    uint64_t instance, const std::string &name,
                                                    uint64_t &trace, uint64_t &errors) {
    if (!child.behaviorGraphId_.empty()) {
        FunctionValues values;
        values.graphId = child.behaviorGraphId_;
        values.name = name;
        values.callId = instance;
        values.callNodeId = node;
        values.callPath = name + " / #" + std::to_string(node);
        for (const auto &[key, value] : child.variables_) {
            VisualScriptParameterValue v;
            v.type = value.type;
            v.boolean = value.boolean;
            v.number = value.number;
            v.vector = value.vector;
            v.objectId = value.objectId;
            values.locals[key] = v;
        }
        lastFunctionValues_[values.graphId] = std::move(values);
    }
    for(const auto& [key,value]:child.explanations_)explanations_[key]=value;
    while(explanations_.size()>256)explanations_.erase(explanations_.begin());
    for (const auto &[id, values] : child.lastFunctionValues_)
        lastFunctionValues_[id] = values;
    while (lastFunctionValues_.size() > 128)
        lastFunctionValues_.erase(lastFunctionValues_.begin());
    for (const auto &item : child.executionTrace_)
        if (item.sequence > trace) {
            auto record = item;
            trace = item.sequence;
            record.sequence = nextTraceSequence_++;
            if (!record.callId)
                record.callId = instance;
            record.callPath = name + " / #" + std::to_string(node);
            executionTrace_.push_back(record);
            if (executionTrace_.size() > kMaximumTraceEntries) {
                executionTrace_.pop_front();
                ++droppedTraceEntries_;
            }
        }
    for (const auto &[address, value] : child.pinValues_) {
        auto key = address;
        if (!key.callId)
            key.callId = instance;
        if (!pinValues_.contains(key)) {
            if (pinValues_.size() >= kMaximumPinSnapshots) {
                pinValues_.erase(pinInsertionOrder_.front());
                pinInsertionOrder_.pop_front();
            }
            pinInsertionOrder_.push_back(key);
        }
        pinValues_[key] = value;
    }
    for (const auto &item : child.runtimeErrors_)
        if (item.sequence > errors) {
            auto record = item;
            errors = item.sequence;
            record.sequence = nextRuntimeErrorSequence_++;
            if (!record.callId)
                record.callId = instance;
            record.callStack.insert(record.callStack.begin(), name + " / #" + std::to_string(node));
            runtimeErrors_.push_back(record);
            if (runtimeErrors_.size() > kMaximumRuntimeErrors)
                runtimeErrors_.pop_front();
        }
}
