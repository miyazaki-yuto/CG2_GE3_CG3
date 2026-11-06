#include "Editor.h"
#include "Scene.h"
#include "AudioManager.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

void Editor::DrawPlayModeToolbar(
    Scene& scene, bool isPlaying,
    const std::string& playModeMessage) {
    ImGui::SetNextWindowSize(ImVec2(440.0f, 160.0f), ImGuiCond_FirstUseEver);
    ImGui::Begin(
        "プレイモード###Play Mode",
        nullptr,
        ImGuiWindowFlags_NoCollapse);

    if (!isPlaying) {
        if (ImGui::Button("再生###Play")) {
            playModeRequest_ = PlayModeRequest::Start;
        }
        if (compositionEnabled_) {
            ImGui::SameLine();
            ImGui::BeginDisabled(gameProject_.GetState().startupSceneGuid.empty());
            if (ImGui::Button("起動シーンから再生###PlayStartup")) { playModeRequest_ = PlayModeRequest::StartStartup; }
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        ImGui::TextColored(
            ImVec4(0.35f, 0.75f, 1.0f, 1.0f), "編集モード");
        ImGui::TextDisabled("コンポーネントとノードは更新されません。");
    } else {
        if (ImGui::Button("停止###Stop")) {
            playModeRequest_ = PlayModeRequest::Stop;
        }
        ImGui::SameLine();
        ImGui::TextColored(
            ImVec4(0.35f, 1.0f, 0.45f, 1.0f), "プレイモード");
        auto session = scene.GetGameSession();
        if (session != nullptr) {
            if (session->IsPaused()) {
                if (ImGui::Button("再開###ResumeSimulation")) { session->Resume(); }
            } else {
                if (ImGui::Button("ポーズ###PauseSimulation")) { session->Pause(); }
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!session->IsPaused());
            if (ImGui::Button("1フレーム###StepSimulationFrame")) { session->RequestFrameStep(); }
            ImGui::SameLine();
            if (ImGui::Button("次のノード###StepSimulationNode")) { session->RequestNodeStep(); }
            ImGui::SameLine();
            if (ImGui::Button("関数を越える###StepSimulationOver")) { session->RequestStepOver(); }
            ImGui::SameLine();ImGui::BeginDisabled(session->GetStoppedCallDepth()==0);
            if (ImGui::Button("関数から戻る###StepSimulationOut")) { session->RequestStepOut(); }
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            ImGui::Text("フレーム: %llu  %s", static_cast<unsigned long long>(session->GetRuntimeFrame()), session->IsPaused() ? "ポーズ中" : "実行中");
            if (session->GetStoppedNodeId() != 0) {
                const GameObject* object = scene.FindGameObject(session->GetStoppedOwnerId());
                ImGui::Text("停止位置: %s / ノード #%d (%s)", object != nullptr ? object->GetName().c_str() : "?", session->GetStoppedNodeId(),
                    session->GetDebugStopReason() == GameSession::DebugStopReason::Breakpoint ? "ブレークポイント" : "ステップ");
            }
            if(session->GetStoppedCallDepth()>0)ImGui::Text("関数: %s / 深さ %d",session->GetStoppedGraphId().c_str(),session->GetStoppedCallDepth());
            if (auto* audio = scene.GetAudioManager()) { audio->SetPlaybackPaused(session->IsPaused()); }
        }
        ImGui::TextDisabled("1フレーム = 1/60秒。ブレークポイントではノード実行前に停止します。");
    }

    if (!playModeMessage.empty()) {
        ImGui::Separator();
        ImGui::TextWrapped("%s", playModeMessage.c_str());
    }
    ImGui::End();
}

#endif
