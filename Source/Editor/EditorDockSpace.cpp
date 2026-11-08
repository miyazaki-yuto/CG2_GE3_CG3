#include "Editor.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"

void Editor::DrawDockSpace() {
    if (ImGui::BeginMainMenuBar()) {
        DrawCommandMenus();
        if (ImGui::BeginMenu("レイアウト###Layout")) {
            if (ImGui::MenuItem("標準レイアウトに戻す###ResetToDefaultLayout")) {
                resetDockLayoutRequested_ = true;
            }
            ImGui::Separator();
            ImGui::TextDisabled("タブをドラッグすると、エディター内で独立表示できます。");
            ImGui::EndMenu();
        }
        DrawExperienceMenu();
        DrawGuideMenu();
        ImGui::EndMainMenuBar();
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);

    const ImGuiWindowFlags hostWindowFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoNavFocus |
        ImGuiWindowFlags_NoBackground;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("CG2 エディター###CG2 Editor DockSpace", nullptr, hostWindowFlags);
    ImGui::PopStyleVar(3);

    const ImGuiID dockSpaceId = ImGui::GetID("CG2EditorDockSpaceV3");
    if (resetDockLayoutRequested_ ||
        ImGui::DockBuilderGetNode(dockSpaceId) == nullptr) {
        resetDockLayoutRequested_ = false;
        focusSceneViewRequested_ = true;
        ImGui::DockBuilderRemoveNode(dockSpaceId);
        ImGui::DockBuilderAddNode(
            dockSpaceId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockSpaceId, viewport->WorkSize);

        ImGuiID centerDockId = dockSpaceId;
        ImGuiID leftDockId = 0;
        ImGuiID rightDockId = 0;
        ImGuiID topDockId = 0;
        ImGuiID bottomDockId = 0;
        ImGui::DockBuilderSplitNode(
            centerDockId,
            ImGuiDir_Left,
            0.20f,
            &leftDockId,
            &centerDockId);
        ImGui::DockBuilderSplitNode(
            centerDockId,
            ImGuiDir_Right,
            0.25f,
            &rightDockId,
            &centerDockId);
        ImGui::DockBuilderSplitNode(
            centerDockId,
            ImGuiDir_Up,
            0.14f,
            &topDockId,
            &centerDockId);
        ImGui::DockBuilderSplitNode(
            centerDockId,
            ImGuiDir_Down,
            0.25f,
            &bottomDockId,
            &centerDockId);

        ImGuiID compositionDockId = 0;
        ImGui::DockBuilderSplitNode(leftDockId, ImGuiDir_Up, 0.57f, &compositionDockId, &leftDockId);
        ImGui::DockBuilderDockWindow("ゲーム構成###Game Composition", compositionDockId);
        ImGui::DockBuilderDockWindow("ヒエラルキー###Hierarchy", leftDockId);
        ImGui::DockBuilderDockWindow("インスペクター###Inspector", rightDockId);
        ImGui::DockBuilderDockWindow("プレイモード###Play Mode", topDockId);
        ImGui::DockBuilderDockWindow("ライティング###Lighting", bottomDockId);
        ImGui::DockBuilderDockWindow("サウンド###Sound Control", bottomDockId);
        ImGui::DockBuilderDockWindow("シーンビュー###Scene View", centerDockId);
        ImGui::DockBuilderDockWindow("ゲームビュー###Game View", centerDockId);
        ImGui::DockBuilderDockWindow("UI編集###UI Editor", centerDockId);
        ImGui::DockBuilderDockWindow("ビジュアルスクリプト###Visual Script", centerDockId);
        ImGui::DockBuilderDockWindow("シェーダーグラフ###Shader Graph", centerDockId);
        ImGui::DockBuilderDockWindow("パフォーマンス###Performance", topDockId);
        ImGui::DockBuilderDockWindow("入力設定###Input Actions", bottomDockId);
        ImGui::DockBuilderDockWindow("ゲーム設定###Game Settings", bottomDockId);
        ImGui::DockBuilderDockWindow("アセット###Assets", bottomDockId);
        ImGui::DockBuilderDockWindow("問題###Problems", bottomDockId);
        ImGui::DockBuilderDockWindow("スクリプトファイル###Script Documents", topDockId);
        ImGui::DockBuilderFinish(dockSpaceId);
    }

    // Add the new tab to an existing layout without resetting the user's other docks.
    if(!ImGui::FindWindowSettingsByID(ImHashStr("UI編集###UI Editor"))){
        if(const auto* scene=ImGui::FindWindowSettingsByID(ImHashStr("シーンビュー###Scene View"));scene&&scene->DockId){
            ImGui::DockBuilderDockWindow("UI編集###UI Editor",scene->DockId);
            ImGui::DockBuilderFinish(dockSpaceId);
        }
    }

    // Same for the problem list: it joins the asset browser's dock in a layout saved before it existed.
    if(!ImGui::FindWindowSettingsByID(ImHashStr("問題###Problems"))){
        if(const auto* assets=ImGui::FindWindowSettingsByID(ImHashStr("アセット###Assets"));assets&&assets->DockId){
            ImGui::DockBuilderDockWindow("問題###Problems",assets->DockId);
            ImGui::DockBuilderFinish(dockSpaceId);
        }
    }

    ImGui::DockSpace(
        dockSpaceId,
        ImVec2(0.0f, 0.0f),
        ImGuiDockNodeFlags_PassthruCentralNode);
    ImGui::End();
}

#endif
