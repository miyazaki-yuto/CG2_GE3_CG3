#pragma once
#include "VisualScriptGraph.h"
#include <memory>
#include <string>
class VisualScriptComponent;
class Graphics;
class Scene;
class VisualScriptRuntime;
class GameObject;
namespace Rendering {
struct RenderTexture;
}
class BehaviorPreview {
  public:
    BehaviorPreview();
    ~BehaviorPreview();
    bool Open(VisualScriptComponent &, const VisualScriptGraph &, const VisualScriptNode &,
              std::string &);
    void Draw();
    void Stop();

  private:
    Graphics *graphics_ = nullptr;
    std::unique_ptr<Scene> scene_;
    std::unique_ptr<VisualScriptRuntime> runtime_;
    VisualScriptGraph graph_;
    GameObject *subject_ = nullptr;
    int call_ = 0;
    std::string feature_, error_, name_;
    float time_ = 0, yaw_ = .4f, pitch_ = .25f, distance_ = 4;
    bool open_ = false, playing_ = false, condition_ = true, while_ = false;
    std::shared_ptr<Rendering::RenderTexture> image_;
};
