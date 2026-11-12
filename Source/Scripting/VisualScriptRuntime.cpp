#include "VisualScriptControlNodes.h"
#include <atomic>
#include "Diagnostics.h"
#include "BehaviorResources.h"
#include "VisualScriptMaterialNodes.h"
#include "VisualScriptPostNodes.h"
#include "Source/Rendering/PostEffectPlayer.h"
#include "MaterialAPI.h"
#include "VisualScriptRuntime.h"
#include "GameSave.h"
#include "UITextShaper.h"
#include "CharacterMotorComponent.h"
#include "VisualScriptComponent.h"
#include "PlayerCameraRig.h"
#include "SceneNavigator.h"

#include "GameObject.h"
#include "AudioManager.h"
#include "ModelRendererComponent.h"
#include "SpriteRendererComponent.h"
#include "PrimitiveRendererComponent.h"
#include "ParticleEmitterComponent.h"
#include "Material.h"
#include "ShaderManager.h"
#include "ColliderComponent.h"
#include "PrefabManager.h"
#include "InputManager.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "UIElementComponent.h"
#include "GameAPI.h"
#include <sstream>
#include <iomanip>
#include "TransformComponent.h"
#include "ExplosionActions.h"

#include <cmath>
#include <algorithm>
#include <limits>
#include <iostream>
#include <chrono>
#include <utility>

namespace {

VisualScriptRuntime::Value MakeBoolean(bool value) {
    VisualScriptRuntime::Value result{};
    result.type = VisualScriptValueType::Boolean;
    result.boolean = value;
    return result;
}

VisualScriptRuntime::Value MakeFloat(float value) {
    VisualScriptRuntime::Value result{};
    result.type = VisualScriptValueType::Float;
    result.number = value;
    return result;
}

VisualScriptRuntime::Value MakeVector(const Vector3& value) {
    VisualScriptRuntime::Value result{};
    result.type = VisualScriptValueType::Vector3;
    result.vector = value;
    return result;
}

VisualScriptRuntime::Value MakeGameObject(GameObject* value) {
    VisualScriptRuntime::Value result{};
    result.type = VisualScriptValueType::GameObject;
    result.gameObject = value;
    result.objectId = value != nullptr ? value->GetId() : 0;
    return result;
}

} // namespace

VisualScriptRuntime::VisualScriptRuntime() {
    static std::atomic<uint64_t> nextScope{1};resourceScopeId_=nextScope.fetch_add(1);
#ifdef USE_IMGUI
    traceEnabled_ = true;
#endif
}

double VisualScriptRuntime::GetTraceTimeSeconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void VisualScriptRuntime::ClearExecutionTrace() {
    executionTrace_.clear();
    pinValues_.clear();
    pinInsertionOrder_.clear();
    droppedTraceEntries_ = 0;
    // Sequence and invocation IDs remain monotonic across a history clear.
}

VisualScriptRuntime::DebugValue VisualScriptRuntime::MakeDebugValue(const Value& value, const GameObject* owner) {
    DebugValue snapshot;
    snapshot.type = value.type;
    snapshot.boolean = value.boolean;
    snapshot.number = value.number;
    snapshot.vector = value.vector;
    snapshot.objectId = value.objectId;
    // Never retain or dereference Value::gameObject: a stored variable may
    // refer to an object already destroyed by a different graph.
    const Scene* scene = owner != nullptr ? owner->GetScene() : nullptr;
    const GameObject* object = value.type == VisualScriptValueType::GameObject && value.objectId != 0 && scene != nullptr ? scene->FindGameObject(value.objectId) : nullptr;
    if (object != nullptr && !object->IsPendingDestroy()) { snapshot.objectName = object->GetName(); }
    return snapshot;
}

const VisualScriptRuntime::PinSnapshot* VisualScriptRuntime::FindPinSnapshot(
    int nodeId, PinDirection direction, int pinIndex, const std::string& graphId, uint64_t callId) const {
    const PinSnapshot* latest=nullptr;uint64_t latestId=0;
    for(const auto& [address,value]:pinValues_)if(address.graphId==graphId&&address.nodeId==nodeId&&address.direction==direction&&address.pinIndex==pinIndex&&(!callId||address.callId==callId)) {
        if(!latest||address.callId>=latestId){latest=&value;latestId=address.callId;}
    }
    return latest;
}

void VisualScriptRuntime::RestoreVariable(const std::string& name, const DebugValue& saved) {
    // A variable removed or retyped since the save keeps its current value.
    const auto it = variables_.find(name);
    if (it == variables_.end() || it->second.type != saved.type) { return; }
    it->second.boolean = saved.boolean;
    it->second.number = saved.number;
    it->second.vector = saved.vector;
}

std::map<std::string, VisualScriptRuntime::DebugValue> VisualScriptRuntime::GetRuntimeVariables(const GameObject* owner) const {
    std::map<std::string, DebugValue> snapshot;
    for (const auto& [name, value] : variables_) { snapshot.emplace(name, MakeDebugValue(value, owner)); }
    return snapshot;
}

void VisualScriptRuntime::RecordPinValue(const GameObject& owner, const VisualScriptNode& node,
    PinDirection direction, int pinIndex, const Value* value, bool usedDefault,
    const std::string& error, const VisualScriptLink* link) {
    if(recordingCondition_&&value&&direction==PinDirection::Input&&conditionValues_.size()<16){VisualScriptParameterValue v;v.type=value->type;v.boolean=value->boolean;v.number=value->number;v.vector=value->vector;v.objectId=value->objectId;conditionValues_.push_back({activeGraphId_,node.id,pinIndex,v});}
    if (!traceEnabled_) { return; }
    const PinAddress address{node.id, pinIndex, direction,activeGraphId_,functionStack_.empty()?behaviorInstanceId_:functionStack_.back()->callId};
    if (pinValues_.find(address) == pinValues_.end()) {
        if (pinValues_.size() >= kMaximumPinSnapshots) {
            pinValues_.erase(pinInsertionOrder_.front());
            pinInsertionOrder_.pop_front();
        }
        pinInsertionOrder_.push_back(address);
    }
    PinSnapshot snapshot;
    snapshot.nodeType = node.type;
    snapshot.invocationId = activeTraceInvocationId_;
    snapshot.timestamp = GetTraceTimeSeconds();
    snapshot.hasValue = value != nullptr;
    snapshot.usedDefault = usedDefault;
    snapshot.error = error;
    if (value != nullptr) { snapshot.value = MakeDebugValue(*value, &owner); }
    if (link != nullptr) {
        snapshot.linkId = link->id;
        snapshot.sourceNodeId = link->sourceNodeId;
        snapshot.sourcePinIndex = link->sourcePinIndex;
    }
    pinValues_[address] = std::move(snapshot);
}

void VisualScriptRuntime::AppendTrace(TraceEntry entry) {
    if (!traceEnabled_) { return; }
    entry.graphId=activeGraphId_;entry.callId=functionStack_.empty()?behaviorInstanceId_:functionStack_.back()->callId;
    entry.callDepth=static_cast<int>(functionStack_.size());entry.callPath=functionStack_.empty()?"main":functionStack_.back()->path;
    entry.sequence = nextTraceSequence_++;
    entry.invocationId = activeTraceInvocationId_;
    entry.timestamp = GetTraceTimeSeconds();
    if (executionTrace_.size() >= kMaximumTraceEntries) {
        executionTrace_.pop_front();
        ++droppedTraceEntries_;
    }
    executionTrace_.push_back(std::move(entry));
}

void VisualScriptRuntime::BeginTraceInvocation(TraceKind kind, const GameObject& owner,
    VisualScriptNodeType type, int nodeId, const std::string& name,
    uint64_t otherId, uint64_t originId, int outputPin) {
    activeTraceInvocationId_ = traceEnabled_ ? nextTraceInvocationId_++ : 0;
    if (!traceEnabled_) { return; }
    TraceEntry entry;
    entry.kind = kind;
    entry.ownerId = owner.GetId();
    entry.otherObjectId = otherId;
    entry.originInvocationId = originId;
    entry.nodeType = type;
    entry.nodeId = nodeId;
    entry.sourcePinIndex = outputPin;
    entry.eventName = name;
    AppendTrace(std::move(entry));
}

void VisualScriptRuntime::RecordNodeTrace(const GameObject& owner, const VisualScriptNode& node,
    int pin, bool valueEvaluation) {
    if (!traceEnabled_) { return; }
    TraceEntry entry;
    entry.kind = TraceKind::Node;
    entry.ownerId = owner.GetId();
    entry.nodeId = node.id;
    entry.nodeType = node.type;
    entry.valueEvaluation = valueEvaluation;
    if (valueEvaluation) { entry.sourcePinIndex = pin; }
    else { entry.targetPinIndex = pin; }
    AppendTrace(std::move(entry));
}

void VisualScriptRuntime::RecordLinkTrace(const GameObject& owner, const VisualScriptLink& link) {
    if (!traceEnabled_) { return; }
    TraceEntry entry;
    entry.kind = TraceKind::Link;
    entry.ownerId = owner.GetId();
    entry.linkId = link.id;
    entry.sourceNodeId = link.sourceNodeId;
    entry.targetNodeId = link.targetNodeId;
    entry.sourcePinIndex = link.sourcePinIndex;
    entry.targetPinIndex = link.targetPinIndex;
    AppendTrace(std::move(entry));
}

VisualScriptRuntime::ErrorScope::ErrorScope(VisualScriptRuntime& runtime, ErrorContext context, bool resetCapture)
    : runtime_(runtime), previousContext_(runtime.errorContext_),
      previousCaptured_(runtime.errorCapturedForCall_), resetCapture_(resetCapture) {
    runtime_.errorContext_ = std::move(context);
    if (resetCapture_) { runtime_.errorCapturedForCall_ = false; }
}

VisualScriptRuntime::ErrorScope::~ErrorScope() {
    runtime_.errorContext_ = std::move(previousContext_);
    if (resetCapture_) { runtime_.errorCapturedForCall_ = previousCaptured_; }
}

void VisualScriptRuntime::CaptureRuntimeError(const GameObject& owner, const VisualScriptNode* node,
    const std::string& message, int fallbackNodeId) {
    if (errorCapturedForCall_) { return; }
    errorCapturedForCall_ = true;
    RuntimeError entry;
    entry.graphId=activeGraphId_;entry.callId=functionStack_.empty()?behaviorInstanceId_:functionStack_.back()->callId;
    for(const auto& frame:functionStack_)entry.callStack.push_back(frame->name+" (#"+std::to_string(frame->callNodeId)+")");
    entry.sequence = nextRuntimeErrorSequence_++;
    entry.ownerId = owner.GetId();
    entry.ownerName = owner.GetName();
    const auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
    entry.frame = session != nullptr ? session->GetRuntimeFrame() : 0;
    entry.timestamp = GetTraceTimeSeconds();
    entry.nodeId = node != nullptr ? node->id : fallbackNodeId;
    entry.hasNode = node != nullptr;
    if (node != nullptr) { entry.nodeType = node->type; entry.nodeName = node->name; }
    entry.eventKnown = errorContext_.eventKnown;
    entry.eventType = errorContext_.eventType;
    entry.eventName = errorContext_.eventName;
    entry.phase = errorContext_.phase;
    entry.resumeNodeId = errorContext_.resumeNodeId;
    entry.timerName = errorContext_.timerName;
    entry.message = message.empty() ? "処理の実行に失敗しました。" : message;
    if (runtimeErrors_.size() >= kMaximumRuntimeErrors) { runtimeErrors_.pop_front(); }
    // The editor's problem list shows it too, with the place to jump to.
    Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Script, entry.message,
        Diagnostics::Place{entry.ownerId, entry.ownerName, entry.graphId, entry.hasNode ? entry.nodeId : 0, entry.nodeName, {}});
    runtimeErrors_.push_back(std::move(entry));
}

void VisualScriptRuntime::ReportRuntimeError(const GameObject& owner, const std::string& message,
    VisualScriptNodeType eventType, const std::string& eventName) {
    if (message.empty()) { return; }
    ErrorContext context;
    context.eventKnown = true;
    context.eventType = eventType;
    context.eventName = eventName;
    ErrorScope scope(*this, std::move(context));
    CaptureRuntimeError(owner, nullptr, message);
}

std::string VisualScriptRuntime::FormatRuntimeError(const RuntimeError& error) {
    std::string event = "不明";
    if (error.eventKnown) {
        switch (error.eventType) {
        case VisualScriptNodeType::EventStart: event = "Start"; break;
        case VisualScriptNodeType::EventUpdate: event = "Update"; break;
        case VisualScriptNodeType::EventCollisionEnter: event = "Collision Enter"; break;
        case VisualScriptNodeType::EventCollisionStay: event = "Collision Stay"; break;
        case VisualScriptNodeType::EventCollisionExit: event = "Collision Exit"; break;
        case VisualScriptNodeType::EventCustom: event = "Custom Event"; break;
        case VisualScriptNodeType::EventAnimationFinished: event = "Animation Finished"; break;
        case VisualScriptNodeType::EventButtonClick: event = "Button Click"; break;
        default: event = VisualScriptGraph::GetNodeDisplayName(error.eventType); break;
        }
        if (!error.eventName.empty()) { event += " : " + error.eventName; }
    }
    if (error.phase == ErrorPhase::DelayResume || error.phase == ErrorPhase::TimerResume) {
        event += error.phase == ErrorPhase::DelayResume ? " / Delay再開" : " / タイマー再開";
        event += " (#" + std::to_string(error.resumeNodeId) + ")";
        if (!error.timerName.empty()) { event += " : " + error.timerName; }
    } else if (error.phase == ErrorPhase::TimerUpdate) { event = "タイマー更新"; }
    std::string node = error.nodeId != 0 ? "#" + std::to_string(error.nodeId) : "特定のノードなし";
    if (error.hasNode && !error.nodeName.empty()) { node += " " + error.nodeName; }
    std::string text = "GameObject: " + error.ownerName + " (#" + std::to_string(error.ownerId) + ")\n";
    text += "ノード: " + node + "\nイベント: " + event;
    text += "\nフレーム: " + std::to_string(error.frame);
    if (error.frame == 0) { text += " (更新開始前)"; }
    if(!error.callStack.empty()){text+="\n呼び出し: ";for(size_t i=0;i<error.callStack.size();++i){if(i)text+=" → ";text+=error.callStack[i];}text+="\nグラフ: "+error.graphId;}
    text += "\nエラー: " + error.message;
    return text;
}

VisualScriptRuntime::~VisualScriptRuntime() {
    StopBehaviors();
    CleanupOwnedResources(0);
    StopStateMachine();
    StopAudio();
}

std::vector<VisualScriptRuntime::AudioVoice> VisualScriptRuntime::GetAudioVoices() const {
    std::vector<AudioVoice> result;
    if (!audioManager_ || audioLifetime_.expired())
        return result;
    for (const auto& [path, handle] : audioInstances_)
        result.push_back({path, handle, audioManager_->GetVolume(handle),
                          audioManager_->IsPlaying(handle), audioManager_->IsPaused(handle),
                          audioManager_->IsLooping(handle)});
    std::sort(result.begin(), result.end(),
              [](const auto& a, const auto& b) { return a.path < b.path; });
    return result;
}
void VisualScriptRuntime::PauseOwnedAudio(bool pause){
    if(audioManager_&&!audioLifetime_.expired())for(const auto& [path,handle]:audioInstances_){(void)path;if(pause){if(audioManager_->IsPlaying(handle)&&!audioManager_->IsPaused(handle)){audioManager_->Pause(handle);testPausedAudio_.insert(handle);}}else if(testPausedAudio_.erase(handle))audioManager_->Resume(handle);}
    if(behaviors_)behaviors_->VisitMutable([&](VisualScriptRuntime& runtime){runtime.PauseOwnedAudio(pause);});
}
void VisualScriptRuntime::StopAudio() {
    if (audioManager_ != nullptr && !audioLifetime_.expired()) {
        for (const auto& [path, handle] : audioInstances_) { (void)path; audioManager_->ReleaseInstance(handle); }
    }
    audioInstances_.clear();testPausedAudio_.clear(); audioManager_ = nullptr; audioLifetime_.reset();
}

bool VisualScriptRuntime::ExecuteEvent(
    const VisualScriptGraph& graph,
    VisualScriptNodeType eventType,
    GameObject& owner,
    InputManager* inputManager,
    float deltaTime,
    std::string& error,
    GameObject* eventGameObject,
    const std::string& eventName, float eventValue) {
    document_=&graph;GraphScope graphScope(*this,graph);completedCalls_.clear();
    const auto previousStateScope = stateScopeEpoch_;
    stateScopeEpoch_ = eventType == VisualScriptNodeType::EventState ? stateEpoch_ : 0;
    ErrorContext context;
    context.eventKnown = true;
    context.eventType = eventType;
    context.eventName = eventName;
    ErrorScope errorScope(*this, std::move(context));
    const uint64_t previousTraceInvocation = activeTraceInvocationId_;
    BeginTraceInvocation(TraceKind::Event, owner, eventType, 0, eventName,
        eventGameObject != nullptr ? eventGameObject->GetId() : 0);
    int budget = kMaximumNodesPerEvent;
    const float previousEventValue = eventValue_;
    eventValue_ = eventValue;
    error.clear();
    spawnedObjects_.clear();
    GameObject* previousEventGameObject = eventGameObject_;
    eventGameObject_ = eventGameObject;
    for (const VisualScriptNode& node : graph.GetNodes()) {
        if(eventType==VisualScriptNodeType::EventTyped&&node.eventAsset!=eventName)continue;
        if (eventType == VisualScriptNodeType::EventState && node.stringValue != eventName)
            continue;
        bool animationMatches = node.stringValue.empty() || node.stringValue == eventName;
        if (!animationMatches && (eventType == VisualScriptNodeType::EventAnimationFinished ||
                                 eventType == VisualScriptNodeType::EventAnimationTransitionFinished)) {
            if (const auto* renderer = owner.GetComponent<ModelRendererComponent>();
                renderer && renderer->GetModel()) {
                const auto* model = renderer->GetModel();
                const int requested = model->FindAnimationIndex(node.stringValue);
                animationMatches = requested >= 0 && requested == model->FindAnimationIndex(eventName);
            }
        }
        if ((node.type != eventType &&
             !(eventType == VisualScriptNodeType::EventCustom &&
               eventName == VisualScriptGraph::CharacterEventName(node.type))) ||
            (node.type == VisualScriptNodeType::EventCustom && node.stringValue != eventName) ||
            ((eventType == VisualScriptNodeType::EventAnimationFinished ||
              eventType == VisualScriptNodeType::EventAnimationTransitionFinished) && !animationMatches) ||
            (eventType == VisualScriptNodeType::EventButtonClick &&
             !node.stringValue.empty() && node.stringValue != eventName) ||
            ((eventType == VisualScriptNodeType::EventCollisionEnter ||
              eventType == VisualScriptNodeType::EventCollisionStay ||
              eventType == VisualScriptNodeType::EventCollisionExit) &&
             !node.stringValue.empty() && node.stringValue != eventName)) {
            continue;
        }
        if (--budget < 0) {
            error = "1イベントの実行上限（1000ノード）を超えました。";
            CaptureRuntimeError(owner, &node, error);
            break;
        }
        BeforeDebugNode(owner, node.id);
        RecordNodeTrace(owner, node, -1);
        if (!ExecuteOutput(
                graph, node.id,
                eventType == VisualScriptNodeType::EventState ? static_cast<int>(eventValue) : 0,
                owner, inputManager, deltaTime, budget, error)) {
            break;
        }
    }
    if (!error.empty()) { CaptureRuntimeError(owner, nullptr, error); }
    eventGameObject_ = previousEventGameObject;
    eventValue_ = previousEventValue;
    activeTraceInvocationId_ = previousTraceInvocation;
    lastExecutionCount_ = kMaximumNodesPerEvent - budget;
    stateScopeEpoch_ = previousStateScope;
    return error.empty();
}

bool VisualScriptRuntime::Tick(const VisualScriptGraph& graph, GameObject& owner, InputManager* inputManager, float deltaTime, std::string& error) {
    document_=&graph;GraphScope graphScope(*this,graph);
    ErrorContext tickContext;
    tickContext.phase = ErrorPhase::TimerUpdate;
    ErrorScope tickScope(*this, std::move(tickContext));
    error.clear();
    if (!std::isfinite(deltaTime) || deltaTime < 0.0f) {
        error = "更新時間が不正です。";
        CaptureRuntimeError(owner, nullptr, error);
        return false;
    }
    clock_ += deltaTime;
    // Snapshot IDs before executing callbacks: they may cancel or create timers.
    std::vector<int> due;
    std::vector<int> cancelledMaterial;
    for (auto& [id, timer] : timers_) {
        if (timer.postRequest) {
            auto* scene = owner.GetScene();
            const auto status = scene && scene->HasPostEffects()
                                    ? scene->PostEffects().RequestStatus(timer.postRequest)
                                    : Rendering::PostEffectPlayer::Status::Cancelled;
            if (status == Rendering::PostEffectPlayer::Status::Cancelled)
                cancelledMaterial.push_back(id);
            else if (status == Rendering::PostEffectPlayer::Status::Completed)
                due.push_back(id);
            continue;
        }

        if (timer.materialRequest) {
            auto* target =
                owner.GetScene() ? owner.GetScene()->FindGameObject(timer.materialObject) : nullptr;
            auto* renderer = target && !target->IsPendingDestroy()
                                 ? target->GetComponent<ModelRendererComponent>()
                                 : nullptr;
            const auto status = renderer ? renderer->MaterialTweenStatus(timer.materialRequest)
                                         : ModelRendererComponent::TweenStatus::Cancelled;
            if (status == ModelRendererComponent::TweenStatus::Cancelled) {
                cancelledMaterial.push_back(id);
                continue;
            }
            if (status == ModelRendererComponent::TweenStatus::Completed)
                due.push_back(id);
            continue;
        }
        timer.remaining -= deltaTime;
        if (timer.remaining <= 0.0) { due.push_back(id); }
    }
    for (int id : cancelledMaterial)
        timers_.erase(id);
    int budget = kMaximumNodesPerEvent;
    for (int id : due) {
        if (owner.IsPendingDestroy()) { break; }
        auto it = timers_.find(id);
        if (it == timers_.end() || it->second.remaining > 0.0) { continue; }
        Timer timer = it->second;
        if (!timer.functionFrames.empty() && timer.functionRevision != graph.ToJson()) {
            timers_.erase(it);
            error =
                "待機中の処理セットが編集されたため再開を中止しました。再生をやり直してください。";
            ErrorContext context;
            context.eventKnown = timer.originEventKnown;
            context.eventType = timer.originEventType;
            context.eventName = timer.originEventName;
            context.phase = ErrorPhase::DelayResume;
            context.resumeNodeId = timer.nodeId;
            ErrorScope editedScope(*this, std::move(context), false);
            const auto previous = activeGraphId_;
            activeGraphId_ = timer.graphId;
            CaptureRuntimeError(owner, nullptr, error, timer.nodeId);
            activeGraphId_ = previous;
            break;
        }
        const auto* resumeGraph = graph.FindGraph(timer.graphId);
        const auto* node = resumeGraph
                               ? resumeGraph->FindNode(timer.postNode       ? timer.postNode
                                                       : timer.materialNode ? timer.materialNode
                                                       : timer.nodeId       ? timer.nodeId
                                                                            : id)
                               : nullptr;
        if (node == nullptr ||
            (node->type != VisualScriptNodeType::Delay &&
             node->type != VisualScriptNodeType::StartTimer &&
             !MaterialNodes::IsTween(node->type) && !PostNodes::IsLatent(node->type))) {
            timers_.erase(it);
            continue;
        }
        if (timer.repeat) {
            // At most one callback per frame; preserve phase after a long frame.
            it->second.remaining = timer.interval - std::fmod(-timer.remaining, timer.interval);
        } else {
            timers_.erase(it);
        }
        struct ResumeFrames {
            VisualScriptRuntime& runtime;
            std::vector<std::shared_ptr<FunctionFrame>> previous;
            ResumeFrames(VisualScriptRuntime& r, const Timer& t)
                : runtime(r), previous(std::move(r.functionStack_)) {
                r.functionStack_ = t.functionFrames;
                for (auto& f : r.functionStack_)
                    f->suspended = false;
            }
            ~ResumeFrames() {
                runtime.functionStack_ = std::move(previous);
            }
        } frameScope(*this, timer);
        GraphScope resumeGraphScope(*this, *resumeGraph);
        auto previousCompleted=std::move(completedCalls_);completedCalls_=timer.completedCalls;
        auto previousSpawned = std::move(spawnedObjects_);
        GameObject* previousOther = eventGameObject_;
        const float previousValue = eventValue_;
        spawnedObjects_ = timer.spawnedObjects;
        eventGameObject_ = owner.GetScene() != nullptr ? owner.GetScene()->FindGameObject(timer.otherId) : nullptr;
        eventValue_ = timer.eventValue;
        const int previousTypedDepth=typedEventDepth_;typedEventDepth_=timer.typedDepth;const auto previousTypedAsset=typedEventAsset_;const auto previousTypedValues=typedEventValues_;typedEventAsset_=timer.typedAsset;typedEventValues_=timer.typedValues;
        const uint64_t previousTraceInvocation = activeTraceInvocationId_;
        ErrorContext resumeContext;
        resumeContext.eventKnown = timer.originEventKnown;
        resumeContext.eventType = timer.originEventType;
        resumeContext.eventName = timer.originEventName;
        resumeContext.phase = timer.delay ? ErrorPhase::DelayResume : ErrorPhase::TimerResume;
        resumeContext.resumeNodeId = node->id;
        resumeContext.timerName = timer.name;
        ErrorScope resumeScope(*this, std::move(resumeContext), false);
        BeginTraceInvocation(TraceKind::TimerResume, owner, node->type, node->id, timer.name,
                             timer.otherId, timer.traceOriginInvocationId, timer.delay ? 0 : 1);
        const auto oldStateScope = stateScopeEpoch_;
        stateScopeEpoch_ = timer.stateEpoch;
        bool ok = ExecuteOutput(*resumeGraph, node->id, timer.delay ? 0 : 1, owner, inputManager,
                                deltaTime, budget, error);
        while (ok && !functionStack_.empty() && !functionStack_.back()->suspended) {
            const auto finished = functionStack_.back();
            if (!finished->returned) {
                error = "処理セットが「戻る」へ到達していません: " + finished->name;
                ok = false;
                CaptureRuntimeError(owner, node, error);
                break;
            }
            const auto* function = graph.FindFunction(finished->graphId);
            const auto* caller = graph.FindGraph(finished->callerGraphId);
            const auto* call = caller ? caller->FindNode(finished->callNodeId) : nullptr;
            if (!function || !call || call->type != VisualScriptNodeType::CallFunction ||
                call->functionId != function->id) {
                error = "待機後の呼び出し元がありません。";
                ok = false;
                CaptureRuntimeError(owner, node, error);
                break;
            }
            if (traceEnabled_)
                lastFunctionValues_[finished->graphId] = SnapshotFunction(*finished);
            functionStack_.pop_back();
            spawnedObjects_ = finished->callerSpawned;
            activeGraphId_ = caller->GetGraphId();
            CompletedCalls()[call->id] = {function->id, function->outputs, finished->results};
            ok = ExecuteOutput(*caller, call->id, 0, owner, inputManager, deltaTime, budget, error);
        }
        stateScopeEpoch_ = oldStateScope;
        activeTraceInvocationId_ = previousTraceInvocation;
        completedCalls_=std::move(previousCompleted);
        spawnedObjects_ = std::move(previousSpawned);
        eventGameObject_ = previousOther;
        eventValue_ = previousValue;typedEventAsset_=previousTypedAsset;typedEventValues_=previousTypedValues;typedEventDepth_=previousTypedDepth;
        if (!ok) { break; }
    }
    lastExecutionCount_ = kMaximumNodesPerEvent - budget;
    return error.empty();
}

void VisualScriptRuntime::ResetVariables(const VisualScriptGraph& graph, const VisualScriptParameterMap& initialValues) {
    StopBehaviors();
    CleanupOwnedResources(0);
    StopStateMachine();
    StopAudio();
    ClearExecutionTrace();
    ClearRuntimeErrors();explanations_.clear();typedEventAsset_.clear();typedEventValues_.clear();
    functionStack_.clear();completedCalls_.clear();lastFunctionValues_.clear();document_=&graph;activeGraphId_="main";
    variables_.clear();
    timers_.clear();
    firedOnce_.clear();
    cooldownUntil_.clear();
    clock_ = 0.0;
    spawnedObjects_.clear();
    for (const VisualScriptVariable& variable : graph.GetVariables()) {
        switch (variable.type) {
        case VisualScriptValueType::GameObject:
            variables_[variable.name] = MakeGameObject(nullptr);
            break;
        case VisualScriptValueType::Boolean:
            variables_[variable.name] = MakeBoolean(variable.boolValue);
            break;
        case VisualScriptValueType::Float:
            variables_[variable.name] = MakeFloat(variable.floatValue);
            break;
        case VisualScriptValueType::Vector3:
            variables_[variable.name] = MakeVector(variable.vectorValue);
            break;
        default:
            break;
        }
    }
    for(const auto& [name,initial]:initialValues){auto it=variables_.find(name);if(it==variables_.end()||it->second.type!=initial.type)continue;
        Value value;value.type=initial.type;value.boolean=initial.boolean;value.number=initial.number;value.vector=initial.vector;value.objectId=initial.objectId;it->second=value;}
}

void VisualScriptRuntime::BindObjectReferences(const std::map<std::string, uint64_t>& refs) {
    for (const auto& [name, id] : refs) {
        const auto it = variables_.find(name);
        if (it != variables_.end() && it->second.type == VisualScriptValueType::GameObject) {
            it->second.objectId = id;
            it->second.gameObject = nullptr;
        }
    }
}

bool VisualScriptRuntime::ExecuteOutput(const VisualScriptGraph& graph, int sourceNodeId,
                                        int sourcePinIndex, GameObject& owner,
                                        InputManager* inputManager, float deltaTime, int& budget,
                                        std::string& error) {
    if (owner.IsPendingDestroy() ||
        (!functionStack_.empty() &&
         (functionStack_.back()->returned || functionStack_.back()->suspended))) {
        return true;
    }
    for (const VisualScriptLink& link : graph.GetLinks()) {
        if (link.sourceNodeId != sourceNodeId ||
            link.sourcePinIndex != sourcePinIndex) {
            continue;
        }
        const VisualScriptNode* target = graph.FindNode(link.targetNodeId);
        if (target == nullptr) {
            error = "実行リンクの接続先が見つかりません。";
            CaptureRuntimeError(owner, graph.FindNode(sourceNodeId), error, sourceNodeId);
            return false;
        }
        if (--budget < 0) {
            error = "1イベントの実行上限（1000ノード）を超えました。";
            CaptureRuntimeError(owner, target, error);
            return false;
        }
        RecordLinkTrace(owner, link);
        return ExecuteNode(
            graph, *target, link.targetPinIndex, owner, inputManager, deltaTime, budget, error);
    }
    return true;
}

bool VisualScriptRuntime::ExecuteNode(
    const VisualScriptGraph& graph,
    const VisualScriptNode& node,
    int inputPinIndex,
    GameObject& owner,
    InputManager* inputManager,
    float deltaTime,
    int& budget,
    std::string& error) {
    GraphScope graphScope(*this,graph);
    if(evaluationStackDepth_>=64){error="実行・値計算の呼び出しが深すぎます（64段）。処理を分割してください。";CaptureRuntimeError(owner,&node,error);return false;}
    EvaluationScope evaluationScope(*this);
    const bool success = ExecuteNodeImpl(graph, node, inputPinIndex, owner, inputManager, deltaTime, budget, error);
    if (!success) { CaptureRuntimeError(owner, &node, error); }
    return success;
}

bool VisualScriptRuntime::ExecuteNodeImpl(
    const VisualScriptGraph& graph,
    const VisualScriptNode& node,
    int inputPinIndex,
    GameObject& owner,
    InputManager* inputManager,
    float deltaTime,
    int& budget,
    std::string& error) {
    if(previewMode_){
        switch(node.type){
        case VisualScriptNodeType::NextScene:case VisualScriptNodeType::GoToScene:case VisualScriptNodeType::RestartScene:case VisualScriptNodeType::ChangeScene:
        case VisualScriptNodeType::SaveGame:case VisualScriptNodeType::LoadGame:case VisualScriptNodeType::SetSharedFloat:case VisualScriptNodeType::SetSharedBoolean:case VisualScriptNodeType::SetSharedVector3:
        case VisualScriptNodeType::SpawnExplosion:case VisualScriptNodeType::FireExplosiveBullet:
            error="このゲーム処理は演出プレビューでは実行しません。";return false;
        case VisualScriptNodeType::SpawnPrefab:case VisualScriptNodeType::DestroyGameObject:
            if(simulationPreview_)break;
            error="このゲーム処理は演出プレビューでは実行しません。";return false;
        default:break;}
    }
    BeforeDebugNode(owner, node.id);
    RecordNodeTrace(owner, node, inputPinIndex);
    if(ControlNodes::IsNode(node.type)) return ExecuteControl(graph,node,owner,inputManager,deltaTime,budget,error);
    if(node.type==VisualScriptNodeType::CallFunction) {
        if(node.functionPure){error="計算関数には実行入力がありません。";return false;}
        auto& calls=CompletedCalls();calls.erase(node.id);
        std::vector<Value> result;
        if (!InvokeFunction(graph, node, owner, inputManager, deltaTime, budget, result, error))
            return false;
        if (lastFunctionSuspended_) {
            if (!functionStack_.empty())
                functionStack_.back()->suspended = true;
            return true;
        }
        CompletedCalls()[node.id]={node.functionId,node.functionOutputs,std::move(result)};
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    if (node.type == VisualScriptNodeType::FunctionReturn)
        return ReturnFromFunction(graph, node, owner, inputManager, deltaTime, budget, error);
    if (PostNodes::IsNode(node.type))
        return ExecutePost(graph, node, owner, inputManager, deltaTime, budget, error);
    if (MaterialNodes::IsNode(node.type))
        return ExecuteMaterial(graph, node, owner, inputManager, deltaTime, budget, error);
    switch (node.type) {
    case VisualScriptNodeType::SendTyped:case VisualScriptNodeType::ExplainCondition:
        return ExecuteCoauthor(graph,node,owner,inputManager,deltaTime,budget,error);
    case VisualScriptNodeType::RunBehavior:
        return ExecuteBehavior(graph,node,owner,inputManager,deltaTime,budget,error);
    case VisualScriptNodeType::CompleteBehavior:
        behaviorComplete_=true;
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    case VisualScriptNodeType::ReleaseHeldPostEffects: {
        Value fade;if(!ReadInput(graph,node,1,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,fade,error))return false;
        if(!std::isfinite(fade.number)||fade.number<0||fade.number>86400){error="解除時間が不正です。";return false;}
        for(auto& effect:ownedEffects_)if(effect.scene){if(!effect.scene->PostEffects().Release(effect.request,fade.number,error))return false;}
        ownedEffects_.clear();
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }

    case VisualScriptNodeType::CrossFadeAnimation:
    case VisualScriptNodeType::BlendAnimations1D:
    case VisualScriptNodeType::SetAnimationSpeed: {
        Value target;
        if (!ReadInput(graph, node, 1, MakeGameObject(&owner), owner, inputManager, deltaTime,
                       budget, 0, target, error))
            return false;
        auto* renderer =
            target.gameObject ? target.gameObject->GetComponent<ModelRendererComponent>() : nullptr;
        if (!renderer || !renderer->IsEnabled()) {
            error = "対象の有効なModelRendererが必要です。";
            return false;
        }
        bool ok = false;
        if (node.type == VisualScriptNodeType::SetAnimationSpeed) {
            Value speed;
            if (!ReadInput(graph, node, 2, MakeFloat(node.floatValue), owner, inputManager,
                           deltaTime, budget, 0, speed, error))
                return false;
            if (!std::isfinite(speed.number) || speed.number < 0 || speed.number > 100) {
                error = "再生速度は0〜100で指定してください。";
                return false;
            }
            renderer->SetAnimationPlaybackSpeed(speed.number);
            return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
        }
        AnimationPlayOptions options;
        options.loop = node.boolValue;
        options.restart = node.key != 0;
        if (node.type == VisualScriptNodeType::CrossFadeAnimation) {
            Value duration, speed, start;
            if (!ReadInput(graph, node, 2, MakeFloat(node.floatValue), owner, inputManager,
                           deltaTime, budget, 0, duration, error) ||
                !ReadInput(graph, node, 3, MakeFloat(node.floatValueB), owner, inputManager,
                           deltaTime, budget, 0, speed, error) ||
                !ReadInput(graph, node, 4, MakeFloat(node.vectorValue.x), owner, inputManager,
                           deltaTime, budget, 0, start, error))
                return false;
            options.blendSeconds = duration.number;
            options.speed = speed.number;
            options.startNormalized = start.number;
            ok = renderer->CrossFade(node.stringValue, options, error);
        } else {
            Value parameter;
            if (!ReadInput(graph, node, 2, MakeFloat(node.floatValue), owner, inputManager,
                           deltaTime, budget, 0, parameter, error))
                return false;
            std::vector<AnimationBlendSample> samples;
            size_t begin = 0;
            const float thresholds[] = {node.vectorValueB.x, node.vectorValueB.y,
                                        node.vectorValueB.z};
            for (int i = 0; i < 3; ++i) {
                size_t end = node.stringValue.find('|', begin);
                if (i < 2 && end == std::string::npos) {
                    error = "速度ブレンドの名前は Idle|Walk|Run の形式で指定してください。";
                    return false;
                }
                samples.push_back(
                    {node.stringValue.substr(begin, end == std::string::npos ? end : end - begin),
                     thresholds[i]});
                begin = end == std::string::npos ? node.stringValue.size() : end + 1;
            }
            options.blendSeconds = node.floatValueB;
            options.speed = node.vectorValue.x;
            ok = renderer->BlendAnimation1D(samples, parameter.number, options, error);
        }
        if (!ok) {
            const bool handled = std::any_of(
                graph.GetLinks().begin(), graph.GetLinks().end(), [&](const auto& link) {
                    return link.sourceNodeId == node.id && link.sourcePinIndex == 1;
                });
            if (!handled)
                return false;
            error.clear();
        }
        return ExecuteOutput(graph, node.id, ok ? 0 : 1, owner, inputManager, deltaTime, budget,
                             error);
    }

    case VisualScriptNodeType::SetUITextColor:
    case VisualScriptNodeType::SetUIFont:
    case VisualScriptNodeType::SetUIOutline:
    case VisualScriptNodeType::SetUIShadow: {
        Value target;
        if(!ReadInput(graph,node,1,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,0,target,error)) { return false; }
        if(target.gameObject==nullptr) { error="Textの対象がありません。";return false; }
        EngineAPI::ScriptProperties properties;EngineAPI::GameContext game(owner,inputManager,properties);bool ok=false;
        if(node.type==VisualScriptNodeType::SetUIFont) { ok=game.SetTextFont(*target.gameObject,node.stringValue,error,static_cast<int>(node.inputCode),node.boolValue); }
        else {
            const bool colorOnly=node.type==VisualScriptNodeType::SetUITextColor;
            Value enabled,rgb,alpha;
            if(!colorOnly&&!ReadInput(graph,node,2,MakeBoolean(node.boolValue),owner,inputManager,deltaTime,budget,0,enabled,error)) { return false; }
            if(!ReadInput(graph,node,colorOnly?2:3,MakeVector(node.vectorValue),owner,inputManager,deltaTime,budget,0,rgb,error)||
                !ReadInput(graph,node,colorOnly?3:4,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,alpha,error)) { return false; }
            const Vector4 color{rgb.vector.x,rgb.vector.y,rgb.vector.z,alpha.number};
            if(colorOnly) { ok=game.SetTextColor(*target.gameObject,color,error); }
            else if(node.type==VisualScriptNodeType::SetUIOutline) {
                Value width;if(!ReadInput(graph,node,5,MakeFloat(node.floatValueB),owner,inputManager,deltaTime,budget,0,width,error)) { return false; }
                ok=game.SetTextOutline(*target.gameObject,enabled.boolean,color,width.number,error);
            } else {
                Value offset,softness;
                if(!ReadInput(graph,node,5,MakeVector(node.vectorValueB),owner,inputManager,deltaTime,budget,0,offset,error)||!ReadInput(graph,node,6,MakeFloat(node.floatValueB),owner,inputManager,deltaTime,budget,0,softness,error)) { return false; }
                ok=game.SetTextShadow(*target.gameObject,enabled.boolean,color,offset.vector,softness.number,error);
            }
        }
        if(!ok) { return false; }return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::SetBusVolume: {
        AudioManager* manager = owner.GetScene() != nullptr ? owner.GetScene()->GetAudioManager() : nullptr;
        if (manager == nullptr) { error = "AudioManagerが未設定です。"; return false; }
        if (node.key < 0 || node.key >= static_cast<int>(AudioManager::kBusCount)) { error = "音声の分類が不正です。"; return false; }
        Value volume;
        if (!ReadInput(graph,node,1,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,volume,error)) { return false; }
        if (!std::isfinite(volume.number) || volume.number < 0 || volume.number > 1) { error = "音量は0〜1で指定してください。"; return false; }
        manager->SetBusVolume(static_cast<AudioBus>(node.key), volume.number);
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::SetTimeScale:
    case VisualScriptNodeType::HitStop:
    case VisualScriptNodeType::PauseGame:
    case VisualScriptNodeType::ResumeGame: {
        const auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        if (session == nullptr) { error = "GameSessionが未設定です。"; return false; }
        auto* audio = owner.GetScene()->GetAudioManager();
        if (node.type == VisualScriptNodeType::SetTimeScale) {
            Value scale;
            if (!ReadInput(graph,node,1,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,scale,error)) { return false; }
            if (!std::isfinite(scale.number) || scale.number < 0 || scale.number > 100) { error = "時間の速さは0〜100で指定してください。"; return false; }
            session->SetTimeScale(scale.number);
        } else if (node.type == VisualScriptNodeType::HitStop) {
            if (!std::isfinite(node.floatValue) || node.floatValue < 0 || !std::isfinite(node.floatValueB) || node.floatValueB < 0) { error = "ヒットストップの値が不正です。"; return false; }
            session->HoldTimeScale(node.floatValue, node.floatValueB);
        } else if (node.type == VisualScriptNodeType::PauseGame) {
            session->SetTimeScale(0);
            if (node.boolValue && audio != nullptr) {
                audio->SetBusPaused(AudioBus::Effects, true);
                audio->SetBusPaused(AudioBus::Voice, true);
            }
        } else {
            session->SetTimeScale(1);
            if (audio != nullptr) { audio->ResumeAllBuses(); }
        }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::VibratePad:
    case VisualScriptNodeType::StopVibration:
    case VisualScriptNodeType::SetVibrationStrength:
    case VisualScriptNodeType::BeginRebind:
    case VisualScriptNodeType::ShowBinding:
    case VisualScriptNodeType::ResetBindings: {
        if (inputManager == nullptr) { error = "InputManagerが未設定です。"; return false; }
        const auto device = node.inputCode == 1 ? InputManager::RebindDevice::Gamepad : InputManager::RebindDevice::KeyboardMouse;
        if (node.type == VisualScriptNodeType::VibratePad) {
            inputManager->SetVibration(node.player, node.floatValue, node.floatValueB, node.vectorValue.x);
        } else if (node.type == VisualScriptNodeType::StopVibration) {
            inputManager->StopVibration(node.player);
        } else if (node.type == VisualScriptNodeType::SetVibrationStrength) {
            Value strength;
            if (!ReadInput(graph,node,1,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,strength,error)) { return false; }
            if (!std::isfinite(strength.number) || strength.number < 0 || strength.number > 1) { error = "振動の強さは0〜1で指定してください。"; return false; }
            inputManager->SetVibrationStrength(strength.number);
            if (owner.GetScene() != nullptr && owner.GetScene()->GetGameSession() != nullptr) {
                owner.GetScene()->GetGameSession()->displayRequest.vibration = strength.number;
            }
        } else if (node.type == VisualScriptNodeType::BeginRebind) {
            if (!inputManager->BeginRebind(node.stringValue, node.key, device)) { error = "入力アクションが未定義です: " + node.stringValue; return false; }
        } else if (node.type == VisualScriptNodeType::ResetBindings) {
            inputManager->ResetUserBindings(node.stringValue);
        } else {
            Value target;
            if (!ReadInput(graph,node,1,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,0,target,error)) { return false; }
            auto* ui = target.gameObject != nullptr ? target.gameObject->GetComponent<UIElementComponent>() : nullptr;
            if (ui == nullptr) { error = "対象にUI Elementがありません。"; return false; }
            ui->text = inputManager->DescribeAction(node.stringValue, device, node.key);
        }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::SetUIInteractable:
    case VisualScriptNodeType::SetUIImage:
    case VisualScriptNodeType::SetUIColor:
    case VisualScriptNodeType::SnapUIGauge:
    case VisualScriptNodeType::SetUITextReveal: {
        Value target;
        if (!ReadInput(graph,node,1,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,0,target,error)) { return false; }
        auto* ui = target.gameObject != nullptr ? target.gameObject->GetComponent<UIElementComponent>() : nullptr;
        if (ui == nullptr) { error = "対象にUI Elementがありません。"; return false; }
        if (node.type == VisualScriptNodeType::SetUIInteractable) {
            Value enabled;
            if (!ReadInput(graph,node,2,MakeBoolean(node.boolValue),owner,inputManager,deltaTime,budget,0,enabled,error)) { return false; }
            ui->interactable = enabled.boolean;
        } else if (node.type == VisualScriptNodeType::SetUIImage) {
            ui->style.image.guid = node.stringValue;
        } else if (node.type == VisualScriptNodeType::SetUIColor) {
            Value rgb, alpha;
            if (!ReadInput(graph,node,2,MakeVector(node.vectorValue),owner,inputManager,deltaTime,budget,0,rgb,error) ||
                !ReadInput(graph,node,3,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,alpha,error)) { return false; }
            if (!std::isfinite(rgb.vector.x) || !std::isfinite(rgb.vector.y) || !std::isfinite(rgb.vector.z) || !std::isfinite(alpha.number)) { error = "UIの色が不正です。"; return false; }
            ui->color = {rgb.vector.x, rgb.vector.y, rgb.vector.z, alpha.number};
        } else if (node.type == VisualScriptNodeType::SnapUIGauge) {
            if (ui->kind != UIElementComponent::Kind::Gauge) { error = "対象はGaugeである必要があります。"; return false; }
            ui->SnapGauge();
        } else {
            Value count;
            if (!ReadInput(graph,node,2,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,count,error)) { return false; }
            if (!std::isfinite(count.number)) { error = "文字数が不正です。"; return false; }
            ui->visibleCharacters = count.number < 0 ? -1 : static_cast<int>((std::min)(count.number, 100000.0f));
        }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::SetLanguage: {
        auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        if (session == nullptr) { error = "GameSessionが未設定です。"; return false; }
        if (!session->SetLanguage(node.stringValue, error)) { session->lastError = error; return false; }
        session->displayRequest.language = node.stringValue;
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::DeleteSave: {
        auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        if (session == nullptr) { error = "GameSessionが未設定です。"; return false; }
        if (!session->DeleteSave(node.stringValue, error)) { session->lastError = error; return false; }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::SetFullscreen:
    case VisualScriptNodeType::SetVSync:
    case VisualScriptNodeType::SetRenderScale: {
        auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        if (session == nullptr) { error = "ゲームセッションがありません。"; return false; }
        Value value;
        if (node.type == VisualScriptNodeType::SetRenderScale) {
            if (!ReadInput(graph,node,1,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,value,error)) { return false; }
            if (!std::isfinite(value.number) || value.number < 0.25f || value.number > 1.0f) { error = "描画解像度の倍率は0.25〜1で指定してください。"; return false; }
            session->displayRequest.renderScale = value.number;
        } else {
            if (!ReadInput(graph,node,1,MakeBoolean(node.boolValue),owner,inputManager,deltaTime,budget,0,value,error)) { return false; }
            (node.type == VisualScriptNodeType::SetFullscreen ? session->displayRequest.fullscreen : session->displayRequest.vsync) = value.boolean;
        }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::SetUIText:
    case VisualScriptNodeType::SetUIGauge:
    case VisualScriptNodeType::SetUIVisible: {
        Value target;
        if (!ReadInput(graph,node,1,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,0,target,error)) { return false; }
        auto* ui = target.gameObject != nullptr ? target.gameObject->GetComponent<UIElementComponent>() : nullptr;
        if (ui == nullptr) { error = "対象にUI Elementがありません。"; return false; }
        if (node.type == VisualScriptNodeType::SetUIVisible) {
            Value visible;
            if (!ReadInput(graph,node,2,MakeBoolean(node.boolValue),owner,inputManager,deltaTime,budget,0,visible,error)) { return false; }
            ui->visible = visible.boolean;
        } else {
            Value value;
            if (!ReadInput(graph,node,2,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,value,error)) { return false; }
            if (!std::isfinite(value.number)) { error = "UIの値が不正です。"; return false; }
            if (node.type == VisualScriptNodeType::SetUIGauge) {
                if (ui->kind != UIElementComponent::Kind::Gauge) { error = "対象はGaugeである必要があります。"; return false; }
                Value maximum;
                if (!ReadInput(graph,node,3,MakeFloat(node.floatValueB),owner,inputManager,deltaTime,budget,0,maximum,error)) { return false; }
                if (!std::isfinite(maximum.number) || maximum.number <= 0) { error = "ゲージの最大値は0より大きくしてください。"; return false; }
                ui->maximum = maximum.number; ui->value = std::clamp(value.number,0.0f,maximum.number);
            } else {
                if (ui->kind != UIElementComponent::Kind::Text && ui->kind != UIElementComponent::Kind::Button) { error = "対象はTextかButtonである必要があります。"; return false; }
                std::ostringstream number; number << std::fixed << std::setprecision(std::clamp(node.key,0,6)) << value.number;
                std::string text = node.stringValue;
                size_t position = 0;
                while ((position = text.find("{value}",position)) != std::string::npos) { text.replace(position,7,number.str()); position += number.str().size(); }
                if (text.size() > 8192) { error = "UIテキストが長すぎます。"; return false; }
                ui->text = std::move(text);
            }
        }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::NextScene:
    case VisualScriptNodeType::GoToScene:
    case VisualScriptNodeType::RestartScene: {
        const auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        if (session == nullptr) { error = "GameSessionが未設定です。"; return false; }
        const EngineAPI::SceneNavigator navigator(*session);
        const bool ok = node.type == VisualScriptNodeType::NextScene ? navigator.Next(error) :
            node.type == VisualScriptNodeType::GoToScene ? navigator.GoTo(node.stringValue,error) : navigator.Restart(error);
        session->lastError = error; if (!ok) { return false; }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::ChangeScene:
    case VisualScriptNodeType::SaveGame:
    case VisualScriptNodeType::LoadGame:
    case VisualScriptNodeType::SetSharedFloat:
    case VisualScriptNodeType::SetSharedBoolean:
    case VisualScriptNodeType::SetSharedVector3: {
        auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        if (session == nullptr) { error = "GameSessionが未設定です。"; return false; }
        if (node.type == VisualScriptNodeType::ChangeScene) {
            if (!session->RequestScene(node.stringValue,error)) { session->lastError = error; return false; }
        } else if (node.type == VisualScriptNodeType::SaveGame || node.type == VisualScriptNodeType::LoadGame) {
            const bool ok = node.type == VisualScriptNodeType::SaveGame ? GameSave::Save(*owner.GetScene(),node.stringValue,error) : GameSave::Load(*owner.GetScene(),node.stringValue,error);
            session->lastError = error; error.clear();
            return ExecuteOutput(graph,node.id,ok ? 0 : 1,owner,inputManager,deltaTime,budget,error);
        } else {
            SharedGameValue value;
            Value input;
            const Value fallback = node.type == VisualScriptNodeType::SetSharedBoolean ? MakeBoolean(node.boolValue) :
                node.type == VisualScriptNodeType::SetSharedVector3 ? MakeVector(node.vectorValue) : MakeFloat(node.floatValue);
            if (!ReadInput(graph,node,1,fallback,owner,inputManager,deltaTime,budget,0,input,error)) { return false; }
            if (node.type == VisualScriptNodeType::SetSharedBoolean) { value.type = SharedGameValue::Type::Boolean; value.boolean = input.boolean; }
            else if (node.type == VisualScriptNodeType::SetSharedVector3) { value.type = SharedGameValue::Type::Vector3; value.vector = input.vector; }
            else { value.number = input.number; }
            if (!session->Set(node.stringValue,value,error)) { return false; }
        }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::PlayAudio:
    case VisualScriptNodeType::PauseSound:
    case VisualScriptNodeType::ResumeSound:
    case VisualScriptNodeType::StopSound:
    case VisualScriptNodeType::SetSoundPosition:
    case VisualScriptNodeType::SetSoundBus:
    case VisualScriptNodeType::SetSoundVolume: {
        AudioManager* manager =
            owner.GetScene() != nullptr ? owner.GetScene()->GetAudioManager() : nullptr;
        if (manager == nullptr) {
            error = "AudioManagerが未設定です。";
            return false;
        }
        if (node.stringValue.empty()) {
            error = "音声ファイル（WAV／OGG）を指定してください。";
            return false;
        }
        if (audioManager_ != manager || audioLifetime_.expired()) {
            StopAudio();
            audioManager_ = manager;
            audioLifetime_ = manager->GetLifetimeToken();
        }
        const bool usesVolume = node.type == VisualScriptNodeType::PlayAudio ||
                                node.type == VisualScriptNodeType::SetSoundVolume;
        Value volume;
        if (usesVolume && !ReadInput(graph, node, 1, MakeFloat(node.floatValue), owner,
                                     inputManager, deltaTime, budget, 0, volume, error)) {
            return false;
        }
        if (usesVolume &&
            (!std::isfinite(volume.number) || volume.number < 0 || volume.number > 1)) {
            error = "音量は0〜1で指定してください。";
            return false;
        }
        auto it = audioInstances_.find(node.stringValue);
        // Position and group can be set before the first play, so these also load the sound.
        const bool createsSound = node.type == VisualScriptNodeType::PlayAudio ||
                                  node.type == VisualScriptNodeType::SetSoundPosition ||
                                  node.type == VisualScriptNodeType::SetSoundBus;
        if (createsSound && it == audioInstances_.end()) {
            if (audioInstances_.size() >= 128) {
                error = "Scriptの音声数上限に達しました。";
                return false;
            }
            const int source = manager->LoadWave(node.stringValue);
            if (source < 0) {
                error = manager->GetLastError();
                return false;
            }
            const int instance = manager->CreateInstance(source);
            if (instance < 0) {
                error = manager->GetLastError();
                return false;
            }
            it = audioInstances_.emplace(node.stringValue, instance).first;
        }
        if (it != audioInstances_.end()) {
            if (node.type == VisualScriptNodeType::StopSound) {
                manager->Stop(it->second);
            } else if (node.type == VisualScriptNodeType::PauseSound)
                manager->Pause(it->second);
            else if (node.type == VisualScriptNodeType::ResumeSound)
                manager->Resume(it->second);
            else if (node.type == VisualScriptNodeType::SetSoundBus) {
                if (node.key < 0 || node.key >= static_cast<int>(AudioManager::kBusCount)) { error = "音声の分類が不正です。"; return false; }
                manager->SetSoundBus(it->second, static_cast<AudioBus>(node.key));
            } else if (node.type == VisualScriptNodeType::SetSoundPosition) {
                Value target;
                if (!ReadInput(graph,node,1,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,0,target,error)) { return false; }
                if (target.gameObject == nullptr) { error = "音声の位置の対象が見つかりません。"; return false; }
                if (!manager->SetSoundPosition(it->second, target.gameObject->GetTransform().GetWorldPosition(), node.floatValue, node.floatValueB)) {
                    error = manager->GetLastError();
                    return false;
                }
            } else {
                manager->SetVolume(it->second, volume.number);
                if (node.type == VisualScriptNodeType::PlayAudio &&
                    !manager->Play(it->second, node.boolValue)) {
                    error = manager->GetLastError();
                    return false;
                }
            }
        }
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::PlayAnimation:
    case VisualScriptNodeType::StopAnimation:
    case VisualScriptNodeType::PlayParticles:
    case VisualScriptNodeType::StopParticles:
    case VisualScriptNodeType::SetRendererColor:
    case VisualScriptNodeType::SetShaderMaterial: {
        Value target;
        if (!ReadInput(graph,node,1,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,0,target,error)) { return false; }
        if (target.gameObject == nullptr) { error = "演出の対象が見つかりません。"; return false; }
        GameObject& object = *target.gameObject;
        if (node.type == VisualScriptNodeType::PlayParticles || node.type == VisualScriptNodeType::StopParticles) {
            auto* emitter = object.GetComponent<ParticleEmitterComponent>();
            if (emitter == nullptr || !emitter->IsEnabled()) { error = "有効なParticle Emitterが必要です。"; return false; }
            if (node.type == VisualScriptNodeType::PlayParticles) { if(behaviorInstanceId_)ownedCleanup_["particles."+std::to_string(object.GetId())]=BehaviorResources::Particles(object,behaviorInstanceId_); emitter->Play(); emitter->Emit(emitter->GetBurstCount()); }
            else { emitter->Stop(node.boolValue); }
        } else if (node.type == VisualScriptNodeType::SetRendererColor) {
            Value rgb, alpha;
            if (!ReadInput(graph,node,2,MakeVector(node.vectorValue),owner,inputManager,deltaTime,budget,0,rgb,error) ||
                !ReadInput(graph,node,3,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,alpha,error)) { return false; }
            if (!std::isfinite(rgb.vector.x) || !std::isfinite(rgb.vector.y) || !std::isfinite(rgb.vector.z) || !std::isfinite(alpha.number) || alpha.number < 0 || alpha.number > 1) { error = "色またはAlphaが不正です。"; return false; }
            const Vector4 color{rgb.vector.x,rgb.vector.y,rgb.vector.z,alpha.number};
            if(behaviorInstanceId_)ownedCleanup_["color."+std::to_string(object.GetId())]=BehaviorResources::RendererColor(object,behaviorInstanceId_,color);
            bool changed = false;
            for (const auto& component : object.GetComponents()) {
                if (auto* model = dynamic_cast<ModelRendererComponent*>(component.get())) { model->SetColor(color); changed = true; }
                else if (auto* sprite = dynamic_cast<SpriteRendererComponent*>(component.get())) { sprite->SetColor(color); changed = true; }
                else if (auto* primitive = dynamic_cast<PrimitiveRendererComponent*>(component.get())) { primitive->SetColor(color); changed = true; }
            }
            if (!changed) { error = "色を変更できるRendererがありません。"; return false; }
        } else {
            auto* renderer = object.GetComponent<ModelRendererComponent>();
            if (renderer == nullptr || !renderer->IsEnabled()) { error = "有効なModel Rendererが必要です。"; return false; }
            if (node.type == VisualScriptNodeType::PlayAnimation) {
                if (!std::isfinite(node.floatValue) || node.floatValue < 0 || node.floatValue > 100) { error = "再生速度は0〜100です。"; return false; }
                if (!renderer->PlayAnimation(node.stringValue,node.key != 0)) { error = "アニメーションが見つかりません: " + node.stringValue; return false; }
                renderer->SetAnimationLooping(node.boolValue); renderer->SetAnimationPlaybackSpeed(node.floatValue);
            } else if (node.type == VisualScriptNodeType::StopAnimation) { renderer->StopAnimation(); }
            else {
                if (renderer->GetModel() == nullptr || node.inputCode >= renderer->GetModel()->GetMaterialCount()) { error = "マテリアルSlotが存在しません。"; return false; }
                if (node.type == VisualScriptNodeType::SetShaderMaterial) {
                    if (node.stringValue.empty()) {
                        if(behaviorInstanceId_){const auto before=renderer->GetShaderMaterial(node.inputCode);const bool inherited=before==renderer->GetAuthoredShaderMaterial(node.inputCode);renderer->ClearRuntimeMaterial(node.inputCode);ownedCleanup_["slot."+std::to_string(object.GetId())+"."+std::to_string(node.inputCode)]=BehaviorResources::MaterialSlot(object,behaviorInstanceId_,node.inputCode,before,inherited,{});}
                        else renderer->ClearShaderMaterial(node.inputCode);
                    }
                    else {
                        auto* shaders = owner.GetScene() != nullptr ? owner.GetScene()->GetShaderManager() : nullptr;
                        if (shaders == nullptr || shaders->GetMaterialPipelineState(node.stringValue) == nullptr) { error = "登録されたマテリアルが見つかりません: " + node.stringValue; return false; }
                        auto material=std::make_shared<Material>(shaders,node.stringValue);
                        if(behaviorInstanceId_){const auto before=renderer->GetShaderMaterial(node.inputCode);const bool inherited=before==renderer->GetAuthoredShaderMaterial(node.inputCode);renderer->SetRuntimeMaterial(node.inputCode,material);ownedCleanup_["slot."+std::to_string(object.GetId())+"."+std::to_string(node.inputCode)]=BehaviorResources::MaterialSlot(object,behaviorInstanceId_,node.inputCode,before,inherited,material);}
                        else renderer->SetShaderMaterial(node.inputCode,std::move(material));
                    }
                } else {
                    Value value;
                    if (!ReadInput(graph,node,2,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,0,value,error)) { return false; }
                    const auto material = renderer->GetShaderMaterial(node.inputCode);
                    if (material == nullptr || !std::isfinite(value.number)) { error = "対象のShader Materialまたは値が不正です。"; return false; }
                    auto copy = std::make_shared<Material>(*material);
                    if (!copy->SetFloat(node.stringValue,value.number)) { error = "Floatパラメーターが見つかりません: " + node.stringValue; return false; }
                    renderer->SetShaderMaterial(node.inputCode,std::move(copy));
                }
            }
        }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::ChangeState: {
        Value target;
        if (!ReadInput(graph, node, 1, MakeGameObject(&owner), owner, inputManager, deltaTime,
                       budget, 0, target, error))
            return false;
        auto* script =
            target.gameObject ? target.gameObject->GetComponent<VisualScriptComponent>() : nullptr;
        std::string issue;
        const bool accepted = script && script->IsEnabled() &&
                              script->RequestState(node.stringValue, issue, node.floatValue);
        if (!accepted) {
            error = issue.empty() ? "対象の有効なVisual Scriptが必要です。" : issue;
            CaptureRuntimeError(owner, &node, error);
            error.clear();
        }
        return ExecuteOutput(graph, node.id, accepted ? 0 : 1, owner, inputManager, deltaTime,
                             budget, error);
    }
    case VisualScriptNodeType::UpdatePlayerCamera: {
        Value target;
        if (!ReadInput(graph, node, 1, MakeGameObject(&owner), owner, inputManager, deltaTime,
                       budget, 0, target, error))
            return false;
        auto* rig =
            target.gameObject ? target.gameObject->GetComponent<PlayerCameraRig>() : nullptr;
        if (!rig || !rig->IsEnabled()) {
            error = "対象の有効なPlayerCameraRigが必要です。";
            return false;
        }
        const POINT raw = inputManager ? inputManager->GetMouseDelta() : POINT{};
        const auto rawStick = inputManager ? inputManager->GetRightStick() : GamepadStick{};
        Value mouse, stick;
        if (!ReadInput(graph, node, 2,
                       MakeVector({static_cast<float>(raw.x), static_cast<float>(raw.y), 0}), owner,
                       inputManager, deltaTime, budget, 0, mouse, error) ||
            !ReadInput(graph, node, 3, MakeVector({rawStick.x, rawStick.y, 0}), owner, inputManager,
                       deltaTime, budget, 0, stick, error))
            return false;
        const auto finite = [](const Vector3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        };
        if (!finite(mouse.vector) || !finite(stick.vector)) {
            error = "視点入力には有限値を指定してください。";
            return false;
        }
        const bool active =
            rig->RequestUpdate(inputManager, deltaTime, &mouse.vector, &stick.vector);
        return ExecuteOutput(graph, node.id, active ? 0 : 1, owner, inputManager, deltaTime, budget,
                             error);
    }
    case VisualScriptNodeType::SetCharacterFloat:
    case VisualScriptNodeType::SetCharacterBoolean:
    case VisualScriptNodeType::SetPlayerCameraFloat:
    case VisualScriptNodeType::SetPlayerCameraBoolean: {
        const bool camera = node.type == VisualScriptNodeType::SetPlayerCameraFloat ||
                            node.type == VisualScriptNodeType::SetPlayerCameraBoolean;
        const bool boolean = node.type == VisualScriptNodeType::SetCharacterBoolean ||
                             node.type == VisualScriptNodeType::SetPlayerCameraBoolean;
        Value target, value;
        if (!ReadInput(graph, node, 1, MakeGameObject(&owner), owner, inputManager, deltaTime,
                       budget, 0, target, error) ||
            !ReadInput(graph, node, 2,
                       boolean ? MakeBoolean(node.boolValue) : MakeFloat(node.floatValue), owner,
                       inputManager, deltaTime, budget, 0, value, error))
            return false;
        auto* motor = target.gameObject ? target.gameObject->GetComponent<CharacterMotorComponent>()
                                        : nullptr;
        auto* rig =
            target.gameObject ? target.gameObject->GetComponent<PlayerCameraRig>() : nullptr;
        if (camera ? (!rig || !rig->IsEnabled()) : (!motor || !motor->IsEnabled())) {
            error = "対象の有効な移動／カメラコンポーネントが必要です。";
            return false;
        }
        using namespace VisualScriptJson;
        JsonValue json;
        if (!JsonParser(camera ? rig->settings.ToJson() : motor->settings.ToJson())
                 .Parse(json, error))
            return false;
        const auto* field = json.Find(node.stringValue);
        if (node.stringValue == "version" || !field ||
            field->type != (boolean ? JsonValue::Type::Boolean : JsonValue::Type::Number)) {
            error = "設定項目の名前または型が不正です: " + node.stringValue;
            return false;
        }
        if (!boolean && !std::isfinite(value.number)) {
            error = "設定値には有限値を指定してください。";
            return false;
        }
        json.object[node.stringValue] = boolean ? Boolean(value.boolean) : Number(value.number);
        if (camera) {
            PlayerCameraSettings settings;
            if (!PlayerCameraSettings::FromJson(Dump(json), settings, error))
                return false;
            if (settings.mode != rig->settings.mode)
                rig->OnDisable();
            if (!settings.lockPointer)
                rig->ReleasePointer();
            rig->settings = settings;
        } else {
            CharacterMotorSettings settings;
            if (!CharacterMotorSettings::FromJson(Dump(json), settings, error))
                return false;
            const bool planeChanged = settings.plane != motor->settings.plane;
            const bool enabledChanged = settings.controlsEnabled != motor->settings.controlsEnabled;
            motor->settings = settings;
            if (planeChanged)
                motor->Start();
            if (enabledChanged)
                motor->SetControlsEnabled(settings.controlsEnabled);
        }
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::SetCharacterMove:
    case VisualScriptNodeType::RequestCharacterJump:
    case VisualScriptNodeType::SetCharacterJumpHeld:
    case VisualScriptNodeType::RequestCharacterDash:
    case VisualScriptNodeType::SetCharacterControls:
    case VisualScriptNodeType::AddCharacterKnockback: {
        Value target;if(!ReadInput(graph,node,1,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,0,target,error))return false;
        auto* motor=target.gameObject?target.gameObject->GetComponent<CharacterMotorComponent>():nullptr;
        if(!motor||!motor->IsEnabled()){error="対象の有効なCharacterMotorが必要です。";return false;}
        if(motor->graphDriven&&(node.type==VisualScriptNodeType::SetCharacterMove||node.type==VisualScriptNodeType::RequestCharacterJump||node.type==VisualScriptNodeType::RequestCharacterDash||node.type==VisualScriptNodeType::SetCharacterJumpHeld)){error="この要求ノードは旧方式用です。ノード制御の操作テンプレートでは、対応する内部グラフの入力・条件を編集してください。";return false;}
        bool accepted=true;
        if(node.type==VisualScriptNodeType::SetCharacterMove||node.type==VisualScriptNodeType::AddCharacterKnockback){
            Value value;if(!ReadInput(graph,node,2,MakeVector(node.vectorValue),owner,inputManager,deltaTime,budget,0,value,error))return false;
            if(!std::isfinite(value.vector.x)||!std::isfinite(value.vector.y)||!std::isfinite(value.vector.z)){error="移動入力・外部速度には有限値を指定してください。";return false;}
            if(node.type==VisualScriptNodeType::AddCharacterKnockback)motor->AddExternalVelocity(value.vector);
            else{Value run;if(!ReadInput(graph,node,3,MakeBoolean(node.boolValue),owner,inputManager,deltaTime,budget,0,run,error))return false;motor->SubmitMove(value.vector,run.boolean);}
        }else if(node.type==VisualScriptNodeType::RequestCharacterDash)accepted=motor->RequestDash();
        else{Value enabled;if(!ReadInput(graph,node,2,MakeBoolean(node.boolValue),owner,inputManager,deltaTime,budget,0,enabled,error))return false;
            if(node.type==VisualScriptNodeType::SetCharacterControls)motor->SetControlsEnabled(enabled.boolean);
            else if(node.type==VisualScriptNodeType::SetCharacterJumpHeld)motor->SetJumpHeld(enabled.boolean);
            else accepted=motor->RequestJump(enabled.boolean);
        }
        return ExecuteOutput(graph,node.id,accepted?0:1,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::SetVelocity:
    case VisualScriptNodeType::AddForce: {
        Value target, value;
        if (!ReadInput(graph,node,1,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,0,target,error) ||
            !ReadInput(graph,node,2,MakeVector(node.vectorValue),owner,inputManager,deltaTime,budget,0,value,error)) { return false; }
        auto* body = target.gameObject != nullptr ? target.gameObject->GetComponent<RigidbodyComponent>() : nullptr;
        if (body == nullptr || !body->IsEnabled()) { error = "対象の有効なRigidbodyが必要です。"; return false; }
        if (!std::isfinite(value.vector.x) || !std::isfinite(value.vector.y) || !std::isfinite(value.vector.z)) { error = "速度または力が不正です。"; return false; }
        if (node.type == VisualScriptNodeType::SetVelocity) { body->SetVelocity(value.vector); }
        else { body->AddForce(value.vector); }
        return ExecuteOutput(graph,node.id,0,owner,inputManager,deltaTime,budget,error);
    }
    case VisualScriptNodeType::DoOnce:
        if (inputPinIndex == 1) { firedOnce_.erase(NodeStateKey(node.id)); return true; }
        if (!firedOnce_.insert(NodeStateKey(node.id)).second) { return true; }
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    case VisualScriptNodeType::Cooldown: {
        if (inputPinIndex == 2) { cooldownUntil_.erase(NodeStateKey(node.id)); return true; }
        Value duration;
        if (!ReadInput(graph, node, 1, MakeFloat(node.floatValue), owner, inputManager, deltaTime, budget, 0, duration, error)) { return false; }
        if (!std::isfinite(duration.number) || duration.number < 0.0f) { error = "クールダウン秒数は0以上にしてください。"; return false; }
        const auto it = cooldownUntil_.find(NodeStateKey(node.id));
        const bool blocked = it != cooldownUntil_.end() && clock_ < it->second;
        if (!blocked) { cooldownUntil_[NodeStateKey(node.id)] = clock_ + duration.number; }
        return ExecuteOutput(graph, node.id, blocked ? 1 : 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::Delay:
    case VisualScriptNodeType::StartTimer: {
        const bool delay = node.type == VisualScriptNodeType::Delay;
        if (functionStack_.empty() && timers_.contains(node.id)) {
            return delay || ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
        }
        Value duration;
        if (!ReadInput(graph, node, 1, MakeFloat(node.floatValue), owner, inputManager, deltaTime, budget, 0, duration, error)) { return false; }
        if (!std::isfinite(duration.number) || duration.number < 0.0f || (!delay && duration.number == 0.0f)) {
            error = "待機は0秒以上、タイマーは0秒より大きくしてください。"; return false;
        }
        if (timers_.size() >= 256) { error = "同時タイマー数の上限に達しました。"; return false; }
        if (!delay) {
            if (node.stringValue.empty()) { error = "タイマー名を指定してください。"; return false; }
            for (const auto& [id, timer] : timers_) {
                (void)id;
                if (!timer.delay && timer.name == node.stringValue) { error = "同名のタイマーが実行中です。"; return false; }
            }
        }
        Timer timer;
        timer.graphId = graph.GetGraphId();
        timer.nodeId = node.id;
        if (!functionStack_.empty()) {
            if (!delay) {
                error = "処理セット内では待機ノードを使用してください。";
                return false;
            }
            for (const auto& frame : functionStack_) {
                const auto* function =
                    document_ ? document_->FindFunction(frame->graphId) : nullptr;
                if (!function || !function->subgraph || function->pure) {
                    error = "待機を含む呼び出しはすべて処理セット（サブグラフ）にしてください。";
                    return false;
                }
            }
            timer.functionFrames = functionStack_;
            timer.functionRevision = document_->ToJson();
            for (auto& frame : functionStack_)
                frame->suspended = true;
        }
        timer.stateEpoch = stateScopeEpoch_;
        timer.remaining = duration.number;
        timer.interval = duration.number;
        timer.repeat = !delay && node.boolValue;
        timer.delay = delay;
        timer.name = node.stringValue;
        timer.otherId = eventGameObject_ != nullptr ? eventGameObject_->GetId() : 0;
        timer.traceOriginInvocationId = activeTraceInvocationId_;
        timer.originEventKnown = errorContext_.eventKnown;
        timer.originEventType = errorContext_.eventType;
        timer.originEventName = errorContext_.eventName;
        timer.eventValue = eventValue_;timer.typedAsset=typedEventAsset_;timer.typedValues=typedEventValues_;timer.typedDepth=typedEventDepth_;
        timer.completedCalls=completedCalls_;
        timer.spawnedObjects = spawnedObjects_;
        const int timerKey = functionStack_.empty() && typedEventAsset_.empty() ? node.id : -nextMaterialWait_++;
        timers_[timerKey] = std::move(timer);
        return delay || ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::StopTimer:
        for (auto it = timers_.begin(); it != timers_.end();) {
            if (!it->second.delay && it->second.name == node.stringValue) { it = timers_.erase(it); }
            else { ++it; }
        }
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    case VisualScriptNodeType::SendCustomEvent: {
        Value target, value;
        if (!ReadInput(graph, node, 1, MakeGameObject(&owner), owner, inputManager, deltaTime, budget, 0, target, error) ||
            !ReadInput(graph, node, 2, MakeFloat(node.floatValue), owner, inputManager, deltaTime, budget, 0, value, error)) { return false; }
        if (target.gameObject == nullptr || owner.GetScene() == nullptr) { error = "イベント送信先が見つかりません。"; return false; }
        if (!owner.GetScene()->QueueScriptEvent(target.gameObject->GetId(), owner.GetId(), node.stringValue, value.number, error)) { return false; }
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::SpawnPrefab: {
        Scene* scene = owner.GetScene();
        if (scene == nullptr || scene->GetPrefabManager() == nullptr) { error = "PrefabManagerが未設定です。"; return false; }
        Value position;
        if (!ReadInput(graph, node, 1, MakeVector(node.vectorValue), owner, inputManager, deltaTime, budget, 0, position, error)) { return false; }
        GameObject* spawned = scene->GetPrefabManager()->Instantiate(*scene, node.stringValue, nullptr, error);
        if (spawned == nullptr) { return false; }
        spawned->GetTransform().SetWorldPosition(position.vector);
        spawnedObjects_[node.id] = spawned->GetId();
        error.clear();
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::SpawnExplosion: {
        Scene* scene = owner.GetScene();
        if (scene == nullptr) { error = "シーンがありません。"; return false; }
        Value position, scale;
        if (!ReadInput(graph, node, 1, MakeVector(owner.GetTransform().GetWorldPosition()), owner, inputManager, deltaTime, budget, 0, position, error) ||
            !ReadInput(graph, node, 2, MakeFloat(node.floatValue), owner, inputManager, deltaTime, budget, 0, scale, error)) { return false; }
        GameObject* explosion = ExplosionActions::SpawnExplosion(*scene, position.vector, {0.0f, 1.0f, 0.0f}, scale.number);
        if (explosion == nullptr) { error = "爆発を作れませんでした。描画の準備ができていません。"; return false; }
        spawnedObjects_[node.id] = explosion->GetId();
        error.clear();
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::FireExplosiveBullet: {
        Scene* scene = owner.GetScene();
        if (scene == nullptr) { error = "シーンがありません。"; return false; }
        // 未接続なら、自分の位置から自分の前方（ローカルの+Z）へ撃つ。
        const Matrix4x4 world = owner.GetTransform().GetWorldMatrix();
        const Vector3 forward{world.m[2][0], world.m[2][1], world.m[2][2]};
        Value origin, direction;
        if (!ReadInput(graph, node, 1, MakeVector(owner.GetTransform().GetWorldPosition()), owner, inputManager, deltaTime, budget, 0, origin, error) ||
            !ReadInput(graph, node, 2, MakeVector(forward), owner, inputManager, deltaTime, budget, 0, direction, error)) { return false; }
        GameObject* bullet = ExplosionActions::FireBullet(*scene, origin.vector, direction.vector, owner.GetId());
        if (bullet == nullptr) { error = "弾を撃てませんでした。方向が0か、描画の準備ができていません。"; return false; }
        spawnedObjects_[node.id] = bullet->GetId();
        error.clear();
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::DestroyGameObject: {
        Value target;
        if (!ReadInput(graph, node, 1, MakeGameObject(&owner), owner, inputManager, deltaTime, budget, 0, target, error)) { return false; }
        if (target.gameObject == nullptr) { error = "削除対象が存在しません。"; return false; }
        target.gameObject->GetScene()->DestroyGameObject(*target.gameObject);
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::SetPosition:
    case VisualScriptNodeType::SetRotation:
    case VisualScriptNodeType::SetScale:
    case VisualScriptNodeType::RotateGameObject:
    case VisualScriptNodeType::ScaleGameObject:
    {
        Value target, value;
        if (!ReadInput(graph, node, 1, MakeGameObject(&owner), owner, inputManager, deltaTime, budget, 0, target, error) ||
            !ReadInput(graph, node, 2, MakeVector(node.vectorValue), owner, inputManager, deltaTime, budget, 0, value, error)) { return false; }
        if (target.gameObject == nullptr) { error = "Transform操作の対象が存在しません。"; return false; }
        auto& transform = target.gameObject->GetTransform();
        switch (node.type) {
        case VisualScriptNodeType::SetPosition: transform.SetLocalPosition(value.vector); break;
        case VisualScriptNodeType::SetRotation: transform.SetLocalRotation(value.vector); break;
        case VisualScriptNodeType::SetScale: transform.SetLocalScale(value.vector); break;
        case VisualScriptNodeType::RotateGameObject: transform.Rotate(value.vector * (node.boolValue ? deltaTime : 1.0f)); break;
        case VisualScriptNodeType::ScaleGameObject: transform.SetLocalScale(transform.GetLocalScale() + value.vector * (node.boolValue ? deltaTime : 1.0f)); break;
        default: break;
        }
        return ExecuteOutput(graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::Branch: {
        Value condition;
        if (!ReadInput(
            graph, node, 1, MakeBoolean(false), owner, inputManager,
            deltaTime, budget, 0, condition, error)) {
            return false;
        }
        return ExecuteOutput(
            graph, node.id, condition.boolean ? 0 : 1,
            owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::Sequence:
        return ExecuteOutput(
            graph, node.id, 0, owner, inputManager, deltaTime, budget, error) &&
            ExecuteOutput(
                graph, node.id, 1, owner, inputManager,
                deltaTime, budget, error);
    case VisualScriptNodeType::Translate: {
        Value movement;
        if (!ReadInput(
            graph, node, 1, MakeVector(node.vectorValue), owner, inputManager,
            deltaTime, budget, 0, movement, error)) {
            return false;
        }
        if (node.boolValue) {
            movement.vector = movement.vector * deltaTime;
        }
        owner.GetTransform().Translate(movement.vector);
        return ExecuteOutput(
            graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::AddImpulse: {
        Value impulse;
        if (!ReadInput(
            graph, node, 1, MakeVector(node.vectorValue), owner, inputManager,
            deltaTime, budget, 0, impulse, error)) {
            return false;
        }
        RigidbodyComponent* rigidbody = owner.GetComponent<RigidbodyComponent>();
        if (rigidbody == nullptr) {
            error = "「瞬間的な力を加える」にはRigidbodyが必要です。";
            return false;
        }
        rigidbody->AddImpulse(impulse.vector);
        return ExecuteOutput(
            graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::PrintFloat: {
        Value value;
        if (!ReadInput(
            graph, node, 1, MakeFloat(node.floatValue), owner, inputManager,
            deltaTime, budget, 0, value, error)) {
            return false;
        }
        std::cout << "[VisualScript] " << owner.GetName()
            << ": " << value.number << '\n';
        return ExecuteOutput(
            graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::SetBooleanVariable:
    case VisualScriptNodeType::SetFloatVariable:
    case VisualScriptNodeType::SetVector3Variable:
    case VisualScriptNodeType::SetGameObjectVariable: {
        const VisualScriptVariable* definition =
            (node.graphVariable&&document_?document_:&graph)->FindVariable(node.stringValue);
        if (definition == nullptr) {
            error = "設定する変数が見つかりません: " + node.stringValue;
            return false;
        }
        const VisualScriptValueType expectedType =
            node.type == VisualScriptNodeType::SetBooleanVariable
            ? VisualScriptValueType::Boolean
            : node.type == VisualScriptNodeType::SetFloatVariable
            ? VisualScriptValueType::Float
            : node.type == VisualScriptNodeType::SetGameObjectVariable ? VisualScriptValueType::GameObject : VisualScriptValueType::Vector3;
        if (definition->type != expectedType) {
            error = "変数と設定ノードの型が一致しません: " + node.stringValue;
            return false;
        }
        Value fallback;
        if (node.type == VisualScriptNodeType::SetBooleanVariable) {
            fallback = MakeBoolean(node.boolValue);
        } else if (node.type == VisualScriptNodeType::SetFloatVariable) {
            fallback = MakeFloat(node.floatValue);
        } else if (node.type == VisualScriptNodeType::SetGameObjectVariable) {
            fallback = MakeGameObject(nullptr);
        } else {
            fallback = MakeVector(node.vectorValue);
        }
        Value value;
        if (!ReadInput(
            graph, node, 1, fallback, owner, inputManager,
            deltaTime, budget, 0, value, error)) {
            return false;
        }
        if (value.type == VisualScriptValueType::GameObject) { value.gameObject = nullptr; }
        VariableStorage(node)[node.stringValue] = value;
        return ExecuteOutput(
            graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::TranslateGameObject: {
        Value target;
        Value movement;
        if (!ReadInput(
                graph, node, 1, MakeGameObject(&owner), owner, inputManager,
                deltaTime, budget, 0, target, error) ||
            !ReadInput(
                graph, node, 2, MakeVector(node.vectorValue), owner,
                inputManager, deltaTime, budget, 0, movement, error)) {
            return false;
        }
        if (target.gameObject == nullptr) {
            error = "移動対象のGameObjectが見つかりません。";
            return false;
        }
        if (node.boolValue) {
            movement.vector = movement.vector * deltaTime;
        }
        target.gameObject->GetTransform().Translate(movement.vector);
        return ExecuteOutput(
            graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    case VisualScriptNodeType::SetGameObjectActive: {
        Value target;
        Value active;
        if (!ReadInput(
                graph, node, 1, MakeGameObject(&owner), owner, inputManager,
                deltaTime, budget, 0, target, error) ||
            !ReadInput(
                graph, node, 2, MakeBoolean(node.boolValue), owner,
                inputManager, deltaTime, budget, 0, active, error)) {
            return false;
        }
        if (target.gameObject == nullptr) {
            error = "有効状態を変えるGameObjectが見つかりません。";
            return false;
        }
        target.gameObject->SetActive(active.boolean);
        return ExecuteOutput(
            graph, node.id, 0, owner, inputManager, deltaTime, budget, error);
    }
    default:
        error = "データノードは実行線へ接続できません。";
        return false;
    }
}

bool VisualScriptRuntime::ReadInput(
    const VisualScriptGraph& graph,
    const VisualScriptNode& node,
    int inputPinIndex,
    const Value& fallback,
    GameObject& owner,
    InputManager* inputManager,
    float deltaTime,
    int& budget,
    int depth,
    Value& result,
    std::string& error) {
    const VisualScriptLink* link = graph.FindInputLink(node.id, inputPinIndex);
    if (link == nullptr) {
        result = fallback;
        RecordPinValue(owner, node, PinDirection::Input, inputPinIndex, &result, true, {});
        return true;
    }
    const VisualScriptNode* source = graph.FindNode(link->sourceNodeId);
    if (source == nullptr) {
        error = "データリンクの接続元が見つかりません。";
        CaptureRuntimeError(owner, &node, error);
        RecordPinValue(owner, node, PinDirection::Input, inputPinIndex, nullptr, false, error, link);
        return false;
    }
    RecordLinkTrace(owner, *link);
    const bool success = EvaluateOutput(
        graph, *source, link->sourcePinIndex, owner, inputManager,
        deltaTime, budget, depth + 1, result, error);
    RecordPinValue(owner, node, PinDirection::Input, inputPinIndex, success ? &result : nullptr, false, success ? std::string{} : error, link);
    return success;
}

bool VisualScriptRuntime::EvaluateOutput(
    const VisualScriptGraph& graph,
    const VisualScriptNode& node,
    int outputPinIndex,
    GameObject& owner,
    InputManager* inputManager,
    float deltaTime,
    int& budget,
    int depth,
    Value& result,
    std::string& error) {
    GraphScope graphScope(*this,graph);
    if(evaluationStackDepth_>=64){error="実行・値計算の呼び出しが深すぎます（64段）。処理を分割してください。";CaptureRuntimeError(owner,&node,error);return false;}
    EvaluationScope evaluationScope(*this);
    const bool success = EvaluateOutputImpl(graph, node, outputPinIndex, owner,
        inputManager, deltaTime, budget, depth, result, error);
    RecordPinValue(owner, node, PinDirection::Output, outputPinIndex, success ? &result : nullptr, false, success ? std::string{} : error);
    if (!success) { CaptureRuntimeError(owner, &node, error); }
    return success;
}

bool VisualScriptRuntime::EvaluateOutputImpl(
    const VisualScriptGraph& graph,
    const VisualScriptNode& node,
    int outputPinIndex,
    GameObject& owner,
    InputManager* inputManager,
    float deltaTime,
    int& budget,
    int depth,
    Value& result,
    std::string& error) {
    (void)outputPinIndex;
    if (depth > 64) {
        error = "データノードの参照が深すぎます。";
        return false;
    }
    if (--budget < 0) {
        error = "1イベントの実行上限（1000ノード）を超えました。";
        return false;
    }
    BeforeDebugNode(owner, node.id);
    RecordNodeTrace(owner, node, outputPinIndex, true);
    if(ControlNodes::IsNode(node.type))return EvaluateControl(graph,node,outputPinIndex,owner,inputManager,deltaTime,budget,depth,result,error);
    if(node.type==VisualScriptNodeType::FunctionEntry) {
        const int pin=outputPinIndex-(node.functionPure?0:1);
        if(functionStack_.empty()||functionStack_.back()->graphId!=graph.GetGraphId()||pin<0||pin>=static_cast<int>(functionStack_.back()->arguments.size())){error="関数引数の呼び出し状態がありません。";return false;}
        result=functionStack_.back()->arguments[pin];
        if(result.type==VisualScriptValueType::GameObject)result.gameObject=owner.GetScene()?owner.GetScene()->FindGameObject(result.objectId):nullptr;
        return true;
    }
    if(node.type==VisualScriptNodeType::CallFunction) {
        const int pin=outputPinIndex-(node.functionPure?0:1);std::vector<Value> outputs;
        if(node.functionPure){if(!InvokeFunction(graph,node,owner,inputManager,deltaTime,budget,outputs,error))return false;}
        else {
            const auto& calls=CompletedCalls();const auto found=calls.find(node.id);
            if(found==calls.end()){error="関数の実行が完了していません。実行線を先につないでください。";return false;}
            if(pin<0||pin>=static_cast<int>(node.functionOutputs.size())||found->second.functionId!=node.functionId){error="実行後に関数定義が変更されました。再実行してください。";return false;}
            const auto& port=node.functionOutputs[pin];int index=-1;
            for(int i=0;i<static_cast<int>(found->second.ports.size());++i)if(found->second.ports[i].id==port.id&&found->second.ports[i].type==port.type){index=i;break;}
            if(index<0||index>=static_cast<int>(found->second.values.size())){error="実行済みの戻り値に対応するピンがありません。関数を再実行してください。";return false;}
            result=found->second.values[index];if(result.type==VisualScriptValueType::GameObject)result.gameObject=owner.GetScene()?owner.GetScene()->FindGameObject(result.objectId):nullptr;return true;
        }
        if(pin<0||pin>=static_cast<int>(outputs.size())){error="関数の戻り値ピンが不正です。";return false;}
        result=outputs[pin];if(result.type==VisualScriptValueType::GameObject)result.gameObject=owner.GetScene()?owner.GetScene()->FindGameObject(result.objectId):nullptr;return true;
    }
    if (PostNodes::IsGet(node.type))
        return EvaluatePost(graph, node, owner, inputManager, deltaTime, budget, depth, result,
                            error);
    if (MaterialNodes::IsGet(node.type))
        return EvaluateMaterial(graph, node, outputPinIndex, owner, inputManager, deltaTime, budget,
                                depth, result, error);
    switch (node.type) {
    case VisualScriptNodeType::GetBehaviorElapsed: result=MakeFloat(behaviorElapsed_);return true;
    case VisualScriptNodeType::IsSprinting: {
        Value target;if(!ReadInput(graph,node,0,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,depth,target,error))return false;
        const auto* motor=target.gameObject?target.gameObject->GetComponent<CharacterMotorComponent>():nullptr;
        if(!motor){error="対象に共通移動コンポーネントがありません。";return false;}
        result=MakeBoolean(motor->IsEnabled()&&motor->GetState().sprinting);return true;
    }

    case VisualScriptNodeType::ColorBrightness: {
        Value rgb;
        if (!ReadInput(graph, node, 0, MakeVector(node.vectorValue), owner, inputManager, deltaTime,
                       budget, depth + 1, rgb, error))
            return false;
        result = MakeFloat(rgb.vector.x * .2126f + rgb.vector.y * .7152f + rgb.vector.z * .0722f);
        return true;
    }
    case VisualScriptNodeType::IsGamePaused: {
        const auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        result = MakeBoolean(session != nullptr && session->IsGamePaused());
        return true;
    }
    case VisualScriptNodeType::GetUnscaledDelta: {
        const auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        result = MakeFloat(session != nullptr ? session->unscaledDelta : deltaTime);
        return true;
    }
    case VisualScriptNodeType::IsRebinding:
        result = MakeBoolean(inputManager != nullptr && inputManager->GetRebindState() == InputManager::RebindState::Listening);
        return true;
    case VisualScriptNodeType::GetUITextLength: {
        Value target;
        if (!ReadInput(graph,node,0,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,depth+1,target,error)) { return false; }
        const auto* ui = target.gameObject != nullptr ? target.gameObject->GetComponent<UIElementComponent>() : nullptr;
        if (ui == nullptr) { error = "対象にUI Elementがありません。"; return false; }
        const auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        const std::string& shown = session != nullptr ? session->GetLocalization().Translate(ui->text) : ui->text;
        result = MakeFloat(static_cast<float>(UITextShaper::CountCharacters(shown, ui->style.text.richText)));
        return true;
    }
    case VisualScriptNodeType::EventUIHoverEnter:
    case VisualScriptNodeType::EventUIHoverExit:
    case VisualScriptNodeType::EventButtonClick:
        if (outputPinIndex != 1) { error = "ボタンの実行ピンは値として使えません。"; return false; }
        result = MakeGameObject(eventGameObject_); return true;
    case VisualScriptNodeType::SaveExists: {
        const auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        result = MakeBoolean(session != nullptr && session->HasSave(node.stringValue));
        return true;
    }
    case VisualScriptNodeType::GetSharedFloat:
    case VisualScriptNodeType::GetSharedBoolean:
    case VisualScriptNodeType::GetSharedVector3: {
        auto session = owner.GetScene() != nullptr ? owner.GetScene()->GetGameSession() : nullptr;
        const auto* value = session != nullptr ? session->Find(node.stringValue) : nullptr;
        const auto expected = node.type == VisualScriptNodeType::GetSharedBoolean ? SharedGameValue::Type::Boolean :
            node.type == VisualScriptNodeType::GetSharedVector3 ? SharedGameValue::Type::Vector3 : SharedGameValue::Type::Float;
        if (value == nullptr || value->type != expected) { error = "共有変数が未定義、または型が違います: " + node.stringValue; return false; }
        result = expected == SharedGameValue::Type::Boolean ? MakeBoolean(value->boolean) : expected == SharedGameValue::Type::Vector3 ? MakeVector(value->vector) : MakeFloat(value->number);
        return true;
    }
    case VisualScriptNodeType::EventAnimationTransitionFinished:
    case VisualScriptNodeType::EventAnimationFinished:
        if (outputPinIndex == 2) {
            result = MakeFloat(eventValue_);
            return true;
        }
        if (outputPinIndex != 1) { error = "アニメーション終了の実行ピンは値として使えません。"; return false; }
        result = MakeGameObject(eventGameObject_); return true;
    case VisualScriptNodeType::ActionValue:
    case VisualScriptNodeType::ActionPressed:
    case VisualScriptNodeType::ActionTriggered:
    case VisualScriptNodeType::ActionReleased:
    case VisualScriptNodeType::MoveAction: {
        if (inputManager == nullptr) { error = "InputManagerが未設定です。"; return false; }
        if (node.type == VisualScriptNodeType::MoveAction) {
            if (!inputManager->HasAction(node.stringValue+"X") || !inputManager->HasAction(node.stringValue+"Y")) { error = "移動アクションのX/Yが未定義です。"; return false; }
            Vector3 value{inputManager->GetActionValue(node.stringValue+"X",node.player),0,inputManager->GetActionValue(node.stringValue+"Y",node.player)};
            if (value.Length() > 1.0f) { value.Normalize(); }
            result = MakeVector(value); return true;
        }
        if (node.actionBindings) {
            const auto [current, previous] = inputManager->EvaluateBindings(*node.actionBindings,node.player);
            const bool down = std::abs(current) > .5f, wasDown = std::abs(previous) > .5f;
            if (node.type == VisualScriptNodeType::ActionValue) result = MakeFloat(current);
            else result = MakeBoolean(node.type == VisualScriptNodeType::ActionPressed ? down :
                                      node.type == VisualScriptNodeType::ActionTriggered ? down && !wasDown : !down && wasDown);
        } else {
            if (!inputManager->HasAction(node.stringValue)) { error = "入力アクションが未定義です: " + node.stringValue; return false; }
            if (node.type == VisualScriptNodeType::ActionValue) result = MakeFloat(inputManager->GetActionValue(node.stringValue,node.player));
            else if (node.type == VisualScriptNodeType::ActionPressed) result = MakeBoolean(inputManager->IsActionPressed(node.stringValue,node.player));
            else if (node.type == VisualScriptNodeType::ActionTriggered) result = MakeBoolean(inputManager->IsActionTriggered(node.stringValue,node.player));
            else result = MakeBoolean(inputManager->IsActionReleased(node.stringValue,node.player));
        }
        return true;
    }
    case VisualScriptNodeType::MousePressed:
    case VisualScriptNodeType::MouseTriggered:
    case VisualScriptNodeType::MouseReleased:
    case VisualScriptNodeType::MousePosition:
    case VisualScriptNodeType::MouseDelta:
    case VisualScriptNodeType::MouseWheel:
    case VisualScriptNodeType::GamepadConnected:
    case VisualScriptNodeType::GamepadPressed:
    case VisualScriptNodeType::GamepadTriggered:
    case VisualScriptNodeType::GamepadReleased:
    case VisualScriptNodeType::GamepadLeftStick:
    case VisualScriptNodeType::GamepadRightStick:
    case VisualScriptNodeType::GamepadLeftTrigger:
    case VisualScriptNodeType::GamepadRightTrigger: {
        if (inputManager == nullptr) { error = "InputManagerが未設定です。"; return false; }
        switch (node.type) {
        case VisualScriptNodeType::MousePressed:
        case VisualScriptNodeType::MouseTriggered:
        case VisualScriptNodeType::MouseReleased: {
            if (node.inputCode > 4) { error = "マウスボタンが不正です。"; return false; }
            const auto button = static_cast<MouseButton>(node.inputCode);
            result = MakeBoolean(node.type == VisualScriptNodeType::MousePressed ? inputManager->IsMousePressed(button) :
                node.type == VisualScriptNodeType::MouseTriggered ? inputManager->IsMouseTriggered(button) : inputManager->IsMouseReleased(button)); return true;
        }
        case VisualScriptNodeType::MousePosition:
        case VisualScriptNodeType::MouseDelta: {
            const POINT value = node.type == VisualScriptNodeType::MousePosition ? inputManager->GetMousePosition() : inputManager->GetMouseDelta();
            result = MakeVector({static_cast<float>(value.x),static_cast<float>(value.y),0}); return true;
        }
        case VisualScriptNodeType::MouseWheel: result = MakeFloat(static_cast<float>(inputManager->GetMouseWheelDelta())/WHEEL_DELTA); return true;
        case VisualScriptNodeType::GamepadConnected: result = MakeBoolean(inputManager->IsGamepadConnected(node.player)); return true;
        case VisualScriptNodeType::GamepadPressed:
        case VisualScriptNodeType::GamepadTriggered:
        case VisualScriptNodeType::GamepadReleased: {
            if (node.inputCode == 0 || (node.inputCode & ~0xF3FFu) != 0) { error = "ゲームパッドボタンが不正です。"; return false; }
            const WORD button = static_cast<WORD>(node.inputCode);
            result = MakeBoolean(node.type == VisualScriptNodeType::GamepadPressed ? inputManager->IsGamepadButtonPressed(button,node.player) :
                node.type == VisualScriptNodeType::GamepadTriggered ? inputManager->IsGamepadButtonTriggered(button,node.player) : inputManager->IsGamepadButtonReleased(button,node.player)); return true;
        }
        case VisualScriptNodeType::GamepadLeftStick:
        case VisualScriptNodeType::GamepadRightStick: {
            const auto stick = node.type == VisualScriptNodeType::GamepadLeftStick ? inputManager->GetLeftStick(node.player) : inputManager->GetRightStick(node.player);
            result = MakeVector({stick.x,stick.y,0}); return true;
        }
        case VisualScriptNodeType::GamepadLeftTrigger: result = MakeFloat(inputManager->GetLeftTrigger(node.player)); return true;
        case VisualScriptNodeType::GamepadRightTrigger: result = MakeFloat(inputManager->GetRightTrigger(node.player)); return true;
        default: break;
        }
        return false;
    }

    case VisualScriptNodeType::GetAnimationState:
    case VisualScriptNodeType::IsAnimation:
    case VisualScriptNodeType::CrossFadeAnimation:
    case VisualScriptNodeType::BlendAnimations1D: {
        Value target;
        const int pin = (node.type == VisualScriptNodeType::CrossFadeAnimation ||
                         node.type == VisualScriptNodeType::BlendAnimations1D)
                            ? 1
                            : 0;
        if (!ReadInput(graph, node, pin, MakeGameObject(&owner), owner, inputManager, deltaTime,
                       budget, depth, target, error))
            return false;
        const auto* renderer =
            target.gameObject ? target.gameObject->GetComponent<ModelRendererComponent>() : nullptr;
        if (!renderer || !renderer->IsEnabled()) {
            error = "対象の有効なModelRendererが必要です。";
            return false;
        }
        const auto& p = renderer->GetAnimationPlayer();
        if (node.type == VisualScriptNodeType::IsAnimation) {
            const auto* model = renderer->GetModel();
            const int clipIndex = model ? model->FindAnimationIndex(node.stringValue) : -1;
            result = MakeBoolean(clipIndex >= 0 && clipIndex == static_cast<int>(p.ClipIndex()));
            return true;
        }
        if (node.type != VisualScriptNodeType::GetAnimationState) {
            result = MakeFloat(static_cast<float>(p.RequestId()));
            return true;
        }
        switch (outputPinIndex) {
        case 0:
            result = MakeBoolean(p.Playing());
            break;
        case 1:
            result = MakeBoolean(p.Looping());
            break;
        case 2:
            result = MakeFloat(p.Time());
            break;
        case 3:
            result = MakeFloat(p.Duration());
            break;
        case 4:
            result = MakeFloat(p.NormalizedTime());
            break;
        case 5:
            result = MakeBoolean(p.Transitioning());
            break;
        case 6:
            result = MakeFloat(p.BlendWeight());
            break;
        case 7:
            result = MakeFloat(p.Speed());
            break;
        case 8:
            result = MakeFloat(static_cast<float>(p.RequestId()));
            break;
        default:
            result = MakeFloat(static_cast<float>(p.ClipIndex()));
            break;
        }
        return true;
    }
    case VisualScriptNodeType::GetCharacterState: {
        Value target;if(!ReadInput(graph,node,0,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,depth,target,error))return false;
        const auto* motor=target.gameObject?target.gameObject->GetComponent<CharacterMotorComponent>():nullptr;
        if(!motor||!motor->IsEnabled()){error="対象の有効なCharacterMotorが必要です。";return false;}
        const auto& state = motor->GetState();
        switch (outputPinIndex) {
        case 0:
            result = MakeBoolean(state.grounded);
            break;
        case 1:
            result = MakeBoolean(motor->settings.jumpEnabled && !state.grounded);
            break;
        case 2:
            result = MakeBoolean(state.dashing);
            break;
        case 3:
            result = MakeBoolean(state.moving);
            break;
        case 4:
            result = MakeFloat(state.speed);
            break;
        case 5:
            result = MakeVector(state.velocity);
            break;
        case 6:
            result = MakeFloat(state.cooldown);
            break;
        case 7:
            result = MakeGameObject(owner.GetScene()->FindGameObject(state.groundObjectId));
            break;
        case 8:
            result = MakeVector(state.groundNormal);
            break;
        case 9:
            result = MakeFloat(state.slopeAngle);
            break;
        case 10:
            result = MakeBoolean(state.touchingWall);
            break;
        case 11:
            result = MakeBoolean(state.touchingCeiling);
            break;
        case 12:
            result = MakeVector(state.wallNormal);
            break;
        case 13:
            result = MakeGameObject(owner.GetScene()->FindGameObject(state.wallObjectId));
            break;
        default:
            result = MakeBoolean(state.crushed);
            break;
        }
        return true;
    }
    case VisualScriptNodeType::GetVelocity:
    case VisualScriptNodeType::CompareTag:
    case VisualScriptNodeType::LayerMatches:
    case VisualScriptNodeType::GetLayer: {
        Value target;
        if (!ReadInput(graph,node,0,MakeGameObject(&owner),owner,inputManager,deltaTime,budget,depth,target,error)) { return false; }
        if (node.type == VisualScriptNodeType::CompareTag) { result = MakeBoolean(target.gameObject != nullptr && target.gameObject->GetTag() == node.stringValue); return true; }
        if (node.type == VisualScriptNodeType::LayerMatches) { result = MakeBoolean(target.gameObject != nullptr && (node.layerMask & (1u << target.gameObject->GetLayer())) != 0); return true; }
        if (target.gameObject == nullptr) { error = "対象が見つかりません。"; return false; }
        if (node.type == VisualScriptNodeType::GetLayer) { result = MakeFloat(static_cast<float>(target.gameObject->GetLayer())); return true; }
        const auto* body = target.gameObject->GetComponent<RigidbodyComponent>();
        if (body == nullptr || !body->IsEnabled()) { error = "対象の有効なRigidbodyが必要です。"; return false; }
        result = MakeVector(body->GetVelocity()); return true;
    }

    case VisualScriptNodeType::CapsuleCast: {
        Value center, direction, distance, radius, height;
        if (!ReadInput(graph, node, 0, MakeVector(owner.GetTransform().GetWorldPosition()), owner,
                       inputManager, deltaTime, budget, depth, center, error) ||
            !ReadInput(graph, node, 1, MakeVector(node.vectorValueB), owner, inputManager,
                       deltaTime, budget, depth, direction, error) ||
            !ReadInput(graph, node, 2, MakeFloat(node.floatValue), owner, inputManager, deltaTime,
                       budget, depth, distance, error) ||
            !ReadInput(graph, node, 3, MakeFloat(node.floatValueB), owner, inputManager, deltaTime,
                       budget, depth, radius, error) ||
            !ReadInput(graph, node, 4, MakeFloat(node.vectorValue.x), owner, inputManager,
                       deltaTime, budget, depth, height, error))
            return false;
        if (!std::isfinite(distance.number) || distance.number < 0 ||
            !std::isfinite(radius.number) || radius.number <= 0 || !std::isfinite(height.number) ||
            height.number < 2 * radius.number || !std::isfinite(direction.vector.x) ||
            !std::isfinite(direction.vector.y) || !std::isfinite(direction.vector.z) ||
            direction.vector.Length() < 1e-8f) {
            error = "CapsuleCastの方向・距離・半径・全高が不正です。";
            return false;
        }
        auto unit = direction.vector;
        unit.Normalize();
        const float half = height.number * .5f - radius.number;
        ColliderComponent::WorldCapsule capsule{center.vector - Vector3{0, half, 0},
                                                center.vector + Vector3{0, half, 0}, radius.number};
        if (!CapsuleGeometry::Valid(capsule)) {
            error = "CapsuleCastの中心座標が不正です。";
            return false;
        }
        Scene::CapsuleHit hit;
        const bool found = owner.GetScene() && owner.GetScene()->CapsuleCast(
                                                   capsule, unit * distance.number, hit, 0,
                                                   node.layerMask, node.boolValue, owner.GetId());
        switch (outputPinIndex) {
        case 0:
            result = MakeBoolean(found);
            break;
        case 1:
            result = MakeGameObject(hit.object);
            break;
        case 2:
            result = MakeVector(hit.point);
            break;
        case 3:
            result = MakeVector(hit.normal);
            break;
        case 4:
            result = MakeFloat(hit.distance);
            break;
        default:
            result = MakeBoolean(hit.startedOverlapping);
            break;
        }
        return true;
    }
    case VisualScriptNodeType::Raycast: {
        Value origin, direction, distance;
        if (!ReadInput(graph,node,0,MakeVector(owner.GetTransform().GetWorldPosition()),owner,inputManager,deltaTime,budget,depth,origin,error) ||
            !ReadInput(graph,node,1,MakeVector(node.vectorValueB),owner,inputManager,deltaTime,budget,depth,direction,error) ||
            !ReadInput(graph,node,2,MakeFloat(node.floatValue),owner,inputManager,deltaTime,budget,depth,distance,error)) { return false; }
        if (!std::isfinite(distance.number) || distance.number < 0 || !std::isfinite(direction.vector.x) || !std::isfinite(direction.vector.y) || !std::isfinite(direction.vector.z) ||
            !std::isfinite(origin.vector.x) || !std::isfinite(origin.vector.y) || !std::isfinite(origin.vector.z) ||
            (direction.vector.x == 0 && direction.vector.y == 0 && direction.vector.z == 0)) { error = "Raycastの始点・方向・距離が不正です。"; return false; }
        Scene::RaycastHit hit;
        const bool found = owner.GetScene() != nullptr && owner.GetScene()->Raycast(origin.vector,direction.vector,distance.number,hit,node.layerMask,node.boolValue,owner.GetId());
        switch (outputPinIndex) {
        case 0: result = MakeBoolean(found); break;
        case 1: result = MakeGameObject(hit.object); break;
        case 2: result = MakeVector(hit.point); break;
        case 3: result = MakeVector(hit.normal); break;
        case 4: result = MakeFloat(hit.distance); break;
        default: error = "Raycast出力ピンが不正です。"; return false;
        }
        return true;
    }
    case VisualScriptNodeType::EventCharacterJumped:
    case VisualScriptNodeType::EventCharacterLanded:
    case VisualScriptNodeType::EventCharacterMoveStarted:
    case VisualScriptNodeType::EventCharacterMoveStopped:
    case VisualScriptNodeType::EventCharacterDashStarted:
    case VisualScriptNodeType::EventCharacterDashEnded:
    case VisualScriptNodeType::EventCharacterLeftGround:
    case VisualScriptNodeType::EventCharacterHitWall:
    case VisualScriptNodeType::EventCharacterCrushed:
    case VisualScriptNodeType::EventTyped:return EvaluateTyped(node,outputPinIndex,owner,result,error);
    case VisualScriptNodeType::EventCustom:
        if (outputPinIndex == 1) { result = MakeFloat(eventValue_); return true; }
        if (outputPinIndex == 2) { result = MakeGameObject(eventGameObject_); return true; }
        error = "イベントの実行ピンは値として使えません。"; return false;
    case VisualScriptNodeType::SubtractFloat:
    case VisualScriptNodeType::DivideFloat:
    case VisualScriptNodeType::ClampFloat:
    case VisualScriptNodeType::RandomFloat:
    case VisualScriptNodeType::RandomInteger: {
        Value a, b, upper;
        if (!ReadInput(graph, node, 0, MakeFloat(node.floatValue), owner, inputManager, deltaTime, budget, depth, a, error) ||
            !ReadInput(graph, node, 1, MakeFloat(node.floatValueB), owner, inputManager, deltaTime, budget, depth, b, error)) { return false; }
        if (!std::isfinite(a.number) || !std::isfinite(b.number)) { error = "演算の入力が有限値ではありません。"; return false; }
        float value = 0.0f;
        if (node.type == VisualScriptNodeType::SubtractFloat) { value = a.number - b.number; }
        else if (node.type == VisualScriptNodeType::DivideFloat) {
            if (b.number == 0.0f) { error = "0で除算できません。"; return false; }
            value = a.number / b.number;
        } else if (node.type == VisualScriptNodeType::ClampFloat) {
            if (!ReadInput(graph, node, 2, MakeFloat(node.vectorValue.x), owner, inputManager, deltaTime, budget, depth, upper, error)) { return false; }
            if (!std::isfinite(upper.number) || b.number > upper.number) { error = "Clampの最小・最大が不正です。"; return false; }
            value = std::clamp(a.number, b.number, upper.number);
        } else {
            if (a.number > b.number) { error = "乱数の最小値が最大値を超えています。"; return false; }
            if (node.type == VisualScriptNodeType::RandomInteger) {
                const double low = std::ceil(static_cast<double>(a.number));
                const double high = std::floor(static_cast<double>(b.number));
                // Bound to the exact integer range of the Float pin type.
                if (low > high || low < -16777216.0 || high > 16777216.0) { error = "整数乱数の範囲が不正です (±16777216以内)。"; return false; }
                value = static_cast<float>(std::uniform_int_distribution<int>(static_cast<int>(low), static_cast<int>(high))(random_));
            } else {
                const double unit = std::generate_canonical<double, 53>(random_);
                value = static_cast<float>((1.0 - unit) * a.number + unit * b.number);
            }
        }
        if (!std::isfinite(value)) { error = "演算結果が有限値ではありません。"; return false; }
        result = MakeFloat(value); return true;
    }
    case VisualScriptNodeType::AddVector3:
    case VisualScriptNodeType::SubtractVector3:
    case VisualScriptNodeType::ScaleVector3:
    case VisualScriptNodeType::VectorDistance:
    case VisualScriptNodeType::NormalizeVector3: {
        Value a, b;
        if (!ReadInput(graph, node, 0, MakeVector(node.vectorValue), owner, inputManager, deltaTime, budget, depth, a, error)) { return false; }
        const bool normalize = node.type == VisualScriptNodeType::NormalizeVector3;
        const bool scale = node.type == VisualScriptNodeType::ScaleVector3;
        if (!normalize && !ReadInput(graph, node, 1, scale ? MakeFloat(node.floatValue) : MakeVector({}), owner, inputManager, deltaTime, budget, depth, b, error)) { return false; }
        const auto finite = [](const Vector3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
        if (!finite(a.vector) || (!scale && !normalize && !finite(b.vector)) || (scale && !std::isfinite(b.number))) { error = "ベクトル演算の入力が不正です。"; return false; }
        if (node.type == VisualScriptNodeType::VectorDistance) {
            const double x = static_cast<double>(a.vector.x) - b.vector.x;
            const double y = static_cast<double>(a.vector.y) - b.vector.y;
            const double z = static_cast<double>(a.vector.z) - b.vector.z;
            const float distance = static_cast<float>(std::sqrt(x*x + y*y + z*z));
            if (!std::isfinite(distance)) { error = "距離が大きすぎます。"; return false; }
            result = MakeFloat(distance); return true;
        }
        Vector3 value{};
        if (normalize) {
            const double length = std::sqrt(static_cast<double>(a.vector.x)*a.vector.x + static_cast<double>(a.vector.y)*a.vector.y + static_cast<double>(a.vector.z)*a.vector.z);
            if (length > 0.0) { value = { static_cast<float>(a.vector.x / length), static_cast<float>(a.vector.y / length), static_cast<float>(a.vector.z / length) }; }
        } else if (scale) { value = a.vector * b.number; }
        else if (node.type == VisualScriptNodeType::AddVector3) { value = a.vector + b.vector; }
        else { value = a.vector - b.vector; }
        if (!finite(value)) { error = "ベクトル演算の結果が不正です。"; return false; }
        result = MakeVector(value); return true;
    }
    case VisualScriptNodeType::EventCollisionEnter:
    case VisualScriptNodeType::EventCollisionStay:
    case VisualScriptNodeType::EventCollisionExit:
        if (outputPinIndex != 1) {
            error = "衝突イベントの実行ピンは値として使用できません。";
            return false;
        }
        result = MakeGameObject(eventGameObject_);
        return true;
    case VisualScriptNodeType::KeyPressed:
        if (inputManager == nullptr) {
            error = "InputManagerが設定されていません。";
            return false;
        }
        result = MakeBoolean(inputManager->IsKeyPressed(node.key));
        return true;
    case VisualScriptNodeType::KeyTriggered:
        if (inputManager == nullptr) {
            error = "InputManagerが設定されていません。";
            return false;
        }
        result = MakeBoolean(inputManager->IsKeyTriggered(node.key));
        return true;
    case VisualScriptNodeType::BooleanAnd: {
        Value left;
        Value right;
        if (!ReadInput(
                graph, node, 0, MakeBoolean(node.boolValue), owner,
                inputManager, deltaTime, budget, depth, left, error) ||
            !ReadInput(
                graph, node, 1, MakeBoolean(node.boolValue), owner,
                inputManager, deltaTime, budget, depth, right, error)) {
            return false;
        }
        result = MakeBoolean(left.boolean && right.boolean);
        return true;
    }
    case VisualScriptNodeType::GetCharacterFloat:
    case VisualScriptNodeType::GetCharacterBoolean:
    case VisualScriptNodeType::GetPlayerCameraFloat:
    case VisualScriptNodeType::GetPlayerCameraBoolean: {
        const bool camera = node.type == VisualScriptNodeType::GetPlayerCameraFloat ||
                            node.type == VisualScriptNodeType::GetPlayerCameraBoolean;
        const bool boolean = node.type == VisualScriptNodeType::GetCharacterBoolean ||
                             node.type == VisualScriptNodeType::GetPlayerCameraBoolean;
        Value target;
        if (!ReadInput(graph, node, 0, MakeGameObject(&owner), owner, inputManager, deltaTime,
                       budget, depth, target, error))
            return false;
        auto* motor = target.gameObject ? target.gameObject->GetComponent<CharacterMotorComponent>()
                                        : nullptr;
        auto* rig =
            target.gameObject ? target.gameObject->GetComponent<PlayerCameraRig>() : nullptr;
        if (camera ? (!rig || !rig->IsEnabled()) : (!motor || !motor->IsEnabled())) {
            error = "対象の有効な移動／カメラコンポーネントが必要です。";
            return false;
        }
        if(!camera&&boolean&&node.stringValue=="controlsEnabled"){result=MakeBoolean(motor->ControlsAllowed());return true;}
        VisualScriptJson::JsonValue json;
        if (!VisualScriptJson::JsonParser(camera ? rig->settings.ToJson()
                                                 : motor->settings.ToJson())
                 .Parse(json, error))
            return false;
        const auto* field = json.Find(node.stringValue);
        if (node.stringValue == "version" || !field ||
            field->type != (boolean ? VisualScriptJson::JsonValue::Type::Boolean
                                    : VisualScriptJson::JsonValue::Type::Number)) {
            error = "設定項目の名前または型が不正です: " + node.stringValue;
            return false;
        }
        result =
            boolean ? MakeBoolean(field->boolean) : MakeFloat(static_cast<float>(field->number));
        return true;
    }
    case VisualScriptNodeType::GetSoundState: {
        if (node.stringValue.empty()) {
            error = "音声ファイル（WAV／OGG）を指定してください。";
            return false;
        }
        auto* manager = owner.GetScene() ? owner.GetScene()->GetAudioManager() : nullptr;
        if (!manager) {
            error = "AudioManagerが未設定です。";
            return false;
        }
        const auto at = audioInstances_.find(node.stringValue);
        const int handle =
            manager == audioManager_ && !audioLifetime_.expired() && at != audioInstances_.end()
                ? at->second
                : -1;
        const bool playing = manager->IsPlaying(handle), paused = manager->IsPaused(handle);
        if (outputPinIndex == 3)
            result = MakeFloat(handle >= 0 ? manager->GetVolume(handle) : node.floatValue);
        else
            result = MakeBoolean(outputPinIndex == 0   ? playing
                                 : outputPinIndex == 1 ? paused
                                                       : !playing && !paused);
        return true;
    }
    case VisualScriptNodeType::IsState:
    case VisualScriptNodeType::GetStateTime: {
        Value target;
        if (!ReadInput(graph, node, 0, MakeGameObject(&owner), owner, inputManager, deltaTime,
                       budget, depth, target, error))
            return false;
        auto* script =
            target.gameObject ? target.gameObject->GetComponent<VisualScriptComponent>() : nullptr;
        if (!script || !script->IsEnabled()) {
            error = "対象の有効なVisual Scriptが必要です。";
            return false;
        }
        result = node.type == VisualScriptNodeType::IsState
                     ? MakeBoolean(script->IsCurrentState(node.stringValue))
                     : MakeFloat(script->GetStateTime());
        return true;
    }
    case VisualScriptNodeType::FloatValue:
        result = MakeFloat(node.floatValue);
        return true;
    case VisualScriptNodeType::Vector3Value:
        result = MakeVector(node.vectorValue);
        return true;
    case VisualScriptNodeType::DeltaTime:
        result = MakeFloat(deltaTime);
        return true;
    case VisualScriptNodeType::AddFloat:
    case VisualScriptNodeType::MultiplyFloat: {
        Value left;
        Value right;
        if (!ReadInput(
                graph, node, 0, MakeFloat(node.floatValue), owner,
                inputManager, deltaTime, budget, depth, left, error) ||
            !ReadInput(
                graph, node, 1, MakeFloat(node.floatValueB), owner,
                inputManager, deltaTime, budget, depth, right, error)) {
            return false;
        }
        result = MakeFloat(
            node.type == VisualScriptNodeType::AddFloat
            ? left.number + right.number
            : left.number * right.number);
        return true;
    }
    case VisualScriptNodeType::EqualFloat:
    case VisualScriptNodeType::LessFloat:
    case VisualScriptNodeType::GreaterFloat: {
        Value left;
        Value right;
        if (!ReadInput(
                graph, node, 0, MakeFloat(node.floatValue), owner,
                inputManager, deltaTime, budget, depth, left, error) ||
            !ReadInput(
                graph, node, 1, MakeFloat(node.floatValueB), owner,
                inputManager, deltaTime, budget, depth, right, error)) {
            return false;
        }
        bool comparison = false;
        if (node.type == VisualScriptNodeType::EqualFloat) {
            comparison = std::abs(left.number - right.number) <= 0.00001f;
        } else if (node.type == VisualScriptNodeType::LessFloat) {
            comparison = left.number < right.number;
        } else {
            comparison = left.number > right.number;
        }
        if(recordingCondition_&&conditionOperands_.size()<8)conditionOperands_.push_back({activeGraphId_,node.id,left.number,right.number,comparison});
        result = MakeBoolean(comparison);
        return true;
    }
    case VisualScriptNodeType::MakeVector3: {
        Value x;
        Value y;
        Value z;
        if (!ReadInput(
                graph, node, 0, MakeFloat(node.vectorValue.x), owner,
                inputManager, deltaTime, budget, depth, x, error) ||
            !ReadInput(
                graph, node, 1, MakeFloat(node.vectorValue.y), owner,
                inputManager, deltaTime, budget, depth, y, error) ||
            !ReadInput(
                graph, node, 2, MakeFloat(node.vectorValue.z), owner,
                inputManager, deltaTime, budget, depth, z, error)) {
            return false;
        }
        result = MakeVector({ x.number, y.number, z.number });
        return true;
    }
    case VisualScriptNodeType::IsGrounded: {
        const RigidbodyComponent* rigidbody =
            owner.GetComponent<RigidbodyComponent>();
        result = MakeBoolean(rigidbody != nullptr && rigidbody->IsGrounded());
        return true;
    }
    case VisualScriptNodeType::GetBooleanVariable:
    case VisualScriptNodeType::GetFloatVariable:
    case VisualScriptNodeType::GetVector3Variable:
    case VisualScriptNodeType::GetGameObjectVariable: {
        auto& storage=VariableStorage(node);
        const auto iterator = storage.find(node.stringValue);
        if (iterator == storage.end()) {
            error = "取得する変数が見つかりません: " + node.stringValue;
            return false;
        }
        const VisualScriptValueType expectedType =
            node.type == VisualScriptNodeType::GetBooleanVariable
            ? VisualScriptValueType::Boolean
            : node.type == VisualScriptNodeType::GetFloatVariable
            ? VisualScriptValueType::Float
            : node.type == VisualScriptNodeType::GetGameObjectVariable ? VisualScriptValueType::GameObject : VisualScriptValueType::Vector3;
        if (iterator->second.type != expectedType) {
            error = "変数と取得ノードの型が一致しません: " + node.stringValue;
            return false;
        }
        result = iterator->second;
        if (result.type == VisualScriptValueType::GameObject) {
            result.gameObject = owner.GetScene() != nullptr ? owner.GetScene()->FindGameObject(result.objectId) : nullptr;
        }
        return true;
    }
    case VisualScriptNodeType::Self: result = MakeGameObject(&owner); return true;
    case VisualScriptNodeType::CollisionOther: result = MakeGameObject(eventGameObject_); return true;
    case VisualScriptNodeType::SpawnExplosion:
    case VisualScriptNodeType::FireExplosiveBullet: {
        const auto it = spawnedObjects_.find(node.id);
        if (outputPinIndex != 1 || it == spawnedObjects_.end()) { error = "爆発・弾のノードを先に実行してください。"; return false; }
        result = MakeGameObject(owner.GetScene()->FindGameObject(it->second));
        return true;
    }
    case VisualScriptNodeType::SpawnPrefab: {
        const auto it = spawnedObjects_.find(node.id);
        if (outputPinIndex != 1 || it == spawnedObjects_.end()) { error = "Prefab生成ノードを先に実行してください。"; return false; }
        result = MakeGameObject(owner.GetScene()->FindGameObject(it->second));
        return true;
    }
    case VisualScriptNodeType::GetPosition:
    case VisualScriptNodeType::GetRotation:
    case VisualScriptNodeType::GetScale:
    {
        Value target;
        if (!ReadInput(graph, node, 0, MakeGameObject(&owner), owner, inputManager, deltaTime, budget, depth, target, error)) { return false; }
        if (target.gameObject == nullptr) { error = "Transform取得の対象が存在しません。"; return false; }
        const auto& t = target.gameObject->GetTransform();
        result = MakeVector(node.type == VisualScriptNodeType::GetPosition ? t.GetLocalPosition() :
            node.type == VisualScriptNodeType::GetRotation ? t.GetLocalRotation() : t.GetLocalScale());
        return true;
    }
    case VisualScriptNodeType::FindGameObject:
        result = MakeGameObject(
            owner.GetScene() != nullptr
            ? owner.GetScene()->FindGameObject(node.stringValue)
            : nullptr);
        return true;
    default:
        error = "実行ノードの出力は値として使用できません。";
        return false;
    }
}

void VisualScriptRuntime::BeforeDebugNode(GameObject& owner, int nodeId) {
    if(previewMode_)return;
    bool point=HasBreakpoint(nodeId,activeGraphId_);
    if(behaviorInstanceId_)if(auto* script=owner.GetComponent<VisualScriptComponent>())point=script->HasBreakpoint(nodeId,activeGraphId_);
    const int depth=behaviorDepth_+static_cast<int>(functionStack_.size());
    if(!functionStack_.empty())if(const auto* scene=owner.GetScene())if(const auto session=scene->GetGameSession())
        if(session->ShouldStopBeforeNode(point,depth))lastFunctionValues_[activeGraphId_]=SnapshotFunction(*functionStack_.back());
    if(behaviorDebugSync_)if(const auto* scene=owner.GetScene())if(const auto session=scene->GetGameSession())
        if(session->ShouldStopBeforeNode(point,depth))behaviorDebugSync_();
    if(auto* scene=owner.GetScene())scene->DebugNodeBoundary(owner,nodeId,point,activeGraphId_,depth);
}

const std::set<int>& VisualScriptRuntime::GetBreakpoints(const std::string& graphId) const {
    if(graphId.empty()||graphId=="main")return breakpoints_;
    static const std::set<int> empty;
    const auto found=functionBreakpoints_.find(graphId);return found==functionBreakpoints_.end()?empty:found->second;
}
void VisualScriptRuntime::SetBreakpoint(int id,bool enabled,const std::string& graphId) {
    if(graphId.empty()||graphId=="main"){SetBreakpoint(id,enabled);return;}
    if(id<=0)return;
    if(enabled){if(functionBreakpoints_.size()<128&&functionBreakpoints_[graphId].size()<1024)functionBreakpoints_[graphId].insert(id);}
    else{auto found=functionBreakpoints_.find(graphId);if(found!=functionBreakpoints_.end()){found->second.erase(id);if(found->second.empty())functionBreakpoints_.erase(found);}}
}
std::string VisualScriptRuntime::NodeStateKey(int id) const {
    return (functionStack_.empty()?std::string("main"):functionStack_.back()->path)+"/"+std::to_string(id);
}
std::unordered_map<std::string,VisualScriptRuntime::Value>& VisualScriptRuntime::VariableStorage(const VisualScriptNode& node) {
    if(!functionStack_.empty()&&!node.graphVariable)return functionStack_.back()->locals;
    return variables_;
}
std::unordered_map<int,VisualScriptRuntime::FunctionResult>& VisualScriptRuntime::CompletedCalls() {
    return functionStack_.empty()?completedCalls_:functionStack_.back()->completedCalls;
}
VisualScriptRuntime::FunctionValues VisualScriptRuntime::SnapshotFunction(const FunctionFrame& frame) const {
    FunctionValues values;values.graphId=frame.graphId;values.name=frame.name;values.callPath=frame.path;values.callId=frame.callId;values.callNodeId=frame.callNodeId;
    const auto parameter=[](const Value& v){VisualScriptParameterValue p;p.type=v.type;p.boolean=v.boolean;p.number=v.number;p.vector=v.vector;p.objectId=v.objectId;return p;};
    if(document_)if(const auto* function=document_->FindFunction(frame.graphId)) {
        for(size_t i=0;i<frame.arguments.size()&&i<function->inputs.size();++i)values.arguments[function->inputs[i].name]=parameter(frame.arguments[i]);
        for(size_t i=0;i<frame.results.size()&&i<function->outputs.size();++i)values.results[function->outputs[i].name]=parameter(frame.results[i]);
    }
    for(const auto& [name,value]:frame.locals)values.locals[name]=parameter(value);
    return values;
}
std::vector<VisualScriptRuntime::FunctionValues> VisualScriptRuntime::GetFunctionStack() const {
    std::vector<FunctionValues> stack;for(const auto& frame:functionStack_)stack.push_back(SnapshotFunction(*frame));
    if(behaviors_)behaviors_->Visit([&](const BehaviorDefinition& definition,int node,uint64_t id,const VisualScriptRuntime& runtime){
        FunctionValues frame;frame.graphId=definition.id;frame.name=definition.name;frame.callId=id;frame.callNodeId=node;frame.callPath=definition.name+" / #"+std::to_string(node);
        for(const auto& [name,value]:runtime.variables_){VisualScriptParameterValue v;v.type=value.type;v.boolean=value.boolean;v.number=value.number;v.vector=value.vector;v.objectId=value.objectId;frame.locals[name]=v;}
        stack.push_back(std::move(frame));const auto nested=runtime.GetFunctionStack();stack.insert(stack.end(),nested.begin(),nested.end());
    });return stack;
}
bool VisualScriptRuntime::ReturnFromFunction(const VisualScriptGraph& graph,const VisualScriptNode& node,
    GameObject& owner,InputManager* input,float delta,int& budget,std::string& error) {
    if(functionStack_.empty()||functionStack_.back()->graphId!=graph.GetGraphId()){error="関数の呼び出し状態がありません。";return false;}
    auto frame=functionStack_.back();std::vector<Value> outputs;
    for(int i=0;i<static_cast<int>(node.functionOutputs.size());++i) {
        const auto& port=node.functionOutputs[i];Value fallback;fallback.type=port.type;fallback.boolean=port.boolValue;fallback.number=port.floatValue;fallback.vector=port.vectorValue;
        Value value;if(!ReadInput(graph,node,i+(node.functionPure?0:1),fallback,owner,input,delta,budget,0,value,error))return false;
        if(value.type!=port.type){error="関数の戻り値の型が一致しません。";return false;}
        outputs.push_back(value);
    }
    frame->results=std::move(outputs);frame->returned=true;
    if(traceEnabled_)lastFunctionValues_[frame->graphId]=SnapshotFunction(*frame);return true;
}
bool VisualScriptRuntime::InvokeFunction(const VisualScriptGraph& caller,
                                         const VisualScriptNode& node, GameObject& owner,
                                         InputManager* input, float delta, int& budget,
                                         std::vector<Value>& results, std::string& error) {
    lastFunctionSuspended_ = false;
    const auto* function=document_?document_->FindFunction(node.functionId):nullptr;
    if(!function){error="呼び出す関数が見つかりません: "+node.functionId;return false;}
    if(functionStack_.size()>=32){error="関数の呼び出し上限（32段）を超えました。";return false;}
    for(const auto& frame:functionStack_)if(frame->graphId==function->id){error="関数の再帰呼び出しは使用できません。";return false;}
    if (function->pure != node.functionPure ||
        function->inputs.size() != node.functionInputs.size() ||
        function->outputs.size() != node.functionOutputs.size()) {
        error = "関数の入出力定義が変更されています。";
        return false;
    }
    auto frame = std::make_shared<FunctionFrame>();
    frame->graphId = function->id;
    frame->name = function->name;
    frame->callId = nextFunctionCallId_++;
    frame->callNodeId = node.id;
    frame->callerGraphId = caller.GetGraphId();
    frame->callerSpawned = spawnedObjects_;
    frame->path = (functionStack_.empty() ? std::string("main") : functionStack_.back()->path) +
                  "/" + caller.GetGraphId() + ":" + std::to_string(node.id) + ":" + function->id;
    for (int i = 0; i < static_cast<int>(function->inputs.size()); ++i) {
        const auto& port =
            node.functionDefaultsOverridden ? node.functionInputs[i] : function->inputs[i];
        Value fallback;
        fallback.type = port.type;
        fallback.boolean = port.boolValue;
        fallback.number = port.floatValue;
        fallback.vector = port.vectorValue;
        Value value;if(!ReadInput(caller,node,i+(function->pure?0:1),fallback,owner,input,delta,budget,0,value,error))return false;
        if(value.type!=port.type){error="関数の引数の型が一致しません。";return false;}frame->arguments.push_back(value);
    }
    for(const auto& variable:function->graph.GetVariables()) {
        Value value;value.type=variable.type;value.boolean=variable.boolValue;value.number=variable.floatValue;value.vector=variable.vectorValue;frame->locals[variable.name]=value;
    }
    // A scope survives fiber suspension and unwinds on cancellation/exceptions.
    struct CallScope {
        VisualScriptRuntime& runtime;std::unordered_map<int,uint64_t> spawned;std::string previous;
        CallScope(VisualScriptRuntime& r,const std::shared_ptr<FunctionFrame>& f):runtime(r),spawned(std::move(r.spawnedObjects_)),previous(r.activeGraphId_){r.functionStack_.push_back(f);r.activeGraphId_=f->graphId;r.spawnedObjects_.clear();}
        ~CallScope(){runtime.spawnedObjects_=std::move(spawned);runtime.activeGraphId_=previous;runtime.functionStack_.pop_back();}
    } scope(*this,frame);
    if (traceEnabled_)
        lastFunctionValues_[frame->graphId] = SnapshotFunction(*frame);
    const auto& body = function->graph;
    const VisualScriptNode* entry = nullptr;
    const VisualScriptNode* result = nullptr;
    for (const auto& n : body.GetNodes()) {
        const auto kind = std::string(VisualScriptGraph::GetNodeTypeName(n.type));
        bool forbidden =
            PostNodes::IsLatent(n.type) || MaterialNodes::IsTween(n.type) || n.type == VisualScriptNodeType::RunBehavior ||
            kind.starts_with("Event") ||
            (n.type == VisualScriptNodeType::Delay && (!function->subgraph || function->pure)) ||
            n.type == VisualScriptNodeType::StartTimer || n.type == VisualScriptNodeType::StopTimer;
        if(function->pure){for(const auto& p:VisualScriptGraph::GetInputPins(n))forbidden=forbidden||p.type==VisualScriptValueType::Execution;for(const auto& p:VisualScriptGraph::GetOutputPins(n))forbidden=forbidden||p.type==VisualScriptValueType::Execution;forbidden=forbidden||n.type==VisualScriptNodeType::RandomFloat||n.type==VisualScriptNodeType::RandomInteger;}
        if(forbidden){error="同期関数に使用できないノードがあります: "+n.name;CaptureRuntimeError(owner,&n,error);return false;}
        if(n.type==VisualScriptNodeType::FunctionEntry)entry=&n;if(n.type==VisualScriptNodeType::FunctionReturn)result=&n;
    }
    if(!entry||!result){error="関数の入口・戻るノードがありません。";CaptureRuntimeError(owner,nullptr,error);return false;}
    if(--budget<0){error="1イベントの実行上限（1000ノード）を超えました。";CaptureRuntimeError(owner,entry,error);return false;}
    BeforeDebugNode(owner,entry->id);RecordNodeTrace(owner,*entry,-1);
    bool success=false;
    if(function->pure) {
        if(--budget<0){error="1イベントの実行上限（1000ノード）を超えました。";CaptureRuntimeError(owner,result,error);return false;}
        BeforeDebugNode(owner,result->id);RecordNodeTrace(owner,*result,-1);
        success = ReturnFromFunction(body, *result, owner, input, delta, budget, error);
    } else
        success = ExecuteOutput(body, entry->id, 0, owner, input, delta, budget, error);
    if (success && frame->suspended) {
        lastFunctionSuspended_ = true;
        return true;
    }
    if(success&&!frame->returned) {error="関数が「戻る」へ到達しませんでした: "+function->name;success=false;}
    if(!success){CaptureRuntimeError(owner,result,error);return false;}
    results=frame->results;if(traceEnabled_)lastFunctionValues_[frame->graphId]=SnapshotFunction(*frame);return true;
}
