#pragma once
#include "CoauthorData.h"
#include <memory>
class AudioManager;
class Scene;
class GameObject;
class AssetManager;
class Graphics;
class PrefabManager;
class SceneSerializer;
// Runs only a cloned hierarchy and explicitly generated fixtures. Never updates
// the edit Scene.
class AssetTestSession {
public:
  AssetTestSession();
  ~AssetTestSession();
  bool Open(GameObject &, const Coauthor::Guide &, std::string &);
  bool Reset(std::string &);
  bool Step(float, std::string &);
  void Pause(bool);
  void Stop();
  Scene *World() const { return scene_.get(); }
  GameObject *Subject() const;
  GameObject *Target() const;
  bool IsOpen() const { return scene_ != nullptr; }
  bool Paused() const { return paused_; }
  const std::vector<std::string> &Restrictions() const { return restrictions_; }

private:
  AudioManager *audio_ = nullptr;
  AssetManager *assets_ = nullptr;
  Graphics *graphics_ = nullptr;
  std::unique_ptr<Scene> scene_;
  std::unique_ptr<PrefabManager> prefabs_;
  std::unique_ptr<SceneSerializer> serializer_;
  std::string snapshot_, environment_;
  uint64_t environmentRoot_ = 0;
  Coauthor::Guide guide_;
  uint64_t source_ = 0, subject_ = 0, target_ = 0;
  bool paused_ = true;
  std::vector<std::string> restrictions_;
};
