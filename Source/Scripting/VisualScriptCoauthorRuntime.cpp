#include "CoauthorData.h"
#include "GameObject.h"
#include "Scene.h"
#include "VisualScriptRuntime.h"
#include <algorithm>
namespace {
VisualScriptRuntime::Value RuntimeValue(const VisualScriptParameterValue &v,
                                        GameObject &owner) {
  VisualScriptRuntime::Value value;
  value.type = v.type;
  value.boolean = v.boolean;
  value.number = v.number;
  value.vector = v.vector;
  value.objectId = v.objectId;
  value.gameObject = v.objectId && owner.GetScene()
                         ? owner.GetScene()->FindGameObject(v.objectId)
                         : nullptr;
  if (!value.gameObject)
    value.objectId = 0;
  return value;
}
} // namespace
bool VisualScriptRuntime::ExecuteTypedEvent(
    const VisualScriptGraph &graph, GameObject &owner, InputManager *input,
    const std::string &asset, const Coauthor::Values &values,
    GameObject *sender, std::string &error, int chainDepth) {
  struct Context {
    VisualScriptRuntime &r;
    std::string asset;
    Coauthor::Values values;
    int depth;
    ~Context() {
      r.typedEventDepth_ = depth;
      r.typedEventAsset_ = std::move(asset);
      r.typedEventValues_ = std::move(values);
    }
  } context{*this, std::move(typedEventAsset_), std::move(typedEventValues_),
            typedEventDepth_};
  typedEventAsset_ = asset;
  typedEventValues_ = values;
  typedEventDepth_ = chainDepth;
  return ExecuteEvent(graph, VisualScriptNodeType::EventTyped, owner, input, 0,
                      error, sender, asset, 0);
}
bool VisualScriptRuntime::ExecuteCoauthor(const VisualScriptGraph &graph,
                                          const VisualScriptNode &node,
                                          GameObject &owner,
                                          InputManager *input, float dt,
                                          int &budget, std::string &error) {
  if (node.type == VisualScriptNodeType::ExplainCondition) {
    Value condition, fallback;
    fallback.type = VisualScriptValueType::Boolean;
    fallback.boolean = node.boolValue;
    const bool wasRecording = recordingCondition_;
    auto oldOperands = std::move(conditionOperands_);
    auto oldValues = std::move(conditionValues_);
    conditionValues_.clear();
    conditionOperands_.clear();
    recordingCondition_ = true;
    const bool valid = ReadInput(graph, node, 1, fallback, owner, input, dt,
                                 budget, 0, condition, error);
    auto usedValues = std::move(conditionValues_);
    conditionValues_ = std::move(oldValues);
    auto operands = std::move(conditionOperands_);
    conditionOperands_ = std::move(oldOperands);
    recordingCondition_ = wasRecording;
    if (!valid) {
      const uint64_t call = functionStack_.empty()
                                ? behaviorInstanceId_
                                : functionStack_.back()->callId;
      auto &reason = explanations_[{activeGraphId_, node.id, call}];
      reason.graph = activeGraphId_;
      reason.node = node.id;
      reason.call = call;
      reason.owner = owner.GetId();
      reason.frame = owner.GetScene() && owner.GetScene()->GetGameSession()
                         ? owner.GetScene()->GetGameSession()->GetRuntimeFrame()
                         : 0;
      reason.label = (node.stringValue.empty() ? node.name : node.stringValue)
                         .substr(0, 1024);
      reason.order = nextTraceSequence_;
      reason.state = "設定不足";
      reason.detail = error.substr(0, 2048);
      reason.values = std::move(usedValues);
      while (explanations_.size() > 256)
        explanations_.erase(explanations_.begin());
      return false;
    }
    const uint64_t call = functionStack_.empty()
                              ? behaviorInstanceId_
                              : functionStack_.back()->callId;
    const auto key = std::make_tuple(activeGraphId_, node.id, call);
    auto &reason = explanations_[key];
    reason.graph = activeGraphId_;
    reason.node = node.id;
    reason.call = call;
    reason.owner = owner.GetId();
    reason.frame = owner.GetScene() && owner.GetScene()->GetGameSession()
                       ? owner.GetScene()->GetGameSession()->GetRuntimeFrame()
                       : 0;
    reason.invocation = activeTraceInvocationId_;
    reason.label = (node.stringValue.empty() ? node.name : node.stringValue)
                       .substr(0, 1024);
    reason.order = nextTraceSequence_;
    reason.result = condition.boolean;
    reason.state = condition.boolean ? "成立" : "不成立";
    reason.detail.clear();
    reason.operands = std::move(operands);
    reason.values = std::move(usedValues);
    reason.left = reason.operands.empty() ? 0 : reason.operands.back().left;
    reason.right = reason.operands.empty() ? 0 : reason.operands.back().right;
    reason.timestamp = GetTraceTimeSeconds();
    reason.event = errorContext_.eventName.substr(0, 128);
    reason.link = 0;
    for (const auto &link : graph.GetLinks())
      if (link.sourceNodeId == node.id &&
          link.sourcePinIndex == (condition.boolean ? 0 : 1)) {
        reason.link = link.id;
        break;
      }
    while (explanations_.size() > 256)
      explanations_.erase(explanations_.begin());
    return ExecuteOutput(graph, node.id, condition.boolean ? 0 : 1, owner,
                         input, dt, budget, error);
  }
  auto *scene = owner.GetScene();
  if (!scene) {
    error = "イベントのSceneがありません。";
    return false;
  }
  Coauthor::EventDefinition schema;
  if (!scene->EventSchema(node.eventAsset, schema, error))
    return false;
  Value target, fallback;
  fallback.type = VisualScriptValueType::GameObject;
  fallback.gameObject = &owner;
  fallback.objectId = owner.GetId();
  if (!ReadInput(graph, node, 1, fallback, owner, input, dt, budget, 0, target,
                 error))
    return false;
  Coauthor::Values fields;
  for (const auto &field : schema.fields) {
    const auto port =
        std::find_if(node.functionInputs.begin(), node.functionInputs.end(),
                     [&](const auto &p) {
                       return p.id == field.id && p.type == field.type;
                     });
    if (port == node.functionInputs.end()) {
      error = "イベントの項目が更新されています。再生を開始し直してください。";
      return false;
    }
    const int pin = 2 + static_cast<int>(port - node.functionInputs.begin());
    auto value = field.initial;
    const auto saved = node.eventValues.find(field.id);
    if (!graph.FindInputLink(node.id, pin) && saved == node.eventValues.end()) {
      if (field.required) {
        error = "必須項目を設定してください: " + field.name;
        return false;
      }
      fields[field.id] = value;
      continue;
    }
    if (saved != node.eventValues.end() &&
        !VisualScriptParameters::ReadValue(field.type, saved->second, value,
                                           error))
      return false;
    Value supplied;
    if (!ReadInput(graph, node, pin, RuntimeValue(value, owner), owner, input,
                   dt, budget, 0, supplied, error))
      return false;
    value.type = supplied.type;
    value.boolean = supplied.boolean;
    value.number = supplied.number;
    value.vector = supplied.vector;
    value.objectId = supplied.objectId;
    fields[field.id] = value;
  }
  if (!scene->QueueTypedEvent(target.objectId, owner.GetId(), node.eventAsset,
                              fields, error, typedEventDepth_))
    return false;
  return ExecuteOutput(graph, node.id, 0, owner, input, dt, budget, error);
}
bool VisualScriptRuntime::EvaluateTyped(const VisualScriptNode &node,
                                        int output, GameObject &owner,
                                        Value &result, std::string &error) {
  if (node.eventAsset != typedEventAsset_ || output <= 0 ||
      output > static_cast<int>(node.functionOutputs.size())) {
    error = "この共通イベントは現在の実行コンテキストで受信されていません。";
    return false;
  }
  const auto &port = node.functionOutputs[output - 1];
  const auto value = typedEventValues_.find(port.id);
  if (value == typedEventValues_.end() || value->second.type != port.type) {
    error = "受信データの項目または型が変わっています。";
    return false;
  }
  result = RuntimeValue(value->second, owner);
  return true;
}

size_t VisualScriptRuntime::PendingWaits() const {
  size_t count = timers_.size();
  if (behaviors_)
    behaviors_->Visit(
        [&](const auto &, int, uint64_t, const VisualScriptRuntime &runtime) {
          count += runtime.PendingWaits();
        });
  return count;
}
