#pragma once
#include <cstdint>

// Where a frame's time goes, for finding what makes the editor slow. Off unless the environment
// variable CG2_FRAME_PROFILE names a file: then every 2 seconds the average and worst time of each
// part is written there, and every frame over 40 ms is written with its slowest parts.
// Costs nothing when off (one bool test per scope).
namespace FrameProfiler {
bool Enabled();
class Scope {
  public:
    explicit Scope(const char* name);
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

  private:
    const char* name_;
    int64_t start_ = 0;
};
// Called once per frame by the main loop.
void EndFrame();
} // namespace FrameProfiler

#define CG2_PROFILE_JOIN2(a, b) a##b
#define CG2_PROFILE_JOIN(a, b) CG2_PROFILE_JOIN2(a, b)
#define CG2_PROFILE(name) ::FrameProfiler::Scope CG2_PROFILE_JOIN(cg2ProfileScope, __LINE__)(name)
