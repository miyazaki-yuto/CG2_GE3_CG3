#include "NativeScriptComponent.h"
#include "ColliderComponent.h"
#include <exception>
#include <map>
#include <chrono>

namespace EngineAPI {
namespace { std::map<std::string, ScriptRegistry::Type>& Types() { static std::map<std::string, ScriptRegistry::Type> types; return types; } }
bool ScriptRegistry::RegisterType(Type type) {
    if (type.id.empty() || type.id.size() > 128 || type.displayName.empty() || type.displayName.size() > 256 || !type.factory || Types().contains(type.id)) { return false; }
    if (type.flow.sections.empty()) { auto source = std::move(type.flow.sourceFile); type.flow = NativeScriptFlow::Lifecycle(); type.flow.sourceFile = std::move(source); }
    std::string error; if (!type.flow.Validate(error)) { return false; }
    const auto id = type.id; Types().emplace(id, std::move(type)); return true;
}
const ScriptRegistry::Type* ScriptRegistry::Find(const std::string& id) { const auto found = Types().find(id); return found == Types().end() ? nullptr : &found->second; }
std::vector<std::string> ScriptRegistry::List() { std::vector<std::string> ids; for (const auto& [id, type] : Types()) { (void)type; ids.push_back(id); } return ids; }
NativeScriptComponent::NativeScriptComponent(InputManager* input, std::string type, ScriptProperties properties)
    : input_(input), type_(std::move(type)), properties_(std::move(properties)) {
    if (const auto* info = ScriptRegistry::Find(type_)) { if (!properties_.MergeDefaults(info->defaults, error_)) { faulted_ = true; } }
}
bool NativeScriptComponent::CanRun() const {
    return GetOwner() != nullptr && GetOwner()->GetScene() != nullptr && GetOwner()->GetScene()->IsRuntimeUpdateEnabled() &&
        IsEnabled() && GetOwner()->IsActiveInHierarchy() && !GetOwner()->IsPendingDestroy() && !faulted_;
}
void NativeScriptComponent::SetRuntimeError(const std::string& error) {
    error_ = "C++ Script [" + type_ + "]";
    if (GetOwner() != nullptr) { error_ += " / " + GetOwner()->GetName() + " #" + std::to_string(GetOwner()->GetId());
        if (const auto session = GetOwner()->GetScene()->GetGameSession()) { error_ += " / Frame " + std::to_string(session->GetRuntimeFrame()); }
    }
    error_ += ": " + error; errorFlowNode_ = callbackDepth_ > 0 ? activeFlowNode_ : std::string{};
}
void NativeScriptComponent::Invoke(const char* event, const std::function<void(ScriptBehaviour&, GameContext&)>& callback) {
    if (instance_ == nullptr || GetOwner() == nullptr) { return; }
    // Catch standard user-code exceptions only. Debugger fiber cancellation must unwind normally.
    struct Scope { int& depth; explicit Scope(int& value) : depth(value) { ++depth; } ~Scope() { --depth; } } scope(callbackDepth_);
    struct ActiveScope { std::string& active; std::string previous; explicit ActiveScope(std::string& node) : active(node), previous(node) { active.clear(); } ~ActiveScope() { active = std::move(previous); } } activeScope(activeFlowNode_);
    TraceFlowNode(event);
    GameContext context(*GetOwner(), input_, properties_, this);
    try { callback(*instance_, context); }
    catch (const std::exception& error) { SetRuntimeError(std::string(event) + ": " + error.what()); faulted_ = true; }
}
bool NativeScriptComponent::EnsureStarted() {
    if (!CanRun()) { return false; }
    if (!started_) {
        const auto* info = ScriptRegistry::Find(type_);
        if (info == nullptr) { SetRuntimeError("Unregistered script type. Register its C++ class and rebuild."); faulted_ = true; return false; }
        if (!properties_.MergeDefaults(info->defaults, error_)) { faulted_ = true; return false; }
        try { instance_ = info->factory(); }
        catch (const std::exception& error) { SetRuntimeError(error.what()); faulted_ = true; return false; }
        if (instance_ == nullptr) { SetRuntimeError("Script factory returned null."); faulted_ = true; return false; }
        started_ = true; enabledCallback_ = true;
        Invoke("OnEnable", [](auto& script, auto& ctx) { script.OnEnable(ctx); });
    }
    if (CanRun() && !startInvoked_) {
        startInvoked_ = true;
        Invoke("Start", [](auto& script, auto& ctx) { script.Start(ctx); });
    }
    return CanRun();
}
void NativeScriptComponent::Start() { EnsureStarted(); }
void NativeScriptComponent::Update(float deltaTime) {
    if (EnsureStarted()) { Invoke("Update", [deltaTime](auto& script, auto& ctx) { script.Update(ctx, deltaTime); }); }
}
void NativeScriptComponent::OnEnable() {
    if (started_ && !enabledCallback_ && CanRun()) { enabledCallback_ = true; Invoke("OnEnable", [](auto& script, auto& ctx) { script.OnEnable(ctx); }); }
}
void NativeScriptComponent::OnDisable() {
    if (enabledCallback_) { enabledCallback_ = false; Invoke("OnDisable", [](auto& script, auto& ctx) { script.OnDisable(ctx); }); }
}
void NativeScriptComponent::StopInstance() {
    OnDisable();
    if (instance_ != nullptr) { Invoke("OnDestroy", [](auto& script, auto& ctx) { script.OnDestroy(ctx); }); instance_.reset(); }
    started_ = false; startInvoked_ = false;
}
void NativeScriptComponent::OnDestroy() { StopInstance(); }
bool NativeScriptComponent::SetScriptType(const std::string& type) {
    if (callbackDepth_ != 0 || (GetOwner() != nullptr && GetOwner()->GetScene()->HasPendingDebugFrame())) { error_ = "Cannot replace a running/suspended C++ script."; return false; }
    const auto* info = ScriptRegistry::Find(type);
    if (info == nullptr) { error_ = "Unknown C++ script type: " + type; return false; }
    StopInstance(); type_ = type; properties_ = info->defaults; error_.clear(); errorFlowNode_.clear(); ClearFlowTrace(); faulted_ = false; return true;
}
void NativeScriptComponent::OnCollisionEnter(ColliderComponent& other) { if (CanRun() && started_) { Invoke("OnCollisionEnter", [&](auto& s, auto& c) { s.OnCollisionEnter(c, other); }); } }
void NativeScriptComponent::OnCollisionStay(ColliderComponent& other) { if (CanRun() && started_) { Invoke("OnCollisionStay", [&](auto& s, auto& c) { s.OnCollisionStay(c, other); }); } }
void NativeScriptComponent::OnCollisionExit(ColliderComponent& other) { if (CanRun() && started_) { Invoke("OnCollisionExit", [&](auto& s, auto& c) { s.OnCollisionExit(c, other); }); } }
void NativeScriptComponent::ReceiveCustomEvent(const std::string& name, float value, GameObject* sender) { if (CanRun() && started_) { Invoke("OnCustomEvent", [&](auto& s, auto& c) { s.OnCustomEvent(c, name, value, sender); }); } }
void NativeScriptComponent::ReceiveButtonClick(const std::string& name) { if (CanRun() && started_) { Invoke("OnButtonClick", [&](auto& s, auto& c) { s.OnButtonClick(c, name); }); } }
void NativeScriptComponent::ReceiveAnimationFinished(const std::string& clip) { if (CanRun() && started_) { Invoke("OnAnimationFinished", [&](auto& s, auto& c) { s.OnAnimationFinished(c, clip); }); } }
const NativeScriptFlow* NativeScriptComponent::GetFlow() const {
    const auto* type = ScriptRegistry::Find(type_); return type != nullptr ? &type->flow : nullptr;
}
double NativeScriptComponent::FlowTime() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void NativeScriptComponent::ClearFlowTrace() { flowHistory_.clear(); flowStats_.clear(); flowSequence_ = droppedVisits_ = 0; }
bool NativeScriptComponent::TraceFlowNode(const std::string& node, const std::string& sourceFile, uint32_t line) {
    const auto* flow = GetFlow();
    if (flow == nullptr || flow->FindNode(node) == nullptr) { return false; }
    if (callbackDepth_ > 0) { activeFlowNode_ = node; }
    if (!flowTraceEnabled_) { return true; }
    const auto* owner = GetOwner();
    const auto session = owner != nullptr && owner->GetScene() != nullptr ? owner->GetScene()->GetGameSession() : nullptr;
    const uint64_t frame = session != nullptr ? session->GetRuntimeFrame() : 0;
    const auto sequence = ++flowSequence_; const double now = FlowTime();
    auto& stats = flowStats_[node]; ++stats.count; stats.frame = frame; stats.sequence = sequence; stats.time = now;
    if (!sourceFile.empty()) { stats.sourceFile = sourceFile; stats.sourceLine = line; }
    if (flowHistory_.size() >= 512) { flowHistory_.pop_front(); ++droppedVisits_; }
    flowHistory_.push_back({node, frame, sequence, now}); return true;
}

}
