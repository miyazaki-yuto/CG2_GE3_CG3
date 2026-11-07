#pragma once
#include <string>

class Scene;

// Saves what a game needs to continue later: the shared variables, the scene the player was in,
// and objects marked "セーブする". Each scene remembers those objects while the game runs,
// so leaving a room and coming back keeps an opened door without writing a file.
namespace GameSave {
std::string SceneKey(const Scene& scene);

// The marked objects of one scene as JSON: position, rotation, scale, active and script variables.
std::string CaptureObjects(const Scene& scene);
// Marked objects missing from the JSON were destroyed before saving, so they are destroyed again.
bool ApplyObjects(Scene& scene, const std::string& json, std::string& error);

// Called around a scene change.
void RememberScene(const Scene& scene);
bool RestoreScene(Scene& scene, std::string& error);

bool Save(const Scene& scene, const std::string& slot, std::string& error);
// When the save was made in another scene, this also requests the move to that scene.
bool Load(Scene& scene, const std::string& slot, std::string& error);
} // namespace GameSave
