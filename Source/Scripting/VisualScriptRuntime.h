#pragma once

#include "VisualScriptGraph.h"
#include "VisualScriptParameters.h"
#include "CoauthorData.h"
#include "BehaviorRunner.h"
#include <functional>

#include <string>
#include <map>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <random>
#include <memory>
#include <deque>
#include <cstddef>
#include <tuple>
#include <set>

class GameObject;
class InputManager;
class AudioManager;

// Owns execution state and diagnostics. Recording and variable snapshots do
// not depend on the editor, and reading diagnostics never evaluates a node.
class VisualScriptRuntime {
public:
    static constexpr int kMaximumNodesPerEvent = 1000;
    VisualScriptRuntime();
    const std::set<int>& GetBreakpoints() const { return breakpoints_; }
    bool HasBreakpoint(int id) const { return breakpoints_.contains(id); }
    void SetBreakpoint(int id, bool enabled) { if (id > 0) { if (enabled) { if (breakpoints_.size() < 1024) { breakpoints_.insert(id); } } else { breakpoints_.erase(id); } } }


    const std::set<int>& GetBreakpoints(const std::string& graphId) const;
    bool HasBreakpoint(int id, const std::string& graphId) const { return GetBreakpoints(graphId).contains(id); }
    void SetBreakpoint(int id, bool enabled, const std::string& graphId);
    const std::map<std::string,std::set<int>>& GetFunctionBreakpoints() const { return functionBreakpoints_; }
    void SetFunctionBreakpoints(const std::map<std::string,std::set<int>>& values) { functionBreakpoints_=values; }
    struct ConditionOperand {std::string graph;int node=0;float left=0,right=0;bool result=false;};
    struct ConditionValue{std::string graph;int node=0,pin=0;VisualScriptParameterValue value;};
    struct Explanation {std::string graph,label,event,state="未評価",detail;int node=0,link=0;uint64_t call=0,owner=0,frame=0,invocation=0,order=0;bool result=false;float left=0,right=0;double timestamp=0;std::vector<ConditionOperand> operands;std::vector<ConditionValue> values;};
    using Explanations=std::map<std::tuple<std::string,int,uint64_t>,Explanation>;
    size_t PendingWaits()const;
    const Explanations& GetExplanations()const{return explanations_;}
    bool ExecuteTypedEvent(const VisualScriptGraph&,GameObject&,InputManager*,const std::string&,const Coauthor::Values&,GameObject*,std::string&,int chainDepth=1);
    struct FunctionValues {
        std::string graphId, name, callPath;
        uint64_t callId=0;
        int callNodeId=0;
        std::map<std::string,VisualScriptParameterValue> arguments, locals, results;
    };
    std::vector<FunctionValues> GetFunctionStack() const;
    const std::map<std::string,FunctionValues>& GetLastFunctionValues() const { return lastFunctionValues_; }

    enum class TraceKind { Event, Node, Link, TimerResume };
    struct TraceEntry {
        std::string graphId = "main", callPath;
        uint64_t callId = 0;
        int callDepth = 0;
        TraceKind kind = TraceKind::Event;
        uint64_t sequence = 0;
        uint64_t invocationId = 0;
        uint64_t originInvocationId = 0;
        uint64_t ownerId = 0;
        uint64_t otherObjectId = 0;
        double timestamp = 0.0;
        VisualScriptNodeType nodeType = VisualScriptNodeType::EventUpdate;
        int nodeId = 0;
        int linkId = 0;
        int sourceNodeId = 0;
        int targetNodeId = 0;
        int sourcePinIndex = -1;
        int targetPinIndex = -1;
        bool valueEvaluation = false;
        std::string eventName;
    };
    static constexpr size_t kMaximumTraceEntries = 1024;
    void SetTraceEnabled(bool enabled) { traceEnabled_ = enabled; }
    bool IsTraceEnabled() const { return traceEnabled_; }
    void ClearExecutionTrace();
    const std::deque<TraceEntry>& GetExecutionTrace() const { return executionTrace_; }
    uint64_t GetDroppedTraceEntries() const { return droppedTraceEntries_; }
    static double GetTraceTimeSeconds();
    enum class PinDirection { Input, Output };
    struct DebugValue {
        VisualScriptValueType type = VisualScriptValueType::Float;
        bool boolean = false;
        float number = 0.0f;
        Vector3 vector{};
        uint64_t objectId = 0;
        std::string objectName;
    };
    struct PinAddress {
        int nodeId = 0;
        int pinIndex = 0;
        PinDirection direction = PinDirection::Input;
        std::string graphId = "main";
        uint64_t callId = 0;
        bool operator<(const PinAddress& other) const {
            return std::tie(graphId,nodeId,direction,pinIndex,callId) < std::tie(other.graphId,other.nodeId,other.direction,other.pinIndex,other.callId);
        }
    };
    struct PinSnapshot {
        DebugValue value;
        VisualScriptNodeType nodeType = VisualScriptNodeType::EventUpdate;
        uint64_t invocationId = 0;
        double timestamp = 0.0;
        bool hasValue = false;
        bool usedDefault = false;
        int linkId = 0;
        int sourceNodeId = 0;
        int sourcePinIndex = -1;
        std::string error;
    };
    using PinValues = std::map<PinAddress, PinSnapshot>;
    static constexpr size_t kMaximumPinSnapshots = 2048;
    const PinValues& GetPinValues() const { return pinValues_; }
    const PinSnapshot* FindPinSnapshot(int nodeId, PinDirection direction, int pinIndex, const std::string& graphId = "main", uint64_t callId = 0) const;
    std::map<std::string, DebugValue> GetRuntimeVariables(const GameObject* owner) const;
    void RestoreVariable(const std::string& name, const DebugValue& saved);

    enum class ErrorPhase { Event, DelayResume, TimerResume, TimerUpdate };
    struct RuntimeError {
        std::string graphId = "main";
        std::vector<std::string> callStack;
        uint64_t callId = 0;
        uint64_t sequence = 0;
        uint64_t ownerId = 0;
        std::string ownerName;
        uint64_t frame = 0;
        double timestamp = 0.0;
        int nodeId = 0;
        bool hasNode = false;
        VisualScriptNodeType nodeType = VisualScriptNodeType::EventUpdate;
        std::string nodeName;
        bool eventKnown = false;
        VisualScriptNodeType eventType = VisualScriptNodeType::EventUpdate;
        std::string eventName;
        ErrorPhase phase = ErrorPhase::Event;
        int resumeNodeId = 0;
        std::string timerName;
        std::string message;
    };
    static constexpr size_t kMaximumRuntimeErrors = 128;
    const RuntimeError* GetLastRuntimeError() const { return runtimeErrors_.empty() ? nullptr : &runtimeErrors_.back(); }
    const std::deque<RuntimeError>& GetRuntimeErrors() const { return runtimeErrors_; }
    void ClearRuntimeErrors() { runtimeErrors_.clear(); }
    static std::string FormatRuntimeError(const RuntimeError& error);
    void ReportRuntimeError(const GameObject& owner, const std::string& message,
        VisualScriptNodeType eventType, const std::string& eventName = {});

    ~VisualScriptRuntime();
    VisualScriptRuntime(const VisualScriptRuntime&) = delete;
    VisualScriptRuntime& operator=(const VisualScriptRuntime&) = delete;
    void ReleaseControlResources(GameObject*,InputManager*);
    void ReleaseControlPointer(InputManager*);
    void StopAudio();
    void PauseOwnedAudio(bool);
    bool StartStateMachine(const VisualScriptGraph& graph, GameObject& owner, InputManager* input,
                           std::string& error);
    bool UpdateStateMachine(const VisualScriptGraph& graph, GameObject& owner, InputManager* input,
                            float dt, std::string& error);
    bool FlushStateChanges(const VisualScriptGraph& graph, GameObject& owner, InputManager* input,
                           std::string& error);
    bool RequestState(const VisualScriptGraph& graph, const std::string& state, float priority,
                      std::string& error);
    void StopStateMachine();
    const std::string& GetCurrentStateId() const {
        return currentState_;
    }
    float GetStateTime() const {
        return stateTime_;
    }
    bool IsCurrentState(const VisualScriptGraph& graph, const std::string& state) const;
    static const VisualScriptNode* ResolveState(const VisualScriptGraph& graph,
                                                const std::string& id);
    static std::vector<std::string> ValidateStateMachine(const VisualScriptGraph& graph);
    struct AudioVoice {
        std::string path;
        int handle = -1;
        float volume = 0;
        bool playing = false, paused = false, loop = false;
    };
    std::vector<AudioVoice> GetAudioVoices() const;

    bool ExecuteEvent(
        const VisualScriptGraph& graph,
        VisualScriptNodeType eventType,
        GameObject& owner,
        InputManager* inputManager,
        float deltaTime,
        std::string& error,
        GameObject* eventGameObject = nullptr,
        const std::string& eventName = {}, float eventValue = 0.0f);
    bool Tick(const VisualScriptGraph& graph, GameObject& owner, InputManager* inputManager, float deltaTime, std::string& error);
    void CancelTimers() { timers_.clear(); }
    bool UpdateBehaviors(const VisualScriptGraph&,GameObject&,InputManager*,float,std::string&);
    void StopBehaviors(bool runCancel=false);
    void CleanupOwnedResources(float seconds = 0);
    const std::map<int,BehaviorStatus>& GetBehaviorStatus()const;
    void SetPreviewMode(bool enabled){previewMode_=enabled;}
    bool IsPreviewMode()const{return previewMode_;}
    bool IsSimulationPreview()const{return simulationPreview_;}
    void SetSimulationPreview(bool value){previewMode_=simulationPreview_=value;}
    void ResetVariables(const VisualScriptGraph& graph, const VisualScriptParameterMap& initialValues = {});

    void BindObjectReferences(const std::map<std::string, uint64_t>& refs);
    int GetLastExecutionCount() const { return lastExecutionCount_; }

    struct Value {
        VisualScriptValueType type = VisualScriptValueType::Float;
        bool boolean = false;
        float number = 0.0f;
        Vector3 vector{};
        GameObject* gameObject = nullptr;
        uint64_t objectId = 0;
    };

private:
    friend class BehaviorRunner;
    friend class VisualScriptComponent;
    bool simulationPreview_=false;
    std::unique_ptr<BehaviorRunner> behaviors_;
    uint64_t behaviorInstanceId_=0,resourceScopeId_=0;
    std::string postNamespace_;
    int behaviorDepth_=0;
    std::string behaviorGraphId_;
    std::function<void()> behaviorDebugSync_;
    float behaviorElapsed_=0;
    bool behaviorComplete_=false,previewMode_=false;
    struct OwnedEffect { class Scene* scene=nullptr; uint64_t request=0,camera=0; std::string asset,channel; float release=0; };
    std::vector<OwnedEffect> ownedEffects_;
    std::map<std::string,std::function<void()>> ownedCleanup_;
    bool ExecuteBehavior(const VisualScriptGraph&,const VisualScriptNode&,GameObject&,InputManager*,float,int&,std::string&);
    void ImportBehaviorDiagnostics(const VisualScriptRuntime&,int,uint64_t,const std::string&,uint64_t&,uint64_t&);
    void BeforeDebugNode(GameObject& owner, int nodeId);
    int evaluationStackDepth_=0;
    struct EvaluationScope {
        VisualScriptRuntime& runtime;
        explicit EvaluationScope(VisualScriptRuntime& value):runtime(value){++runtime.evaluationStackDepth_;}
        ~EvaluationScope(){--runtime.evaluationStackDepth_;}
    };
    struct GraphScope {
        VisualScriptRuntime& runtime; std::string previous;
        GraphScope(VisualScriptRuntime& r,const VisualScriptGraph& graph):runtime(r),previous(r.activeGraphId_){r.activeGraphId_=graph.GetGraphId();}
        ~GraphScope(){runtime.activeGraphId_=previous;}
    };
    std::map<std::string,std::set<int>> functionBreakpoints_;
    std::set<int> breakpoints_;
#ifdef _DEBUG
    friend struct VisualScriptRuntimeTestAccess;
#endif

    struct ErrorContext {
        bool eventKnown = false;
        VisualScriptNodeType eventType = VisualScriptNodeType::EventUpdate;
        std::string eventName;
        ErrorPhase phase = ErrorPhase::Event;
        int resumeNodeId = 0;
        std::string timerName;
    };
    class ErrorScope {
    public:
        ErrorScope(VisualScriptRuntime& runtime, ErrorContext context, bool resetCapture = true);
        ~ErrorScope();
    private:
        VisualScriptRuntime& runtime_;
        ErrorContext previousContext_;
        bool previousCaptured_;
        bool resetCapture_;
    };
    void CaptureRuntimeError(const GameObject& owner, const VisualScriptNode* node,
        const std::string& message, int fallbackNodeId = 0);

    static DebugValue MakeDebugValue(const Value& value, const GameObject* owner);
    void RecordPinValue(const GameObject& owner, const VisualScriptNode& node,
        PinDirection direction, int pinIndex, const Value* value, bool usedDefault,
        const std::string& error, const VisualScriptLink* link = nullptr);
    void AppendTrace(TraceEntry entry);
    void BeginTraceInvocation(TraceKind kind, const GameObject& owner,
        VisualScriptNodeType type, int nodeId, const std::string& name,
        uint64_t otherId, uint64_t originId = 0, int outputPin = -1);
    void RecordNodeTrace(const GameObject& owner, const VisualScriptNode& node, int pin, bool valueEvaluation = false);
    void RecordLinkTrace(const GameObject& owner, const VisualScriptLink& link);

    bool ExecuteOutput(
        const VisualScriptGraph& graph,
        int sourceNodeId,
        int sourcePinIndex,
        GameObject& owner,
        InputManager* inputManager,
        float deltaTime,
        int& budget,
        std::string& error);
    bool ExecuteNode(
        const VisualScriptGraph& graph,
        const VisualScriptNode& node,
        int inputPinIndex,
        GameObject& owner,
        InputManager* inputManager,
        float deltaTime,
        int& budget,
        std::string& error);
    bool ExecuteControl(const VisualScriptGraph&,const VisualScriptNode&,GameObject&,InputManager*,float,int&,std::string&);
    bool EvaluateControl(const VisualScriptGraph&,const VisualScriptNode&,int,GameObject&,InputManager*,float,int&,int,Value&,std::string&);
    bool ownsControlCamera_ = false;
    bool ExecuteNodeImpl(
        const VisualScriptGraph& graph,
        const VisualScriptNode& node,
        int inputPinIndex,
        GameObject& owner,
        InputManager* inputManager,
        float deltaTime,
        int& budget,
        std::string& error);
    bool ReadInput(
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
        std::string& error);
    bool EvaluateOutput(
        const VisualScriptGraph& graph,
        const VisualScriptNode& node,
        int outputPinIndex,
        GameObject& owner,
        InputManager* inputManager,
        float deltaTime,
        int& budget,
        int depth,
        Value& result,
        std::string& error);
    bool EvaluateOutputImpl(
        const VisualScriptGraph& graph,
        const VisualScriptNode& node,
        int outputPinIndex,
        GameObject& owner,
        InputManager* inputManager,
        float deltaTime,
        int& budget,
        int depth,
        Value& result,
        std::string& error);

    bool ExecutePost(const VisualScriptGraph&, const VisualScriptNode&, GameObject&, InputManager*,
                     float, int&, std::string&);
    bool EvaluatePost(const VisualScriptGraph&, const VisualScriptNode&, GameObject&, InputManager*,
                      float, int&, int, Value&, std::string&);
    bool ExecuteMaterial(const VisualScriptGraph& graph, const VisualScriptNode& node,
                         GameObject& owner, InputManager* input, float delta, int& budget,
                         std::string& error);
    bool EvaluateMaterial(const VisualScriptGraph& graph, const VisualScriptNode& node, int output,
                          GameObject& owner, InputManager* input, float delta, int& budget,
                          int depth, Value& result, std::string& error);
    struct FunctionResult {
        std::string functionId;
        std::vector<VisualScriptFunctionPort> ports;
        std::vector<Value> values;
    };
    struct FunctionFrame {
        std::string graphId, name, path;
        uint64_t callId = 0;
        int callNodeId = 0;
        bool returned = false, suspended = false;
        std::string callerGraphId;
        std::unordered_map<int, uint64_t> callerSpawned;
        std::vector<Value> arguments, results;
        std::unordered_map<std::string,Value> locals;
        std::unordered_map<int,FunctionResult> completedCalls;
    };
    bool InvokeFunction(const VisualScriptGraph& caller, const VisualScriptNode& node,
        GameObject& owner, InputManager* input, float delta, int& budget,
        std::vector<Value>& results, std::string& error);
    bool ReturnFromFunction(const VisualScriptGraph& graph, const VisualScriptNode& node,
        GameObject& owner, InputManager* input, float delta, int& budget, std::string& error);
    std::string NodeStateKey(int id) const;
    std::unordered_map<std::string,Value>& VariableStorage(const VisualScriptNode& node);
    std::unordered_map<int,FunctionResult>& CompletedCalls();
    FunctionValues SnapshotFunction(const FunctionFrame& frame) const;
    std::vector<std::shared_ptr<FunctionFrame>> functionStack_;
    const VisualScriptGraph* document_ = nullptr;
    std::string activeGraphId_ = "main";
    uint64_t nextFunctionCallId_ = 1;
    bool lastFunctionSuspended_ = false;
    std::unordered_map<int,FunctionResult> completedCalls_;
    std::map<std::string,FunctionValues> lastFunctionValues_;

    struct Timer {
        std::string graphId = "main", functionRevision;
        int nodeId = 0;
        std::vector<std::shared_ptr<FunctionFrame>> functionFrames;
        int postNode = 0;
        uint64_t postRequest = 0;
        int materialNode = 0;
        uint64_t materialObject = 0, materialRequest = 0;
        uint32_t materialSlot = 0;
        uint64_t stateEpoch = 0;
        std::unordered_map<int,FunctionResult> completedCalls;
        double remaining = 0.0;
        double interval = 0.0;
        bool repeat = false;
        bool delay = false;
        uint64_t otherId = 0;
        uint64_t traceOriginInvocationId = 0;
        bool originEventKnown = false;
        VisualScriptNodeType originEventType = VisualScriptNodeType::EventUpdate;
        std::string originEventName;
        std::string typedAsset;
        Coauthor::Values typedValues;int typedDepth=0;
        float eventValue = 0.0f;
        std::string name;
        std::unordered_map<int, uint64_t> spawnedObjects;
    };
    GameObject* stateOwner_ = nullptr;
    std::string currentState_, pendingState_;
    float pendingStatePriority_ = -1, stateTime_ = 0;
    bool stateStarted_ = false, stateChanging_ = false, stateFailed_ = false;
    uint64_t stateEpoch_ = 0, stateScopeEpoch_ = 0;
    std::set<int> testPausedAudio_;
    AudioManager* audioManager_ = nullptr;
    std::weak_ptr<void> audioLifetime_;
    std::unordered_map<std::string, int> audioInstances_;
    std::map<int, Timer> timers_;
    int nextMaterialWait_ = 1;
    std::unordered_set<std::string> firedOnce_;
    std::unordered_map<std::string, double> cooldownUntil_;
    double clock_ = 0.0;
    int typedEventDepth_=0;std::string typedEventAsset_;
    Coauthor::Values typedEventValues_;
    Explanations explanations_;
    bool recordingCondition_=false;
    std::vector<ConditionOperand> conditionOperands_;
    std::vector<ConditionValue> conditionValues_;
    bool ExecuteCoauthor(const VisualScriptGraph&,const VisualScriptNode&,GameObject&,InputManager*,float,int&,std::string&);
    bool EvaluateTyped(const VisualScriptNode&,int,GameObject&,Value&,std::string&);
    float eventValue_ = 0.0f;
    std::mt19937 random_{ std::random_device{}() };
    std::unordered_map<int, uint64_t> spawnedObjects_;
    int lastExecutionCount_ = 0;
    PinValues pinValues_;
    std::deque<PinAddress> pinInsertionOrder_;
    std::deque<RuntimeError> runtimeErrors_;
    uint64_t nextRuntimeErrorSequence_ = 1;
    ErrorContext errorContext_;
    bool errorCapturedForCall_ = false;
    bool traceEnabled_ = false;
    std::deque<TraceEntry> executionTrace_;
    uint64_t nextTraceSequence_ = 1;
    uint64_t nextTraceInvocationId_ = 1;
    uint64_t activeTraceInvocationId_ = 0;
    uint64_t droppedTraceEntries_ = 0;
    GameObject* eventGameObject_ = nullptr;
    std::unordered_map<std::string, Value> variables_;
};
