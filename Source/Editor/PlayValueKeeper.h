#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Everything changed while playing goes back when play stops. These are the parts someone chose
// to keep: their values are copied from the scene as it was at the stop into the edit scene.
namespace PlayValueKeeper {
// An object and one of its parts: "transform" or the component's prefabComponentId.
using Key = std::pair<uint64_t, std::string>;
constexpr const char* kTransform = "transform";

struct Result {
    std::string json;                 // The edit scene with the kept values.
    std::vector<Key> kept, missing;   // missing: the object or part is not in one of the scenes.
};
// playJson and editJson are whole scenes as SceneSerializer writes them. Only the chosen parts
// change; objects created during play and every other value stay as in the edit scene.
bool Merge(const std::string& playJson, const std::string& editJson, const std::set<Key>& keys, Result& result, std::string& error);
} // namespace PlayValueKeeper
