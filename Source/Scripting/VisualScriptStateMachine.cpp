#include "VisualScriptRuntime.h"
#include "CharacterMotorComponent.h"
#include "GameObject.h"
#include <algorithm>
#include <cmath>

const VisualScriptNode* VisualScriptRuntime::ResolveState(const VisualScriptGraph& graph,
                                                          const std::string& id) {
    for (const auto& node : graph.GetNodes())
        if (node.type == VisualScriptNodeType::EventState && node.stringValue == id)
            return &node;
    const VisualScriptNode* found = nullptr;
    for (const auto& node : graph.GetNodes())
        if (node.type == VisualScriptNodeType::EventState && node.name == id) {
            if (found)
                return nullptr;
            found = &node;
        }
    return found;
}
std::vector<std::string> VisualScriptRuntime::ValidateStateMachine(const VisualScriptGraph& graph) {
    std::vector<std::string> errors;
    std::set<std::string> ids, names;
    int initial = 0, count = 0;
    for (const auto& node : graph.GetNodes())
        if (node.type == VisualScriptNodeType::EventState) {
            ++count;
            initial += node.key == 1 ? 1 : 0;
            if (node.stringValue.empty() || node.stringValue.size() > 128 ||
                !ids.insert(node.stringValue).second)
                errors.push_back("状態IDが空、長すぎる、または重複しています: #" +
                                 std::to_string(node.id));
            if (node.name.empty() || node.name.size() > 128 || !names.insert(node.name).second)
                errors.push_back("状態名が空、長すぎる、または重複しています: #" +
                                 std::to_string(node.id));
            if (node.key != 0 && node.key != 1)
                errors.push_back("状態の初期フラグは0または1です。");
        }
    if (count > 128)
        errors.push_back("状態の上限は128です。");
    if (count && initial != 1)
        errors.push_back("初期状態を1つ指定してください。");
    const auto check = [&](const VisualScriptGraph& body) {
        for (const auto& node : body.GetNodes()) {
            if (node.type != VisualScriptNodeType::ChangeState &&
                node.type != VisualScriptNodeType::IsState)
                continue;
            const int targetPin = node.type == VisualScriptNodeType::ChangeState ? 1 : 0;
            if (body.FindInputLink(node.id, targetPin) == nullptr &&
                !ResolveState(graph, node.stringValue))
                errors.push_back("状態が見つかりません: " + node.stringValue + " (#" +
                                 std::to_string(node.id) + ")");
        }
    };
    check(graph);
    for (const auto& function : graph.GetFunctions())
        check(function.graph);
    return errors;
}
void VisualScriptRuntime::StopStateMachine() {
    if (stateOwner_)
        if (auto* motor = stateOwner_->GetComponent<CharacterMotorComponent>())
            motor->SetStateControlLock(this, false);
    stateOwner_ = nullptr;
    currentState_.clear();
    pendingState_.clear();
    pendingStatePriority_ = -1;
    stateTime_ = 0;
    stateStarted_ = stateChanging_ = stateFailed_ = false;
    stateScopeEpoch_ = 0;
    std::erase_if(timers_, [](const auto& item) { return item.second.stateEpoch != 0; });
}
bool VisualScriptRuntime::StartStateMachine(const VisualScriptGraph& graph, GameObject& owner,
                                            InputManager* input, std::string& error) {
    StopStateMachine();
    stateOwner_ = &owner;
    const auto issues = ValidateStateMachine(graph);
    if (!issues.empty()) {
        stateFailed_ = true;
        error = issues.front();
        ReportRuntimeError(owner, error, VisualScriptNodeType::EventState, "状態初期化");
        return false;
    }
    stateStarted_ = true;
    for (const auto& node : graph.GetNodes())
        if (node.type == VisualScriptNodeType::EventState && node.key == 1) {
            pendingState_ = node.stringValue;
            pendingStatePriority_ = 0;
            break;
        }
    return FlushStateChanges(graph, owner, input, error);
}
bool VisualScriptRuntime::RequestState(const VisualScriptGraph& graph, const std::string& id,
                                       float priority, std::string& error) {
    if (!std::isfinite(priority) || priority < 0 || priority > 1000) {
        error = "状態遷移の優先度は0〜1000です。";
        return false;
    }
    const auto* state = ResolveState(graph, id);
    if (!state) {
        error = "状態が見つかりません: " + id;
        return false;
    }
    if (stateFailed_ || !stateStarted_) {
        error = "状態管理は実行開始後に使用してください。";
        return false;
    }
    if (pendingState_.empty() || priority > pendingStatePriority_) {
        pendingState_ = state->stringValue;
        pendingStatePriority_ = priority;
    }
    error.clear();
    return true;
}
bool VisualScriptRuntime::IsCurrentState(const VisualScriptGraph& graph,
                                         const std::string& id) const {
    const auto* node = ResolveState(graph, id);
    return node && !currentState_.empty() && node->stringValue == currentState_;
}
bool VisualScriptRuntime::FlushStateChanges(const VisualScriptGraph& graph, GameObject& owner,
                                            InputManager* input, std::string& error) {
    if (stateFailed_)
        return false;
    if (!stateStarted_)
        return StartStateMachine(graph, owner, input, error);
    if (stateChanging_)
        return true;
    struct Guard {
        bool& flag;
        ~Guard() {
            flag = false;
        }
    } guard{stateChanging_};
    stateChanging_ = true;
    for (int change = 0; !pendingState_.empty(); ++change) {
        if (change >= 16) {
            stateFailed_ = true;
            pendingState_.clear();
            pendingStatePriority_ = -1;
            error = "1回の状態遷移上限（16）を超えました。開始・終了の循環を確認してください。";
            ReportRuntimeError(owner, error, VisualScriptNodeType::EventState, currentState_);
            return false;
        }
        const auto next = pendingState_;
        pendingState_.clear();
        pendingStatePriority_ = -1;
        const auto* target = ResolveState(graph, next);
        if (!target) {
            error = "遷移先の状態が削除されました: " + next;
            ReportRuntimeError(owner, error, VisualScriptNodeType::EventState, next);
            return false;
        }
        if (next == currentState_)
            continue;
        if (!currentState_.empty() && !ExecuteEvent(graph, VisualScriptNodeType::EventState, owner,
                                                    input, 0, error, nullptr, currentState_, 2))
            return false;
        if (owner.IsPendingDestroy() || !owner.IsActiveInHierarchy() || !stateStarted_) {
            StopStateMachine();
            return true;
        }
        std::erase_if(timers_, [](const auto& item) { return item.second.stateEpoch != 0; });
        currentState_ = next;
        stateTime_ = 0;
        ++stateEpoch_;
        if (auto* motor = owner.GetComponent<CharacterMotorComponent>())
            motor->SetStateControlLock(this, !target->boolValue);
        if (!ExecuteEvent(graph, VisualScriptNodeType::EventState, owner, input, 0, error, nullptr,
                          next, 0))
            return false;
        if (owner.IsPendingDestroy() || !owner.IsActiveInHierarchy() || !stateStarted_) {
            StopStateMachine();
            return true;
        }
    }
    return true;
}
bool VisualScriptRuntime::UpdateStateMachine(const VisualScriptGraph& graph, GameObject& owner,
                                             InputManager* input, float dt, std::string& error) {
    if (!FlushStateChanges(graph, owner, input, error))
        return false;
    if (currentState_.empty())
        return true;
    const auto* state = ResolveState(graph, currentState_);
    if (!state) {
        error = "現在の状態が見つかりません。再生し直してください。";
        ReportRuntimeError(owner, error, VisualScriptNodeType::EventState, currentState_);
        return false;
    }
    stateTime_ += dt;
    if (auto* motor = owner.GetComponent<CharacterMotorComponent>())
        motor->SetStateControlLock(this, !state->boolValue);
    if (!ExecuteEvent(graph, VisualScriptNodeType::EventState, owner, input, dt, error, nullptr,
                      currentState_, 1))
        return false;
    return FlushStateChanges(graph, owner, input, error);
}
