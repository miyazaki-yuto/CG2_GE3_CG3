#pragma once
#include "AssetFileOperations.h"
#include "CoauthorData.h"
#include "GameProject.h"
class AssetManager;
class StarterPackageService {
public:
  struct Plan {
    AssetFileOperations::Plan files;
    GameProject::State project;
    std::string manifest;
    std::vector<std::string> shared;
    std::map<std::string, std::string> sources;
  };
  static bool Builtin(AssetManager &, int kind, const std::string &folder,
                      Plan &, std::string &);
  static bool Clone(AssetManager &, const std::string &guid,
                    const std::string &folder, Plan &, std::string &);
  static bool Capture(AssetManager &, const GameProject &,
                      const std::string &path, std::string &guid,
                      std::string &);
  static bool Apply(AssetManager &, Plan &, std::string &);
};
