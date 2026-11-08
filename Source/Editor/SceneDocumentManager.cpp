#include "SceneDocumentManager.h"
#include "TeamWorkspace.h"
#include "PrefabManager.h"
#include "PrefabInstanceComponent.h"
#include "AssetManager.h"
#include "AssetCatalog.h"
#include "CameraComponent.h"
#include "Graphics.h"
#include "LightComponent.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "VisualScriptAuthoring.h"
#include <filesystem>
#include <set>

namespace {
std::filesystem::path Path(const std::string& text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}
bool Dirty(const VisualScriptComponent::AuthoringState& state) {
    return state.graph.ToJson() != state.savedGraphJson;
}
} // namespace
void SceneDocumentManager::Initialize(SceneSerializer* serializer, AssetManager* assets,
                                      Graphics* graphics, InputManager* input) {
    serializer_ = serializer;
    assets_ = assets;
    graphics_ = graphics;
    input_ = input;
}
SceneDocumentManager::Document* SceneDocumentManager::Find(const std::string& guid) {
    auto found = documents_.find(guid);
    return found == documents_.end() ? nullptr : &found->second;
}
const SceneDocumentManager::Document* SceneDocumentManager::Find(const std::string& guid) const {
    auto found = documents_.find(guid);
    return found == documents_.end() ? nullptr : &found->second;
}
std::string SceneDocumentManager::Canonical(const std::string& text, std::string* displayName) {
    VisualScriptJson::JsonValue value;
    std::string error;
    if (!VisualScriptJson::JsonParser(TeamWorkspace::SharedDocument(text)).Parse(value, error)) {
        return text;
    }
    if (displayName != nullptr) {
        const auto* name = value.Find("name");
        if (name != nullptr && name->type == VisualScriptJson::JsonValue::Type::String) {
            *displayName = name->string;
        }
    }
    return VisualScriptJson::Dump(value);
}
bool SceneDocumentManager::Track(const std::string& guid, std::string& error) {
    if (assets_ == nullptr || serializer_ == nullptr) {
        error = "シーン管理が初期化されていません。";
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(Path(assets_->GetAssetPath(guid)), ec)) {
        assets_->RefreshAssets();
    }
    const auto* asset = assets_->FindAsset(guid);
    const auto path = assets_->GetAssetPath(guid);
    if (asset == nullptr || asset->type != AssetType::Scene || path.empty()) {
        // Keep cached edits recoverable even if the source file was removed.
        if (const auto* cached = Find(guid);
            cached != nullptr && cached->loaded && !cached->path.empty()) {
            error.clear();
            return true;
        }
        error = "シーンGUIDを解決できません: " + guid;
        return false;
    }
    auto [it, inserted] = documents_.try_emplace(guid);
    auto& document = it->second;
    if (inserted) {
        document.guid = guid;
        document.history.Initialize(serializer_);
    }
    document.path = path;
    if (document.displayName.empty()) {
        std::string text, ignored;
        VisualScriptJson::JsonValue root;
        if (VisualScriptAuthoring::ReadText(path, text, ignored) &&
            VisualScriptJson::JsonParser(text).Parse(root, ignored)) {
            const auto* name = root.Find("name");
            if (name != nullptr) {
                document.displayName = name->string;
            }
        }
    }
    return true;
}
bool SceneDocumentManager::Read(Document& document, std::string& error, bool discardLocal) {
    if (document.loaded && !discardLocal) {
        if (document.working != document.saved || !HasExternalChange(document.guid)) {
            return true;
        }
    }
    std::string text;
    if (!VisualScriptAuthoring::ReadText(document.path, text, error) ||
        !SceneSerializer::ValidateJson(text, error)) {
        document.error = error;
        return false;
    }
    document.working = document.saved = Canonical(text, &document.displayName);
    document.lastSerializedSnapshot.clear();
    document.diskText = text;
    document.diskKnown = document.diskExists = document.loaded = true;
    document.error.clear();
    ++document.revision;
    document.history.Clear();
    // Keep personal selection; the editor validates it against the reloaded objects.
    // Camera/selection are personal workspace state, retained across external reload.

    document.scripts.clear();
    document.scriptKeys.clear();
    document.dirtyInlineScript = false;
    // Personal breakpoint IDs remain local and are checked against the new graph.
    return true;
}
bool SceneDocumentManager::Adopt(Scene& scene, const std::string& guid, std::string& error) {
    if (!Track(guid, error)) {
        return false;
    }
    auto& document = *Find(guid);
    std::string snapshot;
    if (!serializer_->SerializeToString(scene, snapshot, error)) {
        return false;
    }
    document.working = document.saved = Canonical(snapshot);
    document.lastSerializedSnapshot = std::move(snapshot);
    document.displayName = scene.GetName();
    document.loaded = true;
    document.diskExists = std::filesystem::exists(Path(document.path));
    document.diskKnown = !document.diskExists ||
                         VisualScriptAuthoring::ReadText(document.path, document.diskText, error);
    if (!document.diskKnown || !CaptureScripts(scene, document, error)) {
        return false;
    }
    active_ = guid;
    ++document.revision;
    error.clear();
    return true;
}
void SceneDocumentManager::CopyScriptContent(VisualScriptComponent::AuthoringState& target,
                                             const VisualScriptComponent::AuthoringState& source) {
    target.graph = source.graph;
    target.path = source.path;
    target.guid = source.guid;
    target.savedGraphJson = source.savedGraphJson;
    target.baselineFileText = source.baselineFileText;
    target.baselineKnown = source.baselineKnown;
    target.baselineExists = source.baselineExists;
    target.lastError = source.lastError;
}
bool SceneDocumentManager::CaptureScripts(const Scene& scene, Document& document,
                                          std::string& error) {
    auto shared = sharedScripts_;
    auto sharedDirty = sharedScriptDirty_;
    bool dirtyInline = false;
    std::set<std::string> scriptKeys;
    std::map<uint64_t, VisualScriptComponent::AuthoringState> local;
    std::map<std::string, VisualScriptComponent::AuthoringState> chosen;
    for (const auto& object : scene.GetGameObjects()) {
        if (object->IsPendingDestroy()) {
            continue;
        }
        auto* script = object->GetComponent<VisualScriptComponent>();
        if (script == nullptr) {
            continue;
        }
        auto state = script->CaptureAuthoringState();
        local[object->GetId()] = state;
        if (state.path.empty()) {
            // Embedded graphs are part of working/saved scene JSON, so no separate file-dirty flag.
            continue;
        }
        const auto key = SceneNavigationState::PathKey(state.path);
        scriptKeys.insert(key);
        const auto found = chosen.find(key);
        if (found != chosen.end() && Dirty(found->second) && Dirty(state) &&
            found->second.graph.ToJson() != state.graph.ToJson()) {
            error = "同じVisual "
                    "Scriptの未保存内容が異なります。保存・統一してから切り替えてください: " +
                    state.path;
            return false;
        }
        if (found == chosen.end() || Dirty(state)) {
            chosen[key] = std::move(state);
        }
    }
    for (auto& [key, state] : chosen) {
        const auto old = shared.find(key);
        if (old == shared.end() || Dirty(state) || !Dirty(old->second) ||
            state.baselineFileText != old->second.baselineFileText ||
            state.graph.ToJson() == old->second.graph.ToJson()) {
            sharedDirty[key] = Dirty(state);
            shared[key] = std::move(state);
        }
    }
    sharedScripts_ = std::move(shared);
    sharedScriptDirty_ = std::move(sharedDirty);
    document.scriptKeys = std::move(scriptKeys);
    document.dirtyInlineScript = dirtyInline;
    document.scripts = std::move(local);
    document.breakpoints.clear();
    for (const auto& [id, state] : document.scripts) {
        document.breakpoints[id] = state.breakpoints;
    }
    return true;
}
bool SceneDocumentManager::Capture(const Scene& scene, std::string& error) {
    auto* document = Find(active_);
    if (document == nullptr) {
        error = "編集中のシーンが登録されていません。";
        return false;
    }
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame()) {
        error = "実行中のシーンを編集用データへ保存できません。";
        return false;
    }
    std::string snapshot;
    if (!serializer_->SerializeToString(scene, snapshot, error) ||
        !CaptureScripts(scene, *document, error)) {
        return false;
    }
    // Serialization is deterministic. Unchanged scenes do not need another JSON parse.
    if (snapshot != document->lastSerializedSnapshot) {
        auto normalized = Canonical(snapshot);
        if (normalized != document->working) {
            document->working = std::move(normalized);
            ++document->revision;
        }
        document->lastSerializedSnapshot = std::move(snapshot);
    }
    document->displayName = scene.GetName();
    document->loaded = true;
    error.clear();
    return true;
}
bool SceneDocumentManager::RestoreScripts(Scene& scene, std::string& error,
                                          bool restoreObjectState) {
    auto* document = Find(active_);
    if (document != nullptr) {
        document->displayName = scene.GetName();
    }
    for (const auto& object : scene.GetGameObjects()) {
        auto* script = object->GetComponent<VisualScriptComponent>();
        if (script == nullptr) {
            continue;
        }
        auto state = script->CaptureAuthoringState();
        if (document != nullptr) {
            const auto local = document->scripts.find(object->GetId());
            if (local != document->scripts.end() && local->second.path == state.path) {
                if (restoreObjectState) {
                    state = local->second;
                } else {
                    state.breakpoints = local->second.breakpoints;
                }
            }
        }
        if (!state.path.empty()) {
            auto shared = sharedScripts_.find(SceneNavigationState::PathKey(state.path));
            if (shared != sharedScripts_.end()) {
                if (!Dirty(shared->second)) {
                    VisualScriptComponent latest(nullptr, state.path);
                    if (!latest.LoadGraph()) {
                        error = latest.GetLastError();
                        return false;
                    }
                    CopyScriptContent(shared->second, latest.CaptureAuthoringState());
                }
                CopyScriptContent(state, shared->second);
            }
        }
        if (document != nullptr) {
            const auto points = document->breakpoints.find(object->GetId());
            if (points != document->breakpoints.end()) {
                state.breakpoints = points->second;
            }
        }
        if (!script->RestoreAuthoringState(state)) {
            error = script->GetLastError();
            return false;
        }
    }
    return true;
}
bool SceneDocumentManager::Activate(Scene& scene, const std::string& guid, std::string& error,
                                    bool discardLocal) {
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame()) {
        error = "再生を停止してからシーンを切り替えてください。";
        return false;
    }
    if (!active_.empty() && !Capture(scene, error)) {
        return false;
    }
    if (!Track(guid, error)) {
        return false;
    }
    auto& document = *Find(guid);
    Document candidate = document;
    if (!Read(candidate, error, discardLocal)) {
        return false;
    }
    for (auto& [path, state] : sharedScripts_) {
        (void)path;
        if (!Dirty(state) && !state.path.empty()) {
            VisualScriptComponent latest(nullptr, state.path);
            if (!latest.LoadGraph()) {
                error = latest.GetLastError();
                return false;
            }
            CopyScriptContent(state, latest.CaptureAuthoringState());
        }
    }
    const bool clean = candidate.working == candidate.saved;
    if (!SceneSerializer::ValidateJson(candidate.working, error)) {
        return false;
    }
    if (graphics_ != nullptr) {
        graphics_->FlushGpu();
    }
    scene.SuspendRuntimeCallbacks();
    Scene next;
    std::string warning;
    if (!serializer_->DeserializeFromString(next, candidate.working, warning)) {
        scene.ResumeRuntimeCallbacks();
        error = warning;
        document.error = error;
        if (const auto* previous = Find(active_)) {
            std::string ignored;
            serializer_->ApplySettingsFromJson(previous->working, ignored);
        }
        return false;
    }
    // Bind cached script data before touching the old scene or active-document ID.
    for (const auto& object : next.GetGameObjects()) {
        auto* script = object->GetComponent<VisualScriptComponent>();
        if (script == nullptr) {
            continue;
        }
        auto state = script->CaptureAuthoringState();
        const auto local = candidate.scripts.find(object->GetId());
        if (local != candidate.scripts.end()) {
            state = local->second;
        }
        const auto shared = sharedScripts_.find(SceneNavigationState::PathKey(state.path));
        if (!state.path.empty() && shared != sharedScripts_.end()) {
            CopyScriptContent(state, shared->second);
        }
        const auto points = candidate.breakpoints.find(object->GetId());
        if (points != candidate.breakpoints.end()) {
            state.breakpoints = points->second;
        }
        if (!script->RestoreAuthoringState(state)) {
            error = script->GetLastError();
            next.Clear();
            scene.ResumeRuntimeCallbacks();
            std::string ignored;
            serializer_->ApplySettingsFromJson(Find(active_)->working, ignored);
            return false;
        }
    }
    std::string beforePrefabRebase;if(!serializer_->SerializeToString(next,beforePrefabRebase,error))return false;
    if(auto* manager=scene.GetPrefabManager()){
        next.SetPrefabManager(manager);
        if(!manager->SynchronizeScene(next,error)){next.Clear();scene.ResumeRuntimeCallbacks();std::string ignored;serializer_->ApplySettingsFromJson(Find(active_)->working,ignored);return false;}
    }
    std::string normalized;
    if (!serializer_->SerializeToString(next, normalized, error)) {
        next.Clear();
        scene.ResumeRuntimeCallbacks();
        std::string ignored;
        serializer_->ApplySettingsFromJson(Find(active_)->working, ignored);
        return false;
    }
    const bool prefabRebased=beforePrefabRebase!=normalized;
    candidate.working = Canonical(normalized);
    candidate.lastSerializedSnapshot = std::move(normalized);
    candidate.displayName = next.GetName();
    if (clean && !prefabRebased) {
        candidate.saved = candidate.working;
    }
    candidate.loaded = true;
    candidate.error.clear();
    ++candidate.revision;
    if (!CaptureScripts(next, candidate, error)) {
        next.Clear();
        scene.ResumeRuntimeCallbacks();
        std::string ignored;
        serializer_->ApplySettingsFromJson(Find(active_)->working, ignored);
        return false;
    }
    scene.ReplaceWith(std::move(next));
    document = std::move(candidate);
    active_ = guid;
    error.clear();
    return true;
}
bool SceneDocumentManager::RestoreAutosave(Scene& scene, const std::string& guid, const std::string& text,
                                           std::string& error) {
    if (!SceneSerializer::ValidateJson(text, error) || !Track(guid, error)) {
        return false;
    }
    auto& document = *Find(guid);
    if (!Read(document, error)) {
        return false;
    }
    const auto previous = document.working;
    document.working = Canonical(text, &document.displayName);
    document.lastSerializedSnapshot.clear();
    ++document.revision;
    if (guid != active_) {
        return true;
    }
    // Activate saves the current scene first, which would overwrite what was just restored.
    active_.clear();
    if (!Activate(scene, guid, error)) {
        active_ = guid;
        document.working = previous;
        return false;
    }
    return true;
}
bool SceneDocumentManager::IsDirty(const std::string& guid) const {
    const auto* document = Find(guid);
    if (document == nullptr || !document->loaded) {
        return false;
    }
    if (document->working != document->saved) {
        return true;
    }
    if (document->dirtyInlineScript) {
        return true;
    }
    for (const auto& key : document->scriptKeys) {
        const auto dirty = sharedScriptDirty_.find(key);
        if (dirty != sharedScriptDirty_.end() && dirty->second) {
            return true;
        }
    }
    return false;
}
bool SceneDocumentManager::HasExternalChange(const std::string& guid) const {
    const auto* document = Find(guid);
    if (document == nullptr || !document->diskKnown) {
        return false;
    }
    std::error_code ec;
    const bool exists = std::filesystem::exists(Path(document->path), ec);
    if (ec || exists != document->diskExists) {
        return true;
    }
    if (!exists) {
        return false;
    }
    std::string text, error;
    return !VisualScriptAuthoring::ReadText(document->path, text, error) ||
           text != document->diskText;
}
std::string SceneDocumentManager::Name(const std::string& guid) const {
    const auto* document = Find(guid);
    if (document == nullptr) {
        return guid;
    }
    if (!document->displayName.empty()) {
        return document->displayName;
    }
    const auto name = Path(document->path).stem().u8string();
    return std::string(reinterpret_cast<const char*>(name.data()), name.size());
}
bool SceneDocumentManager::Save(const std::string& guid, std::string& error,
                                bool overwriteExternal) {
    if (!Track(guid, error)) {
        return false;
    }
    auto& document = *Find(guid);
    if (!document.loaded && !Read(document, error)) {
        return false;
    }
    if (!overwriteExternal && HasExternalChange(guid)) {
        error = "シーンが外部で変更されています。外部版の読み直し、または明示的な上書きを選んでくだ"
                "さい。";
        return false;
    }
    if (!SceneSerializer::ValidateJson(document.working, error) ||
        !VisualScriptAuthoring::WriteText(document.path, document.working + "\n", error)) {
        return false;
    }
    document.saved = document.working;
    for(auto& [id,state]:document.scripts){(void)id;if(state.path.empty())state.savedGraphJson=state.graph.ToJson();}
    document.dirtyInlineScript=false;
    document.diskText = document.working + "\n";
    document.diskKnown = document.diskExists = true;
    document.error.clear();
    assets_->RefreshAssets();
    return true;
}
bool SceneDocumentManager::SaveAll(Scene& active, GameProject& project, std::string& error) {
    if (!Capture(active, error)) {
        return false;
    }
    std::string failures;
    for (auto& [key, state] : sharedScripts_) {
        (void)key;
        if (!Dirty(state)) {
            continue;
        }
        VisualScriptComponent detached(nullptr, state.path);
        if (!detached.RestoreAuthoringState(state) || !detached.SaveGraph()) {
            failures += state.path + ": " + detached.GetLastError() + "\n";
        } else {
            CopyScriptContent(state, detached.CaptureAuthoringState());
            sharedScriptDirty_[key] = false;
        }
    }
    for (auto& [guid, document] : documents_) {
        if (document.loaded && document.working != document.saved) {
            std::string problem;
            if (!Save(guid, problem)) {
                failures += document.path + ": " + problem + "\n";
            }
        }
    }
    std::string problem;
    if (project.IsDirty() && !project.Save(problem)) {
        failures += problem + "\n";
    }
    if (!RestoreScripts(active, problem)) {
        failures += problem + "\n";
    }
    error = failures;
    return failures.empty();
}
bool SceneDocumentManager::Create(const std::string& path, const std::string& name,
                                  std::string& guid, std::string& error,
                                  const std::string& cloneGuid) {
    if (name.empty() || name.size() > 256 || Path(path).extension() != ".json" ||
        assets_ == nullptr || !assets_->IsAssetPathAllowed(path)) {
        error = "Resources内のJSON保存先とシーン名を指定してください。";
        return false;
    }
    std::error_code ec;
    if (std::filesystem::exists(Path(path), ec) ||
        std::filesystem::exists(Path(path + ".meta"), ec) || ec) {
        error = "新規・複製の保存先には未使用のファイル名を指定してください。";
        return false;
    }
    std::string snapshot;
    if (!cloneGuid.empty()) {
        if (!Track(cloneGuid, error)) {
            return false;
        }
        auto& source = *Find(cloneGuid);
        if (!Read(source, error)) {
            return false;
        }
        snapshot = source.working;
    } else {
        Scene basic(name);
        basic.CreateGameObject("Main Camera")
            .AddComponent<CameraComponent>(nullptr, input_, nullptr);
        auto& sun = basic.CreateGameObject("Sun");
        sun.GetTransform().SetRotation({0.785398f, 0, 0});
        sun.AddComponent<LightComponent>(nullptr, LightComponent::LightType::Directional)
            ->SetLightEnabled(true);
        if (!serializer_->SerializeToString(basic, snapshot, error)) {
            return false;
        }
    }
    VisualScriptJson::JsonValue root;
    if (!VisualScriptJson::JsonParser(snapshot).Parse(root, error)) {
        return false;
    }
    root.object["name"] = VisualScriptJson::String(name);
    snapshot = VisualScriptJson::Dump(root, true) + "\n";
    if (!SceneSerializer::ValidateJson(snapshot, error) ||
        !VisualScriptAuthoring::WriteText(path, snapshot, error)) {
        return false;
    }
    guid = assets_->ImportScene(path, &error);
    if (guid.empty() || !Track(guid, error)) {
        return false;
    }
    return Read(*Find(guid), error);
}
bool SceneDocumentManager::Rename(const std::string& guid, const std::string& name,
                                  std::string& error) {
    if (name.empty() || name.size() > 256 || !Track(guid, error)) {
        if (error.empty()) {
            error = "シーン名を指定してください。";
        }
        return false;
    }
    auto& document = *Find(guid);
    if (!Read(document, error)) {
        return false;
    }
    VisualScriptJson::JsonValue root;
    if (!VisualScriptJson::JsonParser(document.working).Parse(root, error)) {
        return false;
    }
    const auto before = document.working;
    root.object["name"] = VisualScriptJson::String(name);
    document.working = VisualScriptJson::Dump(root);
    document.displayName = name;
    document.lastSerializedSnapshot.clear();
    document.history.CommitSnapshots("シーン名を変更", before, document.working,
                                     document.selection);
    ++document.revision;
    return true;
}
std::shared_ptr<SceneNavigationState> SceneDocumentManager::Navigation(
    const GameProject& project) const {
    auto navigation = std::make_shared<SceneNavigationState>();
    navigation->project = project.GetState();
    navigation->currentGuid = active_;
    for (const auto& guid : project.GetState().sceneOrder) {
        const auto* document = Find(guid);
        const auto path = document != nullptr  ? document->path
                          : assets_ != nullptr ? assets_->GetAssetPath(guid)
                                               : std::string{};
        if (!path.empty()) {
            navigation->paths[guid] = path;
            navigation->names[guid] = Name(guid);
        }
    }
    for (const auto& [guid, document] : documents_) {
        navigation->breakpoints[guid] = document.breakpoints;
    }
    return navigation;
}
std::shared_ptr<SceneNavigationState> SceneDocumentManager::Freeze(const GameProject& project,
                                                                   std::string& error) {
    if (assets_ == nullptr || !project.ValidateAssets(*assets_, error)) {
        return {};
    }
    for (const auto& guid : project.GetState().sceneOrder) {
        if (!Track(guid, error) || !Read(*Find(guid), error)) {
            return {};
        }
    }
    auto navigation = Navigation(project);
    for (const auto& guid : project.GetState().sceneOrder) {
        const auto& document = *Find(guid);
        if (!SceneSerializer::ValidateJson(document.working, error)) {
            return {};
        }
        navigation->snapshots[guid] = document.working;
        for (const auto& [id, state] : document.scripts) {
            navigation->breakpoints[guid][id] = state.breakpoints;
        }
    }
    for (const auto& guid : project.GetState().sceneOrder) {
        const auto& document = *Find(guid);
        VisualScriptJson::JsonValue root;
        if (!VisualScriptJson::JsonParser(document.working).Parse(root, error)) {
            return {};
        }
        const auto* objects = root.Find("gameObjects");
        if (objects != nullptr) {
            for (const auto& object : objects->array) {
                const auto* components = object.Find("components");
                if (components == nullptr) {
                    continue;
                }
                for (const auto& component : components->array) {
                    const auto* type = component.Find("type");
                    const auto* path = component.Find("scriptPath");
                    if (type == nullptr || type->string != "VisualScript" || path == nullptr ||
                        path->string.empty()) {
                        continue;
                    }
                    const auto key = SceneNavigationState::PathKey(path->string);
                    const auto cached = sharedScripts_.find(key);
                    if (cached != sharedScripts_.end() && Dirty(cached->second)) {
                        navigation->scripts[key] = cached->second.graph.ToJson();
                    } else {
                        VisualScriptComponent file(nullptr, path->string);
                        if (!file.LoadGraph()) {
                            error = path->string + ": " + file.GetLastError();
                            return {};
                        }
                        navigation->scripts[key] = file.GraphJson();
                    }
                }
            }
        }
        for (const auto& [id, state] : document.scripts) {
            if (state.path.empty()) {
                navigation->objectScripts[guid][id] = state.graph.ToJson();
            }
        }
    }
    error.clear();
    return navigation;
}
bool SceneDocumentManager::Snapshot(const std::string& guid, std::string& text,
                                    std::string& error) {
    if (!Track(guid, error) || !Read(*Find(guid), error)) {
        return false;
    }
    text = Find(guid)->working;
    return true;
}

void SceneDocumentManager::ImportBreakpoints(const SceneNavigationState& navigation) {
    for (const auto& [guid, points] : navigation.breakpoints) {
        if (auto* document = Find(guid)) {
            document->breakpoints = points;
            for (auto& [id, state] : document->scripts) {
                const auto found = points.find(id);
                if (found != points.end()) {
                    state.breakpoints = found->second;
                }
            }
        }
    }
}

bool SceneDocumentManager::RefreshPrefabDocuments(PrefabManager& manager,const std::string& guid,std::string& error,bool changedOnly) {
    std::map<std::string,std::string> revisions;
    for(auto& [id,document]:documents_) {
        if(!document.loaded||id==active_||document.working.empty())continue;
        if(changedOnly){
            VisualScriptJson::JsonValue json;if(!VisualScriptJson::JsonParser(document.working).Parse(json,error))return false;bool changed=false;
            const auto* objects=json.Find("gameObjects");if(!objects)continue;
            for(const auto& object:objects->array)if(const auto* components=object.Find("components"))for(const auto& c:components->array){
                const auto* type=c.Find("type");if(!type||type->string!="PrefabInstance")continue;
                if(const auto* enabled=c.Find("autoUpdate");enabled&&!enabled->boolean)continue;
                const auto* source=c.Find("prefabGuid");if(!source)continue;
                if(!revisions.contains(source->string)){PrefabOverrideService::Json model;std::string text,path;if(!manager.ReadSource(source->string,model,text,path,error))return false;revisions[source->string]=VisualScriptAuthoring::TextRevision(text);}
                const auto* revision=c.Find("sourceRevision");if(!revision||revision->string!=revisions[source->string])changed=true;
            }
            if(!changed)continue;
        }
        Scene temporary;temporary.SetPrefabManager(&manager);temporary.SetAssetManager(assets_);
        if(!serializer_->DeserializeFromString(temporary,document.working,error,false))return false;
        bool has=false;for(const auto& object:temporary.GetGameObjects())if(const auto* instance=object->GetComponent<PrefabInstanceComponent>();instance&&(guid.empty()||instance->GetPrefabGuid()==guid)){has=true;break;}
        if(!has)continue;
        for(const auto& [objectId,state]:document.scripts)if(auto* object=temporary.FindGameObject(objectId))if(auto* script=object->GetComponent<VisualScriptComponent>())if(!script->RestoreAuthoringState(state)){error=script->GetLastError();return false;}
        if(guid.empty()){if(!manager.SynchronizeScene(temporary,error))return false;}else manager.RefreshInstances(temporary,guid,error);
        std::string snapshot;if(!serializer_->SerializeToString(temporary,snapshot,error))return false;
        auto copy=document;copy.working=Canonical(snapshot);copy.lastSerializedSnapshot=snapshot;
        if(!CaptureScripts(temporary,copy,error))return false;
        ++copy.revision;document=std::move(copy);
    }
    error.clear();return true;
}

bool SceneDocumentManager::PublishScriptAsset(const VisualScriptComponent::AuthoringState& source,const std::string& previous,std::string& error){
 const auto key=SceneNavigationState::PathKey(source.path);const auto found=sharedScripts_.find(key);
 if(found!=sharedScripts_.end()&&Dirty(found->second)&&found->second.graph.ToJson()!=previous&&found->second.graph.ToJson()!=source.graph.ToJson()){error="別シーンに異なる未保存グラフがあります: "+source.path;return false;}
 sharedScripts_[key]=source;sharedScriptDirty_[key]=Dirty(source);
 for(auto& [guid,document]:documents_){(void)guid;for(auto& [object,state]:document.scripts){(void)object;if((!state.guid.empty()&&state.guid==source.guid)||SceneNavigationState::PathKey(state.path)==key){CopyScriptContent(state,source);document.scriptKeys.insert(key);}}}
 error.clear();return true;
}
void SceneDocumentManager::RelocateAssets(const std::vector<AssetPathChange>& changes,const AssetFileOperations::Plan& plan,bool redo){
 const auto relocate=[&](VisualScriptComponent::AuthoringState& state){
  for(const auto& change:changes)if((!state.guid.empty()&&state.guid==change.guid)||AssetPaths::Key(state.path)==AssetPaths::Key(change.from)){state.path=change.to;state.guid=change.guid;break;}
  if(assets_&&!state.guid.empty()){const auto path=assets_->GetAssetPath(state.guid);if(!path.empty())state.path=path;}
 };
 std::map<std::string,VisualScriptComponent::AuthoringState> shared;std::map<std::string,bool> dirty;
 for(auto& [key,state]:sharedScripts_){(void)key;relocate(state);const auto newKey=SceneNavigationState::PathKey(state.path);dirty[newKey]=Dirty(state);shared[newKey]=state;}sharedScripts_=std::move(shared);sharedScriptDirty_=std::move(dirty);
 for(auto& [guid,document]:documents_){
  if(assets_){const auto path=assets_->GetAssetPath(guid);if(!path.empty())document.path=path;}
  document.working=Canonical(AssetReferenceMigration::Rewrite(document.working,changes));
  document.saved=Canonical(AssetReferenceMigration::Rewrite(document.saved,changes));document.lastSerializedSnapshot.clear();
  document.scriptKeys.clear();for(auto& [object,state]:document.scripts){(void)object;relocate(state);if(!state.path.empty())document.scriptKeys.insert(SceneNavigationState::PathKey(state.path));}
  bool touched=false;for(const auto& file:plan.files){const auto path=redo?file.destination:file.source;if(!path.empty()&&AssetPaths::Key(path)==AssetPaths::Key(document.path)){touched=true;break;}}
  if(touched){std::string text,error;if(VisualScriptAuthoring::ReadText(document.path,text,error)){document.diskText=text;document.diskKnown=true;document.diskExists=true;}}
 }
}

bool SceneDocumentManager::ReloadInactive(const std::string& guid, std::string& error) {
    auto* doc = Find(guid);
    if (!doc || guid == active_) {
        error = "Cannot reload active scene with inactive API.";
        return false;
    }
    auto candidate = *doc;
    if (!Read(candidate, error, true))
        return false;
    *doc = std::move(candidate);
    return true;
}
bool SceneDocumentManager::ReloadSharedScript(Scene& scene, const std::string& path,
                                              std::string& error, bool discard) {
    const auto key = SceneNavigationState::PathKey(path);
    auto found = sharedScripts_.find(key);
    if (found != sharedScripts_.end() && Dirty(found->second) && !discard) {
        error = "Script has unsaved edits.";
        return false;
    }
    VisualScriptComponent latest(nullptr, path);
    latest.SetAssetManager(assets_);
    if (!latest.LoadGraph()) {
        error = latest.GetLastError();
        return false;
    }
    auto source = latest.CaptureAuthoringState();
    std::vector<std::pair<VisualScriptComponent*, VisualScriptComponent::AuthoringState>> before;
    for (const auto& object : scene.GetGameObjects())
        for (const auto& c : object->GetComponents())
            if (auto* script = dynamic_cast<VisualScriptComponent*>(c.get());
                script && SceneNavigationState::PathKey(script->GetScriptPath()) == key) {
                if (script->IsGraphDirty() && !discard) {
                    error = "Script has unsaved edits.";
                    return false;
                }
                before.push_back({script, script->CaptureAuthoringState()});
            }
    for (auto& [script, state] : before) {
        auto next = state;
        CopyScriptContent(next, source);
        if (!script->RestoreAuthoringState(next)) {
            error = script->GetLastError();
            for (auto& [oldScript, oldState] : before)
                oldScript->RestoreAuthoringState(oldState);
            return false;
        }
    }
    sharedScripts_[key] = source;
    sharedScriptDirty_[key] = false;
    for (auto& [guid, doc] : documents_) {
        (void)guid;
        bool changed = false;
        for (auto& [id, state] : doc.scripts) {
            (void)id;
            if (SceneNavigationState::PathKey(state.path) == key) {
                CopyScriptContent(state, source);
                changed = true;
            }
        }
        if (changed)
            doc.history.Clear();
    }
    error.clear();
    return true;
}
