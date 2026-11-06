#pragma once
#include <array>
#include <cstdint>
#include <string>

class GameObject;
// Read-only C++ flow canvas hosted by the existing Visual Script window.
class NativeScriptView {
public:
    static bool HasScripts(const GameObject& object);
    void Draw(GameObject& object);
private:
    uintptr_t instance_ = 0;
    std::string type_, selected_, focus_, sourceStatus_;
    std::array<char,256> search_{};
    int script_ = 0, section_ = 0;
    float zoom_ = 0.85f, panX_ = 20, panY_ = 20;
    bool fit_ = true;
};
