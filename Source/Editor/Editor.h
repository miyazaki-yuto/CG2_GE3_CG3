#pragma once
#include "VisualScriptComponent.h"
#include "TeamWorkspace.h"

#include "CommonTypes.h"
#include "CoauthorEditor.h"
#include "EditorContext.h"
#include <functional>
class CharacterMotorComponent;
class PlayerCameraRig;
#include "EditorHistory.h"
#include "GameProject.h"
#include "SceneDocumentManager.h"
#include "SceneThumbnailCache.h"
#include "UIElementComponent.h"
#include "UIEditorView.h"
#include "GameCompositionView.h"
#include "PrefabDocumentManager.h"
#include "PrefabOverrideService.h"
#include "PrefabManager.h"
#include "AssetBrowser.h"
#include "AssetCustomizationService.h"
#include "EditorMaterialAssets.h"
#include "EditorAssetActions.h"
#include "VisualScriptAssetDocuments.h"
#include <deque>
#include <map>
#include "EditorUtilityPanels.h"
#include "SceneSerializer.h"
#include "ShaderGraphEditor.h"
#include "EditorPostEffects.h"
#include "VisualScriptEditor.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

class AssetManager;
class CameraComponent;
class UIElementComponent;
class ColliderComponent;
class Component;
class DebugCamera;
class GameObject;
class Graphics;
class InputManager;
class LightComponent;
class ModelRendererComponent;
class ParticleEmitterComponent;
class PrefabManager;
class PrefabInstanceComponent;
class PrimitiveRendererComponent;
class RendererComponent;
class RigidbodyComponent;
class Scene;
class PlayModeManager;
class SpriteRendererComponent;
class VisualScriptComponent;

// Unity風のHierarchyとInspectorを表示する、デバッグ用Editor。
// ReleaseではDrawが何もしないため、ゲーム本体へEditor依存を持ち込まない。
class Editor {
    friend class UIEditorView;
    friend class CoauthorEditor;
    CoauthorEditor coauthorEditor_;

  public:
    enum class PlayModeRequest {
        None,
        Start,
        Stop,
        StartStartup
    };

    Editor() = default;
    ~Editor() = default;

    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    void Initialize(
        AssetManager* assetManager,
        PrefabManager* prefabManager,
        Graphics* graphics,
        InputManager* inputManager,
        int defaultTextureHandle,
        std::string defaultTextureGuid,
        std::string defaultModelGuid);
    void Draw(EditorContext& context);
    void RenderSelectionOutline(Scene& scene);

    // Toolbarで押されたPlay／Stopを、Sceneを使い終えたフレーム末尾で受け取る。
    PlayModeRequest ConsumePlayModeRequest();
    // Edit SceneとPlay Sceneを切り替えた時に、別Scene用のUndo履歴を破棄する。
    void ResetSceneContext(Scene& scene);
    bool InitializeComposition(Scene& scene, std::string& error,
        const std::string& projectPath = "Resources/GameProject.json", const std::string& initialPath = {});
    bool CaptureComposition(Scene& scene, std::string& error);
    bool RequestCompositionScene(const std::string& guid);
    bool RequestOpenScene(const std::string& path);
    bool ProcessCompositionFrame(Scene& scene);
    bool SaveCompositionScene(Scene& scene, bool all, bool overwrite = false);
    bool StartCompositionPlay(PlayModeManager& play, Scene& scene, std::string& error, bool startup);
    void RestoreCompositionEditor(Scene& scene);
    void RequestCompositionThumbnail(const std::string& guid);
    bool CaptureCompositionPreview(Scene& scene, const std::string& guid, std::string& error);
    bool RequestOpenPrefab(const std::string& guid);
    void SavePersonalWorkspace(Scene& scene);
    bool IsPrefabEditing() const {return prefabDocuments_.IsOpen();}
    bool HasComposition() const { return compositionEnabled_; }

    uint64_t GetSelectedGameObjectId() const {
        return selectedGameObjectId_;
    }
    Vector3 GetUICanvasPointer() const { return uiCanvasPointer_; }
    Vector3 GetUICanvasLogicalSize() const {
        return uiCanvasLogicalSize_;
    }
    bool IsViewportVisible() const { return viewportVisible_; }
    bool IsSceneGridVisible() const {
        return viewportVisible_ && !lastViewportWasPlay_ && showSceneGrid_;
    }
    bool IsViewportHovered() const { return viewportHovered_; }
    uint32_t GetViewportWidth() const { return viewportWidth_; }
    uint32_t GetViewportHeight() const { return viewportHeight_; }

private:
    friend class GameCompositionView;
    struct TeamChange {
        enum class Kind {
            Scene,
            Project,
            Script,
            Prefab
        } kind = Kind::Scene;
        std::string guid, path, baseline, local, external, error, revision;
        std::vector<TeamWorkspace::Difference> localDiff, externalDiff;
        bool dirty = false;
    };
    std::vector<TeamChange> teamChanges_;
    TeamWorkspace::Report teamReport_;
    TeamWorkspace::Json teamLocal_;
    std::string teamRoot_, teamSelected_, teamCopyKey_, teamActionKey_, teamActionRevision_;
    std::array<char, 1024> teamCopyPath_{};
    std::map<std::string, std::string> teamDeferred_;
    std::set<std::string> teamRestored_;
    double teamNextPoll_ = 0, teamNextSave_ = 0;
    bool teamReady_ = false, teamShow_ = false, teamPollRequested_ = true,
         teamValidateRequested_ = false;
    bool teamReloadRequested_ = false, teamCopyRequested_ = false, teamConfirmReload_ = false,
         teamAutomatic_ = false;
    void InitializeTeamWorkspace(Scene& scene);
    void SaveTeamWorkspace(Scene& scene);
    void RestoreTeamSceneWorkspace(Scene& scene, const std::string& guid);
    bool ProcessTeamFrame(Scene& scene);
    void PollTeamChanges(Scene& scene);

  public:
    // Standalone panel entry point for editor hosts and UI verification.
    void DrawTeamWorkspace(Scene& scene);

  private:
    bool focusScriptAssetRequested_=false;
    AssetBrowser assetBrowser_;
    VisualScriptAssetDocuments scriptAssets_;
    std::deque<EditorAssetActions::Request> assetRequests_;
    bool ProcessAssetFrame(Scene& scene);
    void DrawAssetDropTarget(Component& component,EditorAssetActions::Target target,uint32_t material=0);
    void AcceptAssetCreationDrop(uint64_t parent,const Vector3& position,bool worldPosition);
    void DrawAssetViewportDrop(Scene& scene,float left,float top,float width,float height);
    void AfterAssetFilesChanged(Scene& scene,const AssetFileOperations::Plan* plan=nullptr,bool redo=true);
    bool ApplyAssetFilePlan(Scene& scene,AssetFileOperations::Plan plan);

    PrefabDocumentManager prefabDocuments_;
    std::string pendingPrefabGuid_;
    bool pendingPrefabClose_=false;
    EditorHistory sceneHistoryBeforePrefab_;
    uint64_t sceneSelectionBeforePrefab_=0;
    SceneDocumentManager::View cameraBeforePrefab_;
    VisualScriptEditor sceneScriptViewBeforePrefab_;
    std::map<std::string,VisualScriptEditor> prefabScriptViews_;
    std::set<std::string> selectedPrefabChanges_;
    uint64_t prefabChangesOwner_=0;
    double prefabChangesPoll_=0,prefabDirtyPoll_=0;
    bool prefabDirty_ = false;
    std::vector<PrefabOverrideService::Change> prefabVisibleChanges_;
    uint64_t pendingPrefabOperationRoot_ = 0;
    int pendingPrefabOperation_ = -1;
    std::vector<std::string> pendingPrefabChangeIds_;
    std::string pendingPrefabPinPath_;
    bool showPrefabChanges_ = false;
    std::array<char, 32768> prefabPatchText_{};
    PrefabManager::Preview prefabEditPreview_;
    bool CommitPrefabPreview(Scene &scene, const PrefabManager::Preview &preview);

    void DrawPrefabPropertyActions(GameObject &object, const std::string &component,
                                   const std::string &field);

    void DrawPrefabDocumentBar(Scene &scene);
    bool ProcessPrefabFrame(Scene &scene);
    void AfterPrefabFilesChanged(Scene &scene);
    bool ExecutePrefabOperation(Scene &scene, GameObject &root, int operation,
                                const std::vector<std::string> &changes);
    bool ClonePrefabScript(VisualScriptComponent &script);

    GameProject gameProject_;
    SceneDocumentManager documents_;
    SceneThumbnailCache thumbnails_;
    GameCompositionView compositionView_;
    bool compositionEnabled_ = false, thumbnailRequested_ = false, pendingDiscardScene_ = false;
    std::string compositionError_, pendingCompositionGuid_;
    std::map<std::string, VisualScriptEditor> documentViews_;
    UIEditorView uiEditorView_;
    std::map<std::string, UIEditorView::ViewState> uiDocumentViews_;
    double nextDocumentCapture_ = 0, nextPrefabDocumentPoll_ = 0;
    std::vector<std::string> pendingThumbnailGuids_;
    enum class TransformGizmoOperation {
        Translate,
        Rotate,
        Scale
    };

    enum class TransformGizmoAxis {
        None,
        X,
        Y,
        Z
    };

    enum class TransformGizmoSpace {
        Global,
        Local
    };

    // Hierarchyの描画中にSceneの配列や親子配列を書き換えると、
    // 走査中のiteratorが無効になる。操作内容だけを予約し、描画後に1回だけ実行する。
    enum class HierarchyActionType {
        None,
        CreateRoot,
        CreateChild,
        CreateDirectionalLight,
        CreatePointLight,
        CreateSpotLight,
        Duplicate,
        Delete,
        Reparent,
        InsertBefore,
        InsertAfter,
        MoveFirst,
        MoveUp,
        MoveDown,
        MoveLast,
        Unparent
    };

    struct HierarchyAction {
        HierarchyActionType type = HierarchyActionType::None;
        uint64_t sourceId = 0;
        uint64_t targetId = 0;
    };

    void DrawHierarchy(Scene& scene);
    void DrawDockSpace();
    void DrawUIInspector(UIElementComponent& ui);
    void RecordUIEdit(UIElementComponent& ui,const UIElementComponent::State& before,bool changed);
    void CommitUIHistory(Scene& scene);
    void DrawUIStyleInspector(UIElementComponent& ui,const std::function<void(bool)>& record);
    void DrawUIImageEditor(UIElementComponent& ui,const std::function<void(bool)>& record);
    bool uiImageEditorOpen_=false;
    int uiImageEditorTarget_=0,uiImageEditorMode_=0,uiImageEditorEdge_=-1;
    void RecordScriptParameterEdit(VisualScriptComponent& script,const VisualScriptParameterState& before,bool changed);
    void CommitParameterHistory(Scene& scene);
    std::string parameterBeforeSnapshot_;
    uint64_t parameterSelectionBefore_=0;
    std::array<char,16384> parameterPatchText_{};
    VisualScriptComponent::ParameterPreview parameterPreview_;
    uint64_t parameterPreviewOwner_=0;
    std::string uiBeforeSnapshot_;
    uint64_t uiEditingObjectId_=0,uiSelectionBefore_=0;
    void DrawGameSettings(Scene& scene);
    Vector3 uiCanvasPointer_{};
    Vector3 uiCanvasLogicalSize_{1280, 720, 0};
    void DrawViewportWindows(Scene& scene, bool isPlaying);
    void PickGameObjectAtViewport(
        Scene& scene,
        float viewportX,
        float viewportY,
        float viewportWidth,
        float viewportHeight);
    void DrawSceneGizmos(
        Scene& scene,
        float viewportLeft,
        float viewportTop,
        float viewportWidth,
        float viewportHeight);
    void DrawTransformGizmo(
        Scene& scene,
        GameObject& gameObject,
        DebugCamera& sceneCamera,
        const Matrix4x4& viewProjection,
        float viewportLeft,
        float viewportTop,
        float viewportWidth,
        float viewportHeight);
    void BeginTransformGizmo(
        Scene& scene,
        GameObject& gameObject,
        TransformGizmoOperation operation,
        TransformGizmoAxis axis,
        bool keyboardMode,
        float mouseX,
        float mouseY,
        float centerX,
        float centerY);
    void UpdateTransformGizmo(
        Scene& scene,
        GameObject& gameObject,
        DebugCamera& sceneCamera,
        const Matrix4x4& viewProjection,
        float viewportLeft,
        float viewportTop,
        float viewportWidth,
        float viewportHeight,
        float worldLength);
    void EndTransformGizmo(
        Scene& scene,
        GameObject& gameObject,
        bool cancel);
    Vector3 GetTransformGizmoAxis(
        const GameObject& gameObject,
        TransformGizmoAxis axis) const;
    void DrawPlayModeToolbar(
        Scene& scene, bool isPlaying,
        const std::string& playModeMessage);
    void DrawSceneFileControls(Scene& scene);
    void DrawHierarchyNode(Scene& scene, GameObject& gameObject);
    void DrawHierarchyEmptyArea(Scene& scene);
    void DrawHierarchyRenamePopup(Scene& scene);
    void ExecuteHierarchyAction(Scene& scene);
    void BeginHierarchyRename(const GameObject& gameObject);
    GameObject* DuplicateGameObjectHierarchy(
        Scene& scene,
        const GameObject& source,
        GameObject* duplicateParent,
        bool isDuplicateRoot,
        bool& skippedComponent);
    void CopyComponentsForDuplicate(
        const GameObject& source,
        GameObject& destination,
        bool& skippedComponent);
    std::string MakeDuplicateName(
        const Scene& scene,
        const std::string& sourceName) const;
    void HandleUndoRedoShortcuts(Scene& scene);
    void ProcessEditorCommands();
    void DrawCommandMenus();
    void DrawCommandPalette();
    void DrawKeybindingsWindow();
    void LoadEditorCommandSettings();
    void SaveEditorCommandSettings();
    void SaveKeybindings();
    bool paletteOpenRequested_ = false, paletteFocusInput_ = false, keybindingsOpen_ = false;
    int paletteSelection_ = 0, paletteScope_ = 0;
    std::array<char, 128> paletteQuery_{}, keybindingFilter_{};
    std::vector<std::string> paletteRecent_;
    std::string keybindingCapture_, keybindingMessage_;
    bool CaptureSceneSnapshot(
        const Scene& scene,
        std::string& snapshot);
    void CommitHistory(
        Scene& scene,
        const std::string& label,
        std::string beforeSnapshot,
        uint64_t selectionBefore);
    bool Undo(Scene& scene);
    bool Redo(Scene& scene);
    void ClearHistory();
    bool CanUndo() const { return history_.CanUndo(); }
    bool CanRedo() const { return history_.CanRedo(); }
    void HandleTransformHistoryItem(Scene& scene, GameObject& gameObject);
    void DrawInspector(Scene& scene);
    bool DrawPrefabInspector(Scene& scene, GameObject& gameObject);
    void DrawTransformInspector(Scene& scene, GameObject& gameObject);
    void DrawComponentInspector(Component& component);
    void DrawRendererInspector(RendererComponent& renderer);
    void DrawModelRendererInspector(ModelRendererComponent& renderer);
    void DrawSpriteRendererInspector(SpriteRendererComponent& renderer);
    void DrawPrimitiveRendererInspector(PrimitiveRendererComponent& renderer);
    void DrawParticleEmitterInspector(ParticleEmitterComponent& emitter);
    void DrawPrefabInstanceInspector(PrefabInstanceComponent& prefab);
    void DrawLightInspector(LightComponent& light);
    void DrawCameraInspector(CameraComponent& camera);
    void DrawColliderInspector(ColliderComponent& collider);
    void DrawRigidbodyInspector(RigidbodyComponent& rigidbody);
    std::string nodeControlMigrationGraph_, nodeControlMigrationRevision_;
    std::vector<std::string> nodeControlMigrationChanges_;
    uint64_t nodeControlMigrationOwner_ = 0;
    void DrawNodeControlMigration(CharacterMotorComponent&);
    void DrawCharacterMotorInspector(CharacterMotorComponent& motor);
    void DrawPlayerCameraRigInspector(PlayerCameraRig& rig);
    void TrackControllerEdit(Component& component,bool changed,const std::function<void()>& before,const std::function<void()>& after);
    void DrawVisualScriptInspector(VisualScriptComponent& script);
    void DrawCustomizationInspector(Scene&,GameObject&);
    void DrawCustomizationDialog(Scene&);
    void RequestCustomizationSave(GameObject&,uint64_t script = 0);
    bool customizationOpen_=false,customizationSwitch_=true;
    int customizationScope_=0;
    uint64_t customizationRoot_=0,customizationScript_=0;
    std::array<char,128> customizationName_{};
    std::array<char,1024> customizationFolder_{};
    AssetCustomizationService::Plan customizationPlan_;
    void DrawAddComponent(GameObject& gameObject, Scene& scene);

    AssetManager* assetManager_ = nullptr;
    PrefabManager* prefabManager_ = nullptr;
    Graphics* graphics_ = nullptr;
    InputManager* inputManager_ = nullptr;
    int defaultTextureHandle_ = -1;
    std::string defaultTextureGuid_;
    uint64_t selectedGameObjectId_ = 0;
    uint64_t debugStopSerial_ = 0;
    uint64_t renamingGameObjectId_ = 0;
    bool focusHierarchyRename_ = false;
    bool openHierarchyRenamePopup_ = false;
    HierarchyAction hierarchyAction_{};
    std::array<char, 128> hierarchyRenameBuffer_{};
    EditorHistory history_;
    std::string transformBeforeSnapshot_;
    uint64_t transformEditingGameObjectId_ = 0;
    uint64_t transformSelectionBefore_ = 0;
    int addComponentType_ = 0;
    std::string controllerBeforeSnapshot_;
    uint64_t controllerSelection_=0;
    std::string addModelGuid_;
    std::array<char, 260> scenePath_{};
    SceneSerializer sceneSerializer_;
    ShaderGraphEditor shaderGraphEditor_;
    EditorMaterialAssets materialAssets_;
    EditorPostEffects postEffectsEditor_;
    void DrawMaterialSlotPopup(Scene& scene);
    bool pendingMaterialPopup_ = false;
    std::string pendingMaterialGuid_;
    uint64_t pendingMaterialObject_ = 0;
    VisualScriptEditor visualScriptEditor_;
    std::string lastMessage_;
    std::string sceneMessage_;
    bool isPlaying_ = false;
    bool resetDockLayoutRequested_ = false;
    bool focusSceneViewRequested_ = false;
    bool viewportVisible_ = false;
    bool viewportHovered_ = false;
    bool hasViewportMode_ = false;
    bool lastViewportWasPlay_ = false;
    bool showSceneGizmos_ = true;
    bool showSceneGrid_ = true;

    bool transformGizmoHovered_ = false;
    bool transformGizmoActive_ = false;
    bool transformGizmoKeyboardMode_ = false;
    TransformGizmoOperation transformGizmoOperation_ =
        TransformGizmoOperation::Translate;
    TransformGizmoAxis transformGizmoAxis_ = TransformGizmoAxis::None;
    TransformGizmoSpace transformGizmoSpace_ =
        TransformGizmoSpace::Global;
    uint64_t transformGizmoGameObjectId_ = 0;
    TransformData transformGizmoInitialTransform_{};
    Matrix4x4 transformGizmoInitialWorldMatrix_ = MakeIdentity4x4();
    Vector3 transformGizmoInitialWorldPosition_{};
    float transformGizmoStartMouseX_ = 0.0f;
    float transformGizmoStartMouseY_ = 0.0f;
    float transformGizmoCenterX_ = 0.0f;
    float transformGizmoCenterY_ = 0.0f;
    std::string transformGizmoBeforeSnapshot_;
    uint32_t viewportWidth_ = 1;
    uint32_t viewportHeight_ = 1;
    PlayModeRequest playModeRequest_ = PlayModeRequest::None;
    InputPanel inputPanel_;
    PerformancePanel performancePanel_;
    LightingPanel lightingPanel_;
    SoundPanel soundPanel_;
};
