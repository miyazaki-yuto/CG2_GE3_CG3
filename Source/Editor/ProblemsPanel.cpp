#include "ProblemsPanel.h"

#include "Editor.h"
#include "GameObject.h"
#include "Scene.h"

#include <algorithm>
#include <cstdio>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"

namespace {
using Diagnostics::Severity;

// Brings a docked panel to the front, its tab included.
void FocusPanel(const char* name) {
    ImGuiWindow* window = ImGui::FindWindowByName(name);
    if (window == nullptr) return;
    ImGui::FocusWindow(window);
    if (window->DockNode != nullptr && window->DockNode->TabBar != nullptr) window->DockNode->TabBar->NextSelectedTabId = window->TabId;
}

ImVec4 SeverityColor(Severity severity) {
    switch (severity) {
    case Severity::Error: return {1.0f, 0.42f, 0.38f, 1.0f};
    case Severity::Warning: return {1.0f, 0.78f, 0.32f, 1.0f};
    default: return {0.55f, 0.75f, 1.0f, 1.0f};
    }
}

const char* SeverityMark(Severity severity) {
    switch (severity) {
    case Severity::Error: return "エラー";
    case Severity::Warning: return "警告";
    default: return "情報";
    }
}

std::string Lower(std::string text) {
    for (auto& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

std::string PlaceText(const Diagnostics::Place& place) {
    std::string text;
    if (!place.objectName.empty()) {
        text = place.objectName;
    } else if (place.objectId != 0) {
        text = "ID " + std::to_string(place.objectId);
    }
    if (place.nodeId != 0) {
        if (!text.empty()) text += " / ";
        text += place.nodeName.empty() ? "ノード#" + std::to_string(place.nodeId) : place.nodeName + " (#" + std::to_string(place.nodeId) + ")";
    }
    if (text.empty() && !place.file.empty()) {
        text = place.file;
    }
    return text;
}

std::string When(double seconds) {
    const int total = static_cast<int>(seconds);
    char text[32];
    std::snprintf(text, sizeof(text), "%d:%02d:%02d", total / 3600, total / 60 % 60, total % 60);
    return text;
}
} // namespace

void ProblemsPanel::Select(Editor& editor, Scene& scene, const Diagnostics::Entry& entry) {
    selectedId_ = entry.id;
    const auto& place = entry.place;
    if (place.objectId != 0 && scene.FindGameObject(place.objectId) != nullptr) {
        editor.selectedGameObjectId_ = place.objectId;
        if (place.nodeId != 0) {
            editor.visualScriptEditor_.FocusRuntimeNode(place.graphId, place.nodeId);
            FocusPanel("ビジュアルスクリプト###Visual Script");
        } else {
            FocusPanel("インスペクター###Inspector");
        }
    }
}

void ProblemsPanel::Draw(Editor& editor, Scene& scene, bool playing) {
    // A fresh run starts with a fresh list, so old errors are not mistaken for new ones.
    if (playing && !wasPlaying_) {
        if (clearOnPlay_) Diagnostics::Clear();
        Diagnostics::SetPlaying(true);
    } else if (!playing && wasPlaying_) {
        Diagnostics::SetPlaying(false);
    }
    wasPlaying_ = playing;
    // A script that fails every frame changes the list every frame: copy it a few times a second only.
    if (const auto revision = Diagnostics::Revision(); revision != revision_ && ImGui::GetTime() >= nextRefresh_) {
        revision_ = revision;
        nextRefresh_ = ImGui::GetTime() + 0.25;
        entries_ = Diagnostics::Snapshot();
    }
    size_t errors = 0, warnings = 0, notes = 0;
    for (const auto& entry : entries_) {
        (entry.severity == Severity::Error ? errors : entry.severity == Severity::Warning ? warnings : notes)++;
    }
    size_t sceneErrors = 0;
    for (const auto& issue : editor.sceneIssues_) {
        if (issue.severity == Severity::Error) ++sceneErrors;
    }
    // The tab shows the count, so a closed panel still says something is wrong.
    char title[96];
    std::snprintf(title, sizeof(title), errors + sceneErrors > 0 ? "問題 (%zu)###Problems" : "問題###Problems", errors + sceneErrors);
    if (revealRequested_) {
        revealRequested_ = false;
        revealTab_ = true;
        FocusPanel("問題###Problems");
        for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
            if (it->severity == Severity::Error) {
                selectedId_ = it->id;
                break;
            }
        }
    }
    ImGui::SetNextWindowSize({620, 260}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(title)) {
        ImGui::End();
        return;
    }
    if (!ImGui::BeginTabBar("ProblemTabs")) {
        ImGui::End();
        return;
    }
    char sceneTab[96], projectTab[96], eventTab[96];
    std::snprintf(eventTab, sizeof(eventTab), "起きたこと (%zu)###ProblemEvents", errors + warnings);
    std::snprintf(sceneTab, sizeof(sceneTab), "このシーンの確認 (%zu)###ProblemScene", editor.sceneIssues_.size());
    size_t projectCount = 0;
    for (const auto& issue : editor.projectReport_.issues) {
        if (issue.severity != "info") ++projectCount;
    }
    std::snprintf(projectTab, sizeof(projectTab), "プロジェクトの確認 (%zu)###ProblemProject", projectCount);
    if (ImGui::BeginTabItem(sceneTab)) {
        DrawSceneChecks(editor, scene);
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem(projectTab)) {
        DrawProjectChecks(editor);
        ImGui::EndTabItem();
    }
    const bool eventsOpen = ImGui::BeginTabItem(eventTab, nullptr, revealTab_ ? ImGuiTabItemFlags_SetSelected : 0);
    revealTab_ = false;
    if (!eventsOpen) {
        ImGui::EndTabBar();
        ImGui::End();
        return;
    }
    const auto toggle = [](const char* label, bool& value, size_t count, Severity severity) {
        char text[64];
        std::snprintf(text, sizeof(text), "%s %zu", label, count);
        ImGui::PushStyleColor(ImGuiCol_Text, value ? SeverityColor(severity) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (ImGui::SmallButton(text)) value = !value;
        ImGui::PopStyleColor();
        ImGui::SameLine();
    };
    toggle("エラー###ProblemErrors", showErrors_, errors, Severity::Error);
    toggle("警告###ProblemWarnings", showWarnings_, warnings, Severity::Warning);
    toggle("情報###ProblemNotes", showInfo_, notes, Severity::Info);
    ImGui::SetNextItemWidth(160);
    ImGui::InputTextWithHint("###ProblemFilter", "絞り込み", filter_.data(), filter_.size());
    ImGui::SameLine();
    if (ImGui::SmallButton("すべて消去###ClearProblems")) {
        Diagnostics::Clear();
        selectedId_ = 0;
    }
    ImGui::SameLine();
    ImGui::Checkbox("再生のたびに消去###ClearProblemsOnPlay", &clearOnPlay_);

    const auto filter = Lower(filter_.data());
    const Diagnostics::Entry* selected = nullptr;
    const float detailHeight = ImGui::GetTextLineHeightWithSpacing() * 4.5f;
    if (ImGui::BeginTable("ProblemTable", 4,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV,
                          {0, (std::max)(60.0f, ImGui::GetContentRegionAvail().y - detailHeight)})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("種類", ImGuiTableColumnFlags_WidthFixed, 56);
        ImGui::TableSetupColumn("内容", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("場所", ImGuiTableColumnFlags_WidthFixed, 170);
        ImGui::TableSetupColumn("時刻", ImGuiTableColumnFlags_WidthFixed, 62);
        ImGui::TableHeadersRow();
        // Newest first: the error that just happened is the one people look for.
        std::vector<const Diagnostics::Entry*> rows;
        rows.reserve(entries_.size());
        for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
            const auto& entry = *it;
            if ((entry.severity == Severity::Error && !showErrors_) || (entry.severity == Severity::Warning && !showWarnings_) ||
                (entry.severity == Severity::Info && !showInfo_)) {
                continue;
            }
            if (!filter.empty() && Lower(entry.title + " " + entry.detail + " " + PlaceText(entry.place)).find(filter) == std::string::npos) {
                continue;
            }
            if (entry.id == selectedId_) selected = &entry;
            rows.push_back(&entry);
        }
        const size_t shown = rows.size();
        // Only the rows on screen are drawn, however long the list gets.
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()));
        while (clipper.Step()) for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const auto& entry = *rows[static_cast<size_t>(row)];
            const auto where = PlaceText(entry.place);
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(entry.id));
            ImGui::TableNextColumn();
            ImGui::TextColored(SeverityColor(entry.severity), "%s", SeverityMark(entry.severity));
            ImGui::TableNextColumn();
            std::string text = entry.title;
            std::replace(text.begin(), text.end(), '\n', ' ');
            if (entry.count > 1) text += "  ×" + std::to_string(entry.count) + "回";
            if (ImGui::Selectable(text.c_str(), entry.id == selectedId_, ImGuiSelectableFlags_SpanAllColumns)) {
                Select(editor, scene, entry);
                selected = &entry;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30);
                ImGui::TextUnformatted(entry.title.c_str());
                ImGui::TextColored({0.6f, 0.85f, 0.6f, 1}, "→ %s", entry.hint.c_str());
                if (entry.detail != entry.title) ImGui::TextDisabled("元のメッセージ: %s", entry.detail.c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(where.c_str());
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", When(entry.lastSeconds).c_str());
            ImGui::PopID();
        }
        if (shown == 0) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TableNextColumn();
            ImGui::TextDisabled(entries_.empty() ? "問題はありません。" : "表示する問題はありません（上のボタンで種類を切り替えられます）。");
        }
        ImGui::EndTable();
    }
    if (selected == nullptr) {
        for (const auto& entry : entries_) {
            if (entry.id == selectedId_) selected = &entry;
        }
    }
    if (selected != nullptr) {
        ImGui::Separator();
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(SeverityColor(selected->severity), "%s", selected->title.c_str());
        ImGui::TextColored({0.6f, 0.85f, 0.6f, 1}, "直し方: %s", selected->hint.c_str());
        if (selected->detail != selected->title) ImGui::TextDisabled("元のメッセージ（%s）: %s", Diagnostics::SourceName(selected->source), selected->detail.c_str());
        ImGui::PopTextWrapPos();
    } else {
        ImGui::TextDisabled("行をクリックすると、直し方を表示して、問題のあるオブジェクトやノードへ移動します。");
    }
    ImGui::EndTabItem();
    ImGui::EndTabBar();
    ImGui::End();
}

void ProblemsPanel::DrawSceneChecks(Editor& editor, Scene& scene) {
    const auto& issues = editor.sceneIssues_;
    if (issues.empty()) {
        ImGui::TextColored({0.55f, 0.85f, 0.55f, 1}, "このシーンで見つかった問題はありません。");
        ImGui::TextDisabled("カメラ、Collider、消えたファイル、選ばれていない音声などを、編集中に自動で調べています。");
        return;
    }
    if (editor.isPlaying_) ImGui::TextDisabled("再生中は、再生前のシーンの結果を表示しています。");
    const SceneChecks::Issue* selected = nullptr;
    if (ImGui::BeginTable("SceneCheckTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV,
                          {0, (std::max)(60.0f, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() * 3.5f)})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("種類", ImGuiTableColumnFlags_WidthFixed, 56);
        ImGui::TableSetupColumn("内容", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("場所", ImGuiTableColumnFlags_WidthFixed, 170);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < issues.size(); ++i) {
            const auto& issue = issues[i];
            const std::string key = issue.key + "/" + std::to_string(issue.objectId) + "/" + std::to_string(issue.nodeId);
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextColumn();
            ImGui::TextColored(SeverityColor(issue.severity), "%s", SeverityMark(issue.severity));
            ImGui::TableNextColumn();
            if (ImGui::Selectable(issue.title.c_str(), key == selectedScene_, ImGuiSelectableFlags_SpanAllColumns)) {
                selectedScene_ = key;
                if (issue.objectId != 0 && scene.FindGameObject(issue.objectId) != nullptr) {
                    editor.selectedGameObjectId_ = issue.objectId;
                    if (issue.nodeId != 0) {
                        editor.visualScriptEditor_.FocusRuntimeNode(issue.graphId, issue.nodeId);
                        FocusPanel("ビジュアルスクリプト###Visual Script");
                    } else {
                        FocusPanel("インスペクター###Inspector");
                    }
                }
            }
            if (key == selectedScene_) selected = &issue;
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(issue.objectId == 0 ? "シーン全体" : issue.objectName.c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::Separator();
    ImGui::PushTextWrapPos(0);
    if (selected != nullptr) {
        ImGui::TextColored({0.6f, 0.85f, 0.6f, 1}, "直し方: %s", selected->hint.c_str());
    } else {
        ImGui::TextDisabled("行をクリックすると、直し方を表示して、そのオブジェクトを選びます。ヒエラルキーの「!」の印も同じ問題です。");
    }
    ImGui::PopTextWrapPos();
}

void ProblemsPanel::DrawProjectChecks(Editor& editor) {
    const bool busy = editor.projectCheckTask_.valid();
    ImGui::BeginDisabled(busy || !editor.teamReady_);
    if (ImGui::SmallButton("今すぐ確認###CheckProjectNow")) editor.projectCheckRequested_ = true;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled(busy ? "確認しています..." : "保存したとき、と2分ごとにResources全体を調べます（共有データの一括検証と同じ内容）。");
    if (!editor.projectReportKnown_) {
        if (!busy) ImGui::TextDisabled("まだ確認していません。");
        return;
    }
    std::vector<const TeamWorkspace::Issue*> issues;
    for (const auto& issue : editor.projectReport_.issues) {
        if (issue.severity != "info") issues.push_back(&issue);
    }
    if (issues.empty()) {
        ImGui::TextColored({0.55f, 0.85f, 0.55f, 1}, "プロジェクト全体で問題は見つかりませんでした（%zu ファイル）。", editor.projectReport_.files);
        return;
    }
    if (ImGui::BeginTable("ProjectCheckTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("種類", ImGuiTableColumnFlags_WidthFixed, 56);
        ImGui::TableSetupColumn("内容", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("ファイル", ImGuiTableColumnFlags_WidthFixed, 220);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < issues.size(); ++i) {
            const auto& issue = *issues[i];
            const auto severity = issue.severity == "error" ? Severity::Error : Severity::Warning;
            const auto explanation = Diagnostics::Explain(issue.message, Diagnostics::Source::Validation);
            ImGui::TableNextRow();
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextColumn();
            ImGui::TextColored(SeverityColor(severity), "%s", SeverityMark(severity));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(explanation.title.c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30);
                ImGui::TextColored({0.6f, 0.85f, 0.6f, 1}, "→ %s", explanation.hint.c_str());
                ImGui::TextDisabled("元のメッセージ: %s", issue.message.c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(issue.path.c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void ProblemsPanel::DrawPlayStrip(bool playing, float left, float top, float width) {
    if (!playing) return;
    const size_t count = Diagnostics::PlayErrorCount();
    if (count == 0) return;
    const float height = ImGui::GetFrameHeight() + 8;
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled({left, top}, {left + width, top + height}, IM_COL32(170, 40, 40, 225));
    char text[128];
    std::snprintf(text, sizeof(text), "再生中にエラーが %zu 回起きました", count);
    draw->AddText({left + 10, top + 4 + (ImGui::GetFrameHeight() - ImGui::GetFontSize()) * 0.5f}, IM_COL32(255, 255, 255, 255), text);
    const float textWidth = ImGui::CalcTextSize(text).x;
    ImGui::SetCursorScreenPos({left + 22 + textWidth, top + 4});
    if (ImGui::SmallButton("問題を見る###RevealProblems")) Reveal();
}
#else
void ProblemsPanel::Draw(Editor&, Scene&, bool) {}
void ProblemsPanel::DrawPlayStrip(bool, float, float, float) {}
#endif
