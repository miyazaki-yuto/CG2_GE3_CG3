#pragma once
#include "ControllerSettings.h"
#include "VisualScriptGraph.h"
#include <map>
#include <set>
class AssetManager;
class GameObject;
struct ControlMigrationPlan {
  bool valid = false;
  uint64_t owner = 0;
  std::string revision;
  VisualScriptGraph graph;
  std::vector<std::string> changes;
};
namespace NodeControlTemplates {
std::set<std::string> PublishedFields(AssetManager &, int kind);
bool Load(AssetManager &, int kind, VisualScriptGraph &, std::string &error);
void Settings(VisualScriptGraph &, const CharacterMotorSettings &,
              const PlayerCameraSettings &, bool camera);
bool CopyEvents(AssetManager &, const std::string &folder, VisualScriptGraph &,
                std::vector<std::pair<std::string, std::string>> &,
                std::map<std::string, std::string> &, std::string &);
std::string Guide(const VisualScriptGraph &);
bool Preview(GameObject &, AssetManager &, ControlMigrationPlan &,
             std::string &);
bool Commit(GameObject &, ControlMigrationPlan &, std::string &);
} // namespace NodeControlTemplates
