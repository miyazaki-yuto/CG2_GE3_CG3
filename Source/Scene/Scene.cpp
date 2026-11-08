#include "Source/Rendering/PostEffectPlayer.h"
#include "ModelRendererComponent.h"
#include "Model.h"
#include "Source/Rendering/RenderDevice.h"
#include "Scene.h"
#include "TeamWorkspace.h"
#include "CharacterMotorComponent.h"
#include "PlayerCameraRig.h"


#include "ColliderComponent.h"
#include "RendererComponent.h"
#include "LightComponent.h"
#include "RigidbodyComponent.h"
#include "VisualScriptComponent.h"
#include "NativeScriptComponent.h"
#include "UIElementComponent.h"
#include "CameraComponent.h"
#include "InputManager.h"
#include "AudioManager.h"
#include <Windows.h>
#include <exception>
#include <stdexcept>
#include <unordered_map>

#include <algorithm>
#include <limits>
#include <functional>
#include <map>
#include <set>
#include <cmath>
#include <utility>

namespace {

std::vector<EngineAPI::NativeScriptComponent*> NativeScripts(GameObject* object) {
    std::vector<EngineAPI::NativeScriptComponent*> scripts;
    if (object != nullptr) {
        for (const auto& component : object->GetComponents()) {
            if (auto* script = dynamic_cast<EngineAPI::NativeScriptComponent*>(component.get())) { scripts.push_back(script); }
        }
    }
    return scripts;
}
bool NativeReceiver(const EngineAPI::NativeScriptComponent* script) {
    return script->IsEnabled() && script->IsAvailable() && !script->IsFaulted();
}
bool HasNativeReceiver(GameObject* object) {
    for (const auto* script : NativeScripts(object)) { if (NativeReceiver(script)) { return true; } }
    return false;
}

bool OverlapsOnYZ(
    const ColliderComponent::WorldAabb& left,
    const ColliderComponent::WorldAabb& right) {
    return left.minimum.y <= right.maximum.y &&
        left.maximum.y >= right.minimum.y &&
        left.minimum.z <= right.maximum.z &&
        left.maximum.z >= right.minimum.z;
}

} // namespace

// A dedicated Windows fiber keeps recursive node evaluation, Sequence branches,
// collision callbacks and component iteration intact. Cancellation cooperatively
// unwinds C++ scopes before the fiber's stack is released.
namespace {
struct DebugFrameCancelled {};
struct DebugCallerFiber {
    bool converted = false;
    void* Get() {
        if (IsThreadAFiber()) { return GetCurrentFiber(); }
        void* fiber = ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH);
        if (fiber == nullptr) { throw std::runtime_error("Cannot initialize script debugger fiber."); }
        converted = true;
        return fiber;
    }
    ~DebugCallerFiber() { if (converted && IsThreadAFiber()) { ConvertFiberToThread(); } }
};
thread_local DebugCallerFiber debugCaller;
}
struct Scene::DebugFrame {
    void* fiber = nullptr;
    void* caller = nullptr;
    bool pending = false;
    bool executing = false;
    bool cancelling = false;
    float delta = 0.0f;
    std::exception_ptr failure;
    std::map<InputManager*, InputManager::FrameState> input;
    ~DebugFrame() { if (fiber != nullptr) { DeleteFiber(fiber); } }
};

Scene::Scene(std::string name)
    : name_(std::move(name)) {
#ifdef USE_IMGUI
    gameSession_->SetDebuggerEnabled(true);
#endif
}

Scene::~Scene() {
    Clear();
}

GameObject& Scene::CreateGameObject(const std::string& name) {
    auto gameObject = std::make_unique<GameObject>(
        this, nextGameObjectId_++, name);
    GameObject& result = *gameObject;
    gameObjects_.push_back(std::move(gameObject));
    return result;
}

GameObject* Scene::CreateGameObjectWithId(
    GameObject::Id id,
    const std::string& name) {
    if (id == 0 || FindGameObject(id) != nullptr) {
        return nullptr;
    }

    auto gameObject = std::make_unique<GameObject>(this, id, name);
    GameObject* result = gameObject.get();
    gameObjects_.push_back(std::move(gameObject));
    if (id >= nextGameObjectId_) {
        nextGameObjectId_ = id + 1;
    }
    return result;
}

void Scene::DestroyGameObject(GameObject& gameObject) {
    if (gameObject.GetScene() != this) {
        return;
    }
    // その場でvectorから消すとComponent更新ループが壊れるため、フレーム末尾まで待つ
    gameObject.MarkForDestroy();
}

void Scene::DestroyGameObject(GameObject::Id id) {
    if (GameObject* gameObject = FindGameObject(id)) {
        DestroyGameObject(*gameObject);
    }
}

void Scene::DestroyGameObjectImmediate(GameObject& gameObject) {
    CancelDebugFrame();
    if (gameObject.GetScene() != this) {
        return;
    }
    gameObject.MarkForDestroy();
    RemoveDestroyedGameObjects();
}

GameObject* Scene::AppendHierarchy(
    Scene&& sourceScene,
    GameObject::Id sourceRootId,
    GameObject* parent,
    GameObject::Id forcedRootId) {
    GameObject* sourceRoot = sourceScene.FindGameObject(sourceRootId);
    if (sourceRoot == nullptr || sourceRoot->GetParent() != nullptr ||
        (parent != nullptr && parent->GetScene() != this) ||
        (forcedRootId != 0 && FindGameObject(forcedRootId) != nullptr)) {
        return nullptr;
    }

    std::unordered_map<uint64_t, uint64_t> referenceIds;
    // unique_ptrを移動してもGameObject本体のアドレスは変化しない。
    // そのため、階層内のparent/childrenポインタはそのまま利用できる
    for (const std::unique_ptr<GameObject>& gameObject :
        sourceScene.gameObjects_) {
        const auto oldId = gameObject->id_;
        if (gameObject.get() == sourceRoot && forcedRootId != 0) {
            gameObject->id_ = forcedRootId;
        } else {
            if (nextGameObjectId_ == forcedRootId) {
                ++nextGameObjectId_;
            }
            gameObject->id_ = nextGameObjectId_++;
        }
        gameObject->SetAuthoringId(TeamWorkspace::NewIdentity());
        referenceIds[oldId] = gameObject->id_;
        gameObject->scene_ = this;
    }
    for (const auto& object : sourceScene.gameObjects_) {
        if (auto* script = object->GetComponent<VisualScriptComponent>()) {
            script->RemapObjectReferences(referenceIds);
        }
        if(auto* motor=object->GetComponent<CharacterMotorComponent>())motor->Remap(referenceIds);
        if(auto* rig=object->GetComponent<PlayerCameraRig>())rig->Remap(referenceIds);
        for (auto* script : NativeScripts(object.get())) { script->GetProperties().RemapObjectReferences(referenceIds); }
    }
    if (forcedRootId >= nextGameObjectId_) {
        nextGameObjectId_ = forcedRootId + 1;
    }

    for (std::unique_ptr<GameObject>& gameObject :
        sourceScene.gameObjects_) {
        gameObjects_.push_back(std::move(gameObject));
    }
    sourceScene.gameObjects_.clear();
    sourceScene.nextGameObjectId_ = 1;

    if (!sourceRoot->SetParent(parent, false)) {
        // ここへ到達するのはparentの検証漏れがある場合だけ。
        DestroyGameObjectImmediate(*sourceRoot);
        return nullptr;
    }
    return sourceRoot;
}

GameObject* Scene::FindGameObject(GameObject::Id id) const {
    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        if (gameObject->GetId() == id && !gameObject->IsPendingDestroy()) {
            return gameObject.get();
        }
    }
    return nullptr;
}

GameObject* Scene::FindGameObject(const std::string& name) const {
    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        if (gameObject->GetName() == name && !gameObject->IsPendingDestroy()) {
            return gameObject.get();
        }
    }
    return nullptr;
}

bool Scene::QueueScriptEvent(GameObject::Id target, GameObject::Id sender, const std::string& name, float value, std::string& error) {
    if (name.empty() || name.size() > 128 || !std::isfinite(value)) { error = "イベント名または値が不正です。"; return false; }
    GameObject* object = FindGameObject(target);
    if (object == nullptr || !object->IsActiveInHierarchy()) { error = "送信先が存在しないか無効です。"; return false; }
    auto* script = object->GetComponent<VisualScriptComponent>();
    bool found = HasNativeReceiver(object);
    if (script != nullptr && script->IsEnabled()) {
        for (const auto& node : script->GetGraph().GetNodes()) {
            if ((node.type == VisualScriptNodeType::EventCustom && node.stringValue == name) || name==VisualScriptGraph::CharacterEventName(node.type)) { found = true; break; }
        }
    }
    if (!found) { error = "送信先に有効な受信スクリプト/イベントがありません: " + name; return false; }
    if (scriptEvents_.size() >= 128) { error = "イベント待機数の上限 (128) に達しました。"; return false; }
    scriptEvents_.push_back({target, sender, name, value}); error.clear(); return true;
}

void Scene::QueueAnimationFinished(GameObject::Id owner, const std::string& clip,
                                   uint64_t requestId, bool transition) {
    GameObject* object = FindGameObject(owner);
    auto* script = object != nullptr ? object->GetComponent<VisualScriptComponent>() : nullptr;
    if (object == nullptr || !object->IsActiveInHierarchy() || ((script == nullptr || !script->IsEnabled()) && !HasNativeReceiver(object))) { return; }
    if (scriptEvents_.size() >= 128) {
        if (script != nullptr) { script->SetRuntimeError("アニメーション終了イベントの待機上限に達しました。", VisualScriptNodeType::EventAnimationFinished, clip); }
        for (auto* native : NativeScripts(object)) { native->SetRuntimeError("Animation event queue limit exceeded."); }
        return;
    }
    scriptEvents_.push_back(
        {owner, owner, clip, static_cast<float>(requestId), true, false, requestId, transition});
}

void Scene::DispatchScriptEvents() {
    std::deque<ScriptEvent> deferred;
    size_t count = 0;
    while (!scriptEvents_.empty() && count++ < 128) {
        ScriptEvent event = std::move(scriptEvents_.front());
        scriptEvents_.pop_front();
        if(!event.eventGuid.empty()){if(!DispatchTyped(event))deferred.push_back(std::move(event));continue;}
        GameObject* object = FindGameObject(event.target);
        if (object == nullptr || !object->IsActiveInHierarchy()) { continue; }
        if (event.animationRequestId) {
            auto* renderer = object->GetComponent<ModelRendererComponent>();
            if (!renderer || !renderer->IsEnabled() ||
                renderer->GetAnimationRequestId() != event.animationRequestId)
                continue;
        }
        auto* script = object->GetComponent<VisualScriptComponent>();
        const auto natives = NativeScripts(object);
        const bool visual = script != nullptr && script->IsEnabled();
        bool waiting = visual && !script->HasStarted();
        for (const auto* native : natives) { waiting = waiting || (NativeReceiver(native) && !native->HasStarted()); }
        // Defer the entire broadcast so one recipient cannot receive it twice.
        if (waiting) { deferred.push_back(std::move(event)); continue; }
        if (visual) {
            if (event.uiHover) { script->ReceiveUIHover(event.value > 0.5f);
            } else if (event.buttonClick) { script->ReceiveButtonClick(event.name);
            } else if (event.animationFinished) {
                script->ReceiveAnimationFinished(event.name, event.animationRequestId,
                                                 event.animationTransition);
            } else {
                script->ReceiveCustomEvent(event.name, event.value, FindGameObject(event.sender));
            }
        }
        for (auto* native : natives) {
            if (!NativeReceiver(native) || object->IsPendingDestroy()) { continue; }
            if (event.uiHover) { native->ReceiveCustomEvent(event.value > 0.5f ? "UI.HoverEnter" : "UI.HoverExit", 0.0f, object);
            } else if (event.buttonClick) { native->ReceiveButtonClick(event.name);
            } else if (event.animationFinished) {
                auto* renderer = object->GetComponent<ModelRendererComponent>();
                if (event.animationRequestId &&
                    (!renderer || renderer->GetAnimationRequestId() != event.animationRequestId))
                    continue;
                if (event.animationTransition)
                    native->ReceiveCustomEvent("Animation.TransitionFinished", event.value, object);
                else
                    native->ReceiveAnimationFinished(event.name);
            } else {
                native->ReceiveCustomEvent(event.name, event.value, FindGameObject(event.sender));
            }
        }
    }
    for (const auto& event : scriptEvents_) {
        if(!event.eventGuid.empty())TypedResult(event,"Limit","1フレームの配信上限を超えました。");
        if (auto* object = FindGameObject(event.target)) {
            if (auto* script = object->GetComponent<VisualScriptComponent>()) {
                script->SetRuntimeError("1フレームのイベント上限 (128) を超えました。循環送信を確認してください。", event.animationFinished ? VisualScriptNodeType::EventAnimationFinished : event.buttonClick ? VisualScriptNodeType::EventButtonClick : VisualScriptNodeType::EventCustom, event.name);
            }
            for (auto* native : NativeScripts(object)) { native->SetRuntimeError("Per-frame event limit (128) exceeded."); }
        }
    }
    scriptEvents_ = std::move(deferred);
}

bool Scene::HasPendingDebugFrame() const { return debugFrame_ != nullptr && debugFrame_->pending; }
bool Scene::ShouldBeginRuntimeFrame() const {
    return runtimeUpdateEnabled_ && !(gameSession_ && gameSession_->Transition().Active()) &&
           !HasPendingDebugFrame() &&
           (gameSession_ == nullptr || !gameSession_->IsPaused() ||
            gameSession_->HasDebugCommand());
}
void __stdcall Scene::DebugFiberEntry(void* context) {
    auto& scene = *static_cast<Scene*>(context);
    auto& frame = *scene.debugFrame_;
    for (;;) {
        try { scene.UpdateRuntimeFrame(frame.delta); }
        catch (const DebugFrameCancelled&) { }
        catch (...) { frame.failure = std::current_exception(); }
        frame.pending = false;
        frame.executing = false;
        SwitchToFiber(frame.caller);
    }
}
void Scene::DebugNodeBoundary(GameObject& owner, int nodeId, bool breakpoint, const std::string& graphId, int callDepth) {
    if (debugFrame_ == nullptr || !debugFrame_->executing || gameSession_ == nullptr) { return; }
    auto& session = *gameSession_;
    if (session.ShouldStopBeforeNode(breakpoint,callDepth)) {
        session.StopDebug(breakpoint ? GameSession::DebugStopReason::Breakpoint : GameSession::DebugStopReason::Node,
            owner.GetId(), nodeId, graphId, callDepth);
        debugFrame_->executing = false;
        SwitchToFiber(debugFrame_->caller);
        debugFrame_->executing = true;
        if (debugFrame_->cancelling) { throw DebugFrameCancelled{}; }
    }
    session.EnterDebugNode();
}
void Scene::CancelDebugFrame() {
    if (debugFrame_ == nullptr || debugFrame_->executing) { return; }
    if (debugFrame_->pending) {
        debugFrame_->cancelling = true;
        debugFrame_->caller = debugCaller.Get();
        SwitchToFiber(debugFrame_->fiber);
    }
    debugFrame_.reset();
}
void Scene::SetRuntimeUpdateEnabled(bool enabled){runtimeUpdateEnabled_=enabled;if(!enabled)for(const auto& o:gameObjects_)if(auto* rig=o->GetComponent<PlayerCameraRig>())rig->ReleasePointer();}
void Scene::Update(float deltaTime) {
    if (gameSession_ && gameSession_->Transition().Initializing())
        deltaTime = 0;
    if (gameSession_ && gameSession_->Transition().Active() &&
        !gameSession_->Transition().Initializing()) {
        pressedUI_ = 0;
        return;
    }
    if (!runtimeUpdateEnabled_) { return; }
    if (gameSession_ == nullptr || !gameSession_->IsDebuggerEnabled()) { UpdateRuntimeFrame(deltaTime); return; }
    auto& session = *gameSession_;
    if (session.IsPaused() && !session.HasDebugCommand()) {
        for(const auto& object:gameObjects_)if(auto* script=object->GetComponent<VisualScriptComponent>())script->ReleaseGraphPointer();
        for(const auto& object:gameObjects_)if(auto* rig=object->GetComponent<PlayerCameraRig>())rig->ReleasePointer();
        if (audioManager_ != nullptr) { audioManager_->SetPlaybackPaused(true); }
        return;
    }
    session.BeginDebugCommand();
    if (debugFrame_ == nullptr) {
        debugFrame_ = std::make_unique<DebugFrame>();
        debugFrame_->fiber = CreateFiberEx(0, 8 * 1024 * 1024, FIBER_FLAG_FLOAT_SWITCH, &Scene::DebugFiberEntry, this);
        if (debugFrame_->fiber == nullptr) { debugFrame_.reset(); throw std::runtime_error("Cannot create script debugger fiber."); }
    }
    auto& frame = *debugFrame_;
    frame.caller = debugCaller.Get();
    if (!frame.pending) {
        frame.delta = session.GetDebugRunMode() == GameSession::DebugRunMode::Continue ? deltaTime : 1.0f / 60.0f;
        frame.input.clear();
        for (const auto& object : gameObjects_) {
            for (const auto& component : object->GetComponents()) {
                InputManager* input = nullptr;
                if (auto* script = dynamic_cast<VisualScriptComponent*>(component.get())) { input = script->GetInputManager(); }
                if (auto* native = dynamic_cast<EngineAPI::NativeScriptComponent*>(component.get())) { input = native->GetInputManager(); }
                if (auto* camera = dynamic_cast<CameraComponent*>(component.get())) { input = camera->GetInputManager(); }
                if (input != nullptr && !frame.input.contains(input)) { frame.input.emplace(input, input->CaptureFrameState()); }
            }
        }
        frame.pending = true;
    }
    std::map<InputManager*, InputManager::FrameState> liveInput;
    for (const auto& [input, snapshot] : frame.input) { liveInput.emplace(input, input->CaptureFrameState()); input->RestoreFrameState(snapshot); }
    frame.executing = true;
    SwitchToFiber(frame.fiber);
    for (const auto& [input, snapshot] : liveInput) { input->RestoreFrameState(snapshot); }
    if (!frame.pending) { frame.input.clear(); session.FinishDebugFrame(); }
    if(session.IsPaused())for(const auto& object:gameObjects_)if(auto* script=object->GetComponent<VisualScriptComponent>())script->ReleaseGraphPointer();
    if(session.IsPaused())for(const auto& object:gameObjects_)if(auto* rig=object->GetComponent<PlayerCameraRig>())rig->ReleasePointer();
    if (audioManager_ != nullptr) { audioManager_->SetPlaybackPaused(session.IsPaused()); }
    if (frame.failure != nullptr) { auto failure = std::exchange(frame.failure, nullptr); std::rethrow_exception(failure); }
}

void Scene::UpdateIsolated(float deltaTime){if(!isolatedSimulation_)return;for(const auto& object:gameObjects_)if(auto* script=object->GetComponent<VisualScriptComponent>())script->SetSimulationPreview(true);UpdateRuntimeFrame(deltaTime);}

void Scene::UpdateRuntimeFrame(float deltaTime) {
    // Edit Sceneへ誤ってUpdateを呼んでも、ComponentやVisual Scriptを動かさない。
    if (!runtimeUpdateEnabled_) {
        return;
    }
    bool frozen = false;
    if (gameSession_ != nullptr && !gameSession_->Transition().Initializing()) {
        deltaTime = gameSession_->AdvanceTime(deltaTime);
        frozen = gameSession_->IsGamePaused();
    }
    // The pause menu needs the mouse, and it comes back when the rig steps again.
    if (frozen && !wasFrozen_) {
        for (const auto& object : gameObjects_)
            if (auto* rig = object->GetComponent<PlayerCameraRig>()) rig->ReleasePointer();
    }
    wasFrozen_ = frozen;

    // All scripts, collisions and queued callbacks in this update share one frame.
    // GameSession preserves the counter across scene transitions.
    if (gameSession_ != nullptr) {
        gameSession_->AdvanceRuntimeFrame();
        gameSession_->shaderDelta = (std::max)(0.f, deltaTime);
        gameSession_->shaderTime += gameSession_->shaderDelta;
    }

    if (gameSession_ && gameSession_->Transition().Initializing()) {
        pressedUI_ = 0;
        const size_t count = gameObjects_.size();
        for (size_t index = 0; index < count; ++index)
            gameObjects_[index]->UpdateComponents(0, false, true);
        DispatchScriptEvents();
        for (const auto& object : gameObjects_)
            if (auto* script = object->GetComponent<VisualScriptComponent>();
                script && script->IsEnabled())
                script->FlushStateChanges();
        RemoveDestroyedGameObjects();
        bool ready = true;
        for (const auto& object : gameObjects_)
            if (object->IsActiveInHierarchy())
                for (const auto& component : object->GetComponents())
                    if (component->IsEnabled() && !component->HasStarted())
                        ready = false;
        if (ready)
            gameSession_->Transition().MarkInitialized();
        return;
    }

    if (postEffects_)
        postEffects_->Tick(deltaTime);

    // Update中に新しく生成されたGameObjectは次フレームから実行する。
    const size_t updateCount = gameObjects_.size();
    for (size_t index = 0; index < updateCount; ++index) {
        gameObjects_[index]->UpdateComponents(deltaTime, true);
    }

    const auto phase=[&](VisualScriptNodeType type){for(size_t i=0;i<updateCount;++i)if(auto* script=gameObjects_[i]->GetComponent<VisualScriptComponent>())script->RunControlPhase(type,deltaTime);};
    phase(VisualScriptNodeType::EventInputUpdate);
    beforePhysicsPhase_=true;
    phase(VisualScriptNodeType::EventBeforePhysics);
    beforePhysicsPhase_=false;
    // Paused, nothing moves: collisions would only repeat Stay events, and physics divides by time.
    if (!frozen) {
    for(size_t index=0;index<updateCount;++index)gameObjects_[index]->UpdateCharacterPhysics(deltaTime);
    ProcessCollisions();
    for(size_t index=0;index<updateCount;++index)if(auto* motor=gameObjects_[index]->GetComponent<CharacterMotorComponent>();motor&&motor->IsEnabled())motor->PostPhysics();
    }
    phase(VisualScriptNodeType::EventAfterPhysics);
    for(size_t index=0;index<updateCount;++index)
        if(auto* script=gameObjects_[index]->GetComponent<VisualScriptComponent>())script->UpdateBehaviors(deltaTime);

    for (size_t index = 0; index < updateCount; ++index)
        gameObjects_[index]->UpdateAnimationComponents(deltaTime);
    DispatchScriptEvents();
    for (size_t index = 0; index < updateCount; ++index)
        if (auto* script = gameObjects_[index]->GetComponent<VisualScriptComponent>())
            script->FlushStateChanges();
    if (!frozen) for(size_t index=0;index<updateCount;++index)if(auto* rig=gameObjects_[index]->GetComponent<PlayerCameraRig>();rig&&rig->IsEnabled()){if(gameObjects_[index]->IsActiveInHierarchy())rig->LateStep(deltaTime);else rig->OnDisable();}
    phase(VisualScriptNodeType::EventCameraUpdate);
    // Resolve follow cameras after gameplay and contact correction, independent of hierarchy order.
    if (!frozen) for (size_t index = 0; index < updateCount; ++index) gameObjects_[index]->UpdateCameraComponents(deltaTime);
    RemoveDestroyedGameObjects();
}

void Scene::DispatchCollision(
    ColliderComponent& source,
    ColliderComponent& other,
    CollisionEvent event) {
    GameObject* owner = source.GetOwner();
    if (owner == nullptr || owner->IsPendingDestroy()) {
        return;
    }
    dispatchingCollider_ = &source;
    const size_t componentCount = owner->GetComponents().size();
    for (size_t index = 0; index < componentCount; ++index) {
        Component* component = owner->GetComponents()[index].get();
        if (component == nullptr || !component->IsEnabled()) {
            continue;
        }
        switch (event) {
        case CollisionEvent::Enter:
            component->OnCollisionEnter(other);
            break;
        case CollisionEvent::Stay:
            component->OnCollisionStay(other);
            break;
        case CollisionEvent::Exit:
            component->OnCollisionExit(other);
            break;
        }
    }
    dispatchingCollider_ = nullptr;
}

void Scene::ProcessCollisions() {
    struct BroadPhaseProxy {
        ColliderComponent* collider = nullptr;
        ColliderComponent::WorldAabb bounds{};
    };
    struct CollisionRecord {
        ColliderComponent* left = nullptr;
        ColliderComponent* right = nullptr;
    };

    const auto margin = [](const ColliderComponent& c) {
        auto* m = c.GetOwner()->GetComponent<CharacterMotorComponent>();
        return m && m->UsesCapsuleMovement() ? m->settings.skinWidth + .001f : 0.f;
    };
    const auto contactWithSkin = [&](const ColliderComponent& a, const ColliderComponent& b,
                                     ColliderComponent::Contact& contact) {
        if (ColliderComponent::ComputeContact(a, b, contact))
            return true;
        for (bool flip : {false, true}) {
            const auto& c = flip ? b : a;
            const auto& other = flip ? a : b;
            const float skin = margin(c);
            if (skin <= 0)
                continue;
            auto capsule = c.GetWorldCapsule();
            capsule.radius += skin;
            CapsuleGeometry::Contact hit;
            if (CapsuleGeometry::Distance(capsule, other, hit) && hit.separation <= 0) {
                contact.normal = hit.normal * (flip ? 1.f : -1.f);
                contact.penetration = 0;
                return true;
            }
        }
        return false;
    };
    std::vector<BroadPhaseProxy> proxies;
    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        if (gameObject->IsPendingDestroy() ||
            !gameObject->IsActiveInHierarchy()) {
            continue;
        }
        for (const auto& component : gameObject->GetComponents()) {
            auto* collider = dynamic_cast<ColliderComponent*>(component.get());
            if (collider != nullptr) {
                collider->SetColliding(false);
            }
            if (collider != nullptr && collider->IsEnabled()) {
                auto bounds = collider->GetWorldAabb();
                const float skin = margin(*collider);
                bounds.minimum = bounds.minimum - Vector3{skin, skin, skin};
                bounds.maximum = bounds.maximum + Vector3{skin, skin, skin};
                proxies.push_back({collider, bounds});
            }
        }
    }

    // Sweep and Prune: X軸の最小値で並べ、X範囲が離れた組を候補から除外する。
    std::sort(
        proxies.begin(),
        proxies.end(),
        [](const BroadPhaseProxy& left, const BroadPhaseProxy& right) {
            return left.bounds.minimum.x < right.bounds.minimum.x;
        });

    lastColliderCount_ = proxies.size();
    lastBroadPhaseCandidateCount_ = 0;
    lastNarrowPhaseTestCount_ = 0;

    const auto pairOf = [](const ColliderComponent& a, const ColliderComponent& b) {
        return std::minmax(a.GetRuntimeId(), b.GetRuntimeId());
    };
    std::set<std::pair<uint64_t, uint64_t>> currentPairs;
    std::vector<CollisionRecord> collisions;
    std::vector<const BroadPhaseProxy*> active;
    for (BroadPhaseProxy& proxy : proxies) {
        std::erase_if(
            active,
            [&proxy](const BroadPhaseProxy* candidate) {
                return candidate->bounds.maximum.x <
                    proxy.bounds.minimum.x;
            });

        for (const BroadPhaseProxy* candidate : active) {
            if (!OverlapsOnYZ(candidate->bounds, proxy.bounds)) {
                continue;
            }
            // A body and its own attack range overlap all the time and that means nothing.
            if (candidate->collider->GetOwner() == proxy.collider->GetOwner()) {
                continue;
            }
            ++lastBroadPhaseCandidateCount_;
            ColliderComponent& left = *candidate->collider;
            ColliderComponent& right = *proxy.collider;
            ColliderComponent::Contact contact{};
            ++lastNarrowPhaseTestCount_;
            if (!contactWithSkin(left, right, contact)) {
                continue;
            }

            currentPairs.insert(pairOf(left, right));
            left.SetColliding(true);
            right.SetColliding(true);
            collisions.push_back({ &left, &right });
        }
        active.push_back(&proxy);
    }

    // 積み重なりでも安定しやすいよう、接触を数回反復して解決する。
    constexpr size_t kSolverIterations = 4;
    for (size_t iteration = 0; iteration < kSolverIterations; ++iteration) {
        for (const CollisionRecord& collision : collisions) {
            ColliderComponent::Contact contact{};
            if (collision.left->IsTrigger() || collision.right->IsTrigger() ||
                !ColliderComponent::ComputeContact(
                    *collision.left, *collision.right, contact)) {
                continue;
            }
            ResolveCollision(
                *collision.left,
                *collision.right,
                contact.normal,
                contact.penetration);
        }
    }

    for (const CollisionRecord& collision : collisions) {
        ColliderComponent& left = *collision.left;
        ColliderComponent& right = *collision.right;
        const auto pair = pairOf(left, right);
        if (!left.GetOwner()->IsPendingDestroy() &&
            !right.GetOwner()->IsPendingDestroy()) {
            const CollisionEvent event = collisionPairs_.contains(pair)
                ? CollisionEvent::Stay
                : CollisionEvent::Enter;
            DispatchCollision(left, right, event);
            DispatchCollision(right, left, event);
        }
    }

    // Collected fresh each frame, because a pair may name a collider that has since been removed.
    std::map<uint64_t, ColliderComponent*> liveColliders;
    if (!collisionPairs_.empty()) {
        for (const auto& object : gameObjects_)
            for (const auto& component : object->GetComponents())
                if (auto* collider = dynamic_cast<ColliderComponent*>(component.get()))
                    liveColliders[collider->GetRuntimeId()] = collider;
    }
    const auto findCollider = [&liveColliders](uint64_t id) -> ColliderComponent* {
        const auto found = liveColliders.find(id);
        return found == liveColliders.end() ? nullptr : found->second;
    };
    for (const auto& previousPair : collisionPairs_) {
        if (currentPairs.contains(previousPair)) {
            continue;
        }
        ColliderComponent* left = findCollider(previousPair.first);
        ColliderComponent* right = findCollider(previousPair.second);
        if (left != nullptr && right != nullptr) {
            DispatchCollision(*left, *right, CollisionEvent::Exit);
            DispatchCollision(*right, *left, CollisionEvent::Exit);
        }
    }
    collisionPairs_ = std::move(currentPairs);
}

void Scene::ResolveCollision(
    ColliderComponent& left,
    ColliderComponent& right,
    const Vector3& normal,
    float penetration) {
    RigidbodyComponent* leftBody =
        left.GetOwner()->GetComponent<RigidbodyComponent>();
    RigidbodyComponent* rightBody =
        right.GetOwner()->GetComponent<RigidbodyComponent>();
    const bool leftBodyEnabled =
        leftBody != nullptr && leftBody->IsEnabled();
    const bool rightBodyEnabled =
        rightBody != nullptr && rightBody->IsEnabled();
    const auto characterDriven = [](const ColliderComponent& collider) {
        auto* motor = collider.GetOwner()->GetComponent<CharacterMotorComponent>();
        return motor && motor->UsesCapsuleMovement();
    };
    const float leftInverseMass =
        leftBodyEnabled && !characterDriven(left) ? leftBody->GetInverseMass() : 0.0f;
    const float rightInverseMass =
        rightBodyEnabled && !characterDriven(right) ? rightBody->GetInverseMass() : 0.0f;
    const float inverseMassSum = leftInverseMass + rightInverseMass;
    if (inverseMassSum <= 0.0f) {
        return;
    }

    constexpr float kGroundNormalThreshold = 0.5f;
    if (leftBody != nullptr && leftInverseMass > 0.0f &&
        normal.y < -kGroundNormalThreshold) {
        leftBody->SetGrounded(true);
    }
    if (rightBody != nullptr && rightInverseMass > 0.0f &&
        normal.y > kGroundNormalThreshold) {
        rightBody->SetGrounded(true);
    }

    // 小さな許容値を残して、浮動小数誤差による細かな振動を抑える。
    constexpr float kPenetrationSlop = 0.0005f;
    constexpr float kCorrectionPercent = 0.8f;
    const float correctionMagnitude =
        (std::max)(penetration - kPenetrationSlop, 0.0f) *
        kCorrectionPercent / inverseMassSum;
    const Vector3 correction = normal * correctionMagnitude;
    if (leftInverseMass > 0.0f) {
        TransformComponent& transform = left.GetOwner()->GetTransform();
        transform.SetWorldPosition(
            transform.GetWorldPosition() - correction * leftInverseMass);
    }
    if (rightInverseMass > 0.0f) {
        TransformComponent& transform = right.GetOwner()->GetTransform();
        transform.SetWorldPosition(
            transform.GetWorldPosition() + correction * rightInverseMass);
    }

    Vector3 leftVelocity = leftBodyEnabled &&
        leftBody->GetBodyType() != RigidbodyComponent::BodyType::Static
        ? leftBody->GetVelocity()
        : Vector3{};
    Vector3 rightVelocity = rightBodyEnabled &&
        rightBody->GetBodyType() != RigidbodyComponent::BodyType::Static
        ? rightBody->GetVelocity()
        : Vector3{};
    Vector3 relativeVelocity = rightVelocity - leftVelocity;
    const float velocityAlongNormal =
        Vector3::Dot(relativeVelocity, normal);
    if (velocityAlongNormal >= 0.0f) {
        return;
    }

    const float leftRestitution = leftBodyEnabled
        ? leftBody->GetRestitution()
        : 0.0f;
    const float rightRestitution = rightBodyEnabled
        ? rightBody->GetRestitution()
        : 0.0f;
    const float restitution = (std::min)(
        leftRestitution, rightRestitution);
    const float normalImpulseMagnitude =
        -(1.0f + restitution) * velocityAlongNormal / inverseMassSum;
    const Vector3 normalImpulse =
        normal * normalImpulseMagnitude;
    if (leftBody != nullptr && leftInverseMass > 0.0f) {
        leftVelocity = leftVelocity - normalImpulse * leftInverseMass;
        leftBody->SetVelocity(leftVelocity);
    }
    if (rightBody != nullptr && rightInverseMass > 0.0f) {
        rightVelocity = rightVelocity + normalImpulse * rightInverseMass;
        rightBody->SetVelocity(rightVelocity);
    }

    relativeVelocity = rightVelocity - leftVelocity;
    Vector3 tangent = relativeVelocity -
        normal * Vector3::Dot(relativeVelocity, normal);
    const float tangentLength = tangent.Length();
    if (tangentLength <= 0.000001f) {
        return;
    }
    tangent = tangent / tangentLength;
    float tangentImpulseMagnitude =
        -Vector3::Dot(relativeVelocity, tangent) / inverseMassSum;
    const float leftFriction = leftBodyEnabled
        ? leftBody->GetFriction()
        : 0.5f;
    const float rightFriction = rightBodyEnabled
        ? rightBody->GetFriction()
        : 0.5f;
    const float friction = std::sqrt(leftFriction * rightFriction);
    const float maximumFrictionImpulse =
        normalImpulseMagnitude * friction;
    tangentImpulseMagnitude = (std::clamp)(
        tangentImpulseMagnitude,
        -maximumFrictionImpulse,
        maximumFrictionImpulse);
    const Vector3 frictionImpulse = tangent * tangentImpulseMagnitude;
    if (leftBody != nullptr && leftInverseMass > 0.0f) {
        leftBody->SetVelocity(
            leftBody->GetVelocity() - frictionImpulse * leftInverseMass);
    }
    if (rightBody != nullptr && rightInverseMass > 0.0f) {
        rightBody->SetVelocity(
            rightBody->GetVelocity() + frictionImpulse * rightInverseMass);
    }
}

void Scene::SuspendRuntimeCallbacks() {
    if (runtimeCallbacksSuspended_) {
        return;
    }
    runtimeCallbacksSuspended_ = true;

    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        for (const std::unique_ptr<Component>& component :
            gameObject->GetComponents()) {
            if (component->IsEnabled()) {
                component->OnDisable();
            }
        }
    }
}

void Scene::ResumeRuntimeCallbacks() {
    if (!runtimeCallbacksSuspended_) {
        return;
    }
    runtimeCallbacksSuspended_ = false;

    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        for (const std::unique_ptr<Component>& component :
            gameObject->GetComponents()) {
            if (component->IsEnabled()) {
                component->OnEnable();
            }
        }
    }
}

void Scene::Render() {
    RenderRange((std::numeric_limits<int>::min)(), (std::numeric_limits<int>::max)());
}
void Scene::RenderRange(int minimumOrder, int maximumOrder) {
    std::vector<RendererComponent*> renderers;

    std::vector<GameObject*> ordered;
    if (hierarchyDrawOrder_)
        ordered = HierarchyBackToFront();
    else
        for (const auto& object : gameObjects_)
            ordered.push_back(object.get());
    for (auto* gameObject : ordered) {
        if (!gameObject->IsActiveInHierarchy() ||
            gameObject->IsPendingDestroy()) {
            continue;
        }

        for (const std::unique_ptr<Component>& component :
            gameObject->GetComponents()) {
            auto* renderer = dynamic_cast<RendererComponent*>(component.get());
            if (renderer != nullptr && renderer->IsEnabled() &&
                renderer->GetRenderOrder() >= minimumOrder &&
                (renderer->GetRenderOrder() < maximumOrder ||
                 maximumOrder == (std::numeric_limits<int>::max)())) {
                renderers.push_back(renderer);
            }
        }
    }

    // Preserve stage/depth semantics; hierarchy controls ordering within transparent/overlay
    // stages.
    std::stable_sort(renderers.begin(), renderers.end(),
                     [this](const RendererComponent* left, const RendererComponent* right) {
                         const auto stage = [this](int order) {
                             if (!hierarchyDrawOrder_ ||
                                 order < RendererComponent::kTransparentRenderOrder)
                                 return order;
                             return order < RendererComponent::kOverlayRenderOrder
                                        ? RendererComponent::kTransparentRenderOrder
                                        : RendererComponent::kOverlayRenderOrder;
                         };
                         return stage(left->GetRenderOrder()) < stage(right->GetRenderOrder());
                     });

    RenderSorted(renderers);
}

void Scene::RenderSorted(const std::vector<RendererComponent*>& renderers) {
    // The opaque pass is the only one that provides instanced pipelines.
    const auto& pipelines = Rendering::CurrentDrawPipelines().instancedObjects;
    if (!instancingEnabled_ || pipelines[0] == nullptr) {
        for (RendererComponent* renderer : renderers) {
            renderer->Render();
        }
        return;
    }
    struct Batch {
        ModelRendererComponent::InstanceBatch key;
        ModelRendererComponent* first = nullptr;
        std::vector<Matrix4x4> worlds;
    };
    std::vector<Batch> batches;
    const auto flush = [&batches, this] {
        for (Batch& batch : batches) {
            if (batch.worlds.size() == 1) {
                batch.first->Render();
                continue;
            }
            batch.key.model->DrawInstanced(batch.worlds, batch.key.color, batch.key.textureHandle,
                                           batch.key.uvTransform, batch.key.lighting,
                                           batch.key.blendMode);
            lastInstancedDraws_ += batch.worlds.size();
        }
        batches.clear();
    };
    lastInstancedDraws_ = 0;
    int currentOrder = 0;
    bool hasOrder = false;
    for (RendererComponent* renderer : renderers) {
        // Draw order inside one render order is free here: this pass writes depth, and anything
        // see-through is refused a batch. Across render orders it stays as the author set it.
        const int order = renderer->GetRenderOrder();
        if (hasOrder && order != currentOrder) {
            flush();
        }
        currentOrder = order;
        hasOrder = true;
        auto* model = dynamic_cast<ModelRendererComponent*>(renderer);
        if (model == nullptr) {
            renderer->Render();
            continue;
        }
        const Matrix4x4 world = model->GetOwner()->GetTransform().GetWorldMatrix();
        bool visible = true;
        const auto key = model->DescribeBatch(world, visible);
        if (!visible) {
            continue;
        }
        if (key.model == nullptr) {
            renderer->Render();
            continue;
        }
        const auto found = std::find_if(batches.begin(), batches.end(), [&key](const Batch& batch) {
            return batch.key.SameAs(key);
        });
        if (found == batches.end()) {
            batches.push_back({key, model, {world}});
        } else {
            found->worlds.push_back(world);
        }
    }
    flush();
}

void Scene::RenderShadow(const Matrix4x4& lightViewProjection) {
    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        if (!gameObject->IsActiveInHierarchy() ||
            gameObject->IsPendingDestroy()) {
            continue;
        }

        for (const std::unique_ptr<Component>& component :
            gameObject->GetComponents()) {
            auto* renderer = dynamic_cast<RendererComponent*>(component.get());
            if (renderer != nullptr && renderer->IsEnabled()) {
                renderer->RenderShadow(lightViewProjection);
            }
        }
    }
}

void Scene::Clear() {
    ++editGeneration_;
    uiCanvas_ = {};
    hierarchyDrawOrder_ = true;
    CancelDebugFrame();
    pressedUI_ = 0;
    focusedUI_ = hoveredUI_ = highlightedUI_ = 0;
    scriptEvents_.clear();typedSchemas_.clear();typedListeners_.clear();typedDeliveries_.clear();typedDispatchDepth_=0;
    // unique_ptrの破棄順に依存して親子ポインタが残らないよう、全関係を先に外す。
    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        gameObject->DetachFromHierarchy();
    }
    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        gameObject->DestroyComponents();
    }
    gameObjects_.clear();
    postEffects_.reset();
    cameraViews_.Clear();
    nextGameObjectId_ = 1;
    runtimeUpdateEnabled_ = false;
    runtimeCallbacksSuspended_ = false;
    collisionPairs_.clear();
    lastColliderCount_ = 0;
    lastBroadPhaseCandidateCount_ = 0;
    lastNarrowPhaseTestCount_ = 0;
}

void Scene::ReplaceWith(Scene&& scene) {
    CancelDebugFrame();
    scene.CancelDebugFrame();
    scriptEvents_.clear();typedSchemas_.clear();typedListeners_.clear();typedDeliveries_.clear();typedDispatchDepth_=0;
    if (&scene == this) {
        return;
    }

    Clear();
    name_ = std::move(scene.name_);
    uiCanvas_ = scene.uiCanvas_;
    hierarchyDrawOrder_ = scene.hierarchyDrawOrder_;
    assetManager_=scene.assetManager_;
    nextGameObjectId_ = scene.nextGameObjectId_;
    gameObjects_ = std::move(scene.gameObjects_);
    runtimeUpdateEnabled_ = scene.runtimeUpdateEnabled_;
    runtimeCallbacksSuspended_ = scene.runtimeCallbacksSuspended_;
    collisionPairs_.clear();
    lastColliderCount_ = 0;
    lastBroadPhaseCandidateCount_ = 0;
    lastNarrowPhaseTestCount_ = 0;

    // GameObjectは生成元Sceneへの非所有ポインタを持つため、移動先へ付け替える。
    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        gameObject->scene_ = this;
    }
    scene.nextGameObjectId_ = 1;
    scene.runtimeUpdateEnabled_ = false;
    scene.runtimeCallbacksSuspended_ = false;
    scene.collisionPairs_.clear();
}

void Scene::RemoveDestroyedGameObjects() {
    // eraseで実体が破棄される前なら、親・子の両方がまだ安全に参照できる。
    for (const std::unique_ptr<GameObject>& gameObject : gameObjects_) {
        if (gameObject->IsPendingDestroy()) {
            gameObject->DetachFromHierarchy();
        }
    }

    const auto removeBegin = std::remove_if(
        gameObjects_.begin(),
        gameObjects_.end(),
        [](const std::unique_ptr<GameObject>& gameObject) {
            if (!gameObject->IsPendingDestroy()) {
                return false;
            }
            gameObject->DestroyComponents();
            return true;
        });
    gameObjects_.erase(removeBegin, gameObjects_.end());
}

bool Scene::Raycast(const Vector3& origin, const Vector3& direction, float maxDistance, RaycastHit& hit, uint32_t layerMask, bool includeTriggers, GameObject::Id ignore) const {
    hit = {};
    const auto finite = [](const Vector3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    if (!finite(origin) || !finite(direction) || !std::isfinite(maxDistance) || maxDistance < 0.0f) { return false; }
    const double length = std::sqrt(static_cast<double>(direction.x)*direction.x+static_cast<double>(direction.y)*direction.y+static_cast<double>(direction.z)*direction.z);
    if (length == 0.0) { return false; }
    const Vector3 unit{static_cast<float>(direction.x/length),static_cast<float>(direction.y/length),static_cast<float>(direction.z/length)};
    float nearest = maxDistance;
    for (const auto& object : gameObjects_) {
        if (object->IsPendingDestroy() || !object->IsActiveInHierarchy() || object->GetId() == ignore || (layerMask & (1u << object->GetLayer())) == 0) { continue; }
        bool ignoredHierarchy=false;for(auto* parent=object->GetParent();parent;parent=parent->GetParent())if(parent->GetId()==ignore){ignoredHierarchy=true;break;}if(ignoredHierarchy)continue;
        for (const auto& component : object->GetComponents()) {
            const auto* collider = dynamic_cast<const ColliderComponent*>(component.get());
            if (collider == nullptr || !collider->IsEnabled() || (!includeTriggers && collider->IsTrigger())) { continue; }
            float distance = 0; Vector3 normal{};
            if (collider->Raycast(origin,unit,nearest,distance,normal) && (hit.object == nullptr || distance < nearest)) {
                nearest = distance;
                hit = {object.get(),origin+unit*distance,normal,distance};
            }
        }
    }
    return hit.object != nullptr;
}

void Scene::PlayUISound(const std::string& path) {
    auto* audio = GetAudioManager();
    if (audio == nullptr || path.empty()) { return; }
    const int sound = audio->LoadWave(path);
    if (sound >= 0) { audio->Play(sound); }
}

void Scene::QueueUIHover(GameObject& button, bool entered) {
    auto* script = button.GetComponent<VisualScriptComponent>();
    if (((script == nullptr || !script->IsEnabled()) && !HasNativeReceiver(&button)) || scriptEvents_.size() >= 128) { return; }
    ScriptEvent event;
    event.target = event.sender = button.GetId();
    event.name = entered ? "UI.HoverEnter" : "UI.HoverExit";
    event.value = entered ? 1.0f : 0.0f;
    event.uiHover = true;
    scriptEvents_.push_back(std::move(event));
}

void Scene::UpdateUI(float deltaTime) {
    if (!runtimeUpdateEnabled_) { return; }
    // Pad focus and the mouse point at a button the same way.
    const GameObject::Id wanted = focusedUI_ != 0 ? focusedUI_ : hoveredUI_;
    if (wanted != highlightedUI_) {
        if (auto* previous = FindGameObject(highlightedUI_)) { QueueUIHover(*previous, false); }
        if (auto* next = FindGameObject(wanted)) {
            QueueUIHover(*next, true);
            if (const auto* ui = next->GetComponent<UIElementComponent>()) { PlayUISound(ui->style.button.hoverSoundPath); }
        }
        highlightedUI_ = wanted;
    }
    for (auto* ui : UILayout::Ordered(*this, false)) {
        const auto id = ui->GetOwner()->GetId();
        int state = UIButtonStyle::Normal;
        if (ui->kind == UIElementComponent::Kind::Button) {
            if (!ui->interactable) { state = UIButtonStyle::Disabled; }
            else if (id == pressedUI_ && (id == hoveredUI_ || id == focusedUI_)) { state = UIButtonStyle::Pressed; }
            else if (id == focusedUI_) { state = UIButtonStyle::Focused; }
            else if (id == hoveredUI_) { state = UIButtonStyle::Hover; }
        }
        ui->AdvanceShown(state, deltaTime);
    }
}

void Scene::QueueUIClick(GameObject& button) {
    const auto* ui = button.GetComponent<UIElementComponent>();
    PlayUISound(ui->style.button.clickSoundPath);
    auto* script = button.GetComponent<VisualScriptComponent>();
    if ((script == nullptr || !script->IsEnabled()) && !HasNativeReceiver(&button)) { return; }
    if (scriptEvents_.size() < 128) { scriptEvents_.push_back({button.GetId(),button.GetId(),ui->clickEvent,0.0f,false,true}); return; }
    if (script != nullptr) { script->SetRuntimeError("UIイベントの待機上限に達しました。", VisualScriptNodeType::EventButtonClick, ui->clickEvent); }
    for (auto* native : NativeScripts(&button)) { native->SetRuntimeError("UI event queue limit exceeded."); }
}

void Scene::ProcessUIInput(float x, float y, bool pressed, bool released, bool allowed,
                           const Vector3& canvasSize, float wheelNotches) {
    if (!runtimeUpdateEnabled_ || (gameSession_ && gameSession_->Transition().Active())) {
        pressedUI_ = hoveredUI_ = 0;
        return;
    }
    GameObject* top = nullptr;
    if (allowed) {
        const auto elements = UILayout::Ordered(*this);
        bool scrolled = wheelNotches == 0;
        for (auto it = elements.rbegin(); it != elements.rend(); ++it) {
            auto* ui = *it;
            if (ui->kind == UIElementComponent::Kind::Text || ui->kind == UIElementComponent::Kind::Gauge ||
                ui->kind == UIElementComponent::Kind::Image || !ui->Contains(x, y, canvasSize)) {
                continue;
            }
            if (top == nullptr) { top = ui->GetOwner(); }
            // The nearest view that can still move takes the wheel, as a browser does.
            if (!scrolled && ui->kind == UIElementComponent::Kind::ScrollView &&
                UILayout::MaximumScroll(*ui, canvasSize) > 0) {
                constexpr float kPixelsPerNotch = 48.0f;
                UILayout::SetScroll(*ui, ui->scrollY - wheelNotches * kPixelsPerNotch, canvasSize);
                scrolled = true;
            }
            if (scrolled) { break; }
        }
    }
    if (top != nullptr) {
        const auto* ui = top->GetComponent<UIElementComponent>();
        if (ui->kind != UIElementComponent::Kind::Button || !ui->interactable) { top = nullptr; }
    }
    hoveredUI_ = top != nullptr ? top->GetId() : 0;
    if (pressed) {
        pressedUI_ = top != nullptr ? top->GetId() : 0;
        focusedUI_ = 0;
    }
    if (released) {
        if (top != nullptr && top->GetId() == pressedUI_) { QueueUIClick(*top); }
        pressedUI_ = 0;
    }
}

void Scene::NavigateUI(int dx, int dy, bool submit, const Vector3& canvasSize) {
    if ((dx == 0 && dy == 0 && !submit) || !runtimeUpdateEnabled_ ||
        (gameSession_ && gameSession_->Transition().Active())) {
        return;
    }
    // x and y are where the button is. shownY is where a scrolled-away button would appear.
    struct Candidate { UIElementComponent* ui; float x, y, shownY; };
    std::vector<Candidate> candidates;
    const auto elements = UILayout::Ordered(*this);
    const auto isAncestor = [](const GameObject* ancestor, const GameObject* object) {
        for (const auto* parent = object->GetParent(); parent != nullptr; parent = parent->GetParent()) {
            if (parent == ancestor) { return true; }
        }
        return false;
    };
    for (size_t i = 0; i < elements.size(); ++i) {
        auto* ui = elements[i];
        if (ui->kind != UIElementComponent::Kind::Button || !ui->interactable) { continue; }
        const auto rect = UILayout::Resolve(*ui, canvasSize);
        const float x = rect.x + rect.w * .5f, y = rect.y + rect.h * .5f;
        float shownX = x, shownY = y;
        if (UILayout::Rect clip; UILayout::ClipRect(*ui, clip, canvasSize)) {
            shownX = std::clamp(x, clip.x, (std::max)(clip.x, clip.x + clip.w - 1));
            shownY = std::clamp(y, clip.y, (std::max)(clip.y, clip.y + clip.h - 1));
        }
        // A dialog opened on top hides the buttons behind it from the pad as well as the mouse.
        bool covered = false;
        for (size_t j = i + 1; j < elements.size() && !covered; ++j) {
            const auto* cover = elements[j];
            covered = (cover->kind == UIElementComponent::Kind::Panel || cover->kind == UIElementComponent::Kind::ScrollView) &&
                !isAncestor(cover->GetOwner(), ui->GetOwner()) && cover->Contains(shownX, shownY, canvasSize);
        }
        if (!covered) { candidates.push_back({ui, x, y, shownY}); }
    }
    const auto current = std::find_if(candidates.begin(), candidates.end(), [&](const Candidate& c) {
        return c.ui->GetOwner()->GetId() == focusedUI_;
    });
    if (current == candidates.end()) {
        focusedUI_ = 0;
        if (dx == 0 && dy == 0) { return; }
        const auto first = std::min_element(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            return a.shownY != b.shownY ? a.shownY < b.shownY : a.x < b.x;
        });
        if (first != candidates.end()) {
            focusedUI_ = first->ui->GetOwner()->GetId();
            UILayout::ScrollIntoView(*first->ui, canvasSize);
        }
        return;
    }
    if (dx != 0 || dy != 0) {
        const Candidate* best = nullptr;
        float bestScore = 0;
        for (const auto& candidate : candidates) {
            const float along = (candidate.x - current->x) * dx + (candidate.y - current->y) * dy;
            if (candidate.ui == current->ui || along <= 0.5f) { continue; }
            const float across = dx != 0 ? std::abs(candidate.y - current->y) : std::abs(candidate.x - current->x);
            // Prefer the button straight ahead over a nearer one off to the side.
            const float score = along + across * 2.0f;
            if (best == nullptr || score < bestScore) {
                best = &candidate;
                bestScore = score;
            }
        }
        if (best != nullptr) {
            focusedUI_ = best->ui->GetOwner()->GetId();
            UILayout::ScrollIntoView(*best->ui, canvasSize);
        }
    }
    if (submit) {
        if (auto* focused = FindGameObject(focusedUI_)) { QueueUIClick(*focused); }
    }
}

void Scene::SetRootSiblingIndex(GameObject &object, size_t index) {
    auto current = std::find_if(gameObjects_.begin(), gameObjects_.end(),
                                [&](const auto &p) { return p.get() == &object; });
    if (current == gameObjects_.end() || object.GetParent())
        return;
    auto owned = std::move(*current);
    gameObjects_.erase(current);
    auto target = gameObjects_.end();
    size_t found = 0;
    for (auto it = gameObjects_.begin(); it != gameObjects_.end(); ++it)
        if (!(*it)->GetParent() && found++ == index) {
            target = it;
            break;
        }
    gameObjects_.insert(target, std::move(owned));
}
bool Scene::ReconcilePrefab(Scene &&prepared, uint64_t rootId, std::string &error) {
    if (HasPendingDebugFrame() || IsRuntimeUpdateEnabled()) {
        error = "再生・ノード停止中はPrefabを更新できません。";
        return false;
    }
    auto *oldRoot = FindGameObject(rootId);
    auto *newRoot = prepared.FindGameObject(rootId);
    if (!oldRoot || !newRoot || newRoot->GetParent()) {
        error = "Prefab root is missing.";
        return false;
    }
    std::map<uint64_t, GameObject *> old;
    std::function<void(GameObject &)> collect = [&](GameObject &o) {
        old[o.GetId()] = &o;
        for (auto *child : o.GetChildren())
            collect(*child);
    };
    collect(*oldRoot);
    const auto parent = oldRoot->GetParent();
    const auto sibling = oldRoot->GetSiblingIndex();
    struct Relation {
        uint64_t id, parent;
        size_t order;
    };
    std::vector<Relation> relations;
    std::set<uint64_t> wanted;
    for (const auto &o : prepared.gameObjects_) {
        if ((FindGameObject(o->GetId()) && !old.contains(o->GetId())) ||
            !wanted.insert(o->GetId()).second) {
            error = "Prefab ID conflict.";
            return false;
        }
        relations.push_back(
            {o->GetId(), o->GetParent() ? o->GetParent()->GetId() : 0, o->GetSiblingIndex()});
    }
    gameObjects_.reserve(gameObjects_.size() + prepared.gameObjects_.size());
    for (auto &o : prepared.gameObjects_)
        o->DetachFromHierarchy();
    for (const auto &[id, o] : old) {
        (void)id;
        o->DetachFromHierarchy();
    }
    for (auto &o : prepared.gameObjects_) {
        const auto id = o->GetId();
        if (old.contains(id))
            old[id]->AdoptPrefabState(*o);
        else {
            o->scene_ = this;
            gameObjects_.push_back(std::move(o));
        }
        nextGameObjectId_ = (std::max)(nextGameObjectId_, id + 1);
    }
    for (const auto &[id, o] : old)
        if (!wanted.contains(id))
            DestroyGameObjectImmediate(*o);
    for (const auto &rel : relations)
        if (rel.parent)
            FindGameObject(rel.id)->SetParent(FindGameObject(rel.parent), false);
    std::stable_sort(relations.begin(), relations.end(),
                     [](const auto &a, const auto &b) { return a.order < b.order; });
    for (const auto &rel : relations)
        if (rel.parent)
            FindGameObject(rel.id)->SetSiblingIndex(rel.order);
    FindGameObject(rootId)->SetParent(parent, false);
    FindGameObject(rootId)->SetSiblingIndex(sibling);
    for (auto id : wanted)
        for (const auto &c : FindGameObject(id)->GetComponents()) {
            if (runtimeCallbacksSuspended_) {
                if (c->IsEnabled())
                    c->OnDisable();
            } else if (auto *light = dynamic_cast<LightComponent *>(c.get()))
                light->ApplyLight();
        }
    prepared.gameObjects_.clear();
    error.clear();
    return true;
}

Rendering::PostEffectPlayer& Scene::PostEffects() {
    if (!postEffects_)
        postEffects_ = std::make_unique<Rendering::PostEffectPlayer>(this);
    return *postEffects_;
}
