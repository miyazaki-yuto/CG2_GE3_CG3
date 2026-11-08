#include "GameCompositionView.h"
#include "EditorCommands.h"
#include "Editor.h"
#include "AssetManager.h"
#include "Graphics.h"
#include "Scene.h"
#include "SceneNavigator.h"
#include "TeamLocks.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")
namespace {
template <size_t N> void Put(std::array<char, N>& target, const std::string& text) {
    target.fill(0);
    std::copy_n(text.data(), (std::min)(text.size(), N - 1), target.data());
}
std::filesystem::path Path(const std::string& text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}
std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}
std::string SceneDialog(bool save) {
    std::array<wchar_t, 2048> file{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.lpstrFilter = L"Scene JSON (*.json)\0*.json\0";
    dialog.lpstrFile = file.data();
    dialog.nMaxFile = static_cast<DWORD>(file.size());
    dialog.lpstrDefExt = L"json";
    const auto directory = std::filesystem::absolute("Resources/Scenes");
    dialog.lpstrInitialDir = directory.c_str();
    dialog.Flags =
        OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)) ? Utf8(file.data())
                                                                          : std::string{};
}
std::string OwnerName(const TeamLocks::Lock& lock) {
    return lock.owner.empty() ? std::string("だれか") : lock.owner;
}
std::string LockTag(const TeamLocks::Lock& lock, int64_t now) {
    std::string tag = lock.mine ? "自分が編集中" : OwnerName(lock) + " が編集中";
    // A lock left behind is easy to miss, so its age shows once it has been held for a day.
    const int days = TeamLocks::AgeDays(lock, now);
    if (days >= 1) {
        tag += "（" + std::to_string(days) + "日前から）";
    }
    return tag;
}
// "（11月5日 10:20から）" in this PC's time zone, or nothing when the server gave no time.
std::string LockSince(const TeamLocks::Lock& lock) {
    int64_t seconds = 0;
    if (!TeamLocks::ParseTime(lock.lockedAt, seconds)) {
        return {};
    }
    const std::time_t time = static_cast<std::time_t>(seconds);
    std::tm local{};
    if (localtime_s(&local, &time) != 0) {
        return {};
    }
    char text[64];
    std::snprintf(text, sizeof(text), "（%d月%d日 %d:%02dから）", local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min);
    return text;
}
void Star(ImDrawList& draw, ImVec2 center, float radius, ImU32 color) {
    ImVec2 points[10];
    constexpr float pi = 3.14159265359f;
    for (int i = 0; i < 10; ++i) {
        const float angle = -pi * .5f + static_cast<float>(i) * pi * .2f;
        const float r = i % 2 == 0 ? radius : radius * .43f;
        points[i] = {center.x + std::cos(angle) * r, center.y + std::sin(angle) * r};
    }
    for (int i = 0; i < 10; ++i) {
        draw.AddTriangleFilled(center, points[i], points[(i + 1) % 10], color);
    }
}
} // namespace
#endif

void GameCompositionView::Draw(Editor& editor, Scene& scene, bool playing) {
#ifdef USE_IMGUI
    ImGui::SetNextWindowSize({265, 600}, ImGuiCond_FirstUseEver);
    ImGui::Begin("ゲーム構成###Game Composition");
    focused_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (!editor.compositionEnabled_) {
        ImGui::TextWrapped("ゲーム構成を初期化していません。");
        if (!editor.compositionError_.empty()) {
            ImGui::TextWrapped("%s", editor.compositionError_.c_str());
        }
        ImGui::End();
        return;
    }
    auto& project = editor.gameProject_;
    auto& documents = editor.documents_;
    const bool locked = playing || scene.HasPendingDebugFrame();
    const auto navigation = scene.GetGameSession()->GetSceneNavigation();
    ImGui::BeginDisabled(locked);
    if (ImGui::Button("+###AddCompositionScene")) {
        ImGui::OpenPopup("AddSceneMenu");
    }
    ImGui::SameLine();
    if (ImGui::Button("すべて保存###SaveAllComposition")) {
        editor.SaveCompositionScene(scene, true);
        message_ = editor.lastMessage_;
    }
    if (ImGui::BeginPopup("AddSceneMenu")) {
        if (ImGui::MenuItem("新規シーン...###CreateCompositionScene")) {
            dialog_ = Dialog::Create;
            target_.clear();
            Put(name_, "新しいシーン");
            Put(path_, "Resources/Scenes/NewScene.json");
            openDialog_ = true;
        }
        if (ImGui::MenuItem("ひな形から作成...（おすすめ）###TemplateCompositionScene")) {
            openTemplate_ = true;
        }
        if (ImGui::MenuItem("既存シーンを追加...###ImportCompositionScene")) {
            const auto path = SceneDialog(false);
            if (!path.empty()) {
                editor.RequestOpenScene(path);
                message_ = editor.lastMessage_;
            }
        }
        ImGui::EndPopup();
    }
    ImGui::BeginDisabled(!project.CanUndo());
    if (ImGui::SmallButton("元に戻す###UndoComposition")) {
        project.Undo();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!project.CanRedo());
    if (ImGui::SmallButton("やり直す###RedoComposition")) {
        project.Redo();
    }
    ImGui::EndDisabled();
    if (focused_ && !ImGui::IsAnyItemActive()) {
        if (EditorCommands::Pressed("edit.undo")) {
            project.Undo();
        } else if (EditorCommands::Pressed("edit.redo")) {
            project.Redo();
        }
    }
    if (ImGui::SmallButton("構成を保存###SaveGameProject")) {
        std::string error;
        message_ = project.Save(error) ? "ゲーム構成を保存しました。" : error;
    }
    ImGui::SameLine();
    if (project.IsDirty()) {
        ImGui::TextColored({1, .72f, .32f, 1}, "構成: 未保存");
    } else {
        ImGui::TextDisabled("構成: 保存済み");
    }
    ImGui::EndDisabled();
    if (ImGui::GetTime() >= nextPoll_) {
        nextPoll_ = ImGui::GetTime() + 0.75;
        projectExternalChange_ = project.HasExternalChange();
        for (const auto& guid : project.GetState().sceneOrder) {
            external_[guid] = documents.HasExternalChange(guid);
        }
    }
    if (projectExternalChange_) {
        ImGui::TextWrapped("構成ファイルの外部変更があります。");
        ImGui::BeginDisabled(locked);
        if (ImGui::SmallButton("外部構成を読み直す###ReloadGameProject")) {
            std::string error;
            if (project.Load(project.GetPath(), error)) {
                projectExternalChange_ = false;
                for (const auto& guid : project.GetState().sceneOrder) {
                    documents.Track(guid, error);
                }
                message_ = "外部構成を読み込みました。シーンの未保存編集は保持しています。";
            } else {
                message_ = error;
            }
        }
        if (ImGui::SmallButton("現在の構成で上書き###OverwriteGameProject")) {
            std::string error;
            message_ = project.Save(error, true) ? "構成を上書き保存しました。" : error;
        }
        ImGui::EndDisabled();
    }
    if (playing) {
        ImGui::TextDisabled("再生中: 構成の変更は停止後に行えます。");
    }
    if (!editor.compositionError_.empty()) {
        ImGui::TextColored({1.0f, 0.48f, 0.40f, 1.0f}, "シーンを切り替えられませんでした。");
        ImGui::TextWrapped("%s", editor.compositionError_.c_str());
    }
    if (const auto* held = editor.FindTeamLock(documents.ActiveGuid()); held != nullptr && !held->mine) {
        ImGui::TextColored({1.0f, 0.68f, 0.30f, 1.0f}, "このシーンは %s さんが編集中です。", OwnerName(*held).c_str());
        ImGui::TextWrapped("同時に変更すると競合することがあります。変更する前に声をかけてください。");
    }
    ImGui::Separator();
    const auto now = static_cast<int64_t>(std::time(nullptr));
    const auto order = project.GetState().sceneOrder;
    ImGui::BeginChild("CompositionCards",
                      {0, (std::max)(100.0f, ImGui::GetContentRegionAvail().y - 52)}, false);
    for (size_t index = 0; index < order.size(); ++index) {
        const auto& guid = order[index];
        const auto name = documents.Name(guid);
        const bool active = documents.ActiveGuid() == guid;
        const bool running = playing && navigation != nullptr && navigation->currentGuid == guid;
        const bool dirty = documents.IsDirty(guid);
        const bool startup = project.GetState().startupSceneGuid == guid;
        const float width = (std::max)(100.0f, ImGui::GetContentRegionAvail().x - 3),
                    imageHeight = (width - 18) * 9.0f / 16.0f, height = imageHeight + 49;
        ImGui::PushID(guid.c_str());
        const ImVec2 first = ImGui::GetCursorScreenPos(), last{first.x + width, first.y + height};
        ImGui::InvisibleButton("SceneCard", {width, height});
        const bool hovered = ImGui::IsItemHovered();
        if (!locked && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            editor.RequestCompositionScene(guid);
        }
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(first, last,
                            hovered ? IM_COL32(35, 39, 46, 255) : IM_COL32(25, 28, 33, 255), 7);
        draw->AddRect(first, last,
                      running  ? IM_COL32(91, 211, 146, 255)
                      : active ? IM_COL32(72, 154, 237, 255)
                               : IM_COL32(55, 61, 70, 255),
                      7, 0, active || running ? 2.0f : 1.0f);
        if (startup) {
            Star(*draw, {first.x + 15, first.y + 16}, 7, IM_COL32(245, 203, 102, 255));
        }
        if (running) {
            draw->AddTriangleFilled({last.x - 19, first.y + 10}, {last.x - 19, first.y + 23},
                                    {last.x - 9, first.y + 16}, IM_COL32(99, 224, 157, 255));
        }
        if (dirty) {
            draw->AddCircleFilled({last.x - 31, first.y + 16}, 4, IM_COL32(241, 179, 84, 255));
        }
        const ImVec4 clip{first.x + 29, first.y, last.x - 40, first.y + 30};
        const auto title = std::to_string(index + 1) + "  " + name;
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {first.x + 29, first.y + 6},
                      IM_COL32(221, 228, 236, 255), title.c_str(), nullptr, 0, &clip);
        const ImVec2 imageFirst{first.x + 9, first.y + 32}, imageLast{last.x - 9, last.y - 9};
        const auto texture = editor.thumbnails_.Texture(guid);
        if (texture != 0) {
            draw->AddImage(static_cast<ImTextureID>(texture), imageFirst, imageLast);
        } else {
            draw->AddRectFilled(imageFirst, imageLast, IM_COL32(18, 21, 27, 255), 3);
            draw->AddText({imageFirst.x + 9, imageFirst.y + imageHeight * .4f},
                          IM_COL32(107, 124, 145, 255), "SCENE PREVIEW");
        }
        const auto* teamLock = editor.FindTeamLock(guid);
        if (teamLock != nullptr) {
            // A tag on the preview: who has this scene. Faded when the list could not be refreshed.
            const auto tag = LockTag(*teamLock, now);
            const int alpha = editor.teamLocksFailed_ ? 130 : 235;
            const ImU32 fill = teamLock->mine ? IM_COL32(52, 112, 190, alpha) : IM_COL32(205, 120, 38, alpha);
            const ImVec2 text = ImGui::CalcTextSize(tag.c_str());
            const float tagWidth = (std::min)(text.x + 14, imageLast.x - imageFirst.x - 12);
            const ImVec2 tagFirst{imageFirst.x + 6, imageLast.y - text.y - 12}, tagLast{tagFirst.x + tagWidth, imageLast.y - 6};
            draw->AddRectFilled(tagFirst, tagLast, fill, 4);
            const ImVec4 tagClip{tagFirst.x, tagFirst.y, tagLast.x - 5, tagLast.y};
            draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {tagFirst.x + 7, tagFirst.y + 3},
                          IM_COL32(255, 255, 255, editor.teamLocksFailed_ ? 170 : 255), tag.c_str(), nullptr, 0, &tagClip);
        }
        if (external_[guid]) {
            draw->AddCircleFilled({last.x - 12, last.y - 13}, 4, IM_COL32(237, 103, 103, 255));
        }
        if (hovered) {
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(name.c_str());
            if (const auto* document = documents.Find(guid)) {
                ImGui::TextWrapped("%s", document->path.c_str());
            }
            if (teamLock != nullptr) {
                const auto since = LockSince(*teamLock);
                if (teamLock->mine) {
                    ImGui::Text("自分が編集中です%s。ほかの人のゲーム構成にも表示されます。", since.c_str());
                } else {
                    ImGui::Text("%s さんが編集中です%s。", OwnerName(*teamLock).c_str(), since.c_str());
                    ImGui::TextUnformatted("同時に変更すると競合することがあります。");
                }
                if (editor.teamLocksFailed_) {
                    ImGui::TextDisabled("最新の状態を確認できていません。前回確認した内容です。");
                }
            }
            if (dirty) {
                ImGui::TextUnformatted("未保存の編集があります。");
            }
            if (external_[guid]) {
                ImGui::TextUnformatted("外部でシーンファイルが変更されています。");
            }
            const auto& error = editor.thumbnails_.Error(guid);
            if (!error.empty()) {
                ImGui::TextWrapped("%s", error.c_str());
            }
            ImGui::EndTooltip();
        }
        if (!locked && ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("CG2_COMPOSITION_SCENE", guid.c_str(), guid.size() + 1);
            ImGui::TextUnformatted(name.c_str());
            ImGui::EndDragDropSource();
        }
        if (!locked && ImGui::BeginDragDropTarget()) {
            if (const auto* payload = ImGui::AcceptDragDropPayload("CG2_COMPOSITION_SCENE")) {
                if (payload->DataSize > 0 && payload->DataSize <= 129) {
                    const auto* bytes = static_cast<const char*>(payload->Data);
                    if (bytes[payload->DataSize - 1] == '\0') {
                        const std::string source(bytes);
                        const auto from = std::find(order.begin(), order.end(), source);
                        if (from != order.end()) {
                            size_t destination =
                                index +
                                (ImGui::GetMousePos().y > (first.y + last.y) * .5f ? 1u : 0u);
                            if (static_cast<size_t>(from - order.begin()) < destination) {
                                --destination;
                            }
                            destination = (std::min)(destination, order.size() - 1);
                            std::string error;
                            if (!project.Move(source, destination, error)) {
                                message_ = error;
                            }
                        }
                    }
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (!locked && ImGui::BeginPopupContextItem("SceneCardMenu")) {
            if (ImGui::MenuItem("起動シーンに指定###SetStartupScene")) {
                std::string error;
                if (!project.SetStartup(guid, error)) {
                    message_ = error;
                }
            }
            if (ImGui::MenuItem("名前を変更...###RenameCompositionScene")) {
                dialog_ = Dialog::Rename;
                target_ = guid;
                Put(name_, name);
                openDialog_ = true;
            }
            if (ImGui::MenuItem("複製...###DuplicateCompositionScene")) {
                dialog_ = Dialog::Duplicate;
                target_ = guid;
                Put(name_, name + " コピー");
                const auto* document = documents.Find(guid);
                Put(path_, document != nullptr
                               ? Utf8(Path(document->path).parent_path() /
                                      (Path(document->path).stem().wstring() + L"_Copy.json"))
                               : "Resources/Scenes/Copy.json");
                openDialog_ = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("このシーンを保存###SaveCompositionScene")) {
                if (active) {
                    editor.SaveCompositionScene(scene, false);
                    message_ = editor.lastMessage_;
                } else {
                    std::string error;
                    const bool saved = documents.Save(guid, error);
                    message_ = saved ? "シーンを保存しました。" : error;
                    if (saved) {
                        editor.RequestCompositionThumbnail(guid);
                    }
                }
            }
            if (ImGui::MenuItem("プレビューを更新###RefreshScenePreview")) {
                editor.RequestCompositionThumbnail(guid);
            }
            if (ImGui::MenuItem("未保存変更を破棄して外部版へ###ReloadCompositionScene")) {
                editor.RequestCompositionScene(guid);
                editor.pendingDiscardScene_ = true;
            }
            if (external_[guid] &&
                ImGui::MenuItem("ローカル版で上書き保存###OverwriteCompositionScene")) {
                if (active) {
                    editor.SaveCompositionScene(scene, false, true);
                    message_ = editor.lastMessage_;
                } else {
                    std::string error;
                    message_ =
                        documents.Save(guid, error, true) ? "シーンを上書き保存しました。" : error;
                }
            }
            ImGui::Separator();
            const bool lockBusy = editor.TeamLocksBusy();
            if (teamLock != nullptr && !teamLock->mine) {
                ImGui::TextDisabled("%s さんが編集中", OwnerName(*teamLock).c_str());
            } else if (teamLock != nullptr) {
                if (ImGui::MenuItem("編集を終える###UnlockCompositionScene", nullptr, false, !lockBusy)) {
                    editor.RequestTeamLock(guid, false);
                }
            } else if (ImGui::MenuItem("編集中にする（チームに知らせる）###LockCompositionScene", nullptr, false,
                                       editor.teamReady_ && !lockBusy && !editor.TeamLockPath(guid).empty())) {
                editor.RequestTeamLock(guid, true);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("構成から外す###RemoveCompositionScene")) {
                std::string error;
                message_ = project.Remove(guid, error)
                               ? "構成から外しました。ファイルと編集内容は保持しています。"
                               : error;
            }
            ImGui::EndPopup();
        }
        const auto transition = project.TransitionFor(guid);
        const std::string transitionLabel =
            transition.kind == SceneTransitionSettings::Kind::None
                ? "＋ トランジションを追加###TransitionGap"
                : std::string("◆ ") + SceneTransitionSettings::Name(transition.kind) +
                      "###TransitionGap";
        ImGui::BeginDisabled(locked);
        if (ImGui::Button(transitionLabel.c_str(), {width, 0})) {
            transitionTarget_ = guid;
            transitionDraft_ = transition;
            if (transitionDraft_.kind == SceneTransitionSettings::Kind::None)
                transitionDraft_.kind = SceneTransitionSettings::Kind::Fade;
            openTransition_ = true;
            previewTransition_ = false;
            transitionPreview_ = SceneTransition{};
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(
                "このシーンから移動するときの演出です。並べ替えてもこのシーンに付いて移動します。次へ・指定先へ・再開始に適用します。");
        ImGui::PopID();
        ImGui::Dummy({0, 7});
    }
    if (order.empty()) {
        ImGui::TextWrapped("+からシーンを作成・追加してください。「ひな形から作成」なら、すぐに動くシーンができます。");
    }
    ImGui::EndChild();
    ImGui::TextDisabled("星: 起動 / 黄丸: 未保存");
    ImGui::TextDisabled("青枠: 編集 / 緑枠: 実行");
    ImGui::TextDisabled("青札: 自分が編集中 / 橙札: ほかの人");
    if (editor.teamReady_) {
        if (editor.TeamLocksBusy() && !editor.teamLocksKnown_) {
            ImGui::TextDisabled("編集中の人を確認しています...");
        } else if (editor.teamLocksFailed_) {
            ImGui::TextDisabled("編集中の人を確認できません。");
            if (ImGui::IsItemHovered() && !editor.teamLockMessage_.empty()) {
                ImGui::SetTooltip("%s", editor.teamLockMessage_.c_str());
            }
        } else if (!editor.teamLockMessage_.empty()) {
            ImGui::TextWrapped("%s", editor.teamLockMessage_.c_str());
        }
    }
    if (!message_.empty()) {
        ImGui::TextWrapped("%s", message_.c_str());
    }
    if (openTransition_) {
        openTransition_ = false;
        ImGui::OpenPopup("シーン間のトランジション###CompositionTransition");
    }
    if (ImGui::BeginPopupModal("シーン間のトランジション###CompositionTransition", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s から移動するとき", documents.Name(transitionTarget_).c_str());
        ImGui::BeginDisabled(locked);
        int kind = static_cast<int>(transitionDraft_.kind);
        const char* kinds[] = {"なし", "フェード", "左からワイプ", "右からワイプ"};
        ImGui::SetNextItemWidth(300);
        if (ImGui::Combo("種類###TransitionKind", &kind, kinds, 4))
            transitionDraft_.kind = static_cast<SceneTransitionSettings::Kind>(kind);
        ImGui::ColorEdit3("色###TransitionColor", transitionDraft_.color.data());
        ImGui::DragFloat("覆う時間###TransitionOut", &transitionDraft_.outSeconds, .01f, 0, 30,
                         "%.2f秒", ImGuiSliderFlags_AlwaysClamp);
        ImGui::DragFloat("覆ったままの時間###TransitionHold", &transitionDraft_.holdSeconds, .01f,
                         0, 30, "%.2f秒", ImGuiSliderFlags_AlwaysClamp);
        ImGui::DragFloat("開く時間###TransitionIn", &transitionDraft_.inSeconds, .01f, 0, 30,
                         "%.2f秒", ImGuiSliderFlags_AlwaysClamp);
        ImGui::Checkbox("滑らかな変化###TransitionSmooth", &transitionDraft_.smooth);
        if (ImGui::Button("プレビュー###PreviewTransition")) {
            previewTransition_ = transitionPreview_.Begin(transitionDraft_);
        }
        if (previewTransition_) {
            transitionPreview_.Advance(ImGui::GetIO().DeltaTime);
            if (transitionPreview_.GetPhase() == SceneTransition::Phase::Covered) {
                transitionPreview_.MarkPresented();
                if (transitionPreview_.ReadyToLoad())
                    transitionPreview_.Reveal();
            }
            if (!transitionPreview_.Active())
                previewTransition_ = false;
        }
        const ImVec2 first = ImGui::GetCursorScreenPos(), last{first.x + 300, first.y + 169};
        ImGui::Dummy({300, 169});
        auto* draw = ImGui::GetWindowDrawList();
        const bool next = transitionPreview_.GetPhase() == SceneTransition::Phase::Opening ||
                          (!previewTransition_ && transitionPreview_.Settings().kind !=
                                                      SceneTransitionSettings::Kind::None);
        auto source = std::find(order.begin(), order.end(), transitionTarget_);
        std::string previewGuid = transitionTarget_;
        if (next && source != order.end() && source + 1 != order.end())
            previewGuid = *(source + 1);
        const auto previewTexture = editor.thumbnails_.Texture(previewGuid);
        if (previewTexture)
            draw->AddImage(static_cast<ImTextureID>(previewTexture), first, last);
        else
            draw->AddRectFilled(first, last,
                                next ? IM_COL32(40, 80, 60, 255) : IM_COL32(40, 55, 85, 255));
        if (transitionPreview_.Active()) {
            const float cover = transitionPreview_.Coverage();
            const auto& t = transitionPreview_.Settings();
            const bool fade = t.kind == SceneTransitionSettings::Kind::Fade;
            ImVec2 a = first, b = last;
            if (!fade) {
                if (t.kind == SceneTransitionSettings::Kind::WipeRight)
                    a.x = last.x - 300 * cover;
                else
                    b.x = first.x + 300 * cover;
            }
            draw->AddRectFilled(a, b,
                                ImGui::ColorConvertFloat4ToU32(
                                    {t.color[0], t.color[1], t.color[2], fade ? cover : 1}));
        }
        ImGui::TextDisabled("プレビューはゲームやシーンの編集状態を進めません。");
        if (ImGui::Button("適用###ApplyTransition")) {
            std::string error;
            if (project.SetTransition(transitionTarget_, transitionDraft_, error)) {
                message_ = "トランジションを設定しました。すべて保存で構成へ保存できます。";
                ImGui::CloseCurrentPopup();
            } else
                message_ = error;
        }
        ImGui::SameLine();
        if (ImGui::Button("削除###RemoveTransition")) {
            std::string error;
            if (project.RemoveTransition(transitionTarget_, error)) {
                message_ = "トランジションを外しました。";
                ImGui::CloseCurrentPopup();
            } else
                message_ = error;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("キャンセル###CancelTransition"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    DrawTemplateDialog(editor, locked);
    if (openDialog_) {
        openDialog_ = false;
        ImGui::OpenPopup("シーンの作成・編集###CompositionSceneDialog");
    }
    if (ImGui::BeginPopupModal("シーンの作成・編集###CompositionSceneDialog", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::BeginDisabled(locked);
        ImGui::SetNextItemWidth(420);
        ImGui::InputText("シーン名###CompositionSceneName", name_.data(), name_.size());
        if (dialog_ != Dialog::Rename) {
            ImGui::SetNextItemWidth(420);
            ImGui::InputText("保存先###CompositionScenePath", path_.data(), path_.size());
            if (ImGui::Button("保存先を選択...###ChooseCompositionScenePath")) {
                const auto file = SceneDialog(true);
                if (!file.empty()) {
                    Put(path_, file);
                }
            }
            if (dialog_ == Dialog::Duplicate) {
                ImGui::TextWrapped("モデル・テクスチャ・Visual Scriptファイルは元と共有します。");
            }
        }
        if (ImGui::Button("確定###ConfirmCompositionScene")) {
            std::string error;
            bool ok = name_[0] != 0;
            if (!ok) {
                error = "シーン名を入力してください。";
            } else {
                ok = editor.CaptureComposition(scene, error);
            }
            if (ok && dialog_ == Dialog::Rename) {
                if (target_ == documents.ActiveGuid()) {
                    std::string before;
                    editor.sceneSerializer_.SerializeToString(scene, before, error);
                    scene.SetName(name_.data());
                    editor.CommitHistory(scene, "シーン名を変更", std::move(before),
                                         editor.selectedGameObjectId_);
                    ok = documents.Capture(scene, error);
                } else {
                    ok = documents.Rename(target_, name_.data(), error);
                }
            } else if (ok) {
                std::string guid;
                ok = documents.Create(path_.data(), name_.data(), guid, error,
                                      dialog_ == Dialog::Duplicate ? target_ : std::string{});
                if (ok) {
                    ok = project.Add(guid, error);
                    if (ok) {
                        editor.RequestCompositionScene(guid);
                    }
                }
            }
            if (ok) {
                dialog_ = Dialog::None;
                ImGui::CloseCurrentPopup();
                message_.clear();
            } else {
                message_ = error;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("キャンセル###CancelCompositionScene")) {
            dialog_ = Dialog::None;
            ImGui::CloseCurrentPopup();
        }
        if (!message_.empty()) {
            ImGui::TextWrapped("%s", message_.c_str());
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    if (!playing) {
        scene.GetGameSession()->SetSceneNavigation(documents.Navigation(project));
    }
    ImGui::End();
#else
    (void)editor;
    (void)scene;
    (void)playing;
#endif
}

void GameCompositionView::DrawTemplateDialog(Editor& editor, bool locked) {
#ifdef USE_IMGUI
    if (waitingTemplate_ && !editor.pendingSceneTemplate_) {
        waitingTemplate_ = false;
        message_ = editor.lastMessage_;
    }
    if (openTemplate_) {
        openTemplate_ = false;
        templateError_.clear();
        if (templateName_[0] == 0) Put(templateName_, "MyStage");
        ImGui::OpenPopup("ひな形からシーンを作成###SceneTemplateDialog");
    }
    ImGui::SetNextWindowSize({640, 0}, ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("ひな形からシーンを作成###SceneTemplateDialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::TextWrapped("作ったあとすぐに再生して動かせるシーンです。中身はふつうのオブジェクトとノードなので、あとから自由に変えられます。");
    ImGui::Separator();
    const auto& list = SceneTemplates::List();
    for (size_t i = 0; i < list.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::RadioButton(list[i].name, templateKind_ == static_cast<int>(i))) templateKind_ = static_cast<int>(i);
        ImGui::Indent();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 560);
        ImGui::TextDisabled("%s", list[i].description);
        ImGui::PopTextWrapPos();
        ImGui::Unindent();
        ImGui::PopID();
    }
    ImGui::Separator();
    ImGui::SetNextItemWidth(280);
    ImGui::InputText("名前###SceneTemplateName", templateName_.data(), templateName_.size());
    const std::string folder = "Resources/Scenes/" + std::string(templateName_.data());
    ImGui::TextDisabled("保存先: %s（既存のファイルは上書きしません）", folder.c_str());
    const auto kind = list[static_cast<size_t>(templateKind_)].kind;
    if (kind == SceneTemplates::Kind::TitleAndSettings) {
        ImGui::Checkbox("タイトルを起動シーンにする###SceneTemplateStartup", &templateStartup_);
    }
    ImGui::BeginDisabled(locked || editor.pendingSceneTemplate_.has_value() || editor.assetManager_ == nullptr);
    if (ImGui::Button("作成###CreateSceneTemplate")) {
        Editor::PendingSceneTemplate pending;
        pending.makeStartup = templateStartup_;
        if (SceneTemplates::Build(*editor.assetManager_, kind, folder, templateName_.data(), pending.result, templateError_)) {
            editor.pendingSceneTemplate_ = std::move(pending);
            waitingTemplate_ = true;
            message_ = "シーンを作っています...";
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("キャンセル###CancelSceneTemplate")) ImGui::CloseCurrentPopup();
    if (!templateError_.empty()) ImGui::TextColored({1.0f, 0.48f, 0.40f, 1.0f}, "%s", templateError_.c_str());
    ImGui::Separator();
    ImGui::TextDisabled("タイトル→ステージ→結果のゲーム一式は、「共同制作・ガイド」パネルの「ゲームスターター」から作れます。");
    ImGui::EndPopup();
#else
    (void)editor;
    (void)locked;
#endif
}
