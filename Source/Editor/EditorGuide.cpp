#include "Editor.h"

#include "Scene.h"

#include <cmath>
#include <filesystem>
#include <fstream>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"

namespace {
std::filesystem::path GuideFile(const std::string& root) {
    return TeamWorkspace::Path(TeamWorkspace::LocalDirectory(root)) / "Guide.json";
}
} // namespace

void Editor::LoadGuideProgress() {
    guideLoaded_ = true;
    if (teamRoot_.empty()) return;
    std::ifstream file(GuideFile(teamRoot_), std::ios::binary);
    if (!file) {
        guideOffer_ = true; // First time in this folder: offer the lesson once.
        return;
    }
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    TeamWorkspace::Json value;
    std::string error;
    if (!VisualScriptJson::JsonParser(text).Parse(value, error)) return;
    const auto* lesson = value.Find("lesson");
    const auto* step = value.Find("step");
    const auto* active = value.Find("active");
    if (lesson == nullptr || step == nullptr || active == nullptr || active->type != TeamWorkspace::Json::Type::Boolean || !active->boolean) return;
    const auto& lessons = GuideTour::Lessons();
    for (size_t i = 0; i < lessons.size(); ++i) {
        if (lessons[i].id == lesson->string && step->number >= 0) guide_.Start(i, static_cast<size_t>(step->number));
    }
}

void Editor::SaveGuideProgress() {
    if (teamRoot_.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(GuideFile(teamRoot_).parent_path(), ec);
    auto value = TeamWorkspace::Object();
    const auto* lesson = guide_.Current();
    value.object["lesson"] = TeamWorkspace::String(lesson != nullptr ? lesson->id : std::string{});
    value.object["step"] = TeamWorkspace::Number(static_cast<double>(guide_.StepIndex()));
    value.object["active"] = TeamWorkspace::Boolean(guide_.Active() && !guide_.Finished());
    std::ofstream(GuideFile(teamRoot_), std::ios::binary | std::ios::trunc) << VisualScriptJson::Dump(value, true);
}

void Editor::DrawGuideMenu() {
    if (!ImGui::BeginMenu("ヘルプ###HelpMenu")) return;
    const auto& lessons = GuideTour::Lessons();
    for (size_t i = 0; i < lessons.size(); ++i) {
        if (ImGui::MenuItem((lessons[i].name + "###Lesson" + std::to_string(i)).c_str())) {
            guide_.Start(i);
            guideOffer_ = false;
            SaveGuideProgress();
        }
        ImGui::SetItemTooltip("%s", lessons[i].description.c_str());
    }
    if (guide_.Active() && ImGui::MenuItem("ガイドを終わる###StopGuide")) {
        guide_.Stop();
        SaveGuideProgress();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("問題パネルを開く###HelpProblems")) problemsPanel_.Reveal();
    ImGui::EndMenu();
}

void Editor::DrawGuide(Scene& scene) {
    if (!teamReady_) return;
    if (!guideLoaded_) LoadGuideProgress();
    const double now = ImGui::GetTime();
    if (isPlaying_ && guidePlayStart_ < 0) guidePlayStart_ = now;
    if (!isPlaying_) guidePlayStart_ = -1;
    if (isPlaying_) guidePlaySeconds_ = now - guidePlayStart_;

    if (guideOffer_ && !guide_.Active()) {
        // A small window, not a modal: someone who knows the editor can ignore it.
        ImGui::SetNextWindowPos({ImGui::GetMainViewport()->WorkPos.x + ImGui::GetMainViewport()->WorkSize.x - 420, ImGui::GetMainViewport()->WorkPos.y + 60},
                                ImGuiCond_Appearing);
        ImGui::SetNextWindowSize({400, 0}, ImGuiCond_Appearing);
        if (ImGui::Begin("ようこそ###GuideOffer", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
            ImGui::TextWrapped("はじめてこのエディターを使いますか？「はじめての1本」では、動くキャラを置いて、敵に当たると体力ゲージが減るところまで、15分ほどで作れます。");
            if (ImGui::Button("ガイドを始める###StartGuideOffer")) {
                guide_.Start(0);
                guideOffer_ = false;
                SaveGuideProgress();
            }
            ImGui::SameLine();
            if (ImGui::Button("今はしない###DismissGuideOffer")) {
                guideOffer_ = false;
                SaveGuideProgress();
            }
            ImGui::TextDisabled("あとから「ヘルプ」メニューでいつでも始められます。");
        }
        ImGui::End();
    }
    if (!guide_.Active()) return;

    guide_.Tick(ImGui::GetIO().DeltaTime);
    // Checking the scene is not free (scripts, the saved state): a few times a second is plenty for
    // a person, and keeps the editor smooth while the lesson runs.
    if (now >= nextGuideCheck_) {
        nextGuideCheck_ = now + 0.3;
        GuideTour::State state;
        state.scene = &scene;
        state.playing = isPlaying_;
        state.playSeconds = guidePlaySeconds_;
        // Comparing the whole scene with the saved file is only needed by the saving step.
        const auto* checking = guide_.CurrentStep();
        if (checking != nullptr && checking->needsSaveState) {
            state.sceneSaved = compositionEnabled_ && !documents_.IsDirty(documents_.ActiveGuid()) && !gameProject_.IsDirty();
        }
        if (guide_.Update(state)) {
            guidePlaySeconds_ = isPlaying_ ? 0 : guidePlaySeconds_;
            if (isPlaying_) guidePlayStart_ = now; // A play step after another counts its own time.
            SaveGuideProgress();
        }
    }
    const auto* lesson = guide_.Current();
    const auto* step = guide_.CurrentStep();
    if (lesson == nullptr || step == nullptr) return;

    // Highlight the panel to look at, with a slow pulse so it catches the eye without flashing.
    ImGuiWindow* target = step->window.empty() || guide_.Finished() ? nullptr : ImGui::FindWindowByName(step->window.c_str());
    const bool targetShown = target != nullptr && target->WasActive && !target->Hidden;
    if (targetShown) {
        const float pulse = 0.55f + 0.45f * static_cast<float>(std::sin(now * 4.0));
        auto* draw = ImGui::GetForegroundDrawList(target->Viewport);
        draw->AddRect({target->Pos.x - 2, target->Pos.y - 2}, {target->Pos.x + target->Size.x + 2, target->Pos.y + target->Size.y + 2},
                      IM_COL32(80, 200, 255, static_cast<int>(255 * pulse)), 6.0f, ImDrawFlags_None, 4.0f);
    }

    ImGui::SetNextWindowSize({380, 0}, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({ImGui::GetMainViewport()->WorkPos.x + ImGui::GetMainViewport()->WorkSize.x - 400, ImGui::GetMainViewport()->WorkPos.y + 60},
                            ImGuiCond_Appearing);
    if (ImGui::Begin("ガイド###Guide", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextDisabled("%s", lesson->name.c_str());
        if (guide_.Finished()) {
            ImGui::TextColored({0.55f, 0.9f, 0.55f, 1}, "完成です！おつかれさまでした。");
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22);
            ImGui::TextWrapped("ここから先は、敵を増やしたり、ゲージが0になったら「指定シーンへ」で結果画面へ移動したりしてみましょう。シーンのひな形の「タイトル画面と設定画面」を足すと、ゲームらしくなります。");
            ImGui::PopTextWrapPos();
            if (ImGui::Button("閉じる###CloseGuide")) {
                guide_.Stop();
                SaveGuideProgress();
            }
        } else {
            const auto total = lesson->steps.size();
            ImGui::ProgressBar(static_cast<float>(guide_.StepIndex()) / static_cast<float>(total), {-1, 0},
                               ("手順 " + std::to_string(guide_.StepIndex() + 1) + " / " + std::to_string(total)).c_str());
            ImGui::TextColored({0.45f, 0.8f, 1.0f, 1}, "%s", step->title.c_str());
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22);
            ImGui::TextUnformatted(step->body.c_str());
            if (!step->window.empty() && !targetShown) {
                const auto at = step->window.find("###");
                ImGui::TextColored({1.0f, 0.78f, 0.32f, 1}, "「%s」のタブを開いてください。", step->window.substr(0, at).c_str());
            }
            // The hint waits a little, so the step itself is read first.
            if (!step->hint.empty() && guide_.StepSeconds() > 20.0) ImGui::TextDisabled("ヒント: %s", step->hint.c_str());
            ImGui::PopTextWrapPos();
            ImGui::TextDisabled("できると自動で次へ進みます。");
            ImGui::BeginDisabled(guide_.StepIndex() == 0);
            if (ImGui::SmallButton("前へ###GuideBack")) {
                guide_.Back();
                SaveGuideProgress();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::SmallButton("この手順を飛ばす###GuideSkip")) {
                guide_.Next();
                SaveGuideProgress();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("ガイドを終わる###GuideStop")) {
                guide_.Stop();
                SaveGuideProgress();
            }
        }
    }
    ImGui::End();
}
#else
void Editor::LoadGuideProgress() {}
void Editor::SaveGuideProgress() {}
void Editor::DrawGuideMenu() {}
void Editor::DrawGuide(Scene&) {}
#endif

void Editor::SetExperience(EditorExperience::Level level, bool save) {
#ifndef USE_IMGUI
    experience_ = level;
    (void)save;
#else
    experience_ = level;
    using L = EditorExperience::Level;
    // The node editors follow the editor-wide level; they can still be switched on their own.
    visualScriptEditor_.SetEditMode(level == L::Simple     ? VisualScriptEditor::EditMode::Simple
                                    : level == L::Standard ? VisualScriptEditor::EditMode::Standard
                                                           : VisualScriptEditor::EditMode::Detailed);
    shaderGraphEditor_.SetEditMode(level == L::Simple ? ShaderGraphEditor::EditMode::Simple : ShaderGraphEditor::EditMode::Nodes);
    if (save && !teamRoot_.empty()) EditorExperience::Save(teamRoot_, level);
#endif
}

#ifdef USE_IMGUI
void Editor::DrawExperienceMenu() {
    if (!ImGui::BeginMenu("表示###ExperienceMenu")) return;
    using L = EditorExperience::Level;
    for (const auto level : {L::Simple, L::Standard, L::Detailed}) {
        const std::string label = std::string(EditorExperience::Name(level)) + "###Experience" + std::to_string(static_cast<int>(level));
        if (ImGui::MenuItem(label.c_str(), nullptr, experience_ == level)) SetExperience(level, true);
        ImGui::SetItemTooltip("%s", EditorExperience::Description(level));
    }
    if (experience_ == L::Simple) {
        ImGui::Separator();
        ImGui::TextDisabled("かんたん表示で隠している画面: 描画機能、パフォーマンス、ライティング");
    }
    ImGui::EndMenu();
}
#else
void Editor::DrawExperienceMenu() {}
#endif
