#include "Editor.h"
#include "FrameProfiler.h"
#include <Windows.h>
#include "AssetManager.h"
#include "AssetCatalog.h"
#include "CameraComponent.h"
#include "DebugCamera.h"
#include "Graphics.h"
#include "Scene.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <thread>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
namespace {
using W = TeamWorkspace;
using J = W::Json;
double Now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
double Num(const J& v, const char* name, double fallback) {
    const auto* f = v.Find(name);
    return f && f->type == J::Type::Number && std::isfinite(f->number) ? f->number : fallback;
}
J Vec(const Vector3& p) {
    auto v = W::Array();
    for (float n : {p.x, p.y, p.z})
        v.array.push_back(W::Number(n));
    return v;
}
Vector3 ReadVec(const J& v) {
    Vector3 p{};
    if (v.type == J::Type::Array && v.array.size() == 3) {
        p.x = static_cast<float>(v.array[0].number);
        p.y = static_cast<float>(v.array[1].number);
        p.z = static_cast<float>(v.array[2].number);
    }
    return p;
}
J Points(const std::set<int>& points) {
    auto a = W::Array();
    for (int id : points)
        a.array.push_back(W::Number(id));
    return a;
}
void RestorePoints(VisualScriptComponent& script, const J& value) {
    auto state = script.CaptureAuthoringState();
    state.breakpoints.clear();
    state.functionBreakpoints.clear();
    const auto load = [](const J* a, std::set<int>& target) {
        if (a && a->type == J::Type::Array)
            for (const auto& f : a->array)
                if (f.type == J::Type::Number && f.number > 0 && f.number < 2147483647 &&
                    std::floor(f.number) == f.number)
                    target.insert(static_cast<int>(f.number));
    };
    load(value.Find("main"), state.breakpoints);
    if (const auto* functions = value.Find("functions"))
        for (const auto& [id, points] : functions->object)
            load(&points, state.functionBreakpoints[id]);
    script.RestoreAuthoringState(state);
}
// Recovery copies must never replace a file created by another editor after
// the path check. CREATE_NEW makes the no-overwrite condition atomic.
bool WriteRecoveryCopy(const std::string& path, const std::string& text, std::string& error) {
    std::error_code ec;
    const auto destination = W::Path(path);
    std::filesystem::create_directories(destination.parent_path(), ec);
    if (ec) {
        error = ec.message();
        return false;
    }
    const auto file = CreateFileW(destination.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "コピー先を新規作成できません (Win32 " + std::to_string(GetLastError()) + ")";
        return false;
    }
    DWORD written = 0;
    const bool ok =
        WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
        written == text.size() && FlushFileBuffers(file);
    const auto code = GetLastError();
    CloseHandle(file);
    if (!ok) {
        std::filesystem::remove(destination, ec);
        error = "退避コピーの保存に失敗 (Win32 " + std::to_string(code) + ")";
        return false;
    }
    error.clear();
    return true;
}
std::string Key(const std::string& path) {
    return SceneNavigationState::PathKey(path);
}
} // namespace
void Editor::InitializeTeamWorkspace(Scene& scene) {
    if (!assetManager_)
        return;
    teamRoot_ = W::Text(
        std::filesystem::absolute(W::Path(assetManager_->GetAssetRootDirectory())).parent_path());
    std::string error;
    teamLocal_ = W::Object();
    if (!W::LoadLocal(teamRoot_, teamLocal_, error))
        lastMessage_ = "個人設定を読み込めません。共有データは変更していません: " + error;
    teamReady_ = true;
#ifdef USE_IMGUI
    LoadEditorCommandSettings();
#endif
    RestoreTeamSceneWorkspace(scene, documents_.ActiveGuid());
    if (auto* doc = documents_.Find(documents_.ActiveGuid())) {
        selectedGameObjectId_ = doc->selection;
        if (documentViews_.contains(doc->guid))
            visualScriptEditor_ = documentViews_.at(doc->guid);
        if (uiDocumentViews_.contains(doc->guid))
            uiEditorView_.RestoreView(uiDocumentViews_.at(doc->guid), doc->selection);
        if (graphics_ && graphics_->GetEditorCamera() && doc->camera.valid) {
            const auto& c = doc->camera;
            graphics_->GetEditorCamera()->SetState(c.target, c.yaw, c.pitch, c.distance,
                                                   c.orthographic, c.fov, c.nearClip, c.farClip);
        }
    }
}
void Editor::RestoreTeamSceneWorkspace(Scene& scene, const std::string& guid) {
    if (!teamReady_)
        return;
    auto* doc = documents_.Find(guid);
    if (!doc || !teamRestored_.insert(guid).second)
        return;
    const auto* scenes = teamLocal_.Find("scenes");
    const auto* local = scenes ? scenes->Find(guid) : nullptr;
    if (!local)
        return;
    const auto selection = Num(*local, "selection", 0);
    doc->selection =
        selection >= 0 && selection < 9007199254740992.0 ? static_cast<uint64_t>(selection) : 0;
    if (!scene.FindGameObject(doc->selection))
        doc->selection = 0;
    if (const auto* c = local->Find("camera")) {
        auto& view = doc->camera;
        if (const auto* target = c->Find("target"))
            view.target = ReadVec(*target);
        view.yaw = static_cast<float>(Num(*c, "yaw", 0));
        view.pitch = static_cast<float>(Num(*c, "pitch", 0.3));
        view.distance = static_cast<float>((std::clamp)(Num(*c, "distance", 8), 0.01, 1000000.));
        view.fov = static_cast<float>((std::clamp)(Num(*c, "fov", 0.45), 0.01, 3.));
        view.nearClip = static_cast<float>((std::clamp)(Num(*c, "near", 0.1), 0.001, 1000.));
        view.farClip = static_cast<float>(
            (std::max)(Num(*c, "far", 1000), static_cast<double>(view.nearClip) + 1.));
        const auto* ortho = c->Find("orthographic");
        view.orthographic = ortho && ortho->boolean;
        view.valid = true;
    }
    if (const auto* v = local->Find("ui")) {
        auto& view = uiDocumentViews_[guid];
        view.zoom = static_cast<float>((std::clamp)(Num(*v, "zoom", 1), 0.1, 4.));
        view.panX = static_cast<float>(Num(*v, "x", 0));
        view.panY = static_cast<float>(Num(*v, "y", 0));
    }
    if (const auto* v = local->Find("graph")) {
        VisualScriptEditor::WorkspaceView view;
        view.zoom = static_cast<float>((std::clamp)(Num(*v, "zoom", 1), 0.25, 2.));
        view.x = static_cast<float>(Num(*v, "x", 0));
        view.y = static_cast<float>(Num(*v, "y", 0));
        view.mode = static_cast<int>(std::clamp(Num(*v, "mode", 0), 0., 2.));
        documentViews_[guid].SetWorkspaceView(view);
    }
    if (const auto* scripts = local->Find("scripts"))
        for (const auto& object : scene.GetGameObjects())
            for (const auto& c : object->GetComponents())
                if (auto* script = dynamic_cast<VisualScriptComponent*>(c.get())) {
                    const auto id = object->GetAuthoringId() + ":";
                    if (const auto* points = scripts->Find(id))
                        RestorePoints(*script, *points);
                }
}
void Editor::SaveTeamWorkspace(Scene& scene) {
    if (!teamReady_ || isPlaying_ || scene.IsRuntimeUpdateEnabled() ||
        scene.HasPendingDebugFrame() || prefabDocuments_.IsOpen())
        return;
    std::string error;
    if (!CaptureComposition(scene, error)) {
        lastMessage_ = error;
        return;
    }
    auto& scenes = teamLocal_.object["scenes"];
    scenes.type = J::Type::Object;
    for (const auto& [guid, doc] : documents_.Documents())
        if (doc.loaded) {
            auto local = W::Object();
            local.object["selection"] = W::Number(static_cast<double>(doc.selection));
            if (doc.camera.valid) {
                const auto& c = doc.camera;
                auto camera = W::Object();
                camera.object = {
                    {"target", Vec(c.target)},     {"yaw", W::Number(c.yaw)},
                    {"pitch", W::Number(c.pitch)}, {"distance", W::Number(c.distance)},
                    {"fov", W::Number(c.fov)},     {"near", W::Number(c.nearClip)},
                    {"far", W::Number(c.farClip)}, {"orthographic", W::Boolean(c.orthographic)}};
                local.object["camera"] = std::move(camera);
            }
            const auto u = uiDocumentViews_.find(guid);
            if (u != uiDocumentViews_.end()) {
                auto v = W::Object();
                v.object = {{"zoom", W::Number(u->second.zoom)},
                            {"x", W::Number(u->second.panX)},
                            {"y", W::Number(u->second.panY)}};
                local.object["ui"] = std::move(v);
            }
            const auto g = documentViews_.find(guid);
            if (g != documentViews_.end()) {
                const auto view = g->second.GetWorkspaceView();
                auto v = W::Object();
                v.object = {{"zoom", W::Number(view.zoom)},
                            {"x", W::Number(view.x)},
                            {"y", W::Number(view.y)},
                            {"mode", W::Number(view.mode)}};
                local.object["graph"] = std::move(v);
            }
            // Store by persistent object identity, not by its current display name.
            // Parsing a whole scene every two seconds was most of this save's cost; the answer only
            // changes when the scene does.
            auto& cachedIdentities = teamIdentityCache_[guid];
            if (cachedIdentities.first != doc.revision || doc.revision == 0) {
                cachedIdentities.first = doc.revision;
                cachedIdentities.second.clear();
                J serialized;
                std::string ignored;
                if (VisualScriptJson::JsonParser(doc.working).Parse(serialized, ignored))
                    if (const auto* objects = serialized.Find("gameObjects"))
                        for (const auto& o : objects->array) {
                            const auto *id = o.Find("id"), *identity = o.Find("authoringId");
                            if (id && identity)
                                cachedIdentities.second[static_cast<uint64_t>(id->number)] = identity->string;
                        }
            }
            const auto& identities = cachedIdentities.second;
            auto scripts = W::Object();
            for (const auto& [id, state] : doc.scripts) {
                auto points = W::Object(), functions = W::Object();
                points.object["main"] = Points(state.breakpoints);
                for (const auto& [graph, values] : state.functionBreakpoints)
                    functions.object[graph] = Points(values);
                points.object["functions"] = std::move(functions);
                const auto identity = identities.find(id);
                scripts.object[(identity != identities.end() ? identity->second : std::string{}) + ":" + std::string{}] = std::move(points);
            }
            local.object["scripts"] = std::move(scripts);
            scenes.object[guid] = std::move(local);
        }
    if (!W::SaveLocal(teamRoot_, teamLocal_, error))
        lastMessage_ = "個人設定の保存に失敗: " + error;
}
void Editor::PollTeamChanges(Scene& scene) {
    std::string error;
    bool captured = true;
    { CG2_PROFILE("team: capture"); captured = prefabDocuments_.IsOpen() || CaptureComposition(scene, error); }
    if (!captured) {
        lastMessage_ = error;
        return;
    }
    teamChanges_.clear();
    const auto add = [&](TeamChange change) {
        change.revision =
            VisualScriptAuthoring::TextRevision(change.external + "\n" + change.error);
        const auto deferred = teamDeferred_.find(Key(change.path));
        const bool held = deferred != teamDeferred_.end() && deferred->second == change.revision;
        if (change.error.empty() && !change.dirty && !held && teamActionKey_.empty()) {
            teamActionKey_ = Key(change.path);
            teamActionRevision_ = change.revision;
            teamReloadRequested_ = true;
            teamAutomatic_ = true;
        }
        // Diff parsing is done on change polling, never in every ImGui frame.
        change.localDiff = W::Compare(change.baseline, change.local);
        change.externalDiff = W::Compare(change.baseline, change.external);
        teamChanges_.push_back(std::move(change));
    };
    if (!prefabDocuments_.IsOpen())
        for (const auto& [guid, doc] : documents_.Documents())
            if (doc.loaded && documents_.HasExternalChange(guid)) {
                TeamChange c;
                c.kind = TeamChange::Kind::Scene;
                c.guid = guid;
                c.path = doc.path;
                c.baseline = doc.diskText;
                c.local = doc.working;
                c.dirty = documents_.IsDirty(guid);
                if (VisualScriptAuthoring::ReadText(c.path, c.external, c.error))
                    SceneSerializer::ValidateJson(c.external, c.error);
                add(std::move(c));
            }
    if (gameProject_.HasExternalChange()) {
        TeamChange c;
        c.kind = TeamChange::Kind::Project;
        c.path = gameProject_.GetPath();
        c.baseline = gameProject_.DiskText();
        c.local = gameProject_.ToJson();
        c.dirty = gameProject_.IsDirty();
        if (VisualScriptAuthoring::ReadText(c.path, c.external, c.error)) {
            GameProject candidate;
            candidate.LoadJson(c.external, c.error);
        }
        add(std::move(c));
    }
    // Only the file side of each script is needed here. Copying whole states (graphs included) every
    // two seconds was a visible hitch with the big controls templates.
    struct ScriptFile {
        VisualScriptComponent::FileState file;
        std::string local; // The graph as JSON (cached by the graph).
    };
    std::map<std::string, ScriptFile> scripts;
    const auto include = [&](ScriptFile entry) {
        if (entry.file.path.empty())
            return;
        const auto key = Key(entry.file.path);
        auto it = scripts.find(key);
        if (it == scripts.end() || entry.local != entry.file.savedJson)
            scripts[key] = std::move(entry);
    };
    for (const auto& [key, state] : documents_.SharedScripts()) {
        (void)key;
        include({{state.path, state.guid, state.savedGraphJson, state.baselineFileText, state.baselineKnown, state.baselineExists},
                 state.graph.ToJson()});
    }
    for (const auto& object : scene.GetGameObjects())
        for (const auto& c : object->GetComponents())
            if (const auto* s = dynamic_cast<const VisualScriptComponent*>(c.get()))
                include({s->CaptureFileState(), s->GraphJson()});
    for (const auto& [guid, doc] : scriptAssets_.Documents()) {
        (void)guid;
        include({doc.component->CaptureFileState(), doc.component->GraphJson()});
    }
    for (const auto& [key, entry] : scripts) {
        (void)key;
        const auto& state = entry.file;
        if (!state.baselineKnown)
            continue;
        TeamChange c;
        c.kind = TeamChange::Kind::Script;
        c.guid = state.guid;
        c.path = state.path;
        c.baseline = state.baselineText;
        c.local = entry.local;
        c.dirty = c.local != state.savedJson;
        const bool read = VisualScriptAuthoring::ReadText(c.path, c.external, c.error);
        if (read && state.baselineExists && c.external == c.baseline)
            continue;
        VisualScriptGraph graph;
        if (read)
            VisualScriptAuthoring::DeserializeGraph(c.external, graph, c.error);
        add(std::move(c));
    }
    if (auto* doc = prefabDocuments_.Active(); doc && prefabManager_) {
        TeamChange c;
        c.kind = TeamChange::Kind::Prefab;
        c.guid = doc->guid;
        c.path = doc->path;
        c.dirty = prefabDocuments_.LocallyDirty(scene, *prefabManager_);
        prefabDocuments_.Capture(scene, *prefabManager_, error);
        c.local = doc->working;
        c.baseline = doc->savedModel;
        if (VisualScriptAuthoring::ReadText(c.path, c.external, c.error) &&
            VisualScriptAuthoring::TextRevision(c.external) == doc->diskRevision)
            return;
        if (c.error.empty())
            SceneSerializer::ValidateJson(c.external, c.error);
        add(std::move(c));
    }
}
bool Editor::ProcessTeamFrame(Scene& scene) {
#ifdef USE_IMGUI
    if (!teamReady_ || !compositionEnabled_ || isPlaying_ || scene.IsRuntimeUpdateEnabled() ||
        scene.HasPendingDebugFrame() || transformGizmoActive_ || uiEditorView_.Active() ||
        ImGui::IsAnyItemActive())
        return false;
    const auto now = Now();
    if (teamValidateRequested_) {
        teamValidateRequested_ = false;
        teamReport_ = W::ValidateProject(teamRoot_);
        teamShow_ = true;
        lastMessage_ =
            teamReport_.Ok()
                ? "共有データの検証が完了しました。"
                : "共有データに修正が必要な項目があります。チーム開発画面を確認してください。";
    }
    bool changed = false;
    if (teamReloadRequested_ || teamCopyRequested_) {
        const bool reload = std::exchange(teamReloadRequested_, false),
                   copy = std::exchange(teamCopyRequested_, false);
        const auto key = std::exchange(teamActionKey_, {});
        const auto revision = std::exchange(teamActionRevision_, {});
        auto found = std::find_if(teamChanges_.begin(), teamChanges_.end(),
                                  [&](const auto& c) { return Key(c.path) == key; });
        if (found != teamChanges_.end()) {
            auto c = *found;
            std::string external, error;
            const bool automatic = std::exchange(teamAutomatic_, false);
            bool editedSincePoll = false;
            if (automatic) {
                if (c.kind == TeamChange::Kind::Scene) {
                    if (!prefabDocuments_.IsOpen())
                        CaptureComposition(scene, error);
                    editedSincePoll = documents_.IsDirty(c.guid);
                } else if (c.kind == TeamChange::Kind::Project)
                    editedSincePoll = gameProject_.IsDirty();
                else if (c.kind == TeamChange::Kind::Prefab)
                    editedSincePoll =
                        prefabManager_ && prefabDocuments_.LocallyDirty(scene, *prefabManager_);
                else {
                    for (const auto& object : scene.GetGameObjects())
                        for (const auto& component : object->GetComponents())
                            if (const auto* script =
                                    dynamic_cast<VisualScriptComponent*>(component.get());
                                script && Key(script->GetScriptPath()) == key &&
                                script->IsGraphDirty())
                                editedSincePoll = true;
                    for (const auto& [id, doc] : scriptAssets_.Documents()) {
                        (void)id;
                        if (Key(doc.path) == key && doc.component->IsGraphDirty())
                            editedSincePoll = true;
                    }
                    for (const auto& [id, state] : documents_.SharedScripts()) {
                        (void)id;
                        if (Key(state.path) == key && state.graph.ToJson() != state.savedGraphJson)
                            editedSincePoll = true;
                    }
                }
            }
            const bool read = VisualScriptAuthoring::ReadText(c.path, external, error);
            const auto current = VisualScriptAuthoring::TextRevision(external + "\n" + error);
            if (reload && (editedSincePoll || !read || current != revision || !c.error.empty())) {
                lastMessage_ =
                    "外部ファイルが再変更されたか、読み取りに失敗しました。変更一覧を更新します。";
                teamDeferred_[key] = c.revision;
            } else if (copy) {
                const std::string path = teamCopyPath_.data();
                std::error_code ec;
                AssetType type{};
                const auto extension = W::Path(c.path).extension();
                if (!assetManager_->IsAssetPathAllowed(path) ||
                    W::Path(path).extension() != extension ||
                    std::filesystem::exists(W::Path(path), ec) ||
                    std::filesystem::exists(W::Path(path + ".meta"), ec) || ec)
                    lastMessage_ =
                        "Resources内の未使用の保存先を指定してください（元と同じ拡張子）。";
                else if (WriteRecoveryCopy(path, W::SharedDocument(c.local), error)) {
                    if (c.kind == TeamChange::Kind::Project)
                        lastMessage_ = "構成の退避コピーを保存しました: " + path;
                    else if (AssetManager::DetectType(path, type) &&
                             !assetManager_->Import(path, type, &error).empty())
                        lastMessage_ =
                            "編集内容を別名保存しました。外部版は変更していません: " + path;
                    else
                        lastMessage_ = "コピーは保存しましたが登録に失敗しました: " + error;
                } else
                    lastMessage_ = error;
            } else if (reload) {
                if (c.kind == TeamChange::Kind::Scene) {
                    if (!prefabDocuments_.IsOpen() && c.guid == documents_.ActiveGuid()) {
                        pendingCompositionGuid_ = c.guid;
                        pendingDiscardScene_ = true;
                        changed = true;
                    } else if (!prefabDocuments_.IsOpen() &&
                               documents_.ReloadInactive(c.guid, error)) {
                        documentViews_.erase(c.guid);
                        changed = true;
                    }
                } else if (c.kind == TeamChange::Kind::Project) {
                    GameProject staged;
                    if (staged.Load(c.path, error)) {
                        gameProject_ = std::move(staged);
                        changed = true;
                    }
                } else if (c.kind == TeamChange::Kind::Script) {
                    if (documents_.ReloadSharedScript(scene, c.path, error, true) &&
                        scriptAssets_.ReloadExternal(c.path, error)) {
                        visualScriptEditor_ = VisualScriptEditor{};
                        for (const auto& [id, doc] : documents_.Documents())
                            if (doc.scriptKeys.contains(Key(c.path)))
                                documentViews_.erase(id);
                        const bool liveAffected = std::any_of(
                            scene.GetGameObjects().begin(), scene.GetGameObjects().end(),
                            [&](const auto& object) {
                                const auto* script =
                                    object->template GetComponent<VisualScriptComponent>();
                                return script && Key(script->GetScriptPath()) == Key(c.path);
                            });
                        if (liveAffected)
                            history_.Clear();
                        changed = true;
                    }
                } else if (prefabManager_ &&
                           prefabDocuments_.Reload(scene, *prefabManager_, error)) {
                    history_ = prefabDocuments_.Active()->history;
                    selectedGameObjectId_ = prefabDocuments_.Active()->selection;
                    visualScriptEditor_ = VisualScriptEditor{};
                    changed = true;
                }
                if (!error.empty()) {
                    lastMessage_ = error;
                    teamDeferred_[key] = c.revision;
                } else
                    lastMessage_ =
                        "外部の変更を取り込みました。対象の古いUndo履歴をリセットしました。";
            }
        }
        teamPollRequested_ = true;
    }
    if (teamPollRequested_ || now >= teamNextPoll_) {
        teamPollRequested_ = false;
        teamNextPoll_ = now + 2.;
        CG2_PROFILE("team: external changes");
        PollTeamChanges(scene);
    }
    if (now >= teamNextSave_) {
        teamNextSave_ = now + 2.;
        CG2_PROFILE("team: save workspace");
        SaveTeamWorkspace(scene);
    }
    return changed;
#else
    (void)scene;
    return false;
#endif
}
void Editor::RunAutosave(Scene& scene) {
#ifdef USE_IMGUI
    constexpr double kIntervalSeconds = 60.0;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    // Waits while a recovery question is open, so the copies it offers are not overwritten, and
    // while something is being dragged, because the scene is then between two valid states.
    if (now < nextAutosave_ || !autosaveRecovery_.empty() || ImGui::IsAnyItemActive() || uiEditorView_.Active() ||
        transformGizmoActive_) {
        return;
    }
    nextAutosave_ = now + kIntervalSeconds;
    std::string error;
    if (!documents_.Capture(scene, error)) {
        return;
    }
    for (const auto& [guid, document] : documents_.Documents()) {
        if (!document.loaded) {
            continue;
        }
        if (document.working == document.saved) {
            if (autosavedRevisions_.erase(guid) > 0) {
                EditorAutosave::Remove(teamRoot_, guid);
            }
            continue;
        }
        const auto known = autosavedRevisions_.find(guid);
        if (known != autosavedRevisions_.end() && known->second == document.revision) {
            continue;
        }
        if (EditorAutosave::Write(teamRoot_, {guid, document.path, document.working, EditorAutosave::Hash(document.diskText)}, error)) {
            autosavedRevisions_[guid] = document.revision;
        } else {
            lastMessage_ = error;
        }
    }
#else
    (void)scene;
#endif
}
void Editor::FinishAutosave(Scene& scene) {
#ifdef USE_IMGUI
    if (!compositionEnabled_ || prefabDocuments_.IsOpen() || !autosaveRecovery_.empty()) {
        return;
    }
    nextAutosave_ = 0;
    transformGizmoActive_ = false;
    RunAutosave(scene);
    // Saved scenes need no copy, including ones whose copy came from an earlier run.
    for (const auto& entry : EditorAutosave::List(teamRoot_)) {
        if (!documents_.IsDirty(entry.guid)) {
            EditorAutosave::Remove(teamRoot_, entry.guid);
        }
    }
#else
    (void)scene;
#endif
}
bool Editor::ProcessAutosaveRecovery(Scene& scene) {
#ifdef USE_IMGUI
    if (!autosaveRestoreRequested_) {
        return false;
    }
    autosaveRestoreRequested_ = false;
    std::string message = "前回の編集を復元しました。内容を確認して保存してください。";
    bool changed = false;
    for (const auto& entry : autosaveRecovery_) {
        std::string error;
        if (documents_.RestoreAutosave(scene, entry.guid, entry.text, error)) {
            changed = true;
        } else {
            message = entry.path + " を復元できません: " + error;
        }
    }
    // A copy that failed stays on disk for a later look; the restored ones are copied again soon.
    autosaveRecovery_.clear();
    nextAutosave_ = 0;
    autosavePopupOpened_ = false;
    lastMessage_ = message;
    if (changed) {
        if (const auto* document = documents_.Find(documents_.ActiveGuid())) {
            history_ = document->history;
            selectedGameObjectId_ = 0;
            hierarchyAction_ = {};
            thumbnailRequested_ = true;
        }
    }
    return changed;
#else
    (void)scene;
    return false;
#endif
}
void Editor::DrawAutosaveRecovery() {
#ifdef USE_IMGUI
    if (autosaveRecovery_.empty() || isPlaying_) {
        return;
    }
    if (!autosavePopupOpened_) {
        ImGui::OpenPopup("前回の編集###AutosaveRecovery");
        autosavePopupOpened_ = true;
    }
    if (ImGui::BeginPopupModal("前回の編集###AutosaveRecovery", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("保存されていない編集が残っています。");
        ImGui::Separator();
        for (const auto& entry : autosaveRecovery_) {
            ImGui::BulletText("%s", W::PortablePath(entry.path).c_str());
            const auto* document = documents_.Find(entry.guid);
            if (document == nullptr) {
                ImGui::TextDisabled("  このシーンは構成にありません。復元すると失敗します。");
            } else if (document->diskKnown && EditorAutosave::Hash(document->diskText) != entry.savedHash) {
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f),
                                   "  このあとファイルが更新されています（git pullなど）。");
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f),
                                   "  復元すると、保存した時に新しい内容を上書きします。");
            }
        }
        if (ImGui::Button("復元する###RestoreAutosave")) {
            autosaveRestoreRequested_ = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("破棄する###DiscardAutosave")) {
            EditorAutosave::RemoveAll(teamRoot_);
            autosaveRecovery_.clear();
            autosavePopupOpened_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
#endif
}
void Editor::StartLockTask(std::function<TeamLocks::Result()> task) {
    // A detached thread rather than std::async: closing the editor must not wait for a slow server.
    std::packaged_task<TeamLocks::Result()> job(std::move(task));
    lockTask_ = job.get_future();
    std::thread(std::move(job)).detach();
}
namespace {
// The name the lock server knows us by. Personal, so it stays in the folder Git ignores.
std::filesystem::path LockOwnerFile(const std::string& root) {
    return W::Path(W::LocalDirectory(root)) / "TeamLockOwner.txt";
}
} // namespace
void Editor::UpdateTeamLocks() {
    if (!teamReady_ || teamRoot_.empty())
        return;
    if (!teamLockOwnerLoaded_) {
        teamLockOwnerLoaded_ = true;
        std::ifstream file(LockOwnerFile(teamRoot_), std::ios::binary);
        std::string text;
        if (file && std::getline(file, text)) {
            while (!text.empty() && (text.back() == '\r' || text.back() == ' '))
                text.pop_back();
            teamLockOwner_ = text;
        }
    }
    const auto learnOwner = [this](const std::vector<TeamLocks::Lock>& locks) {
        for (const auto& lock : locks) {
            if (!lock.mine || lock.owner.empty() || lock.owner == teamLockOwner_)
                continue;
            teamLockOwner_ = lock.owner;
            std::error_code ec;
            std::filesystem::create_directories(LockOwnerFile(teamRoot_).parent_path(), ec);
            std::ofstream file(LockOwnerFile(teamRoot_), std::ios::binary | std::ios::trunc);
            file << teamLockOwner_ << "\n";
            return;
        }
    };
    if (lockTask_.valid() && lockTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto result = lockTask_.get();
        if (result.kind == TeamLocks::Result::Kind::List) {
            if (result.ok) {
                learnOwner(result.locks);
                teamLocks_ = std::move(result.locks);
                TeamLocks::MarkMine(teamLocks_, teamLockOwner_);
                if (teamLocksFailed_)
                    teamLockMessage_.clear();
                teamLocksKnown_ = true;
                teamLocksFailed_ = false;
            } else {
                // Keep the last list on screen, shown as possibly out of date.
                teamLocksFailed_ = true;
                teamLockMessage_ = result.message;
            }
        } else {
            teamLockMessage_ = result.message;
            if (result.ok)
                learnOwner(result.locks);
            // Also after a failure: "someone else has it" is worth showing straight away.
            teamLocksRequested_ = true;
        }
    }
    const double now = Now();
    if (now >= teamLocksNextPoll_)
        teamLocksRequested_ = true;
    if (!lockTask_.valid() && teamLocksRequested_) {
        teamLocksRequested_ = false;
        teamLocksNextPoll_ = now + 60.0;
        StartLockTask([root = teamRoot_] { return TeamLocks::List(root); });
    }
}
std::string Editor::TeamLockPathFor(const std::string& file) const {
    // Before the team folder is known there is nothing to compare with, and nothing to remember.
    if (file.empty() || teamRoot_.empty())
        return {};
    const auto found = teamLockPaths_.find(file);
    if (found != teamLockPaths_.end())
        return found->second;
    auto path = TeamLocks::RepositoryPath(teamRoot_, file);
    teamLockPaths_[file] = path;
    return path;
}
std::string Editor::TeamLockPath(const std::string& guid) const {
    const auto* document = documents_.Find(guid);
    return document != nullptr ? TeamLockPathFor(document->path) : std::string{};
}
const TeamLocks::Lock* Editor::FindTeamLock(const std::string& guid) const {
    return TeamLocks::Find(teamLocks_, TeamLockPath(guid));
}
const TeamLocks::Lock* Editor::FindTeamLockFor(const std::string& file) const {
    // Most of the time nobody has anything locked: skip the path work for every asset on screen.
    return teamLocks_.empty() ? nullptr : TeamLocks::Find(teamLocks_, TeamLockPathFor(file));
}
void Editor::RequestTeamLockFor(const std::string& file, bool acquire) {
    const auto path = TeamLockPathFor(file);
    if (path.empty()) {
        teamLockMessage_ = "リポジトリの外のファイルは、編集中にできません。";
        return;
    }
    if (lockTask_.valid()) {
        teamLockMessage_ = "確認中です。少し待ってからもう一度押してください。";
        return;
    }
    if (acquire)
        StartLockTask([root = teamRoot_, path] { return TeamLocks::Acquire(root, path); });
    else
        StartLockTask([root = teamRoot_, path] { return TeamLocks::Release(root, path); });
}
void Editor::RequestTeamLock(const std::string& guid, bool acquire) {
    const auto* document = documents_.Find(guid);
    if (document == nullptr) {
        teamLockMessage_ = "シーンが見つかりません。";
        return;
    }
    RequestTeamLockFor(document->path, acquire);
}
void Editor::DrawTeamLocks() {
#ifdef USE_IMGUI
    ImGui::SeparatorText("編集中の表示");
    const auto guid = documents_.ActiveGuid();
    const auto* held = FindTeamLock(guid);
    ImGui::BeginDisabled(lockTask_.valid() || TeamLockPath(guid).empty());
    if (ImGui::Button("このシーンを編集中にする###TeamLock"))
        RequestTeamLock(guid, true);
    ImGui::SameLine();
    if (ImGui::Button("編集を終える###TeamUnlock"))
        RequestTeamLock(guid, false);
    ImGui::SameLine();
    if (ImGui::Button("一覧を更新###TeamLockRefresh"))
        teamLocksRequested_ = true;
    ImGui::EndDisabled();
    if (held != nullptr && !held->mine)
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "%s さんがこのシーンを編集中です。", held->owner.c_str());
    if (lockTask_.valid())
        ImGui::TextDisabled("確認中...");
    else if (!teamLockMessage_.empty())
        ImGui::TextWrapped("%s", teamLockMessage_.c_str());
    for (const auto& lock : teamLocks_)
        ImGui::BulletText("%s (%s%s)", lock.path.c_str(), lock.owner.c_str(), lock.mine ? "、自分" : "");
    ImGui::TextDisabled("ゲーム構成のカードにも表示します。知らせるだけで、保存は止めません。");
    ImGui::TextDisabled("コミットやプッシュは不要です。LFSのロックに対応したサーバー（GitHubなど）が必要です。");
#endif
}
void Editor::DrawTeamWorkspace(Scene& scene) {
#ifdef USE_IMGUI
    (void)scene;
    DrawAutosaveRecovery();
    if (!teamReady_)
        return;
    UpdateTeamLocks();
    if (!teamChanges_.empty()) {
        ImGui::SetNextWindowSize(ImVec2(400, 0), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("外部の変更###Team Notifications", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("変更された共有ファイル: %zu", teamChanges_.size());
            if (ImGui::Button("比較・取り込みを開く###OpenTeamChanges"))
                teamShow_ = true;
        }
        ImGui::End();
    }
    // Small launcher is always available, including when there are no conflicts.
    if (ImGui::Begin("チーム開発###Team Workspace")) {
        DrawTeamShare(scene);
        if (ImGui::Button("外部変更を確認###ScanTeamChanges")) {
            teamPollRequested_ = true;
            teamShow_ = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("共有データを一括検証###ValidateTeamProject")) {
            teamValidateRequested_ = true;
            teamShow_ = true;
        }
        ImGui::TextDisabled("個人設定: .local/Editor/ （Gitの共有対象外）");
        if (teamShow_) {
            ImGui::SeparatorText("外部変更");
            if (teamChanges_.empty())
                ImGui::TextUnformatted("取り込み待ちの変更はありません。");
            for (const auto& change : teamChanges_) {
                const auto key = Key(change.path);
                const auto caption =
                    (change.error.empty() ? (change.dirty ? "競合: " : "更新: ") : "読込エラー: ") +
                    W::PortablePath(change.path);
                if (ImGui::Selectable((caption + "###" + key).c_str(), teamSelected_ == key))
                    teamSelected_ = key;
            }
            auto selected =
                std::find_if(teamChanges_.begin(), teamChanges_.end(),
                             [&](const auto& c) { return Key(c.path) == teamSelected_; });
            if (selected == teamChanges_.end() && !teamChanges_.empty())
                selected = teamChanges_.begin();
            if (selected != teamChanges_.end()) {
                const auto& c = *selected;
                teamSelected_ = Key(c.path);
                ImGui::TextWrapped("%s", c.path.c_str());
                if (!c.error.empty())
                    ImGui::TextWrapped("外部版は読み込めません: %s", c.error.c_str());
                ImGui::BeginDisabled(isPlaying_);
                if (ImGui::Button("自分の編集を別名保存...###TeamSaveCopy")) {
                    teamCopyKey_ = teamSelected_;
                    const auto source = W::Path(c.path);
                    const auto path =
                        W::Text(source.parent_path() / (source.stem().wstring() + L"_LocalCopy" +
                                                        source.extension().wstring()));
                    teamCopyPath_.fill(0);
                    std::copy_n(path.data(), (std::min)(path.size(), teamCopyPath_.size() - 1),
                                teamCopyPath_.data());
                    ImGui::OpenPopup("編集の退避コピー###TeamCopy");
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(!c.error.empty());
                if (ImGui::Button("外部の内容へ読み替え...###TeamReload")) {
                    teamConfirmReload_ = true;
                    ImGui::OpenPopup("外部版を取り込む###TeamReloadConfirm");
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("保留###TeamDefer")) {
                    teamDeferred_[teamSelected_] = c.revision;
                    lastMessage_ = "自動取り込みを保留しました。現在の編集を維持します。";
                }
                ImGui::EndDisabled();
                if (ImGui::BeginPopupModal("外部版を取り込む###TeamReloadConfirm", nullptr,
                                           ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::TextWrapped("%s", c.path.c_str());
                    ImGui::TextWrapped(
                        "このファイルに対応する未保存の編集を外部版へ置き換えます。スクリプトは同じファイルを使うシーンにも反映します。先に別名保存して退避できます。");
                    if (ImGui::Button("取り込む###ConfirmTeamReload")) {
                        teamActionKey_ = teamSelected_;
                        teamActionRevision_ = c.revision;
                        teamReloadRequested_ = true;
                        teamAutomatic_ = false;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("キャンセル###CancelTeamReload"))
                        ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
                if (ImGui::BeginPopupModal("編集の退避コピー###TeamCopy", nullptr,
                                           ImGuiWindowFlags_AlwaysAutoResize)) {
                    ImGui::SetNextItemWidth(540);
                    ImGui::InputText("保存先###TeamCopyPath", teamCopyPath_.data(),
                                     teamCopyPath_.size());
                    if (ImGui::Button("コピーを保存###ConfirmTeamCopy")) {
                        teamActionKey_ = teamCopyKey_;
                        teamActionRevision_ = c.revision;
                        teamCopyRequested_ = true;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("キャンセル###CancelTeamCopy"))
                        ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                }
                if (ImGui::CollapsingHeader("自分の変更（読み込み時 → 編集中）###TeamLocalDiff",
                                            ImGuiTreeNodeFlags_DefaultOpen))
                    for (const auto& d : c.localDiff) {
                        ImGui::TextWrapped("%s\n  %s → %s", d.path.c_str(), d.before.c_str(),
                                           d.after.c_str());
                    }
                if (ImGui::CollapsingHeader("外部の変更（読み込み時 → 外部版）###TeamExternalDiff",
                                            ImGuiTreeNodeFlags_DefaultOpen))
                    for (const auto& d : c.externalDiff) {
                        ImGui::TextWrapped("%s\n  %s → %s", d.path.c_str(), d.before.c_str(),
                                           d.after.c_str());
                    }
            }
            DrawTeamLocks();
            ImGui::SeparatorText("保存済みファイルの検証結果");
            ImGui::Text("検査ファイル: %zu / 指摘: %zu", teamReport_.files,
                        teamReport_.issues.size());
            ImGui::BeginChild("TeamValidation", ImVec2(0, 220), true);
            for (const auto& issue : teamReport_.issues)
                ImGui::TextWrapped("[%s] %s\n%s", issue.severity.c_str(), issue.path.c_str(),
                                   issue.message.c_str());
            ImGui::EndChild();
        }
    }
    ImGui::End();
#else
    (void)scene;
#endif
}

void Editor::SavePersonalWorkspace(Scene& scene) {
    SaveTeamWorkspace(scene);
}
