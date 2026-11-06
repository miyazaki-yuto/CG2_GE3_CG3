#pragma once
#include <memory>
#include <string>
class Editor;
class Scene;
class GameObject;
class CoauthorEditor {
public:
  void Draw(Editor &, Scene &, bool locked);
  void Inspector(Editor &, Scene &, GameObject &);
  void Open(Editor &, const std::string &);
  void Reset();

private:
  struct State;
  std::shared_ptr<State> state_;
};
