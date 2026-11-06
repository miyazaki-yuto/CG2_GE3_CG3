#pragma once
#include "AssetManager.h"
#include <deque>
#include <map>
#include <string>
#include <vector>
class Graphics;
class Scene;
class PrefabManager;
class AssetPreviewCache {
  public:
    void Request(const std::string& guid, bool force = false);
    bool Process(AssetManager& assets, Graphics* graphics, PrefabManager* prefabs, Scene& active,
                 std::string& error);
    uint64_t Texture(const std::string& guid) const;
    const std::string& Error(const std::string& guid) const;

  private:
    struct Slot {
        std::string guid, stamp;
        uint64_t texture = 0, age = 0;
        int handle = -1;
    };
    std::deque<std::string> pending_;
    std::vector<Slot> slots_;
    std::map<std::string, std::string> errors_, attempted_;
    uint64_t age_ = 0;
    int whiteHandle_ = -1;
};
