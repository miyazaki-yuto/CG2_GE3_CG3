#pragma once
#include "EditorHistory.h"
#include "AssetReferenceMigration.h"
#include "SceneNavigator.h"
#include "VisualScriptComponent.h"
#include <map>
#include <memory>
#include <string>

class AssetManager;
class Graphics;
class InputManager;
class Scene;
class SceneSerializer;
class PrefabManager;

class SceneDocumentManager {
public:
    struct View {
        Vector3 target{};
        float yaw = 0, pitch = 0, distance = 8, fov = 0.45f, nearClip = 0.1f, farClip = 1000;
        bool orthographic = false, valid = false;
    };
    struct Document {
        std::string guid, path, working, saved, diskText, error, displayName;
        std::string lastSerializedSnapshot;
        std::set<std::string> scriptKeys;
        bool dirtyInlineScript = false;
        bool loaded = false, diskKnown = false, diskExists = false;
        uint64_t selection = 0, revision = 0;
        View camera;
        EditorHistory history;
        std::map<uint64_t, VisualScriptComponent::AuthoringState> scripts;
        std::map<uint64_t, std::set<int>> breakpoints;
    };
    void Initialize(SceneSerializer* serializer, AssetManager* assets, Graphics* graphics,
                    InputManager* input);
    const std::string& ActiveGuid() const {
        return active_;
    }
    Document* Find(const std::string& guid);
    const Document* Find(const std::string& guid) const;
    const std::map<std::string, Document>& Documents() const {
        return documents_;
    }
    bool RefreshPrefabDocuments(PrefabManager& manager,const std::string& guid,std::string& error,bool changedOnly=false);
    bool Track(const std::string& guid, std::string& error);
    bool PublishScriptAsset(const VisualScriptComponent::AuthoringState& source,const std::string& previous,std::string& error);
    void RelocateAssets(const std::vector<AssetPathChange>& changes,const AssetFileOperations::Plan& plan,bool redo);

    bool Adopt(Scene& scene, const std::string& guid, std::string& error);
    bool Capture(const Scene& scene, std::string& error);
    bool Activate(Scene& scene, const std::string& guid, std::string& error,
                  bool discardLocal = false);
    // Puts recovered text back as unsaved edits. The active scene is rebuilt from it.
    bool RestoreAutosave(Scene& scene, const std::string& guid, const std::string& text, std::string& error);
    bool IsDirty(const std::string& guid) const;
    bool HasExternalChange(const std::string& guid) const;
    bool ReloadInactive(const std::string& guid, std::string& error);
    const std::map<std::string, VisualScriptComponent::AuthoringState>& SharedScripts() const {
        return sharedScripts_;
    }
    bool ReloadSharedScript(Scene& scene, const std::string& path, std::string& error,
                            bool discard = false);
    std::string Name(const std::string& guid) const;
    bool Save(const std::string& guid, std::string& error, bool overwriteExternal = false);
    bool SaveAll(Scene& active, GameProject& project, std::string& error);
    bool Create(const std::string& path, const std::string& name, std::string& guid,
                std::string& error, const std::string& cloneGuid = {});
    void ImportBreakpoints(const SceneNavigationState& navigation);
    bool Snapshot(const std::string& guid, std::string& text, std::string& error);
    bool Rename(const std::string& guid, const std::string& name, std::string& error);
    bool RestoreScripts(Scene& scene, std::string& error, bool restoreObjectState = true);
    std::shared_ptr<SceneNavigationState> Freeze(const GameProject& project, std::string& error);
    std::shared_ptr<SceneNavigationState> Navigation(const GameProject& project) const;

private:
    bool Read(Document& document, std::string& error, bool discardLocal = false);
    bool CaptureScripts(const Scene& scene, Document& document, std::string& error);
    static void CopyScriptContent(VisualScriptComponent::AuthoringState& target,
                                  const VisualScriptComponent::AuthoringState& source);
    static std::string Canonical(const std::string& text, std::string* displayName = nullptr);
    SceneSerializer* serializer_ = nullptr;
    AssetManager* assets_ = nullptr;
    Graphics* graphics_ = nullptr;
    InputManager* input_ = nullptr;
    std::string active_;
    std::map<std::string, Document> documents_;
    std::map<std::string, VisualScriptComponent::AuthoringState> sharedScripts_;
    std::map<std::string, bool> sharedScriptDirty_;
};
