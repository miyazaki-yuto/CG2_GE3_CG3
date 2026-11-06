#include "EditorHistory.h"

#include "Scene.h"
#include "SceneSerializer.h"

#include <cstddef>
#include <utility>

void EditorHistory::Initialize(SceneSerializer *serializer) {
    serializer_ = serializer;
    Clear();
}

bool EditorHistory::Capture(const Scene &scene, std::string &snapshot,
                            std::string &resultMessage) const {
    if (serializer_ == nullptr) {
        resultMessage = "履歴用のシリアライザーを利用できません。";
        return false;
    }
    if (!serializer_->SerializeToString(scene, snapshot, resultMessage)) {
        resultMessage = "履歴の取得に失敗しました: " + resultMessage;
        return false;
    }
    return true;
}

bool EditorHistory::Commit(const Scene &scene, std::string label, std::string beforeSnapshot,
                           uint64_t selectionBefore, uint64_t selectionAfter,
                           std::string &resultMessage) {
    if (beforeSnapshot.empty()) {
        return false;
    }
    std::string afterSnapshot;
    if (!Capture(scene, afterSnapshot, resultMessage) || beforeSnapshot == afterSnapshot) {
        return false;
    }
    CommitSnapshots(std::move(label), std::move(beforeSnapshot), std::move(afterSnapshot),
                    selectionBefore);
    entries_.back().selectionAfter = selectionAfter;
    resultMessage.clear();
    return true;
}

bool EditorHistory::Undo(Scene &scene, uint64_t &selectedGameObjectId, std::string &resultMessage) {
    if (!CanUndo()) {
        resultMessage = "元に戻せる操作がありません。";
        return false;
    }
    const Entry &entry = entries_[cursor_ - 1];
    if (!ValidatePrefabFiles(entry.files, false, resultMessage))
        return false;
    if (!WritePrefabFiles(entry.files, false, resultMessage))
        return false;
    if(entry.assetFiles&&(!assets_||!AssetFileOperations::Undo(*entry.assetFiles,*assets_,resultMessage)))return false;
    std::string serializerMessage;
    if (serializer_ == nullptr ||
        !serializer_->DeserializeFromString(scene, entry.beforeSnapshot, serializerMessage)) {
        std::string ignored;
        WritePrefabFiles(entry.files, true, ignored);
        if(entry.assetFiles&&assets_){std::string assetRollbackError;AssetFileOperations::Redo(*entry.assetFiles,*assets_,assetRollbackError);}
        resultMessage = "元に戻す操作に失敗しました: " + serializerMessage;
        return false;
    }
    lastAssetIndex_=cursor_-1;lastRedo_=false;lastFilesChanged_ = !entry.files.empty()||entry.assetFiles.has_value();
    --cursor_;
    selectedGameObjectId =
        scene.FindGameObject(entry.selectionBefore) != nullptr ? entry.selectionBefore : 0;
    resultMessage = "元に戻しました: " + entry.label;
    return true;
}

bool EditorHistory::Redo(Scene &scene, uint64_t &selectedGameObjectId, std::string &resultMessage) {
    if (!CanRedo()) {
        resultMessage = "やり直せる操作がありません。";
        return false;
    }
    const Entry &entry = entries_[cursor_];
    if (!ValidatePrefabFiles(entry.files, true, resultMessage) ||
        !WritePrefabFiles(entry.files, true, resultMessage))
        return false;
    if(entry.assetFiles&&(!assets_||!AssetFileOperations::Redo(*entry.assetFiles,*assets_,resultMessage)))return false;
    std::string serializerMessage;
    if (serializer_ == nullptr ||
        !serializer_->DeserializeFromString(scene, entry.afterSnapshot, serializerMessage)) {
        std::string ignored;
        WritePrefabFiles(entry.files, false, ignored);
        if(entry.assetFiles&&assets_){std::string assetRollbackError;AssetFileOperations::Undo(*entry.assetFiles,*assets_,assetRollbackError);}
        resultMessage = "やり直しに失敗しました: " + serializerMessage;
        return false;
    }
    lastAssetIndex_=cursor_;lastRedo_=true;lastFilesChanged_ = !entry.files.empty()||entry.assetFiles.has_value();
    ++cursor_;
    selectedGameObjectId =
        scene.FindGameObject(entry.selectionAfter) != nullptr ? entry.selectionAfter : 0;
    resultMessage = "やり直しました: " + entry.label;
    return true;
}

void EditorHistory::Clear() {
    entries_.clear();
    cursor_ = 0;
}

bool EditorHistory::CommitSnapshots(std::string label, std::string before, std::string after,
                                    uint64_t selection) {
    if (before.empty() || before == after) {
        return false;
    }
    entries_.resize(cursor_);
    entries_.push_back(
        {std::move(label), std::move(before), std::move(after), selection, selection});
    if (entries_.size() > 50) {
        entries_.erase(entries_.begin());
    }
    cursor_ = entries_.size();
    return true;
}

bool EditorHistory::CommitFiles(std::string label, std::string before, std::string after,
                                uint64_t selection, std::vector<PrefabFileChange> files) {
    if (files.empty())
        return CommitSnapshots(std::move(label), std::move(before), std::move(after), selection);
    if (before.empty() || after.empty())
        return false;
    entries_.resize(cursor_);
    entries_.push_back({std::move(label), std::move(before), std::move(after), selection, selection,
                        std::move(files)});
    if (entries_.size() > 50)
        entries_.erase(entries_.begin());
    cursor_ = entries_.size();
    return true;
}

bool EditorHistory::CommitAssetFiles(std::string label,std::string before,std::string after,uint64_t selection,AssetFileOperations::Plan plan){
 if(!plan.applied||before.empty()||after.empty())return false;
 entries_.resize(cursor_);Entry entry;entry.label=std::move(label);entry.beforeSnapshot=std::move(before);entry.afterSnapshot=std::move(after);entry.selectionBefore=entry.selectionAfter=selection;entry.assetFiles=std::move(plan);entries_.push_back(std::move(entry));if(entries_.size()>50)entries_.erase(entries_.begin());cursor_=entries_.size();return true;
}
