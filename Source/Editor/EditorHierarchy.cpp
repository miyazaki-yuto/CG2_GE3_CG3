#include "Editor.h"
#include "EditorCommands.h"

#include "CameraComponent.h"
#include "DebugCamera.h"
#include "ColliderComponent.h"
#include "Component.h"
#include "GameObject.h"
#include "Graphics.h"
#include "InputManager.h"
#include "LightComponent.h"
#include "Material.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "ParticleEmitterComponent.h"
#include "PrefabInstanceComponent.h"
#include "PrimitiveRendererComponent.h"
#include "RendererComponent.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "ShaderManager.h"
#include "SpriteRendererComponent.h"
#include "TransformComponent.h"
#include "VisualScriptComponent.h"
#include "UIElementComponent.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <utility>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

void Editor::DrawHierarchy(Scene& scene) {
    ImGui::Begin("ヒエラルキー###Hierarchy");
    ImGui::Text("シーン: %s", scene.GetName().c_str());
    // Who has this scene, so nobody starts changing it without knowing (git lfs lock).
    if (const auto* lock = compositionEnabled_ && !prefabDocuments_.IsOpen() ? FindTeamLock(documents_.ActiveGuid()) : nullptr) {
        if (lock->mine) {
            ImGui::TextColored({0.45f, 0.7f, 1.0f, 1}, "自分が編集中のシーンです。");
        } else {
            ImGui::TextColored({1.0f, 0.68f, 0.3f, 1}, "%s さんが編集中のシーンです。変更する前に声をかけてください。",
                               lock->owner.empty() ? "だれか" : lock->owner.c_str());
        }
    }
    DrawSceneFileControls(scene);
    ImGui::Separator();

    ImGui::BeginDisabled(!CanUndo());
    if (ImGui::Button("元に戻す###Undo")) {
        Undo(scene);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!CanRedo());
    if (ImGui::Button("やり直す###Redo")) {
        Redo(scene);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("Ctrl+Z / Ctrl+Y");
    ImGui::Separator();
    bool hierarchyOrder = scene.UsesHierarchyDrawOrder();
    ImGui::BeginDisabled(isPlaying_ || scene.HasPendingDebugFrame());
    if (ImGui::Checkbox("一覧の上を手前に描画###HierarchyDrawOrder", &hierarchyOrder)) {
        std::string snapshot;
        if (CaptureSceneSnapshot(scene, snapshot)) {
            scene.SetHierarchyDrawOrder(hierarchyOrder);
            CommitHistory(scene, "ヒエラルキーの描画順を変更", std::move(snapshot),
                          selectedGameObjectId_);
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "UI・画像・半透明の各描画段階で適用します。親の背景は子の奥、不透明3Dは奥行きで前後を決めます。OFFでは従来の数値順です。");
    ImGui::TextDisabled("行の上端/下端へドラッグで並べ替え、中央で子へ移動");

    // よく使う操作は上部ボタンから、同じ操作は右クリックメニューからも実行できる。
    if (ImGui::Button("＋ 作成###CreateRoot")) {
        hierarchyAction_ = { HierarchyActionType::CreateRoot, 0, 0 };
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(isPlaying_);
    if (ImGui::Button("ライトを作成###CreateLight"))
        ImGui::OpenPopup("CreateLightMenu");
    if (ImGui::BeginPopup("CreateLightMenu")) {
        if (ImGui::MenuItem("平行光源###CreateDirectionalLight"))
            hierarchyAction_ = {HierarchyActionType::CreateDirectionalLight, 0, 0};
        if (ImGui::MenuItem("点光源###CreatePointLight"))
            hierarchyAction_ = {HierarchyActionType::CreatePointLight, 0, 0};
        if (ImGui::MenuItem("スポットライト###CreateSpotLight"))
            hierarchyAction_ = {HierarchyActionType::CreateSpotLight, 0, 0};
        ImGui::EndPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool hasSelection =
        scene.FindGameObject(selectedGameObjectId_) != nullptr;
    ImGui::BeginDisabled(!hasSelection);
    if (ImGui::Button("複製###Duplicate")) {
        hierarchyAction_ = {
            HierarchyActionType::Duplicate, selectedGameObjectId_, 0
        };
    }
    ImGui::SameLine();
    if (ImGui::Button("削除###Delete")) {
        hierarchyAction_ = {
            HierarchyActionType::Delete, selectedGameObjectId_, 0
        };
    }
    ImGui::EndDisabled();

    // Unityに近いF2・Ctrl+D・Deleteのショートカットも用意する。
    // InputText編集中にGameObjectを消さないよう、ItemがActiveな間は受け付けない。
    if (!scene.HasPendingDebugFrame() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::IsAnyItemActive() && hasSelection) {
        const bool moveUp = EditorCommands::Pressed("hierarchy.moveUp");
        if (!isPlaying_ && (moveUp || EditorCommands::Pressed("hierarchy.moveDown"))) {
            hierarchyAction_ = {moveUp
                                    ? HierarchyActionType::MoveUp
                                    : HierarchyActionType::MoveDown,
                                selectedGameObjectId_, 0};
        } else if (EditorCommands::Pressed("hierarchy.rename")) {
            if (GameObject* selected =
                scene.FindGameObject(selectedGameObjectId_)) {
                BeginHierarchyRename(*selected);
            }
        } else if (EditorCommands::Pressed("hierarchy.duplicate")) {
            hierarchyAction_ = {
                HierarchyActionType::Duplicate,
                selectedGameObjectId_,
                0
            };
        } else if (EditorCommands::Pressed("hierarchy.delete")) {
            hierarchyAction_ = {
                HierarchyActionType::Delete,
                selectedGameObjectId_,
                0
            };
        }
    }
    ImGui::Separator();

    for (const std::unique_ptr<GameObject>& gameObject :
        scene.GetGameObjects()) {
        if (!gameObject->IsPendingDestroy() &&
            gameObject->GetParent() == nullptr) {
            DrawHierarchyNode(scene, *gameObject);
        }
    }
    DrawHierarchyEmptyArea(scene);
    DrawHierarchyRenamePopup(scene);
    DrawDeleteConfirm(scene);
    ImGui::End();

    // SceneのvectorとGameObjectのchildrenを走査し終えてから、安全に操作を反映する。
    ExecuteHierarchyAction(scene);
}

void Editor::DrawSceneFileControls(Scene& scene) {
    if(prefabDocuments_.IsOpen()){DrawPrefabDocumentBar(scene);return;}
    // Play中のScene保存は実行時変更をファイルへ残してしまうため無効にする。
    ImGui::BeginDisabled(isPlaying_);
    ImGui::InputText(
        "シーンファイル###SceneFile", scenePath_.data(), scenePath_.size());

    // Ctrl+S belongs to the focused document, so saving a graph does not also save the scene.
    const bool documentFocused = EditorCommands::IsDocumentScope(EditorCommands::Get().FocusScope());
    const bool saveButtonPressed = ImGui::Button("シーンを保存###SaveScene");
    const bool saveRequested = !isPlaying_ && (saveButtonPressed ||
        (!documentFocused && EditorCommands::Pressed("file.save")));
    if (saveRequested) {
        if (compositionEnabled_) { SaveCompositionScene(scene,false); sceneMessage_=lastMessage_; }
        else { sceneSerializer_.Save(scene, scenePath_.data(), sceneMessage_); }
    }
    ImGui::SameLine();
    const bool loadButtonPressed = ImGui::Button("シーンを読み込む###LoadScene");
    const bool loadRequested = !isPlaying_ && (loadButtonPressed ||
        EditorCommands::Pressed("file.open"));
    if (loadRequested && compositionEnabled_) { RequestOpenScene(scenePath_.data()); sceneMessage_=lastMessage_; }
    if (loadRequested && !compositionEnabled_) {
        if (sceneSerializer_.Load(
            scene, scenePath_.data(), sceneMessage_)) {
            // 別Sceneの履歴を現在Sceneへ適用しないよう、読み込み成功時に履歴を初期化する。
            ClearHistory();
            // 読み込んだSceneに同じIDがなければ、古い選択を解除する。
            if (scene.FindGameObject(selectedGameObjectId_) == nullptr) {
                selectedGameObjectId_ = 0;
            }
            lastMessage_.clear();
        }
    }
    ImGui::SameLine();
    {
        const auto& commands = EditorCommands::Get().Commands();
        ImGui::TextDisabled("%s / %s", commands.KeyText("file.save").c_str(), commands.KeyText("file.open").c_str());
    }
    ImGui::EndDisabled();

    if (isPlaying_) {
        ImGui::TextDisabled("プレイモード中はシーンの保存・読み込みを使用できません。");
    }

    if (!sceneMessage_.empty()) {
        ImGui::TextWrapped("%s", sceneMessage_.c_str());
    }
}

void Editor::DrawHierarchyNode(Scene& scene, GameObject& gameObject) {
    if (gameObject.IsPendingDestroy()) {
        return;
    }

    ImGuiTreeNodeFlags flags =
        ImGuiTreeNodeFlags_OpenOnArrow |
        ImGuiTreeNodeFlags_SpanAvailWidth;
    if (selectedGameObjectId_ == gameObject.GetId()) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    if (gameObject.GetChildren().empty()) {
        flags |= ImGuiTreeNodeFlags_Leaf |
            ImGuiTreeNodeFlags_NoTreePushOnOpen;
    }

    // 名前入力は別Popupへ分離し、この行はTreeNodeだけにする。
    // これにより選択・Popup・D&Dの全てが同じTreeNode Itemを安全に参照できる。
    ImGui::PushID(&gameObject);
    const bool opened = ImGui::TreeNodeEx(
        "HierarchyNode",
        flags,
        "%s",
        gameObject.GetName().c_str());
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        selectedGameObjectId_ = gameObject.GetId();
    }
    // A prefab placed here is a file of its own: show who is editing that file.
    if (const auto* prefab = gameObject.GetComponent<PrefabInstanceComponent>(); prefab != nullptr && assetManager_ != nullptr) {
        if (const auto* lock = FindTeamLockFor(assetManager_->GetAssetPath(prefab->GetPrefabGuid()))) {
            const std::string tag = lock->mine ? "自分が編集中" : (lock->owner.empty() ? "だれか" : lock->owner) + " が編集中";
            const ImVec2 rowMin = ImGui::GetItemRectMin(), rowMax = ImGui::GetItemRectMax();
            const ImVec2 size = ImGui::CalcTextSize(tag.c_str());
            const float right = rowMax.x - ImGui::GetFontSize() * 1.8f; // Leaves room for the problem mark.
            const ImVec2 first{right - size.x - 10, rowMin.y + 1}, last{right, rowMax.y - 1};
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(first, last, lock->mine ? IM_COL32(52, 112, 190, 220) : IM_COL32(205, 120, 38, 220), 3);
            draw->AddText({first.x + 5, (rowMin.y + rowMax.y - size.y) * 0.5f}, IM_COL32(255, 255, 255, 255), tag.c_str());
            if (ImGui::IsMouseHoveringRect(first, last)) ImGui::SetTooltip("このPrefabのファイルを、%s。", tag.c_str());
        }
    }
    // A mark at the end of the row when the scene check found something on this object.
    if (const auto mark = sceneIssueMarks_.find(gameObject.GetId()); mark != sceneIssueMarks_.end()) {
        const ImVec2 rowMin = ImGui::GetItemRectMin(), rowMax = ImGui::GetItemRectMax();
        const float size = ImGui::GetFontSize() * 0.8f;
        const ImVec2 center{rowMax.x - size, (rowMin.y + rowMax.y) * 0.5f};
        auto* draw = ImGui::GetWindowDrawList();
        const bool error = mark->second == Diagnostics::Severity::Error;
        if (error) {
            draw->AddCircleFilled(center, size * 0.6f, IM_COL32(220, 70, 60, 255));
        } else {
            draw->AddTriangleFilled({center.x, center.y - size * 0.6f}, {center.x - size * 0.65f, center.y + size * 0.5f},
                                    {center.x + size * 0.65f, center.y + size * 0.5f}, IM_COL32(235, 180, 50, 255));
        }
        draw->AddText({center.x - ImGui::CalcTextSize("!").x * 0.5f, center.y - ImGui::GetFontSize() * 0.5f + (error ? 0.0f : 1.0f)},
                      IM_COL32(20, 20, 20, 255), "!");
        if (ImGui::IsMouseHoveringRect({center.x - size, rowMin.y}, {rowMax.x, rowMax.y})) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28);
            for (const auto& issue : sceneIssues_) {
                if (issue.objectId != gameObject.GetId()) continue;
                ImGui::TextColored(issue.severity == Diagnostics::Severity::Error ? ImVec4(1, .45f, .4f, 1) : ImVec4(1, .78f, .32f, 1), "%s",
                                   issue.title.c_str());
                ImGui::TextDisabled("  %s", issue.hint.c_str());
            }
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
    if (ImGui::IsItemHovered() &&
        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        selectedGameObjectId_ = gameObject.GetId();
        BeginHierarchyRename(gameObject);
    }

    // 右クリックしたGameObjectを操作対象として選択する。
    if (ImGui::BeginPopupContextItem("HierarchyItemContext")) {
        selectedGameObjectId_ = gameObject.GetId();
        if(const auto* prefab=gameObject.GetComponent<PrefabInstanceComponent>();prefab&&!prefabDocuments_.IsOpen())if(ImGui::MenuItem("Prefabを編集###HierarchyOpenPrefab"))RequestOpenPrefab(prefab->GetPrefabGuid());
        if (ImGui::MenuItem("空の子を作成###CreateEmptyChild")) {
            hierarchyAction_ = {
                HierarchyActionType::CreateChild, gameObject.GetId(), 0
            };
        }
        if (ImGui::MenuItem("名前を変更###Rename", "F2")) {
            BeginHierarchyRename(gameObject);
        }
        if (ImGui::MenuItem("複製###Duplicate", "Ctrl+D")) {
            hierarchyAction_ = {
                HierarchyActionType::Duplicate, gameObject.GetId(), 0
            };
        }
        if (ImGui::MenuItem(
            "親子関係を解除###Unparent", nullptr, false,
            gameObject.GetParent() != nullptr)) {
            hierarchyAction_ = {
                HierarchyActionType::Unparent, gameObject.GetId(), 0
            };
        }
        ImGui::Separator();
        ImGui::BeginDisabled(isPlaying_ || scene.HasPendingDebugFrame());
        if (ImGui::MenuItem("一番手前へ###MoveFirst"))
            hierarchyAction_ = {HierarchyActionType::MoveFirst, gameObject.GetId(), 0};
        if (ImGui::MenuItem("1つ手前へ###MoveUp", "Alt+↑"))
            hierarchyAction_ = {HierarchyActionType::MoveUp, gameObject.GetId(), 0};
        if (ImGui::MenuItem("1つ奥へ###MoveDown", "Alt+↓"))
            hierarchyAction_ = {HierarchyActionType::MoveDown, gameObject.GetId(), 0};
        if (ImGui::MenuItem("一番奥へ###MoveLast"))
            hierarchyAction_ = {HierarchyActionType::MoveLast, gameObject.GetId(), 0};
        ImGui::EndDisabled();
        ImGui::Separator();
        if (ImGui::MenuItem("削除###Delete", "Delete")) {
            hierarchyAction_ = {
                HierarchyActionType::Delete, gameObject.GetId(), 0
            };
        }
        ImGui::EndPopup();
    }

    // ポインタではなくIDをPayloadへ入れる。Scene側で削除済みならFindが失敗するため安全。
    if (ImGui::BeginDragDropSource()) {
        const GameObject::Id draggedId = gameObject.GetId();
        ImGui::SetDragDropPayload(
            "CG2_GAMEOBJECT_ID", &draggedId, sizeof(draggedId));
        ImGui::Text("%s を移動", gameObject.GetName().c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload(
                "CG2_GAMEOBJECT_ID", ImGuiDragDropFlags_AcceptBeforeDelivery |
                                         ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
            if (payload->DataSize == sizeof(GameObject::Id)) {
                GameObject::Id id = 0;
                std::memcpy(&id, payload->Data, sizeof(id));
                auto* source = scene.FindGameObject(id);
                const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                const float fraction = (ImGui::GetMousePos().y - min.y) / (max.y - min.y);
                const auto placement = fraction < .3f   ? Scene::HierarchyPlacement::Before
                                       : fraction > .7f ? Scene::HierarchyPlacement::After
                                                        : Scene::HierarchyPlacement::LastChild;
                std::string issue;
                const bool valid =
                    source && scene.CanMoveInHierarchy(*source, &gameObject, placement, issue);
                const auto color = valid ? IM_COL32(95, 177, 240, 255) : IM_COL32(220, 85, 85, 255);
                if (placement == Scene::HierarchyPlacement::LastChild)
                    ImGui::GetWindowDrawList()->AddRect(min, max, color);
                else {
                    const float y = placement == Scene::HierarchyPlacement::Before ? min.y : max.y;
                    ImGui::GetWindowDrawList()->AddLine({min.x, y}, {max.x, y}, color, 2);
                }
                if (!valid && !issue.empty())
                    ImGui::SetTooltip("%s", issue.c_str());
                if (valid && payload->IsDelivery())
                    hierarchyAction_ = {placement == Scene::HierarchyPlacement::Before
                                            ? HierarchyActionType::InsertBefore
                                        : placement == Scene::HierarchyPlacement::After
                                            ? HierarchyActionType::InsertAfter
                                            : HierarchyActionType::Reparent,
                                        id, gameObject.GetId()};
            }
        }
        AcceptAssetCreationDrop(gameObject.GetId(),{},false);
        ImGui::EndDragDropTarget();
    }

    if (opened && !gameObject.GetChildren().empty()) {
        for (GameObject* child : gameObject.GetChildren()) {
            if (child != nullptr && !child->IsPendingDestroy()) {
                DrawHierarchyNode(scene, *child);
            }
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void Editor::DrawHierarchyEmptyArea(Scene& /*scene*/) {
    ImGui::TextDisabled(
        "ここへドラッグするとGameObjectをシーン直下へ移動します。");

    // 残りの空白を1つの大きなD&Dターゲットにする。
    // 高さが残っていない場合も最低40pxを確保し、必ずドロップできるようにする。
    ImVec2 emptySize = ImGui::GetContentRegionAvail();
    emptySize.x = (std::max)(emptySize.x, 1.0f);
    emptySize.y = (std::max)(emptySize.y, 40.0f);
    ImGui::InvisibleButton("HierarchyRootDropArea", emptySize);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        selectedGameObjectId_ = 0;
    }

    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload =
            ImGui::AcceptDragDropPayload("CG2_GAMEOBJECT_ID")) {
            if (payload->IsDelivery() &&
                payload->DataSize == sizeof(GameObject::Id)) {
                GameObject::Id draggedId = 0;
                std::memcpy(
                    &draggedId, payload->Data, sizeof(draggedId));
                hierarchyAction_ = {
                    HierarchyActionType::Unparent, draggedId, 0
                };
            }
        }
        AcceptAssetCreationDrop(0,{},false);
        ImGui::EndDragDropTarget();
    }

    // Hierarchyの空白を右クリックしたときのScene用メニュー。
    if (ImGui::BeginPopupContextItem("HierarchyEmptyContext")) {
        if (ImGui::MenuItem("空のGameObjectを作成###CreateEmpty")) {
            hierarchyAction_ = { HierarchyActionType::CreateRoot, 0, 0 };
        }
        if (ImGui::MenuItem("スポットライトを作成###CreateSpotLight", nullptr, false, !isPlaying_))
            hierarchyAction_ = {HierarchyActionType::CreateSpotLight, 0, 0};
        ImGui::EndPopup();
    }
}

void Editor::DrawHierarchyRenamePopup(Scene& scene) {
    if (openHierarchyRenamePopup_) {
        ImGui::OpenPopup("GameObject名を変更###Rename GameObject");
        openHierarchyRenamePopup_ = false;
    }

    if (!ImGui::BeginPopupModal(
        "GameObject名を変更###Rename GameObject", nullptr,
        ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    GameObject* target = scene.FindGameObject(renamingGameObjectId_);
    if (target == nullptr) {
        renamingGameObjectId_ = 0;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    ImGui::Text("GameObject: %s", target->GetName().c_str());
    if (focusHierarchyRename_) {
        ImGui::SetKeyboardFocusHere();
        focusHierarchyRename_ = false;
    }
    const bool enterPressed = ImGui::InputText(
        "新しい名前###NewName",
        hierarchyRenameBuffer_.data(),
        hierarchyRenameBuffer_.size(),
        ImGuiInputTextFlags_AutoSelectAll |
        ImGuiInputTextFlags_EnterReturnsTrue);

    const bool confirm = enterPressed || ImGui::Button("変更###ConfirmRename");
    ImGui::SameLine();
    const bool cancel = ImGui::Button("キャンセル###CancelRename") ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (confirm) {
        target->SetName(
            hierarchyRenameBuffer_[0] != '\0'
            ? hierarchyRenameBuffer_.data()
            : "GameObject");
        renamingGameObjectId_ = 0;
        lastMessage_ = "GameObject名を変更しました。";
        ImGui::CloseCurrentPopup();
    } else if (cancel) {
        renamingGameObjectId_ = 0;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Editor::ExecuteHierarchyAction(Scene& scene) {
    if (isPlaying_ || scene.HasPendingDebugFrame()) {
        hierarchyAction_ = {};
        return;
    }
    // 先に予約を空へ戻す。処理中に失敗しても翌フレームへ同じ操作を持ち越さない。
    const HierarchyAction action = hierarchyAction_;
    hierarchyAction_ = {};

    if (action.type == HierarchyActionType::None) {
        return;
    }

    // 操作前のSceneを1回だけ記録し、成功した分岐だけafterと組にして履歴へ追加する。
    std::string beforeSnapshot;
    const uint64_t selectionBefore = selectedGameObjectId_;
    if (!CaptureSceneSnapshot(scene, beforeSnapshot)) {
        return;
    }

    switch (action.type) {
    case HierarchyActionType::None:
        return;

    case HierarchyActionType::CreateRoot: {
        GameObject& created = scene.CreateGameObject("GameObject");
        selectedGameObjectId_ = created.GetId();
        lastMessage_ = "GameObjectを作成しました。";
        CommitHistory(
            scene, "GameObjectを作成",
            std::move(beforeSnapshot), selectionBefore);
        return;
    }

    case HierarchyActionType::CreateDirectionalLight:
    case HierarchyActionType::CreatePointLight:
    case HierarchyActionType::CreateSpotLight: {
        if (isPlaying_)
            return;
        const bool spot = action.type == HierarchyActionType::CreateSpotLight;
        const auto type = spot ? LightComponent::LightType::Spot
                          : action.type == HierarchyActionType::CreateDirectionalLight
                              ? LightComponent::LightType::Directional
                              : LightComponent::LightType::Point;
        auto& created = scene.CreateGameObject(spot ? "Spot Light"
                                               : type == LightComponent::LightType::Point
                                                   ? "Point Light"
                                                   : "Directional Light");
        Vector3 target{};
        if (graphics_ && graphics_->GetEditorCamera())
            target = graphics_->GetEditorCamera()->GetTarget();
        created.GetTransform().SetLocalPosition(target + Vector3{0, 5, 0});
        created.GetTransform().SetLocalRotation({1.57079632679f, 0, 0});
        auto* light = created.AddComponent<LightComponent>(
            graphics_ ? graphics_->GetLightingManager() : nullptr, type);
        light->SetLightEnabled(true);
        light->ApplyLight();
        selectedGameObjectId_ = created.GetId();
        lastMessage_ =
            spot ? "スポットライトを作成しました。選択すると内側・外側の照射範囲を表示します。"
                 : "ライトを作成しました。";
        CommitHistory(scene, spot ? "スポットライトを作成" : "ライトを作成",
                      std::move(beforeSnapshot), selectionBefore);
        return;
    }

    case HierarchyActionType::CreateChild: {
        GameObject* parent = scene.FindGameObject(action.sourceId);
        if (parent == nullptr) {
            lastMessage_ = "作成に失敗しました: 親が見つかりません。";
            return;
        }

        GameObject& created = scene.CreateGameObject("GameObject");
        if (!created.SetParent(parent)) {
            scene.DestroyGameObject(created);
            lastMessage_ = "作成に失敗しました: 親を設定できません。";
            return;
        }
        selectedGameObjectId_ = created.GetId();
        lastMessage_ = "子GameObjectを作成しました。";
        CommitHistory(
            scene, "子GameObjectを作成",
            std::move(beforeSnapshot), selectionBefore);
        return;
    }

    case HierarchyActionType::Duplicate: {
        const GameObject* source = scene.FindGameObject(action.sourceId);
        if (source == nullptr) {
            lastMessage_ = "複製に失敗しました: GameObjectが見つかりません。";
            return;
        }

        bool skippedComponent = false;
        GameObject* duplicate = DuplicateGameObjectHierarchy(
            scene,
            *source,
            source->GetParent(),
            true,
            skippedComponent);
        if (duplicate == nullptr) {
            lastMessage_ = "複製に失敗しました。";
            return;
        }

        duplicate->SetSiblingIndex(source->GetSiblingIndex());
        selectedGameObjectId_ = duplicate->GetId();
        lastMessage_ = skippedComponent
            ? "複製しました。カメラまたは未対応コンポーネントは除外されました。"
            : "GameObjectを複製しました。";
        CommitHistory(
            scene, "GameObjectを複製",
            std::move(beforeSnapshot), selectionBefore);
        return;
    }

    case HierarchyActionType::Delete: {
        GameObject* target = scene.FindGameObject(action.sourceId);
        if (target == nullptr) {
            lastMessage_ = "削除に失敗しました: GameObjectが見つかりません。";
            return;
        }
        // Something else points at it: say what will break, and let the person decide.
        if (!action.confirmed) {
            auto uses = SceneChecks::UsesOf(scene, target->GetId());
            if (!uses.empty()) {
                pendingDeleteId_ = target->GetId();
                pendingDeleteUses_ = std::move(uses);
                openDeleteConfirm_ = true;
                return;
            }
        }

        // 親を次の選択対象にしてから破棄予約する。子はSceneの既存仕様どおり再帰削除される。
        selectedGameObjectId_ = target->GetParent() != nullptr
            ? target->GetParent()->GetId()
            : 0;
        if (renamingGameObjectId_ == target->GetId()) {
            renamingGameObjectId_ = 0;
        }
        // ModelのGPUリソースを解放する前に、使用中のフレームを完了させる。
        if (graphics_ != nullptr) {
            graphics_->FlushGpu();
        }
        scene.DestroyGameObject(*target);
        lastMessage_ = "GameObjectと子を削除対象にしました。";
        CommitHistory(
            scene, "GameObjectを削除",
            std::move(beforeSnapshot), selectionBefore);
        return;
    }

    case HierarchyActionType::MoveFirst:
    case HierarchyActionType::MoveUp:
    case HierarchyActionType::MoveDown:
    case HierarchyActionType::MoveLast: {
        auto* source = scene.FindGameObject(action.sourceId);
        if (!source || source->IsPendingDestroy())
            return;
        size_t index = source->GetSiblingIndex(), count = 0;
        if (source->GetParent())
            count = source->GetParent()->GetChildren().size();
        else
            for (const auto& object : scene.GetGameObjects())
                if (!object->GetParent())
                    ++count;
        const size_t to = action.type == HierarchyActionType::MoveFirst  ? 0
                          : action.type == HierarchyActionType::MoveLast ? count - 1
                          : action.type == HierarchyActionType::MoveUp
                              ? (index ? index - 1 : 0)
                              : (std::min)(index + 1, count - 1);
        if (to == index)
            return;
        source->SetSiblingIndex(to);
        selectedGameObjectId_ = source->GetId();
        lastMessage_ = "ヒエラルキーの並び順を変更しました。";
        CommitHistory(scene, "ヒエラルキーを並べ替え", std::move(beforeSnapshot), selectionBefore);
        return;
    }
    case HierarchyActionType::Reparent:
    case HierarchyActionType::InsertBefore:
    case HierarchyActionType::InsertAfter:
    case HierarchyActionType::Unparent: {
        auto* source = scene.FindGameObject(action.sourceId);
        auto* target = scene.FindGameObject(action.targetId);
        if (!source) {
            lastMessage_ = "移動元が見つかりません。";
            return;
        }
        const auto placement =
            action.type == HierarchyActionType::InsertBefore  ? Scene::HierarchyPlacement::Before
            : action.type == HierarchyActionType::InsertAfter ? Scene::HierarchyPlacement::After
            : action.type == HierarchyActionType::Unparent    ? Scene::HierarchyPlacement::LastRoot
                                                           : Scene::HierarchyPlacement::LastChild;
        if (!scene.MoveInHierarchy(*source, target, placement, lastMessage_))
            return;
        selectedGameObjectId_ = source->GetId();
        lastMessage_ = "ヒエラルキーの位置を変更しました。";
        CommitHistory(scene, "ヒエラルキーを移動", std::move(beforeSnapshot), selectionBefore);
        return;
    }
    }
}

void Editor::BeginHierarchyRename(const GameObject& gameObject) {
    renamingGameObjectId_ = gameObject.GetId();
    focusHierarchyRename_ = true;
    openHierarchyRenamePopup_ = true;
    hierarchyRenameBuffer_.fill('\0');

    const std::string& name = gameObject.GetName();
    const size_t copyLength = (std::min)(
        name.size(), hierarchyRenameBuffer_.size() - 1);
    std::copy_n(
        name.data(), copyLength, hierarchyRenameBuffer_.data());
}

GameObject* Editor::DuplicateGameObjectHierarchy(
    Scene& scene,
    const GameObject& source,
    GameObject* duplicateParent,
    bool isDuplicateRoot,
    bool& skippedComponent) {
    if (source.IsPendingDestroy()) {
        return nullptr;
    }

    // 複製の最上位だけ "Copy" 名にし、配下の名前と階層構造は元のまま保つ。
    const std::string duplicateName = isDuplicateRoot
        ? MakeDuplicateName(scene, source.GetName())
        : source.GetName();
    GameObject& duplicate = scene.CreateGameObject(duplicateName);
    duplicate.SetActive(source.IsActive());
    duplicate.SetPrefabObjectId(source.GetPrefabObjectId());
    if (duplicateParent != nullptr) {
        duplicate.SetParent(duplicateParent);
    }
    duplicate.GetTransform().GetLocalTransform() =
        source.GetTransform().GetLocalTransform();

    CopyComponentsForDuplicate(source, duplicate, skippedComponent);

    // 子も再帰複製するため、選択したまとまりをそのまま複製できる。
    for (GameObject* child : source.GetChildren()) {
        if (child == nullptr || child->IsPendingDestroy()) {
            continue;
        }
        DuplicateGameObjectHierarchy(
            scene,
            *child,
            &duplicate,
            false,
            skippedComponent);
    }
    return &duplicate;
}

void Editor::CopyComponentsForDuplicate(
    const GameObject& source,
    GameObject& destination,
    bool& skippedComponent) {
    // Component共通の有効状態とRenderer共通設定を最後に揃える小さな補助処理。
    const auto copyCommonState = [](
        const Component& sourceComponent,
        Component& destinationComponent) {
        destinationComponent.SetPrefabComponentId(sourceComponent.GetPrefabComponentId());
        if (const auto* sourceRenderer =
            dynamic_cast<const RendererComponent*>(&sourceComponent)) {
            if (auto* destinationRenderer =
                dynamic_cast<RendererComponent*>(&destinationComponent)) {
                destinationRenderer->SetRenderOrder(
                    sourceRenderer->RendererComponent::GetRenderOrder());
                destinationRenderer->SetBlendMode(
                    sourceRenderer->GetBlendMode());
            }
        }
        destinationComponent.SetEnabled(sourceComponent.IsEnabled());
    };

    for (const std::unique_ptr<Component>& component :
        source.GetComponents()) {
        if (dynamic_cast<const TransformComponent*>(component.get()) != nullptr) {
            continue;
        }

        if (const auto* sourceRenderer =
            dynamic_cast<const ModelRendererComponent*>(component.get())) {
            if (sourceRenderer->GetSharedModel() == nullptr) {
                skippedComponent = true;
                continue;
            }

            // GUIDが同じModelはAssetManagerのGPUリソースを共有する。
            auto* duplicate =
                destination.AddComponent<ModelRendererComponent>(
                    sourceRenderer->GetSharedModel(),
                    sourceRenderer->GetFallbackTextureHandle(),
                    sourceRenderer->GetModelGuid(),
                    sourceRenderer->GetFallbackTextureGuid());
            duplicate->SetColor(sourceRenderer->GetColor());
            duplicate->SetUVTransform(sourceRenderer->GetUVTransform());
            duplicate->SetLightingEnabled(
                sourceRenderer->IsLightingEnabled());
            duplicate->SetFrustumCullingEnabled(
                sourceRenderer->IsFrustumCullingEnabled());
            duplicate->SetLodLevels(sourceRenderer->GetLodLevels());
            std::string animationError;
            duplicate->SetAnimationInitialSettings(sourceRenderer->GetAnimationInitialSettings(),
                                                   animationError);
            if (duplicate->PlayAnimation(
                    sourceRenderer->GetCurrentAnimationIndex(), true)) {
                duplicate->SetAnimationTime(
                    sourceRenderer->GetAnimationTime());
                duplicate->SetAnimationLooping(
                    sourceRenderer->IsAnimationLooping());
                duplicate->SetAnimationPlaybackSpeed(
                    sourceRenderer->GetAnimationPlaybackSpeed());
                if (!sourceRenderer->IsAnimationPlaying()) {
                    duplicate->PauseAnimation();
                }
            }

            // Model本体は共有しても、Inspectorで変更したMaterial設定はGameObject固有。
            // 複製後に片方だけ編集できるよう、TextureとUVの上書き値をSlotごとにコピーする。
            for (uint32_t materialIndex = 0;
                materialIndex < sourceRenderer->GetSharedModel()->GetMaterialCount();
                ++materialIndex) {
                const int textureHandle =
                    sourceRenderer->GetMaterialTextureHandle(materialIndex);
                if (textureHandle >= 0) {
                    duplicate->SetMaterialTextureAsset(
                        materialIndex,
                        textureHandle,
                        sourceRenderer->GetMaterialTextureGuid(materialIndex));
                }
                const int normalTextureHandle =
                    sourceRenderer->GetMaterialNormalTextureHandle(
                        materialIndex);
                if (normalTextureHandle >= 0) {
                    duplicate->SetMaterialNormalTextureAsset(
                        materialIndex,
                        normalTextureHandle,
                        sourceRenderer->GetMaterialNormalTextureGuid(
                            materialIndex));
                }
                if (sourceRenderer->IsMaterialPbrOverridden(materialIndex)) {
                    duplicate->SetMaterialPbrOverridden(materialIndex, true);
                    duplicate->SetMaterialMetallic(
                        materialIndex,
                        sourceRenderer->GetMaterialMetallic(materialIndex));
                    duplicate->SetMaterialRoughness(
                        materialIndex,
                        sourceRenderer->GetMaterialRoughness(materialIndex));
                }
                if (sourceRenderer->IsMaterialUVTransformOverridden(
                    materialIndex)) {
                    duplicate->SetMaterialUVTransformOverridden(
                        materialIndex, true);
                    duplicate->SetMaterialUVTransform(
                        materialIndex,
                        sourceRenderer->GetMaterialUVTransform(materialIndex));
                }
                const std::shared_ptr<Material> sourceShaderMaterial =
                    sourceRenderer->GetShaderMaterial(materialIndex);
                if (sourceShaderMaterial != nullptr && graphics_ != nullptr) {
                    std::shared_ptr<Material> materialCopy =
                        graphics_->CreateMaterial(
                            sourceShaderMaterial->GetShaderName());
                    if (materialCopy != nullptr) {
                        for (const ShaderParameterDefinition& definition :
                            sourceShaderMaterial->
                                GetParameterDefinitions()) {
                            const ShaderParameterValue* value =
                                sourceShaderMaterial->GetParameter(
                                    definition.name);
                            if (value == nullptr) {
                                continue;
                            }
                            switch (definition.type) {
                            case ShaderParameterType::Float:
                                materialCopy->SetFloat(
                                    definition.name, value->floats[0]);
                                break;
                            case ShaderParameterType::Float2:
                                materialCopy->SetFloat2(
                                    definition.name,
                                    value->floats[0],
                                    value->floats[1]);
                                break;
                            case ShaderParameterType::Float3:
                                materialCopy->SetFloat3(
                                    definition.name,
                                    value->floats[0],
                                    value->floats[1],
                                    value->floats[2]);
                                break;
                            case ShaderParameterType::Float4:
                                materialCopy->SetFloat4(
                                    definition.name,
                                    value->floats[0],
                                    value->floats[1],
                                    value->floats[2],
                                    value->floats[3]);
                                break;
                            case ShaderParameterType::Int:
                                materialCopy->SetInt(
                                    definition.name, value->integer);
                                break;
                            case ShaderParameterType::Bool:
                                materialCopy->SetBool(
                                    definition.name,
                                    value->integer != 0);
                                break;
                            }
                        }
                        for (const auto& [id, texture] : sourceShaderMaterial->TextureOverrides())
                            materialCopy->SetTexture(id, texture.guid, texture.srgb);
                        duplicate->SetShaderMaterial(
                            materialIndex, std::move(materialCopy));
                    }
                }
            }
            copyCommonState(*sourceRenderer, *duplicate);
            continue;
        }

        if (const auto* sourceRenderer =
            dynamic_cast<const SpriteRendererComponent*>(component.get())) {
            auto* duplicate =
                destination.AddComponent<SpriteRendererComponent>(
                    sourceRenderer->GetSprite(),
                    sourceRenderer->GetTextureHandle(),
                    sourceRenderer->GetTextureGuid());
            duplicate->SetColor(sourceRenderer->GetColor());
            duplicate->SetUVTransform(sourceRenderer->GetUVTransform());
            copyCommonState(*sourceRenderer, *duplicate);
            continue;
        }

        if (const auto* sourceRenderer =
            dynamic_cast<const PrimitiveRendererComponent*>(component.get())) {
            if (graphics_ == nullptr) {
                skippedComponent = true;
                continue;
            }
            auto* duplicate =
                destination.AddComponent<PrimitiveRendererComponent>(
                    graphics_->GetPrimitiveDrawer(),
                    sourceRenderer->GetPrimitiveType(),
                    sourceRenderer->GetTextureHandle(),
                    sourceRenderer->GetTextureGuid());
            duplicate->SetTriangleVertices(
                sourceRenderer->GetTriangleVertices());
            duplicate->SetColor(sourceRenderer->GetColor());
            duplicate->SetUVTransform(sourceRenderer->GetUVTransform());
            copyCommonState(*sourceRenderer, *duplicate);
            continue;
        }

        if (const auto* sourceEmitter =
            dynamic_cast<const ParticleEmitterComponent*>(component.get())) {
            if (graphics_ == nullptr) {
                skippedComponent = true;
                continue;
            }
            auto* duplicate =
                destination.AddComponent<ParticleEmitterComponent>(
                    graphics_->GetParticleDrawer(),
                    sourceEmitter->GetTextureHandle(),
                    sourceEmitter->GetTextureGuid());
            duplicate->SetMaxParticles(sourceEmitter->GetMaxParticles());
            duplicate->SetEmissionRate(sourceEmitter->GetEmissionRate());
            duplicate->SetBurstCount(sourceEmitter->GetBurstCount());
            duplicate->SetPlayOnAwake(sourceEmitter->IsPlayOnAwake());
            duplicate->SetLifetimeRange(
                sourceEmitter->GetLifetimeMin(),
                sourceEmitter->GetLifetimeMax());
            duplicate->SetSpeedRange(
                sourceEmitter->GetSpeedMin(),
                sourceEmitter->GetSpeedMax());
            duplicate->SetDirection(sourceEmitter->GetDirection());
            duplicate->SetSpread(sourceEmitter->GetSpread());
            duplicate->SetGravity(sourceEmitter->GetGravity());
            duplicate->SetSizeRange(
                sourceEmitter->GetStartSize(),
                sourceEmitter->GetEndSize());
            duplicate->SetStartColor(sourceEmitter->GetStartColor());
            duplicate->SetEndColor(sourceEmitter->GetEndColor());
            duplicate->SetUseAttachedLight(
                sourceEmitter->UsesAttachedLight());
            duplicate->SetInheritLightColor(
                sourceEmitter->InheritsLightColor());
            copyCommonState(*sourceEmitter, *duplicate);
            continue;
        }

        if (const auto* sourceCollider =
            dynamic_cast<const ColliderComponent*>(component.get())) {
            if (graphics_ == nullptr) {
                skippedComponent = true;
                continue;
            }
            auto* duplicate = destination.AddComponent<ColliderComponent>(
                graphics_->GetPrimitiveDrawer(),
                defaultTextureHandle_,
                sourceCollider->GetColliderType());
            duplicate->SetCenterOffset(sourceCollider->GetCenterOffset());
            duplicate->SetRadius(sourceCollider->GetRadius());
            duplicate->SetHeight(sourceCollider->GetHeight());
            if (sourceCollider->GetColliderType() == ColliderComponent::ColliderType::Mesh) {
                std::string error;
                duplicate->SetMeshTriangles(sourceCollider->GetMeshTriangles(), error);
            }
            duplicate->SetHalfExtents(sourceCollider->GetHalfExtents());
            duplicate->SetColliderName(sourceCollider->GetColliderName());
            duplicate->SetTrigger(sourceCollider->IsTrigger());
            duplicate->SetDebugDrawEnabled(
                sourceCollider->IsDebugDrawEnabled());
            copyCommonState(*sourceCollider, *duplicate);
            continue;
        }

        if(const auto* sourceUI=dynamic_cast<const UIElementComponent*>(component.get())) {
            auto* duplicate=destination.AddComponent<UIElementComponent>();duplicate->RestoreState(sourceUI->CaptureState());copyCommonState(*sourceUI,*duplicate);continue;
        }
        if (const auto* sourceBody =
            dynamic_cast<const RigidbodyComponent*>(component.get())) {
            auto* duplicate =
                destination.AddComponent<RigidbodyComponent>();
            duplicate->SetBodyType(sourceBody->GetBodyType());
            duplicate->SetMass(sourceBody->GetMass());
            duplicate->SetVelocity(sourceBody->GetVelocity());
            duplicate->SetAcceleration(sourceBody->GetAcceleration());
            duplicate->SetUseGravity(sourceBody->UsesGravity());
            duplicate->SetDrag(sourceBody->GetDrag());
            duplicate->SetRestitution(sourceBody->GetRestitution());
            duplicate->SetFriction(sourceBody->GetFriction());
            copyCommonState(*sourceBody, *duplicate);
            continue;
        }

        if (const auto* sourceScript =
            dynamic_cast<const VisualScriptComponent*>(component.get())) {
            auto* duplicate = destination.AddComponent<VisualScriptComponent>(
                inputManager_, sourceScript->GetScriptPath());
            duplicate->GetGraph() = sourceScript->GetGraph();
            duplicate->GetObjectReferences() = sourceScript->GetObjectReferences();
            std::string parameterError;duplicate->RestoreParameterState(sourceScript->GetParameterState(),parameterError);
            for (int id : sourceScript->GetBreakpoints()) { duplicate->SetBreakpoint(id, true); }
            copyCommonState(*sourceScript, *duplicate);
            continue;
        }

        if (const auto* sourceLight =
            dynamic_cast<const LightComponent*>(component.get())) {
            if (graphics_ == nullptr) {
                skippedComponent = true;
                continue;
            }
            auto* duplicate = destination.AddComponent<LightComponent>(
                graphics_->GetLightingManager(),
                sourceLight->GetLightType());
            duplicate->SetLightEnabled(sourceLight->IsLightEnabled());
            duplicate->SetColor(sourceLight->GetColor());
            duplicate->SetIntensity(sourceLight->GetIntensity());
            duplicate->SetRadius(sourceLight->GetRadius());
            duplicate->SetDecay(sourceLight->GetDecay());
            duplicate->SetOuterAngle(sourceLight->GetOuterAngle());
            duplicate->SetInnerAngle(sourceLight->GetInnerAngle());
            copyCommonState(*sourceLight, *duplicate);
            duplicate->ApplyLight();
            continue;
        }

        if (const auto* sourcePrefab =
            dynamic_cast<const PrefabInstanceComponent*>(component.get())) {
            auto* duplicate =
                destination.AddComponent<PrefabInstanceComponent>(
                    sourcePrefab->GetPrefabGuid(),
                    sourcePrefab->IsAutoUpdateEnabled());
            copyCommonState(*sourcePrefab, *duplicate);
            continue;
        }

        // DebugCameraはGraphicsが1個だけ共有し、SceneSerializerもCameraを最大1個に制限する。
        // Camera付きGameObject自体は複製するが、CameraComponentは重複させない。
        if (dynamic_cast<const CameraComponent*>(component.get()) != nullptr) {
            skippedComponent = true;
            continue;
        }

        // 将来追加されたComponentにClone処理がまだ無い場合も、破損した複製は作らない。
        skippedComponent = true;
    }
}

std::string Editor::MakeDuplicateName(
    const Scene& scene,
    const std::string& sourceName) const {
    const std::string baseName = sourceName + " Copy";
    if (scene.FindGameObject(baseName) == nullptr) {
        return baseName;
    }

    for (uint32_t suffix = 2; ; ++suffix) {
        const std::string candidate =
            baseName + " (" + std::to_string(suffix) + ")";
        if (scene.FindGameObject(candidate) == nullptr) {
            return candidate;
        }
    }
}

void Editor::DrawDeleteConfirm(Scene& scene) {
    if (openDeleteConfirm_) {
        openDeleteConfirm_ = false;
        ImGui::OpenPopup("削除の確認###HierarchyDeleteConfirm");
    }
    if (!ImGui::BeginPopupModal("削除の確認###HierarchyDeleteConfirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    const auto* target = scene.FindGameObject(pendingDeleteId_);
    ImGui::Text("「%s」を削除しようとしています。", target != nullptr ? target->GetName().c_str() : "?");
    ImGui::TextColored({1.0f, 0.72f, 0.3f, 1}, "次の所で使われています。削除すると、そこは動かなくなります。");
    ImGui::BeginChild("DeleteUses", {ImGui::GetFontSize() * 34, 140}, true);
    for (const auto& use : pendingDeleteUses_) ImGui::BulletText("%s", use.c_str());
    ImGui::EndChild();
    ImGui::TextDisabled("削除してもCtrl+Zで戻せます。");
    if (ImGui::Button("それでも削除する###ConfirmHierarchyDelete")) {
        hierarchyAction_ = {HierarchyActionType::Delete, pendingDeleteId_, 0, true};
        pendingDeleteId_ = 0;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("やめる###CancelHierarchyDelete")) {
        pendingDeleteId_ = 0;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}
#endif
