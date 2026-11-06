#pragma once
#include "GameProject.h"
#include <map>
#include <set>
#include <string>
#include <cstdint>

class GameSession;
class Scene;
// Frozen per-Play sources: editor changes cannot change a running game's order.
struct SceneNavigationState {
    GameProject::State project;
    std::map<std::string, std::string> paths, names, snapshots, scripts;
    std::map<std::string, std::map<uint64_t, std::string>> objectScripts;
    std::map<std::string, std::map<uint64_t, std::set<int>>> breakpoints;
    std::string currentGuid, requestedGuid;
    bool ApplyScripts(Scene &scene, const std::string &guid, std::string &error) const;
    static std::string PathKey(const std::string &path);
};
namespace EngineAPI {
class SceneNavigator {
  public:
    explicit SceneNavigator(GameSession &session) : session_(session) {}
    bool Next(std::string &error) const;
    bool GoTo(const std::string &sceneGuid, std::string &error) const;
    bool Restart(std::string &error) const;
    std::string Current() const;

  private:
    GameSession &session_;
};
} // namespace EngineAPI
