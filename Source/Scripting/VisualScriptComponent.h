#pragma once

#include "Component.h"
#include "VisualScriptDocument.h"
#include "VisualScriptRuntime.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptParameters.h"

#include <string>
#include <map>
#include <cstdint>
#include <unordered_map>
#include <utility>

class InputManager;
class AssetManager;

class VisualScriptComponent final : public Component {
public:
    explicit VisualScriptComponent(
        InputManager* inputManager = nullptr,
        std::string scriptPath = {});
    ~VisualScriptComponent() override = default;

    VisualScriptComponent(const VisualScriptComponent&) = delete;
    VisualScriptComponent& operator=(const VisualScriptComponent&) = delete;

    void Awake() override;
    void Start() override;
    void Update(float deltaTime) override;
    void UpdateBehaviors(float dt);
    void RunControlPhase(VisualScriptNodeType phase,float dt);
    void ReleaseGraphPointer(){runtime_.ReleaseControlPointer(inputManager_);}
    const std::map<int,BehaviorStatus>& GetBehaviorStatus()const{return runtime_.GetBehaviorStatus();}
    void OnDisable() override {
        runtime_.ReleaseControlResources(GetOwner(),inputManager_);
        runtime_.StopBehaviors(true);
        runtime_.CleanupOwnedResources(0);
        runtime_.StopStateMachine();
        runtime_.CancelTimers();
        runtime_.StopAudio();
    }
    void OnDestroy() override {
        runtime_.ReleaseControlResources(GetOwner(),inputManager_);
        runtime_.StopBehaviors();
        runtime_.CleanupOwnedResources(0);
        runtime_.StopStateMachine();
        runtime_.CancelTimers();
        runtime_.StopAudio();
    }
    void ReceiveButtonClick(const std::string& name);
    void ReceiveUIHover(bool entered);
    bool RunsWhilePaused() const { return runsWhilePaused_; }
    void SetRunsWhilePaused(bool runs) { runsWhilePaused_ = runs; }
    void ReceiveAnimationFinished(const std::string& clip, uint64_t requestId = 0,
                                  bool transition = false);
    bool ReceiveTypedEvent(const std::string&,const Coauthor::Values&,GameObject*,std::string&,int chainDepth=1);
    bool SetSimulationVariable(const std::string&,const VisualScriptParameterValue&,std::string&);
    size_t PendingWaits()const{return runtime_.PendingWaits();}
    const VisualScriptRuntime::Explanations& GetExplanations()const{return runtime_.GetExplanations();}
    void PauseOwnedAudio(bool p){runtime_.PauseOwnedAudio(p);}
    void SetSimulationPreview(bool enabled){runtime_.SetPreviewMode(enabled);runtime_.simulationPreview_=enabled;}
    void ReceiveCustomEvent(const std::string& name, float value, GameObject* sender);
    void SetRuntimeError(const std::string& error,
        VisualScriptNodeType eventType = VisualScriptNodeType::EventCustom, const std::string& eventName = {});
    void OnCollisionEnter(ColliderComponent& other) override;
    void OnCollisionStay(ColliderComponent& other) override;
    void OnCollisionExit(ColliderComponent& other) override;

    bool RequestState(const std::string& state, std::string& error, float priority = 0) {
        return runtime_.RequestState(graph_, state, priority, error);
    }
    bool IsCurrentState(const std::string& state) const {
        return runtime_.IsCurrentState(graph_, state);
    }
    const std::string& GetCurrentStateId() const {
        return runtime_.GetCurrentStateId();
    }
    float GetStateTime() const {
        return runtime_.GetStateTime();
    }
    void FlushStateChanges();
    InputManager* GetInputManager() const { return inputManager_; }
    const std::string& GetScriptPath() const;
    const std::string& GetScriptGuid() const;
    void SetScriptGuid(const std::string& guid) {scriptGuid_=guid;}
    void SetAssetManager(AssetManager* assets) {scriptAssets_=assets;}
    AssetManager* GetAssetManager() const { return ScriptAssets(); }
    void RelocateScript(const std::string& guid,const std::string& path);
    void SetScriptPath(std::string scriptPath);
    // The graph tracks its own changes (VisualScriptGraph::Revision), so handing it out costs nothing.
    VisualScriptDocument& GetDocument() { return graph_; }
    const VisualScriptDocument& GetDocument() const { return graph_; }
    VisualScriptGraph& GetGraph() { return graph_; }
    // graph.ToJson(), kept until the graph may have changed. A big graph (the controls templates)
    // takes tens of milliseconds to write, and the editor asks several times a second.
    const std::string& GraphJson() const;
    void MarkGraphChanged() const { TouchGraph(); }
    const VisualScriptGraph& GetGraph() const { return graph_; }
    const std::string& GetLastError() const { return lastError_; }
    int GetLastExecutionCount() const {
        return runtime_.GetLastExecutionCount();
    }

    const std::set<int>& GetBreakpoints() const { return runtime_.GetBreakpoints(); }
    bool HasBreakpoint(int id) const { return runtime_.HasBreakpoint(id); }
    void SetBreakpoint(int id, bool enabled) { runtime_.SetBreakpoint(id, enabled); }
    void ToggleBreakpoint(int id) { SetBreakpoint(id, !HasBreakpoint(id)); }

    const std::set<int>& GetBreakpoints(const std::string& graph) const { return runtime_.GetBreakpoints(graph); }
    bool HasBreakpoint(int id,const std::string& graph) const { return runtime_.HasBreakpoint(id,graph); }
    void SetBreakpoint(int id,bool enabled,const std::string& graph) { runtime_.SetBreakpoint(id,enabled,graph); }
    void ToggleBreakpoint(int id,const std::string& graph) { SetBreakpoint(id,!HasBreakpoint(id,graph),graph); }
    const std::map<std::string,std::set<int>>& GetFunctionBreakpoints() const { return runtime_.GetFunctionBreakpoints(); }
    std::vector<VisualScriptRuntime::FunctionValues> GetFunctionStack() const { return runtime_.GetFunctionStack(); }
    const std::map<std::string,VisualScriptRuntime::FunctionValues>& GetLastFunctionValues() const { return runtime_.GetLastFunctionValues(); }

    // Per-instance diagnostics facade. Runtime owns the records; callers get
    // read-only views or detached snapshots rather than mutable runtime state.
    std::vector<VisualScriptRuntime::AudioVoice> GetAudioVoices()const{return runtime_.GetAudioVoices();}
    bool IsTraceEnabled() const { return runtime_.IsTraceEnabled(); }
    void SetTraceEnabled(bool enabled) { runtime_.SetTraceEnabled(enabled); }
    void ClearExecutionTrace() { runtime_.ClearExecutionTrace(); }
    const std::deque<VisualScriptRuntime::TraceEntry>& GetExecutionTrace() const { return runtime_.GetExecutionTrace(); }
    uint64_t GetDroppedTraceEntries() const { return runtime_.GetDroppedTraceEntries(); }

    const VisualScriptRuntime::PinValues& GetPinValues() const { return runtime_.GetPinValues(); }
    const VisualScriptRuntime::PinSnapshot* FindPinSnapshot(int nodeId, VisualScriptRuntime::PinDirection direction, int pinIndex, const std::string& graphId = "main", uint64_t callId = 0) const {
        return runtime_.FindPinSnapshot(nodeId, direction, pinIndex,graphId,callId);
    }
    std::map<std::string, VisualScriptRuntime::DebugValue> GetRuntimeVariables() const { return runtime_.GetRuntimeVariables(GetOwner()); }
    // Before Start the values wait, because Start resets every variable to its initial value.
    void RestoreSavedVariables(const std::map<std::string, VisualScriptRuntime::DebugValue>& values);

    const VisualScriptRuntime::RuntimeError* GetLastRuntimeError() const { return runtime_.GetLastRuntimeError(); }
    const std::deque<VisualScriptRuntime::RuntimeError>& GetRuntimeErrors() const { return runtime_.GetRuntimeErrors(); }
    void ClearRuntimeErrors();

    using ObjectReferences = std::map<std::string, uint64_t>;
    ObjectReferences& GetObjectReferences() { return objectReferences_; }
    const ObjectReferences& GetObjectReferences() const { return objectReferences_; }
    VisualScriptParameterState GetParameterState() const;
    bool RestoreParameterState(const VisualScriptParameterState& state, std::string& error);
    VisualScriptParameterMap ResolveInitialValues(std::vector<std::string>* warnings = nullptr) const;
    bool SetInitialValue(const std::string& variable, const VisualScriptParameterValue& value, std::string& error);
    bool ResetInitialValue(const std::string& variable, std::string& error);
    bool ResetInitialValues(std::string& error);
    bool CanEditInitialValues(std::string& error) const;
    void MigrateLegacyParameters();
    void PromotePrefabParameters(const std::string& prefabGuid, const std::string& fallbackBinding);
    void SetPrefabBindingId(const std::string& id) { parameterState_.bindingId=id; }
    struct ParameterPreview {
        VisualScriptParameterState before, after;
        std::string baseRevision, graphRevision, path, fileRevision;
        std::vector<std::string> changes;
        bool valid=false;
    };
    std::string ParameterRevision() const;
    std::string ExportParameterContext() const;
    bool PreviewParameterPatch(const std::string& json, ParameterPreview& preview, std::string& error) const;
    bool ApplyParameterPatch(const ParameterPreview& preview, std::string& error);
    void RemapObjectReferences(const std::unordered_map<uint64_t, uint64_t>& ids) {
        VisualScriptParameters::Remap(parameterState_.overrides,ids);
        VisualScriptParameters::Remap(parameterState_.prefabDefaults,ids);
        const auto remapBehavior=[&](auto&& self,VisualScriptGraph& graph)->void{
            for(auto& node:graph.GetNodes())if(node.type==VisualScriptNodeType::RunBehavior)for(const auto& port:node.functionInputs)if(port.type==VisualScriptValueType::GameObject)if(auto it=node.behaviorOverrides.find(port.id);it!=node.behaviorOverrides.end()&&it->second.type==VisualScriptJson::JsonValue::Type::Number){const auto old=static_cast<uint64_t>(it->second.number);const auto found=ids.find(old);it->second=VisualScriptJson::Number(static_cast<double>(found==ids.end()?0:found->second));}
            for(auto& definition:graph.GetBehaviors())self(self,definition.graph);
            for(auto& function:graph.GetFunctions())self(self,function.graph);
        };
        TouchGraph();
        remapBehavior(remapBehavior,graph_);
        if(!customizationJson_.empty()){VisualScriptJson::JsonValue source;std::string error;
            if(VisualScriptJson::JsonParser(customizationJson_).Parse(source,error))if(auto it=source.object.find("graph");it!=source.object.end()){
                VisualScriptGraph baseline;if(baseline.LoadFromJson(it->second.string,error)){remapBehavior(remapBehavior,baseline);it->second=VisualScriptJson::String(baseline.ToJson());customizationJson_=VisualScriptJson::Dump(source);}
            }
        }
        for (auto& [name, id] : objectReferences_) {
            (void)name;
            const auto it = ids.find(id);
            id = it != ids.end() ? it->second : 0;
        }
    }
    struct AuthoringState {
        VisualScriptGraph graph;
        ObjectReferences objectReferences;
        std::set<int> breakpoints;
        std::string path, savedGraphJson, baselineFileText, lastError;
        bool baselineKnown = false, baselineExists = false;
        VisualScriptParameterState parameters;
        std::map<std::string,std::set<int>> functionBreakpoints;
        std::string guid;
        std::string customizationJson;
    };
    const std::string& CustomizationJson() const { return customizationJson_; }
    void SetCustomizationJson(std::string value) { customizationJson_=std::move(value); }
    AuthoringState CaptureAuthoringState() const;
    // The file side of the state without the graph, which can be large: for checks that only
    // compare text (external changes), so they do not copy the whole graph every time.
    struct FileState { std::string path, guid, savedJson, baselineText; bool baselineKnown = false, baselineExists = false; };
    FileState CaptureFileState() const { GetScriptPath(); return {scriptPath_, GetScriptGuid(), savedGraphJson_, baselineFileText_, baselineFileKnown_, baselineFileExists_}; }
    bool RestoreAuthoringState(const AuthoringState& state);
    enum class GraphFileStatus { Untracked, InSync, ExternalChange, Conflict, Missing, ReadError };
    struct GraphFileCheck {
        GraphFileStatus status = GraphFileStatus::Untracked;
        std::string revision, message;
    };
    bool IsGraphDirty() const;
    GraphFileCheck CheckGraphFile() const;
    bool LoadGraph(bool discardLocalChanges = false);
    bool SaveGraph(bool overwriteExternalChanges = false);
    bool PreviewAuthoringPatch(const std::string& json, VisualScriptAuthoring::Preview& preview);
    bool ApplyAuthoringPatch(const VisualScriptAuthoring::Preview& preview);
    std::string ExportAuthoringContext() const;
    void ResetToMovementSample();

private:
    void ExecuteEvent(
        VisualScriptNodeType eventType,
        float deltaTime = 0.0f,
        GameObject* eventGameObject = nullptr);

    InputManager* inputManager_ = nullptr;
    mutable std::string scriptPath_,scriptGuid_;
    AssetManager* scriptAssets_=nullptr;
    AssetManager* ScriptAssets() const;
    VisualScriptDocument graph_;
    void TouchGraph() const { ++graphRevision_; graph_.Touch(); }
    mutable uint64_t graphRevision_ = 1, graphJsonRevision_ = 0, graphJsonStamp_ = 0;
    mutable std::string graphJson_;
    VisualScriptRuntime runtime_;
    ObjectReferences objectReferences_;
    VisualScriptParameterState parameterState_;
    std::string lastError_;
    std::string customizationJson_;
    std::string savedGraphJson_;
    std::string baselineFileText_;
    std::map<std::string, VisualScriptRuntime::DebugValue> pendingSavedVariables_;
    bool startedRuntime_ = false;
    bool runsWhilePaused_ = false;
    float EffectiveDelta(float deltaTime) const;
    void ExecuteCollision(VisualScriptNodeType type, ColliderComponent& other);
    bool baselineFileKnown_ = false;
    bool baselineFileExists_ = false;
    bool CanEditGraph();
    void ResetAuthoringRuntime();
};
