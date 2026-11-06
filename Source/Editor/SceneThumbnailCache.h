#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>
class Graphics;
class Scene;
class SceneThumbnailCache {
  public:
    bool Capture(const std::string &guid, Scene &scene, Graphics &graphics, std::string &error);
    uint64_t Texture(const std::string &guid) const;
    const std::string &Error(const std::string &guid) const;

  private:
    struct Slot {
        std::string guid;
        int handle = -1;
        uint64_t texture = 0, age = 0;
    };
    std::vector<Slot> slots_;
    std::map<std::string, std::string> errors_;
    uint64_t age_ = 0;
};
