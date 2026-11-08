#pragma once
#include "Vector3.h"
#include "SceneTransition.h"
#include "DisplaySettings.h"
#include "Localization.h"
#include <filesystem>
#include <map>
#include <string>
#include <cstdint>
#include <memory>
#include <vector>
struct SceneNavigationState;

struct SharedGameValue {
    enum class Type { Boolean, Float, Vector3 };
    Type type = Type::Float;
    bool boolean = false;
    float number = 0.0f;
    Vector3 vector{};
};

// Per-Play-session values outlive scene replacement; no GameObject pointers are persisted.
class GameSession {
public:
    const std::map<std::string, SharedGameValue>& GetValues() const { return values_; }
    bool Set(const std::string& name, const SharedGameValue& value, std::string& error);
    const SharedGameValue* Find(const std::string& name) const;
    void Remove(const std::string& name) { values_.erase(name); }
    void SetSaveDirectory(std::filesystem::path path) { saveDirectory_ = std::move(path); }
    const std::filesystem::path& GetSaveDirectory() const { return saveDirectory_; }
    bool Save(const std::string& slot, std::string& error) const;
    bool Load(const std::string& slot, std::string& error);
    bool SaveFile(const std::filesystem::path& path, std::string& error) const;
    bool LoadFile(const std::filesystem::path& path, std::string& error);
    bool HasSave(const std::string& slot) const;
    bool DeleteSave(const std::string& slot, std::string& error);
    // Newest first. A title screen can build its save menu from this.
    struct SaveSlot {
        std::string name;
        std::filesystem::file_time_type savedAt;
    };
    std::vector<SaveSlot> ListSaves() const;
    std::filesystem::path SceneStateFile(const std::string& slot) const { return saveDirectory_ / (slot + ".scene.json"); }
    // Objects marked for saving, as JSON per scene. See GameSave.h.
    std::map<std::string, std::string>& SceneStates() { return sceneStates_; }
    Localization& GetLocalization() { return localization_; }
    const Localization& GetLocalization() const { return localization_; }
    bool SetLanguage(const std::string& language, std::string& error) { return localization_.SetLanguage(language, error); }
    std::shared_ptr<SceneNavigationState> GetSceneNavigation() const { return navigation_; }
    void SetSceneNavigation(std::shared_ptr<SceneNavigationState> navigation) { navigation_ = std::move(navigation); }
    SceneTransition& Transition() {
        return transition_;
    }
    const SceneTransition& Transition() const {
        return transition_;
    }
    bool RequestScene(const std::string& path, std::string& error);
    std::string ConsumeSceneRequest();
    void ClearSceneRequest() { pendingScene_.clear(); }
    float shaderTime = 0, shaderDelta = 0;
    uint64_t GetRuntimeFrame() const { return runtimeFrame_; }
    void AdvanceRuntimeFrame() { ++runtimeFrame_; }
    void ResetRuntimeFrame() {
        runtimeFrame_ = 0;
        shaderTime = shaderDelta = 0;
    }
    // Debugger commands are transient and never written into game saves.
    enum class DebugRunMode { Continue, Node, Frame, Over, Out };
    enum class DebugStopReason { None, Manual, Breakpoint, Node, Frame };
    void SetDebuggerEnabled(bool enabled) { debuggerEnabled_ = enabled; }
    bool IsDebuggerEnabled() const { return debuggerEnabled_; }
    bool IsPaused() const { return paused_; }
    bool HasDebugCommand() const { return debugCommand_ != DebugRunMode::Continue; }
    DebugRunMode GetDebugRunMode() const { return debugMode_; }
    DebugStopReason GetDebugStopReason() const { return debugReason_; }
    uint64_t GetStoppedOwnerId() const { return stoppedOwner_; }
    int GetStoppedNodeId() const { return stoppedNode_; }
    const std::string& GetStoppedGraphId() const { return stoppedGraph_; }
    int GetStoppedCallDepth() const { return stoppedDepth_; }
    void RequestStepOver() { debuggerEnabled_=true;paused_=true;debugCommand_=DebugRunMode::Over; }
    void RequestStepOut() { if(stoppedDepth_>0){debuggerEnabled_=true;paused_=true;debugCommand_=DebugRunMode::Out;} }
    uint64_t GetDebugStopSerial() const { return debugStopSerial_; }
    void Pause() { debuggerEnabled_ = true; StopDebug(DebugStopReason::Manual); }
    void Resume() { paused_ = false; debugCommand_ = debugMode_ = DebugRunMode::Continue; debugReason_ = DebugStopReason::None; stoppedOwner_ = 0; stoppedNode_ = 0; }
    void RequestNodeStep() { debuggerEnabled_ = true; paused_ = true; debugCommand_ = DebugRunMode::Node; }
    void RequestFrameStep() { debuggerEnabled_ = true; paused_ = true; debugCommand_ = DebugRunMode::Frame; }
    void BeginDebugCommand() {
        if (!HasDebugCommand()) { return; }
        debugMode_ = debugCommand_; debugCommand_ = DebugRunMode::Continue;
        paused_ = false; nodesRemaining_ = debugMode_==DebugRunMode::Out?0:1;
        stepDepth_=debugMode_==DebugRunMode::Out?stoppedDepth_-1:stoppedDepth_;
    }
    bool ShouldStopBeforeNode(bool breakpoint, int depth = 0) const {
        return debuggerEnabled_ && (breakpoint || (debugMode_==DebugRunMode::Node && nodesRemaining_==0) ||
            ((debugMode_==DebugRunMode::Over||debugMode_==DebugRunMode::Out)&&nodesRemaining_==0&&depth<=stepDepth_));
    }
    void EnterDebugNode() { if ((debugMode_ == DebugRunMode::Node || debugMode_ == DebugRunMode::Over) && nodesRemaining_ > 0) { --nodesRemaining_; } }
    void StopDebug(DebugStopReason reason, uint64_t owner = 0, int node = 0, const std::string& graph = "main", int depth = 0) {
        stoppedGraph_=graph;stoppedDepth_=depth;
        paused_ = true; debugReason_ = reason; stoppedOwner_ = owner; stoppedNode_ = node; ++debugStopSerial_;
    }
    void FinishDebugFrame() {
        if (debugMode_ != DebugRunMode::Continue) { StopDebug(DebugStopReason::Frame); }
    }
    void ResetDebugger() {
        Resume(); nodesRemaining_ = 0; debugStopSerial_ = 0;
    }
    std::string lastError;
    // Filled by script nodes; the main loop applies it to the window between frames.
    DisplayRequest displayRequest;
    // How fast the game runs. 0 is paused, 0.5 is slow motion. This is the game's own pause; the
    // debugger's is separate. UI and scene transitions always run in real time.
    float timeScale = 1;
    float unscaledDelta = 0; // Real seconds of this frame, whatever the time scale.
    bool IsGamePaused() const { return timeScale <= 0; }
    void SetTimeScale(float scale) {
        timeScale = scale;
        timeScaleRestoreSeconds_ = 0;
    }
    // For hit stop: runs at this speed for this many real seconds, then returns to the current speed.
    void HoldTimeScale(float scale, float realSeconds) {
        if (timeScaleRestoreSeconds_ <= 0) { timeScaleRestoreTo_ = timeScale; }
        timeScale = scale;
        timeScaleRestoreSeconds_ = realSeconds;
    }
    // Once per frame. Returns the game time of a frame of the given real length.
    float AdvanceTime(float realDelta) {
        unscaledDelta = realDelta > 0 ? realDelta : 0;
        if (timeScaleRestoreSeconds_ > 0) {
            timeScaleRestoreSeconds_ -= unscaledDelta;
            if (timeScaleRestoreSeconds_ <= 0) { timeScale = timeScaleRestoreTo_; }
        }
        return unscaledDelta * timeScale;
    }
    // A new scene always starts running, so a pause cannot follow it and look like a hang.
    void ResetTime() { SetTimeScale(1); }
    // 0 to 1 while the next scene loads behind a transition, otherwise negative.
    float loadingProgress = -1.0f;
private:
    std::map<std::string, SharedGameValue> values_;
    std::map<std::string, std::string> sceneStates_;
    Localization localization_;
    std::filesystem::path saveDirectory_ = "Saves";
    std::string pendingScene_;
    SceneTransition transition_;
    std::shared_ptr<SceneNavigationState> navigation_;
    float timeScaleRestoreSeconds_ = 0, timeScaleRestoreTo_ = 1;
    uint64_t runtimeFrame_ = 0;
    bool debuggerEnabled_ = false;
    bool paused_ = false;
    DebugRunMode debugCommand_ = DebugRunMode::Continue;
    DebugRunMode debugMode_ = DebugRunMode::Continue;
    DebugStopReason debugReason_ = DebugStopReason::None;
    uint64_t stoppedOwner_ = 0;
    int stoppedNode_ = 0;
    uint64_t debugStopSerial_ = 0;
    std::string stoppedGraph_="main";
    int stoppedDepth_=0, stepDepth_=0;
    int nodesRemaining_ = 0;
};
