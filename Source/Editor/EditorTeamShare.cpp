#include "Editor.h"

#include "Scene.h"

#include <chrono>
#include <future>
#include <thread>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

bool Editor::HasUnsavedWork() const {
    for (const auto& [guid, document] : documents_.Documents()) {
        if (documents_.IsDirty(guid)) return true;
    }
    return gameProject_.IsDirty();
}

void Editor::DrawTeamShare(Scene& scene) {
#ifdef USE_IMGUI
    const double now = ImGui::GetTime();
    // Finished work: an action's message stays on screen, a status refresh only updates the numbers.
    if (gitTask_.valid() && gitTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto result = gitTask_.get();
        gitStatus_ = result.status;
        gitStatusKnown_ = true;
        if (gitTaskIsAction_) {
            gitMessage_ = result.message;
            // What was pulled may change open scenes: look for it now instead of at the next poll.
            teamPollRequested_ = true;
            if (!result.status.conflicts.empty()) teamShow_ = true;
            if (result.ok) gitCommitMessage_.fill(0);
        } else if (!result.status.message.empty()) {
            gitMessage_ = result.status.message;
        }
    }
    const bool busy = gitTask_.valid();
    const auto start = [this](bool action, std::function<TeamGit::Result()> job) {
        gitTaskIsAction_ = action;
        std::packaged_task<TeamGit::Result()> task(std::move(job));
        gitTask_ = task.get_future();
        std::thread(std::move(task)).detach();
    };
    const auto refresh = [&](bool fetch) {
        start(false, [root = teamRoot_, fetch] {
            TeamGit::Result result;
            result.status = TeamGit::ReadStatus(root, fetch);
            result.ok = result.status.ok;
            return result;
        });
    };
    // The local state every 15 seconds. Asking the server is left to the button: the editor does not
    // go on the network by itself.
    if (!busy && now >= nextGitStatus_) {
        nextGitStatus_ = now + 15.0;
        refresh(false);
    }

    ImGui::SeparatorText("共有（git）");
    if (gitStatusKnown_ && !gitStatus_.repository) {
        ImGui::TextDisabled("%s", gitStatus_.message.c_str());
        return;
    }
    const auto& status = gitStatus_;
    if (gitStatusKnown_) {
        ImGui::Text("ブランチ: %s", status.branch.empty() ? "?" : status.branch.c_str());
        ImGui::SameLine();
        if (status.changed.empty() && status.ahead == 0) {
            ImGui::TextDisabled("共有していない変更はありません");
        } else {
            ImGui::TextColored({1.0f, 0.78f, 0.32f, 1}, "まだ共有していない変更: %zu ファイル", status.changed.size());
            if (ImGui::IsItemHovered() && !status.changed.empty()) {
                ImGui::BeginTooltip();
                for (size_t i = 0; i < status.changed.size() && i < 20; ++i) ImGui::TextUnformatted(status.changed[i].c_str());
                if (status.changed.size() > 20) ImGui::TextDisabled("ほか %zu ファイル", status.changed.size() - 20);
                ImGui::EndTooltip();
            }
        }
        ImGui::BeginDisabled(busy);
        if (ImGui::SmallButton("サーバーを確認###GitFetch")) {
            gitMessage_.clear();
            refresh(true);
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("ほかの人が新しく共有したものがあるかを確かめます（git fetch）。ファイルは変わりません。");
        if (status.behind > 0) {
            ImGui::SameLine();
            ImGui::TextColored({0.45f, 0.8f, 1.0f, 1}, "ほかの人の新しい変更が %d 件あります。「最新を取得」で受け取れます。", status.behind);
        }
        if (!status.conflicts.empty()) {
            ImGui::TextColored({1.0f, 0.45f, 0.4f, 1}, "競合しているファイル: %zu", status.conflicts.size());
            ImGui::SameLine();
            if (ImGui::SmallButton("比べて直す###OpenGitConflicts")) {
                teamPollRequested_ = true;
                teamShow_ = true;
            }
        }
    } else {
        ImGui::TextDisabled("gitの状態を確認しています...");
    }

    ImGui::BeginDisabled(busy || isPlaying_ || !status.conflicts.empty());
    if (ImGui::Button("最新を取得###GitPull")) {
        // Asked only on the click: comparing every scene with its file each frame is wasted work.
        if (HasUnsavedWork()) {
            gitMessage_ = "保存していない変更があります。先に「保存して共有」するか、ゲーム構成の「すべて保存」を押してください。";
        } else {
            gitMessage_ = "最新を取得しています...";
            start(true, [root = teamRoot_] { return TeamGit::Pull(root); });
        }
    }
    ImGui::SetItemTooltip("ほかの人が共有した変更を受け取ります（git pull）。");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220);
    ImGui::InputTextWithHint("###GitCommitMessage", "何をしたか（例: 敵を追加）", gitCommitMessage_.data(), gitCommitMessage_.size());
    ImGui::SameLine();
    if (ImGui::Button("保存して共有###GitShare")) {
        // Saving is part of sharing: what is only in the editor's memory would not be sent.
        if (SaveCompositionScene(scene, true)) {
            gitMessage_ = "共有しています...";
            start(true, [root = teamRoot_, message = std::string(gitCommitMessage_.data())] { return TeamGit::Share(root, message); });
        } else {
            gitMessage_ = "保存できませんでした: " + lastMessage_;
        }
    }
    ImGui::SetItemTooltip("すべて保存してから、Resources の変更を記録して送ります（git add / commit / push）。エンジンのコードは送りません。");
    ImGui::EndDisabled();
    if (busy && gitTaskIsAction_) {
        ImGui::SameLine();
        ImGui::TextDisabled("実行中...");
    }
    if (!gitMessage_.empty()) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(gitMessage_.c_str());
        ImGui::PopTextWrapPos();
    }
    if (!status.otherChanges.empty()) {
        ImGui::TextDisabled("Resources の外の変更（%zu ファイル）は、このボタンでは送りません。", status.otherChanges.size());
    }
#else
    (void)scene;
#endif
}
