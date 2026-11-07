#pragma once
#include <cstddef>
#include <string>
#include <vector>
#include <map>
#include "SceneTransition.h"

class AssetManager;
// What a shipped game calls itself. The defaults keep existing projects as they were.
struct GameInfo {
    std::string name, company, iconPath; // iconPath is a .ico file relative to the project root.
    int windowWidth = 1280, windowHeight = 720;
    bool startFullscreen = false;
    bool operator==(const GameInfo&) const = default;
    bool IsDefault() const { return *this == GameInfo{}; }
    const char* WindowTitle() const { return name.empty() ? "CG2" : name.c_str(); }
    // Folder under %LOCALAPPDATA% for saves and settings. Unnamed projects keep the old folder.
    const char* DataFolder() const { return name.empty() ? "CG2Engine" : name.c_str(); }
    bool Validate(std::string& error) const;
};
// Stable scene GUIDs and order; editor history is independent of scene history.
class GameProject {
  public:
    struct State {
        std::vector<std::string> sceneOrder;
        std::string startupSceneGuid;
        std::map<std::string, SceneTransitionSettings> transitions;
        GameInfo info;
        bool operator==(const State &) const = default;
    };
    bool SetInfo(const GameInfo& info, std::string& error);
    const State &GetState() const { return state_; }
    const std::string &GetPath() const { return path_; }
    bool Contains(const std::string &guid) const;
    bool Add(const std::string &guid, std::string &error);
    bool Remove(const std::string &guid, std::string &error);
    bool Move(const std::string &guid, size_t destination, std::string &error);
    bool SetStartup(const std::string &guid, std::string &error);
    bool SetTransition(const std::string& sceneGuid, const SceneTransitionSettings& settings,
                       std::string& error);
    bool RemoveTransition(const std::string& sceneGuid, std::string& error);
    SceneTransitionSettings TransitionFor(const std::string& sceneGuid) const;
    bool Undo();
    bool Redo();
    bool CanUndo() const { return cursor_ > 0; }
    bool CanRedo() const { return cursor_ < history_.size(); }
    bool IsDirty() const { return state_ != saved_; }
    std::string ToJson() const;
    bool Load(const std::string &path, std::string &error);
    bool LoadJson(const std::string &text, std::string &error);
    bool Save(std::string &error, bool overwriteExternal = false);
    void SetPath(const std::string &path) { path_ = path; }
    bool HasExternalChange() const;
    const std::string& DiskText() const {
        return diskText_;
    }
    static bool Validate(const State &state, std::string &error);
    bool ValidateAssets(AssetManager &assets, std::string &error) const;

  private:
    bool Commit(State state, std::string &error);
    struct Entry {
        State before, after;
    };
    State state_, saved_;
    std::vector<Entry> history_;
    size_t cursor_ = 0;
    std::string path_ = "Resources/GameProject.json", diskText_;
    bool diskKnown_ = false, diskExists_ = false;
};
