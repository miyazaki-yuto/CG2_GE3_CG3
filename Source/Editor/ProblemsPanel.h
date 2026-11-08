#pragma once
#include "Diagnostics.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

class Editor;
class Scene;

// "問題": every error and warning the engine reported, in Japanese with what to do next. Clicking a
// row selects the object and shows the node that failed.
class ProblemsPanel {
  public:
    void Draw(Editor& editor, Scene& scene, bool playing);
    // A red strip over the game while errors are happening in play mode.
    void DrawPlayStrip(bool playing, float left, float top, float width);
    // Shows the panel and selects the newest error (the strip's button uses it).
    void Reveal() { revealRequested_ = true; }

  private:
    void Select(Editor& editor, Scene& scene, const Diagnostics::Entry& entry);
    void DrawSceneChecks(Editor& editor, Scene& scene);
    void DrawProjectChecks(Editor& editor);
    bool showErrors_ = true, showWarnings_ = true, showInfo_ = false, clearOnPlay_ = true, wasPlaying_ = false;
    bool revealRequested_ = false, revealTab_ = false;
    std::string selectedScene_;
    std::array<char, 128> filter_{};
    uint64_t selectedId_ = 0, revision_ = 0;
    double nextRefresh_ = 0;
    std::vector<Diagnostics::Entry> entries_;
};
