#pragma once

#include <array>
#include <string>

class InputManager;

class InputPanel {
public:
    void Draw(InputManager* inputManager);
private:
    std::array<char, 128> newName_{};
    std::string message_;
};

class AudioManager;
class Graphics;
class LightingManager;

class PerformancePanel {
public:
    void Draw();
};

class LightingPanel {
public:
    void Draw(Graphics* graphics, LightingManager* lightingManager);
};

class SoundPanel {
public:
    void Draw(class Scene& scene,bool isPlaying);
};
