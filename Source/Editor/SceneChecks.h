#pragma once
#include "Diagnostics.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

class Scene;

// Checks the open scene while it is being edited, so a mistake shows as a mark in the hierarchy
// before anyone presses Play. Reads the scene only; never changes it.
namespace SceneChecks {
struct Issue {
    Diagnostics::Severity severity = Diagnostics::Severity::Warning;
    uint64_t objectId = 0; // 0: the whole scene.
    std::string objectName;
    std::string title, hint;
    std::string graphId;
    int nodeId = 0;
    std::string key; // Identifies the rule and place, so a test or a filter can find it.
};
struct Options {
    // True when an asset GUID is known. Empty: GUIDs are not checked.
    std::function<bool(const std::string& guid)> assetExists;
    // Reads the disk: script files and sound files. Slower, so the editor does it less often.
    bool checkFiles = true;
    // How to ask whether a file exists. Empty: the disk is asked each time. The editor passes a
    // cached answer so a scene with many sounds does not stall a frame.
    std::function<bool(const std::string& path)> fileExists;
};
std::vector<Issue> Run(const Scene& scene, const Options& options);
// What would lose its target if this object (and its children) were deleted, in words, for the
// confirmation before deleting. Empty when nothing outside it refers to it.
std::vector<std::string> UsesOf(const Scene& scene, uint64_t objectId);
// The worst severity per object, for the hierarchy marks.
std::map<uint64_t, Diagnostics::Severity> WorstByObject(const std::vector<Issue>& issues);
} // namespace SceneChecks
