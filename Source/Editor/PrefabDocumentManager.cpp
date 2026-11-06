#include "PrefabDocumentManager.h"
#include "PrefabManager.h"
#include "AssetManager.h"
#include "AssetCatalog.h"
#include "AssetReferenceMigration.h"
#include "PrefabInstanceComponent.h"
#include "LightComponent.h"
#include "SceneSerializer.h"
#include "Scene.h"
#include "VisualScriptAuthoring.h"
#include <utility>
namespace {
using PS = PrefabOverrideService;
GameObject *Root(Scene &scene) {
    GameObject *root = nullptr;
    for (const auto &o : scene.GetGameObjects())
        if (!o->GetParent() && !o->IsPendingDestroy()) {
            if (root)
                return nullptr;
            root = o.get();
        }
    return root;
}
bool TemplateScene(PrefabManager &manager, const std::string &guid, Scene &staged,
                   std::string &path, std::string &revision, std::string &error) {
    PS::Json model;
    std::string text, json;
    if (!manager.ReadSource(guid, model, text, path, error))
        return false;
    revision = VisualScriptAuthoring::TextRevision(text);
    std::map<std::string, uint64_t> ids;
    uint64_t next = 1;
    for (const auto &[id, value] : model.Find("objects")->object) {
        (void)value;
        ids[id] = next++;
    }
    if (!PS::ToScene(model, ids, json, error) ||
        !manager.Serializer().DeserializeFromString(staged, json, error, false))
        return false;
    staged.SetPrefabManager(&manager);
    staged.SetRuntimeUpdateEnabled(false);
    return true;
}
} // namespace
PrefabDocumentManager::PrefabDocumentManager() = default;
PrefabDocumentManager::~PrefabDocumentManager() = default;
bool PrefabDocumentManager::Open(Scene &scene, PrefabManager &manager, const std::string &guid,
                                 std::string &error) {
    if (IsOpen() || scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame()) {
        error = "現在のPrefab編集または再生を終了してください。";
        return false;
    }
    Scene staged;
    Document doc;
    doc.guid = guid;
    auto found = documents_.find(guid);
    if (found != documents_.end() && found->second.workingModel == found->second.savedModel) {
        PS::Json current;
        std::string text, path;
        if (!manager.ReadSource(guid, current, text, path, error))
            return false;
        if (VisualScriptAuthoring::TextRevision(text) != found->second.diskRevision) {
            documents_.erase(found);
            found = documents_.end();
        }
    }
    if (found != documents_.end()) {
        doc = found->second;
        if (!manager.Serializer().DeserializeFromString(staged, doc.working, error, false))
            return false;
        for (const auto &o : staged.GetGameObjects())
            for (const auto &c : o->GetComponents())
                if (auto *script = dynamic_cast<VisualScriptComponent *>(c.get())) {
                    const auto it = doc.scripts.find({o->GetId(), script->GetPrefabComponentId()});
                    if (it != doc.scripts.end() && !script->RestoreAuthoringState(it->second)) {
                        error = script->GetLastError();
                        return false;
                    }
                }
    } else {
        if (!TemplateScene(manager, guid, staged, doc.path, doc.diskRevision, error))
            return false;
        doc.history.Initialize(&manager.Serializer());
        if (auto *root = Root(staged))
            doc.selection = root->GetId();
        PS::Json base;
        std::string text, path;
        if (!manager.ReadSource(guid, base, text, path, error))
            return false;
        doc.savedModel = VisualScriptJson::Dump(base);
        doc.workingModel = doc.savedModel;
    }
    if (!manager.Serializer().SerializeToString(scene, originalSnapshot_, error))
        return false;
    original_ = std::make_unique<Scene>();
    original_->SetPrefabManager(&manager);
    scene.SuspendRuntimeCallbacks();
    original_->ReplaceWith(std::move(scene));
    scene.ReplaceWith(std::move(staged));
    for (const auto &o : scene.GetGameObjects())
        for (const auto &c : o->GetComponents())
            if (auto *light = dynamic_cast<LightComponent *>(c.get()))
                light->ApplyLight();
    scene.SetPrefabManager(&manager);
    scene.SetRuntimeUpdateEnabled(false);
    active_ = guid;
    documents_[guid] = std::move(doc);
    error.clear();
    return true;
}
bool PrefabDocumentManager::Capture(Scene &scene, PrefabManager &manager, std::string &error) {
    auto *doc = Active();
    if (!doc) {
        error = "Prefabは開かれていません。";
        return false;
    }
    std::string text;
    if (!manager.Serializer().SerializeToString(scene, text, error))
        return false;
    doc->working = std::move(text);
    doc->scripts.clear();
    if (auto *root = Root(scene)) {
        PS::Json model;
        std::vector<std::string> values;
        if (!PS::Capture(*root, manager.Serializer(), model, values, error))
            return false;
        doc->workingModel = VisualScriptJson::Dump(model);
    } else
        doc->workingModel = "invalid hierarchy";
    for (const auto &o : scene.GetGameObjects())
        for (const auto &c : o->GetComponents())
            if (const auto *script = dynamic_cast<const VisualScriptComponent *>(c.get()))
                doc->scripts[{o->GetId(), script->GetPrefabComponentId()}] =
                    script->CaptureAuthoringState();
    return true;
}
bool PrefabDocumentManager::Close(Scene &scene, PrefabManager &manager, std::string &error) {
    if (!IsOpen() || !original_ || !Capture(scene, manager, error))
        return false;
    scene.ReplaceWith(std::move(*original_));
    original_.reset();
    scene.SetPrefabManager(&manager);
    scene.ResumeRuntimeCallbacks();
    std::string ignored;
    manager.Serializer().ApplySettingsFromJson(originalSnapshot_, ignored);
    active_.clear();
    originalSnapshot_.clear();
    if (!manager.SynchronizeScene(scene, error))
        return false;
    error.clear();
    return true;
}
bool PrefabDocumentManager::Save(Scene &scene, PrefabManager &manager,
                                 std::vector<PrefabFileChange> &files, std::string &error) {
    auto *doc = Active();
    auto *root = Root(scene);
    if (!doc || !root) {
        error = "Prefabにはルートが1つ必要です。";
        return false;
    }
    if (!manager.SaveSource(doc->guid, *root, doc->diskRevision, files, error))
        return false;
    AcceptDiskRevision(manager);
    return Capture(scene, manager, error);
}
bool PrefabDocumentManager::Reload(Scene &scene, PrefabManager &manager, std::string &error) {
    auto *doc = Active();
    if (!doc)
        return false;
    Scene staged;
    std::string path, revision;
    if (!TemplateScene(manager, doc->guid, staged, path, revision, error))
        return false;
    scene.ReplaceWith(std::move(staged));
    scene.SetPrefabManager(&manager);
    doc->path = path;
    doc->diskRevision = revision;
    AcceptDiskRevision(manager);
    doc->history.Clear();
    doc->scripts.clear();
    if (auto *root = Root(scene))
        doc->selection = root->GetId();
    return Capture(scene, manager, error);
}
bool PrefabDocumentManager::Dirty(Scene &scene, PrefabManager &manager) const {
    auto it = documents_.find(active_);
    auto *root = Root(scene);
    if (it == documents_.end() || !root)
        return true;
    PS::Json model, base;
    std::vector<std::string> values;
    std::string text, path, error;
    if (!PS::Capture(*root, manager.Serializer(), model, values, error) ||
        !manager.ReadSource(active_, base, text, path, error))
        return true;
    return PS::Revision(model) != PS::Revision(base);
}
void PrefabDocumentManager::AcceptDiskRevision(PrefabManager &manager) {
    if (auto *doc = Active()) {
        PS::Json model;
        std::string text, path, error;
        if (manager.ReadSource(doc->guid, model, text, path, error)) {
            doc->diskRevision = VisualScriptAuthoring::TextRevision(text);
            doc->savedModel = VisualScriptJson::Dump(model);
        }
    }
}

bool PrefabDocumentManager::RestoreScripts(Scene &scene, std::string &error) {
    const auto *doc = Active();
    if (!doc)
        return true;
    for (const auto &o : scene.GetGameObjects())
        for (const auto &c : o->GetComponents())
            if (auto *script = dynamic_cast<VisualScriptComponent *>(c.get())) {
                const auto it = doc->scripts.find({o->GetId(), script->GetPrefabComponentId()});
                if (it == doc->scripts.end() || it->second.path != script->GetScriptPath())
                    continue;
                auto state = it->second;
                state.parameters = script->GetParameterState();
                state.objectReferences = script->GetObjectReferences();
                if (!script->RestoreAuthoringState(state)) {
                    error = script->GetLastError();
                    return false;
                }
            }
    return true;
}

void PrefabDocumentManager::RelocateAssets(AssetManager& assets,const std::vector<AssetPathChange>& changes,const AssetFileOperations::Plan* plan,bool redo){
 if(original_)for(const auto& object:original_->GetGameObjects()){
  for(const auto& c:object->GetComponents())if(auto* script=dynamic_cast<VisualScriptComponent*>(c.get()))for(const auto& change:changes)if(script->GetScriptGuid()==change.guid||AssetPaths::Key(script->GetScriptPath())==AssetPaths::Key(change.from))script->RelocateScript(change.guid,change.to);
  if(auto* prefab=object->GetComponent<PrefabInstanceComponent>())prefab->SetTracking(AssetReferenceMigration::Rewrite(prefab->GetBaselineJson(),changes),AssetReferenceMigration::Rewrite(prefab->GetOverridesJson(),changes),prefab->GetSourceRevision());
 }
 for(auto& [guid,doc]:documents_){const auto path=assets.GetAssetPath(guid);if(!path.empty())doc.path=path;
  doc.working=AssetReferenceMigration::Rewrite(doc.working,changes);doc.workingModel=AssetReferenceMigration::Rewrite(doc.workingModel,changes);
  const auto migratedSaved=AssetReferenceMigration::Rewrite(doc.savedModel,changes);
  if(migratedSaved!=doc.savedModel&&plan){
   for(const auto& file:plan->files)if((file.replace||!file.beforeData.empty())&&AssetPaths::Key(redo?file.destination:file.source)==AssetPaths::Key(doc.path)){
    const auto& expected=redo?file.beforeData:file.inlineData;
    if(VisualScriptAuthoring::TextRevision(expected)==doc.diskRevision){std::string text,error;PrefabOverrideService::Json model;if(VisualScriptAuthoring::ReadText(doc.path,text,error)&&PrefabOverrideService::Normalize(text,guid,model,error)){doc.diskRevision=VisualScriptAuthoring::TextRevision(text);doc.savedModel=VisualScriptJson::Dump(model);}}
   }
  }

  for(auto& [id,state]:doc.scripts){(void)id;for(const auto& change:changes)if((!state.guid.empty()&&state.guid==change.guid)||AssetPaths::Key(state.path)==AssetPaths::Key(change.from)){state.path=change.to;state.guid=change.guid;break;}}
 }
}

bool PrefabDocumentManager::LocallyDirty(Scene& scene, PrefabManager& manager) const {
    const auto it = documents_.find(active_);
    auto* root = Root(scene);
    if (it == documents_.end() || !root)
        return true;
    PS::Json model;
    std::vector<std::string> values;
    std::string error;
    if (!PS::Capture(*root, manager.Serializer(), model, values, error))
        return true;
    return VisualScriptJson::Dump(model) != it->second.savedModel;
}
