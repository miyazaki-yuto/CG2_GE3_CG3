#pragma once
#include <string>
#include <vector>
struct PrefabFileChange {
    std::string path, before, after;
};
// Atomic replacement per file, rollback already-written files on failure.
bool ValidatePrefabFiles(const std::vector<PrefabFileChange> &changes, bool redo,
                         std::string &error);
bool WritePrefabFiles(const std::vector<PrefabFileChange> &changes, bool redo, std::string &error);
