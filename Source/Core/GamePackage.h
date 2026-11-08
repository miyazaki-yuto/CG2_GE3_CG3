#pragma once
#include <filesystem>
#include <string>
#include <vector>

// One file holding a shipped game's data. It keeps the game folder tidy and hides the data from
// casual browsing; it is not protection, because a player can always read it.
namespace GamePackage {

// Stores every file under the folders, with paths relative to root.
bool Pack(const std::filesystem::path& root, const std::vector<std::string>& folders,
          const std::filesystem::path& package, std::string& error);

// Checks each file's hash and refuses paths that would leave the destination.
bool Unpack(const std::filesystem::path& package, const std::filesystem::path& destination,
            std::string& error);

// Called once at startup of a shipped game. Unpacks Game.pak next to the executable into a
// per-user folder the first time, then makes it the working folder so the game finds its data
// there. Without a package the executable's folder becomes the working folder.
bool PrepareRuntime(std::string& error);
// Where the game's data is when there is no Game.pak: beside the executable when it was exported
// as plain folders, otherwise the project root above it, which is how a build started from
// Visual Studio finds its data. Returns the executable's folder when neither is found.
std::filesystem::path FindPlainRoot(const std::filesystem::path& executableFolder);

} // namespace GamePackage
