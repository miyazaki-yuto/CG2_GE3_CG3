#pragma once

#include "GameObject.h"
#include "GameSession.h"
#include "CameraViewManager.h"
#include "UILayout.h"
#include "CoauthorData.h"
#include <functional>
#include "CapsuleGeometry.h"

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <deque>

class ColliderComponent;
class RigidbodyComponent;
class PrefabManager;
class AssetManager;
class AudioManager;
class ShaderManager;
namespace Rendering {
class PostEffectPlayer;
}

// GameObjectの生成・検索・更新・破棄をまとめて管理するゲーム空間。
class Scene {
public:
    explicit Scene(std::string name = "Untitled Scene");
    ~Scene();

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    uint64_t GetEditGeneration()const{return editGeneration_;}
    const std::string& GetName() const { return name_; }
    void SetName(const std::string& name) { name_ = name; }

    GameObject& CreateGameObject(const std::string& name = "GameObject");
    // Scene読み込み専用。保存されていたIDを維持してGameObjectを生成する。
    // IDが0または重複している場合はnullptrを返す。
    GameObject* CreateGameObjectWithId(
        GameObject::Id id,
        const std::string& name = "GameObject");
    void DestroyGameObject(GameObject& gameObject);
    void DestroyGameObject(GameObject::Id id);
    // EditorやPrefab更新など、Scene::Updateの外側で安全に即時削除したい場合に使う。
    void DestroyGameObjectImmediate(GameObject& gameObject);

    // 別Sceneの階層をこのSceneへ移し、全GameObjectへ新しいIDを割り当てる。
    // forcedRootIdを指定するとPrefab更新前後でルートIDを維持できる。
    uint64_t GetNextObjectId() const { return nextGameObjectId_; }
    bool ReconcilePrefab(Scene&& prepared, uint64_t rootId, std::string& error);
    void SetRootSiblingIndex(GameObject& object, size_t index);
    enum class HierarchyPlacement {
        Before,
        After,
        LastChild,
        LastRoot
    };
    bool CanMoveInHierarchy(const GameObject& source, const GameObject* target,
                            HierarchyPlacement placement, std::string& error) const;
    bool MoveInHierarchy(GameObject& source, GameObject* target, HierarchyPlacement placement,
                         std::string& error);
    std::vector<GameObject*> HierarchyBackToFront() const;
    bool UsesHierarchyDrawOrder() const {
        return hierarchyDrawOrder_;
    }
    void SetHierarchyDrawOrder(bool enabled) {
        hierarchyDrawOrder_ = enabled;
    }
    GameObject* AppendHierarchy(
        Scene&& sourceScene,
        GameObject::Id sourceRootId,
        GameObject* parent = nullptr,
        GameObject::Id forcedRootId = 0);

    GameObject* FindGameObject(GameObject::Id id) const;
    GameObject* FindGameObject(const std::string& name) const;

    // Componentと将来のVisual ScriptノードはPlay Sceneだけで更新する。
    void SetRuntimeUpdateEnabled(bool enabled);
    bool IsRuntimeUpdateEnabled() const { return runtimeUpdateEnabled_; }
    bool IsBeforePhysicsPhase() const {return beforePhysicsPhase_;}

    // Scene複製中にLightなどの外部Manager登録を二重化しないための処理。
    // Component自体のenabled設定は変更しない。
    void SuspendRuntimeCallbacks();
    void ResumeRuntimeCallbacks();

    void SetMediaServices(AudioManager* audio, ShaderManager* shaders) {
        audioManager_ = audio;
        shaderManager_ = shaders;
    }
    AudioManager* GetAudioManager() const {
        return audioManager_;
    }
    ShaderManager* GetShaderManager() const {
        return shaderManager_;
    }
    std::shared_ptr<GameSession> GetGameSession() const {
        return gameSession_;
    }
    void SetGameSession(std::shared_ptr<GameSession> session) {
        gameSession_ = std::move(session);
    }
    Rendering::PostEffectPlayer& PostEffects();
    bool HasPostEffects() const {
        return postEffects_ != nullptr;
    }
    void ProcessUIInput(float canvasX, float canvasY, bool pressed, bool released, bool allowed,
                        const Vector3& canvasSize = {}, float wheelNotches = 0);
    // Menu operation without a mouse. dx and dy are -1, 0 or 1 with y pointing down the screen.
    // Focus starts on the first direction press, so a jump button cannot click a HUD button.
    void NavigateUI(int dx, int dy, bool submit, const Vector3& canvasSize = {});
    // Which of an object's colliders a collision callback is about. Null outside those callbacks.
    const ColliderComponent* GetDispatchingCollider() const { return dispatchingCollider_; }
    GameObject::Id GetFocusedUI() const { return focusedUI_; }
    GameObject::Id GetHoveredUI() const { return hoveredUI_; }
    // Once per frame during play, after the input calls above: animates buttons and gauges and
    // fires the events for the button the player is pointing at.
    void UpdateUI(float deltaTime);
    UICanvasSettings& GetUICanvasSettings() {
        return uiCanvas_;
    }
    const UICanvasSettings& GetUICanvasSettings() const {
        return uiCanvas_;
    }
    void QueueAnimationFinished(GameObject::Id owner, const std::string& clip,
                                uint64_t requestId = 0, bool transition = false);
    void SetAssetManager(AssetManager* assets) { assetManager_=assets; }
    AssetManager* GetAssetManager() const { return assetManager_; }
    void SetPrefabManager(PrefabManager* manager) { prefabManager_ = manager; }
    PrefabManager* GetPrefabManager() const { return prefabManager_; }

    struct RaycastHit {
        GameObject* object = nullptr;
        Vector3 point{};
        Vector3 normal{};
        float distance = 0.0f;
    };
    bool Raycast(const Vector3& origin, const Vector3& direction, float maxDistance, RaycastHit& hit,
        uint32_t layerMask = 0xFFFFFFFFu, bool includeTriggers = false, GameObject::Id ignore = 0) const;

    struct CapsuleHit : RaycastHit {
        bool startedOverlapping = false;
        float penetration = 0;
    };
    bool CapsuleCast(const ColliderComponent::WorldCapsule& capsule, const Vector3& displacement,
                     CapsuleHit& hit, float skin = 0, uint32_t layerMask = 0xFFFFFFFFu,
                     bool includeTriggers = false, GameObject::Id ignore = 0,
                     GameObject::Id ignoreSupport = 0) const;
    struct CapsuleOverlap {
        GameObject* object = nullptr;
        CapsuleGeometry::Contact contact;
    };
    std::vector<CapsuleOverlap> OverlapCapsule(const ColliderComponent::WorldCapsule& capsule,
                                               float margin = 0, uint32_t layerMask = 0xFFFFFFFFu,
                                               bool includeTriggers = false,
                                               GameObject::Id ignore = 0) const;

    using TypedCallback=std::function<void(const Coauthor::Values&,uint64_t)>;
    struct TypedDelivery{uint64_t request=0,target=0,sender=0,frame=0;std::string event,state,reason;};
    bool EventSchema(const std::string&,Coauthor::EventDefinition&,std::string&);
    uint64_t QueueTypedEvent(GameObject::Id target,GameObject::Id sender,const std::string&,const Coauthor::Values&,std::string&,int originDepth=0);
    std::shared_ptr<void> SubscribeTyped(GameObject::Id,const std::string&,TypedCallback,std::string&);
    const std::deque<TypedDelivery>& TypedDeliveries()const{return typedDeliveries_;}
    bool QueueScriptEvent(GameObject::Id target, GameObject::Id sender, const std::string& name, float value, std::string& error);
    CameraViewManager& CameraViews(){return cameraViews_;}
    void Update(float deltaTime);
    void EnableIsolatedSimulation(){isolatedSimulation_=true;}
    void UpdateIsolated(float deltaTime);
    bool HasPendingDebugFrame() const;
    bool ShouldBeginRuntimeFrame() const;
    void CancelDebugFrame();
    // Called before both execution and data nodes, on the simulation fiber only.
    void DebugNodeBoundary(GameObject& owner, int nodeId, bool breakpoint, const std::string& graphId = "main", int callDepth = 0);
    // Collect enabled renderers by phase; hierarchy mode draws lower siblings first.
    void Render();
    void RenderRange(int minimumOrder, int maximumOrder);
    void RenderShadow(const Matrix4x4& lightViewProjection);
    void Clear();

    // 読み込みに成功した一時Sceneと中身を交換する。
    // 先に一時Sceneを完成させることで、JSONエラー時は現在のSceneを維持できる。
    void ReplaceWith(Scene&& scene);

    const std::vector<std::unique_ptr<GameObject>>& GetGameObjects() const {
        return gameObjects_;
    }
    size_t GetLastColliderCount() const { return lastColliderCount_; }
    // Identical static models draw in one call. Off is for comparing results in tests.
    void SetInstancingEnabled(bool enabled) { instancingEnabled_ = enabled; }
    // How many models the last opaque pass drew through instancing.
    size_t GetLastInstancedDraws() const { return lastInstancedDraws_; }
    size_t GetLastBroadPhaseCandidateCount() const {
        return lastBroadPhaseCandidateCount_;
    }
    size_t GetLastNarrowPhaseTestCount() const {
        return lastNarrowPhaseTestCount_;
    }

private:
    uint64_t editGeneration_=1;
    bool isolatedSimulation_=false;
    struct DebugFrame;
    std::unique_ptr<DebugFrame> debugFrame_;
    static void __stdcall DebugFiberEntry(void* context);
    void UpdateRuntimeFrame(float deltaTime);
    enum class CollisionEvent {
        Enter,
        Stay,
        Exit
    };

    struct ScriptEvent {
        GameObject::Id target = 0;
        GameObject::Id sender = 0;
        std::string name;
        float value = 0.0f;
        bool animationFinished = false;
        bool buttonClick = false;
        uint64_t animationRequestId = 0;
        bool animationTransition = false;
        std::string eventGuid;
        bool uiHover = false; // value: 1 entered, 0 left.
        Coauthor::Values payload;
        uint64_t request=0;
        int depth=0;
    };
    void DispatchScriptEvents();
    std::deque<ScriptEvent> scriptEvents_;
    bool DispatchTyped(ScriptEvent&);
    void TypedResult(const ScriptEvent&,const std::string&,const std::string&);
    struct TypedListener{uint64_t owner;std::string event;std::weak_ptr<void> lifetime;TypedCallback callback;};
    std::vector<TypedListener> typedListeners_;
    std::map<std::string,Coauthor::EventDefinition> typedSchemas_;
    std::deque<TypedDelivery> typedDeliveries_;
    uint64_t nextTypedRequest_=1;
    int typedDispatchDepth_=0;
    void ProcessCollisions();
    void DispatchCollision(
        ColliderComponent& source,
        ColliderComponent& other,
        CollisionEvent event);
    void ResolveCollision(
        ColliderComponent& left,
        ColliderComponent& right,
        const Vector3& normal,
        float penetration);
    void RemoveDestroyedGameObjects();

    std::unique_ptr<Rendering::PostEffectPlayer> postEffects_;
    UICanvasSettings uiCanvas_;
    bool hierarchyDrawOrder_ = true;
    GameObject::Id pressedUI_ = 0;
    GameObject::Id focusedUI_ = 0;
    GameObject::Id hoveredUI_ = 0;
    GameObject::Id highlightedUI_ = 0;
    void QueueUIClick(GameObject& button);
    void QueueUIHover(GameObject& button, bool entered);
    void PlayUISound(const std::string& path);
    std::shared_ptr<GameSession> gameSession_ = std::make_shared<GameSession>();
    AudioManager* audioManager_ = nullptr;
    ShaderManager* shaderManager_ = nullptr;
    AssetManager* assetManager_=nullptr;
    PrefabManager* prefabManager_ = nullptr;
    CameraViewManager cameraViews_;
    std::string name_;
    GameObject::Id nextGameObjectId_ = 1;
    std::vector<std::unique_ptr<GameObject>> gameObjects_;
    bool runtimeUpdateEnabled_ = false;
    bool beforePhysicsPhase_=false;
    bool runtimeCallbacksSuspended_ = false;
    std::set<std::pair<uint64_t, uint64_t>> collisionPairs_;
    ColliderComponent* dispatchingCollider_ = nullptr;
    bool wasFrozen_ = false;
    size_t lastColliderCount_ = 0;
    void RenderSorted(const std::vector<RendererComponent*>& renderers);
    bool instancingEnabled_ = true;
    size_t lastInstancedDraws_ = 0;
    size_t lastBroadPhaseCandidateCount_ = 0;
    size_t lastNarrowPhaseTestCount_ = 0;
};
