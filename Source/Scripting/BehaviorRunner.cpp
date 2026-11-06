#include "BehaviorRunner.h"
#include "AssetManager.h"
#include "CameraComponent.h"
#include "CharacterMotorComponent.h"
#include "GameObject.h"
#include "Scene.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptParameters.h"
#include "VisualScriptRuntime.h"
#include <algorithm>
#include <atomic>
#include <cmath>
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using K = BehaviorParameter::Kind;
using J = Behaviors::Json;
namespace {
std::atomic<uint64_t> nextInstance{1};
}
struct BehaviorRunner::Instance {
    uint64_t id = 0;
    int node = 0;
    BehaviorDefinition definition;
    VisualScriptGraph graph;
    std::unique_ptr<VisualScriptRuntime> runtime;
    float elapsed = 0, endingTime = 0;
    bool ending = false;
    std::string revision;
    uint64_t lastTrace = 0, lastError = 0;
};
BehaviorRunner::BehaviorRunner(VisualScriptRuntime &runtime) : parent_(runtime) {}
BehaviorRunner::~BehaviorRunner() { CancelAll(); }
const BehaviorDefinition *BehaviorRunner::Definition(const VisualScriptGraph &document,
                                                     const VisualScriptNode &call,
                                                     GameObject &owner, std::string &error) {
    if (requests_.size() >= 128 && !requests_.contains(call.id)) {
        error = "目的別ノード数が上限です。";
        return nullptr;
    }
    auto &r = requests_[call.id];
    if (r.definition.id.empty() || r.call.behaviorId != call.behaviorId ||
        r.call.behaviorAsset != call.behaviorAsset) {
        if (!Behaviors::Resolve(document, call,
                                owner.GetScene() ? owner.GetScene()->GetAssetManager() : nullptr,
                                r.definition, error))
            return nullptr;
        Behaviors::Synchronize(r.definition);
        r.call = call;
    }
    return &r.definition;
}
bool BehaviorRunner::Observe(const VisualScriptGraph &document, const VisualScriptNode &call,
                             GameObject &owner, bool condition,
                             const std::map<std::string, J> &values, std::string &error) {
    if (parent_.behaviorDepth_ >= 16) {
        error = "目的別処理の呼び出し深度が16を超えました。循環参照を確認してください。";
        return false;
    }
    if (requests_.size() >= 128 && !requests_.contains(call.id)) {
        error = "目的別処理の呼び出し数が上限です。";
        return false;
    }
    auto &r = requests_[call.id];
    if (r.definition.id.empty() || r.call.behaviorId != call.behaviorId ||
        r.call.behaviorAsset != call.behaviorAsset) {
        if (!Behaviors::Resolve(document, call,
                                owner.GetScene() ? owner.GetScene()->GetAssetManager() : nullptr,
                                r.definition, error))
            return false;
        Behaviors::Synchronize(r.definition);
        const auto issues = VisualScriptAuthoring::Validate(r.definition.graph);
        if (!issues.empty()) {
            error = issues.front();
            return false;
        }
    }
    r.call = call;
    r.condition = condition;
    r.values = values;
    r.pending = true;
    auto &status = status_[call.id];
    status.nodeId = call.id;
    status.definitionId = call.behaviorId;
    status.asset = call.behaviorAsset;
    return true;
}
void BehaviorRunner::Abort(Instance &i, bool runGraph) {
    i.runtime->CancelTimers();
    if (runGraph && owner_ && !owner_->IsPendingDestroy() && owner_->IsActiveInHierarchy()) {
        std::string ignored;
        i.runtime->ExecuteEvent(i.graph, N::EventBehaviorCancel, *owner_, input_, 0, ignored);
    }
    i.runtime->CancelTimers();
    i.runtime->StopBehaviors();
    i.runtime->CleanupOwnedResources(0);
    i.runtime->StopAudio();
}
void BehaviorRunner::CancelAll(bool runGraph) {
    for (auto &[node, i] : instances_) {
        Abort(*i, runGraph);
        auto &s = status_[node];
        s.state = "中断";
        s.reason = "オブジェクト・スクリプトの終了";
    }
    instances_.clear();
    requests_.clear();
    owner_ = nullptr;
    input_ = nullptr;
}
bool BehaviorRunner::ApplyInputs(Instance &i, const Request &r, GameObject &owner, bool initial,
                                 std::string &error) {
    for (const auto &p : i.definition.parameters) {
        if (!initial && (p.kind == K::GameObject || p.kind == K::Asset))
            continue;
        J value = p.defaultValue;
        const auto v = r.values.find(p.id);
        if (v != r.values.end()) {
            std::string warning;
            if (Behaviors::ValidateValue(p, v->second, warning))
                value = v->second;
            else
                status_[i.node].warnings.push_back(warning);
        }
        if (p.kind == K::GameObject && value.number == 0) {
            if (p.role == "self")
                value = VisualScriptJson::Number(static_cast<double>(owner.GetId()));
            else if (p.role == "camera" && owner.GetScene())
                for (const auto &o : owner.GetScene()->GetGameObjects())
                    if (o->IsActiveInHierarchy())
                        if (auto *c = o->GetComponent<CameraComponent>(); c && c->IsEnabled()) {
                            value = VisualScriptJson::Number(static_cast<double>(o->GetId()));
                            break;
                        }
        }
        if (p.kind == K::GameObject && value.number != 0 &&
            (!owner.GetScene() ||
             !owner.GetScene()->FindGameObject(static_cast<uint64_t>(value.number)))) {
            error = "対象「" + p.name + "」が見つかりません。";
            return false;
        }
        if (p.kind == K::Asset && p.role == "audio" && owner.GetScene() &&
            owner.GetScene()->GetAssetManager()) {
            const auto path = owner.GetScene()->GetAssetManager()->GetAssetPath(value.string);
            if (!path.empty())
                value = VisualScriptJson::String(path);
        }
        for (const auto &binding : p.bindings) {
            auto *n = i.graph.FindNode(binding.node);
            if (!n || !VisualScriptAuthoring::SetParameter(*n, binding.field, value, error))
                return false;
        }
        if (Behaviors::HasPin(p)) {
            auto *variable = i.graph.FindVariableById(p.id);
            if (!variable) {
                error = "公開項目の内部変数がありません。";
                return false;
            }
            VisualScriptRuntime::Value supplied;
            supplied.type = Behaviors::PinType(p);
            if (p.kind == K::Float)
                supplied.number = static_cast<float>(value.number);
            else if (p.kind == K::Boolean)
                supplied.boolean = value.boolean;
            else if (p.kind == K::GameObject) {
                supplied.objectId = static_cast<uint64_t>(value.number);
                supplied.gameObject = owner.GetScene()
                                          ? owner.GetScene()->FindGameObject(supplied.objectId)
                                          : nullptr;
            } else
                supplied.vector = {static_cast<float>(value.array[0].number),
                                   static_cast<float>(value.array[1].number),
                                   static_cast<float>(value.array[2].number)};
            i.runtime->variables_[variable->name] = supplied;
        }
    }
    return true;
}
bool BehaviorRunner::TickInstance(Instance &i, GameObject &owner, InputManager *input, float dt,
                                  std::string &error) {
    i.runtime->functionBreakpoints_ = parent_.functionBreakpoints_;
    i.elapsed += dt;
    i.runtime->behaviorElapsed_ = i.elapsed;
    if (!i.runtime->Tick(i.graph, owner, input, dt, error))
        return false;
    if (!i.ending && !i.runtime->behaviorComplete_)
        if (!i.runtime->ExecuteEvent(i.graph, N::EventBehaviorUpdate, owner, input, dt, error))
            return false;
    if (!i.runtime->UpdateBehaviors(i.graph, owner, input, dt, error))
        return false;
    return true;
}
bool BehaviorRunner::Tick(const VisualScriptGraph &document, GameObject &owner, InputManager *input,
                          float dt, std::string &error) {
    if (!std::isfinite(dt) || dt < 0) {
        error = "目的別処理の更新時間が不正です。";
        return false;
    }
    owner_ = &owner;
    input_ = input;
    std::vector<int> cancelled;
    for (auto &[node, r] : requests_) {
        auto &status = status_[node];
        bool started = false;
        bool active = r.pending && r.condition;
        auto *motor = owner.GetComponent<CharacterMotorComponent>();
        if (r.pending && r.call.behaviorCondition != 0) {
            active = r.call.behaviorCondition == 4 ||
                     (motor && motor->IsEnabled() &&
                      (r.call.behaviorCondition == 1   ? motor->GetState().sprinting
                       : r.call.behaviorCondition == 2 ? motor->GetState().moving
                                                       : motor->GetState().grounded));
        }
        auto found = instances_.find(node);
        if (!active)
            r.completedLatch = false;
        const bool trigger = r.pending && active && !r.completedLatch;
        if (trigger && found != instances_.end() && found->second->ending) {
            Abort(*found->second, true);
            instances_.erase(found);
            found = instances_.end();
        }
        const bool repeat = trigger && !r.definition.whileCondition && found != instances_.end();
        if (repeat && r.call.behaviorRepeat == 0) {
            Abort(*found->second, true);
            instances_.erase(found);
            found = instances_.end();
            cancelled.push_back(node);
        }
        if (repeat && r.call.behaviorRepeat == 2) {
            // Extend owned Delay waits, preserving the active effect and captured values.
            double extension = 0;
            for (const auto &p : r.definition.parameters)
                if (p.unit == "秒" && p.id == "duration") {
                    auto v = r.values.find(p.id);
                    extension = v == r.values.end() ? p.defaultValue.number : v->second.number;
                }
            if (extension > 0 && extension <= 86400)
                for (auto &[id, t] : found->second->runtime->timers_) {
                    (void)id;
                    if (t.delay)
                        t.remaining = (std::min)(86400.0, t.remaining + extension);
                }
        }
        if (found == instances_.end() && trigger) {
            started = true;
            status.warnings.clear();
            auto i = std::make_unique<Instance>();
            i->id = nextInstance.fetch_add(1);
            i->node = node;
            i->definition = r.definition;
            i->graph = i->definition.graph;
            // Bodies retain ordinary functions and can invoke other local behaviors without sharing
            // state.
            i->graph.GetBehaviors() = document.GetBehaviors();
            i->graph.GetFunctions() = document.GetFunctions();
            i->runtime = std::make_unique<VisualScriptRuntime>();
            i->runtime->ResetVariables(i->graph);
            i->runtime->behaviorGraphId_ = i->definition.id;
            i->runtime->behaviorDebugSync_ = [this, live = i.get()] {
                parent_.ImportBehaviorDiagnostics(*live->runtime, live->node, live->id,
                                                  live->definition.name, live->lastTrace,
                                                  live->lastError);
                if (parent_.behaviorDebugSync_)
                    parent_.behaviorDebugSync_();
            };
            i->runtime->behaviorDepth_ = parent_.behaviorDepth_ + 1;
            i->runtime->nextFunctionCallId_ = i->id << 32;
            i->runtime->behaviorInstanceId_ = i->id;
            i->runtime->postNamespace_ = "behavior." + std::to_string(parent_.resourceScopeId_) +
                                         "." + std::to_string(node) + ".";
            i->runtime->SetTraceEnabled(parent_.IsTraceEnabled());
            i->runtime->SetPreviewMode(parent_.IsPreviewMode());
            if(parent_.IsSimulationPreview())i->runtime->SetSimulationPreview(true);
            for (const auto &[graphId, points] : parent_.GetFunctionBreakpoints())
                for (int id : points)
                    i->runtime->SetBreakpoint(id, true, graphId);
            if (!ApplyInputs(*i, r, owner, true, error))
                return false;
            for (const auto &[id, v] : r.call.behaviorOverrides) {
                (void)v;
                if (std::none_of(i->definition.parameters.begin(), i->definition.parameters.end(),
                                 [&](const auto &p) { return p.id == id; }))
                    status.warnings.push_back("未適用の設定を保持しています: " + id);
            }
            status.instanceId = i->id;
            status.elapsed = 0;
            status.state = "実行中";
            status.reason = "開始条件を満たしました。";
            found = instances_.emplace(node, std::move(i)).first;
            if (!found->second->runtime->ExecuteEvent(found->second->graph, N::EventBehaviorBegin,
                                                      owner, input, 0, error)) {
                parent_.ImportBehaviorDiagnostics(*found->second->runtime, node, found->second->id,
                                                  found->second->definition.name,
                                                  found->second->lastTrace,
                                                  found->second->lastError);
                Abort(*found->second, true);
                instances_.erase(found);
                status.state = "エラー";
                status.reason = error;
                return false;
            }
        }
        r.pending = false;
        if (found == instances_.end()) {
            status.state = "待機中";
            status.reason = r.call.behaviorCondition == 1 ? (motor && !motor->GetState().moving
                                                                 ? "プレイヤーが移動していません。"
                                                                 : "スプリントしていません。")
                                                          : "開始条件を満たしていません。";
            continue;
        }
        auto &i = *found->second;
        if ((r.definition.whileCondition && !active) || i.runtime->behaviorComplete_) {
            if (!i.ending) {
                i.runtime->CancelTimers();
                i.runtime->behaviorComplete_ = false;
                i.ending = true;
                if (!i.runtime->ExecuteEvent(i.graph, N::EventBehaviorEnd, owner, input, 0,
                                             error)) {
                    parent_.ImportBehaviorDiagnostics(*i.runtime, node, i.id, i.definition.name,
                                                      i.lastTrace, i.lastError);
                    Abort(i, true);
                    instances_.erase(found);
                    status.state = "エラー";
                    status.reason = error;
                    return false;
                }
            }
        }
        if (!started && !i.ending && r.definition.whileCondition)
            if (!ApplyInputs(i, r, owner, false, error)) {
                Abort(i, true);
                instances_.erase(found);
                return false;
            }
        if (!TickInstance(i, owner, input, started ? 0.f : dt, error)) {
            parent_.ImportBehaviorDiagnostics(*i.runtime, node, i.id, i.definition.name,
                                              i.lastTrace, i.lastError);
            Abort(i, true);
            instances_.erase(found);
            status.state = "エラー";
            status.reason = error;
            return false;
        }
        if (!i.ending && i.runtime->behaviorComplete_) {
            if (r.definition.whileCondition && active)
                r.completedLatch = true;
            i.runtime->CancelTimers();
            i.runtime->behaviorComplete_ = false;
            i.ending = true;
            if (!i.runtime->ExecuteEvent(i.graph, N::EventBehaviorEnd, owner, input, 0, error)) {
                parent_.ImportBehaviorDiagnostics(*i.runtime, node, i.id, i.definition.name,
                                                  i.lastTrace, i.lastError);
                Abort(i, true);
                instances_.erase(found);
                status.state = "エラー";
                status.reason = error;
                return false;
            }
        }
        parent_.ImportBehaviorDiagnostics(*i.runtime, node, i.id, i.definition.name, i.lastTrace,
                                          i.lastError);
        status.elapsed = i.elapsed;
        status.state = i.ending ? "終了中" : "実行中";
        status.reason = i.ending ? "開始条件が解除されたか、処理が完了しました。"
                                 : "開始条件を満たしています。";
        if (i.ending) {
            i.endingTime += dt;
            if ((i.runtime->timers_.empty() &&
                 (!i.runtime->behaviors_ || !i.runtime->behaviors_->HasActive())) ||
                i.runtime->behaviorComplete_ || i.endingTime > 30) {
                i.runtime->CancelTimers();
                i.runtime->CleanupOwnedResources(-1);
                i.runtime->StopAudio();
                instances_.erase(found);
                status.state = "完了";
                status.reason = "所有する演出を解除しました。";
                if (const auto *call = document.FindNode(node)) {
                    int budget = VisualScriptRuntime::kMaximumNodesPerEvent;
                    if (!parent_.ExecuteOutput(document, call->id, 1, owner, input, dt, budget,
                                               error))
                        return false;
                }
            }
        }
    }
    for (int node : cancelled)
        if (const auto *call = document.FindNode(node)) {
            int budget = VisualScriptRuntime::kMaximumNodesPerEvent;
            if (!parent_.ExecuteOutput(document, call->id, 2, owner, input, dt, budget, error))
                return false;
        }
    return true;
}

void BehaviorRunner::Visit(const std::function<void(const BehaviorDefinition &, int, uint64_t,
                                                    const VisualScriptRuntime &)> &visitor) const {
    for (const auto &[node, instance] : instances_)
        visitor(instance->definition, node, instance->id, *instance->runtime);
}

bool BehaviorRunner::HasActive() const {
    if (!instances_.empty())
        return true;
    return std::any_of(requests_.begin(), requests_.end(),
                       [](const auto &request) { return request.second.pending; });
}

void BehaviorRunner::VisitMutable(const std::function<void(VisualScriptRuntime&)>& visitor){for(auto& [node,instance]:instances_){(void)node;visitor(*instance->runtime);}}
