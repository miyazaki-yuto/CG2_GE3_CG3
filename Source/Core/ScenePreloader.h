#pragma once
#include "AssetManager.h"

#include <atomic>
#include <future>
#include <string>
#include <unordered_map>

class TextureManager;

// Prepares a scene's files on a worker thread while the transition cover is up, so the game keeps
// drawing instead of freezing. It decodes images ahead and reads every other file once, which
// makes the later synchronous load mostly fast. It never touches the GPU or scene objects.
class ScenePreloader {
  public:
    ~ScenePreloader();
    // assets is a copy of the asset table, because the main thread may change the original.
    void Start(std::string sceneText, std::unordered_map<AssetGuid, AssetInfo> assets,
               TextureManager* textures);
    bool Active() const { return worker_.valid(); }
    bool Finished() const { return finished_.load(); }
    float Progress() const;
    // Waits for the worker and forgets its result. Safe to call when nothing runs.
    void Reset();

  private:
    void Run(std::string sceneText, std::unordered_map<AssetGuid, AssetInfo> assets,
             TextureManager* textures);
    std::future<void> worker_;
    std::atomic<bool> finished_{false}, cancelled_{false};
    std::atomic<size_t> done_{0}, total_{1};
};
