#pragma once
#include "Component.h"
#include "GameAPI.h"
#include "NativeScriptFlow.h"
#include <deque>
#include <map>
#include <functional>
#include <memory>
#include <type_traits>
#include <vector>

namespace EngineAPI {
class ScriptBehaviour {
public:
    virtual ~ScriptBehaviour() = default;
    virtual void OnEnable(GameContext&) {}
    virtual void Start(GameContext&) {}
    virtual void Update(GameContext&, float) {}
    virtual void OnDisable(GameContext&) {}
    virtual void OnDestroy(GameContext&) {}
    virtual void OnCollisionEnter(GameContext&, ColliderComponent&) {}
    virtual void OnCollisionStay(GameContext&, ColliderComponent&) {}
    virtual void OnCollisionExit(GameContext&, ColliderComponent&) {}
    virtual void OnCustomEvent(GameContext&, const std::string&, float, GameObject*) {}
    virtual void OnButtonClick(GameContext&, const std::string&) {}
    virtual void OnAnimationFinished(GameContext&, const std::string&) {}
};
class ScriptRegistry {
public:
    struct Type { std::string id, displayName; ScriptProperties defaults; std::function<std::unique_ptr<ScriptBehaviour>()> factory; NativeScriptFlow flow; };
    template<class T> static bool Register(const std::string& id, const std::string& displayName, ScriptProperties defaults = {}, NativeScriptFlow flow = {}) {
        static_assert(std::is_base_of_v<ScriptBehaviour, T>);
        return RegisterType({id, displayName, std::move(defaults), [] { return std::make_unique<T>(); }, std::move(flow)});
    }
    static const Type* Find(const std::string& id);
    static std::vector<std::string> List();
private:
    static bool RegisterType(Type type);
};

class NativeScriptComponent final : public Component {
public:
    explicit NativeScriptComponent(InputManager* input = nullptr, std::string type = {}, ScriptProperties properties = {});
    ~NativeScriptComponent() override = default;
    const std::string& GetScriptType() const { return type_; }
    const std::string& GetLastError() const { return error_; }
    InputManager* GetInputManager() const { return input_; }
    ScriptProperties& GetProperties() { return properties_; }
    const ScriptProperties& GetProperties() const { return properties_; }
    bool SetScriptType(const std::string& type);
    bool IsAvailable() const { return ScriptRegistry::Find(type_) != nullptr; }
    bool IsFaulted() const { return faulted_; }
    struct FlowVisit { std::string node; uint64_t frame = 0, sequence = 0; double time = 0; };
    struct FlowStats { uint64_t count = 0, frame = 0, sequence = 0; double time = 0; std::string sourceFile; uint32_t sourceLine = 0; };
    const NativeScriptFlow* GetFlow() const;
    const std::deque<FlowVisit>& GetFlowHistory() const { return flowHistory_; }
    const std::map<std::string, FlowStats>& GetFlowStats() const { return flowStats_; }
    uint64_t GetDroppedFlowVisits() const { return droppedVisits_; }
    const std::string& GetErrorFlowNode() const { return errorFlowNode_; }
    bool IsFlowTraceEnabled() const { return flowTraceEnabled_; }
    void SetFlowTraceEnabled(bool enabled) { flowTraceEnabled_ = enabled; }
    void ClearFlowTrace();
    bool TraceFlowNode(const std::string& node, const std::string& sourceFile = {}, uint32_t line = 0);
    static double FlowTime();
    void Start() override;
    void Update(float deltaTime) override;
    void OnEnable() override;
    void OnDisable() override;
    void OnDestroy() override;
    void OnCollisionEnter(ColliderComponent& other) override;
    void OnCollisionStay(ColliderComponent& other) override;
    void OnCollisionExit(ColliderComponent& other) override;
    void ReceiveCustomEvent(const std::string& name, float value, GameObject* sender);
    void ReceiveButtonClick(const std::string& name);
    void ReceiveAnimationFinished(const std::string& clip);
    void SetRuntimeError(const std::string& error);
private:
    bool CanRun() const;
    bool EnsureStarted();
    void Invoke(const char* event, const std::function<void(ScriptBehaviour&, GameContext&)>& callback);
    void StopInstance();
    InputManager* input_ = nullptr;
    std::string type_, error_;
    ScriptProperties properties_;
    std::unique_ptr<ScriptBehaviour> instance_;
    bool started_ = false, startInvoked_ = false, enabledCallback_ = false, faulted_ = false;
    int callbackDepth_ = 0;
    std::deque<FlowVisit> flowHistory_;
    std::map<std::string, FlowStats> flowStats_;
    std::string activeFlowNode_, errorFlowNode_;
    uint64_t flowSequence_ = 0, droppedVisits_ = 0;
    bool flowTraceEnabled_ = true;
};
}
