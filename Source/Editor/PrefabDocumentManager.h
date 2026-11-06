#pragma once
#include "EditorHistory.h"
#include "VisualScriptComponent.h"
#include <map>
#include <memory>
#include <string>
#include <vector>
class AssetManager;
struct AssetPathChange;
class Scene;
class PrefabManager;
class GameObject;
// Isolated, non-running authoring scene. Returning keeps the original scene objects alive.
class PrefabDocumentManager {
  public:
    struct Document {
        std::string guid, path, working, diskRevision, savedModel, workingModel;
        std::map<std::pair<uint64_t, std::string>, VisualScriptComponent::AuthoringState> scripts;
        EditorHistory history;
        uint64_t selection = 0;
    };
    PrefabDocumentManager();
    ~PrefabDocumentManager();
    bool Open(Scene &scene, PrefabManager &manager, const std::string &guid, std::string &error);
    bool Close(Scene &scene, PrefabManager &manager, std::string &error);
    bool Capture(Scene &scene, PrefabManager &manager, std::string &error);
    bool Save(Scene &scene, PrefabManager &manager, std::vector<PrefabFileChange> &files,
              std::string &error);
    bool RestoreScripts(Scene &scene, std::string &error);
    bool Reload(Scene &scene, PrefabManager &manager, std::string &error);
    bool Dirty(Scene &scene, PrefabManager &manager) const;
    bool LocallyDirty(Scene& scene, PrefabManager& manager) const;
    void AcceptDiskRevision(PrefabManager &manager);
    void RelocateAssets(AssetManager& assets,const std::vector<AssetPathChange>& changes,const AssetFileOperations::Plan* plan=nullptr,bool redo=true);
    bool IsOpen() const {
        return !active_.empty();
    }
    Document *Active() {
        auto it = documents_.find(active_);
        return it == documents_.end() ? nullptr : &it->second;
    }

  private:
    std::string active_, originalSnapshot_;
    std::unique_ptr<Scene> original_;
    std::map<std::string, Document> documents_;
};
