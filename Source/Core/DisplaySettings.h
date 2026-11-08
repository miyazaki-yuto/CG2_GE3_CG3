#pragma once
#include <filesystem>
#include <optional>
#include <string>

// What each player chooses for their own PC. It is stored per user and never shared.
struct DisplaySettings {
    bool fullscreen = false;
    bool vsync = true;
    // Share of the window's resolution used for rendering. The OS stretches the result.
    float renderScale = 1.0f;
    int windowWidth = 0, windowHeight = 0; // 0 uses the size from the game's project settings.
    std::string language; // Empty uses the game's default language.
    float vibration = 1.0f; // Pad vibration strength. 0 turns it off.

    static constexpr float kMinimumRenderScale = 0.25f;
    static constexpr float kMaximumRenderScale = 1.0f;

    bool Load(const std::filesystem::path& file, std::string& error);
    bool Save(const std::filesystem::path& file, std::string& error) const;
};

// Changes a script asked for. Applied by the main loop between frames.
struct DisplayRequest {
    std::optional<bool> fullscreen, vsync;
    std::optional<float> renderScale;
    std::optional<std::string> language;
    std::optional<float> vibration;
};

// %LOCALAPPDATA%\<company>\<game>. Without LOCALAPPDATA it falls back to the working folder.
std::filesystem::path GameDataDirectory(const std::string& company, const std::string& game);
