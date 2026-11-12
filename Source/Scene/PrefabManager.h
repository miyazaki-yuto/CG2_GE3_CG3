#pragma once

#include "GameObject.h"
#include "PrefabOverrideService.h"
#include "PrefabFileChange.h"
#include <vector>
#include <set>
#include <map>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>

class AssetManager;
class Graphics;
class InputManager;
class Scene;
class SceneSerializer;

// GameObject階層を再利用可能な.prefabとして保存・生成・更新する。
class PrefabManager {
  public:
    PrefabManager();
    ~PrefabManager();

    PrefabManager(const PrefabManager &) = delete;
    PrefabManager &operator=(const PrefabManager &) = delete;

    void Initialize(AssetManager *assetManager, Graphics *graphics, InputManager *inputManager,
                    int defaultTextureHandle = -1, std::string defaultTextureGuid = {});
    // 実行中に描画用の部品（モデル・パーティクル）を作る処理が使う。未初期化ならnullptr。
    Graphics *GetGraphics() const { return graphics_; }

    // rootとその全子孫だけを.prefabへ保存し、Prefab GUIDを返す。
    std::string SavePrefab(GameObject &root, const std::string &filePath,
                           std::string &resultMessage);

    // 同じPrefab GUIDから何個でも独立したGameObject階層を生成できる。
    GameObject *Instantiate(Scene &scene, const std::string &prefabGuid, GameObject *parent,
                            std::string &resultMessage);

    // 選択中インスタンスの内容を元Prefabへ書き戻し、全インスタンスへ反映する。
    bool ApplyPrefab(Scene &scene, GameObject &instanceRoot, std::string &resultMessage);

    // 元Prefabの現在内容からインスタンスを作り直す。
    GameObject *RefreshInstance(Scene &scene, GameObject &instanceRoot, std::string &resultMessage);
    size_t RefreshInstances(Scene &scene, const std::string &prefabGuid,
                            std::string &resultMessage);

    // .prefabの更新時刻を監視し、外部編集された場合も自動反映する。
    void Update(Scene &scene);

    enum class EditOperation {
        Apply,
        Revert,
        Pin,
        Unpack
    };
    struct Preview {
        bool valid = false;
        EditOperation operation = EditOperation::Revert;
        uint64_t rootId = 0;
        std::string guid, path, sourceText, sourceRevision, sceneRevision;
        PrefabOverrideService::Json source, merged, newSource;
        std::vector<PrefabOverrideService::Patch> overrides;
        std::vector<PrefabOverrideService::Change> changes;
        std::vector<PrefabFileChange> files;
    };
    bool ReadSource(const std::string &guid, PrefabOverrideService::Json &model, std::string &text,
                    std::string &path, std::string &error);
    bool GetChanges(GameObject &root, std::vector<PrefabOverrideService::Change> &changes,
                    std::string &revision, std::string &error);
    bool PreviewEdit(Scene &scene, GameObject &root, EditOperation operation,
                     const std::vector<std::string> &changeIds, Preview &preview,
                     std::string &error);
    bool PreviewPatch(Scene &scene, GameObject &root, const std::string &json, Preview &preview,
                      std::string &error);
    bool CommitEdit(Scene &scene, const Preview &preview, std::vector<PrefabFileChange> &files,
                    std::string &error);
    bool RevertInstance(Scene &scene, GameObject &root, std::string &error);
    bool PinProperty(GameObject &root, const std::string &propertyPath, std::string &error);
    bool UnpackInstance(Scene &scene, GameObject &root, std::string &error);
    bool SynchronizeScene(Scene &scene, std::string &error);
    bool SaveSource(const std::string &guid, GameObject &draft, const std::string &expectedRevision,
                    std::vector<PrefabFileChange> &files, std::string &error);
    SceneSerializer &Serializer() {
        return *sceneSerializer_;
    }
    // Attach an already committed asset without writing files or replacing live objects.
    void AttachSavedPrefab(GameObject& root,const std::string& guid);
    void NotifyFilesChanged();
    static std::string ExportEditSchema();
    const std::string &GetLastError() const {
        return lastError_;
    }

  private:
    bool CollectTracking(GameObject &root, PrefabOverrideService::Json &baseline,
                         std::vector<PrefabOverrideService::Patch> &patches, std::string &error);
    bool Rebuild(Scene &scene, GameObject &root, const PrefabOverrideService::Json &baseline,
                 std::vector<PrefabOverrideService::Patch> patches, const std::string &revision,
                 std::string &error);
    std::unordered_map<std::string, std::string> contentRevisions_;
    GameObject *InstantiateInternal(Scene &scene, const std::string &prefabGuid, GameObject *parent,
                                    GameObject::Id forcedRootId, std::string &resultMessage);
    bool LoadPrefabHierarchy(const std::string &prefabGuid, Scene &prefabScene,
                             GameObject::Id &sourceRootId, std::string &prefabPath,
                             std::string &resultMessage);
    void ConfigureInstanceRoot(GameObject &instanceRoot, const std::string &prefabGuid);
    std::string ResolvePrefabPath(const std::string &prefabGuid);
    bool GetPrefabWriteTime(const std::string &prefabGuid,
                            std::filesystem::file_time_type &writeTime);

    AssetManager *assetManager_ = nullptr;
    Graphics *graphics_ = nullptr;
    std::unique_ptr<SceneSerializer> sceneSerializer_;
    std::unordered_map<std::string, std::filesystem::file_time_type> prefabWriteTimes_;
    std::chrono::steady_clock::time_point lastUpdateCheck_{};
    std::string lastError_;
};
