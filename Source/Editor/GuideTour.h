#pragma once
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

class GameObject;
class Scene;

// A lesson that walks through the editor one step at a time. Each step says what to do, which panel
// to look at, and checks the editor by itself to move on when it is done.
namespace GuideTour {
struct State {
    const Scene* scene = nullptr;
    bool playing = false;
    double playSeconds = 0; // How long the current (or last) play has run.
    bool sceneSaved = false;
};
struct Step {
    std::string title, body;
    std::string window; // The panel to highlight, as its ImGui window name ("...###ID").
    std::string hint;   // Shown when the step takes a while.
    std::function<bool(const State&)> done;
    bool needsSaveState = false; // done reads State::sceneSaved (costly to work out, so only then).
};
struct Lesson {
    std::string id, name, description;
    std::vector<Step> steps;
};
const std::vector<Lesson>& Lessons();

class Runner {
  public:
    void Start(size_t lesson, size_t step = 0);
    void Stop() { active_ = false; }
    bool Active() const { return active_; }
    bool Finished() const { return finished_; }
    size_t LessonIndex() const { return lesson_; }
    size_t StepIndex() const { return step_; }
    const Lesson* Current() const;
    const Step* CurrentStep() const;
    // Checks the current step and moves on when it is done. True when a step was completed.
    bool Update(const State& state);
    void Next();
    void Back();
    double StepSeconds() const { return stepSeconds_; }
    void Tick(double seconds) { stepSeconds_ += seconds; }

  private:
    bool active_ = false, finished_ = false;
    size_t lesson_ = 0, step_ = 0;
    double stepSeconds_ = 0;
};

// Helpers the lessons use; public so they can be tested.
bool HasTemplatePlayer(const Scene& scene);
const GameObject* FindEnemy(const Scene& scene);
bool HasGauge(const Scene& scene);
bool HitChangesGauge(const Scene& scene);
} // namespace GuideTour
