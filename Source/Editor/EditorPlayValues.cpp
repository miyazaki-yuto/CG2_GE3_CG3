#include "Editor.h"

#include "GameObject.h"
#include "Graphics.h"
#include "PlayValueKeeper.h"
#include "Scene.h"

#include <cstdio>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

void Editor::DrawKeepValueToggle(const GameObject& object, const std::string& part) {
#ifdef USE_IMGUI
    if (!isPlaying_ || part.empty()) {
        return;
    }
    const PlayValueKeeper::Key key{object.GetId(), part};
    bool keep = keepOnStop_.contains(key);
    ImGui::PushStyleColor(ImGuiCol_Text, keep ? ImVec4(1.0f, 0.78f, 0.32f, 1.0f) : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    if (ImGui::Checkbox("停止しても、この値を残す###KeepOnStop", &keep)) {
        if (keep) {
            keepOnStop_.insert(key);
        } else {
            keepOnStop_.erase(key);
        }
    }
    ImGui::PopStyleColor();
    ImGui::SetItemTooltip("再生中に調整した値は、停止すると再生前に戻ります。オンにすると、停止した瞬間の値を編集中のシーンへ残します（Ctrl+Zで戻せます）。");
#else
    (void)object;
    (void)part;
#endif
}

void Editor::CaptureKeptValues(Scene& playScene) {
#ifndef USE_IMGUI
    (void)playScene;
#else
    // Called in the frame that asks to stop, while the play scene still exists.
    if (!isPlaying_ || playModeRequest_ != PlayModeRequest::Stop || keepOnStop_.empty()) {
        return;
    }
    std::string error;
    if (!sceneSerializer_.SerializeToString(playScene, keptPlayJson_, error)) {
        keptPlayJson_.clear();
        lastMessage_ = "再生中の値を残せませんでした: " + error;
    }
#endif
}

void Editor::ApplyKeptValues(Scene& editScene) {
#ifndef USE_IMGUI
    (void)editScene;
#else
    if (!isPlaying_ && keptPlayJson_.empty()) {
        keepOnStop_.clear(); // Play ended some other way; the choices belonged to that run.
    }
    if (isPlaying_ || keptPlayJson_.empty()) {
        return;
    }
    const std::string playJson = std::move(keptPlayJson_);
    keptPlayJson_.clear();
    const auto keys = std::move(keepOnStop_);
    keepOnStop_.clear();
    std::string before;
    if (!CaptureSceneSnapshot(editScene, before)) {
        return;
    }
    PlayValueKeeper::Result result;
    std::string error;
    if (!PlayValueKeeper::Merge(playJson, before, keys, result, error)) {
        lastMessage_ = "再生中の値を残せませんでした: " + error;
        return;
    }
    if (result.kept.empty()) {
        lastMessage_ = "残す値が見つかりませんでした（再生中に作られた、または消えたオブジェクトです）。";
        return;
    }
    if (graphics_ != nullptr) {
        graphics_->FlushGpu();
    }
    if (!sceneSerializer_.DeserializeFromString(editScene, result.json, error)) {
        // The scene is rebuilt from the snapshot taken just before, so nothing is lost.
        std::string ignored;
        sceneSerializer_.DeserializeFromString(editScene, before, ignored);
        lastMessage_ = "再生中の値を残せませんでした: " + error;
        return;
    }
    const auto selection = selectedGameObjectId_;
    CommitHistory(editScene, "再生中の値を残す", std::move(before), selection);
    lastMessage_ = "再生中の値を " + std::to_string(result.kept.size()) + " 件残しました。Ctrl+Zで戻せます。保存すると確定します。";
    if (!result.missing.empty()) {
        lastMessage_ += "（" + std::to_string(result.missing.size()) + " 件は再生中に作られたか消えたため、残せませんでした）";
    }
#endif
}

void Editor::DrawPlayModeFrame() {
#ifdef USE_IMGUI
    if (!isPlaying_) {
        return;
    }
    // An unmistakable colored edge around the whole editor: changes made now are thrown away.
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    auto* draw = ImGui::GetForegroundDrawList(const_cast<ImGuiViewport*>(viewport));
    const ImVec2 first = viewport->WorkPos;
    const ImVec2 last{viewport->WorkPos.x + viewport->WorkSize.x, viewport->WorkPos.y + viewport->WorkSize.y};
    const ImU32 color = IM_COL32(255, 160, 40, 230);
    draw->AddRect({first.x + 2, first.y + 2}, {last.x - 2, last.y - 2}, color, 0.0f, ImDrawFlags_None, 4.0f);
    char label[160];
    std::snprintf(label, sizeof(label), keepOnStop_.empty() ? "再生中：停止すると、再生中の変更は元に戻ります"
                                                             : "再生中：停止すると元に戻ります（%zu 件は値を残します）",
                  keepOnStop_.size());
    const ImVec2 size = ImGui::CalcTextSize(label);
    const ImVec2 at{last.x - size.x - 20, first.y + 6};
    draw->AddRectFilled({at.x - 8, at.y - 3}, {at.x + size.x + 8, at.y + size.y + 3}, color, 4);
    draw->AddText(at, IM_COL32(30, 20, 10, 255), label);
#endif
}
