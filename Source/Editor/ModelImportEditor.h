#pragma once
#include "ModelImport.h"
#include <map>
#include <memory>
class Scene;
class Graphics;
namespace Rendering {
struct RenderTexture;
}
class AssetManager;
class ModelImportEditor {
public:
  ModelImportEditor();
  ~ModelImportEditor();
  void Open(AssetManager &, const std::string &);
  bool Draw(AssetManager &, bool locked, ModelImportService::Preview &apply);

private:
  void DrawPreview(AssetManager &, bool);
  Graphics *graphics_ = nullptr;
  std::unique_ptr<Scene> previewScene_;
  std::shared_ptr<Rendering::RenderTexture> previewImage_;
  std::string previewSettings_, previewClip_;
  bool previewPlaying_ = false;
  float yaw_ = .3f, pitch_ = .1f, distance_ = 4;
  bool open_ = false, frames_ = false;
  std::string guid_, path_, error_, addSource_;
  ModelImportSettings settings_;
  ModelImportService::Preview preview_;
  std::vector<ModelImportService::Texture> textures_;
  std::map<std::string, std::vector<ModelImportReport::Clip>> takes_;
};
