#pragma once
#include <cstdint>
#include <vector>
class Scene;
class CameraViewManager {
  public:
    bool Acquire(Scene& scene, uint64_t owner, uint64_t camera);
    void Release(Scene& scene, uint64_t owner);
    bool IsActive(uint64_t owner) const {
        return !claims_.empty() && claims_.back().owner == owner;
    }
    void Clear() {
        claims_.clear();
        original_.clear();
    }

  private:
    struct Claim {
        uint64_t owner, camera;
    };
    void Apply(Scene& scene);
    std::vector<Claim> claims_;
    std::vector<uint64_t> original_;
};
