#pragma once
#include "UIElementComponent.h"
#include <map>
#include <string>
#include <vector>
class Editor;
class Scene;
class UIEditorView {
  public:
    struct ViewState {
        float zoom = 1, panX = 0, panY = 0;
        int width = 1280, height = 720, grid = 8;
        bool snap = true, guides = true;
        std::vector<uint64_t> selection;
    };
    ViewState view;
    void Draw(Editor& editor, Scene& scene, bool locked);
    void RestoreView(const ViewState& state, uint64_t primary) {
        view = state;
        lastSelection_ = primary;
    }
    bool Active() const {
        return dragging_ || marquee_;
    }
    void Finish(Editor& editor, Scene& scene, bool cancel);

  private:
    std::vector<uint64_t> Roots(const Scene& scene) const;
    void Select(Editor& editor, uint64_t id, bool toggle = false);
    void Begin(Editor& editor, Scene& scene, const Vector3& cursor, int handle,
               const Vector3& canvas);
    void Arrange(Editor& editor, Scene& scene, int mode, const Vector3& canvas);
    void Add(Editor& editor, Scene& scene, int kind, const Vector3& canvas);
    void AddImage(Editor& editor, Scene& scene, const std::string& guid, const Vector3& at, const Vector3& canvas);
    void Nudge(Editor& editor, Scene& scene, const Vector3& canvas);
    void Duplicate(Editor& editor, Scene& scene, const Vector3& canvas);
    void Delete(Editor& editor, Scene& scene);
    UILayout::Rect Bounds(const Scene& scene, const Vector3& canvas) const;
    std::string before_;
    uint64_t beforeSelection_ = 0, lastSelection_ = 0;
    std::map<uint64_t, UIElementComponent::State> states_;
    std::map<uint64_t, UILayout::Rect> rects_;
    Vector3 start_{}, canvas_{};
    UILayout::Rect bounds_;
    int handle_ = -1;
    bool dragging_ = false, marquee_ = false, changed_ = false;
    Vector3 marqueeStart_{};
    std::vector<uint64_t> marqueeBefore_, marqueeOriginal_;
    UICanvasSettings draft_;
    std::string nudgeBefore_;
    uint64_t nudgeSelection_ = 0;
};
