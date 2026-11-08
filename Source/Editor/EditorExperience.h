#pragma once
#include <string>

// How much of the editor someone sees. Simple hides what is easy to break (render pipeline,
// performance counters, advanced fields); Standard shows everything; Detailed also shows IDs and the
// detailed node view. Personal: saved in .local/Editor, never shared.
namespace EditorExperience {
enum class Level { Simple, Standard, Detailed };
const char* Name(Level level);
const char* Description(Level level);
bool Load(const std::string& root, Level& level); // False when nothing is saved yet.
bool Save(const std::string& root, Level level);

// What each level shows. Kept here so the rules are in one place and can be tested.
bool ShowsAdvancedPanels(Level level);      // Render features, performance, lighting.
bool ShowsObjectDetails(Level level);       // IDs, layer, asset refresh.
bool ShowsComponent(Level level, int type); // An entry of the inspector's component list.
} // namespace EditorExperience
