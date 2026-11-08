#include "Editor.h"

#ifdef USE_IMGUI
#include "EditorCommands.h"
#include "TeamWorkspace.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace {
using TW = TeamWorkspace;
constexpr size_t kMaximumRecentCommands = 12;
constexpr const char* kPaletteId = "コマンドパレット###CommandPalette";

std::filesystem::path KeybindingsPath(const std::string& root) {
    return TW::Path(TW::LocalDirectory(root)) / "Keybindings.json";
}

void FocusPanel(const char* name) {
    ImGuiWindow* window = ImGui::FindWindowByName(name);
    if (window == nullptr)
        return;
    ImGui::FocusWindow(window);
    if (window->DockNode != nullptr && window->DockNode->TabBar != nullptr)
        window->DockNode->TabBar->NextSelectedTabId = window->TabId;
}
} // namespace

void Editor::LoadEditorCommandSettings() {
    auto& registry = EditorCommands::Get().Commands();
    if (const auto* settings = teamLocal_.Find("editorCommands")) {
        if (const auto* keymap = settings->Find("gizmoKeymap"))
            registry.SetGizmoKeymap(keymap->string == "unity" ? EditorCommands::GizmoKeymap::Unity
                                                              : EditorCommands::GizmoKeymap::Blender);
        paletteRecent_.clear();
        if (const auto* recent = settings->Find("recent"))
            for (const auto& item : recent->array)
                paletteRecent_.push_back(item.string);
    }
    std::ifstream file(KeybindingsPath(teamRoot_), std::ios::binary);
    if (!file)
        return;
    std::stringstream text;
    text << file.rdbuf();
    std::string error;
    const bool loaded = registry.LoadOverrides(text.str(), error);
    if (!error.empty())
        lastMessage_ = (loaded ? "一部のキー設定を読み込めませんでした: "
                               : "キー設定を読み込めません。既定のキーを使います: ") + error;
}

void Editor::SaveEditorCommandSettings() {
    if (!teamReady_)
        return;
    const auto& registry = EditorCommands::Get().Commands();
    auto settings = TW::Object();
    settings.object["gizmoKeymap"] = TW::String(
        registry.GetGizmoKeymap() == EditorCommands::GizmoKeymap::Unity ? "unity" : "blender");
    auto recent = TW::Array();
    for (const std::string& id : paletteRecent_)
        recent.array.push_back(TW::String(id));
    settings.object["recent"] = std::move(recent);
    teamLocal_.object["editorCommands"] = std::move(settings);
    std::string error;
    if (!TW::SaveLocal(teamRoot_, teamLocal_, error))
        lastMessage_ = "個人設定の保存に失敗: " + error;
}

void Editor::SaveKeybindings() {
    if (!teamReady_)
        return;
    const auto path = KeybindingsPath(teamRoot_);
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << EditorCommands::Get().Commands().SaveOverrides();
        if (!file.good()) {
            lastMessage_ = "キー設定を保存できません。";
            return;
        }
    }
    std::filesystem::rename(temporary, path, ec);
    if (ec)
        lastMessage_ = "キー設定を保存できません: " + ec.message();
}

void Editor::ProcessEditorCommands() {
    auto& service = EditorCommands::Get();
    const bool locked = isPlaying_;
    if (service.Pressed("palette.open"))
        paletteOpenRequested_ = true;
    if (service.Pressed("view.keybindings"))
        keybindingsOpen_ = true;
    if (service.Pressed("layout.reset"))
        resetDockLayoutRequested_ = true;
    if (service.Pressed("play.toggle") && !prefabDocuments_.IsOpen())
        playModeRequest_ = isPlaying_ ? PlayModeRequest::Stop : PlayModeRequest::Start;
    if (service.Pressed("view.toggleGizmos"))
        showSceneGizmos_ = !showSceneGizmos_;
    if (service.Pressed("view.toggleGrid"))
        showSceneGrid_ = !showSceneGrid_;

    const std::pair<const char*, const char*> panels[] = {
        {"panel.scene", "シーンビュー###Scene View"},
        {"panel.game", "ゲームビュー###Game View"},
        {"panel.hierarchy", "ヒエラルキー###Hierarchy"},
        {"panel.inspector", "インスペクター###Inspector"},
        {"panel.assets", "アセット###Assets"},
        {"panel.problems", "問題###Problems"},
        {"panel.visualScript", "ビジュアルスクリプト###Visual Script"},
        {"panel.shaderGraph", "シェーダーグラフ###Shader Graph"},
    };
    for (const auto& [id, window] : panels)
        if (service.Pressed(id))
            FocusPanel(window);

    if (transformGizmoActive_ || locked)
        return;
    if (service.Pressed("gizmo.toggleSpace"))
        transformGizmoSpace_ = transformGizmoSpace_ == TransformGizmoSpace::Global
                                   ? TransformGizmoSpace::Local
                                   : TransformGizmoSpace::Global;
    // Blender keys start a modal drag from DrawTransformGizmo. Unity keys and the palette only
    // choose the tool, which also has to work with nothing selected.
    const bool unity =
        service.Commands().GetGizmoKeymap() == EditorCommands::GizmoKeymap::Unity;
    const std::pair<const char*, TransformGizmoOperation> tools[] = {
        {"gizmo.translate", TransformGizmoOperation::Translate},
        {"gizmo.rotate", TransformGizmoOperation::Rotate},
        {"gizmo.scale", TransformGizmoOperation::Scale},
    };
    for (const auto& [id, operation] : tools)
        if (service.Pressed(id) && (unity || service.Triggered(id)))
            transformGizmoOperation_ = operation;
}

void Editor::DrawCommandMenus() {
    auto& service = EditorCommands::Get();
    const auto item = [&service](const char* id) {
        const auto* command = service.Commands().Find(id);
        if (command && ImGui::MenuItem(command->label.c_str(), service.Commands().KeyText(id).c_str()))
            service.Trigger(id);
    };
    if (ImGui::BeginMenu("編集###EditMenu")) {
        item("edit.undo");
        item("edit.redo");
        ImGui::Separator();
        item("file.save");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("ツール###ToolsMenu")) {
        item("palette.open");
        item("view.keybindings");
        ImGui::EndMenu();
    }
}

void Editor::DrawCommandPalette() {
    auto& service = EditorCommands::Get();
    auto& registry = service.Commands();
    if (paletteOpenRequested_) {
        paletteOpenRequested_ = false;
        paletteQuery_.fill('\0');
        paletteSelection_ = 0;
        paletteScope_ = static_cast<int>(service.FocusScope());
        paletteFocusInput_ = true;
        ImGui::OpenPopup(kPaletteId);
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float width = (std::min)(ImGui::GetFontSize() * 38.0f, viewport->WorkSize.x - 32.0f);
    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f, viewport->WorkPos.y + ImGui::GetFontSize() * 3.0f),
        ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
    if (!ImGui::BeginPopup(kPaletteId, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav))
        return;

    if (paletteFocusInput_) {
        ImGui::SetKeyboardFocusHere();
        paletteFocusInput_ = false;
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::InputTextWithHint("##PaletteQuery", "コマンド名で検索（英語でも可）", paletteQuery_.data(),
                                 paletteQuery_.size()))
        paletteSelection_ = 0;

    const auto scope = static_cast<EditorCommands::Scope>(paletteScope_);
    const auto available = [&](const EditorCommands::Command& command) {
        using EditorCommands::Scope;
        if (command.id == "palette.open")
            return false;
        if (command.scope == Scope::Scene)
            return !isPlaying_;
        if (command.scope != Scope::Global)
            return command.scope == scope;
        if (command.id == "play.toggle")
            return !prefabDocuments_.IsOpen();
        if (!EditorCommands::IsDocumentScope(scope) && scope != Scope::Composition) {
            if (command.id == "edit.undo")
                return CanUndo();
            if (command.id == "edit.redo")
                return CanRedo();
        }
        return true;
    };

    auto results = registry.Search(paletteQuery_.data(), paletteRecent_);
    std::stable_partition(results.begin(), results.end(),
                          [&](const EditorCommands::Command* command) { return available(*command); });
    const int count = static_cast<int>(results.size());
    bool moved = false;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && count > 0) {
        paletteSelection_ = (std::min)(count - 1, paletteSelection_ + 1);
        moved = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && count > 0) {
        paletteSelection_ = (std::max)(0, paletteSelection_ - 1);
        moved = true;
    }
    paletteSelection_ = (std::clamp)(paletteSelection_, 0, (std::max)(0, count - 1));

    const EditorCommands::Command* chosen = nullptr;
    if (count > 0 && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) &&
        available(*results[paletteSelection_]))
        chosen = results[paletteSelection_];

    const float listHeight = ImGui::GetTextLineHeightWithSpacing() * (std::min)(12, (std::max)(count, 1)) +
                             ImGui::GetStyle().WindowPadding.y;
    if (ImGui::BeginChild("##PaletteResults", ImVec2(0.0f, listHeight), false, ImGuiWindowFlags_NoNav)) {
        if (count == 0)
            ImGui::TextDisabled("一致するコマンドがありません。");
        for (int i = 0; i < count; ++i) {
            const auto& command = *results[i];
            const bool usable = available(command);
            ImGui::PushID(command.id.c_str());
            ImGui::BeginDisabled(!usable);
            const std::string label = command.category + ": " + command.label;
            if (ImGui::Selectable(label.c_str(), i == paletteSelection_) && usable)
                chosen = &command;
            ImGui::EndDisabled();
            if (i == paletteSelection_ && moved)
                ImGui::SetScrollHereY();
            // Shown here so the palette also teaches the key for next time.
            const std::string keys = registry.KeyText(command.id);
            if (!keys.empty()) {
                const float keyWidth = ImGui::CalcTextSize(keys.c_str()).x;
                ImGui::SameLine(ImGui::GetContentRegionMax().x - keyWidth);
                ImGui::TextDisabled("%s", keys.c_str());
            }
            if (!usable && command.scope != EditorCommands::Scope::Global && command.scope != scope &&
                ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%sで使えます。", EditorCommands::ScopeName(command.scope));
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    if (chosen != nullptr) {
        paletteRecent_.erase(std::remove(paletteRecent_.begin(), paletteRecent_.end(), chosen->id), paletteRecent_.end());
        paletteRecent_.insert(paletteRecent_.begin(), chosen->id);
        if (paletteRecent_.size() > kMaximumRecentCommands)
            paletteRecent_.resize(kMaximumRecentCommands);
        SaveEditorCommandSettings();
        service.Trigger(chosen->id);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Editor::DrawKeybindingsWindow() {
    auto& service = EditorCommands::Get();
    auto& registry = service.Commands();
    service.SetSuspended(keybindingsOpen_ && !keybindingCapture_.empty());
    if (!keybindingsOpen_)
        return;
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 42.0f, ImGui::GetFontSize() * 30.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("キー設定###Keybindings", &keybindingsOpen_)) {
        ImGui::End();
        keybindingCapture_.clear();
        return;
    }

    ImGui::TextUnformatted("ギズモのキー");
    ImGui::SameLine();
    const bool unity = registry.GetGizmoKeymap() == EditorCommands::GizmoKeymap::Unity;
    if (ImGui::RadioButton("Blender式 (G / R / S: すぐ操作)###KeymapBlender", !unity) && unity) {
        registry.SetGizmoKeymap(EditorCommands::GizmoKeymap::Blender);
        SaveEditorCommandSettings();
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Unity式 (W / E / R: ツール切替)###KeymapUnity", unity) && !unity) {
        registry.SetGizmoKeymap(EditorCommands::GizmoKeymap::Unity);
        SaveEditorCommandSettings();
    }

    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
    ImGui::InputTextWithHint("##KeybindingFilter", "コマンドを検索", keybindingFilter_.data(), keybindingFilter_.size());
    ImGui::SameLine();
    if (ImGui::Button("すべて既定に戻す###ResetAllKeys")) {
        registry.ResetAllBindings();
        keybindingMessage_.clear();
        SaveKeybindings();
    }
    if (!keybindingMessage_.empty())
        ImGui::TextWrapped("%s", keybindingMessage_.c_str());

    if (!keybindingCapture_.empty()) {
        const ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            keybindingCapture_.clear();
        } else {
            for (const int key : EditorCommands::BindableKeys()) {
                if (!ImGui::IsKeyPressed(static_cast<ImGuiKey>(key), false))
                    continue;
                std::string error;
                const EditorCommands::KeyChord chord{key, io.KeyCtrl, io.KeyShift, io.KeyAlt};
                if (registry.Rebind(keybindingCapture_, {chord}, error)) {
                    keybindingMessage_.clear();
                    SaveKeybindings();
                } else {
                    keybindingMessage_ = error;
                }
                keybindingCapture_.clear();
                break;
            }
        }
    }

    if (ImGui::BeginTable("##KeybindingTable", 4,
                          ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("分類");
        ImGui::TableSetupColumn("コマンド", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("キー");
        ImGui::TableSetupColumn("操作");
        ImGui::TableHeadersRow();
        for (const auto& command : registry.All()) {
            if (keybindingFilter_[0] != '\0' &&
                EditorCommands::MatchScore(keybindingFilter_.data(), command.label) == 0 &&
                EditorCommands::MatchScore(keybindingFilter_.data(), command.id) == 0 &&
                EditorCommands::MatchScore(keybindingFilter_.data(), command.keywords) == 0)
                continue;
            ImGui::PushID(command.id.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", command.category.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(command.label.c_str());
            ImGui::TableNextColumn();
            std::string keys;
            for (const auto& chord : command.keys)
                keys += (keys.empty() ? "" : " / ") + EditorCommands::ChordToText(chord);
            ImGui::TextUnformatted(keybindingCapture_ == command.id ? "キーを押してください（Escで中止）"
                                   : keys.empty()                   ? "なし"
                                                                    : keys.c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("変更"))
                keybindingCapture_ = command.id;
            ImGui::BeginDisabled(!registry.HasOverride(command.id));
            ImGui::SameLine();
            if (ImGui::SmallButton("既定")) {
                registry.ResetBinding(command.id);
                SaveKeybindings();
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::End();
}
#endif
