#pragma once
#include <memory>
#include <string>
#include <vector>
class ShaderGraphEditor;
class Model;
class Material;
class Scene;
class Graphics;
namespace Rendering {
struct RenderTexture;
}
class ShaderGraphPreview {
  public:
    ShaderGraphPreview();
    ~ShaderGraphPreview();
    void Draw(ShaderGraphEditor& editor);

  private:
    bool Prepare(ShaderGraphEditor& editor);
    void Meshes(Graphics& graphics);
    std::unique_ptr<Scene> scene_;
    std::vector<std::shared_ptr<Model>> models_;
    std::shared_ptr<Material> live_;
    std::shared_ptr<Rendering::RenderTexture> image_;
    Graphics* graphics_ = nullptr;
    std::string observed_, error_, postId_, dependencyRevision_;
    double dependencyCheck_ = 0;
    double deadline_ = 0, lastTime_ = 0;
    bool playing_ = true, compare_ = false, environment_ = true;
    float time_ = 0, speed_ = 1, yaw_ = .4f, pitch_ = .25f, distance_ = 4, lightYaw_ = 1,
          intensity_ = 2;
    float background_[3]{.025f, .03f, .04f};
    int shape_ = 0;
};
