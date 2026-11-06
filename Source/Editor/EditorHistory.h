#pragma once

#include "PrefabFileChange.h"
#include "AssetFileOperations.h"
#include <optional>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class Scene;
class AssetManager;
class SceneSerializer;

// Scene全体のJSONスナップショットを使ったEditor用Undo/Redo。
// UI状態は所有せず、Sceneと選択IDの復元だけを担当する。
class EditorHistory {
  public:
    void Initialize(SceneSerializer *serializer);

    bool Capture(const Scene &scene, std::string &snapshot, std::string &resultMessage) const;
    bool Commit(const Scene &scene, std::string label, std::string beforeSnapshot,
                uint64_t selectionBefore, uint64_t selectionAfter, std::string &resultMessage);
    bool CommitSnapshots(std::string label, std::string before, std::string after,
                         uint64_t selection);
    bool Undo(Scene &scene, uint64_t &selectedGameObjectId, std::string &resultMessage);
    bool Redo(Scene &scene, uint64_t &selectedGameObjectId, std::string &resultMessage);

    bool CommitFiles(std::string label, std::string before, std::string after, uint64_t selection,
                     std::vector<PrefabFileChange> files);
    bool LastOperationChangedFiles() const {
        return lastFilesChanged_;
    }
    bool CommitAssetFiles(std::string label,std::string before,std::string after,uint64_t selection,AssetFileOperations::Plan plan);
    void SetAssetManager(AssetManager* assets){assets_=assets;}
    const AssetFileOperations::Plan* LastAssetFiles() const {return lastAssetIndex_<entries_.size()&&entries_[lastAssetIndex_].assetFiles?&*entries_[lastAssetIndex_].assetFiles:nullptr;}
    bool LastWasRedo() const {return lastRedo_;}
    void Clear();
    bool CanUndo() const {
        return cursor_ > 0;
    }
    bool CanRedo() const {
        return cursor_ < entries_.size();
    }

  private:
    struct Entry {
        std::string label;
        std::string beforeSnapshot;
        std::string afterSnapshot;
        uint64_t selectionBefore = 0;
        uint64_t selectionAfter = 0;
        std::vector<PrefabFileChange> files;
        std::optional<AssetFileOperations::Plan> assetFiles;
    };

    SceneSerializer *serializer_ = nullptr;
    std::vector<Entry> entries_;
    size_t cursor_ = 0;
    bool lastFilesChanged_ = false;
    AssetManager* assets_=nullptr;
    size_t lastAssetIndex_=static_cast<size_t>(-1);
    bool lastRedo_=false;
};
