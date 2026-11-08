#pragma once
#include "AssetFileOperations.h"

#include <string>
#include <vector>

class AssetManager;

// Whole scenes to start from, in one place for beginners: each one plays as soon as it is made.
// Building a template only plans files; nothing changes until the editor applies the plan.
namespace SceneTemplates {
enum class Kind { TopDown2D, Platformer2D, Action3D, FirstPerson3D, TitleAndSettings };
struct Info {
    Kind kind;
    const char* name;
    const char* description;
};
const std::vector<Info>& List();

struct Result {
    AssetFileOperations::Plan plan;
    struct SceneFile {
        std::string path, guid;
        bool first = false; // Goes to the front of the composition (a title screen).
    };
    std::vector<SceneFile> scenes; // In the order they join the game composition.
};
// folder: where the files go, inside Resources. name: the base file name.
bool Build(AssetManager& assets, Kind kind, const std::string& folder, const std::string& name, Result& result, std::string& error);
} // namespace SceneTemplates
