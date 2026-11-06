#include "PrefabFileChange.h"
#include "VisualScriptAuthoring.h"
bool ValidatePrefabFiles(const std::vector<PrefabFileChange> &changes, bool redo,
                         std::string &error) {
    for (const auto &file : changes) {
        std::string current;
        if (!VisualScriptAuthoring::ReadText(file.path, current, error))
            return false;
        if (current != (redo ? file.before : file.after)) {
            error =
                "Prefabファイルが別の操作で変更されています。上書きせず停止しました: " + file.path;
            return false;
        }
    }
    return true;
}
bool WritePrefabFiles(const std::vector<PrefabFileChange> &changes, bool redo, std::string &error) {
    if (!ValidatePrefabFiles(changes, redo, error))
        return false;
    size_t written = 0;
    for (const auto &file : changes) {
        if (!VisualScriptAuthoring::WriteText(file.path, redo ? file.after : file.before, error)) {
            for (size_t i = 0; i < written; ++i) {
                std::string ignored;
                VisualScriptAuthoring::WriteText(
                    changes[i].path, redo ? changes[i].before : changes[i].after, ignored);
            }
            return false;
        }
        ++written;
    }
    return true;
}
