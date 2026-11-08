#include "Editor.h"

#include "GameObject.h"
#include "Graphics.h"
#include "PrefabManager.h"
#include "Scene.h"
#include "ModelRendererComponent.h"
#include "Model.h"
#include "EditorCommands.h"
#include "FrameProfiler.h"

#include <algorithm>
#include <iterator>
#include <utility>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#endif

void Editor::Initialize(
    AssetManager* assetManager,
    PrefabManager* prefabManager,
    Graphics* graphics,
    InputManager* inputManager,
    int defaultTextureHandle,
    std::string defaultTextureGuid,
    std::string defaultModelGuid) {
    assetManager_ = assetManager;
    prefabManager_ = prefabManager;
    graphics_ = graphics;
    inputManager_ = inputManager;
    defaultTextureHandle_ = defaultTextureHandle;
    defaultTextureGuid_ = std::move(defaultTextureGuid);
    sceneSerializer_.Initialize(
        assetManager,
        graphics,
        inputManager,
        defaultTextureHandle,
        defaultTextureGuid_);
    history_.Initialize(&sceneSerializer_);
    history_.SetAssetManager(assetManager_);
    assetBrowser_.Initialize(assetManager_);
    assetBrowser_.findLock = [this](const std::string& path) { return FindTeamLockFor(path); };
    assetBrowser_.requestLock = [this](const std::string& path, bool acquire) { RequestTeamLockFor(path, acquire); };
    materialAssets_.Initialize(assetManager_, graphics_);
    postEffectsEditor_.Initialize(assetManager_, graphics_);
    shaderGraphEditor_.SetMaterialCreatedHandler([this](const std::string& guid) {
        materialAssets_.Open(guid, lastMessage_);
        assetBrowser_.Refresh();
    });
    shaderGraphEditor_.Initialize(graphics_);
    shaderGraphEditor_.SetAssets(assetManager_);
    shaderGraphEditor_.SetEditMode(ShaderGraphEditor::EditMode::Simple);

    addModelGuid_ = std::move(defaultModelGuid);

    constexpr char kDefaultScenePath[] = "Resources/Scenes/MainScene.json";
    std::copy(
        std::begin(kDefaultScenePath),
        std::end(kDefaultScenePath),
        scenePath_.begin());
}

void Editor::Draw(EditorContext& context) {
#ifdef USE_IMGUI
    Scene& scene = context.scene;
    isPlaying_ = context.isPlaying;
    ApplyKeptValues(scene); // The first frame after stopping, before anything draws the scene.
    if (isPlaying_ && mapEdit_.active) EndMapEdit(scene); // Playing shows the game, not the map tools.
    const auto session = scene.GetGameSession();
    if (context.isPlaying && session != nullptr && session->GetDebugStopSerial() != debugStopSerial_) {
        debugStopSerial_ = session->GetDebugStopSerial();
        if (session->GetStoppedOwnerId() != 0) { selectedGameObjectId_ = session->GetStoppedOwnerId(); }
    }
    const bool executionLocked = scene.HasPendingDebugFrame();
    ImGui::BeginDisabled(executionLocked);
    { CG2_PROFILE("editor: dock"); DrawDockSpace(); }
    { CG2_PROFILE("editor: viewports"); DrawViewportWindows(scene, context.isPlaying); }
    { CG2_PROFILE("editor: ui editor"); uiEditorView_.Draw(*this, scene, context.isPlaying || executionLocked); }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(prefabDocuments_.IsOpen());
    { CG2_PROFILE("editor: play toolbar"); DrawPlayModeToolbar(scene, context.isPlaying, context.playModeMessage); }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(executionLocked);
    { CG2_PROFILE("editor: composition"); if(!prefabDocuments_.IsOpen())compositionView_.Draw(*this, scene, context.isPlaying); }
    // Map editing uses G, R and the number keys itself; the editor shortcuts wait, Undo stays.
    { CG2_PROFILE("editor: shortcuts"); if (!executionLocked) { HandleUndoRedoShortcuts(scene); if (!mapEdit_.active) ProcessEditorCommands(); } }
    { CG2_PROFILE("editor: assets"); assetBrowser_.Draw(context.isPlaying||executionLocked); }
    DrawMaterialSlotPopup(scene);
    { CG2_PROFILE("editor: hierarchy"); DrawHierarchy(scene); }
    { CG2_PROFILE("editor: inspector"); DrawInspector(scene); }
    DrawCustomizationDialog(scene);
    { CG2_PROFILE("editor: coauthor"); coauthorEditor_.Draw(*this,scene,context.isPlaying||executionLocked); }
    { CG2_PROFILE("editor: input panel"); inputPanel_.Draw(inputManager_); }
    { CG2_PROFILE("editor: game settings"); DrawGameSettings(scene); }
    if (!experienceLoaded_ && teamReady_) {
        experienceLoaded_ = true;
        EditorExperience::Level saved = EditorExperience::Level::Simple;
        // Nothing saved yet: someone new to this folder starts with the simple view.
        SetExperience(EditorExperience::Load(teamRoot_, saved) ? saved : EditorExperience::Level::Simple, false);
    }
    // The simple view leaves out the panels where a wrong click can break the look of the game.
    const bool advancedPanels = EditorExperience::ShowsAdvancedPanels(experience_);
    if (graphics_ && advancedPanels)
        graphics_->Renderer().DrawEditor(context.isPlaying || executionLocked);
    { CG2_PROFILE("editor: team"); DrawTeamWorkspace(scene); }
    { CG2_PROFILE("editor: checks"); UpdateEditorChecks(scene); }
    { CG2_PROFILE("editor: problems"); problemsPanel_.Draw(*this, scene, context.isPlaying); }
    { CG2_PROFILE("editor: guide"); DrawGuide(scene); }
    { CG2_PROFILE("editor: map inventory"); DrawMapInventory(scene); }
    if (advancedPanels) {
        performancePanel_.Draw();
        lightingPanel_.Draw(
            graphics_, graphics_ != nullptr
            ? graphics_->GetLightingManager()
            : nullptr);
    }
    { CG2_PROFILE("editor: sound"); soundPanel_.Draw(scene,context.isPlaying); }
    std::shared_ptr<Model> previewModel;
    if (auto* object = scene.FindGameObject(selectedGameObjectId_))
        if (auto* model = object->GetComponent<ModelRendererComponent>())
            previewModel = model->GetSharedModel();
    shaderGraphEditor_.SetPreviewModel(previewModel);
    if (previewModel && !context.isPlaying && !executionLocked) {
        const auto selected = selectedGameObjectId_;
        shaderGraphEditor_.SetApplyHandler(
            [this, &scene, selected](const std::string& name, std::string& error) {
                auto* object = scene.FindGameObject(selected);
                auto* renderer = object ? object->GetComponent<ModelRendererComponent>() : nullptr;
                if (!renderer || !renderer->GetSharedModel()) {
                    error = "適用するモデルを選択してください。";
                    return false;
                }
                const auto count = renderer->GetSharedModel()->GetMaterialCount();
                std::vector<std::shared_ptr<Material>> materials;
                for (uint32_t i = 0; i < count; ++i) {
                    auto m = graphics_->CreateMaterial(name);
                    if (!m) {
                        error = "材質を作成できません。";
                        return false;
                    }
                    materials.push_back(std::move(m));
                }
                if (!count) {
                    error = "モデルに材質がありません。";
                    return false;
                }
                std::string before;
                if (!CaptureSceneSnapshot(scene, before)) {
                    error = lastMessage_;
                    return false;
                }
                for (uint32_t i = 0; i < count; ++i)
                    renderer->SetShaderMaterial(i, materials[i]);
                CommitHistory(scene, "シェーダーをモデルへ適用", std::move(before), selected);
                return true;
            });
    } else
        shaderGraphEditor_.SetApplyHandler({});
    shaderGraphEditor_.SetMaterialAssetLocked(context.isPlaying || executionLocked);
    { CG2_PROFILE("editor: shader graph"); shaderGraphEditor_.Draw(); }
    shaderGraphEditor_.SetApplyHandler({});
    postEffectsEditor_.Draw(context.isPlaying || executionLocked, [this](const std::string& guid) {
        const auto path = assetManager_->GetAssetPath(guid);
        if (!path.empty())
            shaderGraphEditor_.OpenLinkedDocument(std::filesystem::path(
                std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size())));
    });
    materialAssets_.Draw(
        context.isPlaying || executionLocked, previewModel, [this](const std::string& guid) {
            const auto path = assetManager_->GetAssetPath(guid);
            if (!path.empty())
                shaderGraphEditor_.OpenLinkedDocument(std::filesystem::path(
                    std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size())));
        });
    ImGui::EndDisabled();
    { CG2_PROFILE("editor: visual script"); if(!scriptAssets_.Draw(context.isPlaying||executionLocked,lastMessage_))visualScriptEditor_.Draw(scene.FindGameObject(selectedGameObjectId_)); }
    { CG2_PROFILE("editor: palette"); DrawCommandPalette(); }
    DrawKeybindingsWindow();
    if(visualScriptEditor_.TakeCustomizationSaveRequest())if(auto* object=scene.FindGameObject(selectedGameObjectId_))RequestCustomizationSave(*object);
    {std::string graph;auto asset=visualScriptEditor_.TakeBehaviorAssetRequest(graph);if(asset.empty())asset=scriptAssets_.TakeBehaviorRequest(graph);
     if(!asset.empty()&&assetManager_&&!context.isPlaying&&!executionLocked){if(scriptAssets_.Open(*assetManager_,scene,asset,lastMessage_)){scriptAssets_.FocusBehavior(asset,graph);focusScriptAssetRequested_=true;}}}

    { CG2_PROFILE("editor: script sync"); if(!context.isPlaying&&!executionLocked){std::string error;if(!scriptAssets_.Synchronize(scene,error))lastMessage_=error;else if(compositionEnabled_&&!scriptAssets_.SynchronizeShared(documents_,error))lastMessage_=error;} }
    { CG2_PROFILE("editor: ui history"); if(!isPlaying_&&!ImGui::IsAnyItemActive()) { CommitUIHistory(scene); CommitParameterHistory(scene); } }
    if(focusScriptAssetRequested_){if(auto* view=ImGui::FindWindowByName("ビジュアルスクリプト###Visual Script");view&&!view->Appearing){ImGui::FocusWindow(view);if(view->DockNode&&view->DockNode->TabBar)view->DockNode->TabBar->NextSelectedTabId=view->TabId;focusScriptAssetRequested_=false;}}
    if (focusSceneViewRequested_) {
        if (auto* view=ImGui::FindWindowByName("シーンビュー###Scene View"); view!=nullptr&&!view->Appearing) {
            ImGui::FocusWindow(view);
            if(view->DockNode!=nullptr&&view->DockNode->TabBar!=nullptr) { view->DockNode->TabBar->NextSelectedTabId=view->TabId; }
            focusSceneViewRequested_=false;
        }
    }
    if (compositionEnabled_ && !prefabDocuments_.IsOpen() && !context.isPlaying &&
        !executionLocked && !transformGizmoActive_ && !uiEditorView_.Active() &&
        !ImGui::IsAnyItemActive() && ImGui::GetTime() >= nextDocumentCapture_) {
        nextDocumentCapture_ = ImGui::GetTime() + 0.25;
        CG2_PROFILE("editor: document capture"); std::string error; if (!documents_.Capture(scene, error)) { lastMessage_ = error; }
    }
    CaptureKeptValues(scene);
    DrawPlayModeFrame();
#else
    (void)context;
#endif
}

Editor::PlayModeRequest Editor::ConsumePlayModeRequest() {
    const PlayModeRequest request = playModeRequest_;
    playModeRequest_ = PlayModeRequest::None;
    return request;
}

void Editor::ResetSceneContext(Scene& scene) {
    coauthorEditor_.Reset();
    customizationOpen_=false;customizationRoot_=0;customizationPlan_={};
    controllerBeforeSnapshot_.clear();
#ifdef USE_IMGUI
    debugStopSerial_ = 0;
    visualScriptEditor_ = VisualScriptEditor{};
    if (compositionEnabled_ && !scene.IsRuntimeUpdateEnabled()) {
        RestoreCompositionEditor(scene);
    } else {
        ClearHistory();
        if (!scene.IsRuntimeUpdateEnabled())
            uiEditorView_ = UIEditorView{};
    }
    isPlaying_ = scene.IsRuntimeUpdateEnabled();
    transformGizmoActive_ = false;
    transformGizmoKeyboardMode_ = false;
    transformGizmoGameObjectId_ = 0;
    transformGizmoBeforeSnapshot_.clear();
    // Scene複製ではIDを維持するため、同じIDがある場合は選択状態も維持できる。
    if (scene.FindGameObject(selectedGameObjectId_) == nullptr) {
        selectedGameObjectId_ = 0;
    }
#else
    (void)scene;
#endif
}

#ifdef USE_IMGUI

void Editor::HandleUndoRedoShortcuts(Scene& scene) {
    if (compositionView_.HasFocus() || !ImGui::GetCurrentContext()->OpenPopupStack.empty() ||
        EditorCommands::IsDocumentScope(EditorCommands::Get().FocusScope())) {
        return;
    }
    // 文字入力やTransformドラッグ中のCtrl+ZをEditor全体のUndoにしない。
    if (ImGui::IsAnyItemActive() || transformGizmoActive_ || uiEditorView_.Active()) {
        return;
    }

    if (EditorCommands::Pressed("edit.undo")) {
        Undo(scene);
    } else if (EditorCommands::Pressed("edit.redo")) {
        Redo(scene);
    }
}

bool Editor::CaptureSceneSnapshot(
    const Scene& scene,
    std::string& snapshot) {
    return history_.Capture(scene, snapshot, lastMessage_);
}

void Editor::CommitHistory(
    Scene& scene,
    const std::string& label,
    std::string beforeSnapshot,
    uint64_t selectionBefore) {
    history_.Commit(
        scene,
        label,
        std::move(beforeSnapshot),
        selectionBefore,
        selectedGameObjectId_,
        lastMessage_);
}

bool Editor::Undo(Scene& scene) {
    if (transformGizmoActive_) {
        if (GameObject* gameObject =
            scene.FindGameObject(transformGizmoGameObjectId_)) {
            EndTransformGizmo(scene, *gameObject, true);
        }
        return false;
    }
    if (compositionEnabled_&&!prefabDocuments_.IsOpen()) { std::string error; if (!documents_.Capture(scene,error)) { lastMessage_=error; return false; } }
    if(prefabDocuments_.IsOpen()&&prefabManager_&&!prefabDocuments_.Capture(scene,*prefabManager_,lastMessage_))return false;
    history_.SetAssetManager(assetManager_);
    if (!history_.Undo(scene, selectedGameObjectId_, lastMessage_)) {
        return false;
    }
    if (compositionEnabled_&&!prefabDocuments_.IsOpen()) { std::string error; documents_.RestoreScripts(scene,error,false); }
    if(prefabDocuments_.IsOpen()){std::string error;if(!prefabDocuments_.RestoreScripts(scene,error))lastMessage_=error;}
    if(prefabManager_){
        if(history_.LastOperationChangedFiles()){AfterAssetFilesChanged(scene,history_.LastAssetFiles(),history_.LastWasRedo());AfterPrefabFilesChanged(scene);if(!history_.LastAssetFiles())prefabDocuments_.AcceptDiskRevision(*prefabManager_);}
        else if(!prefabDocuments_.IsOpen()){std::string error;if(!prefabManager_->SynchronizeScene(scene,error))lastMessage_=error;}
    }
    hierarchyAction_ = {};
    renamingGameObjectId_ = 0;
    openHierarchyRenamePopup_ = false;
    focusHierarchyRename_ = false;
    transformBeforeSnapshot_.clear();
    transformEditingGameObjectId_ = 0;
    transformSelectionBefore_ = 0;
    return true;
}

bool Editor::Redo(Scene& scene) {
    if (transformGizmoActive_) {
        if (GameObject* gameObject =
            scene.FindGameObject(transformGizmoGameObjectId_)) {
            EndTransformGizmo(scene, *gameObject, true);
        }
        return false;
    }
    if (compositionEnabled_&&!prefabDocuments_.IsOpen()) { std::string error; if (!documents_.Capture(scene,error)) { lastMessage_=error; return false; } }
    if(prefabDocuments_.IsOpen()&&prefabManager_&&!prefabDocuments_.Capture(scene,*prefabManager_,lastMessage_))return false;
    history_.SetAssetManager(assetManager_);
    if (!history_.Redo(scene, selectedGameObjectId_, lastMessage_)) {
        return false;
    }
    if (compositionEnabled_&&!prefabDocuments_.IsOpen()) { std::string error; documents_.RestoreScripts(scene,error,false); }
    if(prefabDocuments_.IsOpen()){std::string error;if(!prefabDocuments_.RestoreScripts(scene,error))lastMessage_=error;}
    if(prefabManager_){
        if(history_.LastOperationChangedFiles()){AfterAssetFilesChanged(scene,history_.LastAssetFiles(),history_.LastWasRedo());AfterPrefabFilesChanged(scene);if(!history_.LastAssetFiles())prefabDocuments_.AcceptDiskRevision(*prefabManager_);}
        else if(!prefabDocuments_.IsOpen()){std::string error;if(!prefabManager_->SynchronizeScene(scene,error))lastMessage_=error;}
    }
    hierarchyAction_ = {};
    renamingGameObjectId_ = 0;
    openHierarchyRenamePopup_ = false;
    focusHierarchyRename_ = false;
    transformBeforeSnapshot_.clear();
    transformEditingGameObjectId_ = 0;
    transformSelectionBefore_ = 0;
    return true;
}

void Editor::ClearHistory() {
    controllerBeforeSnapshot_.clear();
    parameterBeforeSnapshot_.clear();parameterPreview_={};
    uiBeforeSnapshot_.clear();uiEditingObjectId_=0;
    history_.Clear();
    hierarchyAction_ = {};
    renamingGameObjectId_ = 0;
    openHierarchyRenamePopup_ = false;
    focusHierarchyRename_ = false;
    transformBeforeSnapshot_.clear();
    transformEditingGameObjectId_ = 0;
    transformSelectionBefore_ = 0;
}

#endif
