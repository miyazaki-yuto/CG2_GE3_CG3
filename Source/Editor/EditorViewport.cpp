#include "Editor.h"
#include "EditorCommands.h"

#include "Graphics.h"
#include "Scene.h"
#include "InputManager.h"
#include "GameSession.h"

#include <algorithm>
#include <cstdint>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

void Editor::DrawViewportWindows(Scene& scene, bool isPlaying) {
    bool pointerAreaAvailable = false;
    RECT pointerArea{};
    viewportVisible_ = false;
    viewportHovered_ = false;
    transformGizmoHovered_ = false;
    if (isPlaying && transformGizmoActive_) {
        transformGizmoActive_ = false;
        transformGizmoBeforeSnapshot_.clear();
        transformGizmoGameObjectId_ = 0;
    }

    const bool modeChanged =
        !hasViewportMode_ || lastViewportWasPlay_ != isPlaying;
    hasViewportMode_ = true;
    lastViewportWasPlay_ = isPlaying;
    // SetNextWindowFocus alone loses to a tab that was added later in the same frame, so
    // bring the Scene View forward the way the layout reset does.
    if (modeChanged && !isPlaying) {
        focusSceneViewRequested_ = true;
    }

    const auto drawViewportWindow = [this, &scene, modeChanged, &pointerAreaAvailable, &pointerArea](
        const char* title,
        bool activeView,
        bool isSceneView,
        const char* inactiveMessage) {
        if (modeChanged && activeView) {
            ImGui::SetNextWindowFocus();
        }

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        const bool contentsVisible = ImGui::Begin(
            title,
            nullptr,
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse);

        if (contentsVisible) {
            if (activeView && graphics_ != nullptr) {
                const ImVec2 available = ImGui::GetContentRegionAvail();
                const uint32_t textureWidth =
                    graphics_->GetEditorViewportTextureWidth();
                const uint32_t textureHeight =
                    graphics_->GetEditorViewportTextureHeight();
                const uint64_t textureId =
                    graphics_->GetEditorViewportTextureId();

                if (available.x >= 1.0f && available.y >= 1.0f &&
                    textureWidth > 0 && textureHeight > 0 && textureId != 0) {
                    viewportWidth_ = (std::min)(
                        static_cast<uint32_t>(available.x), textureWidth);
                    viewportHeight_ = (std::min)(
                        static_cast<uint32_t>(available.y), textureHeight);
                    const ImVec2 uvMax = {
                        static_cast<float>(viewportWidth_) /
                            static_cast<float>(textureWidth),
                        static_cast<float>(viewportHeight_) /
                            static_cast<float>(textureHeight)
                    };
                    ImGui::Image(
                        static_cast<ImTextureID>(
                            static_cast<uintptr_t>(textureId)),
                        ImVec2(
                            static_cast<float>(viewportWidth_),
                            static_cast<float>(viewportHeight_)),
                        ImVec2(0.0f, 0.0f),
                        uvMax);
                    const ImVec2 imageMin = ImGui::GetItemRectMin();
                    const bool imageHovered = ImGui::IsItemHovered();
                    // The mouse is held inside the game view while playing, and inside the scene view while map editing.
                    if ((!isSceneView && activeView && !scene.GetGameSession()->IsPaused()) || (isSceneView && mapEdit_.active)) {
                        const auto origin = ImGui::GetMainViewport()->Pos;
                        pointerArea = {static_cast<LONG>(imageMin.x-origin.x),static_cast<LONG>(imageMin.y-origin.y),static_cast<LONG>(imageMin.x-origin.x+viewportWidth_),static_cast<LONG>(imageMin.y-origin.y+viewportHeight_)};
                        pointerAreaAvailable = true;
                    }
                    if(isSceneView && !mapEdit_.active)DrawAssetViewportDrop(scene,imageMin.x,imageMin.y,static_cast<float>(viewportWidth_),static_cast<float>(viewportHeight_));
                    viewportVisible_ = true;
                    const ImVec2 pointer = ImGui::GetMousePos();
                    const auto mapping = UILayout::Map(scene, static_cast<float>(viewportWidth_),
                                                       static_cast<float>(viewportHeight_));
                    uiCanvasPointer_ =
                        mapping.ToCanvas(pointer.x - imageMin.x, pointer.y - imageMin.y);
                    uiCanvasLogicalSize_ = mapping.logical;

                    bool gizmoControlHovered = false;
                    if (isSceneView && mapEdit_.active) {
                        // Map editing owns the view: walking, aiming, placing, and its own overlay.
                        UpdateMapEdit(scene, imageMin.x, imageMin.y, static_cast<float>(viewportWidth_), static_cast<float>(viewportHeight_));
                    } else
                    if (isSceneView) {
                        if (showSceneGizmos_ || transformGizmoActive_) {
                            DrawSceneGizmos(
                                scene,
                                imageMin.x,
                                imageMin.y,
                                static_cast<float>(viewportWidth_),
                                static_cast<float>(viewportHeight_));
                        }

                        ImGui::SetCursorScreenPos(ImVec2(
                            imageMin.x + 10.0f, imageMin.y + 10.0f));
                        ImGui::PushStyleVar(
                            ImGuiStyleVar_FramePadding, ImVec2(7.0f, 4.0f));
                        ImGui::PushStyleColor(
                            ImGuiCol_FrameBgHovered,
                            ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
                        ImGui::Checkbox("ギズモ###Gizmos", &showSceneGizmos_);
                        gizmoControlHovered =
                            ImGui::IsItemHovered() || ImGui::IsItemActive();
                        ImGui::SameLine();
                        ImGui::Checkbox("グリッド###SceneGrid", &showSceneGrid_);
                        gizmoControlHovered = gizmoControlHovered || ImGui::IsItemHovered() || ImGui::IsItemActive();
                        const auto drawModeButton =
                            [this, &gizmoControlHovered](
                                const char* name,
                                const char* command,
                                const char* id,
                                TransformGizmoOperation operation) {
                                ImGui::SameLine();
                                const bool selected =
                                    transformGizmoOperation_ == operation;
                                if (selected) {
                                    ImGui::PushStyleColor(
                                        ImGuiCol_Button,
                                        ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                                }
                                ImGui::BeginDisabled(
                                    transformGizmoActive_);
                                const std::string keys =
                                    EditorCommands::Get().Commands().KeyText(command);
                                const std::string label = std::string(name) +
                                    (keys.empty() ? "" : " (" + keys + ")") + "###" + id;
                                if (ImGui::Button(label.c_str())) {
                                    transformGizmoOperation_ = operation;
                                }
                                gizmoControlHovered =
                                    gizmoControlHovered ||
                                    ImGui::IsItemHovered() ||
                                    ImGui::IsItemActive();
                                ImGui::EndDisabled();
                                if (selected) {
                                    ImGui::PopStyleColor();
                                }
                            };
                        drawModeButton(
                            "移動", "gizmo.translate", "MoveGizmo",
                            TransformGizmoOperation::Translate);
                        drawModeButton(
                            "回転", "gizmo.rotate", "RotateGizmo",
                            TransformGizmoOperation::Rotate);
                        drawModeButton(
                            "拡縮", "gizmo.scale", "ScaleGizmo",
                            TransformGizmoOperation::Scale);
                        ImGui::SameLine();
                        const char* spaceLabel =
                            transformGizmoSpace_ ==
                                TransformGizmoSpace::Global
                            ? "グローバル###GizmoSpace"
                            : "ローカル###GizmoSpace";
                        ImGui::BeginDisabled(transformGizmoActive_);
                        if (ImGui::Button(spaceLabel)) {
                            transformGizmoSpace_ =
                                transformGizmoSpace_ ==
                                    TransformGizmoSpace::Global
                                ? TransformGizmoSpace::Local
                                : TransformGizmoSpace::Global;
                        }
                        gizmoControlHovered =
                            gizmoControlHovered ||
                            ImGui::IsItemHovered() ||
                            ImGui::IsItemActive();
                        ImGui::EndDisabled();
                        ImGui::SameLine();
                        // Walk through the scene and build it like Minecraft / ARK (Esc returns).
                        if (ImGui::Button("マップ編集 (M)###StartMapEdit") ||
                            (imageHovered && !ImGui::GetIO().WantTextInput && inputManager_ != nullptr && inputManager_->IsKeyTriggered('M'))) {
                            BeginMapEdit(scene);
                        }
                        gizmoControlHovered = gizmoControlHovered || ImGui::IsItemHovered() || ImGui::IsItemActive();
                        ImGui::SetItemTooltip("歩いたり飛んだりしながら、パレットの素材を置いていきます。Escで戻ります。");
                        ImGui::PopStyleColor();
                        ImGui::PopStyleVar();

                        // Scene View上のモデルを左クリックで選択する。
                        // Alt+マウスのカメラ操作、ギズモ、上部ボタン操作とは競合させない。
                        if (imageHovered && !gizmoControlHovered &&
                            !transformGizmoHovered_ &&
                            !transformGizmoActive_ &&
                            !ImGui::GetIO().KeyAlt &&
                            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                            const ImVec2 mousePosition = ImGui::GetMousePos();
                            PickGameObjectAtViewport(
                                scene,
                                mousePosition.x - imageMin.x,
                                mousePosition.y - imageMin.y,
                                static_cast<float>(viewportWidth_),
                                static_cast<float>(viewportHeight_));
                        }
                    }
                    if (!isSceneView) {
                        problemsPanel_.DrawPlayStrip(true, imageMin.x, imageMin.y, static_cast<float>(viewportWidth_));
                    }
                    viewportHovered_ =
                        imageHovered && !gizmoControlHovered && !transformGizmoHovered_ &&
                        !transformGizmoActive_ &&
                        (isSceneView ||
                         mapping.content.Contains(pointer.x - imageMin.x, pointer.y - imageMin.y));
                }
            } else {
                ImGui::SetCursorPos(ImVec2(16.0f, 16.0f));
                ImGui::TextDisabled("%s", inactiveMessage);
            }
        }

        ImGui::End();
        ImGui::PopStyleVar();
    };

    drawViewportWindow(
        "シーンビュー###Scene View",
        !isPlaying,
        true,
        "シーンビューは編集モードで使用できます。");
    drawViewportWindow(
        "ゲームビュー###Game View",
        isPlaying,
        false,
        "再生するとゲームカメラが表示されます。");
    if (inputManager_) inputManager_->SetPointerCaptureArea(pointerAreaAvailable,pointerArea);
}
#endif
