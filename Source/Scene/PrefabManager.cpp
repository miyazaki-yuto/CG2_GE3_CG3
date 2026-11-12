#include "PrefabManager.h"
#include "ModelRendererComponent.h"
#include "Material.h"
#include "TeamWorkspace.h"

#include "AssetManager.h"
#include "Graphics.h"
#include "InputManager.h"
#include "PrefabInstanceComponent.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "TransformComponent.h"
#include "VisualScriptComponent.h"
#include "VisualScriptAuthoring.h"
#include "PrefabOverrideService.h"
#include <algorithm>
#include <functional>
#include <map>
#include <set>

#include <fstream>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

std::filesystem::path MakePathFromUtf8(const std::string &text) {
    const auto *first = reinterpret_cast<const char8_t *>(text.data());
    const std::u8string utf8(first, first + text.size());
    return std::filesystem::path(utf8);
}

std::string MakeUtf8FromPath(const std::filesystem::path &path) {
    const std::u8string utf8 = path.generic_u8string();
    return std::string(reinterpret_cast<const char *>(utf8.data()), utf8.size());
}

std::string ReadTextFile(const std::string &filePath) {
    std::ifstream input(MakePathFromUtf8(filePath), std::ios::binary);
    if (!input.is_open()) {
        return {};
    }
    return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
}

bool AcknowledgeCurrentSource(PrefabInstanceComponent& instance,
                              const std::string& revision) {
    if (instance.GetBaselineJson().empty() || instance.GetSourceRevision() != revision)
        return false;
    instance.MarkRuntimeSynchronized();
    return true;
}
using Hierarchy = std::map<std::string, GameObject *>;
Hierarchy ObjectPaths(GameObject &root) {
    Hierarchy result;
    std::function<void(GameObject &, const std::string &)> visit = [&](GameObject &object,
                                                                       const std::string &path) {
        result[path] = &object;
        std::map<std::string, int> counts;
        for (auto *child : object.GetChildren())
            visit(*child,
                  path + "/" + child->GetName() + "#" + std::to_string(counts[child->GetName()]++));
    };
    visit(root, "");
    return result;
}
void PrepareParameters(Scene &scene, const std::string &guid) {
    std::set<std::string> ids;
    for (const auto &object : scene.GetGameObjects()) {
        auto id = object->GetPrefabObjectId();
        if (id.empty())
            id = VisualScriptParameters::LegacyId(guid, std::to_string(object->GetId()));
        if (!ids.insert(id).second)
            throw std::runtime_error("Duplicate prefab source object identity.");
        object->SetPrefabObjectId(id);
        if (auto *script = object->GetComponent<VisualScriptComponent>())
            script->PromotePrefabParameters(guid, id);
        if (auto* renderer = object->GetComponent<ModelRendererComponent>();
            renderer && renderer->GetModel())
            for (uint32_t slot = 0; slot < renderer->GetModel()->GetMaterialCount(); ++slot)
                if (auto m = renderer->GetAuthoredShaderMaterial(slot);
                    m && !m->AssetGuid().empty())
                    m->SetInheritance(m->AuthoredValues(), {});
    }
}
void AssignPrefabIdentities(GameObject &root) {
    std::set<std::string> ids;
    for (const auto &[path, object] : ObjectPaths(root)) {
        (void)path;
        auto id = object->GetPrefabObjectId();
        if (id.empty() || ids.contains(id))
            id = VisualScriptParameters::NewId();
        ids.insert(id);
        object->SetPrefabObjectId(id);
        if (auto *script = object->GetComponent<VisualScriptComponent>())
            script->SetPrefabBindingId(id);
    }
}
} // namespace

PrefabManager::PrefabManager() : sceneSerializer_(std::make_unique<SceneSerializer>()) {}

PrefabManager::~PrefabManager() = default;

void PrefabManager::Initialize(AssetManager *assetManager, Graphics *graphics,
                               InputManager *inputManager, int defaultTextureHandle,
                               std::string defaultTextureGuid) {
    assetManager_ = assetManager;
    graphics_ = graphics;
    sceneSerializer_->Initialize(assetManager, graphics, inputManager, defaultTextureHandle,
                                 std::move(defaultTextureGuid));
    prefabWriteTimes_.clear();
    lastUpdateCheck_ = std::chrono::steady_clock::now();
    lastError_.clear();

    // Prefabの標準保存先を先に用意しておく。
    // これにより、初めて「Save As Prefab」を選んだ場合でも
    // ファイル選択ダイアログをResources/Prefabsから開始できる。
    std::error_code directoryError;
    std::filesystem::create_directories("Resources/Prefabs", directoryError);
}

std::string PrefabManager::SavePrefab(GameObject &root, const std::string &filePath,
                                      std::string &resultMessage) {
    lastError_.clear();
    if (!assetManager_ || !root.GetScene()) {
        resultMessage = "PrefabManager is not initialized.";
        return {};
    }
    auto path = MakePathFromUtf8(filePath);
    if (path.extension().empty())
        path += L".prefab";
    if (path.extension() != L".prefab") {
        resultMessage = "Prefab file extension must be .prefab.";
        return {};
    }
    AssignPrefabIdentities(root);
    PrefabOverrideService::Json model;
    std::vector<std::string> explicitValues;
    if (!PrefabOverrideService::Capture(root, *sceneSerializer_, model, explicitValues,
                                        resultMessage))
        return {};
    std::map<std::string, uint64_t> ids;
    uint64_t next = 1;
    for (const auto &[id, value] : model.object.at("objects").object) {
        (void)value;
        ids[id] = next++;
    }
    std::string json;
    if (!PrefabOverrideService::ToScene(model, ids, json, resultMessage, true))
        return {};
    const auto output = MakeUtf8FromPath(path);
    if (!VisualScriptAuthoring::WriteText(output, TeamWorkspace::SharedDocument(json),
                                          resultMessage))
        return {};
    assetManager_->RefreshAssets();
    const auto guid = assetManager_->ImportPrefab(output, &resultMessage);
    if (guid.empty())
        return {};
    ConfigureInstanceRoot(root, guid);
    for (const auto &[key, object] : ObjectPaths(root)) {
        (void)key;
        if (auto *script = object->GetComponent<VisualScriptComponent>())
            script->PromotePrefabParameters(guid, object->GetPrefabObjectId());
    }
    resultMessage = "Prefab saved: " + output;
    return guid;
}

GameObject *PrefabManager::Instantiate(Scene &scene, const std::string &prefabGuid,
                                       GameObject *parent, std::string &resultMessage) {
    return InstantiateInternal(scene, prefabGuid, parent, 0, resultMessage);
}

GameObject *PrefabManager::InstantiateInternal(Scene &scene, const std::string &prefabGuid,
                                               GameObject *parent, GameObject::Id forcedRootId,
                                               std::string &resultMessage) {
    lastError_.clear();
    Scene prefabScene("Prefab");
    GameObject::Id sourceRootId = 0;
    std::string prefabPath;
    if (!LoadPrefabHierarchy(prefabGuid, prefabScene, sourceRootId, prefabPath, resultMessage)) {
        return nullptr;
    }

    GameObject *instanceRoot =
        scene.AppendHierarchy(std::move(prefabScene), sourceRootId, parent, forcedRootId);
    if (instanceRoot == nullptr) {
        resultMessage = "Prefab hierarchy could not be added to the Scene.";
        lastError_ = resultMessage;
        return nullptr;
    }

    ConfigureInstanceRoot(*instanceRoot, prefabGuid);
    resultMessage = "Prefab instantiated: " + prefabPath;
    return instanceRoot;
}

bool PrefabManager::LoadPrefabHierarchy(const std::string &prefabGuid, Scene &prefabScene,
                                        GameObject::Id &sourceRootId, std::string &prefabPath,
                                        std::string &resultMessage) {
    prefabPath = ResolvePrefabPath(prefabGuid);
    if (prefabPath.empty()) {
        resultMessage = "Prefab GUID could not be resolved: " + prefabGuid;
        lastError_ = resultMessage;
        return false;
    }

    const std::string json = ReadTextFile(prefabPath);
    if (json.empty()) {
        resultMessage = "Prefab file could not be read: " + prefabPath;
        lastError_ = resultMessage;
        return false;
    }

    if (!sceneSerializer_->DeserializeFromString(prefabScene, json, resultMessage, false)) {
        lastError_ = resultMessage;
        return false;
    }

    GameObject *sourceRoot = nullptr;
    for (const std::unique_ptr<GameObject> &gameObject : prefabScene.GetGameObjects()) {
        if (gameObject->GetParent() == nullptr) {
            if (sourceRoot != nullptr) {
                resultMessage = "Prefab must contain exactly one root GameObject.";
                lastError_ = resultMessage;
                return false;
            }
            sourceRoot = gameObject.get();
        }
    }
    if (sourceRoot == nullptr) {
        resultMessage = "Prefab does not contain a root GameObject.";
        lastError_ = resultMessage;
        return false;
    }

    try {
        PrepareParameters(prefabScene, prefabGuid);
    } catch (const std::exception &e) {
        resultMessage = e.what();
        lastError_ = resultMessage;
        return false;
    }
    sourceRootId = sourceRoot->GetId();
    return true;
}

void PrefabManager::ConfigureInstanceRoot(GameObject &instanceRoot, const std::string &prefabGuid) {
    PrefabInstanceComponent *instance = instanceRoot.GetComponent<PrefabInstanceComponent>();
    if (instance == nullptr) {
        instance = instanceRoot.AddComponent<PrefabInstanceComponent>(prefabGuid, true);
    } else {
        instance->SetPrefabGuid(prefabGuid);
    }
    instance->MarkRuntimeSynchronized();

    std::filesystem::file_time_type writeTime{};
    if (GetPrefabWriteTime(prefabGuid, writeTime)) {
        prefabWriteTimes_[prefabGuid] = writeTime;
    }
    PrefabOverrideService::Json model;
    std::string text, path, error;
    if (ReadSource(prefabGuid, model, text, path, error)) {
        instance->SetTracking(VisualScriptJson::Dump(model), "[]",
                              VisualScriptAuthoring::TextRevision(text));
        contentRevisions_[prefabGuid] = VisualScriptAuthoring::TextRevision(text);
    }
}

bool PrefabManager::ApplyPrefab(Scene &scene, GameObject &instanceRoot,
                                std::string &resultMessage) {
    Preview preview;
    std::vector<PrefabFileChange> files;
    return PreviewEdit(scene, instanceRoot, EditOperation::Apply, {}, preview, resultMessage) &&
           CommitEdit(scene, preview, files, resultMessage);
}

GameObject *PrefabManager::RefreshInstance(Scene &scene, GameObject &instanceRoot,
                                           std::string &resultMessage) {
    PrefabOverrideService::Json baseline, latest;
    std::vector<PrefabOverrideService::Patch> patches;
    auto *instance = instanceRoot.GetComponent<PrefabInstanceComponent>();
    if (!instance) {
        resultMessage = "Selected object is not a Prefab root.";
        return nullptr;
    }
    const auto guid = instance->GetPrefabGuid();
    const auto id = instanceRoot.GetId();
    std::string text, path;
    if (!CollectTracking(instanceRoot, baseline, patches, resultMessage) ||
        !ReadSource(guid, latest, text, path, resultMessage) ||
        !Rebuild(scene, instanceRoot, latest, patches, VisualScriptAuthoring::TextRevision(text),
                 resultMessage)) {
        lastError_ = resultMessage;
        return nullptr;
    }
    resultMessage = "Prefab updated; instance overrides preserved.";
    return scene.FindGameObject(id);
}

size_t PrefabManager::RefreshInstances(Scene &scene, const std::string &prefabGuid,
                                       std::string &resultMessage) {
    std::vector<GameObject::Id> instanceIds;
    for (const std::unique_ptr<GameObject> &gameObject : scene.GetGameObjects()) {
        const PrefabInstanceComponent *instance =
            gameObject->GetComponent<PrefabInstanceComponent>();
        if (instance != nullptr && instance->IsAutoUpdateEnabled() &&
            instance->GetPrefabGuid() == prefabGuid) {
            instanceIds.push_back(gameObject->GetId());
        }
    }

    size_t refreshedCount = 0;
    std::string firstError;
    for (const GameObject::Id id : instanceIds) {
        GameObject *current = scene.FindGameObject(id);
        if (current != nullptr && RefreshInstance(scene, *current, resultMessage) != nullptr) {
            ++refreshedCount;
        } else if (firstError.empty())
            firstError = resultMessage;
    }
    if (!firstError.empty()) {
        resultMessage = firstError;
        lastError_ = firstError;
        return refreshedCount;
    }
    resultMessage = "Prefab instances refreshed: " + std::to_string(refreshedCount);
    return refreshedCount;
}

void PrefabManager::Update(Scene &scene) {
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame())
        return;
    const auto now = std::chrono::steady_clock::now();
    if (now - lastUpdateCheck_ < std::chrono::milliseconds(500))
        return;
    lastUpdateCheck_ = now;
    std::map<std::string, bool> sources;
    for (const auto &object : scene.GetGameObjects())
        if (const auto *p = object->GetComponent<PrefabInstanceComponent>();
            p && p->IsAutoUpdateEnabled() && !p->GetPrefabGuid().empty())
            sources[p->GetPrefabGuid()] =
                sources[p->GetPrefabGuid()] || !p->IsRuntimeSynchronized();
    for (const auto &[guid, initial] : sources) {
        PrefabOverrideService::Json model;
        std::string text, path, error;
        if (!ReadSource(guid, model, text, path, error)) {
            lastError_ = error;
            continue;
        }
        const auto revision = VisualScriptAuthoring::TextRevision(text);
        const bool staleInstance = std::any_of(
            scene.GetGameObjects().begin(), scene.GetGameObjects().end(), [&](const auto &object) {
                const auto *instance = object->template GetComponent<PrefabInstanceComponent>();
                return instance && instance->IsAutoUpdateEnabled() &&
                       instance->GetPrefabGuid() == guid && instance->GetSourceRevision() != revision;
            });
        if (!initial && !staleInstance && contentRevisions_.contains(guid) &&
            contentRevisions_[guid] == revision)
            continue;
        bool success = true;
        std::vector<uint64_t> ids;
        for (const auto &object : scene.GetGameObjects())
            if (const auto *p = object->GetComponent<PrefabInstanceComponent>();
                p && p->IsAutoUpdateEnabled() && p->GetPrefabGuid() == guid)
                ids.push_back(object->GetId());
        for (auto id : ids)
            if (auto *root = scene.FindGameObject(id)) {
                auto* instance = root->GetComponent<PrefabInstanceComponent>();
                // The synchronization flag is transient; a restart alone is not a
                // source change. Keep saved overrides/baselines and live objects intact.
                if (AcknowledgeCurrentSource(*instance, revision))
                    continue;
                if (!RefreshInstance(scene, *root, error)) {
                    lastError_ = error;
                    success = false;
                }
            }
        if (success)
            contentRevisions_[guid] = revision;
    }
}

std::string PrefabManager::ResolvePrefabPath(const std::string &prefabGuid) {
    if (assetManager_ == nullptr || prefabGuid.empty()) {
        return {};
    }
    std::string path = assetManager_->GetAssetPath(prefabGuid);
    std::error_code errorCode;
    if (!path.empty() && std::filesystem::is_regular_file(MakePathFromUtf8(path), errorCode)) {
        return path;
    }

    // Prefabと.metaが移動された場合はAssetデータベースを再走査する。
    assetManager_->RefreshAssets();
    path = assetManager_->GetAssetPath(prefabGuid);
    return path;
}

bool PrefabManager::GetPrefabWriteTime(const std::string &prefabGuid,
                                       std::filesystem::file_time_type &writeTime) {
    const std::string path = ResolvePrefabPath(prefabGuid);
    if (path.empty()) {
        return false;
    }
    std::error_code errorCode;
    writeTime = std::filesystem::last_write_time(MakePathFromUtf8(path), errorCode);
    return !errorCode;
}

namespace {
using PS = PrefabOverrideService;
using PJ = PS::Json;
using namespace VisualScriptJson;
PJ PrefabParse(const std::string &text) {
    PJ j;
    std::string error;
    if (!JsonParser(text).Parse(j, error))
        throw std::runtime_error(error);
    return j;
}
std::string PrefabText(const PJ &j, const char *field) {
    const auto *v = j.Find(field);
    if (!v || v->type != PJ::Type::String)
        throw std::runtime_error(std::string("Missing prefab field: ") + field);
    return v->string;
}
std::map<std::string, uint64_t> FileIds(const PJ &model) {
    std::map<std::string, uint64_t> ids;
    uint64_t id = 1;
    const auto root = PrefabText(model, "root");
    ids[root] = id++;
    for (const auto &[key, value] : model.Find("objects")->object) {
        (void)value;
        if (key != root)
            ids[key] = id++;
    }
    return ids;
}
std::string InstanceRevision(GameObject &root, SceneSerializer &serializer,
                             const std::string &fileRevision, std::string &error) {
    PJ model;
    std::vector<std::string> explicitValues;
    if (!PS::Capture(root, serializer, model, explicitValues, error))
        return {};
    auto *instance = root.GetComponent<PrefabInstanceComponent>();
    std::string value =
        Dump(model) + fileRevision +
        (instance ? instance->GetBaselineJson() + instance->GetOverridesJson() : "");
    for (const auto &[path, obj] : ObjectPaths(root)) {
        (void)path;
        for (const auto &component : obj->GetComponents())
            if (const auto *script = dynamic_cast<const VisualScriptComponent *>(component.get()))
                value += script->GraphJson();
    }
    return VisualScriptAuthoring::TextRevision(value);
}
uint64_t PrefabReference(const PJ &value, const std::map<std::string, uint64_t> &ids) {
    const auto *ref = value.Find("$ref");
    if (!ref)
        return 0;
    if (ref->string.starts_with("local:")) {
        const auto found = ids.find(ref->string.substr(6));
        return found == ids.end() ? 0 : found->second;
    }
    if (ref->string.starts_with("external:"))
        return std::stoull(ref->string.substr(9));
    return 0;
}
VisualScriptParameterMap PrefabParameters(const PJ *component,
                                          const std::map<std::string, uint64_t> &ids) {
    VisualScriptParameterMap values;
    if (!component)
        return values;
    const auto *params = component->Find("parameters");
    if (!params)
        return values;
    for (const auto &[id, item] : params->object) {
        VisualScriptValueType type;
        const auto *t = item.Find("type");
        const auto *v = item.Find("value");
        if (!t || !v || !VisualScriptGraph::TryParseValueType(t->string, type))
            continue;
        auto value = *v;
        if (type == VisualScriptValueType::GameObject)
            value = String(std::to_string(PrefabReference(*v, ids)));
        VisualScriptParameterValue parsed;
        std::string error;
        if (!VisualScriptParameters::ReadValue(type, value, parsed, error))
            throw std::runtime_error(error);
        values[id] = parsed;
    }
    return values;
}
} // namespace

bool PrefabManager::ReadSource(const std::string &guid, PJ &model, std::string &text,
                               std::string &path, std::string &error) {
    path = ResolvePrefabPath(guid);
    if (path.empty()) {
        error = "Prefabが見つかりません: " + guid;
        return false;
    }
    return VisualScriptAuthoring::ReadText(path, text, error) &&
           PS::Normalize(text, guid, model, error);
}
bool PrefabManager::CollectTracking(GameObject &root, PJ &baseline, std::vector<PS::Patch> &patches,
                                    std::string &error) {
    try {
        auto *instance = root.GetComponent<PrefabInstanceComponent>();
        if (!instance) {
            error = "Prefabのルートではありません。";
            return false;
        }
        std::string revision = instance->GetSourceRevision();
        if (instance->GetBaselineJson().empty()) {
            std::string text, path;
            if (!ReadSource(instance->GetPrefabGuid(), baseline, text, path, error))
                return false;
            revision = VisualScriptAuthoring::TextRevision(text);
        } else
            baseline = PrefabParse(instance->GetBaselineJson());
        PS::UpgradeMaterials(baseline);
        // Migrate older instances by their original hierarchy paths before assigning new IDs.
        if (root.GetPrefabObjectId().empty()) {
            std::string templateText;
            if (!PS::ToScene(baseline, FileIds(baseline), templateText, error))
                return false;
            Scene source;
            if (!sceneSerializer_->DeserializeFromString(source, templateText, error, false))
                return false;
            GameObject *sourceRoot = nullptr;
            for (const auto &o : source.GetGameObjects())
                if (!o->GetParent()) {
                    sourceRoot = o.get();
                    break;
                }
            if (sourceRoot) {
                auto paths = ObjectPaths(*sourceRoot);
                for (const auto &[path, object] : ObjectPaths(root))
                    if (object->GetPrefabObjectId().empty() && paths.contains(path))
                        object->SetPrefabObjectId(paths[path]->GetPrefabObjectId());
            }
        }
        if (!PS::Deserialize(instance->GetOverridesJson(), patches, error))
            return false;
        for (auto& patch : patches) {
            const auto parts = PS::Parts(patch.path);
            if (parts.size() == 5 && parts[4] == "shaderMaterials" &&
                patch.value.type == PJ::Type::Array) {
                auto values = VisualScriptJson::Object();
                for (const auto& material : patch.value.array)
                    if (const auto* slot = material.Find("materialIndex"))
                        values.object[std::to_string(static_cast<int>(slot->number))] = material;
                patch.value = std::move(values);
            }
        }
        PJ current;
        std::vector<std::string> explicitValues;
        if (!PS::Capture(root, *sceneSerializer_, current, explicitValues, error))
            return false;
        patches = PS::Track(baseline, patches, current, explicitValues);
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
bool PrefabManager::GetChanges(GameObject &root, std::vector<PS::Change> &changes,
                               std::string &revision, std::string &error) {
    PJ baseline, latest;
    std::vector<PS::Patch> patches;
    if (!CollectTracking(root, baseline, patches, error))
        return false;
    std::string text, path;
    if (!ReadSource(root.GetComponent<PrefabInstanceComponent>()->GetPrefabGuid(), latest, text,
                    path, error))
        return false;
    PJ merged;
    if (!PS::Merge(latest, patches, merged, error))
        return false;
    changes = PS::Describe(latest, patches);
    for (auto &change : changes) {
        const auto parts = PS::Parts(change.path);
        if (parts.size() == 6 && parts[4] == "parameters")
            for (const auto &[objectPath, object] : ObjectPaths(root)) {
                (void)objectPath;
                if (object->GetPrefabObjectId() != change.objectId)
                    continue;
                for (const auto &c : object->GetComponents())
                    if (c->GetPrefabComponentId() == change.componentId)
                        if (const auto *script =
                                dynamic_cast<const VisualScriptComponent *>(c.get()))
                            if (const auto *variable =
                                    script->GetGraph().FindVariableById(parts[5]))
                                change.label = object->GetName() + " / " +
                                               (variable->metadata.displayName.empty()
                                                    ? variable->name
                                                    : variable->metadata.displayName);
            }
    }
    revision =
        InstanceRevision(root, *sceneSerializer_, VisualScriptAuthoring::TextRevision(text), error);
    return !revision.empty();
}
bool PrefabManager::Rebuild(Scene &scene, GameObject &root, const PJ &baseline,
                            std::vector<PS::Patch> patches, const std::string &revision,
                            std::string &error) {
    try {
        if (scene.HasPendingDebugFrame() || scene.IsRuntimeUpdateEnabled()) {
            error = "再生・停止中の実行状態を保持している間はPrefabを更新できません。";
            return false;
        }
        const auto rootId = root.GetId();
        const auto *instance = root.GetComponent<PrefabInstanceComponent>();
        if (!instance) {
            error = "Prefab root missing.";
            return false;
        }
        const auto guid = instance->GetPrefabGuid();
        const bool autoUpdate = instance->IsAutoUpdateEnabled();
        PJ merged;
        if (!PS::Merge(baseline, patches, merged, error))
            return false;
        std::map<std::string, uint64_t> ids;
        std::map<std::string, std::string> identities;
        std::map<std::pair<std::string, std::string>, VisualScriptComponent::AuthoringState>
            scripts;
        for (const auto &[path, object] : ObjectPaths(root)) {
            (void)path;
            ids[object->GetPrefabObjectId()] = object->GetId();
            identities[object->GetPrefabObjectId()] = object->GetAuthoringId();
            for (const auto &c : object->GetComponents())
                if (const auto *script = dynamic_cast<VisualScriptComponent *>(c.get()))
                    scripts[{object->GetPrefabObjectId(), c->GetPrefabComponentId()}] =
                        script->CaptureAuthoringState();
        }
        uint64_t next = scene.GetNextObjectId();
        for (const auto &[id, v] : merged.Find("objects")->object) {
            (void)v;
            if (!ids.contains(id))
                ids[id] = next++;
        }
        std::string json;
        if (!PS::ToScene(merged, ids, json, error))
            return false;
        Scene prepared("Prefab update");
        prepared.SetPrefabManager(this);
        prepared.SetAssetManager(assetManager_);
        if (!sceneSerializer_->DeserializeFromString(prepared, json, error, false))
            return false;
        for (const auto& object : prepared.GetGameObjects()) {
            const auto id = identities.find(object->GetPrefabObjectId());
            object->SetAuthoringId(id != identities.end() ? id->second
                                                          : TeamWorkspace::NewIdentity());
        }
        for (const auto &object : prepared.GetGameObjects())
            for (const auto &c : object->GetComponents())
                if (auto *script = dynamic_cast<VisualScriptComponent *>(c.get())) {
                    const auto key =
                        std::pair(object->GetPrefabObjectId(), c->GetPrefabComponentId());
                    const auto *source = PS::Find(
                        baseline, PS::Path({"objects", key.first, "components", key.second}));
                    VisualScriptParameterState state;
                    state.prefabGuid = guid;
                    state.bindingId = key.first;
                    state.prefabDefaults = PrefabParameters(source, ids);
                    if (source)
                        if (const auto *refs = source->Find("objectReferences"))
                            for (const auto &ref : refs->array) {
                                const auto *name = ref.Find("name");
                                const auto *value = ref.Find("id");
                                if (name && value)
                                    if (const auto *variable =
                                            script->GetGraph().FindVariable(name->string))
                                        state.prefabDefaults[VisualScriptParameters::VariableId(
                                            *variable)] =
                                            VisualScriptParameterValue::Object(
                                                PrefabReference(*value, ids));
                            }
                    const auto effective = script->GetParameterState();
                    for (const auto &patch : patches) {
                        const auto parts = PS::Parts(patch.path);
                        if (!patch.unapplied && parts.size() == 6 && parts[0] == "objects" &&
                            parts[1] == key.first && parts[2] == "components" &&
                            parts[3] == key.second && parts[4] == "parameters") {
                            const auto value = effective.overrides.find(parts[5]);
                            if (value != effective.overrides.end())
                                state.overrides[parts[5]] = value->second;
                            else if (const auto *v = script->GetGraph().FindVariableById(parts[5]))
                                state.overrides[parts[5]] =
                                    VisualScriptParameters::DefaultValue(*v);
                        }
                    }
                    const auto old = scripts.find(key);
                    if (old != scripts.end() && old->second.path == script->GetScriptPath()) {
                        auto authoring = script->CaptureAuthoringState();
                        if (!old->second.path.empty() && old->second.graph.ToJson() != old->second.savedGraphJson) {
                            authoring.graph = old->second.graph;
                            authoring.savedGraphJson = old->second.savedGraphJson;
                            authoring.baselineFileText = old->second.baselineFileText;
                            authoring.baselineKnown = old->second.baselineKnown;
                            authoring.baselineExists = old->second.baselineExists;
                        }
                        authoring.breakpoints = old->second.breakpoints;
                        authoring.functionBreakpoints = old->second.functionBreakpoints;
                        authoring.parameters = state;
                        if (!script->RestoreAuthoringState(authoring)) {
                            error = script->GetLastError();
                            return false;
                        }
                    } else if (!script->RestoreParameterState(state, error))
                        return false;
                }
        for (const auto& object : prepared.GetGameObjects())
            for (const auto& c : object->GetComponents())
                if (auto* renderer = dynamic_cast<ModelRendererComponent*>(c.get());
                    renderer && renderer->GetModel()) {
                    const auto* source =
                        PS::Find(baseline, PS::Path({"objects", object->GetPrefabObjectId(),
                                                     "components", c->GetPrefabComponentId()}));
                    for (uint32_t slot = 0; slot < renderer->GetModel()->GetMaterialCount();
                         ++slot) {
                        auto m = renderer->GetAuthoredShaderMaterial(slot);
                        if (!m || m->AssetGuid().empty() || !source)
                            continue;
                        const auto path =
                            PS::Path({"shaderMaterials", std::to_string(slot), "binding"});
                        const auto* binding = PS::Find(*source, path);
                        if (!binding || !binding->Find("assetGuid") ||
                            binding->Find("assetGuid")->string != m->AssetGuid())
                            continue;
                        MaterialValues inherited, local;
                        std::string issue;
                        const auto* values = binding->Find("values");
                        if (values && !MaterialValues::Read(*values, inherited, issue)) {
                            error = issue;
                            return false;
                        }
                        const auto mergedValues = m->AuthoredValues();
                        for (const auto& patch : patches) {
                            const auto parts = PS::Parts(patch.path);
                            if (patch.unapplied || parts.size() < 10 || parts[0] != "objects" ||
                                parts[1] != object->GetPrefabObjectId() ||
                                parts[3] != c->GetPrefabComponentId() ||
                                parts[4] != "shaderMaterials" || parts[5] != std::to_string(slot))
                                continue;
                            const auto& id = parts[9];
                            if (parts[8] == "parameters") {
                                auto p = mergedValues.parameters.find(id);
                                if (p != mergedValues.parameters.end())
                                    local.parameters[id] = p->second;
                            } else if (parts[8] == "textures") {
                                auto p = mergedValues.textures.find(id);
                                if (p != mergedValues.textures.end())
                                    local.textures[id] = p->second;
                            }
                        }
                        m->SetInheritance(inherited, local);
                    }
                }
        auto *newRoot = prepared.FindGameObject(rootId);
        if (!newRoot) {
            error = "Root identity changed.";
            return false;
        }
        auto *tracking = newRoot->AddComponent<PrefabInstanceComponent>(guid, autoUpdate);
        tracking->SetPrefabComponentId(instance->GetPrefabComponentId());
        tracking->SetTracking(Dump(baseline), PS::Serialize(patches), revision);
        tracking->MarkRuntimeSynchronized();
        return scene.ReconcilePrefab(std::move(prepared), rootId, error);
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
bool PrefabManager::PreviewEdit(Scene &scene, GameObject &root, EditOperation operation,
                                const std::vector<std::string> &changeIds, Preview &preview,
                                std::string &error) {
    preview = {};
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame()) {
        error = "再生中はPrefabの編集を適用できません。";
        return false;
    }
    try {
        const auto *instance = root.GetComponent<PrefabInstanceComponent>();
        if (!instance) {
            error = "Prefabのルートを選択してください。";
            return false;
        }
        Preview p;
        p.operation = operation;
        p.rootId = root.GetId();
        p.guid = instance->GetPrefabGuid();
        PJ old;
        std::vector<PS::Patch> patches;
        if (!CollectTracking(root, old, patches, error) ||
            !ReadSource(p.guid, p.source, p.sourceText, p.path, error))
            return false;
        p.sourceRevision = VisualScriptAuthoring::TextRevision(p.sourceText);
        p.sceneRevision = InstanceRevision(root, *sceneSerializer_, p.sourceRevision, error);
        if (p.sceneRevision.empty())
            return false;
        PJ test;
        if (!PS::Merge(p.source, patches, test, error))
            return false;
        p.changes = PS::Describe(p.source, patches);
        std::set<std::string> selected(changeIds.begin(), changeIds.end());
        if (changeIds.empty())
            for (const auto &change : p.changes)
                if (!change.placement)
                    selected.insert(change.id);
        for (const auto &id : selected)
            if (std::none_of(p.changes.begin(), p.changes.end(),
                             [&](const auto &change) { return change.id == id; })) {
                error = "変更点が変わりました。変更一覧を更新してください。";
                return false;
            }
        std::vector<PS::Patch> remaining, chosen;
        for (const auto &patch : patches) {
            if (selected.contains(VisualScriptAuthoring::TextRevision(patch.path)))
                chosen.push_back(patch);
            else
                remaining.push_back(patch);
        }
        p.newSource = p.source;
        if (operation == EditOperation::Apply) {
            if (chosen.empty()) {
                error = "適用する変更がありません。";
                return false;
            }
            for (const auto &patch : chosen)
                if (patch.unapplied || PS::HasExternalReference(patch.value)) {
                    error =
                        "未適用の変更、またはシーン外のオブジェクト参照はPrefabへ適用できません。";
                    return false;
                }
            if (!PS::Merge(p.source, chosen, p.newSource, error))
                return false;
            for (const auto &patch : chosen)
                if (patch.unapplied) {
                    error = patch.reason;
                    return false;
                }
            std::string text;
            if (!PS::ToScene(p.newSource, FileIds(p.newSource), text, error, true))
                return false;
            p.files.push_back({p.path, p.sourceText, text});
        }
        if (operation == EditOperation::Pin)
            remaining = patches;
        p.overrides = std::move(remaining);
        if (!PS::Merge(p.newSource, p.overrides, p.merged, error))
            return false;
        p.valid = true;
        preview = std::move(p);
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
bool PrefabManager::CommitEdit(Scene &scene, const Preview &preview,
                               std::vector<PrefabFileChange> &files, std::string &error) {
    files.clear();
    if (!preview.valid) {
        error = "変更のプレビューがありません。";
        return false;
    }
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame()) {
        error = "再生・ノード停止中はPrefabを編集できません。";
        return false;
    }
    auto *root = scene.FindGameObject(preview.rootId);
    if (!root) {
        error = "Prefabが削除されています。";
        return false;
    }
    PJ latest;
    std::string text, path;
    if (!ReadSource(preview.guid, latest, text, path, error) ||
        VisualScriptAuthoring::TextRevision(text) != preview.sourceRevision ||
        InstanceRevision(*root, *sceneSerializer_, preview.sourceRevision, error) !=
            preview.sceneRevision) {
        error = "プレビュー後にPrefabまたは個体が変更されました。再確認してください。";
        return false;
    }
    if (preview.operation == EditOperation::Unpack)
        return UnpackInstance(scene, *root, error);
    if (!preview.files.empty() && !WritePrefabFiles(preview.files, true, error))
        return false;
    const auto revision = preview.files.empty()
                              ? preview.sourceRevision
                              : VisualScriptAuthoring::TextRevision(preview.files.front().after);
    if (!Rebuild(scene, *root, preview.newSource, preview.overrides, revision, error)) {
        if (!preview.files.empty()) {
            std::string ignored;
            WritePrefabFiles(preview.files, false, ignored);
        }
        return false;
    }
    files = preview.files;
    if (!files.empty()) {
        NotifyFilesChanged();
        std::string ignored;
        RefreshInstances(scene, preview.guid, ignored);
    }
    error.clear();
    return true;
}
bool PrefabManager::RevertInstance(Scene &scene, GameObject &root, std::string &error) {
    Preview p;
    std::vector<PrefabFileChange> files;
    return PreviewEdit(scene, root, EditOperation::Revert, {}, p, error) &&
           CommitEdit(scene, p, files, error);
}
bool PrefabManager::PinProperty(GameObject &root, const std::string &propertyPath,
                                std::string &error) {
    if (root.GetScene()->IsRuntimeUpdateEnabled() || root.GetScene()->HasPendingDebugFrame()) {
        error = "再生・ノード停止中は個別変更を固定できません。";
        return false;
    }
    PJ base, current;
    std::vector<PS::Patch> patches;
    std::vector<std::string> values;
    if (!CollectTracking(root, base, patches, error) ||
        !PS::Capture(root, *sceneSerializer_, current, values, error))
        return false;
    const auto *value = PS::Find(current, propertyPath);
    if (!value) {
        error = "項目が見つかりません。";
        return false;
    }
    PS::Patch patch;
    patch.path = propertyPath;
    patch.value = *value;
    patch.kind = PS::Find(base, propertyPath) ? "set" : "add";
    std::erase_if(patches, [&](const auto &old) { return old.path == propertyPath; });
    patches.push_back(patch);
    auto *instance = root.GetComponent<PrefabInstanceComponent>();
    instance->SetTracking(Dump(base), PS::Serialize(patches), instance->GetSourceRevision());
    return true;
}
bool PrefabManager::UnpackInstance(Scene &scene, GameObject &root, std::string &error) {
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame()) {
        error = "再生中は接続を解除できません。";
        return false;
    }
    auto *instance = root.GetComponent<PrefabInstanceComponent>();
    if (!instance) {
        error = "Prefabではありません。";
        return false;
    }
    for (const auto &[path, object] : ObjectPaths(root)) {
        (void)path;
        object->SetPrefabObjectId("");
        for (const auto &c : object->GetComponents())
            if (auto *script = dynamic_cast<VisualScriptComponent *>(c.get())) {
                auto state = script->GetParameterState();
                auto values = state.prefabDefaults;
                for (const auto &[id, v] : state.overrides)
                    values[id] = v;
                state.overrides = std::move(values);
                state.prefabDefaults.clear();
                state.prefabGuid.clear();
                state.bindingId.clear();
                if (!script->RestoreParameterState(state, error))
                    return false;
            }
    }
    return root.RemoveComponent(instance);
}
bool PrefabManager::SynchronizeScene(Scene &scene, std::string &error) {
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame())
        return true;
    std::vector<uint64_t> roots;
    for (const auto &object : scene.GetGameObjects())
        if (const auto *p = object->GetComponent<PrefabInstanceComponent>();
            p && p->IsAutoUpdateEnabled())
            roots.push_back(object->GetId());
    std::map<std::string, std::string> revisions;
    for (auto id : roots)
        if (auto *root = scene.FindGameObject(id)) {
            auto* instance = root->GetComponent<PrefabInstanceComponent>();
            const auto& guid = instance->GetPrefabGuid();
            if (!revisions.contains(guid)) {
                PrefabOverrideService::Json model;
                std::string text, path;
                if (!ReadSource(guid, model, text, path, error))
                    return false;
                revisions[guid] = VisualScriptAuthoring::TextRevision(text);
            }
            if (!AcknowledgeCurrentSource(*instance, revisions.at(guid)) &&
                !RefreshInstance(scene, *root, error))
                return false;
        }
    return true;
}
void PrefabManager::NotifyFilesChanged() {
    contentRevisions_.clear();
    if (assetManager_)
        assetManager_->RefreshAssets();
}
bool PrefabManager::SaveSource(const std::string &guid, GameObject &draft,
                               const std::string &expectedRevision,
                               std::vector<PrefabFileChange> &files, std::string &error) {
    if (!draft.GetScene() || draft.GetScene()->IsRuntimeUpdateEnabled() ||
        draft.GetScene()->HasPendingDebugFrame()) {
        error = "再生・ノード停止中はPrefabを保存できません。";
        return false;
    }
    size_t roots = 0;
    for (const auto &o : draft.GetScene()->GetGameObjects())
        if (!o->GetParent() && !o->IsPendingDestroy())
            ++roots;
    if (roots != 1 || draft.GetParent()) {
        error = "Prefabにはルートが1つ必要です。追加したオブジェクトをルートの子にしてください。";
        return false;
    }
    PJ base, model;
    std::string before, path;
    if (!ReadSource(guid, base, before, path, error))
        return false;
    if (VisualScriptAuthoring::TextRevision(before) != expectedRevision) {
        error = "Prefabが外部で変更されています。編集内容を保持しています。";
        return false;
    }
    std::vector<std::string> values;
    if (!PS::Capture(draft, *sceneSerializer_, model, values, error))
        return false;
    std::string after;
    if (!PS::ToScene(model, FileIds(model), after, error, true))
        return false;
    files = {{path, before, after}};
    if (!WritePrefabFiles(files, true, error))
        return false;
    NotifyFilesChanged();
    return true;
}
std::string PrefabManager::ExportEditSchema() {
    return R"json({"format":"CG2PrefabEdit","version":1,"required":["operation","baseRevision"],"operations":["apply","revert","unpack"],"fields":{"operation":"apply|revert|unpack","baseRevision":"revision returned by GetChanges","changes":"optional array of stable change IDs; omit for all non-placement changes"},"rules":"PreviewPatch never writes files. CommitEdit validates the live instance and source file again. Placement is included only by explicitly selecting its change ID. External scene references cannot be applied to template files."})json";
}
bool PrefabManager::PreviewPatch(Scene &scene, GameObject &root, const std::string &json,
                                 Preview &preview, std::string &error) {
    try {
        const auto patch = PrefabParse(json);
        if (patch.type != PJ::Type::Object)
            throw std::runtime_error("Prefab edit must be an object.");
        for (const auto &[key, value] : patch.object) {
            (void)value;
            if (key != "operation" && key != "baseRevision" && key != "changes")
                throw std::runtime_error("Unknown prefab edit field: " + key);
        }
        const auto operation = PrefabText(patch, "operation");
        const auto revision = PrefabText(patch, "baseRevision");
        std::vector<std::string> ids;
        if (const auto *changes = patch.Find("changes")) {
            if (changes->type != PJ::Type::Array || changes->array.size() > 32768)
                throw std::runtime_error("Invalid change IDs.");
            for (const auto &value : changes->array) {
                if (value.type != PJ::Type::String || value.string.empty())
                    throw std::runtime_error("Change IDs must be strings.");
                ids.push_back(value.string);
            }
        }
        EditOperation op;
        if (operation == "apply")
            op = EditOperation::Apply;
        else if (operation == "revert")
            op = EditOperation::Revert;
        else if (operation == "unpack")
            op = EditOperation::Unpack;
        else
            throw std::runtime_error("Unknown prefab operation.");
        if (!PreviewEdit(scene, root, op, ids, preview, error))
            return false;
        if (preview.sceneRevision != revision) {
            preview = {};
            error = "個体・元Prefabの版が変わりました。";
            return false;
        }
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}

void PrefabManager::AttachSavedPrefab(GameObject& root,const std::string& guid){ConfigureInstanceRoot(root,guid);}
