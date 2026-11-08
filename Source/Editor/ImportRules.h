#pragma once
#include <string>
#include <vector>

// Where a new file goes and whether it is too heavy for a game, decided when it is imported so a
// team's Resources folder stays tidy without anyone having to remember the rules.
namespace ImportRules {
// The folder inside Resources for this kind of file ("Textures", "Audio", ...), or empty when
// there is no rule for it (it stays where it is put).
std::string FolderFor(const std::string& sourcePath);
// resourcesRoot / FolderFor(source), or fallback when there is no rule.
std::string SuggestDestination(const std::string& resourcesRoot, const std::string& sourcePath, const std::string& fallback);

struct Warning {
    std::string title, hint;
};
// Reads only the file's header: picture size, sound length, file size.
std::vector<Warning> Check(const std::string& sourcePath);
// For a folder: the warnings of every file inside, each title starting with the file name.
std::vector<Warning> CheckAll(const std::string& sourcePath, size_t limit = 20);

// Exposed for tests: the size of a PNG or JPEG, and the length of a WAV in seconds.
bool ImageSize(const std::string& path, int& width, int& height);
bool WavSeconds(const std::string& path, double& seconds);
} // namespace ImportRules
